#include <atomic>
#include <cstdint>
#include <iostream>
#include <vector>

#include "../ResetAfterGapStep.h"
#include "AudioPipeline.h"
#include "EitherOrStep.h"
#include "MuteStep.h"
#include "StubSteps.h"
#include "../../test/UnitTestCommon.h"

namespace
{

constexpr int SAMPLE_RATE = 8000;
constexpr int BLOCK_SIZE = 160;

std::atomic<bool> g_selected(true);

bool check(const char* what, int actual, int expected)
{
    if (actual != expected)
    {
        std::cout << "[" << what << ": got " << actual << ", expected " << expected << "] ";
        return false;
    }
    return true;
}

// Laid out as TxRxThread does it: the wrapped step sits inside an
// EitherOrStep that can switch it out, and the count goes up once per run of
// the whole pipeline.
struct Rig
{
    StubStepStats stats;
    uint64_t runs = 0;
    std::unique_ptr<EitherOrStep> pipeline;

    Rig()
    {
        g_selected = true;
        auto selected = new AudioPipeline(SAMPLE_RATE, SAMPLE_RATE);
        selected->appendPipelineStep(new ResetAfterGapStep(new OffsetStep(SAMPLE_RATE, 0, &stats), &runs));
        auto other = new AudioPipeline(SAMPLE_RATE, SAMPLE_RATE);
        other->appendPipelineStep(new MuteStep(SAMPLE_RATE, SAMPLE_RATE));
        pipeline = std::make_unique<EitherOrStep>(
            +[]() FREEDV_NONBLOCKING { return g_selected.load(); }, selected, other);
    }

    void run(int times = 1)
    {
        std::vector<short> input(BLOCK_SIZE, 100);
        for (int i = 0; i < times; i++)
        {
            int nout = 0;
            runs++;
            pipeline->execute(input.data(), BLOCK_SIZE, &nout);
        }
    }
};

bool notResetWhileRunningEveryTime()
{
    Rig rig;
    rig.run(50);
    bool result = check("executes", rig.stats.numExecutes, 50);
    result &= check("resets", rig.stats.numResets, 0);
    return result;
}

bool resetOnceWhenSwitchedBackIn()
{
    Rig rig;
    rig.run(10);
    g_selected = false; // e.g. transmitting half duplex
    rig.run(7);
    if (!check("resets while switched out", rig.stats.numResets, 0)) return false;
    g_selected = true;
    rig.run(1);
    bool result = check("resets on the first run back", rig.stats.numResets, 1);
    rig.run(20);
    result &= check("resets after that", rig.stats.numResets, 1);
    result &= check("executes", rig.stats.numExecutes, 31);
    return result;
}

bool resetAgainForEachGap()
{
    Rig rig;
    for (int over = 0; over < 3; over++)
    {
        rig.run(5);
        g_selected = false;
        rig.run(1);
        g_selected = true;
    }
    rig.run(1);
    return check("resets", rig.stats.numResets, 3);
}

bool notResetBeforeItFirstRuns()
{
    // Switched out from the start (e.g. starting in analog mode): its first
    // run is not a resumption.
    Rig rig;
    g_selected = false;
    rig.run(4);
    g_selected = true;
    rig.run(1);
    return check("resets", rig.stats.numResets, 0);
}

bool resetIsPassedOn()
{
    Rig rig;
    rig.run(3);
    rig.pipeline->reset();
    return check("resets", rig.stats.numResets, 1);
}

bool ownsTheStep()
{
    StubStepStats stats;
    uint64_t runs = 0;
    {
        ResetAfterGapStep step(new OffsetStep(SAMPLE_RATE, 0, &stats), &runs);
    }
    return stats.destroyed;
}

}

int main()
{
    executeTestCase("notResetWhileRunningEveryTime", notResetWhileRunningEveryTime);
    executeTestCase("resetOnceWhenSwitchedBackIn", resetOnceWhenSwitchedBackIn);
    executeTestCase("resetAgainForEachGap", resetAgainForEachGap);
    executeTestCase("notResetBeforeItFirstRuns", notResetBeforeItFirstRuns);
    executeTestCase("resetIsPassedOn", resetIsPassedOn);
    executeTestCase("ownsTheStep", ownsTheStep);
    return testResult();
}
