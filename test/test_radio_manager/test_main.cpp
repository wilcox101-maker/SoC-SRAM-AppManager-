#include <unity.h>

#include "AppManager.h"
#include "LeakMonitor.h"
#include "RadioManager.h"

using namespace appmgr;

namespace {
struct FakeProbe : HeapProbe {
  size_t freeBytes = 200000;
  size_t dmaLargest = 100000;
  HeapSnapshot internal() override { return {freeBytes, freeBytes}; }
  HeapSnapshot dma() override { return {dmaLargest, dmaLargest}; }
};

// A driver that costs `cost` bytes while up and keeps `keep` bytes after deinit.
struct FakeDriver : RadioDriver {
  explicit FakeDriver(FakeProbe& p) : p_(p) {}
  bool init(Radio r) override {
    ++inits[static_cast<int>(r)];
    if (failInit) {
      p_.freeBytes -= 3000;  // half-way: took some memory, then failed
      halfUp = true;
      return false;
    }
    p_.freeBytes -= cost;
    up[static_cast<int>(r)] = true;
    return true;
  }
  bool deinit(Radio r) override {
    ++deinits[static_cast<int>(r)];
    if (stuck) return false;  // like Arduino: a half-up driver it can't see
    if (halfUp) {
      p_.freeBytes += 3000;
      halfUp = false;
    }
    if (up[static_cast<int>(r)]) p_.freeBytes += cost - keep;
    up[static_cast<int>(r)] = false;
    return true;
  }
  FakeProbe& p_;
  size_t cost = 40000, keep = 0;
  bool failInit = false, halfUp = false, stuck = false;
  bool up[2] = {};
  int inits[2] = {}, deinits[2] = {};
};

struct Home : App {
  const char* name() const override { return "home"; }
};
struct RadioApp : App {
  RadioApp(const char* n, bool wifi, bool ble) : n_(n), wifi_(wifi), ble_(ble) {}
  const char* name() const override { return n_; }
  AppManifest manifest() const override {
    AppManifest m;
    m.needsWifi = wifi_;
    m.needsBle = ble_;
    return m;
  }
  const char* n_;
  bool wifi_, ble_;
};
}  // namespace

void setUp() {}
void tearDown() {}

void test_low_dma_refuses_without_touching_driver() {
  FakeProbe p;
  p.dmaLargest = 10 * 1024;  // under the 15 KiB Wi-Fi floor
  FakeDriver d(p);
  RadioManager rm(d, p);
  TEST_ASSERT_EQUAL(RadioResult::DmaTooSmall, rm.acquire(Radio::Wifi));
  TEST_ASSERT_EQUAL(0, d.inits[0]);
  TEST_ASSERT_FALSE(rm.on(Radio::Wifi));
  TEST_ASSERT_EQUAL(10 * 1024, rm.lastAvailableDma());
}

void test_ble_needs_its_own_higher_floor() {
  FakeProbe p;
  p.dmaLargest = 20 * 1024;  // enough for Wi-Fi, not for BLE (48 KiB)
  FakeDriver d(p);
  RadioManager rm(d, p);
  TEST_ASSERT_EQUAL(RadioResult::Ok, rm.acquire(Radio::Wifi));
  TEST_ASSERT_EQUAL(RadioResult::DmaTooSmall, rm.acquire(Radio::Ble));
}

void test_failed_init_is_fully_deinitialised() {
  FakeProbe p;
  FakeDriver d(p);
  d.failInit = true;
  RadioManager rm(d, p);
  TEST_ASSERT_EQUAL(RadioResult::InitFailed, rm.acquire(Radio::Wifi));
  TEST_ASSERT_EQUAL(1, d.deinits[0]);
  TEST_ASSERT_FALSE(d.halfUp);
  TEST_ASSERT_EQUAL(200000, p.freeBytes);
  TEST_ASSERT_FALSE(rm.on(Radio::Wifi));
}

// arduino-esp32 3.3.13: a failed WiFi.mode()/BLEDevice::init() can leave the
// driver half up where the library's own off call can't see it
// (WiFiGeneric.cpp:715-718, BLEDevice.cpp:1084-1086). That must show.
void test_failed_init_whose_teardown_fails_is_recorded() {
  FakeProbe p;
  FakeDriver d(p);
  d.failInit = true;
  d.stuck = true;
  RadioManager rm(d, p);
  TEST_ASSERT_EQUAL(RadioResult::InitFailed, rm.acquire(Radio::Wifi));
  TEST_ASSERT_TRUE(rm.lastCycle(Radio::Wifi).deinitFailed);
  TEST_ASSERT_EQUAL(3000, rm.lastCycle(Radio::Wifi).retained);
  TEST_ASSERT_TRUE(rm.lastCycle(Radio::Wifi).retainedTooMuch);
}

void test_refcount_brings_radio_down_only_after_last_user() {
  FakeProbe p;
  FakeDriver d(p);
  RadioManager rm(d, p);
  rm.acquire(Radio::Wifi);
  rm.acquire(Radio::Wifi);
  TEST_ASSERT_EQUAL(1, d.inits[0]);
  rm.release(Radio::Wifi);
  TEST_ASSERT_TRUE(rm.on(Radio::Wifi));
  TEST_ASSERT_EQUAL(0, d.deinits[0]);
  rm.release(Radio::Wifi);
  TEST_ASSERT_FALSE(rm.on(Radio::Wifi));
  TEST_ASSERT_EQUAL(1, d.deinits[0]);
  rm.release(Radio::Wifi);  // extra release is ignored
  TEST_ASSERT_EQUAL(1, d.deinits[0]);
}

void test_cycle_records_heap_and_clean_deinit() {
  FakeProbe p;
  FakeDriver d(p);
  RadioManager rm(d, p);
  rm.acquire(Radio::Wifi);
  rm.release(Radio::Wifi);
  const RadioCycle& c = rm.lastCycle(Radio::Wifi);
  TEST_ASSERT_EQUAL(200000, c.freeBeforeInit);
  TEST_ASSERT_EQUAL(160000, c.freeAfterInit);
  TEST_ASSERT_EQUAL(200000, c.freeAfterDeinit);
  TEST_ASSERT_EQUAL(0, c.retained);
  TEST_ASSERT_FALSE(c.retainedTooMuch);
}

void test_deinit_that_keeps_memory_is_flagged() {
  FakeProbe p;
  FakeDriver d(p);
  d.keep = 4000;  // over the 1 KiB slack
  RadioManager rm(d, p);
  rm.acquire(Radio::Wifi);
  rm.release(Radio::Wifi);
  TEST_ASSERT_EQUAL(4000, rm.lastCycle(Radio::Wifi).retained);
  TEST_ASSERT_TRUE(rm.lastCycle(Radio::Wifi).retainedTooMuch);
}

void test_app_needing_radio_without_manager_is_refused() {
  AppManager mgr;
  Home home;
  RadioApp app("net", true, false);
  mgr.push(&home);
  TEST_ASSERT_EQUAL(LaunchResult::RadioUnavailable, mgr.push(&app));
  TEST_ASSERT_EQUAL(1, mgr.depth());
}

void test_manager_brings_radio_up_for_app_and_down_after() {
  FakeProbe p;
  FakeDriver d(p);
  RadioManager rm(d, p);
  AppManager mgr;
  mgr.setRadios(&rm);
  Home home;
  RadioApp app("net", true, false);
  mgr.push(&home);
  TEST_ASSERT_FALSE(rm.on(Radio::Wifi));
  TEST_ASSERT_EQUAL(LaunchResult::Ok, mgr.push(&app));
  TEST_ASSERT_TRUE(rm.on(Radio::Wifi));
  mgr.pop();
  TEST_ASSERT_FALSE(rm.on(Radio::Wifi));
}

void test_nested_radio_apps_share_one_bring_up() {
  FakeProbe p;
  FakeDriver d(p);
  RadioManager rm(d, p);
  AppManager mgr;
  mgr.setRadios(&rm);
  Home home;
  RadioApp a("a", true, false), b("b", true, false);
  mgr.push(&home);
  mgr.push(&a);
  mgr.push(&b);
  TEST_ASSERT_EQUAL(1, d.inits[0]);
  mgr.pop();
  TEST_ASSERT_TRUE(rm.on(Radio::Wifi));  // a still needs it
  mgr.pop();
  TEST_ASSERT_FALSE(rm.on(Radio::Wifi));
}

void test_partial_radio_failure_rolls_back_all_or_nothing() {
  FakeProbe p;
  p.dmaLargest = 20 * 1024;  // Wi-Fi fits, BLE does not
  FakeDriver d(p);
  RadioManager rm(d, p);
  AppManager mgr;
  mgr.setRadios(&rm);
  Home home;
  RadioApp both("both", true, true);
  mgr.push(&home);
  TEST_ASSERT_EQUAL(LaunchResult::RadioUnavailable, mgr.push(&both));
  TEST_ASSERT_FALSE(rm.on(Radio::Wifi));
  TEST_ASSERT_EQUAL(1, d.deinits[0]);
  TEST_ASSERT_EQUAL(1, mgr.depth());
}

void test_radio_memory_is_not_counted_as_app_leak() {
  FakeProbe p;
  FakeDriver d(p);
  RadioManager rm(d, p);
  LeakMonitor mon(p);
  AppManager mgr;
  mgr.setRadios(&rm);
  mgr.setObserver(&mon);
  Home home;
  RadioApp app("net", true, false);
  mgr.push(&home);
  mgr.push(&app);
  mgr.pop();
  TEST_ASSERT_EQUAL(0, mon.last().delta);
  TEST_ASSERT_FALSE(mon.last().leaked);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_low_dma_refuses_without_touching_driver);
  RUN_TEST(test_ble_needs_its_own_higher_floor);
  RUN_TEST(test_failed_init_is_fully_deinitialised);
  RUN_TEST(test_failed_init_whose_teardown_fails_is_recorded);
  RUN_TEST(test_refcount_brings_radio_down_only_after_last_user);
  RUN_TEST(test_cycle_records_heap_and_clean_deinit);
  RUN_TEST(test_deinit_that_keeps_memory_is_flagged);
  RUN_TEST(test_app_needing_radio_without_manager_is_refused);
  RUN_TEST(test_manager_brings_radio_up_for_app_and_down_after);
  RUN_TEST(test_nested_radio_apps_share_one_bring_up);
  RUN_TEST(test_partial_radio_failure_rolls_back_all_or_nothing);
  RUN_TEST(test_radio_memory_is_not_counted_as_app_leak);
  return UNITY_END();
}
