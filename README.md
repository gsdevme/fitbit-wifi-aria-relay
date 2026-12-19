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

## Development

The project is built mostly by Claude agents, with GitHub Issues and a GitHub Project as the source of truth
for work; see the
[agentic development workflow design](docs/superpowers/specs/2026-12-19-agentic-dev-workflow-design.md)
for how changes are tracked, reviewed and released.

Agents working in this repository follow [CLAUDE.md](CLAUDE.md). One-off
manual setup (tokens, secrets, board workflows, branch protection) is in the
[setup checklist](docs/setup-checklist.md).
