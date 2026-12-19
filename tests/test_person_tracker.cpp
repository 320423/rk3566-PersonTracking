#include "person_tracker.h"

#include <cassert>

namespace {
using Frame = std::vector<Detection>;

PersonTracker::Clock::time_point at(int ms) {
  return PersonTracker::Clock::time_point() + std::chrono::milliseconds(ms);
}

Detection person(int x, float score = 0.8f) {
  return {0, score, cv::Rect(x, 80, 100, 200)};
}

const cv::Size size(640, 480);

void weakAndMissingFrames() {
  PersonTracker tracker;
  Frame frame{person(50), {2, 0.95f, cv::Rect(50, 80, 100, 200)}};
  assert(tracker.update(frame, size, at(0)).empty());
  const auto id = frame[0].track_id;
  assert(id && !frame[1].track_id);
  frame = {person(60, 0.26f)};
  assert(tracker.update(frame, size, at(110)).empty());
  assert(frame[0].track_id == id && frame[0].score == 0.26f);
  assert(frame[0].box == person(60).box);
  frame = {person(70)};
  tracker.update(frame, size, at(220));
  frame.clear();
  auto missing = tracker.update(frame, size, at(335));
  assert(frame.empty() && missing.size() == 1 && missing[0].track_id == id);
  auto later = tracker.update(frame, size, at(450));
  assert(later.size() == 1 && later[0].box.x > missing[0].box.x);
  frame = {person(98, 0.31f)};
  assert(tracker.update(frame, size, at(555)).empty());
  assert(frame[0].track_id == id && frame[0].score == 0.31f);
  frame.clear();
  assert(tracker.update(frame, size, at(1055)).size() == 1);
  assert(tracker.update(frame, size, at(1056)).empty());
  frame = {person(98)};
  tracker.update(frame, size, at(1100));
  assert(frame[0].track_id && frame[0].track_id != id);
}

void tentativeTracksAndReset() {
  PersonTracker tracker;
  Frame frame{person(-15, 0.34f)};
  tracker.update(frame, size, at(0));
  assert(!frame[0].track_id);
  frame = {person(-15, 0.35f)};
  tracker.update(frame, size, at(100));
  const auto id = frame[0].track_id;
  assert(id);
  frame.clear();
  assert(tracker.update(frame, size, at(200)).empty());
  frame = {person(-15)};
  tracker.update(frame, size, at(300));
  const auto second = frame[0].track_id;
  assert(second && second != id);
  tracker.update(frame, size, at(400));
  frame.clear();
  auto missing = tracker.update(frame, size, at(500));
  assert(missing.size() == 1 && missing[0].box == cv::Rect(0, 80, 85, 200));
  assert(tracker.update(frame, {320, 240}, at(550)).empty());
  frame = {person(10)};
  tracker.update(frame, size, at(600));
  const auto third = frame[0].track_id;
  tracker.update(frame, size, at(1200));
  assert(frame[0].track_id != third);
}

void multiplePeople() {
  PersonTracker tracker;
  Frame frame{person(100), person(165)};
  tracker.update(frame, size, at(0));
  const auto left = frame[0].track_id, right = frame[1].track_id;
  assert(left && right && left != right);
  // x=115 与左侧更接近，但 x=70 只可能属于左侧。整体分配应同时保留两个编号。
  frame = {person(115), person(70)};
  tracker.update(frame, size, at(100));
  assert(frame[0].track_id == right && frame[1].track_id == left);
  frame = {person(50, 0.3f), person(400)};
  auto predicted = tracker.update(frame, size, at(200));
  assert(frame[0].track_id == left && frame[1].track_id != right);
  assert(predicted.size() == 1 && predicted[0].track_id == right);
  // 高分框优先，低分框即使重叠更好，也不能占用同一编号或自行建轨。
  frame = {person(50, 0.3f), person(30)};
  tracker.update(frame, size, at(300));
  assert(frame[1].track_id == left && !frame[0].track_id);
}
}  // namespace

int main() {
  weakAndMissingFrames();
  tentativeTracksAndReset();
  multiplePeople();
}
