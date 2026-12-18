#include "latest_frame_camera.h"

#include <cstdio>
#include <opencv2/imgcodecs.hpp>

LatestFrameCamera::~LatestFrameCamera() {
  stop();
}

bool LatestFrameCamera::open(const char* device) {
  // :: 表示这里定义的是 LatestFrameCamera 类的 open 成员函数。
  if (!camera_.open(device, cv::CAP_V4L2)) return false;
  // 请求 MJPEG、640x480、60 FPS；实际格式仍以摄像头驱动支持为准。
  camera_.set(cv::CAP_PROP_FOURCC, cv::VideoWriter::fourcc('M', 'J', 'P', 'G'));
  camera_.set(cv::CAP_PROP_FRAME_WIDTH, 640);
  camera_.set(cv::CAP_PROP_FRAME_HEIGHT, 480);
  camera_.set(cv::CAP_PROP_FPS, 60);
  // 让 V4L2 返回摄像头的 MJPEG 字节，禁止后端自动解码。
  if (!camera_.set(cv::CAP_PROP_CONVERT_RGB, 0)) {
    std::fprintf(stderr, "Camera cannot provide native MJPEG packets\n");
    camera_.release();
    return false;
  }
  running_ = true;
  // 新线程执行 capture_loop；this 是当前对象的地址。
  thread_ = std::thread(&LatestFrameCamera::capture_loop, this);
  return true;
}

void LatestFrameCamera::capture_loop() {
  cv::Mat captured;
  // read() 从设备取帧；停止标志在另一个线程修改，因此使用 atomic<bool>。
  while (running_ && camera_.read(captured)) {
    if (captured.empty()) continue;
    if (captured.type() != CV_8UC1 || !captured.isContinuous() ||
        captured.total() < 2 || captured.data[0] != 0xff || captured.data[1] != 0xd8) {
      std::fprintf(stderr, "Expected native MJPEG; refusing to re-encode camera frames\n");
      break;
    }
    {
      // lock_guard 在作用域开始时加锁，离开花括号时自动解锁。
      std::lock_guard<std::mutex> lock(mutex_);
      // 驱动可能复用采集内存，只在这里保留一份独立的原始 JPEG。
      latest_jpeg_.assign(captured.data, captured.data + captured.total());
      frame_ready_ = true;
    }
    // 唤醒可能正在 next() 中等待画面的主线程。
    ready_.notify_one();
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    done_ = true;
  }
  // 即使读帧失败，也通知 next() 结束等待。
  ready_.notify_one();
}

bool LatestFrameCamera::next(cv::Mat& frame, std::vector<uchar>& jpeg) {
  // cv::Mat& 是引用：函数把新画面写入调用者传来的 frame。
  // wait 暂时释放锁，让采集线程写入；谓词可防止虚假唤醒。
  std::unique_lock<std::mutex> lock(mutex_);
  ready_.wait(lock, [&] { return frame_ready_ || done_ || !running_; });
  if (!running_) return false;
  // done_ 为真时仍可能剩下一帧，先交付该帧，再在下次调用返回 false。
  if (!frame_ready_ && done_) return false;
  // 交换缓冲区所有权，采集线程可立即复用上一帧的空间，不会覆盖正在发送的帧。
  jpeg.swap(latest_jpeg_);
  frame_ready_ = false;
  lock.unlock();
  // 仅解码主线程选中的最新帧；原始字节保持不变，直接用于网络传输。
  frame = cv::imdecode(jpeg, cv::IMREAD_COLOR);
  return true;
}

void LatestFrameCamera::stop() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    running_ = false;
  }
  ready_.notify_one();
  // join 等待采集线程结束，之后才能安全释放它正在使用的 camera_。
  if (thread_.joinable()) thread_.join();
  camera_.release();
}
