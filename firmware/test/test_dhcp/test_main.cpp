#include <unity.h>
#include <vector>
#include "DhcpPacket.h"

void setUp() {}
void tearDown() {}

static const uint8_t client[] = {0x02, 0, 0, 0, 0, 1};
static const uint8_t gateway[] = {0x02, 0, 0, 0, 0, 2};

static std::vector<uint8_t> packet(uint8_t type = 1) {
    std::vector<uint8_t> p(236);
    p[0] = 1;
    p[1] = 1;
    p[2] = 6;
    memcpy(&p[28], client, 6);
    p.insert(p.end(), {99, 130, 83, 99, 0, 53, 1, type, 255});
    return p;
}

static bool accepted(const std::vector<uint8_t>& p) {
    dhcp::Request result;
    return dhcp::parse(p.data(), p.size(), gateway, result);
}

static void counts_only_other_clients_discover_and_request() {
    TEST_ASSERT_TRUE(accepted(packet()));
    TEST_ASSERT_TRUE(accepted(packet(3)));
    TEST_ASSERT_FALSE(accepted(packet(2)));
    auto p = packet();
    dhcp::Request result;
    TEST_ASSERT_FALSE(dhcp::parse(p.data(), p.size(), client, result));
    for (int i : {0, 1, 2, 236, 241, 242}) {
        p[i]++;
        TEST_ASSERT_FALSE(accepted(p));
        p[i]--;
    }
}

static void rejects_truncated_packets_even_after_message_type() {
    auto p = packet();
    dhcp::Request result;
    for (size_t n = 0; n < p.size(); n++)
        TEST_ASSERT_FALSE(dhcp::parse(p.data(), n, gateway, result));
    p.back() = 12;
    p.insert(p.end(), {5, 'a', 255});
    TEST_ASSERT_FALSE(accepted(p));
}


static void reads_options_and_ignores_padding_and_client_id() {
    auto p = packet(3);
    p.pop_back();
    p.insert(p.end(), {12, 5, 'x', 1, 'y', 127, 200, 0, 60, 2, 'v', '2',
                       55, 4, 255, 0, 1, 10, 50, 4, 192, 168, 1, 31,
                       61, 2, 0, 42, 255, 12, 255});
    dhcp::Request r;
    TEST_ASSERT_TRUE(dhcp::parse(p.data(), p.size(), gateway, r));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(client, r.mac, 6);
    TEST_ASSERT_EQUAL(3, r.type);
    TEST_ASSERT_EQUAL_STRING("xy", r.hn);
    TEST_ASSERT_EQUAL_STRING("v2", r.vc);
    TEST_ASSERT_EQUAL_STRING("ff00010a", r.prl);
    TEST_ASSERT_EQUAL_STRING("192.168.1.31", r.rip);

    p = packet();
    TEST_ASSERT_TRUE(dhcp::parse(p.data(), p.size(), gateway, r));
    TEST_ASSERT_EQUAL(1, r.type);
    TEST_ASSERT_FALSE(r.hn[0] || r.vc[0] || r.prl[0] || r.rip[0]);
}

static void bounds_long_options_without_losing_following_options() {
    auto p = packet();
    p.pop_back();
    for (int code : {12, 60, 55}) {
        p.push_back(code);
        p.push_back(255);
        p.insert(p.end(), 255, 'x');
    }
    p.insert(p.end(), {50, 4, 10, 0, 0, 3, 255});
    dhcp::Request r;
    TEST_ASSERT_TRUE(dhcp::parse(p.data(), p.size(), gateway, r));
    TEST_ASSERT_EQUAL(63, strlen(r.hn));
    TEST_ASSERT_EQUAL(48, strlen(r.vc));
    TEST_ASSERT_EQUAL(96, strlen(r.prl));
    TEST_ASSERT_EQUAL_STRING("10.0.0.3", r.rip);
}

static void parses_overloaded_fields_only_when_declared_and_bounded() {
    auto p = packet();
    const uint8_t file[] = {12, 2, 'a', 'b', 255};
    const uint8_t sname[] = {60, 1, 'v', 255};
    memcpy(&p[108], file, sizeof(file));
    memcpy(&p[44], sname, sizeof(sname));
    dhcp::Request r;
    TEST_ASSERT_TRUE(dhcp::parse(p.data(), p.size(), gateway, r));
    TEST_ASSERT_FALSE(r.hn[0] || r.vc[0]);
    p.pop_back();
    p.insert(p.end(), {52, 1, 3, 255});
    TEST_ASSERT_TRUE(dhcp::parse(p.data(), p.size(), gateway, r));
    TEST_ASSERT_EQUAL_STRING("ab", r.hn);
    TEST_ASSERT_EQUAL_STRING("v", r.vc);
    p[45] = 64;
    TEST_ASSERT_FALSE(accepted(p));
    p[45] = 1;
    p[109] = 128;
    TEST_ASSERT_FALSE(accepted(p));
}

static void rejects_ambiguous_or_malformed_options() {
    auto p = packet();
    p.pop_back();
    for (auto extra : {std::vector<uint8_t>{53, 1, 3, 255}, {50, 1, 0, 255},
                       {52, 1, 4, 255}, {55, 2, 1}}) {
        auto bad = p;
        bad.insert(bad.end(), extra.begin(), extra.end());
        TEST_ASSERT_FALSE(accepted(bad));
    }
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(counts_only_other_clients_discover_and_request);
    RUN_TEST(rejects_truncated_packets_even_after_message_type);
    RUN_TEST(reads_options_and_ignores_padding_and_client_id);
    RUN_TEST(bounds_long_options_without_losing_following_options);
    RUN_TEST(parses_overloaded_fields_only_when_declared_and_bounded);
    RUN_TEST(rejects_ambiguous_or_malformed_options);
    return UNITY_END();
}
