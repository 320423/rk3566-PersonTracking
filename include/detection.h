/****************************************************************************
*
*    detection.h：定义模块之间共用的检测结果和性能统计数据。
*    RKNN 检测器填写这些结构，主程序负责显示，网络模块负责发送。
*    本文件只描述数据，不执行推理、绘图或网络操作。
*
****************************************************************************/

#ifndef WEVST_DETECTION_H
#define WEVST_DETECTION_H

#include <cstddef>
#include <cstdint>

#include <opencv2/core.hpp>

// 一个 Detection 对应一个目标；坐标始终使用摄像头原始画面的像素单位。
struct Detection {
  Detection(int id, float confidence, cv::Rect rect)
      : class_id(id), score(confidence), box(rect) {}

  int class_id;  // 类别编号，对应标签文件的行号。
  float score;   // 目标概率与类别概率相乘后的置信度。
  cv::Rect box;  // 左上角 x/y 与宽高；由模型坐标缩放回原画面。
  uint64_t track_id = 0;  // 跟踪器填写，0 表示未关联。
};

// 只在已确认的人员轨迹漏检时产生，和本帧的真实检测分开传递。
struct PersonPrediction {
  uint64_t track_id;
  cv::Rect box;
};

// detect() 成功时填写这些指标，耗时单位为毫秒；主程序只负责显示和打印。
// = 0 是成员默认值，创建 DetectTimings 对象时无需逐项赋初值。
struct DetectTimings {
  double preprocess_ms = 0;
  double npu_ms = 0;
  double decode_ms = 0;
  double nms_ms = 0;
  double postprocess_ms = 0;
  size_t candidates = 0;
  size_t kept = 0;
};

#endif
