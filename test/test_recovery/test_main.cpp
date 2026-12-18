// Host tests for the recovery ladder (design note Part F). Each rung is forced
// with a fake app, as the design note asks.
#include <unity.h>

#include <cstring>

#include "AppArena.h"
#include "AppManager.h"
#include "Recovery.h"

using namespace appmgr;

namespace {

struct CountingRestarter : Restarter {
  void restart() override { ++restarts; }
  int restarts = 0;
};

// Refuses while `blocked` is set; the ladder's rungs clear it.
struct SwitchAdmission : Admission {
  bool allow(const AppManifest&) override { return !blocked; }
  bool blocked = false;
};

struct Banks : BankReleaser {
  explicit Banks(SwitchAdmission& a) : a_(a) {}
  bool releaseBanks() override {
    ++calls;
    if (!have) return false;
    have = false;
    if (fixes) a_.blocked = false;
    return true;
  }
  SwitchAdmission& a_;
  bool have = true, fixes = true;
  int calls = 0;
};

struct Plain : App {
  explicit Plain(const char* n, size_t arena = 0) : n_(n), arena_(arena) {}
  const char* name() const override { return n_; }
  AppManifest manifest() const override {
    AppManifest m;
    m.arenaBytes = arena_;
    return m;
  }
  void onStop() override { ++stops; }
  const char* n_;
  size_t arena_;
  int stops = 0;
};

// Unblocks admission when it is stopped, like an app whose memory is freed.
struct Hog : Plain {
  Hog(const char* n, SwitchAdmission& a) : Plain(n), a_(a) {}
  void onStop() override {
    Plain::onStop();
    a_.blocked = false;
  }
  SwitchAdmission& a_;
};

RecoveryRecord fresh() {
  RecoveryRecord r;
  std::memset(&r, 0xA5, sizeof r);  // what RTC memory may hold after power-on
  return r;
}

}  // namespace

void setUp() {}
void tearDown() {}

// ---- boot counting and safe mode ----

void test_power_on_starts_clean_whatever_rtc_holds() {
  RecoveryRecord rec = fresh();
  CountingRestarter rs;
  Recovery rv(rec, rs);
  TEST_ASSERT_FALSE(Recovery::valid(rec));
  TEST_ASSERT_EQUAL(BootMode::Normal, rv.onBoot(ResetCause::PowerOn));
  TEST_ASSERT_EQUAL(0, rv.badBoots());
  TEST_ASSERT_EQUAL_STRING("", rv.pendingApp());
  TEST_ASSERT_TRUE(Recovery::valid(rec));
}

void test_corrupt_record_is_ignored_even_after_a_restart() {
  RecoveryRecord rec = fresh();
  CountingRestarter rs;
  Recovery rv(rec, rs);
  rv.onBoot(ResetCause::PowerOn);
  rec.pendingApp[0] = 'x';  // one byte flipped; check value no longer matches
  TEST_ASSERT_FALSE(Recovery::valid(rec));
  Recovery rv2(rec, rs);
  TEST_ASSERT_EQUAL(BootMode::Normal, rv2.onBoot(ResetCause::Software));
  TEST_ASSERT_EQUAL_STRING("", rv2.pendingApp());
}

void test_three_panics_in_a_row_give_safe_mode() {
  RecoveryRecord rec = fresh();
  CountingRestarter rs;
  { Recovery rv(rec, rs); rv.onBoot(ResetCause::PowerOn); }
  { Recovery rv(rec, rs); TEST_ASSERT_EQUAL(BootMode::Normal, rv.onBoot(ResetCause::Panic)); TEST_ASSERT_EQUAL(1, rv.badBoots()); }
  { Recovery rv(rec, rs); TEST_ASSERT_EQUAL(BootMode::Normal, rv.onBoot(ResetCause::Watchdog)); }
  Recovery rv(rec, rs);
  TEST_ASSERT_EQUAL(BootMode::SafeMode, rv.onBoot(ResetCause::Brownout));
  TEST_ASSERT_EQUAL(3, rv.badBoots());
}

void test_stable_run_clears_the_count() {
  RecoveryRecord rec = fresh();
  CountingRestarter rs;
  { Recovery rv(rec, rs); rv.onBoot(ResetCause::PowerOn); }
  { Recovery rv(rec, rs); rv.onBoot(ResetCause::Panic); }
  {
    Recovery rv(rec, rs);
    rv.onBoot(ResetCause::Panic);
    rv.tick(59999);
    TEST_ASSERT_FALSE(rv.stable());
    TEST_ASSERT_EQUAL(2, rec.badBoots);
    rv.tick(60000);
    TEST_ASSERT_TRUE(rv.stable());
    TEST_ASSERT_EQUAL(0, rec.badBoots);
  }
  Recovery rv(rec, rs);
  TEST_ASSERT_EQUAL(BootMode::Normal, rv.onBoot(ResetCause::Panic));
  TEST_ASSERT_EQUAL(1, rv.badBoots());
}

void test_external_reset_clears_the_count() {
  RecoveryRecord rec = fresh();
  CountingRestarter rs;
  { Recovery rv(rec, rs); rv.onBoot(ResetCause::Panic); }
  { Recovery rv(rec, rs); rv.onBoot(ResetCause::Panic); }
  Recovery rv(rec, rs);
  TEST_ASSERT_EQUAL(BootMode::Normal, rv.onBoot(ResetCause::External));
  TEST_ASSERT_EQUAL(0, rv.badBoots());
}

void test_our_restart_is_not_a_bad_boot_and_carries_the_app() {
  RecoveryRecord rec = fresh();
  CountingRestarter rs;
  {
    Recovery rv(rec, rs);
    rv.onBoot(ResetCause::PowerOn);
    TEST_ASSERT_TRUE(rv.requestRestart(RestartReason::LaunchNeedsRestart, "wifi"));
    TEST_ASSERT_EQUAL(1, rs.restarts);
  }
  Recovery rv(rec, rs);
  TEST_ASSERT_EQUAL(BootMode::Resumed, rv.onBoot(ResetCause::Software));
  TEST_ASSERT_EQUAL(0, rv.badBoots());
  TEST_ASSERT_EQUAL(RestartReason::LaunchNeedsRestart, rv.restartReason());
  TEST_ASSERT_EQUAL_STRING("wifi", rv.pendingApp());
  TEST_ASSERT_TRUE(rv.resumedFor("wifi"));
  // The request is used up: a panic now does not bring "wifi" back.
  Recovery after(rec, rs);
  after.onBoot(ResetCause::Panic);
  TEST_ASSERT_EQUAL_STRING("", after.pendingApp());
  TEST_ASSERT_EQUAL(RestartReason::None, after.restartReason());
}

void test_someone_elses_restart_counts_as_bad() {
  RecoveryRecord rec = fresh();
  CountingRestarter rs;
  { Recovery rv(rec, rs); rv.onBoot(ResetCause::PowerOn); }
  Recovery rv(rec, rs);
  TEST_ASSERT_EQUAL(BootMode::Normal, rv.onBoot(ResetCause::Software));  // no reason flag
  TEST_ASSERT_EQUAL(1, rv.badBoots());
}

void test_safe_mode_drops_the_pending_app() {
  RecoveryRecord rec = fresh();
  CountingRestarter rs;
  { Recovery rv(rec, rs); rv.onBoot(ResetCause::PowerOn); }
  for (int i = 0; i < 2; ++i) { Recovery p(rec, rs); p.onBoot(ResetCause::Panic); }
  { Recovery p(rec, rs); TEST_ASSERT_TRUE(p.requestRestart(RestartReason::User, "wifi")); }
  // It crashed instead of restarting cleanly: third bad boot.
  Recovery rv(rec, rs);
  TEST_ASSERT_EQUAL(BootMode::SafeMode, rv.onBoot(ResetCause::Panic));
  TEST_ASSERT_EQUAL_STRING("", rv.pendingApp());
}

void test_name_too_long_is_refused_without_restart() {
  RecoveryRecord rec = fresh();
  CountingRestarter rs;
  Recovery rv(rec, rs);
  rv.onBoot(ResetCause::PowerOn);
  TEST_ASSERT_FALSE(rv.requestRestart(RestartReason::User, "a-name-of-16-chr"));
  TEST_ASSERT_TRUE(rv.requestRestart(RestartReason::User, "fifteen-chars-x"));
  TEST_ASSERT_EQUAL(1, rs.restarts);
}

// ---- the ladder ----

struct Rig {
  RecoveryRecord rec = fresh();
  CountingRestarter rs;
  SwitchAdmission adm;
  alignas(16) uint8_t mem[8192];
  AppArena arena{mem, sizeof mem};
  AppManager apps{&adm, &arena};
  Recovery rv{rec, rs};
  Plain home{"home"};
  Rig() {
    rv.onBoot(ResetCause::PowerOn);
    apps.push(&home);
  }
};

void test_rung1_fits_first_time() {
  Rig g;
  Plain a("a");
  RecoveryLadder ladder(g.apps, g.rv);
  const auto o = ladder.launch(&a);
  TEST_ASSERT_EQUAL(Rung::Launched, o.rung);
  TEST_ASSERT_EQUAL(LaunchResult::Ok, o.last);
  TEST_ASSERT_EQUAL(0, g.rs.restarts);
}

void test_rung2_releasing_banks_lets_it_start() {
  Rig g;
  Banks banks(g.adm);
  Plain other("other"), a("a");
  g.apps.push(&other);
  g.adm.blocked = true;
  RecoveryLadder ladder(g.apps, g.rv, &banks);
  const auto o = ladder.launch(&a);
  TEST_ASSERT_EQUAL(Rung::ReleasedBanks, o.rung);
  TEST_ASSERT_EQUAL(LaunchResult::Refused, o.first);
  TEST_ASSERT_EQUAL(3, g.apps.depth());  // "other" was not stopped
  TEST_ASSERT_EQUAL(0, other.stops);
}

void test_rung3_unwinds_to_home() {
  Rig g;
  Banks banks(g.adm);
  banks.fixes = false;  // banks freed, but not enough
  Hog hog("hog", g.adm);
  Plain mid("mid"), a("a");
  g.apps.push(&hog);
  g.apps.push(&mid);
  g.adm.blocked = true;
  RecoveryLadder ladder(g.apps, g.rv, &banks);
  const auto o = ladder.launch(&a);
  TEST_ASSERT_EQUAL(Rung::UnwoundToHome, o.rung);
  TEST_ASSERT_EQUAL(1, banks.calls);
  TEST_ASSERT_EQUAL(1, hog.stops);
  TEST_ASSERT_EQUAL(1, mid.stops);
  TEST_ASSERT_EQUAL(2, g.apps.depth());
  TEST_ASSERT_EQUAL_PTR(&a, g.apps.top());
}

void test_rung3_frees_an_arena_held_by_a_suspended_app() {
  Rig g;
  Plain holder("holder", 1024), wants("wants", 1024);
  TEST_ASSERT_EQUAL(LaunchResult::Ok, g.apps.push(&holder));
  RecoveryLadder ladder(g.apps, g.rv);
  const auto o = ladder.launch(&wants);
  TEST_ASSERT_EQUAL(LaunchResult::ArenaUnavailable, o.first);
  TEST_ASSERT_EQUAL(Rung::UnwoundToHome, o.rung);
  TEST_ASSERT_EQUAL_PTR(&wants, g.apps.top());
}

// The bank goes to the heap for good; a refusal that more heap can't fix
// (arena held by a suspended app, full stack) must not spend it.
void test_rung2_keeps_the_bank_for_an_arena_refusal() {
  Rig g;
  Banks banks(g.adm);
  Plain holder("holder", 1024), wants("wants", 1024);
  TEST_ASSERT_EQUAL(LaunchResult::Ok, g.apps.push(&holder));
  RecoveryLadder ladder(g.apps, g.rv, &banks);
  const auto o = ladder.launch(&wants);
  TEST_ASSERT_EQUAL(Rung::UnwoundToHome, o.rung);
  TEST_ASSERT_EQUAL(0, banks.calls);
  TEST_ASSERT_TRUE(banks.have);
}

void test_rung2_keeps_the_bank_for_a_full_stack() {
  Rig g;
  Banks banks(g.adm);
  Plain fill[AppManager::kMaxDepth - 1] = {Plain("f"), Plain("f"), Plain("f"), Plain("f"),
                                            Plain("f"), Plain("f"), Plain("f")};
  for (auto& f : fill) TEST_ASSERT_EQUAL(LaunchResult::Ok, g.apps.push(&f));
  Plain a("a");
  RecoveryLadder ladder(g.apps, g.rv, &banks);
  const auto o = ladder.launch(&a);
  TEST_ASSERT_EQUAL(LaunchResult::StackFull, o.first);
  TEST_ASSERT_EQUAL(Rung::UnwoundToHome, o.rung);
  TEST_ASSERT_EQUAL(0, banks.calls);
}

void test_rung4_restarts_once_then_refuses() {
  Rig g;
  Plain a("a");
  g.adm.blocked = true;  // nothing helps
  RecoveryLadder ladder(g.apps, g.rv);
  auto o = ladder.launch(&a);
  TEST_ASSERT_EQUAL(Rung::RestartRequested, o.rung);
  TEST_ASSERT_EQUAL(1, g.rs.restarts);

  // After the restart, still no memory: refuse, don't loop.
  Recovery rv(g.rec, g.rs);
  TEST_ASSERT_EQUAL(BootMode::Resumed, rv.onBoot(ResetCause::Software));
  TEST_ASSERT_EQUAL_STRING("a", rv.pendingApp());
  AppManager apps(&g.adm, &g.arena);
  Plain home("home");
  g.adm.blocked = false;
  apps.push(&home);
  g.adm.blocked = true;
  RecoveryLadder again(apps, rv);
  o = again.launch(&a);
  TEST_ASSERT_EQUAL(Rung::Refused, o.rung);
  TEST_ASSERT_EQUAL(1, g.rs.restarts);
}

void test_no_restart_in_safe_mode() {
  Rig g;
  for (int i = 0; i < 3; ++i) {
    Recovery p(g.rec, g.rs);
    p.onBoot(ResetCause::Panic);
  }
  Recovery rv(g.rec, g.rs);
  TEST_ASSERT_EQUAL(BootMode::SafeMode, rv.onBoot(ResetCause::Panic));
  Plain a("a");
  g.adm.blocked = true;
  RecoveryLadder ladder(g.apps, rv);
  TEST_ASSERT_EQUAL(Rung::Refused, ladder.launch(&a).rung);
  TEST_ASSERT_EQUAL(0, g.rs.restarts);
}

void test_too_big_for_the_arena_is_refused_without_climbing() {
  Rig g;
  Banks banks(g.adm);
  Plain other("other"), huge("huge", 1 << 20);
  g.apps.push(&other);
  RecoveryLadder ladder(g.apps, g.rv, &banks);
  const auto o = ladder.launch(&huge);
  TEST_ASSERT_EQUAL(Rung::Refused, o.rung);
  TEST_ASSERT_EQUAL(0, banks.calls);
  TEST_ASSERT_EQUAL(0, other.stops);
  TEST_ASSERT_EQUAL(0, g.rs.restarts);
}

void test_radio_app_without_radio_manager_is_refused_without_climbing() {
  struct NeedsWifi : Plain {
    NeedsWifi() : Plain("w") {}
    AppManifest manifest() const override {
      AppManifest m;
      m.needsWifi = true;
      return m;
    }
  } w;
  Rig g;
  RecoveryLadder ladder(g.apps, g.rv);
  const auto o = ladder.launch(&w);
  TEST_ASSERT_EQUAL(LaunchResult::RadioUnavailable, o.first);
  TEST_ASSERT_EQUAL(Rung::Refused, o.rung);
  TEST_ASSERT_EQUAL(0, g.rs.restarts);
}

void test_null_app() {
  Rig g;
  RecoveryLadder ladder(g.apps, g.rv);
  TEST_ASSERT_EQUAL(Rung::Refused, ladder.launch(nullptr).rung);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_power_on_starts_clean_whatever_rtc_holds);
  RUN_TEST(test_corrupt_record_is_ignored_even_after_a_restart);
  RUN_TEST(test_three_panics_in_a_row_give_safe_mode);
  RUN_TEST(test_stable_run_clears_the_count);
  RUN_TEST(test_external_reset_clears_the_count);
  RUN_TEST(test_our_restart_is_not_a_bad_boot_and_carries_the_app);
  RUN_TEST(test_someone_elses_restart_counts_as_bad);
  RUN_TEST(test_safe_mode_drops_the_pending_app);
  RUN_TEST(test_name_too_long_is_refused_without_restart);
  RUN_TEST(test_rung1_fits_first_time);
  RUN_TEST(test_rung2_releasing_banks_lets_it_start);
  RUN_TEST(test_rung3_unwinds_to_home);
  RUN_TEST(test_rung3_frees_an_arena_held_by_a_suspended_app);
  RUN_TEST(test_rung2_keeps_the_bank_for_an_arena_refusal);
  RUN_TEST(test_rung2_keeps_the_bank_for_a_full_stack);
  RUN_TEST(test_rung4_restarts_once_then_refuses);
  RUN_TEST(test_no_restart_in_safe_mode);
  RUN_TEST(test_too_big_for_the_arena_is_refused_without_climbing);
  RUN_TEST(test_radio_app_without_radio_manager_is_refused_without_climbing);
  RUN_TEST(test_null_app);
  return UNITY_END();
}
