# Reviewer audit: code vs design note (stage 4)

Date 2026-12-18. Scope: `main` at `c055fa0` (Parts A, B, C, D, F) plus PR 10 at `56a16c5` (Part E), checked
against [`docs/design/memory-framework.md`](../design/memory-framework.md). Written by a session that did not
write the code. **Nothing here ran on hardware**; host tests only.

Tags: **[read]** = read in the pinned source named next to it; **[inferred]** = reasoning, with the check that
settles it; **[host]** = shown by a host unit test in this PR.

Sources read (pinned): ESP-IDF `v5.5.6` (the IDF pioarduino 55.03.313 ships, its `platform.json`), TLSF submodule
`2867f68`; arduino-esp32 `3.3.13`; Bruce `2b6ba4d`; ESP-IDF Wi-Fi guide `docs/en/api-guides/wifi.rst` at v5.5.6.

## 1. Bugs fixed in this PR

| # | Part | Bug | Source | Fix | Proof |
|---|---|---|---|---|---|
| 1 | B | `MemoryGuard` adds `arenaBytes` to the shared-heap need and the largest-block need, but the arena is a static `.bss` block reserved at boot (`memory_budget.h`) that never comes from the heap. A 48 KiB arena app needs 72 KiB free and a 56 KiB block, so it is refused falsely. The design's Verify says "no refusal may be a false one". | `MemoryGuard.cpp`:41-44 vs `main.cpp`:95, `AppManager.cpp`:45 [read] | Count only `stackBytes` and `largestBlockBytes`; `AppManager::push` already checks the arena | [host] new test fails before, passes after |
| 2 | F | Rung 2 releases the radio bank for **any** refusal, including a full stack or an arena held by a suspended app. `heap_caps_add_region` is permanent until restart (`heap_caps_init.c`:226-242 [read]), so the bank is lost for a refusal only rung 3 can fix. | `Recovery.cpp`:189 | Rung 2 only for `Refused` and `RadioUnavailable` | [host] two new tests |
| 3 | D | The lean env's Wi-Fi buffer counts (static RX 3, dynamic RX 6, dynamic TX 6) are **thrown away at runtime**: `wifiLowLevelInit()` replaces them with static RX 4, dynamic RX 32, dynamic TX 32 unless `WiFi.useStaticBuffers(true)` was called first. | arduino-esp32 `WiFiGeneric.cpp`:232-243, :280-287 [read] | Lean env defines `APPMGR_WIFI_SDKCONFIG_BUFFERS`; the driver calls `useStaticBuffers(true)` before `WiFi.mode` | CI build only; bench row V3 |
| 4 | D | A half-way init is reported as cleanly torn down when it isn't. Wi-Fi: if `esp_wifi_start` fails, `getMode()` says off, so `WiFi.mode(WIFI_OFF)` returns true without `esp_wifi_deinit`. BLE: a failed `BLEDevice::init()` never sets `initialized`, so `deinit()` returns at once with the controller still up. `RadioManager` also discarded the deinit result on this path. | `WiFiGeneric.cpp`:602-627, :715-718; `BLEDevice.cpp`:288-448, :1084-1086 [read] | Driver checks `esp_wifi_get_mode` == `ESP_ERR_WIFI_NOT_INIT` and the BT controller status; `RadioManager` records the cycle with `DEINIT-FAILED` | [host] new test; device path bench row V4 |

Not fixed (needs a decision or a bench): actually tearing down a half-up driver. Arduino keeps its own
`lowLevelInitDone` flag private, so calling `esp_wifi_deinit()` by hand would leave Arduino out of step; `btStop()`
under a half-up Bluedroid is unproven. Bruce avoids the case by refusing before init (`radio_mem.h`:2-16 [read]),
which Part D already does.

## 2. Gaps against the design (not bugs)

| Part | Design says | Code does | Weight |
|---|---|---|---|
| A | Reserve the display buffer too | No display row; M5GFX allocates its own | Open; needs a size from the bench |
| A | `SOC_RESERVE_MEMORY_REGION` + fence (Bruce) | `.bss` buffer + `heap_caps_add_region` | Fine: `add_region` only rejects overlap with registered heaps (`heap_caps_init.c`:245-297 [read]); `.bss` is not one |
| A/D | 49 KiB bank "BLE floor + 1 KiB" | TLSF control for a 50,156 B pool is about 790 B (fl 11 × sl 16 lists; `tlsf.c`:30-57, `multi_heap.c`:138-158 [read]), so the bank's largest block is about 49.3 KiB, clearing 48 KiB by about 200 B [inferred]. Bruce's 48 KiB is a margin over a measured 15.8 KiB failure, not a measured BLE need, and Bruce's bank is 64 KiB (`radio_mem.h`:27-37 [read]) | Bench row V5 |
| B | `needsSd` checked against DMA | Field exists, nothing reads it | Open |
| C | Arena via `multi_heap_register` | o1heap | Fine, and documented in `AppArena.h`; the design note should say so. o1heap rounds every block up to a power of two, so a 48 KiB arena can't hand out one 48 KiB block (largest is under 32 KiB). `push` compares `arenaBytes` to raw size, not to `worstCaseBytes()` |
| C | `heap_caps_check_integrity_all(true)` at every app switch in debug builds | Not called; only `o1heapDoInvariantsHold` on the arena | Open, small |
| C | Leak above slack → "clean restart pending" (Part F) | `RestartReason::LeakSlack` exists, nothing sets it | Open |
| D | "Espressif's minimum no-PSRAM profile" | Five of the S3 row's values. The S3 Minimum column also sets `LWIP_IRAM_OPTIMIZATION` off and instruction cache 16 KB / 4 ways (`wifi.rst`:3504-3565 [read]); on the S3, IRAM and DRAM share SRAM, so those free heap [inferred] | Comment overstates; adding them is a design choice for the owner |
| D | Per-task heap tracking (survey pathway 3) | Lean env sets `CONFIG_HEAP_TASK_TRACKING=y`, but no code reads it | Costs heap for nothing until apps get their own task |
| D | Defer NTP/DNS after connect (Bruce PR 3166) | Not built | N/A until an app connects |
| E | Per-session stack high water "for each task" | `stackHighWater()` reads the loop task's lifetime mark, not the session's | Label it as lifetime, or drop it |
| E | `startLowWater()` "false if one is already running" | IDF 5.5.6 `heap_caps_monitor_local_minimum_free_size_start()` always returns `ESP_OK` and mallocs its array with an `assert` (`heap_caps.c`:314-343 [read]) | Telemetry tracks ownership itself, so OK; the assert can abort on an empty heap at launch |
| E | SD ring log | RTC ring of 16 | Deviation; RTC keeps over panic, which the design asks |
| F | Rung 6 own-image | Not built | The owner's call (device write) |
| F | Any `esp_restart()` not made by `Recovery` counts as a bad boot | `Recovery.cpp`:126 | OTA or a library restart will count; note in the porting guide |

## 3. Checked and correct

- Leak bracket: LeakMonitor reads before Telemetry's monitor malloc and after its free (`ObserverPair` order), and
  sits inside the radio bracket, so neither counts as the app's leak.
- Failed-alloc hook: called from `HEAP_IRAM_ATTR` code after the heap lock is released (`heap_caps.c`:49-53 [read]);
  the hook is IRAM, takes a `portMUX`, and only stores numbers.
- RTC record: magic, version and FNV check value; cleared on power-on and external reset.
- o1heap arena alignment: `alignas(16)` matches `O1HEAP_ALIGNMENT` on 32-bit.

## 4. Bench rows for the owner (Validator)

Each row's **Source basis** is the line cited. Flash only builds from CI.

| Row | Do | Pass | Source basis |
|---|---|---|---|
| V1 | Boot both envs; copy `[heap]` and `[budget]` lines | `UNDER-FLOOR` absent; lean `free` higher than stock | design A Verify |
| V2 | `w` then any key, 50 times; same for `b` | No `RETAINED`, no `DEINIT-FAILED`, `free` back within 1 KiB | design D Verify |
| V3 | `w` on each env; compare `[radio] before` minus `up` | Lean env's Wi-Fi cost is lower than stock's (static RX 3 vs 4 buffers of 1.6 KB at init; dynamic caps 6 vs 32 under load) | fix 3; `wifi.rst` S3 table |
| V4 | Build with `-DAPPMGR_RADIO_BANK_BYTES=0` and lower the guard's Wi-Fi floor so `w` reaches the driver with too little heap | If init fails, the `[radio]` line shows `DEINIT-FAILED` when the driver stayed up; the next `w` does not crash | fix 4 |
| V5 | With heap tight, `b` | `[ladder] rung=released-banks` then BLE up; if refused, record `dma_largest` | gap A/D |
| V6 | `a` | Exactly one `alloc-failed` event | design E Verify |
| V7 | `p` three times inside a minute | Third boot `mode=safe-mode`; after 60 s `bad=0` | design F |
| V8 | Check M5Cardputer 1.1.1 reads the ADV keyboard | Keys respond | build note |
