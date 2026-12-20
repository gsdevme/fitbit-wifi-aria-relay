/**
 * @file test_allowlist.c
 * @brief Host unit tests for scale MAC allowlist matching.
 *
 * Covers matching at either end of the list, near-miss addresses, and the
 * degenerate inputs (empty, NULL, entries beyond the count).
 */

#include <stddef.h>
#include <stdint.h>

#include "allowlist.h"
#include "unity.h"

void setUp(void) {}

void tearDown(void) {}

static const mac_addr_t LIST[3] = {
    {{0x00, 0x11, 0x22, 0x33, 0x44, 0x55}},
    {{0x02, 0x00, 0x00, 0x00, 0x00, 0x01}},
    {{0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff}},
};

/** @brief The first list entry matches. */
static void test_matches_first_entry(void)
{
    const uint8_t mac[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    TEST_ASSERT_TRUE(allowlist_contains(LIST, 3, mac));
}

/** @brief The last list entry matches. */
static void test_matches_last_entry(void)
{
    const uint8_t mac[6] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
    TEST_ASSERT_TRUE(allowlist_contains(LIST, 3, mac));
}

/** @brief An address absent from the list does not match. */
static void test_no_match(void)
{
    const uint8_t mac[6] = {0x10, 0x20, 0x30, 0x40, 0x50, 0x60};
    TEST_ASSERT_FALSE(allowlist_contains(LIST, 3, mac));
}

/** @brief An address differing only in its first byte does not match. */
static void test_differs_in_first_byte_only(void)
{
    const uint8_t mac[6] = {0x01, 0x11, 0x22, 0x33, 0x44, 0x55};
    TEST_ASSERT_FALSE(allowlist_contains(LIST, 3, mac));
}

/** @brief An address differing only in its last byte does not match. */
static void test_differs_in_last_byte_only(void)
{
    const uint8_t mac[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x56};
    TEST_ASSERT_FALSE(allowlist_contains(LIST, 3, mac));
}

/** @brief A zero-length list matches nothing. */
static void test_n_zero_matches_nothing(void)
{
    const uint8_t mac[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    TEST_ASSERT_FALSE(allowlist_contains(LIST, 0, mac));
}

/** @brief A NULL list matches nothing. */
static void test_null_list_matches_nothing(void)
{
    const uint8_t mac[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    TEST_ASSERT_FALSE(allowlist_contains(NULL, 2, mac));
}

/** @brief An entry at or beyond n is not consulted. */
static void test_ignores_entries_past_n(void)
{
    const uint8_t mac[6] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
    TEST_ASSERT_FALSE(allowlist_contains(LIST, 2, mac));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_matches_first_entry);
    RUN_TEST(test_matches_last_entry);
    RUN_TEST(test_no_match);
    RUN_TEST(test_differs_in_first_byte_only);
    RUN_TEST(test_differs_in_last_byte_only);
    RUN_TEST(test_n_zero_matches_nothing);
    RUN_TEST(test_null_list_matches_nothing);
    RUN_TEST(test_ignores_entries_past_n);
    return UNITY_END();
}
