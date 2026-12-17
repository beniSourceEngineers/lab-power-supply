#include <gtest/gtest.h>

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

    static uint32_t read(uint16_t obj, uint16_t sub = 0U) {
        uint32_t v = 0xFFFFFFFFU;
        EXPECT_EQ(SCOPE_OK, SCOPE_read(obj, sub, &v));
        return v;
    }

    static void enable(uint32_t channel) {
        ASSERT_EQ(SCOPE_OK, SCOPE_write(SCOPE_OBJ_CHANNEL_SETTINGS, 1U, channel));
        ASSERT_EQ(SCOPE_OK, SCOPE_write(SCOPE_OBJ_CHANNEL_SETTINGS, 2U, 1U));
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
    EXPECT_EQ(SCOPE_STATE_IDLE, read(SCOPE_OBJ_TRIGGER_STATE));
    EXPECT_EQ(SCOPE_ERR_NOT_ALLOWED, SCOPE_write(SCOPE_OBJ_DATA_INDEX, 0U, 0U));
}

TEST_F(ScopeServerTest, SettingsReachCpu1OnlyTogetherWithArm) {
    enable(1U);
    enable(2U);
    SCOPE_write(SCOPE_OBJ_CHANNEL_SETTINGS, 3U, 5U);
    SCOPE_write(SCOPE_OBJ_TRIGGER_SETTINGS, 1U, 2U);
    SCOPE_write(SCOPE_OBJ_TRIGGER_SETTINGS, 2U, 0x3F800000U);
    SCOPE_write(SCOPE_OBJ_TRIGGER_SETTINGS, 3U, SCOPE_EDGE_FALLING);
    const uint16_t seq = cmd.seq;
    step();
    EXPECT_EQ(seq, cmd.seq);
    EXPECT_EQ(0U, cmd.enableMask);

    EXPECT_EQ(SCOPE_OK, SCOPE_write(SCOPE_OBJ_TRIGGER, 0U, SCOPE_CMD_ARM));
    SCOPE_write(SCOPE_OBJ_TRIGGER_SETTINGS, 2U, 0U); // too late for this arm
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
    SCOPE_write(SCOPE_OBJ_TRIGGER_SETTINGS, 1U, 1U);
    SCOPE_write(SCOPE_OBJ_TRIGGER, 0U, SCOPE_CMD_ARM);
    EXPECT_EQ(SCOPE_STATE_ARMED, read(SCOPE_OBJ_TRIGGER_STATE));
    step(); // CPU1 still reports idle for the old seq
    EXPECT_EQ(SCOPE_STATE_ARMED, read(SCOPE_OBJ_TRIGGER_STATE));
    EXPECT_EQ(SCOPE_ERR_NOT_ALLOWED, SCOPE_write(SCOPE_OBJ_DATA_INDEX, 0U, 0U));

    acknowledge(SCOPE_STATE_IDLE); // already recorded
    EXPECT_EQ(SCOPE_STATE_IDLE, read(SCOPE_OBJ_TRIGGER_STATE));
}

TEST_F(ScopeServerTest, DisarmReportsIdleOnlyAfterCpu1HasStopped) {
    enable(1U);
    SCOPE_write(SCOPE_OBJ_TRIGGER, 0U, SCOPE_CMD_FORCE);
    acknowledge(SCOPE_STATE_TRIGGERED);
    SCOPE_write(SCOPE_OBJ_TRIGGER, 0U, SCOPE_CMD_DISARM);
    EXPECT_EQ(SCOPE_STATE_TRIGGERED, read(SCOPE_OBJ_TRIGGER_STATE));
    EXPECT_EQ(SCOPE_ERR_NOT_ALLOWED, SCOPE_write(SCOPE_OBJ_DATA_INDEX, 0U, 0U));
    acknowledge(SCOPE_STATE_IDLE);
    EXPECT_EQ(SCOPE_STATE_IDLE, read(SCOPE_OBJ_TRIGGER_STATE));
}

TEST_F(ScopeServerTest, FirstCommandIsNewAfterARestartOfCpu2) {
    SCOPE_init();
    status.ackSeq = 1U;
    step();
    enable(1U);
    SCOPE_write(SCOPE_OBJ_TRIGGER, 0U, SCOPE_CMD_FORCE);
    step();
    EXPECT_EQ(2U, cmd.seq);
}

TEST_F(ScopeServerTest, DamagedStatusIsIgnored) {
    status.check = SCOPE_statusCheck(&status);
    status.state = SCOPE_STATE_TRIGGERED;
    SCOPE_step(&status, &cmd);
    EXPECT_EQ(SCOPE_STATE_IDLE, read(SCOPE_OBJ_TRIGGER_STATE));
    EXPECT_EQ(SCOPE_cmdCheck(&cmd), cmd.check);
}

TEST_F(ScopeServerTest, RejectsArmAndForceWithoutChannels) {
    EXPECT_EQ(SCOPE_ERR_NOT_ALLOWED, SCOPE_write(SCOPE_OBJ_TRIGGER, 0U, SCOPE_CMD_FORCE));
    enable(1U);
    EXPECT_EQ(SCOPE_ERR_NOT_ALLOWED, SCOPE_write(SCOPE_OBJ_TRIGGER, 0U, SCOPE_CMD_ARM));
    SCOPE_write(SCOPE_OBJ_TRIGGER_SETTINGS, 1U, 2U); // not enabled
    EXPECT_EQ(SCOPE_ERR_NOT_ALLOWED, SCOPE_write(SCOPE_OBJ_TRIGGER, 0U, SCOPE_CMD_ARM));
}

TEST_F(ScopeServerTest, RejectsAChannelWithoutProbe) {
    SCOPE_write(SCOPE_OBJ_CHANNEL_SETTINGS, 1U, 3U);
    EXPECT_EQ(SCOPE_ERR_NOT_ALLOWED, SCOPE_write(SCOPE_OBJ_CHANNEL_SETTINGS, 2U, 1U));
    EXPECT_EQ(SCOPE_OK, SCOPE_write(SCOPE_OBJ_CHANNEL_SETTINGS, 2U, 0U));
}

TEST_F(ScopeServerTest, ChannelSettingsReadBackTheSelectedChannel) {
    enable(2U);
    SCOPE_write(SCOPE_OBJ_CHANNEL_SETTINGS, 3U, 7U);
    SCOPE_write(SCOPE_OBJ_CHANNEL_SETTINGS, 1U, 1U);
    EXPECT_EQ(1U, read(SCOPE_OBJ_CHANNEL_SETTINGS, 1U));
    EXPECT_EQ(0U, read(SCOPE_OBJ_CHANNEL_SETTINGS, 2U));
    EXPECT_EQ(1U, read(SCOPE_OBJ_CHANNEL_SETTINGS, 3U));
    SCOPE_write(SCOPE_OBJ_CHANNEL_SETTINGS, 1U, 2U);
    EXPECT_EQ(1U, read(SCOPE_OBJ_CHANNEL_SETTINGS, 2U));
    EXPECT_EQ(7U, read(SCOPE_OBJ_CHANNEL_SETTINGS, 3U));
}

TEST_F(ScopeServerTest, SliceIsACopyOfEightRecords) {
    for (unsigned i = 0; i < SCOPE_NUM_RECORDS; ++i) {
        scopeRam[i].head = 0x01000000U + i;
        scopeRam[i].data = 5000U + i;
    }
    for (unsigned pass = 0; pass < 2U; ++pass) { // can be read again
        for (unsigned index : {255U, 0U, 1U}) {
            ASSERT_EQ(SCOPE_OK, SCOPE_write(SCOPE_OBJ_DATA_INDEX, 0U, index));
            EXPECT_EQ(index, read(SCOPE_OBJ_DATA_INDEX));
            for (uint16_t r = 0; r < 8U; ++r) {
                EXPECT_EQ(0x01000000U + 8U * index + r, read(SCOPE_OBJ_DATA_SLICE, 2U * r));
                EXPECT_EQ(5000U + 8U * index + r, read(SCOPE_OBJ_DATA_SLICE, 2U * r + 1U));
            }
        }
    }
}

TEST_F(ScopeServerTest, RejectsValuesOutOfRange) {
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_write(SCOPE_OBJ_TRIGGER, 0U, 0U));
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_write(SCOPE_OBJ_TRIGGER, 0U, 4U));
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_write(SCOPE_OBJ_TRIGGER_SETTINGS, 1U, 0U));
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_write(SCOPE_OBJ_TRIGGER_SETTINGS, 1U, 17U));
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_write(SCOPE_OBJ_TRIGGER_SETTINGS, 3U, 3U));
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_write(SCOPE_OBJ_CHANNEL_SETTINGS, 1U, 17U));
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_write(SCOPE_OBJ_CHANNEL_SETTINGS, 2U, 2U));
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_write(SCOPE_OBJ_CHANNEL_SETTINGS, 3U, 0x10000U));
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_write(SCOPE_OBJ_DATA_INDEX, 0U, 256U));
    EXPECT_EQ(SCOPE_ERR_RANGE, SCOPE_write(SCOPE_OBJ_DATA_INDEX, 0U, 0x10000U));
}

TEST_F(ScopeServerTest, RejectsReadOnlyAndUnknownObjects) {
    uint32_t v;
    EXPECT_EQ(SCOPE_ERR_READ_ONLY, SCOPE_write(SCOPE_OBJ_TRIGGER_STATE, 0U, 1U));
    EXPECT_EQ(SCOPE_ERR_READ_ONLY, SCOPE_write(SCOPE_OBJ_DATA_SLICE, 15U, 1U));
    EXPECT_EQ(SCOPE_ERR_UNKNOWN, SCOPE_write(SCOPE_OBJ_DATA_SLICE, 16U, 1U));
    EXPECT_EQ(SCOPE_ERR_UNKNOWN, SCOPE_write(6U, 0U, 1U));
    EXPECT_EQ(SCOPE_ERR_UNKNOWN, SCOPE_write(SCOPE_OBJ_CHANNEL_SETTINGS, 4U, 1U));
    EXPECT_EQ(SCOPE_ERR_UNKNOWN, SCOPE_read(SCOPE_OBJ_DATA_SLICE, 16U, &v));
    EXPECT_EQ(SCOPE_ERR_UNKNOWN, SCOPE_read(SCOPE_OBJ_TRIGGER_SETTINGS, 0U, &v));
    EXPECT_EQ(SCOPE_ERR_UNKNOWN, SCOPE_read(6U, 0U, &v));
}

} // namespace
