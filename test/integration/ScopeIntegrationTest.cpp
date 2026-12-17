// Scope and probes together, connected like on the target: both buses are
// exchanged once per millisecond, two probes run at 10 kHz.
#include <gtest/gtest.h>

#include <map>
#include <vector>

#include "ScopeIpc.h"
#include "ScopePort.h"
#include "ScopeProbe.h"
#include "ScopeServer.h"

namespace {

class ScopeIntegrationTest : public ::testing::Test {
protected:
    ScopeIntegrationTest() : cmd(), status(), cycle(0U) {
        scopeHostTick = 0U;
        SCOPE_init();
        SCOPE_probeManagerInit();
        runMs(3U);
    }

    void runMs(unsigned ms) {
        for (unsigned i = 0; i < ms; ++i) {
            for (unsigned k = 0; k < 10U; ++k) {
                scopeHostTick += 78U; // 100 us
                SCOPE_probeSampleF32(1U, cycle < stepAt ? 0.0F : 5.0F);
                SCOPE_probeSampleU32(2U, cycle);
                ++cycle;
            }
            const Scope_command received = cmd; // one step old, as over IPC
            const Scope_status sent = status;
            SCOPE_probeManagerStep(&received, &status);
            SCOPE_step(&sent, &cmd);
        }
    }

    static uint32_t state() {
        uint32_t v = 0U;
        EXPECT_EQ(SCOPE_OK, SCOPE_readTriggerState(&v));
        return v;
    }

    static std::vector<uint32_t> download() {
        std::vector<uint32_t> words;
        for (uint32_t index = 0; index < SCOPE_NUM_SLICES; ++index) {
            EXPECT_EQ(SCOPE_OK, SCOPE_writeDataIndex(index));
            for (uint16_t i = 0; i < SCOPE_SLICE_WORDS; ++i) {
                uint32_t v = 0U;
                EXPECT_EQ(SCOPE_OK, SCOPE_readDataSlice(i, &v));
                words.push_back(v);
            }
        }
        return words;
    }

    Scope_command cmd;
    Scope_status status;
    uint32_t cycle;
    uint32_t stepAt = 1000U;
};

TEST_F(ScopeIntegrationTest, ArmTriggerRecordAndDownloadTwice) {
    for (uint32_t ch = 1U; ch <= 2U; ++ch) {
        ASSERT_EQ(SCOPE_OK, SCOPE_writeChannelSettings(1U, ch));
        ASSERT_EQ(SCOPE_OK, SCOPE_writeChannelSettings(2U, 1U));
        ASSERT_EQ(SCOPE_OK, SCOPE_writeChannelSettings(3U, ch)); // factors 1 and 2
    }
    ASSERT_EQ(SCOPE_OK, SCOPE_writeTriggerSettings(1U, 1U));
    ASSERT_EQ(SCOPE_OK, SCOPE_writeTriggerSettings(2U, 0x40200000U)); // 2.5
    ASSERT_EQ(SCOPE_OK, SCOPE_writeTrigger(SCOPE_CMD_ARM));
    runMs(50U);
    EXPECT_EQ(SCOPE_STATE_ARMED, state());

    runMs(60U);
    EXPECT_EQ(SCOPE_STATE_TRIGGERED, state());

    runMs(300U);
    ASSERT_EQ(SCOPE_STATE_IDLE, state());

    const std::vector<uint32_t> words = download();
    EXPECT_EQ(words, download());

    std::map<uint32_t, std::vector<uint32_t>> ticks;
    for (size_t i = 0; i < words.size(); i += 2U) {
        ticks[words[i] >> 24].push_back(words[i] & 0xFFFFFFU);
    }
    EXPECT_EQ(0x01U, words[0] >> 24);
    EXPECT_EQ(0x40A00000U, words[1]); // the 5.0 that triggered
    ASSERT_EQ(1365U, ticks[1].size());
    ASSERT_EQ(683U, ticks[2].size());
    EXPECT_EQ(1364U * 78U, ticks[1].back() - ticks[1].front());
    EXPECT_EQ(682U * 156U, ticks[2].back() - ticks[2].front());
    EXPECT_EQ(ticks[1].front(), ticks[2].front());
    EXPECT_EQ(ticks[1].back(), ticks[2].back());
}

} // namespace
