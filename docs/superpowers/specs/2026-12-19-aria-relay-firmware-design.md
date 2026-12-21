# Aria relay firmware design

Date: 2026-12-19. Status: approved by the owner, 2026-12-19.

## Intent

A Fitbit Aria Wi-Fi scale sits slightly out of range of the home UniFi
network, and its old 802.11b adapter forces UniFi to keep legacy low-rate
support enabled, which the owner does not want. An ESP32-C3 Super Mini placed
near the scale gives that one device its own small access point and relays
its traffic onto the home network, so 802.11b can be switched off on UniFi.

The scale's upload (plain HTTP to Fitbit hostnames) no longer goes to Fitbit:
the home network's local DNS redirects those hostnames, network-wide, to a
Home Assistant add-on that accepts the upload. The relay only carries the
traffic; it does no redirection itself.

The scale cannot be re-pointed at a new SSID or passphrase (Fitbit pairing is
gone), so the relay's access point broadcasts the home network's SSID and
passphrase.

## Goals

- The scale joins the relay's access point over 802.11b with its existing
  Wi-Fi settings, unchanged.
- The relay joins the home Wi-Fi as a single, modern client and forwards the
  scale's traffic (NAT), so a weigh-in reaches the Home Assistant add-on.
- 802.11b can be disabled on UniFi once the relay is installed.
- Only the scale uses the relay; other devices keep using the UniFi access
  points.

## Non-goals

- MQTT, Home Assistant discovery or any telemetry from the relay.
- Reading, parsing or rewriting the scale's uploads.
- DNS overrides or hostname redirection on the relay (the local DNS does it,
  network-wide).
- Layer-2 bridging; the scale need not appear as its own client in UniFi or
  be reachable from the LAN.
- OTA updates and a web UI; the single device is flashed over USB.

## Anti-goals

- Phones, laptops or any other device settling on the relay instead of
  UniFi.
- Legacy 802.11b rates being required on the UniFi network.
- Site config (SSIDs, passphrases, MACs, BSSID) appearing anywhere in the
  public repository, its issues, PRs, commits or a published release binary.

## Constraints

- Target `esp32c3`: single-core RISC-V, 400 KB SRAM, 4 MB flash; ESP-IDF
  pinned in CI (5.5.x line).
- Licensing: everything must be redistributable. `martin-ger/esp32_nat_router`
  (including the `esp32_wifi_repeater` branch) has no licence, so its code is
  not copied, vendored or submoduled. ESP-IDF and its components are
  Apache-2.0.
- The scale's Wi-Fi: WPA2 Personal, AES/CCMP, no PMF (predates 802.11w),
  associates at the 1 Mbps minimum rate today.
- The repository workflow in `CLAUDE.md` applies: issues, phased PRs, the
  merge gate, Conventional Commits, gitleaks, required checks.
- Bench and install acceptance tests are human-run; agents never tick them.

## Approaches considered

1. **Own firmware on plain ESP-IDF (chosen).** STA + SoftAP with lwIP NAPT.
   A few hundred lines, Apache-2.0 dependencies only, every line through the
   repo's review gate. The MAC allowlist and 802.11b handling, which the
   owner called critical, are central rather than patched on.
2. **Submodule `esp32_wifi_repeater` plus local patches.** Web UI, MQTT and
   OTA for free, but without a licence a patched build can't be published as
   a release; patches would chase a fast-moving upstream (266 commits), and
   review would only see the patches. Rejected.
3. **Ask upstream for a licence, then approach 2.** Blocks the epic on a
   third party. Rejected.

Within approach 1:

- **NAT over a Layer-2 bridge:** the scale only makes outbound requests and
  the DNS redirect is network-wide, so a MAC-translation bridge would add
  substantial code and risk for no gain.
- **Clone the home SSID over a new SSID:** the scale can't be re-pointed.
  Renaming the UniFi network instead was rejected as a whole-house chore.
  Keeping other devices off the relay is handled by low transmit power,
  802.11b-only and the MAC allowlist together.

## Design

### Upstream link (STA)

- Joins the home SSID with its passphrase from site config; b/g/n rates.
- BSSID pin: recommended, because the relay broadcasts the same SSID it
  joins. When set, only that UniFi access point is used; when blank, any
  UniFi access point with the SSID.
- Reconnects with capped exponential backoff on disconnect or failed join;
  never gives up.
- Obtains its address by DHCP and records the DNS server it was given.

### Scale access point (SoftAP)

- SSID and passphrase: the home network's, from site config.
- Security: WPA2-PSK with CCMP, PMF not required (PMF-capable may stay on).
  Not WPA3 or WPA2/WPA3 mixed.
- 802.11b only (protocol bitmap `WIFI_PROTOCOL_11B`, owner decision): matches
  the scale, advertises no HT, and makes the relay unattractive to modern
  clients.
- Low transmit power, set from site config, so the relay is only the
  strongest signal right next to the scale. ESP-IDF's
  `esp_wifi_set_max_tx_power` caps the whole radio, so the cap also applies
  to the relay's own link to UniFi. The value is tuned on the bench against
  both: low enough to keep the relay's cell small, high enough that the
  upstream link stays stable. 802.11b-only, the allowlist and placement carry
  the rest; power alone is not relied on.
- MAC allowlist: ESP-IDF has no pre-association MAC filter on the SoftAP, so
  the allowlist is enforced after association. On
  `WIFI_EVENT_AP_STACONNECTED`, a station whose MAC is not on the allowlist
  is deauthenticated immediately, every time. The allowlist holds one or more
  MACs (the scale's, plus room for a replacement).
- `max_connection = 2` (builder's call): a second slot stops a stray device
  holding the only slot and locking the scale out between deauths.
- Hidden SSID available as a config option, off by default (whether the
  Aria finds a hidden network is a bench check).
- Channel follows the upstream link (an ESP32 STA+AP shares one radio
  channel).

### Forwarding

- lwIP NAPT from the AP subnet to the STA interface.
- The AP runs a DHCP server for its own private subnet and hands out the DNS
  server learned from upstream DHCP, so the scale resolves through the home
  network's local DNS and its Fitbit-to-add-on redirect.
- No port forwarding or inbound access. An lwIP IPv4 input hook
  (`main/relay_lwip_hooks.c`, decision in `components/fwd_filter/`) drops
  packets that arrive on the STA side addressed to the AP subnet, so a LAN
  host with a static route via the relay cannot reach the scale. It runs
  before NAPT translation, so return traffic for the scale's own connections
  (still addressed to the STA's own IP) is unaffected.

### Status LED

The Super Mini's onboard LED shows state for bench debugging: connecting
upstream, upstream up, scale connected. Exact patterns are the builder's
call.

### Site config

- Site config (home SSID and passphrase, optional BSSID, AP transmit power,
  hidden flag, MAC allowlist) lives in a gitignored local file with a
  committed `.example` holding placeholders only.
- The release app binary contains no site config, so it stays publishable
  and flashable as-is. Site config is stored in an NVS partition generated
  locally from the gitignored file (ESP-IDF `nvs_partition_gen.py`) and
  flashed alongside the release binaries. It uses its own partition, not the
  default `nvs` that the Wi-Fi driver and PHY calibration write to, so the
  phase 1 partition table includes it. `CLAUDE.md` and `.gitignore`
  currently name `sdkconfig.local` / `site_config.h`; phase 1 updates them to
  match.
- Config is validated at boot; invalid or missing config is reported on the
  serial log and LED, and the relay does not start the AP.

### Testing

- Pure logic (MAC parsing and allowlist matching, config validation, backoff
  schedule) is kept free of ESP-IDF radio calls and unit-tested on the host
  so agents can run it in CI.
- Radio behaviour is verified by human-run bench checks; end-to-end
  behaviour by a human-run install check.

## Phases

Each phase is one or a few PRs and becomes an issue under the firmware epic.

1. **Scaffold and build pipeline.** ESP-IDF project for `esp32c3`, pinned
   IDF in CI (firmware build added to the existing `ci` job in `ci.yml`,
   which is already the required check), host unit-test harness,
   partition table with a site-config NVS partition, site-config format with
   `.example` and NVS generation, release job attaching bootloader,
   partition table, app, merged image and the NVS generation instructions,
   app version from `version.txt`, Dependabot for Actions. Update
   `CLAUDE.md` and `.gitignore` for the site-config file.
2. **Upstream link.** STA join, BSSID pin, reconnect with backoff, status
   LED. Bench: joins the pinned AP, recovers after the AP restarts.
3. **Scale access point.** SoftAP cloning the home SSID, WPA2/CCMP without
   required PMF, 802.11b only, low transmit power, MAC allowlist, two slots,
   hidden option. Bench: the scale associates with the relay; a phone that
   knows the passphrase is kicked off; transmit power tuned so devices
   elsewhere in the house don't see the relay as strongest, while the
   relay's own upstream link stays stable at that power.
4. **Forwarding and acceptance.** NAPT, DHCP with upstream DNS. Bench: the
   scale gets an address and its Fitbit hostname resolves to the add-on.
   Install: 802.11b disabled on UniFi (minimum rate raised); the scale, at
   its real location, associates only with the relay, and a weigh-in shows
   up in the Home Assistant add-on; no other device is seen on the relay
   over a few days.

## Left to the builder

- Module layout, task structure, and the host test framework.
- Backoff constants, LED patterns, AP subnet and channel-change handling.
- Exact site-config file format and NVS key names.
- Release asset naming and the flashing instructions in the README.
