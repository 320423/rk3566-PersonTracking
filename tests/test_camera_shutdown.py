import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


class CameraShutdownTest(unittest.TestCase):
    def test_stop_wakes_waiter_before_capture_backend_returns(self):
        # 用阻塞的采集后端代替硬件；真正的 next()/stop()/线程同步仍执行生产代码。
        flags = subprocess.check_output(
            ["pkg-config", "--cflags", "--libs", "opencv4"], text=True
        ).split()
        with tempfile.TemporaryDirectory() as directory:
            stub = Path(directory) / "opencv2"
            stub.mkdir()
            (stub / "videoio.hpp").write_text('''#pragma once
#include <opencv2/core.hpp>
#include <condition_variable>
#include <mutex>
namespace fake {
struct State { std::mutex mutex; std::condition_variable changed;
               bool reading = false; bool release = false; };
inline State& state() { static State value; return value; }
}
namespace cv {
enum { CAP_V4L2, CAP_PROP_FOURCC, CAP_PROP_FRAME_WIDTH, CAP_PROP_FRAME_HEIGHT,
       CAP_PROP_FPS, CAP_PROP_CONVERT_RGB };
struct VideoWriter { static int fourcc(char, char, char, char) { return 0; } };
struct VideoCapture {
  bool open(const char*, int) { return true; }
  bool set(int, double) { return true; }
  void release() {}
  bool read(Mat&) {
    auto& state = fake::state();
    std::unique_lock<std::mutex> lock(state.mutex);
    state.reading = true;
    state.changed.notify_all();
    state.changed.wait(lock, [&] { return state.release; });
    return false;
  }
};
}
''')
            source = Path(directory) / "waiting.cpp"
            source.write_text('''#include "latest_frame_camera.h"
#include <cassert>
#include <chrono>
#include <future>
int main() {
  LatestFrameCamera camera;
  assert(camera.open("fake"));
  auto& state = fake::state();
  {
    std::unique_lock<std::mutex> lock(state.mutex);
    state.changed.wait(lock, [&] { return state.reading; });
  }
  auto waiter = std::async(std::launch::async, [&] {
    cv::Mat frame; std::vector<uchar> jpeg;
    return camera.next(frame, jpeg);
  });
  assert(waiter.wait_for(std::chrono::milliseconds(50)) == std::future_status::timeout);
  std::thread stop([&] { camera.stop(); });
  assert(waiter.wait_for(std::chrono::seconds(1)) == std::future_status::ready);
  assert(!waiter.get());
  {
    std::lock_guard<std::mutex> lock(state.mutex);
    state.release = true;
    state.changed.notify_all();
  }
  stop.join();
}
''')
            executable = Path(directory) / "waiting"
            subprocess.run(
                ["g++", "-std=c++11", "-pthread", "-I" + directory, "-Iinclude",
                 str(source), "src/latest_frame_camera.cpp", "-o", str(executable), *flags],
                cwd=ROOT, check=True, capture_output=True, text=True,
            )
            subprocess.run([str(executable)], check=True, timeout=4)

    def test_next_returns_when_camera_is_stopped_without_a_frame(self):
        flags = subprocess.check_output(
            ["pkg-config", "--cflags", "--libs", "opencv4"], text=True
        ).split()
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "shutdown.cpp"
            source.write_text('''#include "latest_frame_camera.h"
#include <cassert>
int main() {
  LatestFrameCamera camera;
  camera.stop();
  cv::Mat frame;
  std::vector<uchar> jpeg;
  assert(!camera.next(frame, jpeg));
}
''')
            executable = Path(directory) / "shutdown"
            subprocess.run(
                ["g++", "-std=c++11", "-pthread", "-Iinclude", str(source),
                 "src/latest_frame_camera.cpp", "-o", str(executable), *flags],
                cwd=ROOT, check=True, capture_output=True, text=True,
            )
            subprocess.run([str(executable)], check=True, timeout=2)
