//=========================================================================
// Name:            TciProbeTest.cpp
// Purpose:         Unit tests for TciProbe, against a fake TCI server on
//                  the loopback interface.
//
// Authors:         SQ9FK
// License:
//
//  All rights reserved.
//
//  This program is free software; you can redistribute it and/or modify
//  it under the terms of the GNU General Public License version 2.1,
//  as published by the Free Software Foundation.  This program is
//  distributed in the hope that it will be useful, but WITHOUT ANY
//  WARRANTY; without even the implied warranty of MERCHANTABILITY or
//  FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public
//  License for more details.
//
//  You should have received a copy of the GNU General Public License
//  along with this program; if not, see <http://www.gnu.org/licenses/>.
//
//=========================================================================

#include <chrono>
#include <condition_variable>
#include <csignal>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "FakeTciServer.h"
#include "../tci/TciProbe.h"
#include "../tci/TciRigController.h"
#include "logging/ulog.h"
#include "../../test/UnitTestCommon.h"

using namespace std::chrono_literals;

namespace {

constexpr auto TIMEOUT = 10s;

// What a probe has reported. Shared with its handler, which can't be left
// referring to something that's gone.
struct Results
{
    std::mutex mtx;
    std::condition_variable cv;
    std::vector<TciProbe::Result> all;

    size_t count()
    {
        std::unique_lock<std::mutex> lk(mtx);
        return all.size();
    }

    // Waits for the first result.
    bool wait(TciProbe::Result& result)
    {
        std::unique_lock<std::mutex> lk(mtx);
        if (!cv.wait_for(lk, TIMEOUT, [this]() { return !all.empty(); }))
        {
            std::cout << "[no result] ";
            return false;
        }
        result = all.front();
        return true;
    }
};

std::shared_ptr<TciProbe> start(int port, std::shared_ptr<Results> const& results, std::chrono::milliseconds timeout = TIMEOUT)
{
    return TciProbe::Start("127.0.0.1", port, timeout, [results](TciProbe::Result const& result) {
        std::unique_lock<std::mutex> lk(results->mtx);
        results->all.push_back(result);
        results->cv.notify_all();
    });
}

bool check(TciProbe::Result const& result, bool connected, std::string const& device, int numTransceivers)
{
    if (result.error.empty() == connected && result.device == device && result.numTransceivers == numTransceivers)
    {
        return true;
    }
    std::cout << "[got error \"" << result.error << "\", device \"" << result.device << "\", "
        << result.numTransceivers << " transceiver(s)] ";
    return false;
}

bool reportsWhatTheServerIs()
{
    FakeTciServer server;
    auto results = std::make_shared<Results>();
    auto probe = start(server.port(), results);
    TciProbe::Result result;
    if (!server.acceptAndInit() || !results->wait(result) || !check(result, true, "SunSDR2DX", 2)) return false;

    // It only listens, and disconnects afterwards.
    return server.clientCloses() && results->count() == 1;
}

bool connectsToServerThatSaysLittle()
{
    // Neither its device nor how many transceivers it has, or not in a way
    // that can be read.
    for (std::string state : { "vfo:0,0,14236000;", "device:;trx_count:;", "device;trx_count:two;", "trx_count:99999999999999999999;" })
    {
        FakeTciServer server;
        auto results = std::make_shared<Results>();
        auto probe = start(server.port(), results);
        TciProbe::Result result;
        if (!server.acceptWebSocket() || !server.sendText(state + "ready;") ||
            !results->wait(result) || !check(result, true, "", 0))
        {
            std::cout << "[after \"" << state << "\"] ";
            return false;
        }
    }
    return true;
}

bool keepsWholeDeviceName()
{
    FakeTciServer server;
    auto results = std::make_shared<Results>();
    auto probe = start(server.port(), results);
    TciProbe::Result result;
    return server.acceptWebSocket() && server.sendText("DEVICE:Radio, Mk 2;TRX_COUNT:1;READY;") &&
        results->wait(result) && check(result, true, "Radio,Mk 2", 1);
}

bool reportsErrorWhenNoServer()
{
    // A port that was free a moment ago.
    int port = 0;
    {
        FakeTciServer server;
        port = server.port();
    }
    auto results = std::make_shared<Results>();
    auto probe = start(port, results);
    TciProbe::Result result;
    return results->wait(result) && check(result, false, "", 0);
}

bool givesUpAfterTimeout()
{
    // The connection's made, but nothing answers the handshake.
    FakeTciServer server;
    auto results = std::make_shared<Results>();
    auto begin = std::chrono::steady_clock::now();
    auto probe = start(server.port(), results, 500ms);
    TciProbe::Result result;
    if (!results->wait(result) || !check(result, false, "", 0)) return false;

    // Well before the session itself does (5 s).
    return std::chrono::steady_clock::now() - begin < 3s;
}

bool saysNothingOnceCancelled()
{
    FakeTciServer server;
    auto results = std::make_shared<Results>();
    auto probe = start(server.port(), results);
    if (!server.acceptWebSocket()) return false;
    std::this_thread::sleep_for(200ms); // for it to see the handshake answered
    probe->cancel();

    // It still lets go of the server.
    if (!server.clientCloses()) return false;
    std::this_thread::sleep_for(200ms);
    return results->count() == 0;
}

bool cancelAfterResultDoesNothing()
{
    FakeTciServer server;
    auto results = std::make_shared<Results>();
    auto probe = start(server.port(), results);
    TciProbe::Result result;
    if (!server.acceptAndInit() || !results->wait(result)) return false;
    probe->cancel();
    return server.clientCloses() && results->count() == 1;
}

bool usesConnectionAlreadyThere()
{
    FakeTciServer server;
    std::mutex mtx;
    std::condition_variable cv;
    bool connected = false;
    NeverReused<TciRigController> controller("127.0.0.1", server.port());
    controller->onRigConnected += [&](IRigController*) {
        std::unique_lock<std::mutex> lk(mtx);
        connected = true;
        cv.notify_all();
    };
    controller->connect();
    if (!server.acceptAndInit()) return false;
    {
        std::unique_lock<std::mutex> lk(mtx);
        if (!cv.wait_for(lk, TIMEOUT, [&]() { return connected; })) return false;
    }

    // The server isn't accepting connections: this one's all there is.
    auto results = std::make_shared<Results>();
    auto probe = start(server.port(), results, 2s);
    TciProbe::Result result;
    if (!results->wait(result) || !check(result, true, "SunSDR2DX", 2)) return false;

    // And it's kept, as the controller's still using it.
    if (!server.sendsNothingFor(500) || !controller->isConnected()) return false;
    controller->setFrequency(14200000);
    if (!server.expectCommand("vfo:0,0,14200000;")) return false;
    controller->disconnect();
    return server.clientCloses();
}

}

int main()
{
    ulog_set_quiet(true);

    // As in TciRigControllerTest: a server that's gone is a failed write.
    signal(SIGPIPE, SIG_IGN);

    executeTestCase("reportsWhatTheServerIs", reportsWhatTheServerIs);
    executeTestCase("connectsToServerThatSaysLittle", connectsToServerThatSaysLittle);
    executeTestCase("keepsWholeDeviceName", keepsWholeDeviceName);
    executeTestCase("reportsErrorWhenNoServer", reportsErrorWhenNoServer);
    executeTestCase("givesUpAfterTimeout", givesUpAfterTimeout);
    executeTestCase("saysNothingOnceCancelled", saysNothingOnceCancelled);
    executeTestCase("cancelAfterResultDoesNothing", cancelAfterResultDoesNothing);
    executeTestCase("usesConnectionAlreadyThere", usesConnectionAlreadyThere);

    // The probes' threads may still be letting go of the last servers.
    std::this_thread::sleep_for(2s);
    return testResult();
}
