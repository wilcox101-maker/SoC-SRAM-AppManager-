#include "AppManager.h"

#include "RadioManager.h"

namespace appmgr {

namespace {
uint8_t bit(Radio r) { return static_cast<uint8_t>(1u << static_cast<uint8_t>(r)); }
}  // namespace

AppManager::AppManager(Admission* admission, AppArena* arena)
    : admission_(admission != nullptr ? admission : &defaultAdmission_), arena_(arena) {}

bool AppManager::acquireRadios(const AppManifest& m, uint8_t& held) {
  held = 0;
  if (!m.needsWifi && !m.needsBle) return true;
  if (radios_ == nullptr) return false;
  const Radio wanted[] = {Radio::Wifi, Radio::Ble};
  const bool needs[] = {m.needsWifi, m.needsBle};
  for (size_t i = 0; i < 2; ++i) {
    if (!needs[i]) continue;
    if (radios_->acquire(wanted[i]) != RadioResult::Ok) {
      releaseRadios(held);  // all or nothing
      held = 0;
      return false;
    }
    held |= bit(wanted[i]);
  }
  return true;
}

void AppManager::releaseRadios(uint8_t held) {
  if (radios_ == nullptr) return;
  // Reverse order of acquire.
  if (held & bit(Radio::Ble)) radios_->release(Radio::Ble);
  if (held & bit(Radio::Wifi)) radios_->release(Radio::Wifi);
}

LaunchResult AppManager::push(App* app) {
  if (app == nullptr) return LaunchResult::NullApp;
  if (depth_ >= kMaxDepth) return LaunchResult::StackFull;
  const AppManifest m = app->manifest();
  const bool wantsArena = m.arenaBytes > 0;
  // One arena, one owner: the design keeps a single arena app in memory.
  if (wantsArena && (arena_ == nullptr || arena_->active() || m.arenaBytes > arena_->bytes()))
    return LaunchResult::ArenaUnavailable;
  if ((m.needsWifi || m.needsBle) && radios_ == nullptr) return LaunchResult::RadioUnavailable;
  if (!admission_->allow(m)) return LaunchResult::Refused;
  uint8_t held = 0;
  if (!acquireRadios(m, held)) return LaunchResult::RadioUnavailable;
  if (wantsArena) {
    if (!arena_->begin(app->name())) {
      releaseRadios(held);
      return LaunchResult::ArenaUnavailable;
    }
    app->arena_ = arena_;
  }
  if (depth_ > 0) stack_[depth_ - 1]->onSuspend();
  held_[depth_] = held;
  stack_[depth_++] = app;
  // The observer's bracket sits inside the radio bracket, so radio memory is
  // never counted as the app's leak.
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
  releaseRadios(held_[depth_]);
  held_[depth_] = 0;
  stack_[depth_ - 1]->onResume();
  return true;
}

void AppManager::tick() {
  if (depth_ > 0) stack_[depth_ - 1]->tick();
}

size_t AppManager::arenaCapacity() const { return arena_ != nullptr ? arena_->bytes() : 0; }

App* AppManager::top() const { return depth_ > 0 ? stack_[depth_ - 1] : nullptr; }

}  // namespace appmgr
