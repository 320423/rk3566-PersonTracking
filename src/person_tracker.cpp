#include "person_tracker.h"

#include <algorithm>
#include <limits>

namespace {
constexpr float kStartScore = 0.35f;
constexpr float kStrongIou = 0.30f;
constexpr float kWeakIou = 0.45f;
constexpr std::chrono::milliseconds kMaxGap(500);

cv::Vec4f measurement(const cv::Rect& box) {
  return cv::Vec4f(box.x + box.width * 0.5f, box.y + box.height * 0.5f,
                   box.width, box.height);
}

float iou(const cv::Rect& a, const cv::Rect& b) {
  const int intersection = (a & b).area();
  if (!intersection) return 0;
  return static_cast<float>(intersection) / (a.area() + b.area() - intersection);
}

// 匈牙利算法。行是轨迹，列是候选框，列数至少为行数。
// 下标 0 用于增广路径的起点，返回每一列对应的行号，0 表示未分配。
std::vector<int> assign(const std::vector<std::vector<float>>& cost) {
  const int rows = cost.size(), cols = cost.front().size();
  std::vector<float> u(rows + 1), v(cols + 1);
  std::vector<int> owner(cols + 1), from(cols + 1);
  for (int row = 1; row <= rows; ++row) {
    owner[0] = row;
    int col = 0;
    std::vector<float> best(cols + 1, std::numeric_limits<float>::infinity());
    std::vector<bool> used(cols + 1);
    do {
      used[col] = true;
      const int current = owner[col];
      int next = 0;
      float delta = std::numeric_limits<float>::infinity();
      for (int j = 1; j <= cols; ++j) {
        if (used[j]) continue;
        const float reduced = cost[current - 1][j - 1] - u[current] - v[j];
        if (reduced < best[j]) {
          best[j] = reduced;
          from[j] = col;
        }
        if (best[j] < delta) {
          delta = best[j];
          next = j;
        }
      }
      for (int j = 0; j <= cols; ++j) {
        if (used[j]) {
          u[owner[j]] += delta;
          v[j] -= delta;
        } else {
          best[j] -= delta;
        }
      }
      col = next;
    } while (owner[col]);
    do {
      const int prev = from[col];
      owner[col] = owner[prev];
      col = prev;
    } while (col);
  }
  return owner;
}
}  // namespace

// 匀速卡尔曼滤波。四个分量独立且采用相同的噪声模型，共用一个 2×2 协方差矩阵。
PersonTracker::Track::Track(uint64_t number, const cv::Rect& box, Clock::time_point now)
    : id(number), last_seen(now), position(measurement(box)), velocity(0, 0, 0, 0),
      position_var(0.01f * box.height * box.height), covariance(0),
      velocity_var(0.25f * box.height * box.height) {}

cv::Rect PersonTracker::Track::predict(float dt) {
  position += velocity * dt;
  position[2] = std::max(1.f, position[2]);
  position[3] = std::max(1.f, position[3]);
  const float scale = position[3] * position[3] * dt;
  position_var += dt * (2 * covariance + dt * velocity_var) + 0.04f * 0.04f * scale;
  covariance += dt * velocity_var;
  velocity_var += 0.15f * 0.15f * scale;
  return cv::Rect(cvRound(position[0] - position[2] * 0.5f),
                  cvRound(position[1] - position[3] * 0.5f),
                  cvRound(position[2]), cvRound(position[3]));
}

void PersonTracker::Track::observe(const cv::Rect& box, Clock::time_point now) {
  const float noise = 0.06f * position[3];
  const float variance = position_var + noise * noise;
  const float kp = position_var / variance, kv = covariance / variance;
  const cv::Vec4f residual = measurement(box) - position;
  position += residual * kp;
  velocity += residual * kv;
  velocity_var -= kv * covariance;
  position_var *= 1 - kp;
  covariance *= 1 - kp;
  last_seen = now;
  confirmed = true;
}

std::vector<PersonPrediction> PersonTracker::update(std::vector<Detection>& detections,
                                                   cv::Size size, Clock::time_point now) {
  if (size != size_ || now < previous_) tracks_.clear();
  const float dt = std::chrono::duration<float>(now - previous_).count();
  previous_ = now;
  size_ = size;
  const cv::Rect bounds(cv::Point(), size);
  std::vector<int> strong, weak;
  for (size_t j = 0; j < detections.size(); ++j) {
    auto& item = detections[j];
    item.track_id = 0;
    if (item.class_id != 0 || item.score < 0.25f || (item.box & bounds).empty()) continue;
    (item.score >= kStartScore ? strong : weak).push_back(j);
  }

  // 用最近一次真实观测计时，预测帧不能延长轨迹寿命。
  tracks_.erase(std::remove_if(tracks_.begin(), tracks_.end(), [&](const Track& track) {
    return now - track.last_seen > kMaxGap;
  }), tracks_.end());
  std::vector<cv::Rect> predicted;
  for (auto& track : tracks_) predicted.push_back(track.predict(dt));
  std::vector<bool> matched(tracks_.size());
  auto associate = [&](const std::vector<int>& choices, float gate) {
    if (choices.empty()) return;
    std::vector<int> active;
    for (size_t i = 0; i < tracks_.size(); ++i)
      if (!matched[i]) active.push_back(i);
    if (active.empty()) return;
    // 无效配对和空列的代价高于所有有效代价之和，优先匹配人数，再比较总 IoU。
    const float invalid = active.size() + 1;
    std::vector<std::vector<float>> cost(active.size(),
        std::vector<float>(std::max(active.size(), choices.size()), invalid));
    for (size_t i = 0; i < active.size(); ++i) {
      for (size_t j = 0; j < choices.size(); ++j) {
        const float overlap = iou(predicted[active[i]], detections[choices[j]].box);
        if (overlap >= gate) cost[i][j] = 1 - overlap;
      }
    }
    const auto owner = assign(cost);
    for (size_t j = 0; j < choices.size(); ++j) {
      const int row = owner[j + 1] - 1;
      if (row < 0 || cost[row][j] == invalid) continue;
      const int i = active[row];
      auto& item = detections[choices[j]];
      tracks_[i].observe(item.box, now);
      item.track_id = tracks_[i].id;
      matched[i] = true;
    }
  };
  // ByteTrack 的两阶段关联思路，低分框只能续接已有轨迹。
  associate(strong, kStrongIou);
  associate(weak, kWeakIou);

  std::vector<PersonPrediction> predictions;
  for (size_t i = 0; i < tracks_.size(); ++i) {
    if (matched[i] || !tracks_[i].confirmed) continue;
    const auto box = predicted[i] & bounds;
    // 同一位置已有人员实测框时，避免再画一个推测的重影。
    if (!box.empty() && std::none_of(detections.begin(), detections.end(), [&](const Detection& d) {
          return d.class_id == 0 && iou(box, d.box & bounds) >= kStrongIou;
        })) predictions.push_back({tracks_[i].id, box});
  }
  // 新轨迹必须在相邻两帧出现才能补框，单帧误检直接丢弃。
  tracks_.erase(std::remove_if(tracks_.begin(), tracks_.end(), [](const Track& track) {
    return !track.confirmed;
  }), tracks_.end());
  for (int j : strong) {
    if (detections[j].track_id) continue;
    detections[j].track_id = next_id_++;
    tracks_.emplace_back(detections[j].track_id, detections[j].box, now);
  }
  return predictions;
}
