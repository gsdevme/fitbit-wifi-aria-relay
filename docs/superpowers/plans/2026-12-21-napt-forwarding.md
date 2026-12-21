# NAPT Forwarding Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Forward the scale's traffic from the relay's access point to the upstream network, with the upstream DNS server offered over DHCP, so a weigh-in reaches the Home Assistant add-on.

**Architecture:** The AP keeps starting at boot (as in #8), but its DHCP server stays stopped until the STA's first lease that has a DNS server. On each STA got-IP, `wifi_sta.c` hands the lease and DNS to a new `wifi_ap` entry point. That entry point runs the overlap check (moved into a host-tested pure-C component), sets the DHCP DNS offer and lease time, starts DHCPS and enables NAPT on the AP netif.

**Tech Stack:** ESP-IDF v5.5.7 (C, esp_netif/lwIP), Unity host tests via CMake.

**Spec:** `docs/superpowers/specs/2026-12-21-napt-forwarding-design.md`

## Global Constraints

- Target `esp32c3`, ESP-IDF v5.5.7. AP subnet 10.73.0.1/24 (macros `AP_IP_OCTETS`, `AP_NETMASK_OCTETS`, `AP_SUBNET_STR` in `main/wifi_ap.c`).
- No DNS proxy, no port forwarding, no inbound access.
- DHCP lease time: 10 minutes. `CONFIG_LWIP_DHCPS_LEASE_UNIT` is 60 s, so the option value is `10`.
- Pure-C components have no ESP-IDF includes and follow `components/allowlist` (one `idf_component_register` line, `include/` header, host test target with `-Wall -Wextra -Werror`).
- Doc block on every new function, file and header. No narrating inline comments (CLAUDE.md, Code comments).
- Commits: Conventional Commits, with `Refs #9` appended by the commit-msg hook. No `chore`.

## Review Focus

1. **DHCPS auto-start.** The default AP netif starts DHCPS on AP start unless it was explicitly stopped. A scale that joins before upstream is up must get no lease, not a lease without DNS. Expect no `DHCP server started` log line before `upstream up`. Check it on the bench log; Task 2 makes the boot path stop DHCPS explicitly.
2. **A renewed lease with an unchanged DNS.** Restarting DHCPS drops its lease table, so the server restarts only when the offered DNS changes (or on the first start). Task 2, step 3.
3. **A lease without DNS** (`dns none`). DHCPS stays stopped (or keeps its last good DNS if already running), and one line is logged per lease: `dhcp waiting: upstream gave no dns`. Task 2.
4. **An overlap that appears on a later lease** (the relay moved networks). DHCPS stops, so the scale cannot get a lease into a broken route, and the status line says `forwarding off (overlap)`. Task 2.
5. **The AP fell back to STA-only** (`wifi_ap_started()` false). The new entry point and getter do nothing and report `waiting`. Task 2.

---

### Task 1: Host-tested subnet overlap with a netmask-0 guard

**Files:**
- Create: `components/subnet/CMakeLists.txt`, `components/subnet/subnet.c`, `components/subnet/include/subnet.h`
- Create: `tests/host/test_subnet.c`
- Modify: `tests/host/CMakeLists.txt` (add a `test_subnet` target and an `add_test`, same shape as `test_backoff`)
- Modify: `main/wifi_ap.c` (delete the static `subnets_overlap`, use `subnet_overlaps`, reword the error), `main/CMakeLists.txt` (add `subnet` to REQUIRES)

**Interfaces:**
- Produces: `bool subnet_overlaps(uint32_t a, uint32_t amask, uint32_t b, uint32_t bmask);` in `subnet.h`. It returns false when either mask is 0, otherwise `(a & m) == (b & m)` with `m = amask & bmask`. It is byte-order agnostic as long as all four values share an order (document this in the doc block, as the old function did).

- [ ] **Step 1: Write the failing tests** in `tests/host/test_subnet.c`, with a helper `ip(a,b,c,d)` that builds a host-order `uint32_t`, and the AP fixed at `ip(10,73,0,1)` / `ip(255,255,255,0)`:
  - `test_disjoint_upstream`: upstream `10.10.40.157/24` gives false.
  - `test_same_subnet`: upstream `10.73.0.50/24` gives true.
  - `test_wider_upstream_contains_ap`: upstream `10.0.0.5/8` gives true.
  - `test_narrower_upstream_inside_ap`: upstream `10.73.0.130/25` gives true.
  - `test_adjacent_subnet`: upstream `10.73.1.5/24` gives false.
  - `test_zero_upstream_mask_skips`: upstream `10.10.40.157` with mask `0` gives false.
  - `test_zero_both_masks_skips`: both masks `0` gives false.
- [ ] **Step 2: Run and see it fail.** Run `cmake -S tests/host -B build/host && cmake --build build/host`. Expected: the build fails because `subnet.h` is missing.
- [ ] **Step 3: Implement** `subnet_overlaps` in `components/subnet/subnet.c`. The header doc says "Pure C with no ESP-IDF dependency". The CMakeLists is `idf_component_register(SRCS "subnet.c" INCLUDE_DIRS "include")` with a one-line `#` description.
- [ ] **Step 4: Run** `cmake --build build/host && ctest --test-dir build/host --output-on-failure`. Expected: all four test executables pass.
- [ ] **Step 5: Switch `wifi_ap_check_upstream_subnet` over.** It calls `subnet_overlaps`, and on overlap logs `upstream network <ip&mask>/<mask> overlaps AP subnet 10.73.0.0/24`, using `IPSTR`/`IP2STR` on the masked upstream address and the netmask. Update its doc block in `main/wifi_ap.h`, including that a 0 netmask skips the check. (Task 2 replaces this function's caller and folds it in. Keep it compiling here.)
- [ ] **Step 6: Run the docker `idf.py build`** (command in CLAUDE.md). Expected: it builds.
- [ ] **Step 7: Commit** `fix(firmware): skip overlap check on zero netmask and name upstream`.

### Task 2: NAPT and DHCP DNS offer gated on the upstream lease

**Files:**
- Modify: `sdkconfig.defaults` (add `CONFIG_LWIP_IP_FORWARD=y` and `CONFIG_LWIP_IPV4_NAPT=y`, each with a `#` line saying why)
- Modify: `main/wifi_ap.c`, `main/wifi_ap.h`, `main/wifi_sta.c` (`on_got_ip`), `main/main.c` (`log_ap`)

**Interfaces:**
- Consumes: `subnet_overlaps` (Task 1).
- Produces, in `wifi_ap.h`:
  - `typedef enum { WIFI_AP_FWD_WAITING, WIFI_AP_FWD_ON, WIFI_AP_FWD_OVERLAP } wifi_ap_fwd_t;`
  - `void wifi_ap_on_upstream_up(const esp_netif_ip_info_t *upstream, const esp_ip4_addr_t *dns);` Here `dns` is NULL when the lease had none. It replaces `wifi_ap_check_upstream_subnet`, which is deleted.
  - `wifi_ap_fwd_t wifi_ap_forwarding(esp_ip4_addr_t *dns_out);` It returns the state under `s_lock`, and fills `dns_out` with the DNS being offered when the state is `WIFI_AP_FWD_ON`. `dns_out` must be non-NULL.

There is no host test for this task: it is all esp_netif calls. Verification is the IDF build plus the bench log.

- [ ] **Step 1: Hold DHCPS at boot.** Keep the AP netif handle in a static (`s_ap_netif`) set in `attach_ap_netif`. `set_ap_subnet` keeps its stop and set-IP calls but no longer starts DHCPS; update its doc block. State starts as `WIFI_AP_FWD_WAITING`.
- [ ] **Step 2: Add `wifi_ap_on_upstream_up`.** It does nothing unless `wifi_ap_started()`. In order:
  1. If `subnet_overlaps` reports an overlap: log the Task 1 error, stop DHCPS (an already-stopped error is fine), set state `OVERLAP`, return.
  2. If `dns` is NULL: log `dhcp waiting: upstream gave no dns`, leave everything else unchanged and return. If the state was `OVERLAP`, set it to `WAITING`.
  3. If the state is `ON` and `dns` equals the DNS being offered, return (Review Focus 2).
  4. Otherwise: stop DHCPS (tolerate already-stopped); `esp_netif_set_dns_info(s_ap_netif, ESP_NETIF_DNS_MAIN, ...)` with `dns`; `esp_netif_dhcps_option(s_ap_netif, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER, &offer, sizeof offer)` with `dhcps_offer_t offer = OFFER_DNS`; `esp_netif_dhcps_option(..., ESP_NETIF_IP_ADDRESS_LEASE_TIME, &lease, sizeof lease)` with `uint32_t lease = 10`; `esp_netif_dhcps_start`. Each failure goes through the existing `fail()` and returns with the state unchanged.
  5. If NAPT is not yet enabled, call `esp_netif_napt_enable(s_ap_netif)`. On success, record it (static bool) and log `napt on`.
  6. Set the state to `ON` with the DNS recorded under `s_lock`, and log `dhcp offering dns <ip>`.
  Write a doc block covering all six steps and noting that it runs on the default event loop task.
- [ ] **Step 3: Add `wifi_ap_forwarding`.** Before the AP started, it returns `WIFI_AP_FWD_WAITING`.
- [ ] **Step 4: Wire `on_got_ip`.** Delete the `wifi_ap_check_upstream_subnet(&ev->ip_info)` call. After the critical section, call `wifi_ap_on_upstream_up(&ev->ip_info, dns_set ? &dns_ip : NULL)`.
- [ ] **Step 5: Extend `log_ap`** (`main/main.c`) so the line reads `ap up: hidden <0|1>, tx_power <N|?>, dns <ip>|dns waiting|forwarding off (overlap), scale connected|absent`, and update its doc block.
- [ ] **Step 6: Run the docker `idf.py build`.** Expected: it builds with no warnings from `main/`. Check the generated `sdkconfig` has `CONFIG_LWIP_IP_FORWARD=y` and `CONFIG_LWIP_IPV4_NAPT=y`.
- [ ] **Step 7: Run the host tests again** (`ctest`). Expected: all pass, unchanged.
- [ ] **Step 8: Commit** `feat(firmware): forward scale traffic with NAPT and upstream DNS`.

### Task 3: README install section

**Files:**
- Modify: `README.md` (a new `## Install` section after Flashing)

- [ ] **Step 1: Write the section.** Cover: flash the firmware and the site image (point at the Flashing section rather than repeating it); place the relay close to the scale; on UniFi, disable 802.11b for the SSID by raising the 2.4 GHz minimum data rate above 11 Mbps; step on the scale and confirm the serial log shows `scale connected` then a lease, and that the weigh-in shows up in the Home Assistant add-on; leave `ap_hidden=0`, because the Aria does not find a hidden SSID (bench, 2026-12-21).
- [ ] **Step 2: Commit** `docs: add install steps including disabling 802.11b on UniFi`.

### Final verification (before the PR)

- [ ] Run `bats tests/`, `git ls-files -z '*.sh' | xargs -0 shellcheck`, `actionlint`, the host `ctest` and the docker `idf.py build`. All must be clean.
- [ ] Open the PR with `Closes #9`, a summary and a test plan, then run `scripts/board-status.sh 9 "In Review"` and the merge gate from CLAUDE.md.
- [ ] Flash the bench board with the PR build plus the site image, and hand it over for the human bench (Review Focus 1 is checked from that log).
