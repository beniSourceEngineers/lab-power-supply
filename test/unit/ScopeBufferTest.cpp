#include <gtest/gtest.h>

#include "scope_buffer.h"
#include "scope_port.h"

namespace {

uint16_t idOf(const volatile ScopeRecord& r) { return static_cast<uint16_t>(r.head >> 24); }

TEST(ScopeBufferTest, SizesMatchTheObject) {
    EXPECT_EQ(2048U, SCOPE_NUM_RECORDS);
    EXPECT_EQ(256U, SCOPE_NUM_SLICES);
    EXPECT_EQ(SCOPE_RAM_WORDS * 2U, sizeof(scopeRam)); // 16-bit words to bytes
}

TEST(ScopeBufferTest, RecordHoldsIdTimeStampAndData) {
    scope_buffer_start(SCOPE_CHANNEL_BIT(16U));
    scopeHostTick = 0xAB123456U; // only 24 bits fit, the ID must survive

    scope_buffer_put(16U, 0xDEADBEEFU);

    EXPECT_EQ(0x10123456U, scopeRam[0].head);
    EXPECT_EQ(0xDEADBEEFU, scopeRam[0].data);
}

TEST(ScopeBufferTest, StartClearsTheBuffer) {
    scope_buffer_start(SCOPE_CHANNEL_BIT(1U));
    while (scope_buffer_put(1U, 7U) == 0U) {
    }
    scope_buffer_start(SCOPE_CHANNEL_BIT(1U));
    for (unsigned i = 0; i < SCOPE_NUM_RECORDS; ++i) {
        ASSERT_EQ(0U, scopeRam[i].head);
        ASSERT_EQ(0U, scopeRam[i].data);
    }
}

TEST(ScopeBufferTest, OneChannelFillsTheWholeBufferAndNotMore) {
    scope_buffer_start(SCOPE_CHANNEL_BIT(3U));
    for (unsigned i = 1; i < SCOPE_NUM_RECORDS; ++i) {
        ASSERT_EQ(0U, scope_buffer_put(3U, i));
    }
    EXPECT_EQ(1U, scope_buffer_put(3U, SCOPE_NUM_RECORDS));
    EXPECT_EQ(1U, scope_buffer_put(3U, 9999U));

    EXPECT_EQ(1U, scopeRam[0].data);
    EXPECT_EQ(SCOPE_NUM_RECORDS, scopeRam[SCOPE_NUM_RECORDS - 1U].data);
}

TEST(ScopeBufferTest, AFullChannelDoesNotUseTheShareOfAnother) {
    scope_buffer_start(SCOPE_CHANNEL_BIT(1U) | SCOPE_CHANNEL_BIT(2U));
    for (unsigned i = 0; i < 3000U; ++i) {
        ASSERT_EQ(0U, scope_buffer_put(1U, i));
    }
    EXPECT_EQ(1U, idOf(scopeRam[1023]));
    EXPECT_EQ(0U, idOf(scopeRam[1024]));

    for (unsigned i = 0; i < 1023U; ++i) {
        ASSERT_EQ(0U, scope_buffer_put(2U, i));
    }
    EXPECT_EQ(1U, scope_buffer_put(2U, 0U));
    EXPECT_EQ(2U, idOf(scopeRam[2047]));
}

TEST(ScopeBufferTest, RestOfAnUnevenDivisionStaysEmpty) {
    scope_buffer_start(0x7U);
    uint16_t done = 0U;
    for (unsigned i = 0; i < 682U; ++i) {
        for (uint16_t id = 1U; id <= 3U; ++id) {
            done = scope_buffer_put(id, i);
        }
    }
    EXPECT_EQ(1U, done);
    EXPECT_EQ(3U, idOf(scopeRam[2045]));
    EXPECT_EQ(0U, idOf(scopeRam[2046]));
    EXPECT_EQ(0U, idOf(scopeRam[2047]));
}

TEST(ScopeBufferTest, DisabledChannelStoresNothing) {
    scope_buffer_start(SCOPE_CHANNEL_BIT(1U));
    scope_buffer_put(2U, 5U);
    EXPECT_EQ(0U, scopeRam[0].head);
}

} // namespace
