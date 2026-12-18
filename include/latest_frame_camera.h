/****************************************************************************
*
*   latest_frame_camera.h：声明摄像头采集模块的对外接口。
*   打开 V4L2 设备后，后台线程持续读取画面；调用者通过 next() 取得最新帧。
*   线程同步和摄像头资源由 LatestFrameCamera 管理，实现在对应的 .cpp 文件中。
*
****************************************************************************/

#ifndef WEVST_LATEST_FRAME_CAMERA_H
#define WEVST_LATEST_FRAME_CAMERA_H

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

#include <opencv2/videoio.hpp>

// 后台线程持续采集，只向推理循环交付最新的一帧，避免推理慢时积压旧画面。
// class 的 public 部分供调用者使用，private 部分保存线程和共享数据。
class LatestFrameCamera {
 public:
  LatestFrameCamera() = default;
  // 析构函数在对象生命周期结束时自动运行，用来停止线程并释放摄像头。
  ~LatestFrameCamera();
  // 摄像头和线程都不能安全地复制；= delete 禁止编译器生成复制操作。
  LatestFrameCamera(const LatestFrameCamera&) = delete;
  LatestFrameCamera& operator=(const LatestFrameCamera&) = delete;

  // 打开 V4L2 设备并启动采集线程；失败返回 false。
  bool open(const char* device);
  // 同时返回原始 JPEG 和由它解码的图像，保证推理与传输来自同一帧。
  bool next(cv::Mat& frame, std::vector<uchar>& jpeg);
  // 停止采集线程，等待它退出，再释放设备；析构时也会调用。
  void stop();

 private:
  void capture_loop();

  cv::VideoCapture camera_;
  std::thread thread_;
  // mutex_ 同时保护 latest_jpeg_、frame_ready_ 和 done_。
  std::mutex mutex_;
  std::condition_variable ready_;
  std::vector<uchar> latest_jpeg_;
  bool frame_ready_ = false;  // 是否有尚未被主线程取走的画面。
  bool done_ = false;         // 采集线程是否已经退出。
  // atomic 允许采集线程和主线程安全地读写停止标志。
  std::atomic<bool> running_{false};
};

#endif
