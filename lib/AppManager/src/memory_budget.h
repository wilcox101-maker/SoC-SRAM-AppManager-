// memory_budget.h: what AppManager sets aside at boot (design note Part A).
// One table: name, size, owner, and where the size comes from. Every size is
// a starting value until the Validator bench measures it; override with the
// build flag named next to it.
//
// How each one is held:
// - App arena: a static, aligned .bss buffer, so the boot heap never has it to
//   fragment. o1heap runs inside it per app (Part C).
// - Radio bank: also a static .bss buffer, untouched until rung 2 of the
//   recovery ladder (Part F) gives it to the heap with heap_caps_add_region().
//   That call is permanent until the next restart (ESP-IDF v5.5.6
//   components/heap/heap_caps_init.c:226-242; the heap guide says added
//   regions can't be removed), and a restart (rung 4) restores the bank.
//   It takes the caps of the region its address falls in; all internal SRAM
//   on the S3 is DIRAM/DRAM with MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA
//   (components/heap/port/esp32s3/memory_layout.c:45-48, :62-63, :88-97), so
//   the radio drivers can use it.
//   Idea credit: Bruce keeps a 64 KiB bank out of the heap at boot and hands
//   it to Wi-Fi/BLE when they run short (src/modules/wifi/sdr.cpp:178-216 at
//   2b6ba4d, AGPL-3.0, idea only, no code copied). Bruce uses a fixed address
//   with SOC_RESERVE_MEMORY_REGION and notes that a reserve overlapping .bss
//   aborts at boot (sdr.cpp:126-130); a .bss buffer has no fixed address to
//   collide with, so it is used here instead.
// - Display: none. The demo draws straight to the panel (240x135). A full
//   16-bit sprite would be 240*135*2 = 64,800 B; add a row here if one is used.
#pragma once

#include <cstddef>
#include <cstdint>

#ifndef APPMGR_ARENA_BYTES
#define APPMGR_ARENA_BYTES (48 * 1024)
#endif

// Sized for BLE: Bruce refuses BLE below a 48 KiB largest DMA block
// (src/core/radio_mem.h:24-35, measured by Bruce's authors, not by us), plus
// 1 KiB for the heap's own headers. 0 turns the bank off.
#ifndef APPMGR_RADIO_BANK_BYTES
#define APPMGR_RADIO_BANK_BYTES (49 * 1024)
#endif

namespace appmgr {

struct Reservation {
  const char* name;
  size_t bytes;
  const char* owner;
  const char* source;
};

constexpr Reservation kBudget[] = {
    {"app-arena", APPMGR_ARENA_BYTES, "AppManager (Part C)", "starting value; bench measures peak use"},
    {"radio-bank", APPMGR_RADIO_BANK_BYTES, "AppManager (Parts A, D, F)", "Bruce radio_mem.h BLE floor + 1 KiB"},
};
constexpr size_t kBudgetCount = sizeof(kBudget) / sizeof(kBudget[0]);

// Policy, not a chip limit: reservations together may take at most a
// quarter of the S3's 512 KB internal SRAM (ESP32-S3 datasheet Table 1-1),
// so the shared heap keeps the rest. The linker still has the final say:
// .bss that does not fit fails the build.
constexpr size_t kReserveCeiling = 128 * 1024;

constexpr size_t budgetTotal(const Reservation* r, size_t n) {
  return n == 0 ? 0 : r[0].bytes + budgetTotal(r + 1, n - 1);
}
constexpr bool budgetFits(const Reservation* r, size_t n, size_t ceiling) {
  return budgetTotal(r, n) <= ceiling;
}

static_assert(budgetFits(kBudget, kBudgetCount, kReserveCeiling),
              "memory_budget.h: reservations exceed kReserveCeiling");
static_assert(APPMGR_ARENA_BYTES % 16 == 0 && APPMGR_RADIO_BANK_BYTES % 16 == 0,
              "memory_budget.h: sizes must be multiples of 16");

// What the shared heap must still have once everything above is set aside.
// If it doesn't, boot goes to safe mode (Part A, Recover). Starting values:
// MemoryGuard's resume floor (Marauder MemoryGuard.h:12-16) and Bruce's
// Wi-Fi DMA floor (radio_mem.h:24-35).
struct BootFloors {
  size_t internalFree = 40 * 1024;
  size_t dmaLargest = 15 * 1024;
};

}  // namespace appmgr
