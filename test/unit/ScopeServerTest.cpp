#include <gtest/gtest.h>

#include <vector>

#include "ScopeBuffer.h"
#include "ScopeIpc.h"
#include "ScopeServer.h"

namespace {

class ScopeServerTest : public ::testing::Test {
protected:
    ScopeServerTest() : status(), cmd() {
        SCOPE_init();
        status.channelMask = 0x3U;
        status.state = SCOPE_STATE_IDLE;
        step();
    }

    void step() {
        status.check = SCOPE_statusCheck(&status);
        SCOPE_step(&status, &cmd);
    }

    static uint32_t read(uint16_t (*function)(uint32_t*)) {
        uint32_t v = 0xFFFFFFFFU;
        EXPECT_EQ(SCOPE_OK, function(&v));
        return v;
    }

    typedef std::vector<uint32_t> Settings;

    static Settings read(uint16_t (*function)(uint32_t*, uint32_t*, uint32_t*)) {
        Settings s(3U, 0xFFFFFFFFU);
        EXPECT_EQ(SCOPE_OK, function(&s[0], &s[1], &s[2]));
        return s;
    }

    static void enable(uint32_t channel, uint32_t downsample = 1U) {
        ASSERT_EQ(SCOPE_OK, SCOPE_writeChannelSettings(channel, 1U, downsample));
    }

    void acknowledge(uint16_t state) {
        step();
        status.ackSeq = cmd.seq;
        status.state = state;
        step();
    }

    Scope_status status;
    Scope_command cmd;
};

TEST_F(ScopeServerTest, ReportsIdleBeforeTheFirstStatus) {
    SCOPE_init();
    EXPECT_EQ(SCOPE_STATE_IDLE, read(SCOPE_readTriggerState));
    EXPECT_EQ(SCOPE_ERR_NOT_ALLOWED, SCOPE_writeDataIndex(0U));
}

TEST_F(ScopeServerTest, SettingsReachCpu1OnlyTogetherWithArm) {
    enable(1U);
    enable(2U, 5U);
    SCOPE_writeTriggerSettings(1U, 0x40000000U, SCOPE_EDGE_BOTH); // replaced by the next write
    SCOPE_writeTriggerSettings(2U, 0x3F800000U, SCOPE_EDGE_FALLING);
    const uint16_t seq = cmd.seq;
    step();
    EXPECT_EQ(seq, cmd.seq);
    EXPECT_EQ(0U, cmd.enableMask);

    EXPECT_EQ(SCOPE_OK, SCOPE_writeTrigger(SCOPE_CMD_ARM));
    SCOPE_writeTriggerSettings(1U, 0U, SCOPE_EDGE_RISING); // too late for this arm
    step();

    EXPECT_EQ(seq + 1U, cmd.seq);
    EXPECT_EQ(SCOPE_CMD_ARM, cmd.command);
    EXPECT_EQ(0x3U, cmd.enableMask);
    EXPECT_EQ(2U, cmd.trigChannel);
    EXPECT_EQ(0x3F800000U, cmd.level);
    EXPECT_EQ(SCOPE_EDGE_FALLING, cmd.edge);
    EXPECT_EQ(1U, cmd.downsample[0]);
    EXPECT_EQ(5U, cmd.downsample[1]);
}

TEST_F(ScopeServerTest, OldStateIsHiddenUntilArmIsAcknowledged) {
    enable(1U);
    SCOPE_writeTriggerSettings(1U, 0U, SCOPE_EDGE_RISING);
    SCOPE_writeTrigger(SCOPE_CMD_ARM);
    EXPECT_EQ(SCOPE_STATE_ARMED, read(SCOPE_readTriggerState));
    step(); // CPU1 still reports idle for the old seq
    EXPECT_EQ(SCOPE_STATE_ARMED, read(SCOPE_readTriggerState));
    EXPECT_EQ(SCOPE_ERR_NOT_ALLOWED, SCOPE_writeDataIndex(0U));

    acknowledge(SCOPE_STATE_IDLE); // already recorded
    EXPECT_EQ(SCOPE_STATE_IDLE, read(SCOPE_readTriggerState));
}

TEST_F(ScopeServerTest, DisarmReportsIdleOnlyAfterCpu1HasStopped) {
    enable(1U);
    SCOPE_writeTrigger(SCOPE_CMD_FORCE);
    acknowledge(SCOPE_STATE_TRIGGERED);
    SCOPE_writeTrigger(SCOPE_CMD_DISARM);
    EXPECT_EQ(SCOPE_STATE_TRIGGERED, read(SCOPE_readTriggerState));
    EXPECT_EQ(SCOPE_ERR_NOT_ALLOWED, SCOPE_writeDataIndex(0U));
    acknowledge(SCOPE_STATE_IDLE);
    EXPECT_EQ(SCOPE_STATE_IDLE, read(SCOPE_readTriggerState));
}

TEST_F(ScopeServerTest, FirstCommandIsNewAfterARestartOfCpu2) {
    SCOPE_init();
    status.ackSeq = 1U;
    step();
    enable(1U);
    SCOPE_writeTrigger(SCOPE_CMD_FORCE);
    step();
    EXPECT_EQ(2U, cmd.seq);
}

TEST_F(ScopeServerTest, DamagedStatusIsIgnored) {
    status.check = SCOPE_statusCheck(&status);
    status.state = SCOPE_STATE_TRIGGERED;
    SCOPE_step(&status, &cmd);
    EXPECT_EQ(SCOPE_STATE_IDLE, read(SCOPE_readTriggerState));
    EXPECT_EQ(SCOPE_cmdCheck(&cmd), cmd.check);
}

TEST_F(ScopeServerTest, RejectsArmAndForceWithoutChannels) {
    EXPECT_EQ(SCOPE_ERR_NOT_ALLOWED, SCOPE_writeTrigger(SCOPE_CMD_FORCE));
    enable(1U);
    EXPECT_EQ(SCOPE_ERR_NOT_ALLOWED, SCOPE_writeTrigger(SCOPE_CMD_ARM));
    SCOPE_writeTriggerSettings(2U, 0U, SCOPE_EDGE_RISING); // not enabled
    EXPECT_EQ(SCOPE_ERR_NOT_ALLOWED, SCOPE_writeTrigger(SCOPE_CMD_ARM));
}

TEST_F(ScopeServerTest, TriggerSettingsWrittenWhileArmedWaitForTheNextTrigger) {
    enable(1U);
    enable(2U);
    SCOPE_writeTriggerSettings(1U, 10U, SCOPE_EDGE_RISING);
    SCOPE_writeTrigger(SCOPE_CMD_ARM);
    acknowledge(SCOPE_STATE_ARMED);
    const uint16_t seq = cmd.seq;

    for (uint32_t level = 0U; level < 100U; ++level) {
        ASSERT_EQ(SCOPE_OK, SCOPE_writeTriggerSettings(2U, level, SCOPE_EDGE_BOTH));
        step();
    }
    EXPECT_EQ(seq, cmd.seq);
    EXPECT_EQ(1U, cmd.trigChannel);
    EXPECT_EQ(10U, cmd.level);
    EXPECT_EQ(SCOPE_EDGE_RISING, cmd.edge);
    EXPECT_EQ(SCOPE_STATE_ARMED, read(SCOPE_readTriggerState));

    EXPECT_EQ(SCOPE_OK, SCOPE_writeTrigger(SCOPE_CMD_ARM));
    step();
    EXPECT_EQ(2U, cmd.trigChannel);
    EXPECT_EQ(99U, cmd.level);
    EXPECT_EQ(SCOPE_EDGE_BOTH, cmd.edge);
}

TEST_F(ScopeServerTest, ReadsTheDefaultSettings) {
    EXPECT_EQ((Settings{0U, 0U, SCOPE_EDGE_RISING}), read(SCOPE_readTriggerSettings));
    EXPECT_EQ((Settings{1U, 0U, 1U}), read(SCOPE_readChannelSettings));
}

TEST_F(ScopeServerTest, RejectedTriggerSettingsChangeNothing) {
    ASSERT_EQ(SCOPE_OK, SCOPE_writeTriggerSettings(16U, 5U, SCOPE_EDGE_FALLING));
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_writeTriggerSettings(17U, 6U, SCOPE_EDGE_RISING));
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_writeTriggerSettings(1U, 6U, 3U));
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_writeTriggerSettings(0U, 6U, SCOPE_EDGE_RISING));
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_writeTriggerSettings(0x10001U, 6U, SCOPE_EDGE_RISING)); // not cut to 16 bit
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_writeTriggerSettings(1U, 6U, 0x10000U));
    EXPECT_EQ((Settings{16U, 5U, SCOPE_EDGE_FALLING}), read(SCOPE_readTriggerSettings));
}

TEST_F(ScopeServerTest, RejectsAChannelWithoutProbe) {
    EXPECT_EQ(SCOPE_ERR_NOT_ALLOWED, SCOPE_writeChannelSettings(3U, 1U, 1U));
    EXPECT_EQ(SCOPE_OK, SCOPE_writeChannelSettings(3U, 0U, 1U));
}

TEST_F(ScopeServerTest, RejectedChannelSettingsChangeNothing) {
    enable(2U, 7U);
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_writeChannelSettings(0U, 0U, 1U));
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_writeChannelSettings(17U, 0U, 1U));
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_writeChannelSettings(0x10002U, 0U, 1U)); // not cut to 16 bit
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_writeChannelSettings(2U, 2U, 1U));
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_writeChannelSettings(2U, 0U, 0x10000U));
    EXPECT_EQ(SCOPE_ERR_NOT_ALLOWED, SCOPE_writeChannelSettings(3U, 1U, 4U)); // no probe
    EXPECT_EQ((Settings{2U, 1U, 7U}), read(SCOPE_readChannelSettings));
}

TEST_F(ScopeServerTest, ChannelSettingsWrittenWhileArmedWaitForTheNextTrigger) {
    enable(1U, 3U);
    SCOPE_writeTriggerSettings(1U, 0U, SCOPE_EDGE_RISING);
    SCOPE_writeTrigger(SCOPE_CMD_ARM);
    acknowledge(SCOPE_STATE_ARMED);
    const uint16_t seq = cmd.seq;

    for (uint32_t factor = 1U; factor < 100U; ++factor) {
        enable(1U, factor);
        enable(2U, factor);
        step();
    }
    EXPECT_EQ(seq, cmd.seq);
    EXPECT_EQ(0x1U, cmd.enableMask);
    EXPECT_EQ(3U, cmd.downsample[0]);

    SCOPE_writeTrigger(SCOPE_CMD_FORCE);
    step();
    EXPECT_EQ(0x3U, cmd.enableMask);
    EXPECT_EQ(99U, cmd.downsample[0]);
    EXPECT_EQ(99U, cmd.downsample[1]);
}

TEST_F(ScopeServerTest, ChannelSettingsReadBackTheLastChannelWritten) {
    enable(2U, 7U);
    SCOPE_writeChannelSettings(1U, 0U, 1U);
    EXPECT_EQ((Settings{1U, 0U, 1U}), read(SCOPE_readChannelSettings));
    enable(2U, 7U);
    EXPECT_EQ((Settings{2U, 1U, 7U}), read(SCOPE_readChannelSettings));
}

TEST_F(ScopeServerTest, SliceIsACopyOfEightRecords) {
    for (unsigned i = 0; i < SCOPE_NUM_RECORDS; ++i) {
        scopeRam[i].head = 0x01000000U + i;
        scopeRam[i].data = 5000U + i;
    }
    for (unsigned pass = 0; pass < 2U; ++pass) { // can be read again
        for (unsigned index : {255U, 0U, 1U}) {
            ASSERT_EQ(SCOPE_OK, SCOPE_writeDataIndex(index));
            EXPECT_EQ(index, read(SCOPE_readDataIndex));
            uint32_t slice[SCOPE_SLICE_WORDS + 1U] = {0U};
            slice[SCOPE_SLICE_WORDS] = 0xFFFFFFFFU; // must not be written
            ASSERT_EQ(SCOPE_OK, SCOPE_readDataSlice(slice));
            for (unsigned r = 0; r < 8U; ++r) {
                EXPECT_EQ(0x01000000U + 8U * index + r, slice[2U * r]);
                EXPECT_EQ(5000U + 8U * index + r, slice[2U * r + 1U]);
            }
            EXPECT_EQ(0xFFFFFFFFU, slice[SCOPE_SLICE_WORDS]);
        }
    }
}

TEST_F(ScopeServerTest, RejectsValuesOutOfRange) {
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_writeTrigger(0U));
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_writeTrigger(4U));
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_writeDataIndex(256U));
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_writeDataIndex(0x10000U));
}

TEST_F(ScopeServerTest, NumberOfSlicesIsTheLimitOfTheDataIndex) {
    const uint32_t slices = read(SCOPE_readNumberOfSlices);
    EXPECT_EQ(SCOPE_NUM_SLICES, slices);
    EXPECT_EQ(SCOPE_OK, SCOPE_writeDataIndex(slices - 1U));
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_writeDataIndex(slices));
}

TEST_F(ScopeServerTest, RejectedDataIndexKeepsTheSlice) {
    scopeRam[0].head = 0x02000001U;
    ASSERT_EQ(SCOPE_OK, SCOPE_writeDataIndex(0U));
    scopeRam[0].head = 0x03000002U;
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_writeDataIndex(256U));
    uint32_t slice[SCOPE_SLICE_WORDS] = {0U};
    EXPECT_EQ(SCOPE_OK, SCOPE_readDataSlice(slice));
    EXPECT_EQ(0x02000001U, slice[0]);
}

} // namespace
