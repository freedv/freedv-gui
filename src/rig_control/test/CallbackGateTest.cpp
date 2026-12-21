//=========================================================================
// Name:            CallbackGateTest.cpp
// Purpose:         Unit tests for CallbackGate: what a rig callback may
//                  still do once the window that registered it is going
//                  away.
//=========================================================================

#include <atomic>
#include <chrono>
#include <future>
#include <thread>

#include "../CallbackGate.h"
#include "../../test/UnitTestCommon.h"

namespace {

bool closedGateRunsNothing()
{
    CallbackGate gate;

    bool ranWhileOpen = false;
    gate.run([&]() { ranWhileOpen = true; });

    gate.close();

    bool ranAfterClose = false;
    gate.run([&]() { ranAfterClose = true; });

    return ranWhileOpen && !ranAfterClose;
}

// ~MainFrame and ~OptionsDlg close the gate and then expect to be free to
// go away: a handler already running on a rig thread has to be finished by
// the time close() returns, and one that hasn't started yet has to be
// turned away rather than left to touch what's gone.
bool closingWaitsForAHandlerInFlight()
{
    CallbackGate gate;

    std::promise<void> handlerEntered;
    auto entered = handlerEntered.get_future();
    std::promise<void> letHandlerLeave;

    std::thread handler([&]() {
        gate.run([&]() {
            handlerEntered.set_value();
            letHandlerLeave.get_future().wait();
        });
    });

    entered.wait();

    std::promise<void> gateClosed;
    auto closed = gateClosed.get_future();
    std::thread closer([&]() {
        gate.close();
        gateClosed.set_value();
    });

    bool closeWaitedForTheHandler =
        closed.wait_for(std::chrono::milliseconds(100)) == std::future_status::timeout;

    letHandlerLeave.set_value();
    handler.join();
    closer.join();

    bool laterHandlersTurnedAway = false;
    gate.run([&]() { laterHandlersTurnedAway = true; });

    return closeWaitedForTheHandler && !laterHandlersTurnedAway;
}

// Two controllers' threads can report at the same time; the gate is a
// shared lock while they do, so neither waits for the other.
bool handlersDoNotWaitForAnotherHandler()
{
    CallbackGate gate;

    std::promise<void> firstIn;
    auto firstEntered = firstIn.get_future();
    std::promise<void> letFirstLeave;

    std::thread first([&]() {
        gate.run([&]() {
            firstIn.set_value();
            letFirstLeave.get_future().wait();
        });
    });

    firstEntered.wait();

    std::atomic<bool> secondRan{false};
    std::thread second([&]() {
        gate.run([&]() { secondRan = true; });
    });
    second.join();

    letFirstLeave.set_value();
    first.join();

    return secondRan.load();
}

} // namespace

int main()
{
    executeTestCase("closedGateRunsNothing", closedGateRunsNothing);
    executeTestCase("closingWaitsForAHandlerInFlight", closingWaitsForAHandlerInFlight);
    executeTestCase("handlersDoNotWaitForAnotherHandler", handlersDoNotWaitForAnotherHandler);

    return testResult();
}
