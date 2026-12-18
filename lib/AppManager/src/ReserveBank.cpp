#include "ReserveBank.h"

namespace appmgr {

bool ReserveBank::releaseBanks() {
  if (released_ || base_ == nullptr || bytes_ == 0) return false;
  const auto start = reinterpret_cast<uintptr_t>(base_);
  if (!adder_.add(start, start + bytes_)) return false;
  released_ = true;
  return true;
}

BootCheck checkBootBudget(HeapProbe& probe, const BootFloors& floors) {
  BootCheck c;
  c.internalFree = probe.internal().freeBytes;
  c.dmaLargest = probe.dma().largestBlock;
  c.internalLow = c.internalFree < floors.internalFree;
  c.dmaLow = c.dmaLargest < floors.dmaLargest;
  c.ok = !c.internalLow && !c.dmaLow;
  return c;
}

}  // namespace appmgr
