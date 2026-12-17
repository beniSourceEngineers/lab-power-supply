#include <gtest/gtest.h>

#include <cstring>

#include "ScopeBuffer.h"
#include "ScopeProbe.h"

namespace {

uint32_t bits(float v) {
    uint32_t u;
    std::memcpy(&u, &v, sizeof u);
    return u;
}

float number(uint32_t u) {
    float v;
    std::memcpy(&v, &u, sizeof v);
    return v;
}

uint16_t idOf(unsigned i) { return static_cast<uint16_t>(scopeRam[i].head >> 24); }

class ScopeProbeTest : public ::testing::Test {
protected:
    ScopeProbeTest() : cmd(), status() {
        SCOPE_probeManagerInit();
        SCOPE_probeSampleF32(1U, 0.0F); // the manager only knows running probes
        SCOPE_probeSampleF32(2U, 0.0F);
        cmd.enableMask = 0x1U;
        cmd.trigChannel = 1U;
        cmd.level = bits(1.0F);
        for (uint16_t& d : cmd.downsample) {
            d = 1U;
        }
        step();
    }

    uint16_t send(uint16_t command) {
        cmd.command = command;
        cmd.seq++;
        return step();
    }

    uint16_t step() {
        cmd.check = SCOPE_cmdCheck(&cmd);
        SCOPE_probeManagerStep(&cmd, &status);
        return status.state;
    }

    Scope_command cmd;
    Scope_status status;
};

TEST_F(ScopeProbeTest, ReportsRunningProbes) {
    EXPECT_EQ(0x3U, status.channelMask);
    SCOPE_probeSampleU32(16U, 0U);
    step();
    EXPECT_EQ(0x8003U, status.channelMask);
}

TEST_F(ScopeProbeTest, InvalidIdsAreIgnored) {
    SCOPE_probeSampleF32(0U, 0.0F);
    SCOPE_probeSampleU32(17U, 0U);
    step();
    EXPECT_EQ(0x3U, status.channelMask);
}

TEST_F(ScopeProbeTest, IdleRecordsNothing) {
    SCOPE_probeSampleF32(1U, 5.0F);
    EXPECT_EQ(SCOPE_STATE_IDLE, step());
    EXPECT_EQ(0U, scopeRam[0].head);
}

TEST_F(ScopeProbeTest, CommandRunsOncePerSeq) {
    EXPECT_EQ(SCOPE_STATE_ARMED, send(SCOPE_CMD_ARM));
    EXPECT_EQ(cmd.seq, status.ackSeq);
    cmd.command = SCOPE_CMD_DISARM; // same seq: not a new command
    EXPECT_EQ(SCOPE_STATE_ARMED, step());
}

TEST_F(ScopeProbeTest, DamagedCommandIsIgnored) {
    cmd.command = SCOPE_CMD_FORCE;
    cmd.seq++;
    cmd.check = SCOPE_cmdCheck(&cmd);
    cmd.downsample[3]++; // torn read: not everything is from the same write
    SCOPE_probeManagerStep(&cmd, &status);
    EXPECT_EQ(SCOPE_STATE_IDLE, status.state);
    EXPECT_NE(cmd.seq, status.ackSeq);
}

TEST_F(ScopeProbeTest, RestartOfCpu1DoesNotRepeatTheLastCommand) {
    EXPECT_EQ(SCOPE_STATE_TRIGGERED, send(SCOPE_CMD_FORCE));
    SCOPE_probeManagerInit();
    SCOPE_probeSampleU32(1U, 0U);
    EXPECT_EQ(SCOPE_STATE_IDLE, step());
    EXPECT_EQ(cmd.seq, status.ackSeq);
    EXPECT_EQ(SCOPE_STATE_TRIGGERED, send(SCOPE_CMD_FORCE));
}

TEST_F(ScopeProbeTest, RisingEdgeStoresTheTriggerSampleFirst) {
    send(SCOPE_CMD_ARM);
    SCOPE_probeSampleF32(1U, 0.5F);
    SCOPE_probeSampleF32(2U, 9.0F);
    EXPECT_EQ(SCOPE_STATE_ARMED, step());
    EXPECT_EQ(0U, scopeRam[0].head);

    SCOPE_probeSampleF32(1U, 1.5F);

    EXPECT_EQ(SCOPE_STATE_TRIGGERED, step());
    EXPECT_EQ(1U, idOf(0));
    EXPECT_EQ(1.5F, number(scopeRam[0].data));
}

TEST_F(ScopeProbeTest, FirstSampleAboveTheLevelIsNoEdge) {
    send(SCOPE_CMD_ARM);
    SCOPE_probeSampleF32(1U, 2.0F);
    SCOPE_probeSampleF32(1U, 2.0F);
    EXPECT_EQ(SCOPE_STATE_ARMED, step());
}

TEST_F(ScopeProbeTest, RisingIgnoresAFallingEdge) {
    send(SCOPE_CMD_ARM);
    SCOPE_probeSampleF32(1U, 2.0F);
    SCOPE_probeSampleF32(1U, 0.0F);
    EXPECT_EQ(SCOPE_STATE_ARMED, step());
}

TEST_F(ScopeProbeTest, FallingIgnoresARisingEdge) {
    cmd.edge = SCOPE_EDGE_FALLING;
    send(SCOPE_CMD_ARM);
    SCOPE_probeSampleF32(1U, 0.0F);
    SCOPE_probeSampleF32(1U, 2.0F);
    EXPECT_EQ(SCOPE_STATE_ARMED, step());
    SCOPE_probeSampleF32(1U, 0.5F);
    EXPECT_EQ(SCOPE_STATE_TRIGGERED, step());
    EXPECT_EQ(0.5F, number(scopeRam[0].data));
}

TEST_F(ScopeProbeTest, BothEdgesTrigger) {
    cmd.edge = SCOPE_EDGE_BOTH;
    send(SCOPE_CMD_ARM);
    SCOPE_probeSampleF32(1U, 0.0F);
    SCOPE_probeSampleF32(1U, 2.0F);
    EXPECT_EQ(SCOPE_STATE_TRIGGERED, step());

    send(SCOPE_CMD_ARM);
    SCOPE_probeSampleF32(1U, 2.0F);
    SCOPE_probeSampleF32(1U, 0.0F);
    EXPECT_EQ(SCOPE_STATE_TRIGGERED, step());
}

TEST_F(ScopeProbeTest, NegativeLevelComparesAsFloat) {
    cmd.level = bits(-2.0F);
    send(SCOPE_CMD_ARM);
    SCOPE_probeSampleF32(1U, -3.0F);
    SCOPE_probeSampleF32(1U, -1.0F);
    EXPECT_EQ(SCOPE_STATE_TRIGGERED, step());
}

TEST_F(ScopeProbeTest, IntegerChannelComparesAsInteger) {
    cmd.level = 100U;
    send(SCOPE_CMD_ARM);
    SCOPE_probeSampleU32(1U, 99U);
    SCOPE_probeSampleU32(1U, 100U);
    EXPECT_EQ(SCOPE_STATE_TRIGGERED, step());
    EXPECT_EQ(100U, scopeRam[0].data);
}

TEST_F(ScopeProbeTest, TriggerSeesSamplesThatDownsamplingWouldSkip) {
    cmd.downsample[0] = 10U;
    send(SCOPE_CMD_ARM);
    SCOPE_probeSampleF32(1U, 0.0F);
    SCOPE_probeSampleF32(1U, 0.0F);
    SCOPE_probeSampleF32(1U, 5.0F); // one sample long
    SCOPE_probeSampleF32(1U, 0.0F);
    EXPECT_EQ(SCOPE_STATE_TRIGGERED, step());
    EXPECT_EQ(5.0F, number(scopeRam[0].data));
}

TEST_F(ScopeProbeTest, DownsampledProbeCoversTheSameTimeWithFewerRecords) {
    cmd.enableMask = 0x3U;
    cmd.downsample[1] = 100U;
    send(SCOPE_CMD_FORCE);

    unsigned cycles = 0;
    while (step() == SCOPE_STATE_TRIGGERED) {
        SCOPE_probeSampleU32(1U, cycles);
        SCOPE_probeSampleU32(2U, cycles);
        ASSERT_LT(++cycles, 5000U);
    }

    unsigned count[3] = {};
    unsigned last[3] = {};
    for (unsigned i = 0; i < SCOPE_NUM_RECORDS; ++i) {
        ASSERT_TRUE(idOf(i) == 1U || idOf(i) == 2U);
        ++count[idOf(i)];
        last[idOf(i)] = scopeRam[i].data;
    }
    EXPECT_EQ(2027U, count[1]);
    EXPECT_EQ(21U, count[2]);
    EXPECT_EQ(2026U, last[1]);
    EXPECT_EQ(2000U, last[2]);       // the next one would be 2100
}

TEST_F(ScopeProbeTest, DownsampleZeroMeansOne) {
    cmd.downsample[0] = 0U;
    send(SCOPE_CMD_FORCE);
    SCOPE_probeSampleU32(1U, 10U);
    SCOPE_probeSampleU32(1U, 11U);
    EXPECT_EQ(10U, scopeRam[0].data);
    EXPECT_EQ(11U, scopeRam[1].data);
}

TEST_F(ScopeProbeTest, ForceWhileArmedTriggers) {
    send(SCOPE_CMD_ARM);
    EXPECT_EQ(SCOPE_STATE_TRIGGERED, send(SCOPE_CMD_FORCE));
    SCOPE_probeSampleF32(1U, 0.0F);
    EXPECT_EQ(1U, idOf(0));
}

TEST_F(ScopeProbeTest, ForceWhileTriggeredKeepsTheRecording) {
    send(SCOPE_CMD_FORCE);
    SCOPE_probeSampleU32(1U, 42U);
    EXPECT_EQ(SCOPE_STATE_TRIGGERED, send(SCOPE_CMD_FORCE));
    EXPECT_EQ(42U, scopeRam[0].data);
}

TEST_F(ScopeProbeTest, DisarmKeepsWhatIsStored) {
    send(SCOPE_CMD_FORCE);
    SCOPE_probeSampleU32(1U, 42U);
    EXPECT_EQ(SCOPE_STATE_IDLE, send(SCOPE_CMD_DISARM));
    SCOPE_probeSampleU32(1U, 43U);
    EXPECT_EQ(42U, scopeRam[0].data);
    EXPECT_EQ(0U, scopeRam[1].head);
}

TEST_F(ScopeProbeTest, ArmClearsTheLastRecording) {
    send(SCOPE_CMD_FORCE);
    SCOPE_probeSampleU32(1U, 42U);
    send(SCOPE_CMD_ARM);
    EXPECT_EQ(0U, scopeRam[0].head);
}

TEST_F(ScopeProbeTest, ChannelWithoutProbeCannotBlockTheRecording) {
    cmd.enableMask = 0x1U | SCOPE_CHANNEL_BIT(9U);
    send(SCOPE_CMD_FORCE);
    for (unsigned i = 0; i < SCOPE_NUM_RECORDS; ++i) {
        SCOPE_probeSampleU32(1U, i);
    }
    EXPECT_EQ(SCOPE_STATE_IDLE, step());
}

TEST_F(ScopeProbeTest, ArmWithoutAValidTriggerChannelStaysIdle) {
    cmd.trigChannel = 2U; // running, but not enabled
    EXPECT_EQ(SCOPE_STATE_IDLE, send(SCOPE_CMD_ARM));
    cmd.trigChannel = 0U;
    EXPECT_EQ(SCOPE_STATE_IDLE, send(SCOPE_CMD_ARM));
}

TEST_F(ScopeProbeTest, WithoutProbesNothingStarts) {
    SCOPE_probeManagerInit();       // no probe has run since
    cmd.enableMask = 0xFFFFU;
    step();
    EXPECT_EQ(SCOPE_STATE_IDLE, send(SCOPE_CMD_ARM));
    EXPECT_EQ(SCOPE_STATE_IDLE, send(SCOPE_CMD_FORCE));
    EXPECT_EQ(0U, status.channelMask);
    EXPECT_EQ(0U, scopeRam[0].head);
}

TEST_F(ScopeProbeTest, AllChannelsShareTheBufferAndAnotherProbeIsIgnored) {
    for (uint16_t id = 1U; id <= SCOPE_NUM_CHANNELS; ++id) {
        SCOPE_probeSampleU32(id, 0U);
    }
    cmd.enableMask = 0xFFFFU;
    send(SCOPE_CMD_FORCE);
    unsigned cycles = 0;
    while (step() == SCOPE_STATE_TRIGGERED) {
        for (uint16_t id = 1U; id <= SCOPE_NUM_CHANNELS + 1U; ++id) {
            SCOPE_probeSampleU32(id, cycles);
        }
        ASSERT_LT(++cycles, 1000U);
    }
    EXPECT_EQ(128U, cycles);
    for (unsigned i = 0; i < SCOPE_NUM_RECORDS; ++i) {
        ASSERT_EQ(i % SCOPE_NUM_CHANNELS + 1U, idOf(i));
    }
}

// The C code cannot tell two probes with the same ID apart. This is why
// check_scope_probes.m rejects them in the model.
TEST_F(ScopeProbeTest, ProbesWithTheSameIdAreMixedAndTriggerByMistake) {
    send(SCOPE_CMD_ARM);
    SCOPE_probeSampleF32(1U, 0.0F); // constant signal below the level
    SCOPE_probeSampleF32(1U, 5.0F); // constant signal above the level
    EXPECT_EQ(SCOPE_STATE_TRIGGERED, step());
    SCOPE_probeSampleF32(1U, 0.0F);
    EXPECT_EQ(5.0F, number(scopeRam[0].data));
    EXPECT_EQ(0.0F, number(scopeRam[1].data));
    EXPECT_EQ(idOf(0), idOf(1));
}

} // namespace
