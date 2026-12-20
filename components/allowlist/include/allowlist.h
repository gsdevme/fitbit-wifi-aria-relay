/**
 * @file allowlist.h
 * @brief Scale MAC allowlist matching for the relay access point.
 *
 * Pure C with no ESP-IDF dependency, so it is unit tested on the host. The
 * Wi-Fi event handler asks whether a station that associated with the access
 * point is on the allowlist parsed from the site config.
 */

#ifndef ALLOWLIST_H
#define ALLOWLIST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "site_config.h"

/**
 * @brief Test whether a station MAC is on the allowlist.
 *
 * @param list Allowlist entries; NULL matches nothing.
 * @param n    Number of entries in @p list to consult; 0 matches nothing.
 * @param mac  Station MAC address, 6 bytes; must be non-NULL.
 * @return true if @p mac equals one of the first @p n entries.
 */
bool allowlist_contains(const mac_addr_t *list, size_t n, const uint8_t mac[6]);

#endif /* ALLOWLIST_H */
