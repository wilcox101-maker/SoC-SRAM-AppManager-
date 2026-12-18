// EspRecovery.h: device glue for Recovery (design note Part F).
//
// ESP-IDF v5.5.6 components/esp_system/include/esp_system.h: esp_reset_reason_t
// at :24-41, esp_reset_reason() at :85, esp_restart() at :79 (does not return).
// Declare the record in the sketch as
//   RTC_NOINIT_ATTR appmgr::RecoveryRecord g_record;
// (esp_attr.h:101-103: kept "after restart", not after power-on).
#pragma once

#if defined(ESP_PLATFORM)
#include <esp_system.h>

#include "Recovery.h"

namespace appmgr {

inline ResetCause resetCauseFromEsp(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON: return ResetCause::PowerOn;
    case ESP_RST_EXT:
    case ESP_RST_USB:
    case ESP_RST_JTAG: return ResetCause::External;
    case ESP_RST_SW: return ResetCause::Software;
    case ESP_RST_DEEPSLEEP: return ResetCause::DeepSleep;
    case ESP_RST_PANIC:
    case ESP_RST_CPU_LOCKUP: return ResetCause::Panic;
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: return ResetCause::Watchdog;
    case ESP_RST_BROWNOUT:
    case ESP_RST_PWR_GLITCH: return ResetCause::Brownout;
    default: return ResetCause::Other;  // UNKNOWN, SDIO, EFUSE
  }
}

class EspRestarter : public Restarter {
 public:
  void restart() override { esp_restart(); }
};

}  // namespace appmgr
#endif
