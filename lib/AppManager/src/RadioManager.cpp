#include "RadioManager.h"

namespace appmgr {

const char* toString(Radio r) { return r == Radio::Wifi ? "wifi" : "ble"; }

const char* toString(RadioResult r) {
  switch (r) {
    case RadioResult::Ok: return "ok";
    case RadioResult::DmaTooSmall: return "dma-too-small";
    case RadioResult::InitFailed: return "init-failed";
  }
  return "?";
}

RadioManager::RadioManager(RadioDriver& driver, HeapProbe& probe, RadioThresholds t)
    : driver_(driver), probe_(probe), t_(t) {}

size_t RadioManager::floorFor(Radio r) const {
  return r == Radio::Wifi ? t_.wifiDmaLargestBytes : t_.bleDmaLargestBytes;
}

RadioResult RadioManager::acquire(Radio r) {
  const size_t i = idx(r);
  if (users_[i] > 0) {
    ++users_[i];
    return RadioResult::Ok;
  }
  lastDma_ = probe_.dma().largestBlock;
  if (lastDma_ < floorFor(r)) return RadioResult::DmaTooSmall;

  RadioCycle c{};
  c.freeBeforeInit = probe_.internal().freeBytes;
  if (!driver_.init(r)) {
    // Never leave a half-initialised driver behind; record whether the
    // teardown worked so a stuck driver shows in the [radio] line.
    c.deinitFailed = !driver_.deinit(r);
    c.freeAfterDeinit = probe_.internal().freeBytes;
    c.retained = static_cast<long>(c.freeBeforeInit) - static_cast<long>(c.freeAfterDeinit);
    c.retainedTooMuch = c.retained > static_cast<long>(t_.deinitSlackBytes);
    cycle_[i] = c;
    return RadioResult::InitFailed;
  }
  c.freeAfterInit = probe_.internal().freeBytes;
  cycle_[i] = c;
  users_[i] = 1;
  return RadioResult::Ok;
}

void RadioManager::release(Radio r) {
  const size_t i = idx(r);
  if (users_[i] == 0) return;
  if (--users_[i] > 0) return;
  RadioCycle& c = cycle_[i];
  c.deinitFailed = !driver_.deinit(r);
  c.freeAfterDeinit = probe_.internal().freeBytes;
  c.retained = static_cast<long>(c.freeBeforeInit) - static_cast<long>(c.freeAfterDeinit);
  c.retainedTooMuch = c.retained > static_cast<long>(t_.deinitSlackBytes);
}

}  // namespace appmgr
