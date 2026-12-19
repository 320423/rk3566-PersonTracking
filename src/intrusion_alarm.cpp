#include "intrusion_alarm.h"

namespace {
constexpr std::chrono::milliseconds kMaxGap(500);
constexpr std::chrono::milliseconds kDwell(500);
constexpr std::chrono::milliseconds kClearDelay(1000);
constexpr int kMinHits = 3;
}  // namespace

IntrusionAlarm::IntrusionAlarm(AlarmZone zone) {
  if (zone.validFor(false)) state_.config.zone = zone;
}

bool IntrusionAlarm::configure(const AlarmConfig& request) {
  auto& current = state_.config;
  // 两端同时操作时，过期的请求不能覆盖刚生效的开关或警戒区。
  if (request.revision != current.revision || !request.zone.validFor(request.enabled)) return false;
  if (current.enabled == request.enabled && current.zone == request.zone) return true;
  current = request;
  ++current.revision;
  visits_.clear();
  state_.active = false;
  return true;
}

cv::Point IntrusionAlarm::foot(const cv::Rect& box, cv::Size size) {
  const auto visible = box & cv::Rect(cv::Point(), size);
  if (visible.empty()) return {-1, -1};
  return {visible.x + visible.width / 2, visible.y + visible.height - 1};
}

void IntrusionAlarm::update(const std::vector<Detection>& detections,
                            cv::Size size, Clock::time_point now) {
  if (!state_.config.enabled) return;
  if (state_.active && now - last_confirmed_ >= kClearDelay) state_.active = false;
  for (auto it = visits_.begin(); it != visits_.end();) {
    if (now - it->second.last > kMaxGap) it = visits_.erase(it);
    else ++it;
  }
  // 只统计有编号的实测人员，预测框既不触发也不续期。
  const auto& zone = state_.config.zone;
  for (const auto& item : detections) {
    if (item.class_id != 0 || !item.track_id) continue;
    const auto point = foot(item.box, size);
    if (point.x * 1000 < zone.left * size.width || point.x * 1000 >= zone.right * size.width ||
        point.y * 1000 < zone.top * size.height || point.y * 1000 >= zone.bottom * size.height) {
      visits_.erase(item.track_id);
      continue;
    }
    auto& visit = visits_[item.track_id];
    if (visit.hits && visit.last == now) continue;
    if (!visit.hits) visit.first = now;
    visit.last = now;
    if (visit.hits < kMinHits) ++visit.hits;
    if (visit.hits >= kMinHits && now - visit.first >= kDwell) {
      last_confirmed_ = now;
      state_.active = true;
    }
  }
}
