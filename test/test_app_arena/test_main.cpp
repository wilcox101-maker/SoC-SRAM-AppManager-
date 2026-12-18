#include <unity.h>

#include <cstdint>

#include "AppArena.h"
#include "AppManager.h"

using namespace appmgr;

namespace {
alignas(16) uint8_t g_mem[32 * 1024];
}

void setUp() {}
void tearDown() {}

void test_begin_allocate_end_clean() {
  AppArena a(g_mem, sizeof g_mem);
  TEST_ASSERT_TRUE(a.begin("files"));
  void* p = a.allocate(1000);
  TEST_ASSERT_NOT_NULL(p);
  a.free(p);
  ArenaEndReport r = a.end();
  TEST_ASSERT_EQUAL_STRING("files", r.app);
  TEST_ASSERT_FALSE(r.leftAllocated);
  TEST_ASSERT_FALSE(r.corrupt);
  TEST_ASSERT_FALSE(a.active());
}

void test_leftover_is_reported_and_next_app_gets_a_clean_heap() {
  AppArena a(g_mem, sizeof g_mem);
  a.begin("leaky");
  for (int i = 0; i < 20; ++i) a.allocate(700);  // never freed
  ArenaEndReport r = a.end();
  TEST_ASSERT_TRUE(r.leftAllocated);

  TEST_ASSERT_TRUE(a.begin("next"));
  TEST_ASSERT_EQUAL(0, a.stats().allocated);
  // the whole arena is available again: a half-arena block fits
  // (o1heap rounds each request up to a power of two, plus a header)
  TEST_ASSERT_NOT_NULL(a.allocate(8 * 1024));
  a.end();
}

void test_fragmentation_does_not_carry_over() {
  AppArena a(g_mem, sizeof g_mem);
  a.begin("fragmenter");
  void* ps[40];
  for (int i = 0; i < 40; ++i) ps[i] = a.allocate(500);
  for (int i = 0; i < 40; i += 2) a.free(ps[i]);  // leave holes
  TEST_ASSERT_NULL(a.allocate(8 * 1024));          // fragmented: big block fails
  a.end();
  a.begin("fresh");
  TEST_ASSERT_EQUAL(0, a.stats().oomCount);
  TEST_ASSERT_NOT_NULL(a.allocate(8 * 1024));      // after reset it fits
  a.end();
}

void test_begin_twice_refused() {
  AppArena a(g_mem, sizeof g_mem);
  TEST_ASSERT_TRUE(a.begin("one"));
  TEST_ASSERT_FALSE(a.begin("two"));
  a.end();
}

void test_inactive_arena_allocates_nothing() {
  AppArena a(g_mem, sizeof g_mem);
  TEST_ASSERT_NULL(a.allocate(10));
}

void test_worst_case_formula() {
  // H = 2*M*(1 + ceil(log2 n)); M = 4096, n = 1024 -> 2*4096*11 = 90112
  TEST_ASSERT_EQUAL(90112, AppArena::worstCaseBytes(4096, 1024));
  // n = 1000 rounds up to 2^10 as well
  TEST_ASSERT_EQUAL(90112, AppArena::worstCaseBytes(4096, 1000));
}

namespace {
struct Home : App {
  const char* name() const override { return "home"; }
};
struct ArenaApp : App {
  explicit ArenaApp(const char* n, size_t need, bool leak) : n_(n), need_(need), leak_(leak) {}
  const char* name() const override { return n_; }
  AppManifest manifest() const override {
    AppManifest m;
    m.arenaBytes = need_;
    return m;
  }
  void onStart() override { p_ = arena()->allocate(1000); }
  void onStop() override {
    if (!leak_) arena()->free(p_);
  }
  const char* n_;
  size_t need_;
  bool leak_;
  void* p_ = nullptr;
};
}  // namespace

void test_manager_gives_arena_and_reports_on_exit() {
  AppArena a(g_mem, sizeof g_mem);
  AppManager mgr(nullptr, &a);
  Home home;
  ArenaApp app("viewer", 8 * 1024, true);
  mgr.push(&home);
  TEST_ASSERT_EQUAL(static_cast<int>(LaunchResult::Ok), static_cast<int>(mgr.push(&app)));
  TEST_ASSERT_TRUE(a.active());
  mgr.pop();
  TEST_ASSERT_FALSE(a.active());
  TEST_ASSERT_EQUAL_STRING("viewer", mgr.lastArenaReport().app);
  TEST_ASSERT_TRUE(mgr.lastArenaReport().leftAllocated);
  TEST_ASSERT_NULL(app.arena());
}

void test_second_arena_app_refused_while_first_runs() {
  AppArena a(g_mem, sizeof g_mem);
  AppManager mgr(nullptr, &a);
  Home home;
  ArenaApp one("one", 1024, false), two("two", 1024, false);
  mgr.push(&home);
  mgr.push(&one);
  TEST_ASSERT_EQUAL(static_cast<int>(LaunchResult::ArenaUnavailable), static_cast<int>(mgr.push(&two)));
  TEST_ASSERT_EQUAL_PTR(&one, mgr.top());
}

void test_arena_app_too_big_or_no_arena_refused() {
  AppArena a(g_mem, sizeof g_mem);
  AppManager withArena(nullptr, &a), without;
  Home h1, h2;
  ArenaApp huge("huge", 64 * 1024, false), small("small", 1024, false);
  withArena.push(&h1);
  without.push(&h2);
  TEST_ASSERT_EQUAL(static_cast<int>(LaunchResult::ArenaUnavailable), static_cast<int>(withArena.push(&huge)));
  TEST_ASSERT_EQUAL(static_cast<int>(LaunchResult::ArenaUnavailable), static_cast<int>(without.push(&small)));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_begin_allocate_end_clean);
  RUN_TEST(test_leftover_is_reported_and_next_app_gets_a_clean_heap);
  RUN_TEST(test_fragmentation_does_not_carry_over);
  RUN_TEST(test_begin_twice_refused);
  RUN_TEST(test_inactive_arena_allocates_nothing);
  RUN_TEST(test_worst_case_formula);
  RUN_TEST(test_manager_gives_arena_and_reports_on_exit);
  RUN_TEST(test_second_arena_app_refused_while_first_runs);
  RUN_TEST(test_arena_app_too_big_or_no_arena_refused);
  return UNITY_END();
}
