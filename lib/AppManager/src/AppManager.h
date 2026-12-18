// AppManager.h: a fixed-depth app stack. The core allocates nothing on the
// heap, so the launcher itself can't fragment memory.
#pragma once

#include <array>
#include <cstddef>

#include "App.h"
#include "AppArena.h"

namespace appmgr { class RadioManager; }

namespace appmgr {

enum class LaunchResult {
  Ok,
  StackFull,
  Refused,    // the admission check said no (design note Part B)
  ArenaUnavailable,  // needs an arena, but none is set, it's in use, or too small
  RadioUnavailable,  // needs a radio, but none is set or it would not come up (Part D)
  NullApp,
};

// Decides whether an app may start. The default allows everything; Part B
// replaces it with a heap-aware check.
class Admission {
 public:
  virtual ~Admission() = default;
  virtual bool allow(const AppManifest&) { return true; }
};

// Told about every launch and exit. LeakMonitor is one.
class Observer {
 public:
  virtual ~Observer() = default;
  virtual void beforeStart(const App&) {}
  virtual void afterStop(const App&) {}
};

class AppManager {
 public:
  static constexpr size_t kMaxDepth = 8;

  explicit AppManager(Admission* admission = nullptr, AppArena* arena = nullptr);

  void setObserver(Observer* o) { observer_ = o; }
  // Radios are brought up before an app that needs them starts and taken
  // down after the last such app stops (design note Part D).
  void setRadios(RadioManager* r) { radios_ = r; }

  LaunchResult push(App* app);
  // Pops the top app. The bottom (home) app is never popped.
  bool pop();
  void tick();

  App* top() const;
  size_t depth() const { return depth_; }
  // 0 if no arena is set. The recovery ladder uses these to tell a refusal
  // that a restart can fix from one it can't (design note Part F).
  size_t arenaCapacity() const;
  bool hasRadios() const { return radios_ != nullptr; }
  const ArenaEndReport& lastArenaReport() const { return lastArena_; }

 private:
  bool acquireRadios(const AppManifest& m, uint8_t& held);
  void releaseRadios(uint8_t held);

  Admission defaultAdmission_;
  Admission* admission_;
  Observer* observer_ = nullptr;
  AppArena* arena_ = nullptr;
  RadioManager* radios_ = nullptr;
  // Radios each stack level holds, as a bit mask (bit = Radio value).
  std::array<uint8_t, kMaxDepth> held_{};
  ArenaEndReport lastArena_{};
  std::array<App*, kMaxDepth> stack_{};
  size_t depth_ = 0;
};

}  // namespace appmgr
