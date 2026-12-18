#include "MemoryGuard.h"

#include <algorithm>

namespace appmgr {

const char* toString(RefuseReason r) {
  switch (r) {
    case RefuseReason::None: return "ok";
    case RefuseReason::LowFree: return "not enough free memory";
    case RefuseReason::Fragmented: return "memory too fragmented";
    case RefuseReason::WifiDma: return "not enough DMA memory for Wi-Fi";
    case RefuseReason::BleDma: return "not enough DMA memory for BLE";
    case RefuseReason::RecoveringFree: return "waiting for free memory to recover";
    case RefuseReason::RecoveringLargest: return "waiting for a large block to recover";
  }
  return "?";
}

MemoryGuard::MemoryGuard(HeapProbe& probe, GuardThresholds t) : probe_(probe), t_(t) {}

static Decision refuse(RefuseReason r, size_t needed, size_t available) {
  Decision d;
  d.allowed = false;
  d.reason = r;
  d.needed = needed;
  d.available = available;
  return d;
}

Decision MemoryGuard::check(const AppManifest& m) {
  const HeapSnapshot in = probe_.internal();

  if (recovering_) {
    if (in.freeBytes < t_.resumeFreeBytes)
      return refuse(RefuseReason::RecoveringFree, t_.resumeFreeBytes, in.freeBytes);
    if (in.largestBlock < t_.resumeLargestBytes)
      return refuse(RefuseReason::RecoveringLargest, t_.resumeLargestBytes, in.largestBlock);
  }

  // The app arena is a static block reserved at boot (memory_budget.h), not
  // shared heap, and AppManager::push already checks it against the arena's
  // size. So arenaBytes is not a shared-heap need; only the app's own task
  // stack and its biggest shared-heap allocation are.
  const size_t needFree = t_.pauseFreeBytes + m.stackBytes;
  if (in.freeBytes < needFree) return refuse(RefuseReason::LowFree, needFree, in.freeBytes);

  const size_t biggest = std::max<size_t>(m.largestBlockBytes, m.stackBytes);
  const size_t needLargest = t_.pauseLargestBytes + biggest;
  if (in.largestBlock < needLargest)
    return refuse(RefuseReason::Fragmented, needLargest, in.largestBlock);

  if (m.needsWifi || m.needsBle) {
    const HeapSnapshot dma = probe_.dma();
    if (m.needsWifi && dma.largestBlock < t_.wifiDmaLargestBytes)
      return refuse(RefuseReason::WifiDma, t_.wifiDmaLargestBytes, dma.largestBlock);
    if (m.needsBle && dma.largestBlock < t_.bleDmaLargestBytes)
      return refuse(RefuseReason::BleDma, t_.bleDmaLargestBytes, dma.largestBlock);
  }
  return Decision{};
}

bool MemoryGuard::allow(const AppManifest& m) {
  last_ = check(m);
  if (last_.allowed) {
    recovering_ = false;
  } else {
    // A heap-shortage refusal arms the hysteresis; radio refusals don't,
    // since freeing a radio is a separate step (design note Part D).
    if (last_.reason == RefuseReason::LowFree || last_.reason == RefuseReason::Fragmented)
      recovering_ = true;
    if (refusals_ != UINT32_MAX) ++refusals_;
  }
  return last_.allowed;
}

}  // namespace appmgr
