/**
 * @file test_backoff.c
 * @brief Host unit tests for the capped exponential backoff schedule.
 *
 * Covers the doubling-then-cap sequence, reset, and saturation of the
 * attempt counter without shift overflow.
 */

#include <stddef.h>
#include <stdint.h>

#include "backoff.h"
#include "unity.h"

void setUp(void) {}

void tearDown(void) {}

/** @brief The delay doubles from the base and stops at the cap. */
static void test_schedule_doubles_then_caps(void)
{
    backoff_t b;
    backoff_reset(&b);
    const uint32_t expected[] = {1000, 2000, 4000, 8000, 16000, 30000, 30000, 30000};
    for (size_t i = 0; i < sizeof expected / sizeof expected[0]; i++) {
        TEST_ASSERT_EQUAL_UINT32(expected[i], backoff_next_ms(&b));
    }
}

/** @brief Resetting restarts the schedule at the base delay. */
static void test_reset_restarts_schedule(void)
{
    backoff_t b;
    backoff_reset(&b);
    backoff_next_ms(&b);
    backoff_next_ms(&b);
    backoff_next_ms(&b);
    backoff_reset(&b);
    TEST_ASSERT_EQUAL_UINT32(1000, backoff_next_ms(&b));
}

/** @brief The attempt counter saturates at UINT32_MAX instead of wrapping. */
static void test_saturates_without_wrapping(void)
{
    backoff_t b = {.attempt = UINT32_MAX - 1};
    TEST_ASSERT_EQUAL_UINT32(30000, backoff_next_ms(&b));
    TEST_ASSERT_EQUAL_UINT32(30000, backoff_next_ms(&b));
    TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, b.attempt);
}

/** @brief An attempt count past the word width is capped, not shifted. */
static void test_large_attempt_is_capped(void)
{
    backoff_t b = {.attempt = 40};
    TEST_ASSERT_EQUAL_UINT32(30000, backoff_next_ms(&b));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_schedule_doubles_then_caps);
    RUN_TEST(test_reset_restarts_schedule);
    RUN_TEST(test_saturates_without_wrapping);
    RUN_TEST(test_large_attempt_is_capped);
    return UNITY_END();
}
