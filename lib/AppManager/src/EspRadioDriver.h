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
// Define APPMGR_NO_BLE to build without the BLE library.
#pragma once

#if defined(ARDUINO_ARCH_ESP32)

#include <WiFi.h>
#ifndef APPMGR_NO_BLE
#include <BLEDevice.h>
#endif

#include "RadioManager.h"

namespace appmgr {

class EspRadioDriver : public RadioDriver {
 public:
  bool init(Radio r) override {
    if (r == Radio::Wifi) return WiFi.mode(WIFI_STA);
#ifndef APPMGR_NO_BLE
    return BLEDevice::init("");
#else
    return false;
#endif
  }
  bool deinit(Radio r) override {
    if (r == Radio::Wifi) return WiFi.mode(WIFI_OFF);
#ifndef APPMGR_NO_BLE
    BLEDevice::deinit(false);
    return !BLEDevice::getInitialized();
#else
    return true;
#endif
  }
};

}  // namespace appmgr

#endif  // ARDUINO_ARCH_ESP32
