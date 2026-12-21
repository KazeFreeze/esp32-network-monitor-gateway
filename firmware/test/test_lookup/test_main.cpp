#include <unity.h>
#include "MdnsLookup.h"

void setUp() {}
void tearDown() {}

static const uint32_t local = 0xc0a80101;
static const uint32_t mask = 0xffffff00;

static void accepts_only_literal_private_subnet_hosts() {
    mdns::Lookup lookup;
    const char* bad[] = {"", "node.local", "192.168.1.", "192.168..1", "192.168.1.01",
                         "192.168.1.256", "192.168.1.1a", "192.168.1.-1", "192.168.2.1",
                         "192.168.1.0", "192.168.1.255", "192.168.1.31 ", " 192.168.1.31"};
    for (auto text : bad) {
        TEST_ASSERT_EQUAL_STRING("invalid_ip", lookup.start(JsonString(text), local, mask, 0));
    }
    TEST_ASSERT_EQUAL_STRING("invalid_ip", lookup.start(JsonString(), local, mask, 0));
    TEST_ASSERT_EQUAL_STRING("invalid_ip", lookup.start(JsonString("192.168.1.31\0x", 14), local, mask, 0));
    TEST_ASSERT_EQUAL_STRING("invalid_ip", lookup.start(JsonString("192.168.1.31"), local, 0, 0));
    TEST_ASSERT_EQUAL_STRING("invalid_ip", lookup.start(JsonString("192.168.1.31"), local, 0xffffffe0, 0));
    TEST_ASSERT_EQUAL_STRING("invalid_ip", lookup.start(JsonString("192.0.2.2"), 0xc0000201, mask, 0));
    TEST_ASSERT_EQUAL_STRING("invalid_ip", lookup.start(JsonString("172.32.1.2"), 0xac200101, mask, 0));
    TEST_ASSERT_NULL(lookup.start(JsonString("172.31.1.2"), 0xac1f0101, mask, 0));
    lookup.cancel();
    TEST_ASSERT_NULL(lookup.start(JsonString("10.1.2.255"), 0x0a010101, 0xffff0000, 0));
}

static void keeps_one_target_and_times_out_across_wrap() {
    mdns::Lookup lookup;
    uint32_t now = UINT32_MAX - 50;
    TEST_ASSERT_NULL(lookup.start(JsonString("192.168.1.31"), local, mask, now));
    TEST_ASSERT_TRUE(lookup.active());
    TEST_ASSERT_EQUAL_STRING("busy", lookup.start(JsonString("192.168.1.32"), local, mask, now + 1));
    TEST_ASSERT_EQUAL_STRING("192.168.1.31", lookup.ip());
    TEST_ASSERT_EQUAL_HEX32(0xc0a8011f, lookup.address());
    TEST_ASSERT_FALSE(lookup.expired(now + 1499));
    TEST_ASSERT_TRUE(lookup.expired(now + 1500));
    lookup.cancel();
    TEST_ASSERT_FALSE(lookup.active());
    TEST_ASSERT_NULL(lookup.start(JsonString("192.168.1.32"), local, mask, now + 1501));
}

static void encodes_answer_timeout_and_errors() {
    char json[400];
    JsonString ip("192.168.1.31");
    TEST_ASSERT_TRUE(mdns::reply(ip, "test-node.local", nullptr, json));
    TEST_ASSERT_EQUAL_STRING("{\"ip\":\"192.168.1.31\",\"host\":\"test-node.local\"}", json);
    TEST_ASSERT_TRUE(mdns::reply(ip, "", nullptr, json));
    TEST_ASSERT_EQUAL_STRING("{\"ip\":\"192.168.1.31\",\"host\":\"\"}", json);
    TEST_ASSERT_TRUE(mdns::reply(ip, "", "busy", json));
    TEST_ASSERT_EQUAL_STRING("{\"ip\":\"192.168.1.31\",\"host\":\"\",\"error\":\"busy\"}", json);
    TEST_ASSERT_TRUE(mdns::reply(JsonString("bad"), "", "invalid_ip", json));
    TEST_ASSERT_EQUAL_STRING("{\"ip\":\"bad\",\"host\":\"\",\"error\":\"invalid_ip\"}", json);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(accepts_only_literal_private_subnet_hosts);
    RUN_TEST(keeps_one_target_and_times_out_across_wrap);
    RUN_TEST(encodes_answer_timeout_and_errors);
    return UNITY_END();
}
