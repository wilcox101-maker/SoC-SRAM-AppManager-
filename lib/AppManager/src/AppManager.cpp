#include "AppManager.h"

namespace appmgr {

AppManager::AppManager(Admission* admission)
    : admission_(admission != nullptr ? admission : &defaultAdmission_) {}

LaunchResult AppManager::push(App* app) {
  if (app == nullptr) return LaunchResult::NullApp;
  if (depth_ >= kMaxDepth) return LaunchResult::StackFull;
  if (!admission_->allow(app->manifest())) return LaunchResult::Refused;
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
  if (observer_ != nullptr) observer_->afterStop(*leaving);
  stack_[depth_ - 1]->onResume();
  return true;
}

void AppManager::tick() {
  if (depth_ > 0) stack_[depth_ - 1]->tick();
}

App* AppManager::top() const { return depth_ > 0 ? stack_[depth_ - 1] : nullptr; }

}  // namespace appmgr
