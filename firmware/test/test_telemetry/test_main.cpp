#include <unity.h>
#include "DhcpTelemetry.h"

void setUp() {}
void tearDown() {}

static void encodes_only_present_fields() {
    dhcp::Request r = {{2, 0, 0xab, 0, 0, 1}, 1, "", "", "", ""};
    char json[400];
    TEST_ASSERT_TRUE(dhcp::encode(r, json));
    TEST_ASSERT_EQUAL_STRING("{\"mac\":\"02:00:AB:00:00:01\",\"type\":\"discover\"}", json);
    r.type = 3;
    strcpy(r.hn, "test-node");
    strcpy(r.vc, "test-vendor");
    strcpy(r.prl, "0103ff");
    strcpy(r.rip, "10.0.0.17");
    TEST_ASSERT_TRUE(dhcp::encode(r, json));
    TEST_ASSERT_EQUAL_STRING("{\"mac\":\"02:00:AB:00:00:01\",\"type\":\"request\","
                             "\"hn\":\"test-node\",\"vc\":\"test-vendor\","
                             "\"prl\":\"0103ff\",\"rip\":\"10.0.0.17\"}", json);
}

static void escaped_payload_stays_below_400_bytes() {
    dhcp::Request r = {{2, 0, 0, 0, 0, 1}, 1, "", "", "", "192.168.123.123"};
    memset(r.hn, '"', 63);
    memset(r.vc, '\\', 48);
    memset(r.prl, 'a', 96);
    char json[400];
    TEST_ASSERT_TRUE(dhcp::encode(r, json));
    TEST_ASSERT_LESS_THAN(400, strlen(json));
    JsonDocument decoded;
    TEST_ASSERT_FALSE(deserializeJson(decoded, json));
    TEST_ASSERT_EQUAL_STRING(r.hn, decoded["hn"].as<const char*>());
    TEST_ASSERT_EQUAL_STRING(r.prl, decoded["prl"].as<const char*>());
    TEST_ASSERT_EQUAL_STRING(r.rip, decoded["rip"].as<const char*>());
    TEST_ASSERT_TRUE(strlen(decoded["vc"].as<const char*>()) >= 41);
}

static void suppresses_only_successful_unchanged_reports_across_wrap() {
    dhcp::Recent recent;
    uint8_t mac[] = {2, 0, 0, 0, 0, 1};
    uint32_t now = UINT32_MAX - 100;
    TEST_ASSERT_TRUE(recent.due(mac, "one", now));
    TEST_ASSERT_TRUE(recent.due(mac, "one", now + 1)); // failed send
    recent.record(mac, "one", now);
    TEST_ASSERT_FALSE(recent.due(mac, "one", now + 599999));
    TEST_ASSERT_TRUE(recent.due(mac, "one", now + 600000));
    TEST_ASSERT_TRUE(recent.due(mac, "two", now + 200));
    recent.record(mac, "two", now + 200);
    TEST_ASSERT_FALSE(recent.due(mac, "two", now + 201));
    TEST_ASSERT_TRUE(recent.due(mac, "one", now + 201));
}

static void replaces_oldest_of_eight() {
    dhcp::Recent recent;
    uint8_t mac[] = {2, 0, 0, 0, 0, 0};
    for (int i = 0; i < 9; i++) {
        mac[5] = i;
        recent.record(mac, "same", i);
    }
    mac[5] = 0;
    TEST_ASSERT_TRUE(recent.due(mac, "same", 9));
    for (int i = 1; i <= 8; i++) {
        mac[5] = i;
        TEST_ASSERT_FALSE(recent.due(mac, "same", 9));
    }
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(encodes_only_present_fields);
    RUN_TEST(escaped_payload_stays_below_400_bytes);
    RUN_TEST(suppresses_only_successful_unchanged_reports_across_wrap);
    RUN_TEST(replaces_oldest_of_eight);
    return UNITY_END();
}
