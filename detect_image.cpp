#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

#include <opencv2/dnn.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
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
  if (argc != 5) {
    std::fprintf(stderr, "Usage: %s model.rknn image.jpg labels.txt output.jpg\n", argv[0]);
    return 1;
  }

  std::ifstream model_file(argv[1], std::ios::binary);
  if (!model_file) {
    std::fprintf(stderr, "Cannot open model: %s\n", argv[1]);
    return 1;
  }
  std::vector<char> model((std::istreambuf_iterator<char>(model_file)),
                          std::istreambuf_iterator<char>());
  cv::Mat image = cv::imread(argv[2]);
  if (image.empty()) {
    std::fprintf(stderr, "Cannot open image: %s\n", argv[2]);
    return 1;
  }
  const auto labels = read_labels(argv[3]);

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
  if (ret != RKNN_SUCC) {
    std::fprintf(stderr, "Cannot query input attributes: %d\n", ret);
    rknn_destroy(context);
    return 1;
  }

  cv::Mat resized, rgb;
  cv::resize(image, resized, cv::Size(640, 640));
  cv::cvtColor(resized, rgb, cv::COLOR_BGR2RGB);
  std::vector<int8_t> quantized_input;
  rknn_input input{};
  input.index = 0;
  input.size = 640 * 640 * 3;
  if (input_attr.type == RKNN_TENSOR_INT8) {
    quantized_input.resize(input.size);
    for (size_t i = 0; i < input.size; ++i)
      quantized_input[i] = static_cast<int8_t>(std::lround(
          rgb.data[i] * input_attr.scale + input_attr.zp));
    input.buf = quantized_input.data();
    input.type = RKNN_TENSOR_INT8;
  } else {
    input.buf = rgb.data;
    input.type = RKNN_TENSOR_UINT8;
  }
  input.fmt = RKNN_TENSOR_NHWC;
  ret = rknn_inputs_set(context, 1, &input);
  if (ret == RKNN_SUCC) ret = rknn_run(context, nullptr);
  if (ret != RKNN_SUCC) {
    std::fprintf(stderr, "Inference failed: %d\n", ret);
    rknn_destroy(context);
    return 1;
  }
  rknn_output output{};
  output.want_float = 1;
  ret = rknn_outputs_get(context, 1, &output, nullptr);
  if (ret != RKNN_SUCC) {
    std::fprintf(stderr, "rknn_outputs_get failed: %d\n", ret);
    rknn_destroy(context);
    return 1;
  }

  const float* values = static_cast<const float*>(output.buf);
  const float scale_x = static_cast<float>(image.cols) / 640;
  const float scale_y = static_cast<float>(image.rows) / 640;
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
  std::printf("Detections: %zu\n", kept.size());
  for (int index : kept) {
    const auto& item = candidates[index];
    const std::string name = item.class_id < static_cast<int>(labels.size())
                                 ? labels[item.class_id] : std::to_string(item.class_id);
    std::printf("%s %.3f box=(%d,%d,%d,%d)\n", name.c_str(), item.score,
                item.box.x, item.box.y, item.box.width, item.box.height);
    cv::rectangle(image, item.box, cv::Scalar(0, 255, 0), 2);
    cv::putText(image, name, item.box.tl(), cv::FONT_HERSHEY_SIMPLEX, 0.6,
                cv::Scalar(0, 255, 0), 2);
  }
  const bool saved = cv::imwrite(argv[4], image);
  rknn_outputs_release(context, 1, &output);
  rknn_destroy(context);
  return saved ? 0 : 1;
}
