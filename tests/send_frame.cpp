#include <cstdlib>
#include <fstream>
#include <iterator>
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
  return 0;
}
