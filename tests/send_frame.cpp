#include <cstdlib>
#include <chrono>
#include <fstream>
#include <iterator>
#include <thread>
#include <vector>

#include <opencv2/core.hpp>

#include "receiver_client.h"

int main(int argc, char** argv) {
  if (argc != 3) return 2;

  ReceiverClient client;
  if (!client.connect_to("127.0.0.1", argv[1])) return 3;

  std::ifstream file(argv[2], std::ios::binary);
  std::vector<uchar> jpeg((std::istreambuf_iterator<char>(file)),
                           std::istreambuf_iterator<char>());
  std::vector<Detection> detections{{7, 0.875f, cv::Rect(1, 2, 3, 4)}};
  client.send_frame(42, jpeg, detections);
  detections = {{0, 0.31f, cv::Rect(5, 6, 7, 8)}};
  detections[0].track_id = 12;
  client.send_frame(43, jpeg, detections, {{9, cv::Rect(20, 30, 40, 50)}});
  AlarmState alarm;
  uint64_t frame_id = 44;
  for (int i = 0; i < 2000; ++i) {
    if (client.poll_alarm(alarm.config)) {
      alarm.active = alarm.config.enabled;
      ++alarm.config.revision;
      client.send_frame(frame_id++, jpeg, detections, {}, alarm);
      if (frame_id == 46) return 0;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return 4;
}
