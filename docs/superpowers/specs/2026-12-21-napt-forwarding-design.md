# Phase 4: forwarding the scale's traffic (#9)

Part of epic #6. Builds on the scale access point from #8
(`docs/superpowers/specs/2026-12-20-scale-ap-design.md`) and implements the
Forwarding section of `2026-12-19-aria-relay-firmware-design.md`.

## Intent

The scale already joins the relay: on the 2026-12-21 bench it associated over
802.11b, got 10.73.0.2 from the relay's DHCP server and left about 7 seconds
later, because nothing forwarded its upload. This phase makes the upload
reach the Home Assistant add-on. The scale's Fitbit hostname resolves to the
add-on through the home network's DNS server, so the relay must hand that DNS
server to the scale and route the scale's traffic out through the upstream
link.

## Goals

- lwIP NAPT from the AP subnet (10.73.0.0/24) to the STA interface.
- The relay's DHCP server offers the upstream DNS server learned from the
  STA's DHCP lease (`wifi_sta_upstream_dns()`), and re-offers it whenever the
  STA gets a new lease.
- Upstream reconnects and channel changes keep working without a reboot.
- The 10.73.0.0/24 overlap check is correct and readable: it names the
  upstream network in its error and skips the check when the upstream netmask
  is 0 (the accepted nit from PR #14).
- README install steps, including disabling 802.11b on UniFi.

## Non-goals

- A DNS proxy or cache on the relay. The design says to hand out the upstream
  DNS server.
- Port forwarding or any inbound access to the scale.
- Tuning `tx_power`. That is a bench item, run once forwarding works.

## Anti-goals

- A scale lease without a DNS server. The scale gives up within seconds, so a
  lease that cannot resolve the Fitbit hostname is a failed weigh-in.
- Reaching anything other than the upstream network from the AP side, or
  reaching the scale from upstream.

## Approaches

1. **Hold DHCP until upstream is up (picked).** The AP starts at boot, as in
   #8, but its DHCP server stays stopped until the STA has an address and a
   DNS server. Then the relay sets the DNS offer, starts DHCP and enables NAPT.
   A scale that joins earlier keeps retrying DHCP until it gets a reply.
   Picked because it can never hand out a lease without DNS.
2. **DHCP from boot, DNS patched in later.** This is simpler, but a scale that
   joins before upstream is up gets a lease with no DNS server and keeps it
   for the lease time.
3. **Relay as DNS forwarder.** This would offer 10.73.0.1 and proxy the
   queries. It rides out upstream DNS changes, but it adds a component the
   design rejected, and it adds RAM and code for no gain on this network.

## Design

- **Build config:** add `CONFIG_LWIP_IP_FORWARD=y` and
  `CONFIG_LWIP_IPV4_NAPT=y` to `sdkconfig.defaults`.
- **Boot:** `set_ap_subnet` (`main/wifi_ap.c`) keeps setting 10.73.0.1/24 but
  leaves DHCPS stopped. `wifi_ap.c` keeps the AP netif handle.
- **Upstream up:** `on_got_ip` (`main/wifi_sta.c`) calls a new `wifi_ap`
  entry point with the STA's IP info and DNS server. That entry point:
  1. Runs the overlap check. On overlap it logs the error, naming both
     networks, and stops DHCP so no lease leads into a broken route; the
     status shows `forwarding off (overlap)`. *(builder's call: forwarding
     into an overlapping subnet cannot work, so failing visibly beats
     half-working.)*
  2. Stops DHCPS, sets the DNS offer
     (`esp_netif_dhcps_option(..., ESP_NETIF_DOMAIN_NAME_SERVER, ...)`) and
     the AP netif's main DNS, sets the lease time to 10 minutes, and starts
     DHCPS.
  3. Enables NAPT on the AP netif (`esp_netif_napt_enable`), once.
  It re-runs on every new STA lease, so a changed DNS server reaches the scale
  within one lease. Without a DNS server it leaves DHCP stopped and logs why.
- **Upstream down:** nothing is torn down. DHCP and NAPT stay as they are, and
  the next lease refreshes them. The AP follows the STA's channel through the
  driver, as in #8.
- **Overlap logic:** `subnets_overlap` moves out of `wifi_ap.c` into a pure-C
  component (`components/subnet`), following the `components/allowlist`
  pattern, with host tests in `tests/host/`. It returns "no overlap" when
  either netmask is 0.
- **Status log:** the `ap up` line gains the DNS server being offered,
  `dns <ip>, napt off` when DHCP offers it but NAPT failed to enable (retried
  on the next lease, which moves it to `dns <ip>` once NAPT is on), or
  `dns waiting` before the first usable upstream lease.
- **README:** an Install section: flash, place the relay near the scale,
  disable 802.11b on UniFi by raising the 2.4 GHz minimum data rate, and
  check the weigh-in arrives.

## Left to the builder

- Exact function names, and the order of the DHCPS option calls within the
  stop/set/start window.
- Whether NAPT is re-enabled per lease or once. It must be idempotent either
  way.

## Verification

- Host tests for the overlap logic, including netmask 0, an identical subnet,
  a disjoint subnet, and a wider upstream that contains 10.73.0.0/24.
- `idf.py build` in the IDF container. CI green.
- Bench (human, #9): the scale gets 10.73.0.x, resolves its Fitbit hostname
  through the offered DNS, and a weigh-in reaches the add-on. The deferred
  #8 checks run in the same session.
