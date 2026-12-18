// App.h: the base class every AppManager app derives from.
#pragma once

#include <cstddef>
#include <cstdint>

namespace appmgr {

class AppArena;

// What an app needs before it may start. Read by the admission check
// (design note Part B) and by the arena (Part C). Values are bytes.
struct AppManifest {
  size_t arenaBytes = 0;        // private arena the app needs (Part C)
  size_t largestBlockBytes = 0; // biggest single allocation it will make
  uint32_t stackBytes = 0;      // only if the app starts its own task
  bool needsWifi = false;
  bool needsBle = false;
  bool needsSd = false;
};

class App {
 public:
  virtual ~App() = default;

  virtual const char* name() const = 0;
  virtual AppManifest manifest() const { return AppManifest{}; }

  // Lifecycle, called only by AppManager.
  virtual void onStart() {}   // pushed onto the stack and now on top
  virtual void onSuspend() {} // another app was pushed above it
  virtual void onResume() {}  // the app above it was popped
  virtual void onStop() {}    // popped; must release everything it owns
  virtual void tick() {}      // called while on top of the stack

  // The app's private arena while it runs, if its manifest asked for one.
  AppArena* arena() const { return arena_; }

 private:
  friend class AppManager;
  AppArena* arena_ = nullptr;
};

}  // namespace appmgr
