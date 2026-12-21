/**
 * @file subnet.h
 * @brief IPv4 subnet overlap check for the relay access point.
 *
 * Pure C with no ESP-IDF dependency, so it is unit tested on the host. The
 * firmware asks whether the upstream lease's network overlaps the access
 * point's fixed subnet, which would make forwarding between them ambiguous.
 */

#ifndef SUBNET_H
#define SUBNET_H

#include <stdbool.h>
#include <stdint.h>

/**
 * @brief Whether two IPv4 networks overlap.
 *
 * Compares both addresses under the wider of the two (contiguous) netmasks,
 * which is their bitwise AND. Byte order does not matter as long as all four
 * values share it. A netmask of 0 means the network is unknown, so the check
 * is skipped rather than reported as overlapping everything.
 *
 * @param a     Address in the first network.
 * @param amask Netmask of the first network.
 * @param b     Address in the second network.
 * @param bmask Netmask of the second network.
 * @return true if the networks share any address; false if they do not or
 *         if either netmask is 0.
 */
bool subnet_overlaps(uint32_t a, uint32_t amask, uint32_t b, uint32_t bmask);

#endif /* SUBNET_H */
