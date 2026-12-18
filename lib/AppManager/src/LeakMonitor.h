// LeakMonitor.h: compares internal free heap before an app starts and after
// it stops, and reports the difference as that app's leak (survey pathway 3).
//
// Idea credit (no code copied): Flipper Zero logs each app thread's
// "allocation balance" on exit as an error when it isn't zero
// (furi/core/thread.c:132-139 at 17eb22c, GPL-3.0).
//
// Limit: this sees the whole heap, so other tasks (Wi-Fi, timers) can move the
// number while the app runs. `slackBytes` absorbs that; per-task attribution
// with ESP-IDF heap task tracking (CONFIG_HEAP_TASK_TRACKING) comes when apps
// run in their own task.
#pragma once

#include <cstddef>
#include <cstdint>

#include "AppManager.h"
#include "MemoryGuard.h"

namespace appmgr {

struct LeakReport {
  const char* app = nullptr;
  size_t freeBefore = 0;
  size_t freeAfter = 0;
  long delta = 0;      // freeBefore - freeAfter; > 0 means memory not returned
  bool leaked = false; // delta > slackBytes
};

class LeakMonitor : public Observer {
 public:
  static constexpr size_t kMaxDepth = AppManager::kMaxDepth;

  explicit LeakMonitor(HeapProbe& probe, size_t slackBytes = 512)
      : probe_(probe), slack_(slackBytes) {}

  void beforeStart(const App& app) override;
  void afterStop(const App& app) override;

  const LeakReport& last() const { return last_; }
  uint32_t leaks() const { return leaks_; }

 private:
  HeapProbe& probe_;
  size_t slack_;
  // One "free before" per stack level; apps nest, so this is a stack too.
  size_t before_[kMaxDepth] = {};
  const App* who_[kMaxDepth] = {};
  size_t depth_ = 0;
  LeakReport last_{};
  uint32_t leaks_ = 0;
};

}  // namespace appmgr
