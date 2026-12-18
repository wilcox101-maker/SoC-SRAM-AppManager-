// Recovery.h: the recovery ladder (design note Part F). A bad state ends in a
// known-good state, never a loop of crashes.
//
// Rungs, in order:
//   1. refuse the launch (AppManager::push already does this)
//   2. release reservable banks (BankReleaser; Part A supplies one)
//   3. unwind the stack to the home app, which takes down the radios and the
//      arena that suspended apps were holding (Part D, Part C)
//   4. restart into the home screen with a reason flag, then start the app
//      that asked, once
//   5. after repeated bad boots, boot to safe mode with the numbers shown
//   6. an app too big for any arena runs as its own firmware image
//      (bmorcelli/Launcher src/idf/idf_update.cpp:334 at 6760c7d, MIT).
//      NOT implemented here: it writes an app partition, which is a device
//      write and the owner's decision.
//
// Sources (ESP-IDF v5.5.6, the IDF that pioarduino 55.03.313 ships,
// platform.json:60):
// - Reset causes: components/esp_system/include/esp_system.h:24-41
//   (esp_reset_reason_t), :85 (esp_reset_reason), :79 (esp_restart).
// - The record lives in RTC memory marked RTC_NOINIT_ATTR, which "will keep
//   its value after restart" (components/esp_common/include/esp_attr.h:
//   101-103). It is not kept over power-on, so a magic and a check value
//   decide whether it is valid.
// - Boot counting, idea only (no code copied): ESPHome safe_mode (C++ runtime
//   GPL-3.0), components/safe_mode/safe_mode.cpp:182-211 and :148-155 at
//   2009ff2: count boots in RTC memory, enter safe mode after N, clear the
//   count once the boot has run for a while (default 1 min, __init__.py:39).
#pragma once

#include <cstddef>
#include <cstdint>

#include "AppManager.h"

namespace appmgr {

// esp_reset_reason_t, folded to what the ladder needs. EspRecovery.h maps it.
enum class ResetCause : uint8_t {
  PowerOn,    // ESP_RST_POWERON: RTC memory is not valid
  External,   // EXT, USB, JTAG: a person or a host reset it; start clean
  Software,   // ESP_RST_SW: esp_restart()
  DeepSleep,  // ESP_RST_DEEPSLEEP: a planned wake
  Panic,      // PANIC, CPU_LOCKUP
  Watchdog,   // INT_WDT, TASK_WDT, WDT
  Brownout,   // BROWNOUT, PWR_GLITCH
  Other,      // UNKNOWN, SDIO, EFUSE
};

enum class RestartReason : uint8_t {
  None = 0,
  LaunchNeedsRestart,  // rung 4: an app could not start even on an empty stack
  LeakSlack,           // Part C: leaks above the slack; restart clean
  User,                // asked for from the UI
};

enum class BootMode : uint8_t {
  Normal,
  Resumed,   // our own restart; restartReason() and pendingApp() say why
  SafeMode,  // too many bad boots in a row: no pending app, no radios
};

const char* toString(ResetCause c);
const char* toString(RestartReason r);
const char* toString(BootMode m);

// Kept in RTC no-init memory on the device. Plain data, no constructor, so
// the C++ runtime never overwrites it at start-up.
struct RecoveryRecord {
  static constexpr size_t kNameBytes = 16;
  uint32_t magic;
  uint8_t version;
  uint8_t badBoots;  // boots in a row that ended badly (not yet stable)
  uint8_t reason;    // RestartReason the last run asked for
  uint8_t reserved;
  char pendingApp[kNameBytes];  // app to start after a rung-4 restart
  uint32_t check;
};

// Restarts the chip. EspRecovery.h calls esp_restart(); tests count calls.
class Restarter {
 public:
  virtual ~Restarter() = default;
  virtual void restart() = 0;
};

// Rung 2. Gives reservable memory back to the heap; true if it freed any.
class BankReleaser {
 public:
  virtual ~BankReleaser() = default;
  virtual bool releaseBanks() = 0;
};

struct RecoveryConfig {
  // Starting values. ESPHome uses 10 attempts because its safe mode is for
  // network recovery; here safe mode only shows numbers, so fail sooner.
  // Re-check on the bench.
  uint8_t safeModeAfter = 3;
  uint32_t stableAfterMs = 60 * 1000;  // ESPHome's default, __init__.py:39
};

class Recovery {
 public:
  Recovery(RecoveryRecord& record, Restarter& restarter, RecoveryConfig c = RecoveryConfig{});

  // Call once, first thing in setup().
  BootMode onBoot(ResetCause cause);
  // Call from loop(); after stableAfterMs the bad-boot count is cleared.
  void tick(uint32_t uptimeMs);

  // Writes the reason and, if given, the app to start next, then restarts.
  // On the device this does not return. Returns false (no restart) if the
  // name does not fit, or this boot already was a restart for the same app.
  bool requestRestart(RestartReason reason, const char* app = nullptr);
  // Part A: the boot reservations left the heap under its floors. Safe mode
  // for this boot only; the bad-boot count is not changed.
  void forceSafeMode() {
    mode_ = BootMode::SafeMode;
    pending_[0] = '\0';
  }

  BootMode mode() const { return mode_; }
  ResetCause cause() const { return cause_; }
  RestartReason restartReason() const { return reason_; }
  uint8_t badBoots() const { return badBoots_; }
  bool stable() const { return stable_; }
  // "" if none. Cleared by clearPendingApp() once it has been started.
  const char* pendingApp() const { return pending_; }
  void clearPendingApp() { pending_[0] = '\0'; }
  // True if this boot is a rung-4 restart made for `app`.
  bool resumedFor(const char* app) const;

  static bool valid(const RecoveryRecord& r);

 private:
  void save();

  RecoveryRecord& rec_;
  Restarter& restarter_;
  RecoveryConfig cfg_;
  BootMode mode_ = BootMode::Normal;
  ResetCause cause_ = ResetCause::PowerOn;
  RestartReason reason_ = RestartReason::None;
  uint8_t badBoots_ = 0;
  bool stable_ = false;
  char pending_[RecoveryRecord::kNameBytes] = {};
  char resumedFor_[RecoveryRecord::kNameBytes] = {};
};

enum class Rung : uint8_t {
  Launched,          // rung 1 passed: it fitted first time
  ReleasedBanks,     // started after rung 2
  UnwoundToHome,     // started after rung 3
  RestartRequested,  // rung 4: restart asked for (tests only; the device restarts)
  Refused,           // no rung helped, or none applies; the app did not start
};

const char* toString(Rung r);

struct LadderOutcome {
  LaunchResult first = LaunchResult::Ok;  // what the first try said
  LaunchResult last = LaunchResult::Ok;   // what the last try said
  Rung rung = Rung::Launched;
};

class RecoveryLadder {
 public:
  RecoveryLadder(AppManager& apps, Recovery& recovery, BankReleaser* banks = nullptr)
      : apps_(apps), recovery_(recovery), banks_(banks) {}

  LadderOutcome launch(App* app);

 private:
  AppManager& apps_;
  Recovery& recovery_;
  BankReleaser* banks_;
};

}  // namespace appmgr
