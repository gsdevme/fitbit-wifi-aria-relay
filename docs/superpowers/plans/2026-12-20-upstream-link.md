# Upstream Link Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The relay joins the home Wi-Fi (optionally BSSID-pinned), reconnects forever with capped exponential backoff, records the upstream DNS server and shows its state on the onboard LED.

**Architecture:** A new ESP-IDF-free component `components/backoff/` holds the schedule and is host-tested with Unity. `main/wifi_sta.c` drives `esp_wifi` from event handlers and a one-shot `esp_timer`; `main/status_led.c` blinks GPIO8 from a periodic `esp_timer`. `main/main.c` wires them up only when the site config is valid.

**Tech Stack:** C11, ESP-IDF v5.5.7 (`esp32c3`), Unity v2.7.0 via CMake FetchContent, bats, shellcheck.

**Spec:** `docs/superpowers/specs/2026-12-20-upstream-link-design.md` (parent: `docs/superpowers/specs/2026-12-19-aria-relay-firmware-design.md`, phase 2).

## Global Constraints

- Target `esp32c3`, ESP-IDF v5.5.7. No new third-party dependencies.
- Pure logic lives in ESP-IDF-free components under `components/`, host-tested in `tests/host/` with `-Wall -Wextra -Werror`.
- Never log the passphrase (length only, as phase 1 does).
- Never abort, `ESP_ERROR_CHECK`, or reboot on a runtime failure: log with `ESP_LOGE` and carry on.
- Wi-Fi starts only when `site_config_load()` returns `ESP_OK` and `SITE_CONFIG_OK`.
- Doc blocks (Doxygen `@file`/`@brief`) on every file and function; no narrating inline comments (see CLAUDE.md "Code comments").
- Commits: Conventional Commits, no `chore`, subject ≤ 72 chars, body ends with `Refs #7`, then the trailer lines:
  `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>` and
  `Claude-Session: https://claude.ai/code/session_016xSfYfJYcrcDv98H41G7rX`.
- Firmware build: `docker run --rm --user "$(id -u):$(id -g)" -v "$PWD:/project" -w /project -e IDF_TARGET=esp32c3 -e IDF_COMPONENT_MANAGER=0 -e CCACHE_DISABLE=1 espressif/idf:v5.5.7 idf.py build` must succeed with no new warnings.

## Review Focus

1. Wrong passphrase or AP absent: the relay retries forever at the backoff schedule, LED fast-blinks, no reboot (Task 3 code review + smoke test).
2. BSSID pinned but only other APs with the same SSID visible: stays unjoined and keeps retrying; never falls back to another AP (Task 3: `bssid_set` copied from config).
3. Duplicate disconnect events while a retry timer is already armed: no error spam, no double-armed timer (Task 3: stop the timer before `esp_timer_start_once`).
4. Retry counter running for weeks: saturates, delay stays 30 s (Task 1 test `test_saturates_without_wrapping`).
5. Default `nvs` init failure makes `esp_wifi_init` fail: logged, LED off, status loop still runs (Task 3).

---

### Task 1: Backoff schedule component

**Files:**
- Create: `components/backoff/include/backoff.h`, `components/backoff/backoff.c`, `components/backoff/CMakeLists.txt`
- Create: `tests/host/test_backoff.c`
- Modify: `tests/host/CMakeLists.txt` (add a `test_backoff` executable + `add_test`, same shape as `test_site_config`)

**Interfaces:**
- Produces:
  ```c
  #define BACKOFF_BASE_MS 1000u
  #define BACKOFF_CAP_MS  30000u
  typedef struct { uint32_t attempt; } backoff_t;
  void     backoff_reset(backoff_t *b);    /* attempt = 0 */
  uint32_t backoff_next_ms(backoff_t *b);  /* delay for current attempt, then attempt++ (saturating at UINT32_MAX) */
  ```
  Delay = `BACKOFF_BASE_MS << attempt`, capped at `BACKOFF_CAP_MS`; must not shift by ≥ 32 bits.
  `components/backoff/CMakeLists.txt`: `idf_component_register(SRCS "backoff.c" INCLUDE_DIRS "include")`.

- [ ] **Step 1: Write the failing tests** in `tests/host/test_backoff.c`:
  - `test_schedule_doubles_then_caps`: fresh `backoff_t b; backoff_reset(&b);` → successive calls return 1000, 2000, 4000, 8000, 16000, 30000, 30000, 30000.
  - `test_reset_restarts_schedule`: three calls, `backoff_reset`, next call returns 1000.
  - `test_saturates_without_wrapping`: `b.attempt = UINT32_MAX - 1;` → returns 30000 twice; `b.attempt == UINT32_MAX` afterwards.
  - `test_large_attempt_is_capped`: `b.attempt = 40;` → returns 30000.
- [ ] **Step 2: Run and confirm failure** — `cmake -S tests/host -B build/host && cmake --build build/host` fails (missing `backoff.h`).
- [ ] **Step 3: Implement** `backoff.h` / `backoff.c` per Interfaces, with doc blocks.
- [ ] **Step 4: Run** `cmake --build build/host && ctest --test-dir build/host --output-on-failure` — both `test_site_config` and `test_backoff` pass.
- [ ] **Step 5: Commit** `feat(firmware): add capped exponential backoff schedule`.

### Task 2: Status LED driver

**Files:**
- Create: `main/status_led.h`, `main/status_led.c`
- Modify: `main/CMakeLists.txt` (add `status_led.c` to SRCS; add `esp_driver_gpio esp_timer` to REQUIRES)

**Interfaces:**
- Produces:
  ```c
  typedef enum { STATUS_LED_OFF, STATUS_LED_CONNECTING, STATUS_LED_UP, STATUS_LED_SCALE } status_led_state_t;
  esp_err_t status_led_init(void);              /* GPIO8 output, LED off, starts 100 ms periodic esp_timer */
  void      status_led_set(status_led_state_t s); /* safe to call from any task or esp_timer callback */
  ```
- Values: `STATUS_LED_GPIO 8`, active-low (drive 0 = on). Tick 100 ms. OFF: off. CONNECTING: toggle every tick (5 Hz blink). UP: solid on. SCALE (reserved for phase 3): within each 10-tick (1 s) cycle, on at ticks 0 and 2, off otherwise. The state variable is shared between tasks: use a `volatile` enum read once per tick (single-core, word-sized) or a `portMUX`; say which in the doc block.

- [ ] **Step 1: Implement** per Interfaces with doc blocks. A failing `gpio_config` or timer create is logged and returns the error; it never aborts.
- [ ] **Step 2: Temporarily wire** `status_led_init()` + `status_led_set(STATUS_LED_OFF)` into `app_main` (Task 3 completes the wiring) and run the docker IDF build — succeeds, no warnings.
- [ ] **Step 3: Commit** `feat(firmware): add status LED driver`.

### Task 3: STA join, reconnect and DNS capture

**Files:**
- Create: `main/wifi_sta.h`, `main/wifi_sta.c`
- Modify: `main/main.c`, `main/CMakeLists.txt` (SRCS `wifi_sta.c`; REQUIRES add `esp_wifi esp_netif esp_event backoff`)

**Interfaces:**
- Consumes: `backoff_t`, `backoff_reset`, `backoff_next_ms` (Task 1); `status_led_set` (Task 2); `site_config_t` (`wifi_ssid`, `wifi_pass`, `bssid_set`, `bssid.b`) from `site_config.h`.
- Produces:
  ```c
  typedef enum { WIFI_STA_STOPPED, WIFI_STA_CONNECTING, WIFI_STA_UP } wifi_sta_state_t;
  esp_err_t        wifi_sta_start(const site_config_t *cfg);
  wifi_sta_state_t wifi_sta_state(void);
  bool             wifi_sta_upstream_dns(esp_ip4_addr_t *out); /* false until an IP with a DNS server has been obtained */
  bool             wifi_sta_ip(esp_ip4_addr_t *out);           /* false unless WIFI_STA_UP */
  ```

- [ ] **Step 1: Implement `wifi_sta_start`**: `esp_netif_init`, `esp_event_loop_create_default`, `esp_netif_create_default_wifi_sta`, `esp_wifi_init(WIFI_INIT_CONFIG_DEFAULT())`, register handlers for `WIFI_EVENT_STA_START`, `WIFI_EVENT_STA_DISCONNECTED`, `IP_EVENT_STA_GOT_IP`; `wifi_config_t.sta`: SSID/password copied with bounded copies, `threshold.authmode = WIFI_AUTH_WPA2_PSK`, `scan_method = WIFI_ALL_CHANNEL_SCAN`, `sort_method = WIFI_CONNECT_AP_BY_SIGNAL`, `bssid_set`/`bssid` from config; `esp_wifi_set_mode(WIFI_MODE_STA)`, `esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N)`, `esp_wifi_start`. Any failing call: `ESP_LOGE` with `esp_err_to_name`, `status_led_set(STATUS_LED_OFF)`, return the error.
- [ ] **Step 2: Event behaviour**:
  - `STA_START`: state CONNECTING, LED CONNECTING, `esp_wifi_connect()` immediately.
  - `STA_DISCONNECTED` (also fires on a failed join): state CONNECTING, LED CONNECTING, clear stored IP; `delay = backoff_next_ms(&b)`; log `upstream disconnected (reason %d), retry in %u ms`; `esp_timer_stop` then `esp_timer_start_once(retry_timer, delay * 1000)`; the timer callback calls `esp_wifi_connect()` (log its error, never abort).
  - `GOT_IP`: `backoff_reset`, store IP, read `esp_netif_get_dns_info(netif, ESP_NETIF_DNS_MAIN, &dns)` and store `dns.ip.u_addr.ip4` when non-zero, state UP, LED UP, log `upstream up: ip IPSTR dns IPSTR`.
- [ ] **Step 3: Wire into `main/main.c`**: `status_led_init()` before config load; on a valid config call `wifi_sta_start(&cfg)` after `log_site_config`; otherwise leave LED OFF. Extend the 10 s status loop: after the config line, when Wi-Fi was started, log `upstream connecting` or `upstream up: ip ... dns ...`. Update the `@file` block (phase 2: joins upstream; AP still later).
- [ ] **Step 4: Verify** the docker IDF build succeeds without warnings; host tests still pass.
- [ ] **Step 5: Commit** `feat(firmware): join upstream Wi-Fi with BSSID pin and backoff`.

### Task 4: Clean-ups and docs

**Files:**
- Modify: `partitions.csv` (the `site` row gets `readonly` in the Flags column: `site, data, nvs, 0x10000, 0x4000, readonly`)
- Modify: `components/site_config/include/site_config_nvs.h:28-29`, `components/site_config/site_config_nvs.c:44-45` (wrong-type doc: IDF may return `ESP_ERR_NVS_NOT_FOUND` or `ESP_ERR_NVS_TYPE_MISMATCH`; the former is treated as absent, the latter is reported as that key's parse error — check the code and describe what it actually does)
- Modify: `README.md` and `CLAUDE.md` docker one-liners: add `--user "$(id -u):$(id -g)"` (Linux hosts otherwise get a root-owned `build/`); check the image still builds as non-root (if it needs `HOME`, add `-e HOME=/tmp`).
- Modify: `README.md`: serial-log section gains the phase 2 lines (`upstream up: ...`, `upstream disconnected (reason N), retry in ... ms`) and the LED table (off / fast blink / solid / double blink reserved); new "Bench tooling on macOS" subsection: esptool via `uv tool install esptool`; NVS image via `NVS_PARTITION_GEN="uv run --no-project --with esp-idf-nvs-partition-gen python -m esp_idf_nvs_partition_gen" scripts/gen-site-nvs.sh`; serial via `uv run --with pyserial python -m serial.tools.miniterm <port> 115200`; Docker cannot pass USB through on macOS, so flashing runs natively.

- [ ] **Step 1: Make the edits.**
- [ ] **Step 2: Verify**: docker IDF build (with the new `--user` flag) succeeds and `build/partition_table` shows the `site` partition read-only; `bats tests/`; `git ls-files -z '*.sh' | xargs -0 shellcheck`; `actionlint`; host tests.
- [ ] **Step 3: Commit** as two commits: `fix(firmware): mount the site partition read-only` (partitions.csv) and `docs: add macOS bench tooling and phase 2 serial log` (README, CLAUDE.md, doc fix).

### After the tasks (orchestrator)

- Smoke test on the connected board: flash bootloader, partition table and app (not the merged image, which wipes `site`), read serial: `site config ok`, `upstream up: ip ... dns ...`.
- PR `feat(firmware): join upstream Wi-Fi with backoff and status LED`, body `Closes #7`, then the merge gate. Bench criteria are owner-confirmed.
