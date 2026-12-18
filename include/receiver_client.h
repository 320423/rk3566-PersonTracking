/****************************************************************************
*
*   receiver_client.h：声明板端向接收端发送检测画面的 TCP 客户端。
*   对外提供连接和逐帧发送接口；数据格式为长度、JSON 元数据、JPEG 图像。
*   连接关闭后发送会跳过当前帧，不影响本地检测与显示。
*
****************************************************************************/
#ifndef WEVST_RECEIVER_CLIENT_H
#define WEVST_RECEIVER_CLIENT_H

#include <cstdint>
#include <vector>

#include <opencv2/core.hpp>

#include "detection.h"

// 只负责 TCP 连接和现有的“长度 + JSON + JPEG”帧协议。
// 断线后停止发送；检测与 HDMI 显示仍由主程序继续执行。
class ReceiverClient {
 public:
  ReceiverClient() = default;
  // 析构时关闭仍然打开的 socket。
  ~ReceiverClient();
  // 文件描述符只能由一个对象拥有，禁止复制以免重复 close()。
  ReceiverClient(const ReceiverClient&) = delete;
  ReceiverClient& operator=(const ReceiverClient&) = delete;

  // host 可以是 IP 或主机名；port 是端口字符串。连接失败返回 false。
  bool connect_to(const char* host, const char* port);
  bool is_connected() const { return fd_ >= 0; }
  // 原样发送摄像头 JPEG，并附带同一帧的检测框；不进行二次压缩。
  void send_frame(uint64_t frame_id, const std::vector<uchar>& jpeg,
                  const std::vector<Detection>& detections);

 private:
  // fd_ 是网络连接编号；-1 表示当前没有连接。
  int fd_ = -1;
};

#endif
