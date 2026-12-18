// Demo firmware for the Cardputer ADV: a home app on the AppManager stack
// that shows internal heap numbers. Not part of the library.
#include <M5Cardputer.h>
#include <esp_heap_caps.h>

#include "AppArena.h"
#include "AppManager.h"
#include "EspHeapProbe.h"
#include "EspRadioDriver.h"
#include "LeakMonitor.h"
#include "MemoryGuard.h"
#include "RadioManager.h"

namespace {

class HomeApp : public appmgr::App {
 public:
  const char* name() const override { return "Home"; }
  void onStart() override { draw(); }
  void onResume() override { draw(); }
  void tick() override {
    if (millis() - last_ > 1000) draw();
  }

 private:
  void draw() {
    last_ = millis();
    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    auto& d = M5Cardputer.Display;
    d.fillScreen(TFT_BLACK);
    d.setCursor(0, 0);
    d.printf("AppManager\n");
    d.printf("free    %6u\n", static_cast<unsigned>(heap_caps_get_free_size(caps)));
    d.printf("largest %6u\n", static_cast<unsigned>(heap_caps_get_largest_free_block(caps)));
    d.printf("min     %6u\n", static_cast<unsigned>(heap_caps_get_minimum_free_size(caps)));
    d.printf("dma lg  %6u\n", static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_DMA)));
  }
  uint32_t last_ = 0;
};

HomeApp g_home;

// Bench app for the Validator: needs one radio and does nothing else, so
// pushing and popping it is a clean radio on/off cycle (design note Part D).
class RadioBenchApp : public appmgr::App {
 public:
  RadioBenchApp(const char* n, bool wifi) : n_(n), wifi_(wifi) {}
  const char* name() const override { return n_; }
  appmgr::AppManifest manifest() const override {
    appmgr::AppManifest m;
    m.needsWifi = wifi_;
    m.needsBle = !wifi_;
    return m;
  }
  void onStart() override {
    auto& d = M5Cardputer.Display;
    d.fillScreen(TFT_BLACK);
    d.setCursor(0, 0);
    d.printf("%s up\nany key: off\n", n_);
  }

 private:
  const char* n_;
  bool wifi_;
};

RadioBenchApp g_wifiBench("wifi", true);
RadioBenchApp g_bleBench("ble", false);

// Per-app arena, reserved at link time in .bss so the boot heap never has it
// to fragment (design Parts A and C). Size is a starting value to measure.
#ifndef APPMGR_ARENA_BYTES
#define APPMGR_ARENA_BYTES (48 * 1024)
#endif
alignas(16) uint8_t g_arenaMem[APPMGR_ARENA_BYTES];
appmgr::AppArena g_arena(g_arenaMem, sizeof g_arenaMem);
appmgr::EspHeapProbe g_probe;
appmgr::MemoryGuard g_guard(g_probe);
appmgr::AppManager g_apps(&g_guard, &g_arena);
appmgr::LeakMonitor g_leaks(g_probe);
appmgr::EspRadioDriver g_radioDriver;
appmgr::RadioManager g_radios(g_radioDriver, g_probe);

}  // namespace

void logHeap(const char* tag) {
  const uint32_t in = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
  Serial.printf("[heap] %s free=%u largest=%u min=%u dma_free=%u dma_largest=%u\n", tag,
                static_cast<unsigned>(heap_caps_get_free_size(in)),
                static_cast<unsigned>(heap_caps_get_largest_free_block(in)),
                static_cast<unsigned>(heap_caps_get_minimum_free_size(in)),
                static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_DMA)),
                static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_DMA)));
}

void logRadio(appmgr::Radio r) {
  const auto& c = g_radios.lastCycle(r);
  Serial.printf("[radio] %s before=%u up=%u after=%u retained=%ld%s%s\n", appmgr::toString(r),
                static_cast<unsigned>(c.freeBeforeInit), static_cast<unsigned>(c.freeAfterInit),
                static_cast<unsigned>(c.freeAfterDeinit), c.retained,
                c.retainedTooMuch ? " RETAINED" : "", c.deinitFailed ? " DEINIT-FAILED" : "");
}

// Home: 'w' brings Wi-Fi up, 'b' brings BLE up. In a bench app, any key pops
// it and takes the radio down again.
void handleKeys() {
  if (!M5Cardputer.Keyboard.isChange() || !M5Cardputer.Keyboard.isPressed()) return;
  if (g_apps.depth() > 1) {
    const bool wifi = g_apps.top() == &g_wifiBench;
    g_apps.pop();
    logRadio(wifi ? appmgr::Radio::Wifi : appmgr::Radio::Ble);
    logHeap("after-radio-off");
    return;
  }
  RadioBenchApp* app = nullptr;
  if (M5Cardputer.Keyboard.isKeyPressed('w')) app = &g_wifiBench;
  if (M5Cardputer.Keyboard.isKeyPressed('b')) app = &g_bleBench;
  if (app == nullptr) return;
  logHeap("before-radio-on");
  const auto r = g_apps.push(app);
  if (r == appmgr::LaunchResult::Ok) {
    logHeap("after-radio-on");
  } else {
    Serial.printf("[radio] %s refused: launch=%d guard=%s dma_largest=%u\n", app->name(), static_cast<int>(r),
                  appmgr::toString(g_guard.lastDecision().reason),
                  static_cast<unsigned>(g_radios.lastAvailableDma()));
  }
}

void setup() {
  Serial.begin(115200);
  logHeap("boot");
  auto cfg = M5.config();
  M5Cardputer.begin(cfg, true);
  M5Cardputer.Display.setRotation(1);
  M5Cardputer.Display.setTextSize(2);
  logHeap("after-display");
  g_apps.setObserver(&g_leaks);
  g_apps.setRadios(&g_radios);
  if (g_apps.push(&g_home) != appmgr::LaunchResult::Ok) {
    const auto& d = g_guard.lastDecision();
    M5Cardputer.Display.printf("Refused: %s\nneed %u have %u\n", appmgr::toString(d.reason),
                               static_cast<unsigned>(d.needed), static_cast<unsigned>(d.available));
  }
}

void loop() {
  M5Cardputer.update();
  handleKeys();
  g_apps.tick();
}
