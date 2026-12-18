// Host tests for the boot reservations (design note Part A).
#include <unity.h>

#include "AppManager.h"
#include "Recovery.h"
#include "ReserveBank.h"
#include "memory_budget.h"

using namespace appmgr;

namespace {
struct FakeAdder : RegionAdder {
  bool add(uintptr_t s, uintptr_t e) override {
    ++calls;
    start = s;
    end = e;
    return ok;
  }
  bool ok = true;
  int calls = 0;
  uintptr_t start = 0, end = 0;
};
struct FakeProbe : HeapProbe {
  size_t freeBytes = 100000, dmaLargest = 50000;
  HeapSnapshot internal() override { return {freeBytes, freeBytes}; }
  HeapSnapshot dma() override { return {dmaLargest, dmaLargest}; }
};
struct NoRestart : Restarter {
  void restart() override {}
};
}  // namespace

void setUp() {}
void tearDown() {}

void test_table_adds_up() {
  TEST_ASSERT_EQUAL(APPMGR_ARENA_BYTES + APPMGR_RADIO_BANK_BYTES, budgetTotal(kBudget, kBudgetCount));
  TEST_ASSERT_TRUE(budgetFits(kBudget, kBudgetCount, kReserveCeiling));
}

// Test the test: one byte over the ceiling must not fit.
void test_one_byte_over_does_not_fit() {
  const size_t total = budgetTotal(kBudget, kBudgetCount);
  TEST_ASSERT_TRUE(budgetFits(kBudget, kBudgetCount, total));
  TEST_ASSERT_FALSE(budgetFits(kBudget, kBudgetCount, total - 1));
  constexpr Reservation over[] = {{"a", kReserveCeiling, "", ""}, {"b", 1, "", ""}};
  static_assert(!budgetFits(over, 2, kReserveCeiling), "over-commit must fail");
}

void test_bank_releases_once_with_its_exact_range() {
  alignas(16) static uint8_t mem[256];
  FakeAdder a;
  ReserveBank bank(mem, sizeof mem, a);
  TEST_ASSERT_TRUE(bank.releaseBanks());
  TEST_ASSERT_TRUE(bank.released());
  TEST_ASSERT_EQUAL_UINT64(reinterpret_cast<uintptr_t>(mem), a.start);
  TEST_ASSERT_EQUAL_UINT64(reinterpret_cast<uintptr_t>(mem) + sizeof mem, a.end);
  TEST_ASSERT_FALSE(bank.releaseBanks());  // gone until restart
  TEST_ASSERT_EQUAL(1, a.calls);
}

void test_bank_add_failure_keeps_it_reserved() {
  alignas(16) static uint8_t mem[256];
  FakeAdder a;
  a.ok = false;
  ReserveBank bank(mem, sizeof mem, a);
  TEST_ASSERT_FALSE(bank.releaseBanks());
  TEST_ASSERT_FALSE(bank.released());
}

void test_empty_bank_releases_nothing() {
  FakeAdder a;
  ReserveBank bank(nullptr, 0, a);
  TEST_ASSERT_FALSE(bank.releaseBanks());
  TEST_ASSERT_EQUAL(0, a.calls);
}

void test_boot_check_floors() {
  FakeProbe p;
  TEST_ASSERT_TRUE(checkBootBudget(p).ok);
  p.freeBytes = 40 * 1024 - 1;
  auto c = checkBootBudget(p);
  TEST_ASSERT_FALSE(c.ok);
  TEST_ASSERT_TRUE(c.internalLow);
  TEST_ASSERT_FALSE(c.dmaLow);
  p.freeBytes = 100000;
  p.dmaLargest = 15 * 1024 - 1;
  c = checkBootBudget(p);
  TEST_ASSERT_FALSE(c.ok);
  TEST_ASSERT_TRUE(c.dmaLow);
}

void test_force_safe_mode_keeps_count_and_drops_pending() {
  RecoveryRecord rec{};
  NoRestart rs;
  { Recovery r(rec, rs); r.onBoot(ResetCause::PowerOn); r.requestRestart(RestartReason::User, "wifi"); }
  Recovery r(rec, rs);
  TEST_ASSERT_EQUAL(BootMode::Resumed, r.onBoot(ResetCause::Software));
  r.forceSafeMode();
  TEST_ASSERT_EQUAL(BootMode::SafeMode, r.mode());
  TEST_ASSERT_EQUAL_STRING("", r.pendingApp());
  TEST_ASSERT_EQUAL(0, r.badBoots());
}

// Rung 2 with a real bank: a refused launch starts once the bank is released.
void test_ladder_rung2_uses_the_bank() {
  struct Gate : Admission {
    bool allow(const AppManifest&) override { return open; }
    bool open = false;
  } gate;
  struct OpeningAdder : RegionAdder {
    explicit OpeningAdder(Gate& g) : g_(g) {}
    bool add(uintptr_t, uintptr_t) override { return g_.open = true; }
    Gate& g_;
  } adder(gate);
  struct A : App {
    explicit A(const char* n) : n_(n) {}
    const char* name() const override { return n_; }
    const char* n_;
  } home("home"), app("app");
  alignas(16) static uint8_t mem[256];
  ReserveBank bank(mem, sizeof mem, adder);
  RecoveryRecord rec{};
  NoRestart rs;
  Recovery rv(rec, rs);
  rv.onBoot(ResetCause::PowerOn);
  AppManager apps(&gate);
  gate.open = true;
  apps.push(&home);
  gate.open = false;
  RecoveryLadder ladder(apps, rv, &bank);
  TEST_ASSERT_EQUAL(Rung::ReleasedBanks, ladder.launch(&app).rung);
  TEST_ASSERT_TRUE(bank.released());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_table_adds_up);
  RUN_TEST(test_one_byte_over_does_not_fit);
  RUN_TEST(test_bank_releases_once_with_its_exact_range);
  RUN_TEST(test_bank_add_failure_keeps_it_reserved);
  RUN_TEST(test_empty_bank_releases_nothing);
  RUN_TEST(test_boot_check_floors);
  RUN_TEST(test_force_safe_mode_keeps_count_and_drops_pending);
  RUN_TEST(test_ladder_rung2_uses_the_bank);
  return UNITY_END();
}
