/**
 * @file test_site_config.c
 * @brief Host unit tests for the pure-C site-config parser.
 *
 * Exercises mac_parse(), site_config_parse() and site_config_err_str()
 * against the edge cases each site_config key must accept or reject.
 */

#include <string.h>

#include "site_config.h"
#include "unity.h"

void setUp(void) {}

void tearDown(void) {}

/** @brief A raw config that parses: required keys set, optional keys absent. */
static site_config_raw_t valid_raw(void)
{
    site_config_raw_t raw = {
        .wifi_ssid = "HomeNet",
        .wifi_pass = "correcthorse",
        .bssid = NULL,
        .allow_macs = "aa:bb:cc:dd:ee:ff",
        .tx_power = "34",
        .ap_hidden = NULL,
    };
    return raw;
}

/** @brief A NUL-terminated string of @p n copies of @p c (n < sizeof buffer). */
static const char *repeat(char *buf, char c, size_t n)
{
    memset(buf, c, n);
    buf[n] = '\0';
    return buf;
}

static void test_mac_parse_colon_mixed_case(void)
{
    const uint8_t expected[6] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
    mac_addr_t mac;
    TEST_ASSERT_TRUE(mac_parse("AA:bb:CC:dd:EE:ff", &mac));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, mac.b, 6);
}

static void test_mac_parse_hyphen(void)
{
    const uint8_t expected[6] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xab};
    mac_addr_t mac;
    TEST_ASSERT_TRUE(mac_parse("01-23-45-67-89-ab", &mac));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, mac.b, 6);
}

static void test_mac_parse_rejects(void)
{
    mac_addr_t mac;
    TEST_ASSERT_FALSE(mac_parse("aa:bb:cc:dd:ee", &mac));
    TEST_ASSERT_FALSE(mac_parse("aa:bb:cc:dd:ee:ff:00", &mac));
    TEST_ASSERT_FALSE(mac_parse("aa:bb-cc:dd:ee:ff", &mac));
    TEST_ASSERT_FALSE(mac_parse("a:bb:cc:dd:ee:ff", &mac));
    TEST_ASSERT_FALSE(mac_parse("aa:bb:cc:dd:ee:fg", &mac));
    TEST_ASSERT_FALSE(mac_parse("aa:bb:cc:dd:ee:ff ", &mac));
    TEST_ASSERT_FALSE(mac_parse("", &mac));
    TEST_ASSERT_FALSE(mac_parse(NULL, &mac));
}

static void test_valid_minimal(void)
{
    const uint8_t expected[6] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
    site_config_raw_t raw = valid_raw();
    site_config_t cfg;
    TEST_ASSERT_EQUAL(SITE_CONFIG_OK, site_config_parse(&raw, &cfg));
    TEST_ASSERT_EQUAL_STRING("HomeNet", cfg.wifi_ssid);
    TEST_ASSERT_EQUAL_STRING("correcthorse", cfg.wifi_pass);
    TEST_ASSERT_FALSE(cfg.bssid_set);
    TEST_ASSERT_EQUAL_size_t(1, cfg.allow_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, cfg.allow[0].b, 6);
    TEST_ASSERT_EQUAL_INT8(34, cfg.tx_power);
    TEST_ASSERT_FALSE(cfg.ap_hidden);
}

static void test_valid_full(void)
{
    const uint8_t bssid[6] = {0x12, 0x22, 0x33, 0x44, 0x55, 0x66};
    const uint8_t allow0[6] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
    site_config_raw_t raw = valid_raw();
    site_config_t cfg;
    raw.bssid = "12:22:33:44:55:66";
    raw.allow_macs = "aa:bb:cc:dd:ee:ff, 12-22-33-44-55-66";
    raw.ap_hidden = "1";
    TEST_ASSERT_EQUAL(SITE_CONFIG_OK, site_config_parse(&raw, &cfg));
    TEST_ASSERT_TRUE(cfg.bssid_set);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bssid, cfg.bssid.b, 6);
    TEST_ASSERT_EQUAL_size_t(2, cfg.allow_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(allow0, cfg.allow[0].b, 6);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bssid, cfg.allow[1].b, 6);
    TEST_ASSERT_TRUE(cfg.ap_hidden);
}

static void test_ssid_edges(void)
{
    char buf[40];
    site_config_raw_t raw = valid_raw();
    site_config_t cfg;

    raw.wifi_ssid = repeat(buf, 'a', 32);
    TEST_ASSERT_EQUAL(SITE_CONFIG_OK, site_config_parse(&raw, &cfg));
    TEST_ASSERT_EQUAL_STRING(buf, cfg.wifi_ssid);

    raw.wifi_ssid = repeat(buf, 'a', 33);
    TEST_ASSERT_EQUAL(SITE_CONFIG_ERR_SSID, site_config_parse(&raw, &cfg));

    raw.wifi_ssid = "";
    TEST_ASSERT_EQUAL(SITE_CONFIG_ERR_SSID, site_config_parse(&raw, &cfg));

    raw.wifi_ssid = NULL;
    TEST_ASSERT_EQUAL(SITE_CONFIG_ERR_SSID, site_config_parse(&raw, &cfg));
}

static void test_pass_edges(void)
{
    char buf[70];
    site_config_raw_t raw = valid_raw();
    site_config_t cfg;

    raw.wifi_pass = repeat(buf, 'p', 7);
    TEST_ASSERT_EQUAL(SITE_CONFIG_ERR_PASS, site_config_parse(&raw, &cfg));

    raw.wifi_pass = repeat(buf, 'p', 8);
    TEST_ASSERT_EQUAL(SITE_CONFIG_OK, site_config_parse(&raw, &cfg));

    raw.wifi_pass = repeat(buf, 'p', 63);
    TEST_ASSERT_EQUAL(SITE_CONFIG_OK, site_config_parse(&raw, &cfg));
    TEST_ASSERT_EQUAL_STRING(buf, cfg.wifi_pass);

    raw.wifi_pass = repeat(buf, 'a', 64);
    buf[10] = 'F';
    buf[20] = '9';
    TEST_ASSERT_EQUAL(SITE_CONFIG_OK, site_config_parse(&raw, &cfg));
    TEST_ASSERT_EQUAL_STRING(buf, cfg.wifi_pass);

    raw.wifi_pass = repeat(buf, 'a', 64);
    buf[63] = 'g';
    TEST_ASSERT_EQUAL(SITE_CONFIG_ERR_PASS, site_config_parse(&raw, &cfg));

    raw.wifi_pass = repeat(buf, 'a', 65);
    TEST_ASSERT_EQUAL(SITE_CONFIG_ERR_PASS, site_config_parse(&raw, &cfg));

    raw.wifi_pass = "correct\thorse";
    TEST_ASSERT_EQUAL(SITE_CONFIG_ERR_PASS, site_config_parse(&raw, &cfg));

    raw.wifi_pass = NULL;
    TEST_ASSERT_EQUAL(SITE_CONFIG_ERR_PASS, site_config_parse(&raw, &cfg));

    raw.wifi_pass = "p,a\"s= s ";
    TEST_ASSERT_EQUAL(SITE_CONFIG_OK, site_config_parse(&raw, &cfg));
    TEST_ASSERT_EQUAL_STRING("p,a\"s= s ", cfg.wifi_pass);
}

static void test_bssid_invalid(void)
{
    site_config_raw_t raw = valid_raw();
    site_config_t cfg;

    raw.bssid = "zz:zz:zz:zz:zz:zz";
    TEST_ASSERT_EQUAL(SITE_CONFIG_ERR_BSSID, site_config_parse(&raw, &cfg));

    raw.bssid = "ff:ff:ff:ff:ff:ff";
    TEST_ASSERT_EQUAL(SITE_CONFIG_ERR_BSSID, site_config_parse(&raw, &cfg));

    raw.bssid = "00:00:00:00:00:00";
    TEST_ASSERT_EQUAL(SITE_CONFIG_ERR_BSSID, site_config_parse(&raw, &cfg));

    raw.bssid = "";
    TEST_ASSERT_EQUAL(SITE_CONFIG_OK, site_config_parse(&raw, &cfg));
    TEST_ASSERT_FALSE(cfg.bssid_set);
}

static void test_allow_macs_edges(void)
{
    site_config_raw_t raw = valid_raw();
    site_config_t cfg;

    raw.allow_macs = "aa:bb:cc:dd:ee:01,aa:bb:cc:dd:ee:02,aa:bb:cc:dd:ee:03,aa:bb:cc:dd:ee:04";
    TEST_ASSERT_EQUAL(SITE_CONFIG_OK, site_config_parse(&raw, &cfg));
    TEST_ASSERT_EQUAL_size_t(4, cfg.allow_count);
    TEST_ASSERT_EQUAL_HEX8(0x04, cfg.allow[3].b[5]);

    raw.allow_macs = "aa:bb:cc:dd:ee:01,aa:bb:cc:dd:ee:02,aa:bb:cc:dd:ee:03,aa:bb:cc:dd:ee:04,"
                     "aa:bb:cc:dd:ee:05";
    TEST_ASSERT_EQUAL(SITE_CONFIG_ERR_ALLOW_MACS, site_config_parse(&raw, &cfg));

    raw.allow_macs = "aa:bb:cc:dd:ee:ff,";
    TEST_ASSERT_EQUAL(SITE_CONFIG_ERR_ALLOW_MACS, site_config_parse(&raw, &cfg));

    raw.allow_macs = "aa:bb:cc:dd:ee:ff,,11:22:33:44:55:66";
    TEST_ASSERT_EQUAL(SITE_CONFIG_ERR_ALLOW_MACS, site_config_parse(&raw, &cfg));

    raw.allow_macs = "00:00:00:00:00:00";
    TEST_ASSERT_EQUAL(SITE_CONFIG_ERR_ALLOW_MACS, site_config_parse(&raw, &cfg));

    raw.allow_macs = "01:00:5e:00:00:01";
    TEST_ASSERT_EQUAL(SITE_CONFIG_ERR_ALLOW_MACS, site_config_parse(&raw, &cfg));

    raw.allow_macs = "aa:bb:cc:dd:ee:ff, ff:ff:ff:ff:ff:ff";
    TEST_ASSERT_EQUAL(SITE_CONFIG_ERR_ALLOW_MACS, site_config_parse(&raw, &cfg));

    raw.allow_macs = "02:00:00:00:00:01";
    TEST_ASSERT_EQUAL(SITE_CONFIG_OK, site_config_parse(&raw, &cfg));
    TEST_ASSERT_EQUAL_HEX8(0x02, cfg.allow[0].b[0]);

    raw.allow_macs = "";
    TEST_ASSERT_EQUAL(SITE_CONFIG_ERR_ALLOW_MACS, site_config_parse(&raw, &cfg));

    raw.allow_macs = NULL;
    TEST_ASSERT_EQUAL(SITE_CONFIG_ERR_ALLOW_MACS, site_config_parse(&raw, &cfg));
}

static void test_tx_power_edges(void)
{
    static const char *const rejected[] = {"7", "85", "-1", "34dBm", "034", "008", "", NULL};
    site_config_raw_t raw = valid_raw();
    site_config_t cfg;

    raw.tx_power = "8";
    TEST_ASSERT_EQUAL(SITE_CONFIG_OK, site_config_parse(&raw, &cfg));
    TEST_ASSERT_EQUAL_INT8(8, cfg.tx_power);

    raw.tx_power = "84";
    TEST_ASSERT_EQUAL(SITE_CONFIG_OK, site_config_parse(&raw, &cfg));
    TEST_ASSERT_EQUAL_INT8(84, cfg.tx_power);

    for (size_t i = 0; i < sizeof rejected / sizeof rejected[0]; i++) {
        raw.tx_power = rejected[i];
        TEST_ASSERT_EQUAL_MESSAGE(SITE_CONFIG_ERR_TX_POWER, site_config_parse(&raw, &cfg),
                                  rejected[i] ? rejected[i] : "NULL");
    }
}

static void test_ap_hidden_values(void)
{
    site_config_raw_t raw = valid_raw();
    site_config_t cfg;

    raw.ap_hidden = "0";
    TEST_ASSERT_EQUAL(SITE_CONFIG_OK, site_config_parse(&raw, &cfg));
    TEST_ASSERT_FALSE(cfg.ap_hidden);

    raw.ap_hidden = "1";
    TEST_ASSERT_EQUAL(SITE_CONFIG_OK, site_config_parse(&raw, &cfg));
    TEST_ASSERT_TRUE(cfg.ap_hidden);

    raw.ap_hidden = "yes";
    TEST_ASSERT_EQUAL(SITE_CONFIG_ERR_AP_HIDDEN, site_config_parse(&raw, &cfg));
}

static void test_err_str_names_field(void)
{
    static const struct {
        site_config_err_t err;
        const char *key;
    } cases[] = {
        {SITE_CONFIG_ERR_SSID, "wifi_ssid"},       {SITE_CONFIG_ERR_PASS, "wifi_pass"},
        {SITE_CONFIG_ERR_BSSID, "bssid"},          {SITE_CONFIG_ERR_ALLOW_MACS, "allow_macs"},
        {SITE_CONFIG_ERR_TX_POWER, "tx_power"},    {SITE_CONFIG_ERR_AP_HIDDEN, "ap_hidden"},
    };

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        const char *msg = site_config_err_str(cases[i].err);
        TEST_ASSERT_NOT_NULL(msg);
        TEST_ASSERT_NOT_NULL_MESSAGE(strstr(msg, cases[i].key), cases[i].key);
    }
    TEST_ASSERT_EQUAL_STRING("ok", site_config_err_str(SITE_CONFIG_OK));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_mac_parse_colon_mixed_case);
    RUN_TEST(test_mac_parse_hyphen);
    RUN_TEST(test_mac_parse_rejects);
    RUN_TEST(test_valid_minimal);
    RUN_TEST(test_valid_full);
    RUN_TEST(test_ssid_edges);
    RUN_TEST(test_pass_edges);
    RUN_TEST(test_bssid_invalid);
    RUN_TEST(test_allow_macs_edges);
    RUN_TEST(test_tx_power_edges);
    RUN_TEST(test_ap_hidden_values);
    RUN_TEST(test_err_str_names_field);
    return UNITY_END();
}
