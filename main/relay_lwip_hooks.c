/**
 * @file relay_lwip_hooks.c
 * @brief lwIP IPv4 input hook that drops routed inbound traffic; see
 * relay_lwip_hooks.h and fwd_filter.h.
 *
 * The AP subnet comes from the address macros in wifi_ap.h, converted to
 * network byte order at compile time to match the addresses lwIP holds, so
 * the hook reads no shared state and takes no lock.
 */

#include "relay_lwip_hooks.h"

#include <stdint.h>

#include "lwip/def.h"
#include "lwip/ip4_addr.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/prot/ip4.h"

#include "fwd_filter.h"
#include "wifi_ap.h"

/** Network-order address from an octet-list macro, expanded before LWIP_MAKEU32 sees it. */
#define OCTETS_TO_N(...) PP_HTONL(LWIP_MAKEU32(__VA_ARGS__))
#define AP_NET_N OCTETS_TO_N(WIFI_AP_IP_OCTETS)
#define AP_MASK_N OCTETS_TO_N(WIFI_AP_NETMASK_OCTETS)

int relay_ip4_input_hook(struct pbuf *p, struct netif *inp)
{
    if (p->len < sizeof(struct ip_hdr)) {
        return 0;
    }
    const struct ip_hdr *iphdr = (const struct ip_hdr *)p->payload;
    uint32_t dst = ip4_addr_get_u32(&iphdr->dest);
    uint32_t inp_addr = ip4_addr_get_u32(netif_ip4_addr(inp));
    if (!fwd_filter_drop(dst, inp_addr, AP_NET_N, AP_MASK_N)) {
        return 0;
    }
    pbuf_free(p);
    return 1;
}
