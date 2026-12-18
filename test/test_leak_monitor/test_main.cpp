#include <unity.h>

#include "LeakMonitor.h"

using namespace appmgr;

namespace {
struct FakeProbe : HeapProbe {
  size_t freeBytes = 100000;
  HeapSnapshot internal() override { return {freeBytes, freeBytes}; }
  HeapSnapshot dma() override { return {freeBytes, freeBytes}; }
};

// An app that takes `use` bytes on start and gives back `use - leak` on stop.
struct HungryApp : App {
  HungryApp(const char* n, FakeProbe& p, size_t use, size_t leak) : n_(n), p_(p), use_(use), leak_(leak) {}
  const char* name() const override { return n_; }
  void onStart() override { p_.freeBytes -= use_; }
  void onStop() override { p_.freeBytes += use_ - leak_; }
  const char* n_;
  FakeProbe& p_;
  size_t use_, leak_;
};
struct Home : App {
  const char* name() const override { return "home"; }
};
}  // namespace

void setUp() {}
void tearDown() {}

void test_clean_app_reports_no_leak() {
  FakeProbe p;
  LeakMonitor mon(p);
  AppManager mgr;
  mgr.setObserver(&mon);
  Home home;
  HungryApp app("clean", p, 20000, 0);
  mgr.push(&home);
  mgr.push(&app);
  mgr.pop();
  TEST_ASSERT_EQUAL_STRING("clean", mon.last().app);
  TEST_ASSERT_EQUAL(0, mon.last().delta);
  TEST_ASSERT_FALSE(mon.last().leaked);
  TEST_ASSERT_EQUAL(0, mon.leaks());
}

void test_leaking_app_is_flagged_with_its_name_and_size() {
  FakeProbe p;
  LeakMonitor mon(p, 512);
  AppManager mgr;
  mgr.setObserver(&mon);
  Home home;
  HungryApp app("leaky", p, 20000, 3000);
  mgr.push(&home);
  mgr.push(&app);
  mgr.pop();
  TEST_ASSERT_EQUAL_STRING("leaky", mon.last().app);
  TEST_ASSERT_EQUAL(3000, mon.last().delta);
  TEST_ASSERT_TRUE(mon.last().leaked);
  TEST_ASSERT_EQUAL(1, mon.leaks());
}

void test_small_drift_within_slack_is_not_a_leak() {
  FakeProbe p;
  LeakMonitor mon(p, 512);
  AppManager mgr;
  mgr.setObserver(&mon);
  Home home;
  HungryApp app("drift", p, 20000, 200);
  mgr.push(&home);
  mgr.push(&app);
  mgr.pop();
  TEST_ASSERT_FALSE(mon.last().leaked);
}

void test_nested_apps_are_measured_separately() {
  FakeProbe p;
  LeakMonitor mon(p, 0);
  AppManager mgr;
  mgr.setObserver(&mon);
  Home home;
  HungryApp outer("outer", p, 10000, 0), inner("inner", p, 5000, 1000);
  mgr.push(&home);
  mgr.push(&outer);
  mgr.push(&inner);
  mgr.pop();
  TEST_ASSERT_EQUAL_STRING("inner", mon.last().app);
  TEST_ASSERT_EQUAL(1000, mon.last().delta);
  mgr.pop();
  TEST_ASSERT_EQUAL_STRING("outer", mon.last().app);
  TEST_ASSERT_EQUAL(1000, mon.last().delta);  // inner's leak shows on outer too
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_clean_app_reports_no_leak);
  RUN_TEST(test_leaking_app_is_flagged_with_its_name_and_size);
  RUN_TEST(test_small_drift_within_slack_is_not_a_leak);
  RUN_TEST(test_nested_apps_are_measured_separately);
  return UNITY_END();
}
