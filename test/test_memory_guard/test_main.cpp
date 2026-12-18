#include <unity.h>

#include "MemoryGuard.h"

using namespace appmgr;

namespace {
struct FakeProbe : HeapProbe {
  HeapSnapshot in{100 * 1024, 60 * 1024};
  HeapSnapshot d{80 * 1024, 50 * 1024};
  HeapSnapshot internal() override { return in; }
  HeapSnapshot dma() override { return d; }
};
}  // namespace

void setUp() {}
void tearDown() {}

void test_allows_small_app_with_plenty_free() {
  FakeProbe p;
  MemoryGuard g(p);
  AppManifest m;
  m.arenaBytes = 16 * 1024;
  TEST_ASSERT_TRUE(g.allow(m));
  TEST_ASSERT_EQUAL(0, g.refusals());
}

void test_refuses_when_free_under_floor_plus_need() {
  FakeProbe p;
  p.in = {30 * 1024, 30 * 1024};
  MemoryGuard g(p);
  AppManifest m;
  m.stackBytes = 10 * 1024;  // needs 24K floor + 10K = 34K
  TEST_ASSERT_FALSE(g.allow(m));
  TEST_ASSERT_EQUAL(static_cast<int>(RefuseReason::LowFree), static_cast<int>(g.lastDecision().reason));
  TEST_ASSERT_EQUAL(34 * 1024, g.lastDecision().needed);
  TEST_ASSERT_EQUAL(30 * 1024, g.lastDecision().available);
}

void test_refuses_fragmented_heap_even_with_enough_total() {
  FakeProbe p;
  p.in = {120 * 1024, 12 * 1024};  // plenty free, small largest block
  MemoryGuard g(p);
  AppManifest m;
  m.largestBlockBytes = 8 * 1024;  // needs 8K floor + 8K = 16K contiguous
  TEST_ASSERT_FALSE(g.allow(m));
  TEST_ASSERT_EQUAL(static_cast<int>(RefuseReason::Fragmented), static_cast<int>(g.lastDecision().reason));
}

void test_hysteresis_holds_until_resume_floor() {
  FakeProbe p;
  p.in = {30 * 1024, 30 * 1024};
  MemoryGuard g(p);
  AppManifest m;
  m.stackBytes = 10 * 1024;
  TEST_ASSERT_FALSE(g.allow(m));
  TEST_ASSERT_TRUE(g.recovering());

  AppManifest tiny;  // would pass the pause floor (24K) but not the resume floor (40K)
  p.in = {35 * 1024, 30 * 1024};
  TEST_ASSERT_FALSE(g.allow(tiny));
  TEST_ASSERT_EQUAL(static_cast<int>(RefuseReason::RecoveringFree), static_cast<int>(g.lastDecision().reason));

  p.in = {41 * 1024, 30 * 1024};
  TEST_ASSERT_TRUE(g.allow(tiny));
  TEST_ASSERT_FALSE(g.recovering());
}

void test_wifi_and_ble_gate_on_largest_dma_block() {
  FakeProbe p;
  p.d = {60 * 1024, 20 * 1024};  // enough for Wi-Fi (15K), not BLE (48K)
  MemoryGuard g(p);
  AppManifest wifi;
  wifi.needsWifi = true;
  TEST_ASSERT_TRUE(g.allow(wifi));
  AppManifest ble;
  ble.needsBle = true;
  TEST_ASSERT_FALSE(g.allow(ble));
  TEST_ASSERT_EQUAL(static_cast<int>(RefuseReason::BleDma), static_cast<int>(g.lastDecision().reason));
  TEST_ASSERT_FALSE(g.recovering());  // radio refusals don't arm hysteresis
}

void test_guard_plugs_into_app_manager() {
  FakeProbe p;
  p.in = {20 * 1024, 20 * 1024};
  MemoryGuard g(p);
  AppManager mgr(&g);
  struct Home : App { const char* name() const override { return "home"; } } home;
  TEST_ASSERT_EQUAL(static_cast<int>(LaunchResult::Refused), static_cast<int>(mgr.push(&home)));
  TEST_ASSERT_EQUAL(1, g.refusals());
}

// The arena is a static block reserved at boot (memory_budget.h), so an
// arena app must not be refused for shared heap it will never take.
void test_arena_bytes_are_not_a_shared_heap_need() {
  FakeProbe p;
  p.in = {40 * 1024, 30 * 1024};  // below a 48 KiB arena, above the floors
  MemoryGuard g(p);
  AppManifest m;
  m.arenaBytes = 48 * 1024;
  TEST_ASSERT_TRUE(g.allow(m));
  TEST_ASSERT_EQUAL(0, g.refusals());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_allows_small_app_with_plenty_free);
  RUN_TEST(test_refuses_when_free_under_floor_plus_need);
  RUN_TEST(test_refuses_fragmented_heap_even_with_enough_total);
  RUN_TEST(test_hysteresis_holds_until_resume_floor);
  RUN_TEST(test_wifi_and_ble_gate_on_largest_dma_block);
  RUN_TEST(test_guard_plugs_into_app_manager);
  RUN_TEST(test_arena_bytes_are_not_a_shared_heap_need);
  return UNITY_END();
}
