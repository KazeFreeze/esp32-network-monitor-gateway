#include <unity.h>
#include <vector>
#include "MdnsPacket.h"

void setUp() {}
void tearDown() {}

using Bytes = std::vector<uint8_t>;
static const uint32_t ip = 0xc0a8011f; // 192.168.1.31, host byte order

static Bytes question() {
    return {0,0, 0,0, 0,1, 0,0, 0,0, 0,0,
            2,'3','1', 1,'1', 3,'1','6','8', 3,'1','9','2',
            7,'i','n','-','a','d','d','r', 4,'a','r','p','a', 0,
            0,12, 0,1};
}

static Bytes answer() {
    Bytes p = question();
    p[2] = 0x84;
    p[7] = 1;
    p.insert(p.end(), {0xc0,12, 0,12, 0x80,1, 0,0,0,60, 0,12,
                       4,'n','o','d','e', 5,'l','o','c','a','l', 0});
    return p;
}

static void builds_reverse_ptr_in_question() {
    uint8_t out[64];
    auto q = question();
    TEST_ASSERT_EQUAL(q.size(), mdns::query(ip, out, sizeof(out)));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(q.data(), out, q.size());
    TEST_ASSERT_EQUAL(0, mdns::query(ip, out, q.size() - 1));
    TEST_ASSERT_EQUAL(46, mdns::query(0xffffffff, out, sizeof(out)));
}

static void accepts_compressed_owner_and_uncompressed_answer_without_question() {
    auto p = answer();
    char host[70];
    TEST_ASSERT_TRUE(mdns::answer(p.data(), p.size(), ip, host));
    TEST_ASSERT_EQUAL_STRING("node.local", host);
    p[5] = 0;
    p.erase(p.begin() + question().size() - 4, p.begin() + question().size() + 2);
    TEST_ASSERT_TRUE(mdns::answer(p.data(), p.size(), ip, host));
    TEST_ASSERT_EQUAL_STRING("node.local", host);
}

static void follows_compressed_target_after_unrelated_record() {
    auto p = answer();
    p[7] = 2;
    size_t start = question().size();
    p.insert(p.begin() + start, {5,'l','o','c','a','l',0, 0,1, 0,1, 0,0,0,30, 0,4, 10,0,0,2});
    p.resize(p.size() - 7);
    p[p.size() - 6] = 7;
    p.insert(p.end(), {0xc0, (uint8_t)start});
    char host[70];
    TEST_ASSERT_TRUE(mdns::answer(p.data(), p.size(), ip, host));
    TEST_ASSERT_EQUAL_STRING("node.local", host);
}

static void rejects_every_truncation_and_pointer_loops() {
    auto p = answer();
    char host[70];
    for (size_t n = 0; n < p.size(); n++)
        TEST_ASSERT_FALSE(mdns::answer(p.data(), n, ip, host));
    size_t start = question().size();
    for (size_t i : {start, start + 12}) {
        auto bad = p;
        bad[i] = 0xc0;
        bad[i+1] = i;
        TEST_ASSERT_FALSE(mdns::answer(bad.data(), bad.size(), ip, host));
        bad[i+1] = 255;
        TEST_ASSERT_FALSE(mdns::answer(bad.data(), bad.size(), ip, host));
    }
    p[7] = 2;  // truncated after a complete first answer
    TEST_ASSERT_FALSE(mdns::answer(p.data(), p.size(), ip, host));
}

static void rejects_wrong_owner_class_type_flags_lengths_or_suffix() {
    auto p = answer();
    char host[70];
    size_t start = question().size();
    TEST_ASSERT_FALSE(mdns::answer(p.data(), p.size(), ip + 1, host));
    for (size_t pos : {size_t(0), size_t(3), start + 3, start + 5, start + 11, start + 18}) {
        auto bad = p;
        bad[pos]++;
        TEST_ASSERT_FALSE(mdns::answer(bad.data(), bad.size(), ip, host));
    }
    p[2] = 0x86; // TC
    TEST_ASSERT_FALSE(mdns::answer(p.data(), p.size(), ip, host));
    p[2] = 0;
    TEST_ASSERT_FALSE(mdns::answer(p.data(), p.size(), ip, host));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(builds_reverse_ptr_in_question);
    RUN_TEST(accepts_compressed_owner_and_uncompressed_answer_without_question);
    RUN_TEST(follows_compressed_target_after_unrelated_record);
    RUN_TEST(rejects_every_truncation_and_pointer_loops);
    RUN_TEST(rejects_wrong_owner_class_type_flags_lengths_or_suffix);
    return UNITY_END();
}
