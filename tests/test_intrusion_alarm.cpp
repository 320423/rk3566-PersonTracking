#include "intrusion_alarm.h"

#include <cassert>

namespace {
using Clock = IntrusionAlarm::Clock;
constexpr int width = 640, height = 480;

Detection person(int id, int x = 320, int bottom = 300) {
  Detection result(0, 0.31f, {x - 50, bottom - 200, 100, 200});
  result.track_id = id;
  return result;
}

bool step(IntrusionAlarm& alarm, int ms, const std::vector<Detection>& frame) {
  alarm.update(frame, {width, height}, Clock::time_point() + std::chrono::milliseconds(ms));
  return alarm.state().active;
}
}  // namespace

int main() {
  IntrusionAlarm alarm;
  for (int t = 0; t <= 1000; t += 100) assert(!step(alarm, t, {person(1)}));
  AlarmConfig on;
  on.enabled = true;
  on.zone = {250, 500, 750, 800};
  assert(alarm.configure(on));
  assert(!alarm.configure(on));  // 过期版本
  auto bad = alarm.state().config;
  bad.zone = {0, 0, 49, 1000};
  assert(!alarm.configure(bad));
  bad.zone = {-1, 0, 1000, 1000};
  assert(!alarm.configure(bad));
  assert(alarm.state().config.zone == on.zone);

  // 框与区域有重叠但底边中点在外、其他类别、无编号人员都不能触发。
  auto vehicle = person(9);
  vehicle.class_id = 2;
  for (int t = 1100; t < 2100; t += 100)
    assert(!step(alarm, t, {person(1, 159), person(2, 480), person(3, 320, 400),
                            person(4, 320, 240), person(0), vehicle}));
  assert(!step(alarm, 2100, {person(1)}));
  assert(!step(alarm, 2300, {person(2)}));
  assert(!step(alarm, 2600, {person(1)}));  // 只有同一编号能累计
  assert(!step(alarm, 2700, {person(1, 100)}));  // 出区重置
  assert(!step(alarm, 2800, {person(1)}));
  assert(!step(alarm, 2950, {person(1)}));
  assert(!step(alarm, 3100, {person(1)}));
  assert(!step(alarm, 3300, {}));  // 仅预测期间没有实测，不启动警报
  assert(step(alarm, 3400, {person(1)}));
  assert(step(alarm, 3600, {person(1)}));
  assert(step(alarm, 4599, {}));
  assert(!step(alarm, 4600, {}));
  assert(!step(alarm, 4700, {person(1)}));
  assert(!step(alarm, 4900, {person(1)}));
  assert(!step(alarm, 5500, {person(1)}));  // 实测间隔太长
  assert(!step(alarm, 5700, {person(1)}));
  assert(step(alarm, 6000, {person(1)}));
  auto change = alarm.state().config;
  change.zone = {0, 0, 1000, 1000};
  assert(alarm.configure(change) && !alarm.state().active);
  assert(IntrusionAlarm::foot(person(3, 320, 500).box, {width, height}) == cv::Point(320, 479));
  assert(!step(alarm, 6100, {person(3, 320, 500)}));
  assert(!step(alarm, 6400, {person(3, 320, 500)}));
  assert(step(alarm, 6600, {person(3, 320, 500)}));
  auto off = alarm.state().config;
  off.enabled = false;
  assert(alarm.configure(off) && !alarm.state().active);
  assert(!step(alarm, 6700, {person(3)}));
  on = alarm.state().config;
  on.enabled = true;
  assert(alarm.configure(on) && !step(alarm, 6800, {person(3)}));
  assert(!step(alarm, 7100, {person(3)}));
  assert(step(alarm, 7400, {person(3)}));
  auto clear = alarm.state().config;
  clear.zone = {};
  assert(!alarm.configure(clear) && alarm.state().active);
  clear.enabled = false;
  assert(alarm.configure(clear) && !alarm.state().active);
  assert(!alarm.configure(clear));  // 清除后旧版本失效
  IntrusionAlarm restored(alarm.state().config.zone);
  assert(restored.state().config.zone.empty());
  on = restored.state().config;
  on.enabled = true;
  assert(!restored.configure(on));
  on.zone = {100, 100, 900, 900};
  assert(restored.configure(on));
  assert(!step(restored, 7500, {person(3)}));
}
