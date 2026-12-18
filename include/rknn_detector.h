/*****************************************************************************
*
*   rknn_detector.h：声明板端的 RKNN 目标检测模块。
*   load() 加载模型和标签，detect() 输出原画面坐标的检测框及耗时数据。
*   本模块依赖瑞芯微 rknn_api.h 和 OpenCV；推理与后处理实现在对应的 .cpp 文件中。
*
****************************************************************************/
#ifndef WEVST_RKNN_DETECTOR_H
#define WEVST_RKNN_DETECTOR_H

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include <opencv2/core.hpp>

#include "detection.h"
#include "rknn_api.h"

// 负责模型加载、NPU 推理、YOLO 解码和重叠框过滤。
// 对外只交付原始画面坐标的 Detection，不负责画框或发送网络数据。
class RknnDetector {
 public:
  RknnDetector() = default;
  // RKNN 上下文由本对象拥有，析构时统一释放。
  ~RknnDetector();
  // 上下文不能复制；否则两个对象会重复释放同一个 RKNN 资源。
  RknnDetector(const RknnDetector&) = delete;
  RknnDetector& operator=(const RknnDetector&) = delete;

  // 读取模型和标签，并检查其输入/输出形状；失败返回 false。
  // 标签文件每行一个类别，行号对应模型输出的类别编号。
  bool load(const char* model_path, const char* labels_path);
  // const cv::Mat& 表示只读引用：使用图像但不复制或修改它。
  // 非 const 引用是输出参数；成功时 detections 为过滤后的检测框。
  // 推理失败返回 false，调用者应结束处理循环。
  bool detect(const cv::Mat& frame, std::vector<Detection>& detections,
              DetectTimings& timings);
  // 将类别编号转成标签；标签文件缺少该编号时返回编号文字。
  // 末尾的 const 表示调用本函数不会修改检测器对象。
  std::string label(int class_id) const;

 private:
  rknn_context context_ = 0;  // 0 表示尚未创建 RKNN 上下文。
  // {} 将结构体初始化为零；查询模型后，这些成员保存实际张量信息。
  rknn_tensor_attr input_attr_{};
  rknn_tensor_attr output_attr_[3]{};
  // std::vector 是可变长数组；模型字节在 RKNN 上下文存续期间保留。
  std::vector<char> model_;
  std::vector<std::string> labels_;
  std::array<int8_t, 256> quantization_lut_{};
  cv::Mat resized_;      // 缩放后的 BGR 图像，帧间复用。
  cv::Mat model_input_;  // 连续的 RGB 输入，类型由模型决定。
};

#endif
