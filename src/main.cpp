#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <opencv2/highgui.hpp>
#include <opencv2/imgproc.hpp>

#include "latest_frame_camera.h"
#include "receiver_client.h"
#include "rknn_detector.h"

// main 只组织程序流程：初始化、逐帧处理、显示以及退出。
// 摄像头、检测、网络各自封装在独立类中；修改一个模块时先看对应文件。
// #include 引入声明；类的接口写在 .h，具体实现写在同名 .cpp。
// main 的 argc 是参数个数，argv 是参数数组；return 0 表示正常结束。
int main(int argc, char** argv) {
  // 参数有两种合法形式：模型+标签，或再加接收端主机与端口。
  if (argc != 3 && argc != 5) {
    std::fprintf(stderr, "Usage: %s model.rknn labels.txt [receiver_host receiver_port]\n", argv[0]);
    return 1;
  }

  // 局部对象离开 main 时会自动调用析构函数，关闭网络连接和 RKNN。
  ReceiverClient receiver;
  if (argc == 5 && !receiver.connect_to(argv[3], argv[4])) {
    std::fprintf(stderr, "Receiver %s:%s unavailable; running locally\n",
                 argv[3], argv[4]);
  }

  RknnDetector detector;
  if (!detector.load(argv[1], argv[2])) return 1;

  LatestFrameCamera camera;
  if (!camera.open("/dev/video9")) {
    std::fprintf(stderr, "Cannot open /dev/video9\n");
    return 1;
  }

  cv::namedWindow("WEVST detection", cv::WINDOW_AUTOSIZE);
  // cv::Mat 保存图像；steady_clock 用于计算处理速度，不受系统时间校准影响。
  cv::Mat frame;
  std::vector<uchar> jpeg;
  auto last_report = std::chrono::steady_clock::now();
  int frames = 0;
  uint64_t frame_id = 0;

  // next() 只取得最新一帧；检测慢于摄像头时不会积压旧画面。
  // while 条件为真时反复处理；break 退出循环，continue 跳到下一帧。
  while (camera.next(frame, jpeg)) {
    if (frame.empty()) continue;

    std::vector<Detection> detections;
    DetectTimings timings;
    // detect 将本帧的检测框和耗时写入这两个输出参数。
    if (!detector.detect(frame, detections, timings)) break;

    // 先发送原始 JPEG 与同帧检测结果；网页负责叠加，HDMI 在下面绘图。
    receiver.send_frame(frame_id, jpeg, detections);
    ++frame_id;

    // 检测器返回原始画面坐标，入口层负责把结果画到 HDMI 图像上。
    // const auto& 逐个引用结果，不复制整个 Detection 对象。
    for (const auto& item : detections) {
      const std::string name = detector.label(item.class_id);
      cv::rectangle(frame, item.box, cv::Scalar(0, 255, 0), 2);
      cv::putText(frame, name + " " + cv::format("%.2f", item.score),
                  item.box.tl(), cv::FONT_HERSHEY_SIMPLEX, 0.55,
                  cv::Scalar(0, 255, 0), 2);
    }

    ++frames;
    const auto now = std::chrono::steady_clock::now();
    // 每隔至少一秒统计一次 FPS；显示文字只在统计时叠加到当前帧。
    const double elapsed = std::chrono::duration<double>(now - last_report).count();
    if (elapsed >= 1.0) {
      const double fps = frames / elapsed;
      std::fprintf(stderr,
                   "[perf] pre=%.1fms npu=%.1fms decode=%.1fms nms=%.1fms post=%.1fms candidates=%zu kept=%zu fps=%.2f\n",
                   timings.preprocess_ms, timings.npu_ms, timings.decode_ms,
                   timings.nms_ms, timings.postprocess_ms, timings.candidates,
                   timings.kept, fps);
      cv::putText(frame, cv::format("pre %.1f  NPU %.1f  post %.1f ms  %.2f FPS",
                                   timings.preprocess_ms, timings.npu_ms,
                                   timings.postprocess_ms, fps),
                  cv::Point(8, 24), cv::FONT_HERSHEY_SIMPLEX, 0.65,
                  cv::Scalar(0, 0, 255), 2);
      frames = 0;
      last_report = now;
    }
    // imshow 更新窗口，waitKey 处理窗口事件并读取按键；按 q 退出。
    cv::imshow("WEVST detection", frame);
    if ((cv::waitKey(1) & 0xff) == 'q') break;
  }

  // 显式停止采集并关闭显示窗口；其他局部对象由析构函数释放资源。
  camera.stop();
  cv::destroyAllWindows();
  return 0;
}
