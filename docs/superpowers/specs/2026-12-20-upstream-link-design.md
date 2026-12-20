# Firmware phase 2: upstream link (design)

Date: 2026-12-20. Status: approved by the owner, 2026-12-20. Issue: #7
(part of epic #6). Parent design:
`docs/superpowers/specs/2026-12-19-aria-relay-firmware-design.md`.

## Intent

The relay joins the home Wi-Fi as a single modern client, optionally pinned to
one UniFi AP by BSSID, and keeps that link up on its own: it retries forever
with a capped backoff, records the DNS server from DHCP for phase 4, and shows
its state on the onboard LED for bench debugging.

## Goals and non-goals

- Goals: STA join (b/g/n, WPA2 minimum), BSSID pin, reconnect with capped
  exponential backoff that never gives up, record upstream DNS, status LED.
- Non-goals: the SoftAP, MAC allowlist enforcement, NAPT, DHCP server (phases
  3 and 4). The "scale connected" LED pattern is reserved, not driven.
- Anti-goals: logging the passphrase; giving up or rebooting on repeated
  failures; starting Wi-Fi when the site config is missing or invalid.

## Approaches

Only the backoff schedule is real logic, so the choice was where it lives:

1. **Pure-C component, host-tested (chosen).** `components/backoff/` with no
   ESP-IDF dependency, unit-tested with Unity in `tests/host/` like
   `components/site_config/`. Satisfies the exit criterion and keeps the
   schedule out of event-handler code.
2. Inline in the Wi-Fi event handler. Rejected: untestable on the host.
3. ESP-IDF's built-in reconnect. Rejected: it has no backoff and does not
   retry forever after authentication failures.

## Design

- **Backoff (`components/backoff/`).** Delay for attempt *n* (0-based) is
  1 s × 2ⁿ, capped at 30 s: 1, 2, 4, 8, 16, 30, 30, … No jitter (one client;
  deterministic timing is easier to test). The state resets once an IP is
  obtained. Overflow-safe for any attempt count. The 30 s cap (not 60 s) keeps
  recovery quick after a UniFi AP restart.
- **STA (`main/wifi_sta.c`).** Started from `app_main` only when the site
  config is valid. Sets SSID and passphrase, `threshold.authmode` WPA2-PSK,
  protocol 11b/g/n, and `bssid_set`/`bssid` from site config when pinned. On
  `WIFI_EVENT_STA_DISCONNECTED` (including a failed join) it logs the reason
  and arms a one-shot `esp_timer` for the next backoff delay, whose callback
  calls `esp_wifi_connect()`. On `IP_EVENT_STA_GOT_IP` it resets the backoff,
  logs the address, reads the main DNS server with `esp_netif_get_dns_info()`,
  stores it and exposes it through an accessor for phase 4.
- **Status LED (`main/status_led.c`).** GPIO8, the Super Mini's blue LED,
  active-low. Driven by a small timer:
  - off: no config, or a fault
  - fast blink (about 5 Hz): connecting upstream
  - solid on: upstream up
  - double blink: reserved for "scale connected" (phase 3)
- **Status log.** The existing 10-second status line also reports the
  upstream state.

## Folded-in clean-ups

- Round-3 nits from PR #12: mark the `site` partition `readonly` in
  `partitions.csv` (bench-checked here: config still loads); fix the
  wrong-type doc in `site_config_nvs.h`/`.c` (IDF may return
  `ESP_ERR_NVS_TYPE_MISMATCH`, reported as that key's parse error); add
  `--user "$(id -u):$(id -g)"` to the docker one-liner so Linux hosts do not
  get a root-owned `build/`.
- README: a short macOS bench-tooling section (esptool via `uv tool`, the NVS
  generator command through `uv run`, reading serial with pyserial; Docker
  cannot pass USB through on macOS, so flashing runs natively).

## Verification

- Host tests cover the backoff schedule (BSSID parsing is already covered by
  phase 1's `mac_parse` tests).
- `bats tests/`, shellcheck, `actionlint`, docker IDF build, `ci` green.
- Agent smoke test on the connected board: flash, confirm join, IP and DNS in
  the serial log.
- Bench (owner-confirmed): joins the pinned AP and gets an address; recovers
  on its own after that AP restarts; the LED reflects the state.

## Left to the builder

Exact log wording, timer task layout, LED timer period.
