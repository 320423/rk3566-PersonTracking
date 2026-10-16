// #include 引入库的声明；尖括号表示系统或第三方库，双引号表示工程自己的头文件。
// std:: 开头的是 C++ 标准库；cv:: 开头的是 OpenCV；rknn_ 开头的是 RKNN 接口。
// 阅读语法：分号结束一条语句，花括号包围一段代码，// 后面直到行末都是注释。
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cerrno>
#include <fstream>
#include <fcntl.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <string>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

#include <opencv2/dnn.hpp>
#include <opencv2/highgui.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/videoio.hpp>
#include "rknn_api.h"

// struct 把相关数据组合成一种类型；一个 Detection 就代表一个检测目标。
// cv::Rect 保存矩形的左上角坐标和宽高，坐标单位是原始摄像头画面的像素。
struct Detection {
  int class_id;
  float score;
  cv::Rect box;
};

// static 让这个辅助函数只在当前源码文件中使用；bool 表示返回成功或失败。
// fd 是网络连接编号；const void* 是指向任意只读字节数据的指针；size 是字节数。
// send() 一次可能只发送部分数据，因此循环发送直到全部完成。
static bool send_all(int fd, const void* data, size_t size) {
  // static_cast 把通用指针转换为字符指针，便于按字节向后移动。
  const char* ptr = static_cast<const char*>(data);
  while (size > 0) {
    const ssize_t sent = send(fd, ptr, size, MSG_NOSIGNAL);
    if (sent <= 0) return false;
    ptr += sent;
    size -= static_cast<size_t>(sent);
  }
  return true;
}

// const char* 表示以 \0 结尾的 C 风格字符串；函数返回网络连接编号。
// 返回 -1 表示连接失败。网络不可用时不要一直阻塞本地检测。
static int connect_tcp(const char* host, const char* port) {
  // {} 把结构体成员初始化为零；nullptr 表示空指针。
  addrinfo hints{}, *result = nullptr;
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  if (getaddrinfo(host, port, &hints, &result) != 0) return -1;
  int fd = -1;
  // for 从解析出的候选地址中逐个尝试；item = item->ai_next 指向下一个地址。
  for (addrinfo* item = result; item != nullptr; item = item->ai_next) {
    fd = socket(item->ai_family, item->ai_socktype, item->ai_protocol);
    if (fd < 0) continue;
    const int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0) {
      // 非阻塞连接配合 poll() 设置约一秒的等待上限。
      int connected = connect(fd, item->ai_addr, item->ai_addrlen) == 0;
      if (!connected && errno == EINPROGRESS) {
        pollfd waiter{fd, POLLOUT, 0};
        int error = 0;
        socklen_t error_size = sizeof(error);
        connected = poll(&waiter, 1, 1000) > 0 &&
                    getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &error_size) == 0 &&
                    error == 0;
      }
      if (connected && fcntl(fd, F_SETFL, flags) == 0) {
        timeval timeout{0, 500000};
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
        break;
      }
    }
    if (fd >= 0) close(fd);
    fd = -1;
  }
  freeaddrinfo(result);
  return fd;
}

// std::vector 是长度可变的数组；std::string 是字符串类型。
// 标签文件每行对应一个类别；行号就是 YOLO 输出的类别编号。
static std::vector<std::string> read_labels(const char* path) {
  std::ifstream file(path);
  std::vector<std::string> labels;
  std::string line;
  // getline 每次读取一行；push_back 把这一行追加到数组末尾。
  while (std::getline(file, line)) labels.push_back(line);
  return labels;
}

// main 是程序入口。argc 是命令行参数个数，argv 是参数字符串数组。
// 例如 ./camera_detect model.rknn labels.txt 中，argv[0] 是程序名。
int main(int argc, char** argv) {
  // 必须提供模型和标签文件；接收端地址与端口是可选参数。
  // if (...) 在条件成立时执行花括号中的代码；return 1 表示提前出错退出。
  if (argc != 3 && argc != 5) {
    std::fprintf(stderr, "Usage: %s model.rknn labels.txt [receiver_host receiver_port]\n", argv[0]);
    return 1;
  }

  // RKNN 从内存加载模型，因此先把整个模型文件读进内存。
  std::ifstream model_file(argv[1], std::ios::binary);
  if (!model_file) {
    std::fprintf(stderr, "Cannot open model: %s\n", argv[1]);
    return 1;
  }
  std::vector<char> model((std::istreambuf_iterator<char>(model_file)),
                          std::istreambuf_iterator<char>());
  // auto 让编译器推断类型；const 表示之后不能修改这个字符串数组。
  const auto labels = read_labels(argv[2]);
  int network_fd = -1;
  if (argc == 5) {
    network_fd = connect_tcp(argv[3], argv[4]);
    if (network_fd < 0) {
      std::fprintf(stderr, "Receiver %s:%s unavailable; running locally\n",
                   argv[3], argv[4]);
    }
  }

  // 初始化 RKNN，并检查模型输入、输出的数量和形状是否符合预期。
  rknn_context context = 0;
  // &context 传入变量地址，使 RKNN 函数能够写回创建的上下文编号。
  int ret = rknn_init(&context, model.data(), model.size(), 0, nullptr);
  if (ret != RKNN_SUCC) {
    std::fprintf(stderr, "rknn_init failed: %d\n", ret);
    return 1;
  }
  // {} 将整个结构体清零；随后通过 rknn_query 填入真实模型信息。
  rknn_input_output_num count{};
  ret = rknn_query(context, RKNN_QUERY_IN_OUT_NUM, &count, sizeof(count));
  if (ret != RKNN_SUCC || count.n_input != 1 || count.n_output != 3) {
    std::fprintf(stderr, "Expected one input and three outputs; got %u and %u\n",
                 count.n_input, count.n_output);
    rknn_destroy(context);
    return 1;
  }
  rknn_tensor_attr output_attr[3]{};
  for (int i = 0; i < 3; ++i) {
    output_attr[i].index = i;
    ret = rknn_query(context, RKNN_QUERY_OUTPUT_ATTR, &output_attr[i],
                     sizeof(output_attr[i]));
    if (ret != RKNN_SUCC || output_attr[i].n_dims != 4 ||
        output_attr[i].dims[1] != 255) {
      std::fprintf(stderr, "Unexpected output %d shape, ret=%d\n", i, ret);
      rknn_destroy(context);
      return 1;
    }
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

  // cv::VideoCapture 是 OpenCV 的摄像头对象；构造时指定设备和 V4L2 接口。
  // 打开 USB 摄像头，并请求 640x480 的 MJPEG 画面。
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
  // cv::Mat 保存图像数据；frame 是显示画面，resized/rgb 是模型输入的中间结果。
  cv::Mat frame, resized, rgb;
  // 两个线程会共用 latest_frame；互斥锁负责保护它，条件变量负责通知新帧到达。
  std::mutex capture_mutex;
  std::condition_variable capture_ready;
  cv::Mat latest_frame;
  bool frame_ready = false;
  bool capture_done = false;
  // atomic<bool> 可被两个线程安全地读写，用于通知采集线程停止。
  std::atomic<bool> capture_running{true};
  // 采集线程独立于推理循环，只保留最新画面，避免旧帧排队造成延迟。
  // [&] 是 lambda 捕获列表，表示按引用使用外层变量；花括号中是线程执行的代码。
  std::thread capture_thread([&] {
    cv::Mat captured;
    while (capture_running && camera.read(captured)) {
      if (captured.empty()) continue;
      {
        // lock_guard 在进入作用域时加锁，离开这对花括号时自动解锁。
        std::lock_guard<std::mutex> lock(capture_mutex);
        captured.copyTo(latest_frame);
        frame_ready = true;
      }
      capture_ready.notify_one();
    }
    {
      std::lock_guard<std::mutex> lock(capture_mutex);
      capture_done = true;
    }
    capture_ready.notify_one();
  });
  std::vector<int8_t> quantized_input;
  auto last_report = std::chrono::steady_clock::now();
  int frames = 0;
  // uint64_t 是固定宽度的无符号整数，用来给每一帧编号。
  uint64_t frame_id = 0;
  // 主循环每次处理一帧；break 会退出循环，continue 会跳到下一次循环。
  while (true) {
    // 等待新画面；复制共享画面时用互斥锁，避免两个线程同时读写。
    {
      // unique_lock 允许 wait() 暂时释放锁，让采集线程能够写入新画面。
      std::unique_lock<std::mutex> lock(capture_mutex);
      // [&] { ... } 是返回布尔值的 lambda；条件满足时 wait() 才继续。
      capture_ready.wait(lock, [&] { return frame_ready || capture_done; });
      if (!frame_ready && capture_done) break;
      latest_frame.copyTo(frame);
      frame_ready = false;
    }
    if (frame.empty()) continue;
    // 模型需要 640x640 的 RGB 图像，摄像头画面则是 BGR 格式。
    const auto frame_start = std::chrono::steady_clock::now();
    cv::resize(frame, resized, cv::Size(640, 640));
    cv::cvtColor(resized, rgb, cv::COLOR_BGR2RGB);
    const double preprocess_ms = std::chrono::duration<double, std::milli>(
                                     std::chrono::steady_clock::now() - frame_start)
                                     .count();
    rknn_input input{};
    input.index = 0;
    if (input_attr.type == RKNN_TENSOR_INT8) {
      // resize 调整数组长度，确保它能容纳 640x640x3 个像素通道。
      quantized_input.resize(640 * 640 * 3);
      for (int i = 0; i < 640 * 640 * 3; ++i) {
        // 按模型的量化参数把像素转换为 INT8；量化前先除以 255 归一化。
        const float normalized = static_cast<float>(rgb.data[i]) / 255.0f;
        const int value = static_cast<int>(std::lround(
            normalized / input_attr.scale + input_attr.zp));
        quantized_input[i] = static_cast<int8_t>(std::max(-128, std::min(127, value)));
      }
      input.buf = quantized_input.data();
      input.type = RKNN_TENSOR_INT8;
    } else {
      input.buf = rgb.data;
      input.type = RKNN_TENSOR_UINT8;
    }
    input.size = 640 * 640 * 3;
    input.fmt = RKNN_TENSOR_NHWC;
    // 送入一张图像，运行 NPU 推理，再取回三个输出特征图。
    const auto npu_start = std::chrono::steady_clock::now();
    ret = rknn_inputs_set(context, 1, &input);
    if (ret == RKNN_SUCC) ret = rknn_run(context, nullptr);
    rknn_output output[3]{};
    for (int i = 0; i < 3; ++i) output[i].want_float = 1;
    if (ret == RKNN_SUCC) ret = rknn_outputs_get(context, 3, output, nullptr);
    if (ret != RKNN_SUCC) {
      // 非零错误码表示推理失败；跳出循环后统一释放资源。
      std::fprintf(stderr, "Inference failed: %d\n", ret);
      break;
    }
    const double npu_ms = std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - npu_start)
                              .count();

    // 将模型 640x640 坐标中的检测框换算回摄像头画面坐标。
    const float scale_x = static_cast<float>(frame.cols) / 640;
    const float scale_y = static_cast<float>(frame.rows) / 640;
    const auto post_start = std::chrono::steady_clock::now();
    std::vector<Detection> candidates;
    std::vector<cv::Rect> boxes;
    std::vector<float> scores;
    const int anchors[3][3][2] = {{{10,13},{16,30},{33,23}},
                                   {{30,61},{62,45},{59,119}},
                                   {{116,90},{156,198},{373,326}}};
    // 这里的 lambda 接收一个 float，返回 sigmoid 变换后的概率值。
    auto sigmoid = [](float v) { return 1.0f / (1.0f + std::exp(-v)); };
    // YOLO 的三个输出特征图中，每个网格位置各有三个候选框。
    // 解码目标概率、类别概率和位置，得到初步检测结果。
    for (int head = 0; head < 3; ++head) {
      const int height = output_attr[head].dims[2];
      const int width = output_attr[head].dims[3];
      const float* values = static_cast<const float*>(output[head].buf);
      // at(channel, y, x) 根据通道和网格坐标读取模型输出的一个值。
      auto at = [&](int channel, int y, int x) {
        return values[(channel * height + y) * width + x];
      };
      for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
        for (int a = 0; a < 3; ++a) {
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
          const float cx = (sigmoid(at(base, y, x)) * 2.0f - 0.5f + x) * 640.0f / width;
          const float cy = (sigmoid(at(base + 1, y, x)) * 2.0f - 0.5f + y) * 640.0f / height;
          const float w = std::pow(sigmoid(at(base + 2, y, x)) * 2.0f, 2.0f) * anchors[head][a][0];
          const float h = std::pow(sigmoid(at(base + 3, y, x)) * 2.0f, 2.0f) * anchors[head][a][1];
          cv::Rect box(static_cast<int>((cx - w / 2) * scale_x),
                       static_cast<int>((cy - h / 2) * scale_y),
                       static_cast<int>(w * scale_x), static_cast<int>(h * scale_y));
          boxes.push_back(box);
          scores.push_back(score);
          // 花括号按 Detection 的成员顺序构造对象，再加入候选数组。
          candidates.push_back({class_id, score, box});
        }
      }
    }
    const double decode_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - post_start).count();
    std::vector<int> kept;
    // 用非极大值抑制去掉指向同一目标的重叠检测框。
    cv::dnn::NMSBoxes(boxes, scores, 0.25f, 0.45f, kept);
    const double nms_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - post_start).count() - decode_ms;
    const double postprocess_ms = std::chrono::duration<double, std::milli>(
                                      std::chrono::steady_clock::now() - post_start)
                                      .count();
    for (int index : kept) {
      // 范围 for：依次取出 kept 中的每个索引；const auto& 避免复制对象。
      const auto& item = candidates[index];
      const std::string name = item.class_id < static_cast<int>(labels.size())
                                   ? labels[item.class_id]
                                   : std::to_string(item.class_id);
      cv::rectangle(frame, item.box, cv::Scalar(0, 255, 0), 2);
      cv::putText(frame, name + " " + cv::format("%.2f", item.score),
                  item.box.tl(), cv::FONT_HERSHEY_SIMPLEX, 0.55,
                  cv::Scalar(0, 255, 0), 2);
    }

    // 网络数据依次为元数据长度、JSON 元数据、JPEG 图像字节。
    // 连接断开时只停止发送，板卡上的检测继续运行。
    if (network_fd >= 0) {
      // JPEG 压缩图像，减少通过网络传输的字节数。
      std::vector<uchar> jpeg;
      cv::imencode(".jpg", frame, jpeg, {cv::IMWRITE_JPEG_QUALITY, 65});
      std::string metadata = "{\"frame_id\":" + std::to_string(frame_id) +
          ",\"timestamp_ms\":" + std::to_string(
              std::chrono::duration_cast<std::chrono::milliseconds>(
                  std::chrono::system_clock::now().time_since_epoch()).count()) +
          ",\"jpeg_size\":" + std::to_string(jpeg.size()) + ",\"detections\":[";
      for (size_t i = 0; i < kept.size(); ++i) {
        const auto& item = candidates[kept[i]];
        if (i) metadata += ",";
        metadata += "{\"class_id\":" + std::to_string(item.class_id) +
                    ",\"score\":" + cv::format("%.4f", item.score) +
                    ",\"x\":" + std::to_string(item.box.x) +
                    ",\"y\":" + std::to_string(item.box.y) +
                    ",\"w\":" + std::to_string(item.box.width) +
                    ",\"h\":" + std::to_string(item.box.height) + "}";
      }
      metadata += "]}";
      // htonl 把 32 位长度转换为统一的网络字节序，接收端才能正确解读。
      const uint32_t metadata_size = htonl(static_cast<uint32_t>(metadata.size()));
      // || 表示“或”；前一步失败时不再继续发送后面的数据。
      if (!send_all(network_fd, &metadata_size, sizeof(metadata_size)) ||
          !send_all(network_fd, metadata.data(), metadata.size()) ||
          !send_all(network_fd, jpeg.data(), jpeg.size())) {
        std::fprintf(stderr, "Receiver disconnected; continuing locally\n");
        close(network_fd);
        network_fd = -1;
      }
    }
    ++frame_id;
    // RKNN 分配的输出缓冲区必须在本帧处理完后归还。
    rknn_outputs_release(context, 3, output);

    // 每秒统计一次性能；随后更新 HDMI 屏幕上的检测画面。
    ++frames;
    const auto now = std::chrono::steady_clock::now();
    const double elapsed = std::chrono::duration<double>(now - last_report).count();
    if (elapsed >= 1.0) {
      const double fps = frames / elapsed;
      std::fprintf(stderr,
                   "[perf] pre=%.1fms npu=%.1fms decode=%.1fms nms=%.1fms post=%.1fms candidates=%zu kept=%zu fps=%.2f\n",
                   preprocess_ms, npu_ms, decode_ms, nms_ms, postprocess_ms,
                   boxes.size(), kept.size(), fps);
      cv::putText(frame, cv::format("pre %.1f  NPU %.1f  post %.1f ms  %.2f FPS",
                                   preprocess_ms, npu_ms, postprocess_ms, fps),
                  cv::Point(8, 24), cv::FONT_HERSHEY_SIMPLEX, 0.65,
                  cv::Scalar(0, 0, 255), 2);
      frames = 0;
      last_report = now;
    }
    cv::imshow("WEVST detection", frame);
    // waitKey 让 OpenCV 处理窗口事件；按 q 退出主循环。
    if ((cv::waitKey(1) & 0xff) == 'q') break;
  }

  // 退出前先停止采集线程，再释放摄像头和 RKNN 资源。
  capture_running = false;
  capture_ready.notify_one();
  // join 等待采集线程真正结束，防止它继续使用已释放的摄像头。
  capture_thread.join();
  camera.release();
  cv::destroyAllWindows();
  rknn_destroy(context);
  if (network_fd >= 0) close(network_fd);
  // return 0 表示程序正常结束。
  return 0;
}
