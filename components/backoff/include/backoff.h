/**
 * @file backoff.h
 * @brief Capped exponential backoff schedule for upstream reconnects.
 *
 * Pure C with no ESP-IDF dependency, so it is unit tested on the host. The
 * caller keeps a backoff_t, asks for the next delay after each failed attempt
 * and resets it once a connection succeeds.
 */

#ifndef BACKOFF_H
#define BACKOFF_H

#include <stdint.h>

/** @brief Delay of the first attempt, in milliseconds. */
#define BACKOFF_BASE_MS 1000u

/** @brief Longest delay the schedule ever returns, in milliseconds. */
#define BACKOFF_CAP_MS 30000u

/** @brief Backoff state: the number of delays handed out since the last reset. */
typedef struct {
    uint32_t attempt;
} backoff_t;

/**
 * @brief Restart the schedule at the base delay.
 * @param b State to reset.
 */
void backoff_reset(backoff_t *b);

/**
 * @brief Return the delay for the current attempt and advance the schedule.
 *
 * The delay is BACKOFF_BASE_MS doubled per attempt, capped at BACKOFF_CAP_MS.
 * The attempt counter saturates at UINT32_MAX rather than wrapping.
 *
 * @param b State to read and advance.
 * @return Delay in milliseconds.
 */
uint32_t backoff_next_ms(backoff_t *b);

#endif /* BACKOFF_H */
