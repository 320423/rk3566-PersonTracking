#include "receiver_client.h"

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <string>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>


namespace {
// 匿名命名空间内的辅助函数只在本源文件中可见。

// send() 可能只写入部分数据，所以必须持续发送直到缓冲区写完。
bool send_all(int fd, const void* data, size_t size) {
  // 转成 char* 后，每发送一部分就能把指针按字节向后移动。
  const char* ptr = static_cast<const char*>(data);
  while (size > 0) {
    // MSG_NOSIGNAL 防止对端断开时 SIGPIPE 直接终止板端进程。
    const ssize_t sent = send(fd, ptr, size, MSG_NOSIGNAL);
    if (sent <= 0) return false;
    ptr += sent;
    size -= static_cast<size_t>(sent);
  }
  return true;
}

int connect_tcp(const char* host, const char* port) {
  // 非阻塞连接与 poll() 限制等待时间，接收端不在线也可继续本地检测。
  addrinfo hints{}, *result = nullptr;
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  if (getaddrinfo(host, port, &hints, &result) != 0) return -1;
  int fd = -1;
  // 主机名可能对应多个地址；逐个尝试，成功后退出循环。
  for (addrinfo* item = result; item != nullptr; item = item->ai_next) {
    fd = socket(item->ai_family, item->ai_socktype, item->ai_protocol);
    if (fd < 0) continue;
    const int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0) {
      int connected = connect(fd, item->ai_addr, item->ai_addrlen) == 0;
      if (!connected && errno == EINPROGRESS) {
        // 非阻塞连接尚未完成：最多等 1 秒，并读取 SO_ERROR 判断结果。
        pollfd waiter{fd, POLLOUT, 0};
        int error = 0;
        socklen_t error_size = sizeof(error);
        connected = poll(&waiter, 1, 1000) > 0 &&
                    getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &error_size) == 0 &&
                    error == 0;
      }
      if (connected && fcntl(fd, F_SETFL, flags) == 0) {
        // 连上后恢复阻塞模式，并限制单次 send() 的最长等待时间。
        timeval timeout{0, 500000};
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
        break;
      }
    }
    if (fd >= 0) close(fd);
    fd = -1;
  }
  // getaddrinfo 分配的地址链表必须由 freeaddrinfo 释放。
  freeaddrinfo(result);
  return fd;
}

}  // namespace

ReceiverClient::~ReceiverClient() {
  if (fd_ >= 0) close(fd_);
}

bool ReceiverClient::connect_to(const char* host, const char* port) {
  // 重连前关闭旧连接；成员 fd_ 始终只保存当前连接。
  if (fd_ >= 0) close(fd_);
  fd_ = connect_tcp(host, port);
  return fd_ >= 0;
}

void ReceiverClient::send_frame(uint64_t frame_id, const std::vector<uchar>& jpeg,
                                const std::vector<Detection>& detections) {
  // 未连接时直接返回，调用者无需为本地运行写额外分支。
  if (fd_ < 0) return;

  // 摄像头 JPEG 不作修改；JSON 元数据与原始图像配套发送。
  std::string metadata = "{\"frame_id\":" + std::to_string(frame_id) +
      ",\"timestamp_ms\":" + std::to_string(
          std::chrono::duration_cast<std::chrono::milliseconds>(
              std::chrono::system_clock::now().time_since_epoch()).count()) +
      ",\"jpeg_size\":" + std::to_string(jpeg.size()) + ",\"detections\":[";
  // size_t 是容器下标类型；首项前不加逗号，后续项之间加逗号。
  for (size_t i = 0; i < detections.size(); ++i) {
    const auto& item = detections[i];
    if (i) metadata += ",";
    metadata += "{\"class_id\":" + std::to_string(item.class_id) +
                ",\"score\":" + cv::format("%.4f", item.score) +
                ",\"x\":" + std::to_string(item.box.x) +
                ",\"y\":" + std::to_string(item.box.y) +
                ",\"w\":" + std::to_string(item.box.width) +
                ",\"h\":" + std::to_string(item.box.height) + "}";
  }
  metadata += "]}";
  // 先发 4 字节 JSON 长度，再发 JSON，最后发 jpeg_size 指定的 JPEG 字节。
  // htonl 转换为网络字节序，Python 接收端用 struct.unpack("!I") 读取。
  const uint32_t metadata_size = htonl(static_cast<uint32_t>(metadata.size()));
  if (!send_all(fd_, &metadata_size, sizeof(metadata_size)) ||
      !send_all(fd_, metadata.data(), metadata.size()) ||
      !send_all(fd_, jpeg.data(), jpeg.size())) {
    // 任一段发送失败就关闭连接；下一帧将被 send_frame() 忽略。
    std::fprintf(stderr, "Receiver disconnected; continuing locally\n");
    close(fd_);
    fd_ = -1;
  }
}
