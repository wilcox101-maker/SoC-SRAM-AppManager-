// Demo firmware for the Cardputer ADV: a home app on the AppManager stack
// that shows internal heap numbers. Not part of the library.
#include <M5Cardputer.h>
#include <esp_heap_caps.h>

#include "AppArena.h"
#include "AppManager.h"
#include "EspHeapProbe.h"
#include "EspRecovery.h"
#include "EspReserveBank.h"
#include "EspTelemetry.h"
#include "EspRadioDriver.h"
#include "LeakMonitor.h"
#include "MemoryGuard.h"
#include "RadioManager.h"
#include "Recovery.h"
#include "ReserveBank.h"
#include "Telemetry.h"
#include "memory_budget.h"

namespace {

// Recovery record in RTC memory: kept over a restart or a panic, not over
// power-on (design Part F; ESP-IDF esp_attr.h:101-103).
RTC_NOINIT_ATTR appmgr::RecoveryRecord g_record;
appmgr::EspRestarter g_restarter;
appmgr::Recovery g_recovery(g_record, g_restarter);
// Telemetry ring, also in RTC memory so the events before a crash can still
// be read after it (design Part E).
RTC_NOINIT_ATTR appmgr::TelemetryRing g_ring;
appmgr::EspSessionProbe g_session;
appmgr::Telemetry g_tel(g_ring, g_session);
uint32_t g_telSeen = 0;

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
    if (g_recovery.mode() == appmgr::BootMode::SafeMode)
      d.printf("SAFE MODE bad=%u\n", static_cast<unsigned>(g_recovery.badBoots()));
    else
      d.printf("%s bad=%u\n", appmgr::toString(g_recovery.cause()), static_cast<unsigned>(g_recovery.badBoots()));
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

// Boot reservations, in .bss so the boot heap never has them to fragment.
// Sizes, owners and sources: memory_budget.h (design Part A).
alignas(16) uint8_t g_arenaMem[APPMGR_ARENA_BYTES];
#if APPMGR_RADIO_BANK_BYTES > 0
alignas(16) uint8_t g_radioBankMem[APPMGR_RADIO_BANK_BYTES];
#define APPMGR_RADIO_BANK_PTR g_radioBankMem
#else
#define APPMGR_RADIO_BANK_PTR nullptr
#endif
appmgr::EspRegionAdder g_regionAdder;
appmgr::ReserveBank g_radioBank(APPMGR_RADIO_BANK_PTR, APPMGR_RADIO_BANK_BYTES, g_regionAdder);
appmgr::AppArena g_arena(g_arenaMem, sizeof g_arenaMem);
appmgr::EspHeapProbe g_probe;
appmgr::MemoryGuard g_guard(g_probe);
appmgr::AppManager g_apps(&g_guard, &g_arena);
appmgr::LeakMonitor g_leaks(g_probe);
appmgr::EspRadioDriver g_radioDriver;
appmgr::RadioManager g_radios(g_radioDriver, g_probe);
appmgr::ObserverPair g_observers(g_leaks, g_tel);
appmgr::RecoveryLadder g_ladder(g_apps, g_recovery, &g_radioBank);

RadioBenchApp* benchByName(const char* n) {
  if (strcmp(n, g_wifiBench.name()) == 0) return &g_wifiBench;
  if (strcmp(n, g_bleBench.name()) == 0) return &g_bleBench;
  return nullptr;
}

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

// One line per telemetry event. Heap numbers are read when the line is
// printed, not when the event happened (the hook may only copy numbers).
void logEvent(const char* tag, const appmgr::TelemetryEvent& e) {
  const uint32_t in = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
  Serial.printf("[telemetry] %s seq=%u %s app=%s a=%u b=%u c=%u now_free=%u now_largest=%u now_dma_largest=%u\n", tag,
                static_cast<unsigned>(e.seq), appmgr::toString(static_cast<appmgr::EventKind>(e.kind)),
                e.app[0] != '\0' ? e.app : "-", static_cast<unsigned>(e.a), static_cast<unsigned>(e.b),
                static_cast<unsigned>(e.c), static_cast<unsigned>(heap_caps_get_free_size(in)),
                static_cast<unsigned>(heap_caps_get_largest_free_block(in)),
                static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_DMA)));
}

void logRadio(appmgr::Radio r) {
  const auto& c = g_radios.lastCycle(r);
  Serial.printf("[radio] %s before=%u up=%u after=%u retained=%ld%s%s\n", appmgr::toString(r),
                static_cast<unsigned>(c.freeBeforeInit), static_cast<unsigned>(c.freeAfterInit),
                static_cast<unsigned>(c.freeAfterDeinit), c.retained,
                c.retainedTooMuch ? " RETAINED" : "", c.deinitFailed ? " DEINIT-FAILED" : "");
}

// Launches through the recovery ladder and logs which rung it took.
bool launch(RadioBenchApp* app) {
  logHeap("before-radio-on");
  const auto o = g_ladder.launch(app);
  Serial.printf("[ladder] %s rung=%s first=%d last=%d bank=%s\n", app->name(), appmgr::toString(o.rung),
                static_cast<int>(o.first), static_cast<int>(o.last), g_radioBank.released() ? "in-heap" : "held");
  if (o.last == appmgr::LaunchResult::Ok) {
    logHeap("after-radio-on");
    return true;
  }
  g_tel.refused(app, o.last, o.rung);
  Serial.printf("[radio] %s refused: launch=%d guard=%s dma_largest=%u\n", app->name(), static_cast<int>(o.last),
                appmgr::toString(g_guard.lastDecision().reason), static_cast<unsigned>(g_radios.lastAvailableDma()));
  return false;
}

// Home: 'w' brings Wi-Fi up, 'b' brings BLE up. In a bench app, any key pops
// it and takes the radio down again. Bench keys for the recovery ladder
// (Part F): 'r' restarts on purpose (boot mode "resumed"); 'p' panics on
// purpose (three in a row inside a minute give safe mode). 'a' forces one
// failed allocation (Part E).
void handleKeys() {
  if (!M5Cardputer.Keyboard.isChange() || !M5Cardputer.Keyboard.isPressed()) return;
  if (g_apps.depth() > 1) {
    const bool wifi = g_apps.top() == &g_wifiBench;
    g_apps.pop();
    logRadio(wifi ? appmgr::Radio::Wifi : appmgr::Radio::Ble);
    logHeap("after-radio-off");
    return;
  }
  if (M5Cardputer.Keyboard.isKeyPressed('r')) {
    Serial.println("[recovery] restart on purpose");
    Serial.flush();
    g_recovery.requestRestart(appmgr::RestartReason::User);
    return;
  }
  if (M5Cardputer.Keyboard.isKeyPressed('a')) {
    // Part E bench: one allocation that can't succeed -> one alloc-failed event.
    void* p = heap_caps_malloc(1024 * 1024, MALLOC_CAP_INTERNAL);
    Serial.printf("[telemetry] forced alloc 1 MiB -> %s\n", p == nullptr ? "failed" : "succeeded?");
    heap_caps_free(p);
    return;
  }
  if (M5Cardputer.Keyboard.isKeyPressed('p')) {
    Serial.println("[recovery] panic on purpose");
    Serial.flush();
    abort();
  }
  RadioBenchApp* app = nullptr;
  if (M5Cardputer.Keyboard.isKeyPressed('w')) app = &g_wifiBench;
  if (M5Cardputer.Keyboard.isKeyPressed('b')) app = &g_bleBench;
  if (app != nullptr) launch(app);
}

void setup() {
  // First, before anything can crash: count this boot (Part F).
  const auto mode = g_recovery.onBoot(appmgr::resetCauseFromEsp(esp_reset_reason()));
  const size_t kept = g_tel.onBoot(g_recovery.cause(), mode, g_recovery.badBoots());
  appmgr::installAllocFailedHook(g_tel);
  Serial.begin(115200);
  // Events from before this boot (kept over a restart or crash).
  if (kept > 0) {
    g_tel.forEachSince(0, [](const appmgr::TelemetryEvent& e) {
      if (e.seq < g_tel.bootSeq()) logEvent("prev", e);
    });
  }
  g_telSeen = g_tel.bootSeq();
  Serial.printf("[recovery] cause=%s mode=%s bad_boots=%u reason=%s pending=%s\n",
                appmgr::toString(g_recovery.cause()), appmgr::toString(mode),
                static_cast<unsigned>(g_recovery.badBoots()), appmgr::toString(g_recovery.restartReason()),
                g_recovery.pendingApp()[0] != '\0' ? g_recovery.pendingApp() : "-");
  logHeap("boot");
  auto cfg = M5.config();
  M5Cardputer.begin(cfg, true);
  M5Cardputer.Display.setRotation(1);
  M5Cardputer.Display.setTextSize(2);
  logHeap("after-display");
  // Part A, Verify: each reservation's address and size, then the floors the
  // shared heap must still meet. Under a floor: safe mode, never half-reserved.
  Serial.printf("[budget] app-arena addr=%p bytes=%u\n", static_cast<void*>(g_arenaMem),
                static_cast<unsigned>(sizeof g_arenaMem));
  Serial.printf("[budget] radio-bank addr=%p bytes=%u\n", const_cast<void*>(g_radioBank.base()),
                static_cast<unsigned>(g_radioBank.bytes()));
  const auto bc = appmgr::checkBootBudget(g_probe);
  Serial.printf("[budget] total=%u ceiling=%u free=%u dma_largest=%u %s\n",
                static_cast<unsigned>(appmgr::budgetTotal(appmgr::kBudget, appmgr::kBudgetCount)),
                static_cast<unsigned>(appmgr::kReserveCeiling), static_cast<unsigned>(bc.internalFree),
                static_cast<unsigned>(bc.dmaLargest), bc.ok ? "ok" : "UNDER-FLOOR");
  if (!bc.ok && mode != appmgr::BootMode::SafeMode) g_recovery.forceSafeMode();
  g_apps.setObserver(&g_observers);
  // Safe mode: home screen with the numbers, radios never come up.
  if (g_recovery.mode() != appmgr::BootMode::SafeMode) g_apps.setRadios(&g_radios);
  if (g_apps.push(&g_home) != appmgr::LaunchResult::Ok) {
    const auto& d = g_guard.lastDecision();
    M5Cardputer.Display.printf("Refused: %s\nneed %u have %u\n", appmgr::toString(d.reason),
                               static_cast<unsigned>(d.needed), static_cast<unsigned>(d.available));
    return;
  }
  // Rung 4 came back: start the app that asked for the restart, once.
  if (RadioBenchApp* app = benchByName(g_recovery.pendingApp())) {
    g_recovery.clearPendingApp();
    launch(app);
  }
}

void loop() {
  g_recovery.tick(millis());
  g_telSeen = g_tel.forEachSince(g_telSeen, [](const appmgr::TelemetryEvent& e) { logEvent("new", e); });
  M5Cardputer.update();
  handleKeys();
  g_apps.tick();
}
