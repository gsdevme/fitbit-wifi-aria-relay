/**
 * @file relay_lwip_hooks.h
 * @brief lwIP hooks for the relay, injected into the lwIP component's build.
 *
 * The top-level CMakeLists.txt points ESP_IDF_LWIP_HOOK_FILENAME at this
 * header for the lwIP component only, so lwip_default_hooks.h includes it
 * while lwIP compiles. It must stay self-contained and light: it is included
 * from inside lwIP's own headers, so it declares the hook with forward
 * declarations rather than including lwIP.
 */

#ifndef RELAY_LWIP_HOOKS_H
#define RELAY_LWIP_HOOKS_H

#ifdef __cplusplus
extern "C" {
#endif

struct pbuf;
struct netif;

/**
 * @brief lwIP IPv4 input hook: drop routed inbound traffic to the AP subnet.
 *
 * Called by ip4_input() in the tcpip thread for every IPv4 packet, after the
 * version check and before NAPT translation, length trimming and checksum
 * checks. Drops (and frees) a packet whose destination is in the AP subnet
 * when it arrived on a netif outside the AP subnet, as decided by
 * fwd_filter_drop(). A packet too short to hold an IPv4 header is left to
 * ip4_input(). Never blocks or logs.
 *
 * @param p   The received packet; freed here when dropped.
 * @param inp The netif the packet arrived on.
 * @return 0 to let lwIP process the packet; 1 if it was dropped and freed.
 */
int relay_ip4_input_hook(struct pbuf *p, struct netif *inp);

#define LWIP_HOOK_IP4_INPUT relay_ip4_input_hook

#ifdef __cplusplus
}
#endif

#endif /* RELAY_LWIP_HOOKS_H */
