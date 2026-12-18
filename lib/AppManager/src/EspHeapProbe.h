// EspHeapProbe.h: HeapProbe backed by ESP-IDF heap_caps (device builds only).
#pragma once

#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>

#include "MemoryGuard.h"

namespace appmgr {

class EspHeapProbe : public HeapProbe {
 public:
  HeapSnapshot internal() override {
    constexpr uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    return {heap_caps_get_free_size(caps), heap_caps_get_largest_free_block(caps)};
  }
  HeapSnapshot dma() override {
    return {heap_caps_get_free_size(MALLOC_CAP_DMA), heap_caps_get_largest_free_block(MALLOC_CAP_DMA)};
  }
};

}  // namespace appmgr
#endif
