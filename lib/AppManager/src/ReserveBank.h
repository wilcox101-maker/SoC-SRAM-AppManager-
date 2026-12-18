// ReserveBank.h: boot reservations (design note Part A). A bank of SRAM held
// out of the shared heap until the recovery ladder (Part F, rung 2) gives it
// to the heap so a radio can start. Sizes and sources: memory_budget.h.
#pragma once

#include <cstddef>
#include <cstdint>

#include "MemoryGuard.h"
#include "Recovery.h"
#include "memory_budget.h"

namespace appmgr {

// Adds memory to the shared heap. EspRegionAdder calls heap_caps_add_region();
// tests use a fake.
class RegionAdder {
 public:
  virtual ~RegionAdder() = default;
  virtual bool add(uintptr_t start, uintptr_t end) = 0;
};

class ReserveBank : public BankReleaser {
 public:
  ReserveBank(void* base, size_t bytes, RegionAdder& adder) : base_(base), bytes_(bytes), adder_(adder) {}

  // One way, until the next restart: the heap can't give a region back.
  bool releaseBanks() override;

  bool released() const { return released_; }
  const void* base() const { return base_; }
  size_t bytes() const { return bytes_; }

 private:
  void* base_;
  size_t bytes_;
  RegionAdder& adder_;
  bool released_ = false;
};

struct BootCheck {
  bool ok = true;
  bool internalLow = false;
  bool dmaLow = false;
  size_t internalFree = 0;
  size_t dmaLargest = 0;
};

// After the reservations: does the shared heap still meet its floors?
BootCheck checkBootBudget(HeapProbe& probe, const BootFloors& floors = BootFloors{});

}  // namespace appmgr
