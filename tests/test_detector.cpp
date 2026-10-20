#include <cassert>
#include <cmath>
#include <vector>

#include "rknn_detector.h"

namespace {
std::vector<float> output_values[3];
int release_count = 0;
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
      attr->type = RKNN_TENSOR_UINT8;
    } else if (cmd == RKNN_QUERY_OUTPUT_ATTR) {
      attr->n_dims = 4;
      attr->dims[1] = 255;
      attr->dims[2] = 1;
      attr->dims[3] = 1;
    }
  }
  return RKNN_SUCC;
}

extern "C" int rknn_inputs_set(rknn_context, uint32_t, rknn_input[]) {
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
}
