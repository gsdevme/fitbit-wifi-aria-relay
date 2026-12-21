/**
 * @file subnet.c
 * @brief IPv4 subnet overlap check; see subnet.h.
 */

#include "subnet.h"

bool subnet_overlaps(uint32_t a, uint32_t amask, uint32_t b, uint32_t bmask)
{
    if (amask == 0 || bmask == 0) {
        return false;
    }
    uint32_t mask = amask & bmask;
    return (a & mask) == (b & mask);
}
