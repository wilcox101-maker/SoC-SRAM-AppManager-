// EspRadioDriver.h: RadioDriver for Arduino-ESP32 3.3.x on the device.
//
// Read in arduino-esp32 at tag 3.3.13:
// - WiFi.mode(WIFI_STA) runs wifiLowLevelInit(); WiFi.mode(WIFI_OFF) runs
//   espWiFiStop() -> wifiLowLevelDeinit(), which destroys the netifs and calls
//   esp_wifi_deinit() (libraries/WiFi/src/WiFiGeneric.cpp:319, :602).
// - BLEDevice::deinit(false) stops and deinits the host stack and the
//   controller but keeps controller memory, so BLE can start again;
//   deinit(true) releases it for good (libraries/BLE/src/BLEDevice.cpp:1083).
//   We pass false so an app can be relaunched.
//
// - wifiLowLevelInit() overrides the sdkconfig buffer counts with its own
//   (static RX 4, dynamic RX 32, dynamic TX 32) unless
//   WiFi.useStaticBuffers(true) was called first (WiFiGeneric.cpp:280-287,
//   :232-243). Builds that set the counts in sdkconfig (the lean env) define
//   APPMGR_WIFI_SDKCONFIG_BUFFERS so those counts are the ones used.
// - A failed WiFi.mode() can leave esp_wifi_init() done but not started;
//   getMode() then says off (:715-718) and WiFi.mode(WIFI_OFF) returns true
//   without deinit. A failed BLEDevice::init() never sets `initialized`
//   (BLEDevice.cpp:288-448), so BLEDevice::deinit() does nothing (:1084-1086).
//   deinit() below therefore checks the driver itself and returns false if it
//   is still up, so RadioManager records DEINIT-FAILED instead of a clean off.
//
// Define APPMGR_NO_BLE to build without the BLE library.
#pragma once

#if defined(ARDUINO_ARCH_ESP32)

#include <WiFi.h>
#include <esp_wifi.h>
#ifndef APPMGR_NO_BLE
#include <BLEDevice.h>
#include <esp_bt.h>
#endif

#include "RadioManager.h"

namespace appmgr {

class EspRadioDriver : public RadioDriver {
 public:
  bool init(Radio r) override {
    if (r == Radio::Wifi) {
#ifdef APPMGR_WIFI_SDKCONFIG_BUFFERS
      WiFi.useStaticBuffers(true);  // use the sdkconfig counts, not Arduino's
#endif
      return WiFi.mode(WIFI_STA);
    }
#ifndef APPMGR_NO_BLE
    return BLEDevice::init("");
#else
    return false;
#endif
  }
  bool deinit(Radio r) override {
    if (r == Radio::Wifi) {
      WiFi.mode(WIFI_OFF);
      wifi_mode_t m;
      return esp_wifi_get_mode(&m) == ESP_ERR_WIFI_NOT_INIT;  // driver really gone
    }
#ifndef APPMGR_NO_BLE
    BLEDevice::deinit(false);
    // A half-way init can leave the controller up where BLEDevice can't see
    // it. Report it; tearing it down by hand (btStop(), esp32-hal-bt.c:149)
    // under a half-up host stack is not proven safe, so it waits for a bench.
    return !BLEDevice::getInitialized() && esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_IDLE;
#else
    return true;
#endif
  }
};

}  // namespace appmgr

#endif  // ARDUINO_ARCH_ESP32
