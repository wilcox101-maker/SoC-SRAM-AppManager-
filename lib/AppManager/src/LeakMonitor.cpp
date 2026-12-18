#include "LeakMonitor.h"

namespace appmgr {

void LeakMonitor::beforeStart(const App& app) {
  if (depth_ >= kMaxDepth) return;
  before_[depth_] = probe_.internal().freeBytes;
  who_[depth_] = &app;
  ++depth_;
}

void LeakMonitor::afterStop(const App& app) {
  if (depth_ == 0 || who_[depth_ - 1] != &app) return;  // not ours; ignore
  --depth_;
  const size_t after = probe_.internal().freeBytes;
  last_.app = app.name();
  last_.freeBefore = before_[depth_];
  last_.freeAfter = after;
  last_.delta = static_cast<long>(before_[depth_]) - static_cast<long>(after);
  last_.leaked = last_.delta > static_cast<long>(slack_);
  if (last_.leaked && leaks_ != UINT32_MAX) ++leaks_;
}

}  // namespace appmgr
