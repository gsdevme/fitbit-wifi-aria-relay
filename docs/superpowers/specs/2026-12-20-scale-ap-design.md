# Firmware phase 3: scale-only access point (design)

Date: 2026-12-20. Status: approved by the owner, 2026-12-20. Issue: #8
(part of epic #6). Parent design:
`docs/superpowers/specs/2026-12-19-aria-relay-firmware-design.md`.

## Intent

Give the scale its own access point that it joins with its existing settings
(home SSID and passphrase), while keeping every other device off it: 802.11b
only, low transmit power, two slots, and a MAC allowlist enforced after
association.

## Goals and non-goals

- Goals: SoftAP alongside the STA (APSTA) cloning the home SSID and
  passphrase; WPA2-PSK, CCMP, PMF not required; 802.11b only on the AP (STA
  stays b/g/n); `max_connection = 2`; hidden SSID from `ap_hidden`;
  `tx_power` applied to the radio; deauthenticate non-allowlisted stations on
  every `WIFI_EVENT_AP_STACONNECTED`; LED shows the scale connected; boot log
  reports the AP.
- Non-goals: NAPT, AP DHCP DNS from upstream (phase 4).
- Anti-goals: logging the passphrase; letting a non-listed station stay
  associated; WPA3 or mixed mode on the AP.

## Approaches

1. **Pure-C allowlist component plus a small AP module (chosen).**
   `components/allowlist/` holds the matching logic, host-tested with Unity
   like `components/backoff/`; `main/wifi_ap.c` holds the radio calls.
2. Matching inline in the event handler. Rejected: untestable on the host.
3. Matching added to `site_config`. Rejected: mixes runtime policy into the
   config parser; a separate unit mirrors the backoff precedent.

AP start timing: the AP comes up at boot with the STA (builder's call), not
only once upstream is up; gating it would need teardown on every upstream
drop, and the AP channel follows the upstream link either way.

## Design

- **Allowlist (`components/allowlist/`).** `allowlist_contains(list, n, mac)`
  returns true when the 6-byte `mac` equals one of `n` entries of a
  `mac_addr_t` list. NULL list or `n == 0` matches nothing. MAC parsing is
  already covered by `mac_parse` tests.
- **AP (`main/wifi_ap.c`).** Called from `wifi_sta_start` before
  `esp_wifi_start()`: mode `WIFI_MODE_APSTA`, AP config with the home SSID
  and passphrase, `WIFI_AUTH_WPA2_PSK`, `pairwise_cipher` CCMP, PMF capable
  but not required, `max_connection = 2`, `ssid_hidden` from config;
  protocol `WIFI_PROTOCOL_11B` on `WIFI_IF_AP`; `channel = 1` as the
  starting channel, since in APSTA the AP moves to the upstream link's
  channel once the STA associates. The AP config calls run before the AP
  netif and handlers are created, and a later failure removes those again.
  `wifi_pass` may be a 64-hex PSK; ESP-IDF does not document soft-AP support
  for one, so if the AP config is rejected with a 64-character value, an
  error says to use the 8-63 character passphrase. The AP netif uses the
  fixed subnet `10.73.0.0/24` (gateway `10.73.0.1`) instead of the default
  `192.168.4.0/24`, which clashes with many home LANs; a got-IP whose lease
  overlaps it logs an error. If the AP cannot be configured, the mode goes
  back to STA and upstream runs alone (`AP not started` in the status).
  After `esp_wifi_start()`, `esp_wifi_set_max_tx_power(tx_power)` (caps the
  whole radio) and logs the value read back; the AP counts as started only
  once that first apply has finished. The country policy stays AUTO, so
  joining upstream can replace the cap: on every association and got-IP the
  station re-applies it if `esp_wifi_get_max_tx_power()` differs from the
  value last read back, or applies it then if the first attempt failed.
- **Enforcement.** On `WIFI_EVENT_AP_STACONNECTED`: not listed →
  `esp_wifi_deauth_sta(aid)` and log `kicked <mac>`; listed → the scale is
  connected. The scale-connected state always comes from the driver's
  station list (`esp_wifi_ap_get_sta_list`), not a counter; on
  `AP_STADISCONNECTED` of a listed station it is recomputed from that list,
  ignoring the departing MAC.
- **LED priority (builder's call).** Upstream connecting → fast blink;
  upstream up and scale associated → double blink; upstream up otherwise →
  solid. Upstream trouble wins because it is what needs debugging.
- **Status log.** `AP not started` remains only when config is invalid,
  Wi-Fi fails to start or the AP setup fails; otherwise the 10-second status adds
  `ap up: hidden <0|1>, tx_power <N>, scale connected|absent`.
- README serial-log section updated.

## Verification

- Host tests for allowlist matching; `bats`, shellcheck, `actionlint`,
  docker IDF build, `ci` green.
- Bench (owner, per #8): scale associates; a phone is kicked; two phones do
  not starve the scale; `tx_power` tuned with a stable upstream; hidden-SSID
  result recorded.
