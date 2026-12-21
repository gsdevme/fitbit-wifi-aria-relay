/**
 * @file fwd_filter.c
 * @brief Routed-inbound drop decision; see fwd_filter.h.
 */

#include "fwd_filter.h"

#include "subnet.h"

#define HOST_MASK 0xFFFFFFFFu

bool fwd_filter_drop(uint32_t dst, uint32_t inp_addr, uint32_t ap_net, uint32_t ap_mask)
{
    return subnet_overlaps(dst, HOST_MASK, ap_net, ap_mask) &&
           !subnet_overlaps(inp_addr, HOST_MASK, ap_net, ap_mask);
}
