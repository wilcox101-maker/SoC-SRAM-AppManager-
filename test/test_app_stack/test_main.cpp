#include <unity.h>

#include <string>

#include "AppManager.h"

using namespace appmgr;

namespace {

std::string g_log;

class FakeApp : public App {
 public:
  explicit FakeApp(const char* n) : n_(n) {}
  const char* name() const override { return n_; }
  void onStart() override { g_log += std::string("start:") + n_ + ";"; }
  void onSuspend() override { g_log += std::string("suspend:") + n_ + ";"; }
  void onResume() override { g_log += std::string("resume:") + n_ + ";"; }
  void onStop() override { g_log += std::string("stop:") + n_ + ";"; }
  void tick() override { ++ticks; }
  int ticks = 0;

 private:
  const char* n_;
};

class DenyAll : public Admission {
 public:
  bool allow(const AppManifest&) override { return false; }
};

}  // namespace

void setUp() { g_log.clear(); }
void tearDown() {}

void test_push_pop_lifecycle_order() {
  AppManager mgr;
  FakeApp home("home"), files("files");
  TEST_ASSERT_EQUAL(static_cast<int>(LaunchResult::Ok), static_cast<int>(mgr.push(&home)));
  TEST_ASSERT_EQUAL(static_cast<int>(LaunchResult::Ok), static_cast<int>(mgr.push(&files)));
  TEST_ASSERT_TRUE(mgr.pop());
  TEST_ASSERT_EQUAL_STRING("start:home;suspend:home;start:files;stop:files;resume:home;", g_log.c_str());
  TEST_ASSERT_EQUAL_PTR(&home, mgr.top());
}

void test_home_is_never_popped() {
  AppManager mgr;
  FakeApp home("home");
  mgr.push(&home);
  TEST_ASSERT_FALSE(mgr.pop());
  TEST_ASSERT_EQUAL(1, mgr.depth());
}

void test_tick_goes_to_top_only() {
  AppManager mgr;
  FakeApp home("home"), files("files");
  mgr.push(&home);
  mgr.push(&files);
  mgr.tick();
  TEST_ASSERT_EQUAL(0, home.ticks);
  TEST_ASSERT_EQUAL(1, files.ticks);
}

void test_stack_full_is_refused_cleanly() {
  AppManager mgr;
  FakeApp apps[AppManager::kMaxDepth + 1] = {
      FakeApp("a"), FakeApp("b"), FakeApp("c"), FakeApp("d"), FakeApp("e"),
      FakeApp("f"), FakeApp("g"), FakeApp("h"), FakeApp("i")};
  for (size_t i = 0; i < AppManager::kMaxDepth; ++i) mgr.push(&apps[i]);
  TEST_ASSERT_EQUAL(static_cast<int>(LaunchResult::StackFull),
                    static_cast<int>(mgr.push(&apps[AppManager::kMaxDepth])));
  TEST_ASSERT_EQUAL(AppManager::kMaxDepth, mgr.depth());
}

void test_refused_app_never_starts_and_top_is_not_suspended() {
  DenyAll deny;
  AppManager mgr(&deny);
  FakeApp home("home");
  TEST_ASSERT_EQUAL(static_cast<int>(LaunchResult::Refused), static_cast<int>(mgr.push(&home)));
  TEST_ASSERT_EQUAL(0, mgr.depth());
  TEST_ASSERT_EQUAL_STRING("", g_log.c_str());
}

void test_null_app_rejected() {
  AppManager mgr;
  TEST_ASSERT_EQUAL(static_cast<int>(LaunchResult::NullApp), static_cast<int>(mgr.push(nullptr)));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_push_pop_lifecycle_order);
  RUN_TEST(test_home_is_never_popped);
  RUN_TEST(test_tick_goes_to_top_only);
  RUN_TEST(test_stack_full_is_refused_cleanly);
  RUN_TEST(test_refused_app_never_starts_and_top_is_not_suspended);
  RUN_TEST(test_null_app_rejected);
  return UNITY_END();
}
