// MemoryGuard.h: admission check before an app starts (design note Part B).
//
// Idea credits (no code copied):
// - Hysteresis between a pause floor and a higher resume floor: ESP32 Marauder
//   MemoryGuard (MIT), esp32_marauder/MemoryGuard.{h,cpp} at 4a03269.
// - Gating radio start-up on the largest DMA-capable block, not total free:
//   Bruce src/core/radio_mem.h at 2b6ba4d (AGPL-3.0, idea only).
#pragma once

#include <cstddef>
#include <cstdint>

#include "AppManager.h"

namespace appmgr {

struct HeapSnapshot {
  size_t freeBytes = 0;
  size_t largestBlock = 0;
};

// Reads the heap. EspHeapProbe reads heap_caps on the device; tests use a fake.
class HeapProbe {
 public:
  virtual ~HeapProbe() = default;
  virtual HeapSnapshot internal() = 0;  // MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT
  virtual HeapSnapshot dma() = 0;       // MALLOC_CAP_DMA
};

// Starting values only. Marauder's defaults (MemoryGuard.h:12-16) and Bruce's
// radio floors (radio_mem.h:24-35); each must be re-measured on this board.
struct GuardThresholds {
  size_t pauseFreeBytes = 24 * 1024;
  size_t pauseLargestBytes = 8 * 1024;
  size_t resumeFreeBytes = 40 * 1024;
  size_t resumeLargestBytes = 12 * 1024;
  size_t wifiDmaLargestBytes = 15 * 1024;
  size_t bleDmaLargestBytes = 48 * 1024;
};

enum class RefuseReason : uint8_t {
  None,
  LowFree,         // total internal free under the floor plus the app's need
  Fragmented,      // largest internal block too small for the app's biggest allocation
  WifiDma,         // largest DMA block too small to start Wi-Fi
  BleDma,          // largest DMA block too small to start BLE
  RecoveringFree,  // refused earlier; free memory not back above the resume floor yet
  RecoveringLargest,
};

const char* toString(RefuseReason r);

struct Decision {
  bool allowed = true;
  RefuseReason reason = RefuseReason::None;
  size_t needed = 0;     // bytes the failing check wanted
  size_t available = 0;  // bytes it found
};

class MemoryGuard : public Admission {
 public:
  explicit MemoryGuard(HeapProbe& probe, GuardThresholds t = GuardThresholds{});

  bool allow(const AppManifest& m) override;

  const Decision& lastDecision() const { return last_; }
  uint32_t refusals() const { return refusals_; }
  bool recovering() const { return recovering_; }

 private:
  Decision check(const AppManifest& m);

  HeapProbe& probe_;
  GuardThresholds t_;
  Decision last_{};
  uint32_t refusals_ = 0;
  bool recovering_ = false;
};

}  // namespace appmgr
