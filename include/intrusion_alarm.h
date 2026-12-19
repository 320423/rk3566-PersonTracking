#ifndef WEVST_INTRUSION_ALARM_H
#define WEVST_INTRUSION_ALARM_H

#include <chrono>
#include <cstdint>
#include <map>
#include <vector>

#include "detection.h"

// 以实际视频宽、高的千分比记录边界，两端缩放时无需换算屏幕分辨率。
struct AlarmZone {
  int left, top, right, bottom;
  // 协议和配置文件用四个零表示用户已清除区域，区别于首次启动的预设区域。
  bool empty() const { return left == 0 && top == 0 && right == 0 && bottom == 0; }
  bool valid() const {
    return left >= 0 && top >= 0 && right <= 1000 && bottom <= 1000 &&
           left < right && top < bottom && right - left >= 50 && bottom - top >= 50;
  }
  bool validFor(bool enabled) const { return valid() || (!enabled && empty()); }
  bool operator==(const AlarmZone& other) const {
    return left == other.left && top == other.top && right == other.right && bottom == other.bottom;
  }
};

struct AlarmConfig {
  uint32_t revision = 0;
  bool enabled = false;
  AlarmZone zone{200, 300, 800, 1000};
};

struct AlarmState {
  AlarmConfig config;
  bool active = false;
};

class IntrusionAlarm {
 public:
  using Clock = std::chrono::steady_clock;
  explicit IntrusionAlarm(AlarmZone zone = AlarmConfig().zone);
  const AlarmState& state() const { return state_; }
  bool configure(const AlarmConfig& request);
  void update(const std::vector<Detection>& detections, cv::Size size, Clock::time_point now);
  static cv::Point foot(const cv::Rect& box, cv::Size size);

 private:
  struct Visit {
    Clock::time_point first, last;
    int hits = 0;
  };
  std::map<uint64_t, Visit> visits_;
  Clock::time_point last_confirmed_;
  AlarmState state_;
};

#endif
