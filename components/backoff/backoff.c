/**
 * @file backoff.c
 * @brief Capped exponential backoff schedule; see backoff.h.
 */

#include "backoff.h"

/** Largest doubling count applied before the schedule is pinned at the cap. */
#define BACKOFF_MAX_SHIFT 16u

_Static_assert(((uint64_t)BACKOFF_BASE_MS << BACKOFF_MAX_SHIFT) >= BACKOFF_CAP_MS,
               "BACKOFF_MAX_SHIFT must reach BACKOFF_CAP_MS");
_Static_assert(((uint64_t)BACKOFF_BASE_MS << BACKOFF_MAX_SHIFT) <= UINT32_MAX,
               "BACKOFF_BASE_MS << BACKOFF_MAX_SHIFT must fit in 32 bits");

void backoff_reset(backoff_t *b)
{
    b->attempt = 0;
}

uint32_t backoff_next_ms(backoff_t *b)
{
    uint32_t delay = BACKOFF_CAP_MS;
    if (b->attempt < BACKOFF_MAX_SHIFT) {
        uint32_t shifted = BACKOFF_BASE_MS << b->attempt;
        delay = shifted < BACKOFF_CAP_MS ? shifted : BACKOFF_CAP_MS;
    }
    if (b->attempt < UINT32_MAX) {
        b->attempt++;
    }
    return delay;
}
