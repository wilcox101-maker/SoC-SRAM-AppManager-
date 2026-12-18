// EspReserveBank.h: RegionAdder backed by heap_caps_add_region() (device only).
// ESP-IDF v5.5.6 components/heap/heap_caps_init.c:226-242: the region takes
// the caps of the SoC memory region its start address is in.
#pragma once

#if defined(ESP_PLATFORM)
#include <esp_heap_caps_init.h>

#include "ReserveBank.h"

namespace appmgr {

class EspRegionAdder : public RegionAdder {
 public:
  bool add(uintptr_t start, uintptr_t end) override {
    return heap_caps_add_region(static_cast<intptr_t>(start), static_cast<intptr_t>(end)) == ESP_OK;
  }
};

}  // namespace appmgr
#endif
