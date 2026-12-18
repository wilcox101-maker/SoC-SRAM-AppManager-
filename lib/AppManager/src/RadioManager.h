// RadioManager.h: AppManager owns the radios (design note Part D). Apps say in
// their manifest that they need Wi-Fi or BLE; AppManager brings the radio up
// before the app starts and takes it down after the last app that needs it
// stops. Apps never call WiFi.mode() or BLEDevice::init() themselves.
//
// Sequence, and where it comes from:
// - Check the largest DMA-capable block before touching the driver, because a
//   failed half-way init is what crashes (Bruce src/core/radio_mem.h:2-16 at
//   2b6ba4d, AGPL-3.0, idea only; no code copied).
// - On a failed init, deinit fully so no half-initialised driver is left
//   (same source, :9-13).
// - Log the internal heap before init, after init and after deinit, and flag a
//   deinit that does not give memory back within a slack (design note Part D,
//   Verify).
#pragma once

#include <cstddef>
#include <cstdint>

#include "MemoryGuard.h"

namespace appmgr {

enum class Radio : uint8_t { Wifi = 0, Ble = 1 };
constexpr size_t kRadioCount = 2;

const char* toString(Radio r);

// Brings a radio driver up and down. EspRadioDriver does it on the device;
// tests use a fake.
class RadioDriver {
 public:
  virtual ~RadioDriver() = default;
  virtual bool init(Radio r) = 0;
  // Must be safe to call on a driver that is only partly up.
  virtual bool deinit(Radio r) = 0;
};

// Starting values, the same floors MemoryGuard uses (Bruce radio_mem.h:24-35).
// Re-measure on the board.
struct RadioThresholds {
  size_t wifiDmaLargestBytes = 15 * 1024;
  size_t bleDmaLargestBytes = 48 * 1024;
  size_t deinitSlackBytes = 1024;  // allowed difference after a full on/off cycle
};

enum class RadioResult : uint8_t {
  Ok,           // radio up (or already up for another app)
  DmaTooSmall,  // largest DMA block under the floor; driver not touched
  InitFailed,   // driver refused; it was deinitialised again
};

const char* toString(RadioResult r);

// One on/off cycle of one radio, in internal free bytes.
struct RadioCycle {
  size_t freeBeforeInit = 0;
  size_t freeAfterInit = 0;
  size_t freeAfterDeinit = 0;
  long retained = 0;      // freeBeforeInit - freeAfterDeinit
  bool retainedTooMuch = false;  // retained > deinitSlackBytes
  bool deinitFailed = false;
};

class RadioManager {
 public:
  RadioManager(RadioDriver& driver, HeapProbe& probe, RadioThresholds t = RadioThresholds{});

  // Reference counted: the first acquire brings the radio up, the matching
  // last release takes it down.
  RadioResult acquire(Radio r);
  void release(Radio r);

  bool on(Radio r) const { return users_[idx(r)] > 0; }
  uint8_t users(Radio r) const { return users_[idx(r)]; }
  const RadioCycle& lastCycle(Radio r) const { return cycle_[idx(r)]; }
  size_t lastAvailableDma() const { return lastDma_; }

 private:
  static size_t idx(Radio r) { return static_cast<size_t>(r); }
  size_t floorFor(Radio r) const;

  RadioDriver& driver_;
  HeapProbe& probe_;
  RadioThresholds t_;
  uint8_t users_[kRadioCount] = {};
  RadioCycle cycle_[kRadioCount] = {};
  size_t lastDma_ = 0;
};

}  // namespace appmgr
