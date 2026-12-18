#include <algorithm>
#include <cassert>
#include <cmath>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

#include "rknn_detector.h"

namespace {
std::vector<float> output_values[3];
int release_count = 0;
rknn_tensor_type input_type = RKNN_TENSOR_UINT8;
float input_scale = 1.0f / 255.0f;
int zero_point = -128;
std::vector<uchar> input_bytes;
}

extern "C" int rknn_init(rknn_context* context, void*, uint32_t, uint32_t,
                          rknn_init_extend*) {
  *context = 1;
  return RKNN_SUCC;
}

extern "C" int rknn_destroy(rknn_context) {
  return RKNN_SUCC;
}

extern "C" int rknn_query(rknn_context, rknn_query_cmd cmd, void* info, uint32_t) {
  if (cmd == RKNN_QUERY_IN_OUT_NUM) {
    auto* count = static_cast<rknn_input_output_num*>(info);
    count->n_input = 1;
    count->n_output = 3;
  } else {
    auto* attr = static_cast<rknn_tensor_attr*>(info);
    if (cmd == RKNN_QUERY_INPUT_ATTR) {
      attr->n_elems = 640 * 640 * 3;
      attr->type = input_type;
      attr->scale = input_scale;
      attr->zp = zero_point;
    } else if (cmd == RKNN_QUERY_OUTPUT_ATTR) {
      attr->n_dims = 4;
      attr->dims[1] = 255;
      attr->dims[2] = 1;
      attr->dims[3] = 1;
    }
  }
  return RKNN_SUCC;
}

extern "C" int rknn_inputs_set(rknn_context, uint32_t count, rknn_input inputs[]) {
  assert(count == 1 && inputs[0].fmt == RKNN_TENSOR_NHWC);
  assert(inputs[0].type == input_type && inputs[0].size == 640 * 640 * 3);
  const auto* data = static_cast<const uchar*>(inputs[0].buf);
  input_bytes.assign(data, data + inputs[0].size);
  return RKNN_SUCC;
}

extern "C" int rknn_run(rknn_context, rknn_run_extend*) {
  return RKNN_SUCC;
}

extern "C" int rknn_outputs_get(rknn_context, uint32_t, rknn_output outputs[],
                                 rknn_output_extend*) {
  for (int i = 0; i < 3; ++i) outputs[i].buf = output_values[i].data();
  return RKNN_SUCC;
}

extern "C" int rknn_outputs_release(rknn_context, uint32_t, rknn_output[]) {
  ++release_count;
  return RKNN_SUCC;
}

int main() {
  for (auto& values : output_values) values.assign(255, -100.0f);
  // 一格输出中只让第一个锚框的第 0 类达到检测阈值。
  for (int i = 0; i < 4; ++i) output_values[0][i] = 0.0f;
  output_values[0][4] = 10.0f;
  output_values[0][5] = 10.0f;

  RknnDetector detector;
  assert(detector.load("/dev/null", "/dev/null"));
  cv::Mat frame(480, 640, CV_8UC3, cv::Scalar(10, 20, 30));
  std::vector<Detection> detections;
  DetectTimings timings;
  assert(detector.detect(frame, detections, timings));
  assert(detections.size() == 1);
  assert(detections[0].class_id == 0);
  assert(detections[0].score > 0.99f);
  assert(detections[0].box == cv::Rect(315, 235, 10, 9));
  assert(timings.candidates == 1 && timings.kept == 1);
  assert(release_count == 1);
  assert(input_bytes[0] == 30 && input_bytes[1] == 20 && input_bytes[2] == 10);

  // 覆盖全部 256 个像素值和两种模型参数，逐字节比对原始逐像素量化公式。
  input_type = RKNN_TENSOR_INT8;
  cv::Mat ramp(640, 640, CV_8UC3);
  for (size_t i = 0; i < ramp.total() * 3; ++i) ramp.data[i] = static_cast<uchar>(i);
  for (auto params : {std::make_pair(1.0f / 255.0f, -128), std::make_pair(0.002f, -93)}) {
    input_scale = params.first;
    zero_point = params.second;
    RknnDetector quantized;
    assert(quantized.load("/dev/null", "/dev/null"));
    for (const cv::Mat& source : {ramp, frame}) {
      assert(quantized.detect(source, detections, timings));
      cv::Mat resized, rgb;
      cv::resize(source, resized, cv::Size(640, 640));
      cv::cvtColor(resized, rgb, cv::COLOR_BGR2RGB);
      for (size_t i = 0; i < input_bytes.size(); ++i) {
        const long value = std::lround((rgb.data[i] / 255.0f) / input_scale + zero_point);
        assert(input_bytes[i] == static_cast<uchar>(std::max(-128L, std::min(127L, value))));
      }
    }
  }
  return 0;
}
