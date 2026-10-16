#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

#include <opencv2/dnn.hpp>
#include <opencv2/highgui.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/videoio.hpp>
#include "rknn_api.h"

struct Detection {
  int class_id;
  float score;
  cv::Rect box;
};

static std::vector<std::string> read_labels(const char* path) {
  std::ifstream file(path);
  std::vector<std::string> labels;
  std::string line;
  while (std::getline(file, line)) labels.push_back(line);
  return labels;
}

int main(int argc, char** argv) {
  if (argc != 3) {
    std::fprintf(stderr, "Usage: %s model.rknn labels.txt\n", argv[0]);
    return 1;
  }

  std::ifstream model_file(argv[1], std::ios::binary);
  if (!model_file) {
    std::fprintf(stderr, "Cannot open model: %s\n", argv[1]);
    return 1;
  }
  std::vector<char> model((std::istreambuf_iterator<char>(model_file)),
                          std::istreambuf_iterator<char>());
  const auto labels = read_labels(argv[2]);

  rknn_context context = 0;
  int ret = rknn_init(&context, model.data(), model.size(), 0, nullptr);
  if (ret != RKNN_SUCC) {
    std::fprintf(stderr, "rknn_init failed: %d\n", ret);
    return 1;
  }
  rknn_input_output_num count{};
  ret = rknn_query(context, RKNN_QUERY_IN_OUT_NUM, &count, sizeof(count));
  if (ret != RKNN_SUCC || count.n_input != 1 || count.n_output != 1) {
    std::fprintf(stderr, "Expected one input and one output; got %u and %u\n",
                 count.n_input, count.n_output);
    rknn_destroy(context);
    return 1;
  }
  rknn_tensor_attr output_attr{};
  output_attr.index = 0;
  ret = rknn_query(context, RKNN_QUERY_OUTPUT_ATTR, &output_attr,
                   sizeof(output_attr));
  if (ret != RKNN_SUCC || output_attr.n_elems != 25200 * 85) {
    std::fprintf(stderr, "Unexpected output shape, elements=%u, ret=%d\n",
                 output_attr.n_elems, ret);
    rknn_destroy(context);
    return 1;
  }
  rknn_tensor_attr input_attr{};
  input_attr.index = 0;
  ret = rknn_query(context, RKNN_QUERY_INPUT_ATTR, &input_attr,
                   sizeof(input_attr));
  if (ret != RKNN_SUCC || input_attr.n_elems != 640 * 640 * 3) {
    std::fprintf(stderr, "Unexpected input shape, elements=%u, ret=%d\n",
                 input_attr.n_elems, ret);
    rknn_destroy(context);
    return 1;
  }

  cv::VideoCapture camera("/dev/video9", cv::CAP_V4L2);
  if (!camera.isOpened()) {
    std::fprintf(stderr, "Cannot open /dev/video9\n");
    rknn_destroy(context);
    return 1;
  }
  camera.set(cv::CAP_PROP_FOURCC, cv::VideoWriter::fourcc('M', 'J', 'P', 'G'));
  camera.set(cv::CAP_PROP_FRAME_WIDTH, 640);
  camera.set(cv::CAP_PROP_FRAME_HEIGHT, 480);
  camera.set(cv::CAP_PROP_FPS, 60);

  cv::namedWindow("WEVST detection", cv::WINDOW_AUTOSIZE);
  cv::Mat frame, resized, rgb;
  std::vector<int8_t> quantized_input;
  auto last_report = std::chrono::steady_clock::now();
  int frames = 0;
  while (camera.read(frame)) {
    if (frame.empty()) continue;
    const auto frame_start = std::chrono::steady_clock::now();
    cv::resize(frame, resized, cv::Size(640, 640));
    cv::cvtColor(resized, rgb, cv::COLOR_BGR2RGB);
    const double preprocess_ms = std::chrono::duration<double, std::milli>(
                                     std::chrono::steady_clock::now() - frame_start)
                                     .count();
    rknn_input input{};
    input.index = 0;
    if (input_attr.type == RKNN_TENSOR_INT8) {
      quantized_input.resize(640 * 640 * 3);
      for (int i = 0; i < 640 * 640 * 3; ++i) {
        const float value = rgb.data[i] / 255.0f;
        quantized_input[i] = static_cast<int8_t>(std::lround(
            value / input_attr.scale + input_attr.zp));
      }
      input.buf = quantized_input.data();
      input.type = RKNN_TENSOR_INT8;
    } else {
      input.buf = rgb.data;
      input.type = RKNN_TENSOR_UINT8;
    }
    input.size = 640 * 640 * 3;
    input.fmt = RKNN_TENSOR_NHWC;
    const auto npu_start = std::chrono::steady_clock::now();
    ret = rknn_inputs_set(context, 1, &input);
    if (ret == RKNN_SUCC) ret = rknn_run(context, nullptr);
    rknn_output output{};
    output.want_float = 1;
    if (ret == RKNN_SUCC) ret = rknn_outputs_get(context, 1, &output, nullptr);
    if (ret != RKNN_SUCC) {
      std::fprintf(stderr, "Inference failed: %d\n", ret);
      break;
    }
    const double npu_ms = std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - npu_start)
                              .count();

    const float* values = static_cast<const float*>(output.buf);
    const float scale_x = static_cast<float>(frame.cols) / 640;
    const float scale_y = static_cast<float>(frame.rows) / 640;
    const auto post_start = std::chrono::steady_clock::now();
    std::vector<Detection> candidates;
    std::vector<cv::Rect> boxes;
    std::vector<float> scores;
    for (int i = 0; i < 25200; ++i) {
      const float* row = values + i * 85;
      if (row[4] < 0.25f) continue;
      int class_id = 0;
      for (int c = 1; c < 80; ++c)
        if (row[5 + c] > row[5 + class_id]) class_id = c;
      const float score = row[4] * row[5 + class_id];
      if (score < 0.25f) continue;
      const int x = static_cast<int>((row[0] - row[2] / 2) * scale_x);
      const int y = static_cast<int>((row[1] - row[3] / 2) * scale_y);
      const int w = static_cast<int>(row[2] * scale_x);
      const int h = static_cast<int>(row[3] * scale_y);
      boxes.emplace_back(x, y, w, h);
      scores.push_back(score);
      candidates.push_back({class_id, score, boxes.back()});
    }
    std::vector<int> kept;
    cv::dnn::NMSBoxes(boxes, scores, 0.25f, 0.45f, kept);
    const double postprocess_ms = std::chrono::duration<double, std::milli>(
                                      std::chrono::steady_clock::now() - post_start)
                                      .count();
    for (int index : kept) {
      const auto& item = candidates[index];
      const std::string name = item.class_id < static_cast<int>(labels.size())
                                   ? labels[item.class_id]
                                   : std::to_string(item.class_id);
      cv::rectangle(frame, item.box, cv::Scalar(0, 255, 0), 2);
      cv::putText(frame, name + " " + cv::format("%.2f", item.score),
                  item.box.tl(), cv::FONT_HERSHEY_SIMPLEX, 0.55,
                  cv::Scalar(0, 255, 0), 2);
    }
    rknn_outputs_release(context, 1, &output);

    ++frames;
    const auto now = std::chrono::steady_clock::now();
    const double elapsed = std::chrono::duration<double>(now - last_report).count();
    if (elapsed >= 1.0) {
      const double fps = frames / elapsed;
      cv::putText(frame, cv::format("pre %.1f  NPU %.1f  post %.1f ms  %.2f FPS",
                                   preprocess_ms, npu_ms, postprocess_ms, fps),
                  cv::Point(8, 24), cv::FONT_HERSHEY_SIMPLEX, 0.65,
                  cv::Scalar(0, 0, 255), 2);
      frames = 0;
      last_report = now;
    }
    cv::imshow("WEVST detection", frame);
    if ((cv::waitKey(1) & 0xff) == 'q') break;
  }

  camera.release();
  cv::destroyAllWindows();
  rknn_destroy(context);
  return 0;
}
