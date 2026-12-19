# Firmware phase 1: ESP-IDF scaffold, CI build and releases — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** An `esp32c3` ESP-IDF app that loads and validates site config from its own NVS partition at boot, with host unit tests, a CI firmware build and release assets. No radio behaviour.

**Architecture:** Pure C config parsing/validation (`components/site_config/site_config.c`, no ESP-IDF includes) is unit-tested on the host with plain CMake + Unity. A thin IDF glue file reads NVS strings into that parser. A shell script turns a friendly `KEY=value` site-config file into the CSV that `nvs_partition_gen.py` turns into an NVS image. CI runs host tests and the IDF build in the existing `ci` job; release-please gets a second job that attaches four `.bin` files to each release.

**Tech Stack:** ESP-IDF v5.5.7, C11, CMake ≥ 3.16, Unity v2.7.0 (FetchContent), bash + bats, GitHub Actions (`espressif/esp-idf-ci-action` v1.2.0).

**Spec:** `docs/superpowers/specs/2026-12-19-aria-relay-firmware-design.md` (phase 1) and issue #10.

## Decisions (the four open points)

- **Site-config format:** `site-config.conf`, one `key=value` per line, `#` comments, blank lines ignored, value taken verbatim after the first `=` (no quoting). Committed `site-config.conf.example`. `scripts/gen-site-nvs.sh` converts it to CSV and runs `nvs_partition_gen` (pip package `esp-idf-nvs-partition-gen`, so users need no IDF install). All values are stored as NVS strings in namespace `site`; the firmware parses them, so parsing stays host-testable.
- **Host tests:** plain CMake + Unity fetched with `FetchContent` pinned to commit `b6763fbd9cedfacaa89e2ad9fd00d615a234e355` (v2.7.0), under `tests/host/`. Agents need only `cmake` and a C compiler (`brew install cmake`).
- **Release assets:** `aria-relay-<version>-bootloader.bin`, `-partition-table.bin`, `-app.bin`, `-merged.bin` (merged = `idf.py merge-bin`; bootloader + partition table + app, never site config).
- **App version:** top-level `CMakeLists.txt` reads `version.txt` into `PROJECT_VER` before `project()`. The release-please PR bumps `version.txt`, so the tagged commit builds with the release version.

## Global Constraints

- Target `esp32c3`, 4 MB flash; ESP-IDF pinned to `v5.5.7` (docker image `espressif/idf:v5.5.7`).
- Third-party Actions pinned to full SHA with version comment: `espressif/esp-idf-ci-action@e6f5c74232b1ccd4c97ed641f1e48553853f1fd5 # v1.2.0`.
- No site values anywhere in the repo: the example uses placeholders only (`CHANGE_ME`, `00:00:00:00:00:00`-style). Real file `site-config.conf` is gitignored.
- The passphrase is never logged.
- Site config lives in partition `site` (subtype nvs), separate from the default `nvs`. Never erase the `site` partition from firmware.
- No MQTT. ESP-IDF code is Apache-2.0; nothing copied from `esp32_nat_router`.
- Scripts: doc block at top of file and each function, no narrating inline comments; shellcheck clean. YAML may be commented generously.
- Conventional Commits, no `chore`, `Refs #10` (commit-msg hook appends it).
- `esp-idf-ci-action` runs `bash -c '... && <command>'`: the `command:` input must not contain single quotes.

## NVS keys (namespace `site`)

| key | required | rule |
|---|---|---|
| `wifi_ssid` | yes | 1–32 bytes |
| `wifi_pass` | yes | 8–63 printable ASCII (0x20–0x7E), or exactly 64 hex digits |
| `bssid` | no | one MAC; absent = not pinned |
| `allow_macs` | yes | 1–4 MACs, comma-separated, spaces around entries allowed, no empty entries |
| `tx_power` | yes | integer 8–84 (quarter-dBm, `esp_wifi_set_max_tx_power` units) |
| `ap_hidden` | no | `0` or `1`; absent = `0` |

MAC syntax: six two-digit hex octets separated by `:` or `-` (one separator style per MAC), case-insensitive.

## Partition table (`partitions.csv`)

```
# Name,   Type, SubType, Offset,  Size
nvs,      data, nvs,     0x9000,  0x6000
phy_init, data, phy,     0xf000,  0x1000
site,     data, nvs,     0x10000, 0x4000
factory,  app,  factory, 0x20000, 0x1E0000
```

The NVS image is generated with size `0x4000` and flashed at `0x10000`.

## Review Focus

1. A passphrase containing `,` `"` `=` or leading/trailing spaces must reach NVS byte-for-byte (Task 2 bats test).
2. MAC case and separators: `AA:bb:CC:dd:EE:ff` and `aa-bb-cc-dd-ee-ff` both parse; mixed separators, 5 octets, single-digit octets and trailing junk are rejected (Task 1 tests).
3. Length edges: SSID 32 ok / 33 rejected / empty rejected; passphrase 7 rejected, 8 and 63 ok, 64 hex ok, 64 non-hex rejected (Task 1 tests).
4. `allow_macs` with spaces after commas parses; a trailing comma, empty entry or a fifth MAC is rejected (Task 1 tests).
5. A never-flashed or missing `site` partition, or a missing namespace, is reported as missing config at boot, does not crash or reboot-loop, and the partition is not erased (Task 3 glue; reviewer checks `site_config_nvs.c`, bench confirms).

---

### Task 1: Pure site-config parser + host test harness

**Files:**
- Create: `components/site_config/include/site_config.h`
- Create: `components/site_config/site_config.c`
- Create: `tests/host/CMakeLists.txt`
- Create: `tests/host/test_site_config.c`

**Interfaces:**
- Produces (in `site_config.h`, plain C, `<stdbool.h>`, `<stddef.h>`, `<stdint.h>` only):

```c
#define SITE_CONFIG_MAX_ALLOW 4

typedef struct { uint8_t b[6]; } mac_addr_t;

typedef struct {
    const char *wifi_ssid, *wifi_pass, *bssid, *allow_macs, *tx_power, *ap_hidden; /* NULL = absent */
} site_config_raw_t;

typedef struct {
    char wifi_ssid[33];
    char wifi_pass[65];
    bool bssid_set;
    mac_addr_t bssid;
    mac_addr_t allow[SITE_CONFIG_MAX_ALLOW];
    size_t allow_count;
    int8_t tx_power;
    bool ap_hidden;
} site_config_t;

typedef enum {
    SITE_CONFIG_OK = 0,
    SITE_CONFIG_ERR_SSID,
    SITE_CONFIG_ERR_PASS,
    SITE_CONFIG_ERR_BSSID,
    SITE_CONFIG_ERR_ALLOW_MACS,
    SITE_CONFIG_ERR_TX_POWER,
    SITE_CONFIG_ERR_AP_HIDDEN,
} site_config_err_t;

bool mac_parse(const char *s, mac_addr_t *out);
site_config_err_t site_config_parse(const site_config_raw_t *raw, site_config_t *out);
const char *site_config_err_str(site_config_err_t err); /* e.g. "wifi_ssid missing or invalid (1-32 bytes)" */
```

`site_config_parse` checks fields in the enum order and returns the first failure; `out` is only meaningful on `SITE_CONFIG_OK`. A required field that is NULL fails with that field's error. An empty string for an optional field (`bssid`, `ap_hidden`) counts as absent.

- [ ] **Step 1: Write `tests/host/CMakeLists.txt`**: `cmake_minimum_required(VERSION 3.16)`, `project(aria_relay_host_tests C)`, C11, `-Wall -Wextra -Werror`, FetchContent Unity at `GIT_REPOSITORY https://github.com/ThrowTheSwitch/Unity.git` / `GIT_TAG b6763fbd9cedfacaa89e2ad9fd00d615a234e355 # v2.7.0`, executable `test_site_config` from the test file plus `../../components/site_config/site_config.c`, include `../../components/site_config/include`, `enable_testing()` + `add_test`. Doc comment at top saying what it is and how to run it.

- [ ] **Step 2: Write the failing tests in `tests/host/test_site_config.c`** (Unity, `setUp`/`tearDown` empty, `main` runs all). A helper `valid_raw()` returns ssid `"HomeNet"`, pass `"correcthorse"`, bssid NULL, allow `"aa:bb:cc:dd:ee:ff"`, tx `"34"`, hidden NULL. Tests:
  - `test_mac_parse_colon_mixed_case`: `"AA:bb:CC:dd:EE:ff"` → true, bytes `{0xaa,0xbb,0xcc,0xdd,0xee,0xff}`.
  - `test_mac_parse_hyphen`: `"01-23-45-67-89-ab"` → true.
  - `test_mac_parse_rejects`: false for `"aa:bb:cc:dd:ee"`, `"aa:bb:cc:dd:ee:ff:00"`, `"aa:bb-cc:dd:ee:ff"`, `"a:bb:cc:dd:ee:ff"`, `"aa:bb:cc:dd:ee:fg"`, `"aa:bb:cc:dd:ee:ff "`, `""`, `NULL`.
  - `test_valid_minimal`: OK; ssid/pass copied; `bssid_set` false; `allow_count` 1; `tx_power` 34; `ap_hidden` false.
  - `test_valid_full`: bssid `"11:22:33:44:55:66"` → `bssid_set` true; allow `"aa:bb:cc:dd:ee:ff, 11-22-33-44-55-66"` → count 2; hidden `"1"` → true.
  - `test_ssid_edges`: 32 `'a'`s OK; 33 → `ERR_SSID`; `""` → `ERR_SSID`; NULL → `ERR_SSID`.
  - `test_pass_edges`: 7 chars → `ERR_PASS`; 8 and 63 OK; 64 hex digits OK; 64 chars with a `'g'` → `ERR_PASS`; 65 → `ERR_PASS`; a string containing `'\t'` → `ERR_PASS`; NULL → `ERR_PASS`; `"p,a\"s= s "` (10 chars) OK and copied verbatim.
  - `test_bssid_invalid`: `"zz:zz:zz:zz:zz:zz"` → `ERR_BSSID`; `""` → OK, `bssid_set` false.
  - `test_allow_macs_edges`: 4 MACs OK; 5 → `ERR_ALLOW_MACS`; `"aa:bb:cc:dd:ee:ff,"` → error; `"aa:bb:cc:dd:ee:ff,,11:22:33:44:55:66"` → error; `""` and NULL → error.
  - `test_tx_power_edges`: `"8"`, `"84"` OK; `"7"`, `"85"`, `"-1"`, `"34dBm"`, `""`, NULL → `ERR_TX_POWER`.
  - `test_ap_hidden_values`: `"0"` → false, `"1"` → true, `"yes"` → `ERR_AP_HIDDEN`.
  - `test_err_str_names_field`: for each error enum value, `site_config_err_str` contains the key name (`"wifi_ssid"`, `"wifi_pass"`, `"bssid"`, `"allow_macs"`, `"tx_power"`, `"ap_hidden"`); for OK returns `"ok"`.

- [ ] **Step 3: Run and confirm failure**
Run: `cmake -S tests/host -B build/host && cmake --build build/host`
Expected: build fails (header/source missing).

- [ ] **Step 4: Implement `site_config.h` and `site_config.c`** to the interface above. No libc locale-dependent calls (`strtol` fine; parse `tx_power` as all-digits with optional nothing else). File-level doc block; function doc blocks in the header.

- [ ] **Step 5: Run and confirm pass**
Run: `cmake --build build/host && ctest --test-dir build/host --output-on-failure`
Expected: `100% tests passed`, Unity reports 0 failures.

- [ ] **Step 6: Commit** — `feat(config): add site-config parser with host unit tests`

---

### Task 2: Site-config file, NVS generator script, gitignore

**Files:**
- Create: `site-config.conf.example`
- Create: `scripts/gen-site-nvs.sh` (executable)
- Create: `tests/gen-site-nvs.bats`
- Modify: `.gitignore` (replace `sdkconfig.local` and `**/site_config.h` with `site-config.conf`; keep `sdkconfig`, `sdkconfig.old`, `build/`, `managed_components/`)

**Interfaces:**
- Consumes: the NVS key table above.
- Produces: `scripts/gen-site-nvs.sh [INPUT] [OUTPUT]`, defaults `site-config.conf` and `build/site-nvs.bin`. Creates the output's directory. Runs `$NVS_PARTITION_GEN generate <csv> <OUTPUT> 0x4000`, where `NVS_PARTITION_GEN` defaults to `python3 -m esp_idf_nvs_partition_gen` (word-split into an array). Exit 0 on success; non-zero with a `gen-site-nvs: ...` message on stderr for: input missing, a line without `=`, an unknown key, a duplicate key, a missing required key (`wifi_ssid wifi_pass allow_macs tx_power`). Keys are trimmed; values are verbatim except a trailing `\r` is stripped; a key with an empty value is omitted from the CSV. CSV: header `key,type,encoding,value`, then `site,namespace,,`, then `<key>,data,string,"<value with each " doubled>"` in input order. The temp CSV is removed on exit.

`site-config.conf.example` documents each key in comments (rule from the table) with placeholder values only: `wifi_ssid=CHANGE_ME`, `wifi_pass=CHANGE_ME_8_TO_63_CHARS`, `bssid=` (blank, with a comment recommending a pin), `allow_macs=00:00:00:00:00:00`, `tx_power=34`, `ap_hidden=0`.

- [ ] **Step 1: Write failing bats tests** in `tests/gen-site-nvs.bats` (load `helpers` like the existing tests). A stub generator script written into `$BATS_TEST_TMPDIR` copies its 2nd argument (the CSV) to `$BATS_TEST_TMPDIR/captured.csv`, writes its args to `args`, and touches its 3rd argument; export `NVS_PARTITION_GEN` to it. Tests:
  - `generates CSV with namespace and string entries`: valid file → status 0; captured CSV equals the expected header, namespace row and rows; args are `generate <csv> <out> 0x4000`; output file exists.
  - `preserves passphrase bytes`: `wifi_pass= p,a"s=s ` → row `wifi_pass,data,string," p,a""s=s "`.
  - `skips comments, blank lines and CRLF endings`.
  - `omits keys with empty values` (`bssid=`).
  - `rejects unknown key`, `rejects duplicate key`, `rejects line without =`, `rejects missing required key` (one test per required key via a loop is fine), `fails when input file is missing` — each non-zero with `gen-site-nvs:` in output and the stub not called.
  - `example file is accepted`: running on `site-config.conf.example` succeeds (so the example stays in sync with the script).
  - `real site config is gitignored`: `git check-ignore -q site-config.conf` succeeds and `git check-ignore -q site-config.conf.example` fails.

- [ ] **Step 2: Run and confirm failure** — `bats tests/gen-site-nvs.bats`; expected: failures (script missing).

- [ ] **Step 3: Implement the script, example and `.gitignore` change.** `set -euo pipefail`, `mktemp` + `trap` cleanup.

- [ ] **Step 4: Run and confirm pass** — `bats tests/ && shellcheck scripts/gen-site-nvs.sh`; expected: all pass, no shellcheck output.

- [ ] **Step 5: Commit** — `feat(config): add site-config file format and NVS image generator`

---

### Task 3: ESP-IDF project and boot-time config loading

**Files:**
- Create: `CMakeLists.txt`, `sdkconfig.defaults`, `partitions.csv`
- Create: `main/CMakeLists.txt`, `main/main.c`
- Create: `components/site_config/CMakeLists.txt`, `components/site_config/site_config_nvs.c`, `components/site_config/include/site_config_nvs.h`

**Interfaces:**
- Consumes: Task 1's `site_config_raw_t`, `site_config_parse`, `site_config_err_str`.
- Produces: `esp_err_t site_config_load(site_config_t *out, site_config_err_t *parse_err);` — returns `ESP_OK` with `*parse_err` set (OK or a field error), or an `esp_err_t` when the partition/namespace cannot be opened (`ESP_ERR_NOT_FOUND`, `ESP_ERR_NVS_NOT_FOUND`, etc.). Reads each key with `nvs_get_str` into stack buffers (absent key → NULL in raw), opening partition `"site"` with `nvs_flash_init_partition("site")` and `nvs_open_from_partition("site", "site", NVS_READONLY, …)`. Never calls `nvs_flash_erase_partition`.

Details:
- `CMakeLists.txt`: `cmake_minimum_required(VERSION 3.16)`, `file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/version.txt" PROJECT_VER LIMIT_COUNT 1)`, `include($ENV{IDF_PATH}/tools/cmake/project.cmake)`, `project(aria-relay)`. Doc comment at top.
- `sdkconfig.defaults`: `CONFIG_IDF_TARGET="esp32c3"`, `CONFIG_ESPTOOLPY_FLASHSIZE_4MB=y`, `CONFIG_PARTITION_TABLE_CUSTOM=y`, `CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions.csv"`, `CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y` (Super Mini logs over its native USB).
- `components/site_config/CMakeLists.txt`: `idf_component_register(SRCS "site_config.c" "site_config_nvs.c" INCLUDE_DIRS "include" REQUIRES nvs_flash)`.
- `main/main.c` `app_main`: `nvs_flash_init()` on the default `nvs` (erase-and-retry only for that partition on `ESP_ERR_NVS_NO_FREE_PAGES`/`NEW_VERSION_FOUND`, the standard IDF pattern); log `"aria-relay %s"` with `esp_app_get_description()->version`; call `site_config_load`; on load error log `"site config missing: %s (flash a site NVS image at 0x10000)"` with `esp_err_to_name`; on parse error log `"site config invalid: %s"` with `site_config_err_str`; in both cases log `"AP not started"` and return. On success log SSID, passphrase length only, BSSID or `"not pinned"`, each allowlisted MAC, `tx_power` and `ap_hidden`, then `"site config ok"`. Logging tag `aria-relay`. No Wi-Fi init.

- [ ] **Step 1: Write all files above.**
- [ ] **Step 2: Build locally if possible.** If `colima start` brings up docker: `docker run --rm -v "$PWD:/project" -w /project -e IDF_TARGET=esp32c3 espressif/idf:v5.5.7 bash -c "idf.py build && idf.py merge-bin"`. Expected: `Project build complete` and `build/merged-binary.bin` (note the actual merged filename for Task 4), plus `build/bootloader/bootloader.bin`, `build/partition_table/partition-table.bin`, `build/aria-relay.bin`. If docker is unavailable, say so; Task 4's CI run is the build check.
- [ ] **Step 3: Confirm host tests still build** — `cmake --build build/host && ctest --test-dir build/host`. (Host build must not pick up `site_config_nvs.c`.)
- [ ] **Step 4: Commit** — `feat(firmware): add esp32c3 project that validates site config at boot`

---

### Task 4: CI build, host tests and release assets

**Files:**
- Modify: `.github/workflows/ci.yml` (header comment and the `ci` job; no new job)
- Modify: `.github/workflows/release-please.yml` (add `outputs` to the existing job and a `firmware` job)

Details:
- `ci` job, after `bats`: step `host tests` running `cmake -S tests/host -B build/host`, `cmake --build build/host`, `ctest --test-dir build/host --output-on-failure`; then step `firmware build` with `espressif/esp-idf-ci-action@e6f5c74232b1ccd4c97ed641f1e48553853f1fd5 # v1.2.0`, `esp_idf_version: v5.5.7`, `target: esp32c3`, `command: idf.py build`. Update the file's header bullets. Comment that the IDF version is bumped deliberately (Dependabot only bumps the action SHA).
- `release-please.yml`: give the `release-please` step `id: release` and the job `outputs: release_created: ${{ steps.release.outputs.release_created }}`, `tag_name: ${{ steps.release.outputs.tag_name }}`. New job `firmware`: `needs: release-please`, `if: needs.release-please.outputs.release_created == 'true'`, `permissions: contents: write`, steps: checkout at `ref: ${{ needs.release-please.outputs.tag_name }}` with `persist-credentials: false`; esp-idf-ci-action (same pin and version) with `command: idf.py build && idf.py merge-bin`; a step that copies the four files to `dist/aria-relay-<version>-{bootloader,partition-table,app,merged}.bin` (version = `cat version.txt`) and runs `gh release upload "$TAG" dist/*.bin --clobber` with `GH_TOKEN: ${{ github.token }}`, `TAG` from the job output via `env:` (never interpolated into `run:`). The container writes `build/` as root; reading/copying is fine.
- Dependabot: `.github/dependabot.yml` already watches `/` for `github-actions` with the `ci` prefix, which covers both workflows. No change; state this in the PR.

- [ ] **Step 1: Edit both workflows.**
- [ ] **Step 2: Lint** — `actionlint` and `git ls-files -z '*.sh' | xargs -0 shellcheck`; expected: no output.
- [ ] **Step 3: Commit** — `ci: build esp32c3 firmware and attach release binaries`

---

### Task 5: Docs — README flashing, CLAUDE.md

**Files:**
- Modify: `README.md` (new "Flashing" section after "How it works")
- Modify: `CLAUDE.md`

Details:
- README "Flashing": prerequisites (`pip install esptool esp-idf-nvs-partition-gen`); download the separate bins from a release; `cp site-config.conf.example site-config.conf` and fill it in (never commit it); `scripts/gen-site-nvs.sh` → `build/site-nvs.bin`; flash with `esptool.py --chip esp32c3 write_flash 0x0 aria-relay-<version>-bootloader.bin 0x8000 aria-relay-<version>-partition-table.bin 0x10000 build/site-nvs.bin 0x20000 aria-relay-<version>-app.bin` (the merged image covers `0x10000`, so it cannot be flashed together with the NVS image: flash it alone, then the NVS image); changing config later = regenerate and flash only `0x10000`; list all four assets and their offsets; what the serial log shows on good/missing/invalid config. A "Building" note: `idf.py build` with ESP-IDF v5.5.7, or the docker one-liner.
- CLAUDE.md: Target hardware — replace the "Firmware build, CI build and release wiring arrive…" bullet with where things live (ESP-IDF v5.5.7, `main/`, `components/site_config/`, host tests in `tests/host/`); replace the site-config bullet with: site config (Wi-Fi SSID/passphrase, BSSID, MAC allowlist, transmit power) lives in the gitignored `site-config.conf` (committed `site-config.conf.example`), turned into an NVS image for the `site` partition by `scripts/gen-site-nvs.sh`; no MQTT. "Before opening a PR": add the host-test commands. Setup: add `cmake` to the brew list.

- [ ] **Step 1: Edit README and CLAUDE.md.**
- [ ] **Step 2: Full verification** — `bats tests/`, `git ls-files -z '*.sh' | xargs -0 shellcheck`, `actionlint`, host tests, `gitleaks git --redact --no-banner`; all pass.
- [ ] **Step 3: Commit** — `docs: add flashing and site-config instructions`

## As built

Where the shipped work differs from the plan above:

- **Flashing:** the README flashes the separate bins (bootloader, partition table, site NVS image, app) in one call. The merged image covers `0x10000`, so it is flashed on its own and the NVS image after it.
- **`.gitignore`:** `site-config.conf*` with `!site-config.conf.example`, plus `site-nvs.bin` and the legacy site-config name `sdkconfig.local`.
- **Generator output:** `scripts/gen-site-nvs.sh` writes `site-nvs.bin` in the current directory (the repository root) by default, not `build/site-nvs.bin`, since a root-owned IDF `build/` from docker would block the write.
- **Placeholders:** the generator refuses any value containing `CHANGE_ME` (`gen-site-nvs: <file>:<line>: <key> still has a placeholder value`), so the example is rejected until edited.
- **MAC validity:** `bssid` and every `allow_macs` entry must be unicast: the all-zero MAC and any MAC with the multicast bit (`0x01`) in the first octet, broadcast included, are rejected. `mac_parse()` stays a syntax-only parser. `test_valid_full` uses `12:22:33:44:55:66`, since `11:…` is multicast.
- **`tx_power`:** at most two digits (`"034"` is rejected), matching the 8-byte NVS read buffer.
- **Boot log:** a load failure is split into `site config missing` (no partition or namespace) and `site config unreadable` (any other NVS error).
- **Status re-log:** `app_main` repeats the one-line outcome every 10 seconds while idle, so a late serial monitor sees it; a default `nvs` init failure is logged rather than aborting.
- **esptool:** the README uses the esptool v5 interface (`pip install "esptool>=5"`, `esptool --chip esp32c3 write-flash`).
