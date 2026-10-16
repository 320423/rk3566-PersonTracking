#include <opencv2/highgui.hpp>
#include <opencv2/videoio.hpp>

#include <cstdio>

int main() {
  cv::VideoCapture camera("/dev/video9", cv::CAP_V4L2);
  if (!camera.isOpened()) {
    std::fprintf(stderr, "Cannot open /dev/video9\n");
    return 1;
  }

  camera.set(cv::CAP_PROP_FOURCC, cv::VideoWriter::fourcc('M', 'J', 'P', 'G'));
  camera.set(cv::CAP_PROP_FRAME_WIDTH, 640);
  camera.set(cv::CAP_PROP_FRAME_HEIGHT, 480);
  camera.set(cv::CAP_PROP_FPS, 60);

  cv::namedWindow("WEVST camera", cv::WINDOW_AUTOSIZE);
  cv::Mat frame;
  while (camera.read(frame)) {
    if (frame.empty()) continue;
    cv::imshow("WEVST camera", frame);
    if ((cv::waitKey(1) & 0xff) == 'q') break;
  }

  camera.release();
  cv::destroyAllWindows();
  return 0;
}
