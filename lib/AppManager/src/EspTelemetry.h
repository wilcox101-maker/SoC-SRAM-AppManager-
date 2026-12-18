// EspTelemetry.h: device glue for Telemetry (design note Part E).
// Declare the ring in the sketch as
//   RTC_NOINIT_ATTR appmgr::TelemetryRing g_ring;
// and call appmgr::installAllocFailedHook(g_telemetry) once in setup().
#pragma once

#if defined(ESP_PLATFORM)
#include <esp_attr.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "Telemetry.h"

namespace appmgr {

class EspSessionProbe : public SessionProbe {
 public:
  uint32_t nowMs() override { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }
  bool startLowWater() override { return heap_caps_monitor_local_minimum_free_size_start() == ESP_OK; }
  size_t lowWater() override { return heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); }
  void stopLowWater() override { heap_caps_monitor_local_minimum_free_size_stop(); }
  uint32_t stackHighWater() override { return uxTaskGetStackHighWaterMark(nullptr); }
};

namespace detail {
inline Telemetry* g_hookTarget = nullptr;
inline portMUX_TYPE g_telemetryMux = portMUX_INITIALIZER_UNLOCKED;

// heap_caps.c:49-53 calls the hook from IRAM code: keep this in IRAM and
// touch only RAM.
static IRAM_ATTR void telemetryLock(bool enter) {
  if (enter)
    portENTER_CRITICAL_SAFE(&g_telemetryMux);
  else
    portEXIT_CRITICAL_SAFE(&g_telemetryMux);
}
static IRAM_ATTR void allocFailedHook(size_t size, uint32_t caps, const char*) {
  if (g_hookTarget != nullptr) g_hookTarget->onAllocFailed(size, caps);
}
}  // namespace detail

inline bool installAllocFailedHook(Telemetry& t) {
  t.setLock(&detail::telemetryLock);
  detail::g_hookTarget = &t;
  return heap_caps_register_failed_alloc_callback(&detail::allocFailedHook) == ESP_OK;
}

}  // namespace appmgr
#endif
