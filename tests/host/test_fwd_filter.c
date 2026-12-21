/**
 * @file test_fwd_filter.c
 * @brief Host unit tests for the routed-inbound filter decision.
 *
 * The AP network is fixed at 10.73.0.0/24, as on the device, and the station
 * holds 192.168.1.50. Covers routed inbound packets to the AP subnet (a host,
 * the gateway and the broadcast address), a station with no address yet, NAPT
 * return traffic still addressed to the station, other upstream destinations,
 * traffic from the AP side and the neighbouring /24.
 */

#include <stdbool.h>
#include <stdint.h>

#include "fwd_filter.h"
#include "unity.h"

/**
 * @brief Build a host-order IPv4 address or netmask from its four octets.
 */
static uint32_t ip(uint8_t a, uint8_t b, uint8_t c, uint8_t d)
{
    return ((uint32_t)a << 24) | ((uint32_t)b << 16) | ((uint32_t)c << 8) | d;
}

#define AP_NET ip(10, 73, 0, 0)
#define AP_IP ip(10, 73, 0, 1)
#define AP_MASK ip(255, 255, 255, 0)
#define STA_IP ip(192, 168, 1, 50)

void setUp(void) {}

void tearDown(void) {}

/** @brief A routed packet from upstream to the scale is dropped. */
static void test_routed_to_scale_dropped(void)
{
    TEST_ASSERT_TRUE(fwd_filter_drop(ip(10, 73, 0, 42), STA_IP, AP_NET, AP_MASK));
}

/** @brief A routed packet from upstream to the AP gateway address is dropped. */
static void test_routed_to_ap_gateway_dropped(void)
{
    TEST_ASSERT_TRUE(fwd_filter_drop(AP_IP, STA_IP, AP_NET, AP_MASK));
}

/** @brief A routed packet from upstream to the AP broadcast address is dropped. */
static void test_routed_to_ap_broadcast_dropped(void)
{
    TEST_ASSERT_TRUE(fwd_filter_drop(ip(10, 73, 0, 255), STA_IP, AP_NET, AP_MASK));
}

/** @brief A station with no address yet still drops packets for the AP subnet. */
static void test_unaddressed_station_dropped(void)
{
    TEST_ASSERT_TRUE(fwd_filter_drop(ip(10, 73, 0, 42), 0, AP_NET, AP_MASK));
}

/** @brief NAPT return traffic, still addressed to the station, is allowed. */
static void test_napt_return_allowed(void)
{
    TEST_ASSERT_FALSE(fwd_filter_drop(STA_IP, STA_IP, AP_NET, AP_MASK));
}

/** @brief Upstream packets to other destinations are allowed. */
static void test_station_other_destinations_allowed(void)
{
    TEST_ASSERT_FALSE(fwd_filter_drop(ip(8, 8, 8, 8), STA_IP, AP_NET, AP_MASK));
    TEST_ASSERT_FALSE(fwd_filter_drop(ip(192, 168, 1, 1), STA_IP, AP_NET, AP_MASK));
}

/** @brief Packets arriving on the AP side are allowed wherever they go. */
static void test_from_ap_allowed(void)
{
    TEST_ASSERT_FALSE(fwd_filter_drop(ip(8, 8, 8, 8), AP_IP, AP_NET, AP_MASK));
    TEST_ASSERT_FALSE(fwd_filter_drop(ip(10, 73, 0, 42), AP_IP, AP_NET, AP_MASK));
}

/** @brief The neighbouring /24 is not the AP subnet, so it is allowed. */
static void test_adjacent_subnet_allowed(void)
{
    TEST_ASSERT_FALSE(fwd_filter_drop(ip(10, 73, 1, 5), STA_IP, AP_NET, AP_MASK));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_routed_to_scale_dropped);
    RUN_TEST(test_routed_to_ap_gateway_dropped);
    RUN_TEST(test_routed_to_ap_broadcast_dropped);
    RUN_TEST(test_unaddressed_station_dropped);
    RUN_TEST(test_napt_return_allowed);
    RUN_TEST(test_station_other_destinations_allowed);
    RUN_TEST(test_from_ap_allowed);
    RUN_TEST(test_adjacent_subnet_allowed);
    return UNITY_END();
}
