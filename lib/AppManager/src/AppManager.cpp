#include "AppManager.h"

namespace appmgr {

AppManager::AppManager(Admission* admission, AppArena* arena)
    : admission_(admission != nullptr ? admission : &defaultAdmission_), arena_(arena) {}

LaunchResult AppManager::push(App* app) {
  if (app == nullptr) return LaunchResult::NullApp;
  if (depth_ >= kMaxDepth) return LaunchResult::StackFull;
  const AppManifest m = app->manifest();
  const bool wantsArena = m.arenaBytes > 0;
  // One arena, one owner: the design keeps a single arena app in memory.
  if (wantsArena && (arena_ == nullptr || arena_->active() || m.arenaBytes > arena_->bytes()))
    return LaunchResult::ArenaUnavailable;
  if (!admission_->allow(m)) return LaunchResult::Refused;
  if (wantsArena) {
    if (!arena_->begin(app->name())) return LaunchResult::ArenaUnavailable;
    app->arena_ = arena_;
  }
  if (depth_ > 0) stack_[depth_ - 1]->onSuspend();
  stack_[depth_++] = app;
  if (observer_ != nullptr) observer_->beforeStart(*app);
  app->onStart();
  return LaunchResult::Ok;
}

bool AppManager::pop() {
  if (depth_ <= 1) return false;
  App* leaving = stack_[--depth_];
  stack_[depth_] = nullptr;
  leaving->onStop();
  if (leaving->arena_ != nullptr) {
    lastArena_ = leaving->arena_->end();
    leaving->arena_ = nullptr;
  }
  if (observer_ != nullptr) observer_->afterStop(*leaving);
  stack_[depth_ - 1]->onResume();
  return true;
}

void AppManager::tick() {
  if (depth_ > 0) stack_[depth_ - 1]->tick();
}

App* AppManager::top() const { return depth_ > 0 ? stack_[depth_ - 1] : nullptr; }

}  // namespace appmgr
