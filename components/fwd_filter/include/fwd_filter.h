/**
 * @file fwd_filter.h
 * @brief Decision to drop routed inbound traffic to the relay access point.
 *
 * Pure C with no ESP-IDF dependency, so it is unit tested on the host. lwIP
 * forwards IP between the upstream station and the access point, so a host on
 * the upstream LAN with a static route to the AP subnet via the relay could
 * reach the scale directly. The firmware's lwIP IPv4 input hook asks this
 * function about every incoming packet and drops those it flags.
 *
 * The hook runs as the packet enters ip4_input(), before NAPT translates it.
 * Return traffic for the scale's own connections is therefore still addressed
 * to the station's own upstream address, never to the AP subnet, and passes;
 * the decision needs no NAPT state. LWIP_HOOK_IP4_CANFORWARD would not do:
 * it runs after NAPT has rewritten that return traffic's destination into the
 * AP subnet, where it looks the same as a routed packet.
 */

#ifndef FWD_FILTER_H
#define FWD_FILTER_H

#include <stdbool.h>
#include <stdint.h>

/**
 * @brief Whether to drop an incoming IPv4 packet.
 *
 * Drops a packet addressed into the AP network that arrived on a netif whose
 * own address is outside the AP network, that is, the upstream station
 * (including one with no address yet, 0). Packets that arrived on the AP side
 * pass, whatever their destination. This includes packets from upstream to
 * the relay's own AP-side address, which is intended. Byte order does not
 * matter as long as all four values share it.
 *
 * @param dst      The packet's destination address.
 * @param inp_addr The IPv4 address of the netif the packet arrived on, or 0.
 * @param ap_net   An address in the AP network (its network or gateway address).
 * @param ap_mask  The AP network's netmask.
 * @return true to drop the packet; false to process it normally.
 */
bool fwd_filter_drop(uint32_t dst, uint32_t inp_addr, uint32_t ap_net, uint32_t ap_mask);

#endif /* FWD_FILTER_H */
