#include "rknn_detector.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>

#include <opencv2/dnn.hpp>
#include <opencv2/imgproc.hpp>

RknnDetector::~RknnDetector() {
  // 析构函数统一释放 RKNN 上下文，初始化中途失败也不会遗漏。
  if (context_ != 0) rknn_destroy(context_);
}

bool RknnDetector::load(const char* model_path, const char* labels_path) {
  // RKNN 从内存加载模型，所以先把文件读进 model_。
  std::ifstream model_file(model_path, std::ios::binary);
  if (!model_file) {
    std::fprintf(stderr, "Cannot open model: %s\n", model_path);
    return false;
  }
  // 两个迭代器分别表示文件开头和结尾，assign 将全部模型字节存进 vector。
  model_.assign(std::istreambuf_iterator<char>(model_file),
                std::istreambuf_iterator<char>());

  std::ifstream labels_file(labels_path);
  std::string line;
  // 每一行对应一个类别；行号就是模型输出的类别编号。
  while (std::getline(labels_file, line)) labels_.push_back(line);

  // &context_ 传入成员变量的地址，让 API 写回新建的上下文编号。
  int ret = rknn_init(&context_, model_.data(), model_.size(), 0, nullptr);
  if (ret != RKNN_SUCC) {
    std::fprintf(stderr, "rknn_init failed: %d\n", ret);
    context_ = 0;
    return false;
  }

  // 先查询输入/输出数量，再检查每个张量的形状是否符合当前 YOLO 模型。
  rknn_input_output_num count{};
  ret = rknn_query(context_, RKNN_QUERY_IN_OUT_NUM, &count, sizeof(count));
  if (ret != RKNN_SUCC || count.n_input != 1 || count.n_output != 3) {
    std::fprintf(stderr, "Expected one input and three outputs; got %u and %u\n",
                 count.n_input, count.n_output);
    return false;
  }
  for (int i = 0; i < 3; ++i) {
    output_attr_[i].index = i;
    ret = rknn_query(context_, RKNN_QUERY_OUTPUT_ATTR, &output_attr_[i],
                     sizeof(output_attr_[i]));
    if (ret != RKNN_SUCC || output_attr_[i].n_dims != 4 ||
        output_attr_[i].dims[1] != 255) {
      std::fprintf(stderr, "Unexpected output %d shape, ret=%d\n", i, ret);
      return false;
    }
  }
  input_attr_.index = 0;
  ret = rknn_query(context_, RKNN_QUERY_INPUT_ATTR, &input_attr_,
                   sizeof(input_attr_));
  if (ret != RKNN_SUCC || input_attr_.n_elems != 640 * 640 * 3) {
    std::fprintf(stderr, "Unexpected input shape, elements=%u, ret=%d\n",
                 input_attr_.n_elems, ret);
    return false;
  }
  if (input_attr_.type == RKNN_TENSOR_INT8) {
    if (!std::isfinite(input_attr_.scale) || input_attr_.scale <= 0) {
      std::fprintf(stderr, "Invalid INT8 input scale: %g\n", input_attr_.scale);
      return false;
    }
    // 像素只有 256 种取值，按模型参数预先计算归一化、舍入和饱和结果。
    for (size_t i = 0; i < quantization_lut_.size(); ++i) {
      const float normalized = static_cast<float>(i) / 255.0f;
      const float value = normalized / input_attr_.scale + input_attr_.zp;
      quantization_lut_[i] = static_cast<int8_t>(
          std::lround(std::max(-128.0f, std::min(127.0f, value))));
    }
    model_input_.create(640, 640, CV_8SC3);
  }
  return true;
}

std::string RknnDetector::label(int class_id) const {
  // ?: 是条件表达式；找到标签就用标签，否则用编号字符串。
  return class_id < static_cast<int>(labels_.size())
             ? labels_[class_id]
             : std::to_string(class_id);
}

bool RknnDetector::detect(const cv::Mat& frame,
                          std::vector<Detection>& detections,
                          DetectTimings& timings) {
  // 每次调用只返回本帧的结果，避免保留上一帧的检测框。
  detections.clear();
  // 摄像头图像是 BGR；模型要求 640x640 的 RGB 输入。
  const auto frame_start = std::chrono::steady_clock::now();
  cv::resize(frame, resized_, cv::Size(640, 640));

  // input.buf 指向本帧像素；rknn_inputs_set 在 rknn_run 前接收该输入。
  rknn_input input{};
  input.index = 0;
  if (input_attr_.type == RKNN_TENSOR_INT8) {
    // 直接从 BGR 查表写入 INT8 RGB，省去中间的整帧 RGB 图像。
    for (int y = 0; y < resized_.rows; ++y) {
      const uchar* src = resized_.ptr<uchar>(y);
      int8_t* dst = model_input_.ptr<int8_t>(y);
      for (int x = 0; x < resized_.cols * 3; x += 3) {
        dst[x]     = quantization_lut_[src[x + 2]];
        dst[x + 1] = quantization_lut_[src[x + 1]];
        dst[x + 2] = quantization_lut_[src[x]];
      }
    }
    input.type = RKNN_TENSOR_INT8;
  } else {
    cv::cvtColor(resized_, model_input_, cv::COLOR_BGR2RGB);
    input.type = RKNN_TENSOR_UINT8;
  }
  input.buf = model_input_.data;
  input.size = input_attr_.n_elems;
  // NHWC 表示数据按高度、宽度、通道依次排列。
  input.fmt = RKNN_TENSOR_NHWC;

  // want_float=1 要求 RKNN 将输出转换为浮点数，便于后续按概率解码。
  const auto npu_start = std::chrono::steady_clock::now();
  timings.preprocess_ms = std::chrono::duration<double, std::milli>(
                              npu_start - frame_start).count();
  int ret = rknn_inputs_set(context_, 1, &input);
  if (ret == RKNN_SUCC) ret = rknn_run(context_, nullptr);
  rknn_output output[3]{};
  for (int i = 0; i < 3; ++i) output[i].want_float = 1;
  if (ret == RKNN_SUCC) ret = rknn_outputs_get(context_, 3, output, nullptr);
  if (ret != RKNN_SUCC) {
    std::fprintf(stderr, "Inference failed: %d\n", ret);
    return false;
  }
  timings.npu_ms = std::chrono::duration<double, std::milli>(
                       std::chrono::steady_clock::now() - npu_start)
                       .count();

  // 模型使用 640x640 输入；检测框需要按宽、高分别缩放回摄像头画面。
  const float scale_x = static_cast<float>(frame.cols) / 640;
  const float scale_y = static_cast<float>(frame.rows) / 640;
  const auto post_start = std::chrono::steady_clock::now();
  std::vector<Detection> candidates;
  std::vector<cv::Rect> boxes;
  std::vector<float> scores;
  // 三组锚框对应三个输出特征图；每个锚框记录宽、高。
  const int anchors[3][3][2] = {{{10,13},{16,30},{33,23}},
                                 {{30,61},{62,45},{59,119}},
                                 {{116,90},{156,198},{373,326}}};
  // [] 定义一个不捕获外部变量的 lambda；sigmoid 把原始输出映射到 0 至 1。
  auto sigmoid = [](float v) { return 1.0f / (1.0f + std::exp(-v)); };
  // 三个输出特征图分别解码，再用非极大值抑制去掉重叠框。
  for (int head = 0; head < 3; ++head) {
    const int height = output_attr_[head].dims[2];
    const int width = output_attr_[head].dims[3];
    // 当前模型的输出按 CHW 排列，先定位通道，再定位网格 y/x。
    const float* values = static_cast<const float*>(output[head].buf);
    // [&] 按引用捕获外层变量；at 根据通道和网格位置读取一个输出值。
    auto at = [&](int channel, int y, int x) {
      return values[(channel * height + y) * width + x];
    };
    for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
      for (int a = 0; a < 3; ++a) {
        // 每个锚框占 85 个通道：4 个坐标、1 个目标概率、80 个类别分数。
        const int base = a * 85;
        const float objectness = sigmoid(at(base + 4, y, x));
        if (objectness < 0.25f) continue;
        int class_id = 0;
        float best_class = sigmoid(at(base + 5, y, x));
        for (int c = 1; c < 80; ++c) {
          const float p = sigmoid(at(base + 5 + c, y, x));
          if (p > best_class) { best_class = p; class_id = c; }
        }
        const float score = objectness * best_class;
        if (score < 0.25f) continue;
        // 解码中心点与宽高，再按 scale_x/scale_y 换算到原画面。
        const float cx = (sigmoid(at(base, y, x)) * 2.0f - 0.5f + x) * 640.0f / width;
        const float cy = (sigmoid(at(base + 1, y, x)) * 2.0f - 0.5f + y) * 640.0f / height;
        const float w = std::pow(sigmoid(at(base + 2, y, x)) * 2.0f, 2.0f) * anchors[head][a][0];
        const float h = std::pow(sigmoid(at(base + 3, y, x)) * 2.0f, 2.0f) * anchors[head][a][1];
        cv::Rect box(static_cast<int>((cx - w / 2) * scale_x),
                     static_cast<int>((cy - h / 2) * scale_y),
                     static_cast<int>(w * scale_x), static_cast<int>(h * scale_y));
        boxes.push_back(box);
        scores.push_back(score);
        // 三个 vector 使用相同下标，NMS 返回的索引可取回完整 Detection。
        candidates.push_back({class_id, score, box});
      }
    }
  }
  timings.decode_ms = std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now() - post_start).count();
  std::vector<int> kept;
  // 非极大值抑制保留最可信的框，去掉重复检测同一目标的重叠框。
  cv::dnn::NMSBoxes(boxes, scores, 0.25f, 0.45f, kept);
  timings.nms_ms = std::chrono::duration<double, std::milli>(
                       std::chrono::steady_clock::now() - post_start).count() -
                   timings.decode_ms;
  timings.postprocess_ms = std::chrono::duration<double, std::milli>(
                               std::chrono::steady_clock::now() - post_start)
                               .count();
  timings.candidates = boxes.size();
  timings.kept = kept.size();
  // 范围 for 逐个读取 NMS 保留的索引，只交付最后留下的检测框。
  for (int index : kept) detections.push_back(candidates[index]);
  // outputs_get 获得的缓冲区必须每帧归还给 RKNN。
  rknn_outputs_release(context_, 3, output);
  return true;
}
