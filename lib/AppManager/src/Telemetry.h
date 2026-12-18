// Telemetry.h: every out-of-memory event is visible with the numbers that
// explain it (design note Part E). Read-only: it never frees memory.
//
// Sources (ESP-IDF v5.5.6):
// - heap_caps_register_failed_alloc_callback(): the hook gets size, caps and
//   the heap API's own function name (components/heap/include/esp_heap_caps.h:
//   56-68). heap_caps.c:49-53 calls it from a HEAP_IRAM_ATTR function, so the
//   device hook (EspTelemetry.h) is IRAM_ATTR and only copies numbers here;
//   no logging, no allocation, no flash reads. The function name is the heap
//   API (`__func__` at heap_caps.c:88), not the caller, so it isn't kept.
// - heap_caps_monitor_local_minimum_free_size_start/stop(): a low-water mark
//   from "the moment this function is called"; only one can run at a time
//   (esp_heap_caps.h:253-273), so the outermost running app owns it.
// - uxTaskGetStackHighWaterMark(): StackType_t is uint8_t on Xtensa
//   (freertos/.../xtensa/include/freertos/portmacro.h:88-91), so it is bytes.
// - Log line fields follow bmorcelli/Launcher src/ram_profile.cpp:7-17 at
//   6760c7d (MIT): free, largest, internal, DMA.
// The ring lives in RTC no-init memory, like the Part F record, so the last
// events before a crash are still readable after it (Part E, Recover).
#pragma once

#include <cstddef>
#include <cstdint>

#include "AppManager.h"
#include "Recovery.h"

#if defined(__GNUC__)
#define APPMGR_ALWAYS_INLINE inline __attribute__((always_inline))
#else
#define APPMGR_ALWAYS_INLINE inline
#endif

namespace appmgr {

enum class EventKind : uint8_t {
  None = 0,
  AllocFailed,  // a = size, b = caps
  Session,      // a = low-water free (0 = not measured), b = stack high water, c = ms run
  Refused,      // a = LaunchResult, b = Rung
  Boot,         // a = ResetCause, b = BootMode, c = bad boots
};

const char* toString(EventKind k);

struct TelemetryEvent {
  static constexpr size_t kNameBytes = 12;
  uint32_t seq;
  uint32_t a, b, c;
  uint8_t kind;
  char app[kNameBytes];
};

struct TelemetryRing {
  static constexpr size_t kEvents = 16;
  uint32_t magic;
  uint32_t version;
  uint32_t nextSeq;       // seq of the next event; events are ev[seq % kEvents]
  uint32_t allocFailures; // since the ring was last reset
  TelemetryEvent ev[kEvents];
};

// Session measurements. EspTelemetry.h reads ESP-IDF; tests use a fake.
class SessionProbe {
 public:
  virtual ~SessionProbe() = default;
  virtual uint32_t nowMs() = 0;
  virtual bool startLowWater() = 0;  // false if one is already running
  virtual size_t lowWater() = 0;     // minimum free since start
  virtual void stopLowWater() = 0;
  virtual uint32_t stackHighWater() = 0;  // bytes, the calling task
};

class Telemetry : public Observer {
 public:
  Telemetry(TelemetryRing& ring, SessionProbe& probe) : ring_(ring), probe_(probe) {}

  // Call once at boot, after Recovery::onBoot(). Keeps the ring over a
  // restart or crash, clears it after power-on, an external reset or garbage.
  // Returns how many earlier events it kept.
  size_t onBoot(ResetCause cause, BootMode mode, uint8_t badBoots);

  // Called around every write. The device passes an IRAM critical section
  // (EspTelemetry.h) because the hook can run in any task.
  void setLock(void (*lock)(bool enter)) { lock_ = lock; }

  // The failed-allocation hook. Plain stores only, inlined into the IRAM hook.
  APPMGR_ALWAYS_INLINE void onAllocFailed(size_t size, uint32_t caps) {
    if (lock_ != nullptr) lock_(true);
    push(EventKind::AllocFailed, static_cast<uint32_t>(size), caps, 0, current_);
    ++ring_.allocFailures;
    if (lock_ != nullptr) lock_(false);
  }

  void refused(const App* app, LaunchResult r, Rung rung);

  void beforeStart(const App& app) override;
  void afterStop(const App& app) override;

  // Events from `fromSeq` on, oldest first (at most kEvents). Returns the
  // seq to pass next time.
  template <typename Fn>
  uint32_t forEachSince(uint32_t fromSeq, Fn fn) const {
    const uint32_t end = ring_.nextSeq;
    uint32_t s = end - fromSeq > TelemetryRing::kEvents ? end - TelemetryRing::kEvents : fromSeq;
    for (; s != end; ++s) {
      const TelemetryEvent& e = ring_.ev[s % TelemetryRing::kEvents];
      if (e.seq == s && e.kind != 0) fn(e);
    }
    return end;
  }

  uint32_t nextSeq() const { return ring_.nextSeq; }
  uint32_t allocFailures() const { return ring_.allocFailures; }
  uint32_t bootSeq() const { return bootSeq_; }  // first seq of this boot

 private:
  APPMGR_ALWAYS_INLINE void push(EventKind k, uint32_t a, uint32_t b, uint32_t c, const char* app) {
    const uint32_t s = ring_.nextSeq++;
    TelemetryEvent& e = ring_.ev[s % TelemetryRing::kEvents];
    e.kind = 0;  // half-written events read as empty
    e.seq = s;
    e.a = a;
    e.b = b;
    e.c = c;
    size_t i = 0;
    for (; app != nullptr && app[i] != '\0' && i + 1 < TelemetryEvent::kNameBytes; ++i) e.app[i] = app[i];
    for (; i < TelemetryEvent::kNameBytes; ++i) e.app[i] = '\0';
    e.kind = static_cast<uint8_t>(k);
  }

  static constexpr size_t kMaxDepth = AppManager::kMaxDepth;
  TelemetryRing& ring_;
  SessionProbe& probe_;
  // The running app's name, copied into RAM at start so the hook never reads
  // flash. Stack of names, one per level.
  char names_[kMaxDepth][TelemetryEvent::kNameBytes] = {};
  uint32_t startMs_[kMaxDepth] = {};
  size_t depth_ = 0;
  size_t monitorDepth_ = 0;  // depth+1 of the app that owns the low-water monitor, 0 = none
  const char* current_ = nullptr;
  uint32_t bootSeq_ = 0;
  void (*lock_)(bool) = nullptr;

  void locked(EventKind k, uint32_t a, uint32_t b, uint32_t c, const char* app) {
    if (lock_ != nullptr) lock_(true);
    push(k, a, b, c, app);
    if (lock_ != nullptr) lock_(false);
  }
};

// Fan-out so LeakMonitor and Telemetry can both watch AppManager.
class ObserverPair : public Observer {
 public:
  ObserverPair(Observer& first, Observer& second) : a_(first), b_(second) {}
  void beforeStart(const App& app) override {
    a_.beforeStart(app);
    b_.beforeStart(app);
  }
  void afterStop(const App& app) override {
    b_.afterStop(app);
    a_.afterStop(app);
  }

 private:
  Observer& a_;
  Observer& b_;
};

}  // namespace appmgr
