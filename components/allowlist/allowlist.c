/**
 * @file allowlist.c
 * @brief Scale MAC allowlist matching; see allowlist.h.
 */

#include "allowlist.h"

#include <string.h>

bool allowlist_contains(const mac_addr_t *list, size_t n, const uint8_t mac[6])
{
    if (list == NULL) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        if (memcmp(list[i].b, mac, sizeof list[i].b) == 0) {
            return true;
        }
    }
    return false;
}
