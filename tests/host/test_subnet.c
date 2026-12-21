/**
 * @file test_subnet.c
 * @brief Host unit tests for the IPv4 subnet overlap check.
 *
 * The AP network is fixed at 10.73.0.1/24, as on the device. Covers disjoint,
 * identical, containing, contained and adjacent upstream networks, and the
 * zero-netmask guard that skips the check.
 */

#include <stdbool.h>
#include <stdint.h>

#include "subnet.h"
#include "unity.h"

/**
 * @brief Build a host-order IPv4 address or netmask from its four octets.
 */
static uint32_t ip(uint8_t a, uint8_t b, uint8_t c, uint8_t d)
{
    return ((uint32_t)a << 24) | ((uint32_t)b << 16) | ((uint32_t)c << 8) | d;
}

#define AP_IP ip(10, 73, 0, 1)
#define AP_MASK ip(255, 255, 255, 0)

void setUp(void) {}

void tearDown(void) {}

/** @brief An upstream network on another /24 does not overlap. */
static void test_disjoint_upstream(void)
{
    TEST_ASSERT_FALSE(subnet_overlaps(AP_IP, AP_MASK, ip(10, 10, 40, 157), ip(255, 255, 255, 0)));
}

/** @brief An upstream lease on the AP's own /24 overlaps. */
static void test_same_subnet(void)
{
    TEST_ASSERT_TRUE(subnet_overlaps(AP_IP, AP_MASK, ip(10, 73, 0, 50), ip(255, 255, 255, 0)));
}

/** @brief A wider upstream /8 that contains the AP network overlaps. */
static void test_wider_upstream_contains_ap(void)
{
    TEST_ASSERT_TRUE(subnet_overlaps(AP_IP, AP_MASK, ip(10, 0, 0, 5), ip(255, 0, 0, 0)));
}

/** @brief A narrower upstream /25 inside the AP network overlaps. */
static void test_narrower_upstream_inside_ap(void)
{
    TEST_ASSERT_TRUE(subnet_overlaps(AP_IP, AP_MASK, ip(10, 73, 0, 130), ip(255, 255, 255, 128)));
}

/** @brief The neighbouring /24 does not overlap. */
static void test_adjacent_subnet(void)
{
    TEST_ASSERT_FALSE(subnet_overlaps(AP_IP, AP_MASK, ip(10, 73, 1, 5), ip(255, 255, 255, 0)));
}

/** @brief A zero upstream netmask skips the check instead of matching everything. */
static void test_zero_upstream_mask_skips(void)
{
    TEST_ASSERT_FALSE(subnet_overlaps(AP_IP, AP_MASK, ip(10, 10, 40, 157), 0));
}

/** @brief Zero netmasks on both sides skip the check. */
static void test_zero_both_masks_skips(void)
{
    TEST_ASSERT_FALSE(subnet_overlaps(AP_IP, 0, ip(10, 10, 40, 157), 0));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_disjoint_upstream);
    RUN_TEST(test_same_subnet);
    RUN_TEST(test_wider_upstream_contains_ap);
    RUN_TEST(test_narrower_upstream_inside_ap);
    RUN_TEST(test_adjacent_subnet);
    RUN_TEST(test_zero_upstream_mask_skips);
    RUN_TEST(test_zero_both_masks_skips);
    return UNITY_END();
}
