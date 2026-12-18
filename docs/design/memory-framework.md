# AppManager as a low-SRAM memory framework: design note (Intake + Planner)

Status: **design only, no code.** Requested by the owner (`wilcox101-maker`) on 2026-12-18. This note covers
stages 1 and 2 of the owner's five-stage pipeline: **Intake** (viability) and
**Planner** (blueprint). Stages 3 to 5 (Porter, Reviewer, Validator) are later steps, each with its own sign-off.

Evidence tags on every claim:
- **[read]**: read in the primary source cited next to it (file:line at a pinned commit, or a doc page).
- **[measured]**: a number someone measured. The tag names who measured it. **This note measured nothing itself.**
- **[inferred]**: my reasoning from read facts. Not yet checked; each one names the check that would settle it.

Every design part answers the three questions in the owner's quality checklist: **Who guarantees it? Who can verify it? Who
answers if it breaks?** Each part is laid out as **Verify → Authorize → Document → Recover**, with its purpose.

---

## 0. Short answer

AppManager can become a **reusable component** that stops most out-of-memory crashes on ESP32-S3 boards without
PSRAM. It cannot be a true "drop in" fix for other firmware [inferred]. Arduino libraries call `malloc` and `new`
on the shared heap wherever they like, and Arduino-ESP32 ships ESP-IDF as **pre-built libraries**, so Wi-Fi buffer
settings can't be changed without rebuilding them ([Arduino-ESP32 FAQ](https://docs.espressif.com/projects/arduino-esp32/en/latest/faq.html)) [read].
So other projects can adopt it in three tiers (section 3). The first tier, a header-only guard plus telemetry, is
close to drop-in. The full arena model needs the project to run its apps under AppManager.

## 1. INTAKE (viability)

### 1.1 Where the AppManager code is

**No code yet.** This repository was empty when this note was written (2026-12-18), and none of the owner's
other repositories I could read hold the AppManager source; only planning notes describe it [read]. The Porter
stage starts by bringing the existing AppManager scaffold into this repository. This blueprint is written against the architecture in the notes: a stack-based `AppManager`, an
abstract `App` base class, `HomeApp`, PlatformIO + Arduino on ESP32-S3 [read, notes only].

### 1.2 Target hardware facts

| Fact | Tag | Source |
|---|---|---|
| Cardputer ADV uses the Stamp-S3A module, SoC **ESP32-S3FN8**, 8 MB flash | read | [M5Stack Cardputer-Adv docs](https://docs.m5stack.com/en/core/Cardputer-Adv) |
| ESP32-S3FN8 has **no in-package PSRAM**; the S3 has 512 KB internal SRAM, 384 KB ROM | read | [ESP32-S3 datasheet](https://documentation.espressif.com/esp32-s3_datasheet_en.pdf), Table 1-1 and CPU/Memory features |
| The AppManager scaffold notes say "PSRAM enabled" in `platformio.ini` | read | owner's planning notes (2026-12-04) |
| So the scaffold's PSRAM flag is probably wrong for the ADV, and nothing should plan on PSRAM | inferred | Check: boot log heap-region lines, or `ESP.getPsramSize()` = 0 on the device |

### 1.3 What the heap gives us (ESP-IDF, commit `a2c3a03`, 2026-12-16)

| Fact | Tag | Source |
|---|---|---|
| Each memory region is a `multi_heap`, and each `multi_heap` is a **TLSF** pool | read | `components/heap/multi_heap.c`:18, :148 (`tlsf_create_with_pool`) |
| `multi_heap_register(start, size)` makes a standalone heap anywhere; there is no deregister, but once every block is free the memory "can immediately" be reused | read | `components/heap/include/multi_heap.h`:91, :98 |
| `heap_caps_add_region()` adds memory to the **global** heap, permanently | read | [Heap allocation guide](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-reference/system/mem_alloc.html); `heap_caps_init.c`:334 |
| `SOC_RESERVE_MEMORY_REGION(start, end, name)` keeps a region out of the heap at boot | read | `components/heap/include/heap_memory_layout.h`:66 |
| `heap_caps_get_largest_free_block(caps)` is the largest single allocation that will succeed; total free can't tell you that | read | `esp_heap_caps.h`:223, :263 |
| `heap_caps_get_minimum_free_size`, `heap_caps_monitor_local_minimum_free_size_start/stop`, `heap_caps_register_failed_alloc_callback`, `heap_caps_check_integrity_all` exist for measuring and catching failures | read | `esp_heap_caps.h`:80, :251, :275, :330 |
| Heap calls are thread-safe; calling them from an ISR is discouraged and may lose support | read | Heap allocation guide |
| Task stacks come from the heap unless created with `xTaskCreateStatic()` | read | Heap allocation guide |

### 1.4 What the radio needs (ESP-IDF `components/esp_wifi/Kconfig`, same commit)

| Setting | Default | Tag | Source line |
|---|---|---|---|
| `ESP_WIFI_STATIC_RX_BUFFER_NUM` (allocated at `esp_wifi_init`) | 10 | read | Kconfig:25 |
| `ESP_WIFI_DYNAMIC_RX_BUFFER_NUM` | 32 | read | Kconfig:41 |
| `ESP_WIFI_TX_BUFFER` type | dynamic | read | Kconfig:60 |
| `ESP_WIFI_DYNAMIC_TX_BUFFER_NUM` | 32 | read | Kconfig:117 |
| `ESP_WIFI_MGMT_SBUF_NUM` | 32 | read | Kconfig:263 |
| Each buffer is 1.6 KB; Espressif's no-PSRAM minimum profile is static RX 3, dynamic RX 6, dynamic TX 6, RX BA window 6, TCP windows 6 KB | read | [Wi-Fi performance guide](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-guides/wifi-driver/wifi-performance-and-power-save.html) |
| Static Wi-Fi buffers come from the heap at init and are freed at deinit | read | [RAM-usage guide](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-guides/performance/ram-usage.html) |

### 1.5 How others solved it (prior art)

| Project (licence, commit) | What it does | Tag | Source |
|---|---|---|---|
| **Bruce** (AGPL-3.0, `2b6ba4d`) | Reserves a 64 KiB SRAM bank at boot with `SOC_RESERVE_MEMORY_REGION`, later adds it to the heap and holds it with one whole-bank "fence" allocation; frees the fence when Wi-Fi or BLE can't get enough memory | read | `src/modules/wifi/sdr.cpp`:131-132, :178, :198-216 |
| Bruce | Refuses to start Wi-Fi below 15 KiB and BLE below 48 KiB **largest contiguous DMA block**, instead of crashing half-initialised | read | `src/core/radio_mem.h`:2-16, :24-35 |
| Bruce | BLE controller init fails on the Cardputer ADV with ~15.8 kB contiguous left | measured (Bruce authors, in a code comment) | `radio_mem.h`:32 |
| Bruce PR 3139 (merged 2026-11-27) | "Two-tier DMA guard, safe BLE init, Wi-Fi/BLE coexistence" for no-PSRAM boards | read | [PR 3139](https://github.com/BruceDevices/firmware/pull/3139) |
| Bruce PR 3166 (open) | Delays NTP sync 30 s after Wi-Fi connect so short-lived allocations don't fragment the DMA heap | read | [PR 3166](https://github.com/BruceDevices/firmware/pull/3166) |
| **ESP32 Marauder** (MIT, `4a03269`) | `MemoryGuard`: pauses work when free internal heap < 24 KiB or largest block < 8 KiB, resumes only above 40 KiB / 12 KiB (hysteresis); counts rejected allocations; has host unit tests | read | `esp32_marauder/MemoryGuard.h`:12-16, `MemoryGuard.cpp`:11-30, :57-63, `test/test_memory_guard/` |
| **bmorcelli/Launcher** (MIT, `6760c7d`) | Never shares a heap between apps: it writes the chosen firmware to an app partition, sets it bootable and reboots | read | `src/idf/idf_update.cpp`:334 |
| Launcher | Logs free, largest, internal, DMA and PSRAM heap at named points behind `ENABLE_RAM_LOGGING` | read | `src/ram_profile.cpp`:7-17 |
| **LVGL** (MIT, `f5895fc`) | Own TLSF pool (`LV_MEM_SIZE`, default 64 KiB) placeable at a fixed address (`LV_MEM_ADR`); `lv_mem_add_pool`/`lv_mem_remove_pool`; `lv_mem_monitor` reports `free_size`, `max_used`, `frag_pct` | read | `lv_conf_template.h`:37, :57-64; `include/lvgl/stdlib/lv_mem.h`:36-60 |

Nobody in this set gives each app its **own arena that is wiped on exit**. Bruce and Marauder guard the shared
heap; Launcher isolates by rebooting [read, from the sources above]. That is the gap.

### 1.6 Intake gate

**Verdict: viable as a component, not as a transparent drop-in** [inferred, from 1.3-1.5].

| Gate item | Exit evidence | Status |
|---|---|---|
| Problem stated with sources | 1.3-1.5 | done |
| Target hardware facts sourced | 1.2 | done; PSRAM flag needs a device check |
| AppManager code located | repo or folder path | repo named (this one); scaffold code still to be brought in |
| Licences for reuse known | Marauder, Launcher, LVGL are MIT (code reuse with credit). Bruce is AGPL-3.0: **ideas only, no code copied** into an MIT project | done |
| Intake sign-off | the owner or the overseer approves this note's PR | open |

---

## 2. PLANNER (blueprint)

Six parts. Each lists **Purpose**, then Verify → Authorize → Document → Recover, then the three QA questions.
"Porter" below means whichever session implements it; "Validator" is the owner at the bench.

### Part A. Boot-time memory budget and reservation

**Purpose:** the radio and display always get their memory, however fragmented the heap gets later.

- **Design:** at boot, before any app runs, AppManager holds fixed reservations: (1) a **radio bank** sized for the
  Wi-Fi/BLE profile in Part D, (2) the **display frame or line buffer**, DMA-capable, (3) the **app arena** (Part C).
  Use Bruce's pattern, reimplemented: `SOC_RESERVE_MEMORY_REGION` keeps the bank out of the heap; the owner hands it
  over with `heap_caps_add_region` plus a fence allocation when needed (Bruce `sdr.cpp`:178, :201-216) [read].
  Sizes come from measurement, not guesses (Verify).
- **Verify:** boot log prints each reservation's address and size and the free/largest-block numbers after
  reservation. A host test checks the budget table adds up to less than the SRAM left after `.data/.bss`
  (`idf.py size` or `pio run -t size`). Test the test: a budget that over-commits by 1 byte must fail the build.
- **Authorize:** only AppManager reserves or releases a bank. Apps ask through an API; they never call
  `heap_caps_add_region`.
- **Document:** one `memory_budget.h` table: name, size, caps, owner, source for the size.
- **Recover:** if a reservation fails at boot, boot into a minimal "safe mode" home screen that shows the numbers;
  never continue half-reserved.
- **Who guarantees:** ESP-IDF guarantees the reserve macro and caps semantics [read]; AppManager guarantees the
  table. **Who verifies:** CI (budget test) and the boot log on device. **Who answers:** the AppManager owner role.

### Part B. Admission control before launch

**Purpose:** refuse an app that won't fit, with a clear message, instead of crashing mid-run.

- **Design:** each `App` declares a manifest: arena bytes, largest single block, needs Wi-Fi / BLE / SD, stack size.
  Before `push()`, AppManager checks `heap_caps_get_largest_free_block()` and free size for the right caps
  (`MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT`, and `MALLOC_CAP_DMA` for radio and SD) [read, esp_heap_caps.h:263].
  Reuse Marauder's MIT `MemoryGuard` hysteresis model with credit (`MemoryGuard.cpp`:11-30) [read]; radio
  thresholds start from Bruce's 15 KiB / 48 KiB DMA figures as **starting points to re-measure** [measured by
  Bruce authors, not by us].
- **Verify:** host unit tests in the style of Marauder's `test/test_memory_guard` (pass, refuse, hysteresis
  resume). On device: launch each app 50 times in a row and log the numbers; no refusal may be a false one.
- **Authorize:** a manifest is part of the app's code review; raising a number needs the measurement that justifies it.
- **Document:** the manifest is the documentation; the refusal screen shows needed vs available.
- **Recover:** on refusal, AppManager offers "free radio and retry" (Part D) then "restart into this app" (Part F).
- **Who guarantees:** the app author guarantees its manifest. **Who verifies:** CI tests, then Validator's launch
  loop. **Who answers:** the app's owner for a wrong manifest; AppManager's owner for a wrong check.

### Part C. Per-app arena, wiped on exit

**Purpose:** end fragmentation between apps; one app's leaks can't hurt the next.

- **Design:** one reserved SRAM block is turned into a private heap with `multi_heap_register()` at each launch.
  The app gets it through an allocator API (`arena_alloc`, a C++ allocator for containers, a placement helper for
  sprites). On exit, AppManager drops the handle and re-registers the same memory for the next app; ESP-IDF allows
  reuse once all blocks are free (`multi_heap.h`:91) [read]. It must **not** use `heap_caps_add_region`, which can't
  be undone [read]. If the app uses LVGL, point LVGL's pool into the arena (`LV_MEM_ADR` or `lv_mem_add_pool`) [read].
- **Limit, stated plainly:** library code that calls plain `malloc`/`new` still lands in the global heap. Wrapping
  `malloc` globally would also catch Wi-Fi and FreeRTOS allocations from other tasks, so it is **rejected**
  [inferred]. Instead AppManager measures the global heap before launch and after exit; a difference above a set
  slack is reported as a leak with the app's name.
- **Verify:** `multi_heap_get_info` before and after each session; arena must read 100% free after re-register.
  Global-heap delta after exit logged per app. Test the test: a deliberately leaking test app must be flagged.
  `heap_caps_check_integrity_all(true)` at every app switch in debug builds [read, esp_heap_caps.h:330].
- **Authorize:** only AppManager creates or resets arenas. Apps may not keep arena pointers past `onExit()`.
- **Document:** porting guide: "put big buffers in the arena; this is what still goes to the global heap".
- **Recover:** a leak above the slack sets a "clean restart pending" flag and restarts into the home screen at the
  next idle moment (Part F).
- **Who guarantees:** ESP-IDF guarantees TLSF and `multi_heap` behaviour [read]; AppManager guarantees reset.
  **Who verifies:** the leak report on every exit, and the Reviewer reads it. **Who answers:** the app owner for a
  flagged leak; AppManager's owner if a reset ever leaves the arena dirty.

### Part D. Radio lifecycle owned by AppManager

**Purpose:** a late app can't starve Wi-Fi or BLE; bring-up never fails half-way.

- **Design:** apps never call `WiFi.begin()` or BLE init directly; they ask AppManager, which checks the DMA block
  (Part B) before touching the driver, as Bruce does (`radio_mem.h`:2-16) [read]. Radio buffer counts move to
  Espressif's no-PSRAM profile (1.4) [read]. That needs a rebuilt IDF layer: pioarduino's hybrid compile
  (`custom_sdkconfig`) or Arduino as an ESP-IDF component, since stock Arduino-ESP32 ships pre-built libs [read, FAQ].
  Short-lived jobs right after connect (NTP, DNS) are deferred, following Bruce PR 3166 [read].
- **Verify:** heap numbers logged before init, after init, after deinit; deinit must return the heap to within a
  set slack of the "before" number. Throughput check with the reduced buffers (Espressif lists the numbers for
  its own profile) so the trade-off is measured, not assumed.
- **Authorize:** only AppManager changes radio state; the sdkconfig change is a build change and goes through a PR.
- **Document:** the radio profile table and the measured cost of each profile.
- **Recover:** on failure, deinit fully and show the reason; never leave a half-initialised driver (Bruce's stated
  crash cause, `radio_mem.h`:9-13) [read].
- **Who guarantees:** Espressif guarantees the driver and its Kconfig [read]; we guarantee the sequence.
  **Who verifies:** Validator's bench (radio on/off cycles). **Who answers:** AppManager's owner; driver bugs go
  upstream to Espressif with a minimal repro.

### Part E. Telemetry

**Purpose:** every out-of-memory event is visible with the numbers that explain it.

- **Design:** `heap_caps_register_failed_alloc_callback()` records size, caps and caller of any failed allocation
  [read]. Per app session: `heap_caps_monitor_local_minimum_free_size_start/stop` for the low-water mark, and
  `uxTaskGetStackHighWaterMark()` for each task [read, RAM-usage guide]. One log line per event in Launcher's
  `ram_profile` format (free, largest, internal, DMA) [read, `ram_profile.cpp`:7-17], to serial and an SD ring log.
- **Verify:** a test app that allocates until failure must produce exactly one failed-allocation record.
- **Authorize:** telemetry is read-only; it never frees memory itself.
- **Document:** log format in the porting guide.
- **Recover:** the last N records survive a restart (RTC memory or NVS) so the cause of a crash is still readable.
- **Who guarantees / verifies / answers:** ESP-IDF for the hooks [read]; Reviewer checks the format; AppManager's owner.

### Part F. Recovery ladder

**Purpose:** a bad state ends in a known-good state, never a loop of crashes.

Order: (1) refuse the launch; (2) release reservable banks, Bruce-style; (3) deinit radios; (4) restart into the
home screen with a reason flag; (5) after a crash, boot to safe mode with telemetry shown; (6) for an app too big for
any arena, use Launcher's model: run it as its **own firmware image** from an app partition and reboot back
(Launcher `idf_update.cpp`:334) [read]. Each rung is tested by forcing it with a test app.
**Who answers:** AppManager's owner; a rung that loops is a release blocker.

---

## 3. How other projects could adopt it

| Tier | What they take | Changes to their code | Tag |
|---|---|---|---|
| 1. Guard + telemetry | One header: admission check, radio DMA check, failed-alloc hook, log line | Call `guard.allow(n)` before big allocations and radio init | inferred |
| 2. Reservation + arena | Part A and Part C as a library | Move big buffers into the arena; rebuild IDF layer for radio profile | inferred |
| 3. Full AppManager | Apps run as `App` subclasses with manifests | Port each tool into an `App` | inferred |

Licence: MIT, matching Marauder and Launcher, so both can be reused with credit; Bruce code is not copied
(AGPL-3.0) [read: licence files at the commits above]. Licence choice is the owner's; this repo has none yet.

---

## 4. Later stages: gates and sign-offs (not started)

| Stage | Who | Gate to start | Exit evidence | Sign-off |
|---|---|---|---|---|
| 3. Porter (implement) | A Claude session on this repo, one part per PR | This note approved; scaffold code in this repo; PSRAM flag checked | PR per part with host tests, `pio run` size report, CI green, "Not verified on device" list | Overseer reviews the PR |
| 4. Reviewer (audit) | A separate session that did not write the code | Porter PRs open | Written audit against this note: every [inferred] item either now measured or still open | Overseer |
| 5. Validator (gatekeeper) | The owner at the bench, from a bench sheet with **Source basis** per row | Reviewer audit passed | Log lines for: 50-launch loop, radio on/off cycles, leak-test app flagged, safe-mode recovery | **Owner** |

## 5. Open items for the owner

1. Where is the existing AppManager scaffold? It needs to come into this repo before Porter starts.
2. Is `board_build.arduino.memory_type`/PSRAM set in its `platformio.ini`? The ADV's ESP32-S3FN8 has no PSRAM.
3. Which licence for this repo (MIT would match Marauder and Launcher)?

## Sources (pinned)

- ESP-IDF `a2c3a03` (2026-12-16): `components/heap/`, `components/esp_wifi/Kconfig`; docs: heap allocation, RAM
  usage, Wi-Fi performance (links above).
- Bruce `BruceDevices/firmware` main `2b6ba4d` (2026-11-12); PRs 3139, 3166.
- ESP32 Marauder `justcallmekoko/ESP32Marauder` `4a03269` (2026-12-15).
- Launcher `bmorcelli/Launcher` `6760c7d` (2026-12-17).
- LVGL `lvgl/lvgl` `f5895fc` (2026-12-17).
- M5Stack Cardputer-Adv docs; ESP32-S3 datasheet; Arduino-ESP32 FAQ.
