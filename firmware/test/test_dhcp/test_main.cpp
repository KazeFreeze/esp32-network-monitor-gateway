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
    return dhcp::isRequest(p.data(), p.size(), gateway);
}

static void counts_only_other_clients_discover_and_request() {
    TEST_ASSERT_TRUE(accepted(packet()));
    TEST_ASSERT_TRUE(accepted(packet(3)));
    TEST_ASSERT_FALSE(accepted(packet(2)));
    auto p = packet();
    TEST_ASSERT_FALSE(dhcp::isRequest(p.data(), p.size(), client));
    for (int i : {0, 1, 2, 236, 241, 242}) {
        p[i]++;
        TEST_ASSERT_FALSE(accepted(p));
        p[i]--;
    }
}

static void rejects_truncated_packets_even_after_message_type() {
    auto p = packet();
    for (size_t n = 0; n < p.size(); n++)
        TEST_ASSERT_FALSE(dhcp::isRequest(p.data(), n, gateway));
    p.back() = 12;
    p.insert(p.end(), {5, 'a', 255});
    TEST_ASSERT_FALSE(accepted(p));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(counts_only_other_clients_discover_and_request);
    RUN_TEST(rejects_truncated_packets_even_after_message_type);
    return UNITY_END();
}
