// Host tests for telemetry (design note Part E).
#include <unity.h>

#include <cstdlib>
#include <cstring>
#include <vector>

#include "AppManager.h"
#include "Recovery.h"
#include "Telemetry.h"

using namespace appmgr;

namespace {
struct FakeSession : SessionProbe {
  uint32_t now = 1000;
  bool running = false;
  int starts = 0, stops = 0;
  size_t low = 12345;
  uint32_t nowMs() override { return now; }
  bool startLowWater() override {
    if (running) return false;
    running = true;
    ++starts;
    return true;
  }
  size_t lowWater() override { return low; }
  void stopLowWater() override {
    running = false;
    ++stops;
  }
  uint32_t stackHighWater() override { return 2048; }
};
struct A : App {
  explicit A(const char* n) : n_(n) {}
  const char* name() const override { return n_; }
  const char* n_;
};

TelemetryRing garbage() {
  TelemetryRing r;
  std::memset(&r, 0x5A, sizeof r);
  return r;
}

std::vector<TelemetryEvent> all(const Telemetry& t, uint32_t from = 0) {
  std::vector<TelemetryEvent> v;
  t.forEachSince(from, [&](const TelemetryEvent& e) { v.push_back(e); });
  return v;
}

// A fake heap that fails one allocation and calls the hook, as heap_caps.c does.
struct FailingHeap {
  explicit FailingHeap(Telemetry& t) : t_(t) {}
  void* alloc(size_t n, uint32_t caps) {
    if (n > left) {
      t_.onAllocFailed(n, caps);
      return nullptr;
    }
    left -= n;
    return &left;
  }
  Telemetry& t_;
  size_t left = 1000;
};
}  // namespace

void setUp() {}
void tearDown() {}

void test_power_on_clears_garbage_and_logs_boot() {
  TelemetryRing ring = garbage();
  FakeSession s;
  Telemetry t(ring, s);
  TEST_ASSERT_EQUAL(0, t.onBoot(ResetCause::PowerOn, BootMode::Normal, 0));
  auto ev = all(t);
  TEST_ASSERT_EQUAL(1, ev.size());
  TEST_ASSERT_EQUAL(EventKind::Boot, static_cast<EventKind>(ev[0].kind));
}

// Part E Verify: allocate until failure -> exactly one failed-allocation record.
void test_allocate_until_failure_gives_exactly_one_record() {
  TelemetryRing ring = garbage();
  FakeSession s;
  Telemetry t(ring, s);
  t.onBoot(ResetCause::PowerOn, BootMode::Normal, 0);
  AppManager apps;
  apps.setObserver(&t);
  A home("home"), hog("hog");
  apps.push(&home);
  apps.push(&hog);
  FailingHeap heap(t);
  while (heap.alloc(64, 0x800) != nullptr) {
  }
  int failed = 0;
  t.forEachSince(t.bootSeq(), [&](const TelemetryEvent& e) {
    if (static_cast<EventKind>(e.kind) != EventKind::AllocFailed) return;
    ++failed;
    TEST_ASSERT_EQUAL(64, e.a);
    TEST_ASSERT_EQUAL_HEX32(0x800, e.b);
    TEST_ASSERT_EQUAL_STRING("hog", e.app);
  });
  TEST_ASSERT_EQUAL(1, failed);
  TEST_ASSERT_EQUAL(1, t.allocFailures());
}

void test_events_survive_a_crash_but_not_power_on() {
  TelemetryRing ring = garbage();
  FakeSession s;
  {
    Telemetry t(ring, s);
    t.onBoot(ResetCause::PowerOn, BootMode::Normal, 0);
    t.onAllocFailed(5000, 4);
  }
  {
    Telemetry t(ring, s);
    TEST_ASSERT_EQUAL(2, t.onBoot(ResetCause::Panic, BootMode::Normal, 1));
    auto ev = all(t);
    TEST_ASSERT_EQUAL(3, ev.size());
    TEST_ASSERT_EQUAL(EventKind::AllocFailed, static_cast<EventKind>(ev[1].kind));
    TEST_ASSERT_EQUAL(5000, ev[1].a);
    TEST_ASSERT_EQUAL(1, all(t, t.bootSeq()).size());  // only this boot's
  }
  Telemetry t(ring, s);
  TEST_ASSERT_EQUAL(0, t.onBoot(ResetCause::PowerOn, BootMode::Normal, 0));
  TEST_ASSERT_EQUAL(0, t.allocFailures());
}

void test_ring_keeps_the_newest_16() {
  TelemetryRing ring = garbage();
  FakeSession s;
  Telemetry t(ring, s);
  t.onBoot(ResetCause::PowerOn, BootMode::Normal, 0);
  for (uint32_t i = 0; i < 40; ++i) t.onAllocFailed(i, 0);
  auto ev = all(t);
  TEST_ASSERT_EQUAL(TelemetryRing::kEvents, ev.size());
  TEST_ASSERT_EQUAL(39, ev.back().a);
  TEST_ASSERT_EQUAL(24, ev.front().a);
  TEST_ASSERT_EQUAL(40, t.allocFailures());
}

void test_session_low_water_goes_to_first_app_above_home() {
  TelemetryRing ring = garbage();
  FakeSession s;
  Telemetry t(ring, s);
  t.onBoot(ResetCause::PowerOn, BootMode::Normal, 0);
  AppManager apps;
  apps.setObserver(&t);
  A home("home"), outer("outer"), inner("inner");
  apps.push(&home);
  TEST_ASSERT_EQUAL(0, s.starts);
  apps.push(&outer);
  apps.push(&inner);
  TEST_ASSERT_EQUAL(1, s.starts);  // one monitor at a time
  s.now += 500;
  apps.pop();  // inner: no low-water of its own
  apps.pop();  // outer: owns it
  TEST_ASSERT_EQUAL(1, s.stops);
  auto ev = all(t, t.bootSeq() + 1);
  TEST_ASSERT_EQUAL(2, ev.size());
  TEST_ASSERT_EQUAL_STRING("inner", ev[0].app);
  TEST_ASSERT_EQUAL(0, ev[0].a);
  TEST_ASSERT_EQUAL(500, ev[0].c);
  TEST_ASSERT_EQUAL_STRING("outer", ev[1].app);
  TEST_ASSERT_EQUAL(12345, ev[1].a);
  TEST_ASSERT_EQUAL(2048, ev[1].b);
}

void test_alloc_failure_is_charged_to_the_app_on_top() {
  TelemetryRing ring = garbage();
  FakeSession s;
  Telemetry t(ring, s);
  t.onBoot(ResetCause::PowerOn, BootMode::Normal, 0);
  AppManager apps;
  apps.setObserver(&t);
  A home("home"), app("a-very-long-app-name");
  apps.push(&home);
  apps.push(&app);
  t.onAllocFailed(1, 0);
  apps.pop();
  t.onAllocFailed(2, 0);
  auto ev = all(t);
  TEST_ASSERT_EQUAL_STRING("a-very-long", ev[1].app);  // cut to 11 chars
  TEST_ASSERT_EQUAL_STRING("home", ev[3].app);
}

void test_refusal_is_recorded() {
  TelemetryRing ring = garbage();
  FakeSession s;
  Telemetry t(ring, s);
  t.onBoot(ResetCause::PowerOn, BootMode::Normal, 0);
  A app("wifi");
  t.refused(&app, LaunchResult::RadioUnavailable, Rung::Refused);
  auto ev = all(t);
  TEST_ASSERT_EQUAL(EventKind::Refused, static_cast<EventKind>(ev[1].kind));
  TEST_ASSERT_EQUAL(static_cast<uint32_t>(LaunchResult::RadioUnavailable), ev[1].a);
}

void test_lock_wraps_every_write() {
  static int depth = 0, calls = 0;
  depth = calls = 0;
  TelemetryRing ring = garbage();
  FakeSession s;
  Telemetry t(ring, s);
  t.setLock([](bool enter) {
    depth += enter ? 1 : -1;
    ++calls;
  });
  t.onBoot(ResetCause::PowerOn, BootMode::Normal, 0);
  t.onAllocFailed(1, 0);
  TEST_ASSERT_EQUAL(0, depth);
  TEST_ASSERT_EQUAL(4, calls);
}

void test_pair_calls_both_observers() {
  TelemetryRing r1 = garbage(), r2 = garbage();
  FakeSession s;
  Telemetry t1(r1, s), t2(r2, s);
  t1.onBoot(ResetCause::PowerOn, BootMode::Normal, 0);
  t2.onBoot(ResetCause::PowerOn, BootMode::Normal, 0);
  ObserverPair pair(t1, t2);
  AppManager apps;
  apps.setObserver(&pair);
  A home("home"), a("a");
  apps.push(&home);
  apps.push(&a);
  apps.pop();
  TEST_ASSERT_EQUAL(1, all(t1, t1.bootSeq() + 1).size());  // a's session
  TEST_ASSERT_EQUAL(1, all(t2, t2.bootSeq() + 1).size());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_power_on_clears_garbage_and_logs_boot);
  RUN_TEST(test_allocate_until_failure_gives_exactly_one_record);
  RUN_TEST(test_events_survive_a_crash_but_not_power_on);
  RUN_TEST(test_ring_keeps_the_newest_16);
  RUN_TEST(test_session_low_water_goes_to_first_app_above_home);
  RUN_TEST(test_alloc_failure_is_charged_to_the_app_on_top);
  RUN_TEST(test_refusal_is_recorded);
  RUN_TEST(test_lock_wraps_every_write);
  RUN_TEST(test_pair_calls_both_observers);
  return UNITY_END();
}
