# fitbit-wifi-aria-relay

ESP32-C3 firmware that gives a Fitbit Aria Wi-Fi scale its own small 802.11b
access point and forwards its uploads (NAT) onto the home network, so the main
Wi-Fi can drop 802.11b. Only the scale may join: the relay copies the home
SSID the scale already knows, runs 802.11b only at low power, and
deauthenticates any MAC not on its allowlist. The firmware is being built
under its own epic; see the
[firmware design](docs/superpowers/specs/2026-12-19-aria-relay-firmware-design.md).

## How it works

![Cutaway of a house: the scale in the bathroom sits inside the relay's small Wi-Fi bubble, outside the UniFi access point's range; weigh-ins hop scale, relay, access point, cable, Home Assistant, while a phone is bounced off the relay](docs/images/relay-house.svg)

![Wiring diagram: the scale joins only the relay over 802.11b; the relay joins UniFi as one client and NATs the scale's traffic to the local DNS and the Home Assistant add-on; phones are kicked off the relay, and UniFi refuses the scale](docs/images/relay-wiring.svg)

## Flashing

The firmware and the site config are flashed separately. Each release ships
the firmware; your Wi-Fi details go into a small NVS image that you build
yourself and never commit.

You need a clone of this repository (for `site-config.conf.example` and
`scripts/gen-site-nvs.sh`), Python 3 and two packages. Neither needs a full
ESP-IDF install.

```bash
pip install "esptool>=5" esp-idf-nvs-partition-gen
```

1. Download the bins from a
   [GitHub release](https://github.com/gsdevme/fitbit-wifi-aria-relay/releases).
   Each release has four:

   | Asset | Offset |
   | --- | --- |
   | `aria-relay-<version>-bootloader.bin` | `0x0` |
   | `aria-relay-<version>-partition-table.bin` | `0x8000` |
   | `aria-relay-<version>-app.bin` | `0x20000` |
   | `aria-relay-<version>-merged.bin` | `0x0` (all three in one image) |

2. Copy the example config and fill it in. `site-config.conf` is gitignored;
   never commit it. The comments in the example describe each key. Every
   value must be edited: the generator refuses any value still containing
   `CHANGE_ME`, and the firmware rejects the example's all-zero
   `allow_macs` placeholder.

   ```bash
   cp site-config.conf.example site-config.conf
   ```

3. Build the NVS image. This writes `site-nvs.bin` in the repository root
   (gitignored); run it from there.

   ```bash
   scripts/gen-site-nvs.sh
   ```

4. Connect the board over USB and flash the firmware and the config in one
   call. The config goes in the `site` partition at `0x10000`.

   ```bash
   esptool --chip esp32c3 write-flash \
     0x0 aria-relay-<version>-bootloader.bin \
     0x8000 aria-relay-<version>-partition-table.bin \
     0x10000 site-nvs.bin \
     0x20000 aria-relay-<version>-app.bin
   ```

To change the config later, edit `site-config.conf`, rebuild the image and
flash only the `site` partition:

```bash
scripts/gen-site-nvs.sh
esptool --chip esp32c3 write-flash 0x10000 site-nvs.bin
```

### Using the merged image

The merged image covers the flash from `0x0` past `0x20000`, including the
`site` partition, so esptool will not take it and the NVS image in one call.
Flash it first, then the config:

```bash
esptool --chip esp32c3 write-flash 0x0 aria-relay-<version>-merged.bin
esptool --chip esp32c3 write-flash 0x10000 site-nvs.bin
```

Flashing the merged image wipes the site config. Every time you flash it,
flash `site-nvs.bin` at `0x10000` again afterwards.

### Checking the serial log

The board logs over its native USB port at boot. Open it with any serial
monitor, for example `python -m serial.tools.miniterm <port> 115200`. With a
good config the relay joins your Wi-Fi as a client and starts its own
access point for the scale, so the serial log and the LED report both.

- Good config: `aria-relay <version>`, one line per setting (the passphrase
  shows only its length), then `site config ok`.
- No config flashed: `site config missing: ... (flash a site NVS image at
  0x10000)`, then `AP not started`.
- Config unreadable: `site config unreadable: ... (regenerate and re-flash the
  site NVS image at 0x10000)`, then `AP not started`.
- Invalid config: `site config invalid: <reason>`, then `AP not started`.
  Fix the value named in the reason, rebuild the image and flash `0x10000`.

With a good config the relay then joins the upstream Wi-Fi:

- `upstream not started` (error, repeated every 10 seconds): Wi-Fi setup
  failed at boot; see the error line logged at boot for the cause.
- `upstream connecting`: joining; repeated every 10 seconds until it is up.
- `upstream up: ip <a.b.c.d> dns <a.b.c.d>`: got an address; also the 10
  second status line while connected. `dns none` means the lease carried no
  DNS server.
- `upstream disconnected (reason <N>), retry in <ms> ms` (warning): the link
  dropped or the join failed. Retries wait 1, 2, 4, 8 and 16 seconds, then
  30 seconds, forever. `<N>` is the ESP-IDF Wi-Fi disconnect reason code.
- `upstream lost ip` (warning): an IP lease expired, or the station stayed
  disconnected past the IP-lost interval; the relay shows the joining LED
  until it gets an address again.
- `esp_wifi_connect (<why>) failed: <err>, retry in <ms> ms` (error, rare):
  the driver refused to start a join; it is retried on the same schedule.

The access point line follows the upstream line every 10 seconds:

- `ap up: hidden <0|1>, tx_power <N|?>, dns <ip>|dns <ip>, napt off|dns
  waiting|forwarding off (overlap), scale connected|absent`: the access point
  is running; `hidden 1` means it does not broadcast its SSID, `tx_power` is
  the radio's current transmit power cap in 0.25 dBm units (`?` if the driver
  cannot report it), and `scale connected` means an allowlisted scale is associated. The `dns`
  field is the forwarding state: `dns <ip>` is the upstream DNS server handed
  to the scale, `dns <ip>, napt off` means the scale gets an address and that
  DNS server but NAPT failed to enable, so nothing is forwarded (it is retried
  on the next upstream lease), `dns waiting` means no usable upstream lease
  yet (no lease, a lease without a DNS server, or a failed DHCP restart), and
  `forwarding off (overlap)` means the home network uses the access point's
  subnet.
- `AP not started` (error): Wi-Fi started but the access point did not (the
  upstream link still works; see `AP setup failed` at boot), or the config was
  unusable. It follows `upstream not started` when Wi-Fi setup failed.

The access point hands the scale an address on its own subnet,
`10.73.0.0/24` (the relay is `10.73.0.1`), chosen to stay clear of common home
LAN ranges. Its DHCP leases last 10 minutes. It starts on channel 1 and moves
to the upstream link's channel once the relay joins upstream.

These access point lines are logged only when their event happens, not
every 10 seconds:

- `AP setup failed: <err>, starting upstream only` (error, at boot): the
  access point could not be configured; the relay joins upstream without it.
- `AP rejected the 64-hex PSK; use the 8-63 character passphrase in site
  config` (error, at boot, before `AP setup failed`): `wifi_pass` is a
  64-hex PSK and the access point would not take it; set `wifi_pass` to the
  network's passphrase instead.
- `tx_power set to <N> (0.25 dBm)`: logged once after Wi-Fi starts, with the
  transmit power cap the driver reports after applying it (the requested
  value if it cannot report it). If that first attempt failed, or the driver
  could not report the value, it is retried when the relay joins upstream
  and logged then.
- `upstream network <a.b.c.d>/<mask> overlaps AP subnet 10.73.0.0/24`
  (error): the home network uses addresses in the access point's subnet, so
  the scale's traffic cannot be routed upstream reliably. The relay stops
  handing out addresses (the status shows `forwarding off (overlap)`).
  Forwarding resumes on the next lease from a non-overlapping network that
  also has a DNS server.
- `tx_power drifted to <N>, re-applied <M>` (warning): joining the upstream
  network replaced the transmit power cap, so the relay set it back.
- `napt on` then `dhcp offering dns <ip>`: `napt on` is logged once, when the
  first upstream lease with a DNS server arrives; `dhcp offering dns` is
  logged then and again whenever the upstream DNS server changes. The scale's
  traffic is now forwarded. See [Install](#install) for the full sequence
  expected when the scale joins.
- `dhcp waiting: upstream gave no dns` (warning): the upstream lease carried
  no DNS server. If forwarding has not started, DHCP stays stopped until a
  lease has a DNS server; otherwise the relay keeps offering the last DNS
  server.
- `scale connected aa:bb:cc:dd:ee:ff`: an allowlisted scale associated.
  `scale disconnected aa:bb:cc:dd:ee:ff` follows when it leaves.
- `kicked aa:bb:cc:dd:ee:ff (not on allowlist)` (warning): a station that is
  not in `allow_macs` associated and was disconnected.

The status LED (blue, GPIO8) shows the same state:

| LED | Meaning |
| --- | --- |
| Off | No config, or a fault |
| Fast blink | Joining the upstream Wi-Fi |
| Solid | Upstream Wi-Fi up |
| Double blink | Scale connected (upstream up) |

Without a usable config the board stays idle and repeats the error line and
`AP not started` every 10 seconds, so opening the monitor late is fine. Press
RESET to see the full boot log again. It does not crash or reboot.

### Bench tooling on macOS

Docker cannot pass USB through on macOS, so flashing and the serial monitor
run natively. With [uv](https://docs.astral.sh/uv/) nothing needs a global
`pip install`:

```bash
uv tool install esptool

NVS_PARTITION_GEN="uv run --no-project --with esp-idf-nvs-partition-gen python -m esp_idf_nvs_partition_gen" \
  scripts/gen-site-nvs.sh

uv run --with pyserial python -m serial.tools.miniterm <port> 115200
```

### Building

Releases are built by CI. To build locally, run `idf.py build` with ESP-IDF
v5.5.7, or use Espressif's container:

```bash
docker run --rm --user "$(id -u):$(id -g)" -v "$PWD:/project" -w /project -e IDF_TARGET=esp32c3 -e IDF_COMPONENT_MANAGER=0 -e CCACHE_DISABLE=1 espressif/idf:v5.5.7 idf.py build
```

The image runs as your user so `build/` is not root-owned on Linux.
`IDF_COMPONENT_MANAGER=0` and `CCACHE_DISABLE=1` are needed because a non-root
user cannot write the component manager's or ccache's directories in the
image; the project has no managed components.

The bins land in `build/`: `bootloader/bootloader.bin`,
`partition_table/partition-table.bin` and `aria-relay.bin`, at the same
offsets as above.

## Install

1. Flash the firmware and the site image as described in
   [Flashing](#flashing).
2. Power the relay close to the scale, ideally in the same room. The board's
   antenna is weak.
3. On UniFi, turn off 802.11b for the SSID by raising the 2.4 GHz minimum
   data rate above 11 Mbps. The relay carries the scale's 802.11b traffic, so
   the main Wi-Fi no longer needs it.
4. Leave `ap_hidden=0`. The Aria does not find a hidden SSID (bench,
   2026-12-21).
5. Open the serial monitor (this resets the board) and wait for `napt on`
   and `dhcp offering dns <ip>`, which are logged on the first upstream lease,
   seconds after boot. Then step on the scale. The log should show:

   ```text
   napt on
   dhcp offering dns <ip>
   scale connected <MAC>
   DHCP server assigned IP to a client, IP is: 10.73.0.x
   ```

   `napt on` appears once, when the relay first gets an upstream lease with a
   DNS server; `dhcp offering dns` appears then and again if the upstream DNS
   server changes. The 10 second status line should read
   `ap up: hidden 0, tx_power <N|?>, dns <ip>, scale connected`. `dns waiting`
   means no usable upstream lease yet; `forwarding off (overlap)` means the
   home network uses `10.73.0.0/24`.
6. Check that the weigh-in shows up in the Home Assistant add-on.

### Transmit power

`tx_power` is in 0.25 dBm units and is set in the site config. On the bench
(2026-12-21), the cautious `tx_power=34` (8.5 dBm) was too weak: the scale did
not find the relay. At `84` the scale joined; the driver caps it at 80
(20 dBm). Settle the final value at the install, starting low and raising it
only until the scale joins reliably.

## Development

The project is built mostly by Claude agents, with GitHub Issues and a GitHub Project as the source of truth
for work; see the
[agentic development workflow design](docs/superpowers/specs/2026-12-19-agentic-dev-workflow-design.md)
for how changes are tracked, reviewed and released.

Agents working in this repository follow [CLAUDE.md](CLAUDE.md). One-off
manual setup (tokens, secrets, board workflows, branch protection) is in the
[setup checklist](docs/setup-checklist.md).
