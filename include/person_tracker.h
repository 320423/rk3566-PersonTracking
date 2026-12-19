#ifndef WEVST_PERSON_TRACKER_H
#define WEVST_PERSON_TRACKER_H

#include <chrono>
#include <vector>

#include "detection.h"

// 单个摄像头对应一个跟踪器。时间取自采集线程交付画面的时刻。
class PersonTracker {
 public:
  using Clock = std::chrono::steady_clock;
  // 仅写入 detections 的 track_id，另行返回本帧漏检人员的预测框。
  std::vector<PersonPrediction> update(std::vector<Detection>& detections,
                                       cv::Size size, Clock::time_point now);

 private:
  struct Track {
    uint64_t id;
    Clock::time_point last_seen;
    cv::Vec4f position, velocity;  // 中心 x、中心 y、宽、高及其每秒变化量。
    float position_var, covariance, velocity_var;
    bool confirmed = false;

    Track(uint64_t id, const cv::Rect& box, Clock::time_point now);
    cv::Rect predict(float seconds);
    void observe(const cv::Rect& box, Clock::time_point now);
  };

  std::vector<Track> tracks_;
  uint64_t next_id_ = 1;
  cv::Size size_;
  Clock::time_point previous_;
};

#endif
