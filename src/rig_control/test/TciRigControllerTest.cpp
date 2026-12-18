//=========================================================================
// Name:            TciRigControllerTest.cpp
// Purpose:         Unit tests for TciRigController (and the TciSession
//                  under it), against a fake TCI server on the loopback
//                  interface.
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

#include <algorithm>
#include <chrono>
#include <csignal>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <websocketpp/base64/base64.hpp>
#include <websocketpp/sha1/sha1.hpp>

#include "../tci/TciRigController.h"
#include "../tci/TciText.h"
#include "logging/ulog.h"
#include "../../test/UnitTestCommon.h"

using namespace std::chrono_literals;

namespace {

constexpr auto TIMEOUT = 5s;
constexpr int IO_TIMEOUT_MS = 5000;

// What an ExpertSDR-like server sends a client that's just connected.
const std::string INIT_STATE =
    "protocol:ExpertSDR3,2.1;device:SunSDR2DX;receive_only:false;trx_count:2;channels_count:2;"
    "vfo_limits:10000,30000000;if_limits:-48000,48000;"
    "modulations_list:AM,SAM,DSB,LSB,USB,CW,NFM,DIGL,DIGU,WFM,DRM;"
    "dds:0,14200000;if:0,0,36000;vfo:0,0,14236000;vfo:0,1,14240000;modulation:0,USB;trx:0,false;"
    "dds:1,7100000;vfo:1,0,7177000;modulation:1,LSB;trx:1,false;";

// A WebSocket server for one client at a time, speaking just enough of the
// protocol for TCI (unmasked text frames out, masked ones in).
class FakeTciServer
{
public:
    FakeTciServer()
        : listenFd_(socket(AF_INET, SOCK_STREAM, 0))
        , clientFd_(-1)
        , port_(0)
    {
        if (listenFd_ < 0) return;

        int one = 1;
        setsockopt(listenFd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

        struct sockaddr_in addr;
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        socklen_t len = sizeof(addr);
        if (bind(listenFd_, (struct sockaddr*)&addr, sizeof(addr)) != 0 ||
            listen(listenFd_, 4) != 0 ||
            getsockname(listenFd_, (struct sockaddr*)&addr, &len) != 0)
        {
            close(listenFd_);
            listenFd_ = -1;
            return;
        }
        port_ = ntohs(addr.sin_port);
    }

    ~FakeTciServer()
    {
        closeClient();
        if (listenFd_ >= 0) close(listenFd_);
    }

    FakeTciServer(FakeTciServer const&) = delete;
    FakeTciServer& operator=(FakeTciServer const&) = delete;

    bool valid() const { return listenFd_ >= 0; }
    int port() const { return port_; }

    // Accepts a client and completes its WebSocket handshake.
    bool acceptWebSocket()
    {
        closeClient();
        received_.clear();

        struct pollfd pfd = { listenFd_, POLLIN, 0 };
        if (poll(&pfd, 1, IO_TIMEOUT_MS) <= 0) return false;
        clientFd_ = accept(listenFd_, nullptr, nullptr);
        if (clientFd_ < 0) return false;

        std::string request;
        while (request.find("\r\n\r\n") == std::string::npos)
        {
            char c;
            if (!recvExact_(&c, 1) || request.size() > 8192) return false;
            request += c;
        }

        std::string key;
        std::istringstream lines(request);
        std::string line;
        while (std::getline(lines, line))
        {
            const std::string header = "sec-websocket-key:";
            std::string lower = line;
            for (auto& ch : lower) ch = (char)tolower(ch);
            if (lower.compare(0, header.size(), header) == 0)
            {
                key = line.substr(header.size());
                key.erase(0, key.find_first_not_of(" \t"));
                key.erase(key.find_last_not_of(" \t\r") + 1);
            }
        }
        if (key.empty()) return false;

        std::string acceptSrc = key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
        unsigned char hash[20];
        websocketpp::sha1::calc(acceptSrc.data(), acceptSrc.size(), hash);
        return sendAll_(
            "HTTP/1.1 101 Switching Protocols\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            "Sec-WebSocket-Accept: " + websocketpp::base64_encode(hash, sizeof(hash)) + "\r\n\r\n");
    }

    // Accepts a client, then sends it the initial state (and READY if asked).
    bool acceptAndInit(bool sendReady = true)
    {
        return acceptWebSocket() && sendText(INIT_STATE + (sendReady ? "ready;" : ""));
    }

    void closeClient()
    {
        if (clientFd_ >= 0)
        {
            close(clientFd_);
            clientFd_ = -1;
        }
    }

    bool sendText(std::string const& payload)
    {
        std::string frame;
        frame += (char)0x81;
        if (payload.size() < 126)
        {
            frame += (char)payload.size();
        }
        else
        {
            frame += (char)126;
            frame += (char)((payload.size() >> 8) & 0xFF);
            frame += (char)(payload.size() & 0xFF);
        }
        frame += payload;
        return sendAll_(frame);
    }

    // Waits for the client to send the given command (e.g. "trx:0,true;"),
    // case not mattering. Commands received before it are kept in skipped().
    bool expectCommand(std::string const& expected, int timeoutMs = IO_TIMEOUT_MS)
    {
        std::string want = lower_(expected);
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (true)
        {
            auto it = std::find(received_.begin(), received_.end(), want);
            if (it != received_.end())
            {
                received_.erase(received_.begin(), it + 1);
                return true;
            }

            auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
            std::string payload;
            if (remaining <= 0 || !recvText_(payload, (int)remaining))
            {
                std::cout << "[did not get \"" << expected << "\"; got";
                for (auto& cmd : received_) std::cout << " \"" << cmd << "\"";
                std::cout << "] ";
                return false;
            }
            splitInto_(payload);
        }
    }

    // Whether the client sends anything (other than a close frame) within
    // the given time.
    bool sendsNothingFor(int timeoutMs)
    {
        if (!received_.empty()) return false;
        std::string payload;
        if (recvText_(payload, timeoutMs))
        {
            std::cout << "[unexpected \"" << payload << "\"] ";
            return false;
        }
        return true;
    }

    // Whether the client closes the connection within the timeout.
    bool clientCloses()
    {
        std::string payload;
        while (recvText_(payload, IO_TIMEOUT_MS))
        {
            // skip
        }
        return lastReadWasClose_;
    }

private:
    int listenFd_;
    int clientFd_;
    int port_;
    std::vector<std::string> received_;
    bool lastReadWasClose_ = false;

    static std::string lower_(std::string str)
    {
        for (auto& ch : str) ch = (char)tolower(ch);
        return str;
    }

    void splitInto_(std::string const& payload)
    {
        size_t start = 0;
        size_t end = 0;
        while ((end = payload.find(';', start)) != std::string::npos)
        {
            received_.push_back(lower_(payload.substr(start, end - start + 1)));
            start = end + 1;
        }
    }

    bool sendAll_(std::string const& data)
    {
        size_t sent = 0;
        while (sent < data.size())
        {
            auto rv = ::send(clientFd_, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
            if (rv <= 0) return false;
            sent += rv;
        }
        return true;
    }

    bool recvExact_(void* buf, size_t len, int timeoutMs = IO_TIMEOUT_MS)
    {
        char* ptr = (char*)buf;
        while (len > 0)
        {
            struct pollfd pfd = { clientFd_, POLLIN, 0 };
            if (poll(&pfd, 1, timeoutMs) <= 0) return false;
            auto rv = recv(clientFd_, ptr, len, 0);
            if (rv <= 0) return false;
            ptr += rv;
            len -= rv;
        }
        return true;
    }

    // The next text frame from the client, unmasked. False on timeout, EOF
    // or a close frame (lastReadWasClose_ says which). A close frame is
    // answered, and the connection then closed, as a real server does.
    bool recvText_(std::string& payload, int timeoutMs)
    {
        lastReadWasClose_ = false;
        if (clientFd_ < 0)
        {
            // Already closed.
            lastReadWasClose_ = true;
            return false;
        }
        while (true)
        {
            unsigned char header[2];
            if (!recvExact_(header, 2, timeoutMs))
            {
                // EOF counts as the client going away too.
                char c;
                lastReadWasClose_ = recv(clientFd_, &c, 1, MSG_DONTWAIT) == 0;
                return false;
            }
            int opcode = header[0] & 0x0F;
            bool masked = (header[1] & 0x80) != 0;
            uint64_t length = header[1] & 0x7F;
            if (length == 126 || length == 127)
            {
                unsigned char ext[8];
                int extLen = (length == 126) ? 2 : 8;
                if (!recvExact_(ext, extLen, timeoutMs)) return false;
                length = 0;
                for (int i = 0; i < extLen; i++) length = (length << 8) | ext[i];
            }
            unsigned char mask[4] = { 0, 0, 0, 0 };
            if (masked && !recvExact_(mask, 4, timeoutMs)) return false;
            std::string data(length, '\0');
            if (length > 0 && !recvExact_(&data[0], length, timeoutMs)) return false;
            for (size_t i = 0; i < data.size(); i++) data[i] ^= mask[i % 4];

            if (opcode == 0x8)
            {
                std::string status = data.substr(0, 2);
                sendAll_(std::string(1, (char)0x88) + (char)status.size() + status);
                closeClient();
                lastReadWasClose_ = true;
                return false;
            }
            if (opcode == 0x1)
            {
                payload = data;
                return true;
            }
        }
    }
};

struct Events
{
    std::mutex mtx;
    std::condition_variable cv;
    int numConnects = 0;
    int numDisconnects = 0;
    std::vector<std::string> errors;
    std::vector<bool> pttChanges;
    std::vector<std::pair<uint64_t, IRigFrequencyController::Mode>> freqModes;

    void listenTo(TciRigController& controller)
    {
        controller.onRigConnected += [this](IRigController*) {
            record_([this]() { numConnects++; });
        };
        controller.onRigDisconnected += [this](IRigController*) {
            record_([this]() { numDisconnects++; });
        };
        controller.onRigError += [this](IRigController*, std::string const& err) {
            record_([&]() { errors.push_back(err); });
        };
        controller.onPttChange += [this](IRigPttController*, bool state) {
            record_([&]() { pttChanges.push_back(state); });
        };
        controller.onFreqModeChange += [this](IRigFrequencyController*, uint64_t freq, IRigFrequencyController::Mode mode) {
            record_([&]() { freqModes.emplace_back(freq, mode); });
        };
    }

    bool waitFor(std::function<bool()> const& condition, std::chrono::milliseconds timeout = TIMEOUT)
    {
        std::unique_lock<std::mutex> lk(mtx);
        return cv.wait_for(lk, timeout, condition);
    }

    bool connected() { return waitFor([this]() { return numConnects == 1; }); }
    bool disconnected() { return waitFor([this]() { return numDisconnects == 1; }); }

    bool reportedFreqMode(uint64_t freq, IRigFrequencyController::Mode mode)
    {
        if (!waitFor([&]() {
            return std::find(freqModes.begin(), freqModes.end(), std::make_pair(freq, mode)) != freqModes.end();
        }))
        {
            std::unique_lock<std::mutex> lk(mtx);
            std::cout << "[frequency/mode reports were";
            for (auto& fm : freqModes) std::cout << " " << fm.first << "/" << (int)fm.second;
            std::cout << "; expected " << freq << "/" << (int)mode << "] ";
            return false;
        }
        return true;
    }

    bool pttChangesAre(std::vector<bool> const& expected)
    {
        bool result = waitFor([&]() { return pttChanges.size() >= expected.size(); });
        std::unique_lock<std::mutex> lk(mtx);
        if (!result || pttChanges != expected)
        {
            std::cout << "[PTT changes were";
            for (bool state : pttChanges) std::cout << " " << state;
            std::cout << "; expected";
            for (bool state : expected) std::cout << " " << state;
            std::cout << "] ";
            return false;
        }
        return true;
    }

    bool reportedError()
    {
        return waitFor([this]() { return !errors.empty(); });
    }

    bool noErrors()
    {
        std::unique_lock<std::mutex> lk(mtx);
        if (!errors.empty())
        {
            std::cout << "[unexpected error: \"" << errors[0] << "\"] ";
            return false;
        }
        return true;
    }

private:
    void record_(std::function<void()> const& fn)
    {
        {
            std::unique_lock<std::mutex> lk(mtx);
            fn();
        }
        cv.notify_all();
    }
};

// A server and a controller connected (once connect() is called) to it.
struct Fixture
{
    FakeTciServer server;
    Events events;

    // Declared last so that it's destroyed (and its thread stopped) first.
    NeverReused<TciRigController> controllerStorage;
    TciRigController& controller;

    explicit Fixture(int trx = 0, bool restore = false, bool freqOnly = false)
        : controllerStorage("127.0.0.1", server.port(), trx, restore, freqOnly)
        , controller(*controllerStorage)
    {
        events.listenTo(controller);
    }

    // The server goes first, so that a controller still connected doesn't
    // wait for it to answer its close frame.
    ~Fixture()
    {
        server.closeClient();
    }

    // Connects, with the server sending its usual state.
    bool connect(bool sendReady = true)
    {
        controller.connect();
        return server.valid() && server.acceptAndInit(sendReady) && events.connected();
    }
};

//-------------------------------------------------------------------------
// Parsing
//-------------------------------------------------------------------------

bool parsesCommands()
{
    std::string buffer = " VFO:0,0,14236000;\r\nready;;modulation: 0 , USB ;trx:0,tr";
    auto cmds = TciSession::ParseCommands(buffer);

    bool ok = cmds.size() == 3 &&
        cmds[0].name == "vfo" && cmds[0].args == std::vector<std::string>({ "0", "0", "14236000" }) &&
        cmds[1].name == "ready" && cmds[1].args.empty() &&
        cmds[2].name == "modulation" && cmds[2].args == std::vector<std::string>({ "0", "USB" }) &&
        buffer == "trx:0,tr";
    if (!ok)
    {
        std::cout << "[" << cmds.size() << " command(s), left \"" << buffer << "\"] ";
        return false;
    }

    buffer += "ue;";
    cmds = TciSession::ParseCommands(buffer);
    return cmds.size() == 1 && cmds[0].name == "trx" &&
        cmds[0].args == std::vector<std::string>({ "0", "true" }) && buffer.empty();
}

bool readsAndWritesText()
{
    uint64_t value = 7;
    bool parsed = TciText::ParseUnsigned("14236000", value) && value == 14236000 &&
        TciText::ParseUnsigned("18446744073709551615", value) && value == UINT64_MAX;
    // Too big, signed, empty or not a whole number: left alone.
    bool refused = !TciText::ParseUnsigned("18446744073709551616", value) && !TciText::ParseUnsigned("-1", value) &&
        !TciText::ParseUnsigned("", value) && !TciText::ParseUnsigned("1.5", value) && value == UINT64_MAX;
    bool text = TciText::ToLower("DigU") == "digu" && TciText::Trim(" \t usb \r\n") == "usb" && TciText::Trim(" ").empty();
    bool formatted = TciText::FormatCommand("vfo", { "0", "0", "14236000" }) == "vfo:0,0,14236000;" &&
        TciText::FormatCommand("start", {}) == "start;";
    if (!(parsed && refused && text && formatted))
    {
        std::cout << "[parsed " << parsed << ", refused " << refused << ", text " << text << ", formatted " << formatted << "] ";
        return false;
    }
    return true;
}

bool mapsModes()
{
    using C = TciRigController;
    std::vector<std::string> all = { "am", "lsb", "usb", "nfm", "digl", "digu" };
    std::vector<std::string> noDigital = { "am", "lsb", "usb", "fm" };

    return C::ModeFromTciName("USB") == IRigFrequencyController::USB &&
        C::ModeFromTciName("digu") == IRigFrequencyController::DIGU &&
        C::ModeFromTciName("DIGL") == IRigFrequencyController::DIGL &&
        C::ModeFromTciName("lsb") == IRigFrequencyController::LSB &&
        C::ModeFromTciName("nfm") == IRigFrequencyController::FM &&
        C::ModeFromTciName("sam") == IRigFrequencyController::AM &&
        C::ModeFromTciName("cw") == IRigFrequencyController::UNKNOWN &&
        C::TciNameForMode(IRigFrequencyController::DIGU, all) == "digu" &&
        C::TciNameForMode(IRigFrequencyController::DIGU, noDigital) == "usb" &&
        C::TciNameForMode(IRigFrequencyController::DIGL, noDigital) == "lsb" &&
        C::TciNameForMode(IRigFrequencyController::FM, all) == "nfm" &&
        C::TciNameForMode(IRigFrequencyController::DIGFM, noDigital) == "fm" &&
        C::TciNameForMode(IRigFrequencyController::USB, {}) == "usb" &&
        C::TciNameForMode(IRigFrequencyController::UNKNOWN, all).empty();
}

//-------------------------------------------------------------------------
// Connecting
//-------------------------------------------------------------------------

bool connectsAndReportsState()
{
    Fixture f;
    return f.connect() &&
        f.controller.isConnected() &&
        f.events.reportedFreqMode(14236000, IRigFrequencyController::USB) &&
        f.events.noErrors();
}

bool controlsChosenTransceiver()
{
    Fixture f(1);
    if (!f.connect() || !f.events.reportedFreqMode(7177000, IRigFrequencyController::LSB)) return false;

    // The other transceiver's changes aren't ours.
    f.server.sendText("vfo:0,0,21200000;");
    f.server.sendText("vfo:1,1,7190000;"); // our VFO B
    f.server.sendText("vfo:1,0,7178000;");
    if (!f.events.reportedFreqMode(7178000, IRigFrequencyController::LSB)) return false;

    std::unique_lock<std::mutex> lk(f.events.mtx);
    for (auto& fm : f.events.freqModes)
    {
        if (fm.first == 21200000 || fm.first == 7190000) return false;
    }
    lk.unlock();

    f.controller.setFrequency(3700000);
    return f.server.expectCommand("vfo:1,0,3700000;");
}

bool connectsWithoutReady()
{
    // Servers that don't send READY are taken to be ready after a while.
    Fixture f;
    return f.connect(false) && f.events.reportedFreqMode(14236000, IRigFrequencyController::USB);
}

bool reportsErrorWhenNoServer()
{
    int port = 0;
    {
        // A port nothing's listening on any more.
        FakeTciServer gone;
        port = gone.port();
    }

    Events events;
    NeverReused<TciRigController> controller("127.0.0.1", port);
    events.listenTo(*controller);
    controller->connect();

    return events.reportedError() && !controller->isConnected() && events.numConnects == 0;
}

bool reportsErrorWhenServerSaysNothing()
{
    // TCP connects, but the WebSocket handshake never completes.
    FakeTciServer server;
    Events events;
    NeverReused<TciRigController> controller("127.0.0.1", server.port());
    events.listenTo(*controller);
    controller->connect();

    // Given up on after the handshake's timeout (5 seconds).
    return events.waitFor([&]() { return !events.errors.empty(); }, 10s) && events.numConnects == 0;
}

bool appliesRequestsMadeBeforeConnecting()
{
    Fixture f;
    f.controller.setFrequency(14336000);
    f.controller.setMode(IRigFrequencyController::DIGU);
    return f.connect() &&
        f.server.expectCommand("vfo:0,0,14336000;") &&
        f.server.expectCommand("modulation:0,digu;");
}

//-------------------------------------------------------------------------
// Frequency and mode
//-------------------------------------------------------------------------

bool setsFrequencyAndMode()
{
    Fixture f;
    if (!f.connect()) return false;

    f.controller.setFrequency(7177000);
    f.controller.setMode(IRigFrequencyController::LSB);
    if (!f.server.expectCommand("vfo:0,0,7177000;") || !f.server.expectCommand("modulation:0,lsb;")) return false;

    // The server says what it's done, and that's passed on.
    f.server.sendText("vfo:0,0,7177000;modulation:0,LSB;");
    return f.events.reportedFreqMode(7177000, IRigFrequencyController::LSB);
}

bool frequencyAlreadySetIsNotPending()
{
    Fixture f;
    if (!f.connect()) return false;

    // A frequency asked for is pending until the radio reports it...
    f.controller.setFrequency(7177000);
    if (!f.server.expectCommand("vfo:0,0,7177000;") || !f.controller.isFrequencyChangePending(14250000)) return false;
    f.server.sendText("vfo:0,0,7177000;");
    if (!f.events.reportedFreqMode(7177000, IRigFrequencyController::USB)) return false;
    if (f.controller.isFrequencyChangePending(7177000)) return false;

    // ...but there's nothing to wait for when the radio's on it already:
    // nothing's sent, and so nothing's reported. What the radio reports next
    // (tuned at the radio) isn't taken for the old frequency.
    f.controller.setFrequency(7177000);
    f.controller.setMode(IRigFrequencyController::LSB);
    if (!f.server.expectCommand("modulation:0,lsb;")) return false;
    return !f.controller.isFrequencyChangePending(14250000);
}

bool fallsBackToVoiceModeWithoutDataModes()
{
    Fixture f;
    f.controller.connect();
    if (!f.server.acceptWebSocket() ||
        !f.server.sendText("modulations_list:AM,LSB,USB,FM;vfo:0,0,14236000;modulation:0,LSB;ready;") ||
        !f.events.connected())
    {
        return false;
    }

    f.controller.setMode(IRigFrequencyController::DIGU);
    return f.server.expectCommand("modulation:0,usb;");
}

bool reportsChangesMadeAtTheRadio()
{
    Fixture f;
    if (!f.connect()) return false;

    f.server.sendText("vfo:0,0,14250000;");
    f.server.sendText("modulation:0,digu;");
    return f.events.reportedFreqMode(14250000, IRigFrequencyController::USB) &&
        f.events.reportedFreqMode(14250000, IRigFrequencyController::DIGU);
}

bool refreshesFrequencyAndMode()
{
    Fixture f;
    if (!f.connect()) return false;

    f.controller.requestCurrentFrequencyMode();
    return f.server.expectCommand("vfo:0,0;") && f.server.expectCommand("modulation:0;");
}

//-------------------------------------------------------------------------
// PTT
//-------------------------------------------------------------------------

bool keysAndUnkeysRadio()
{
    Fixture f;
    if (!f.connect()) return false;

    f.controller.ptt(true);
    if (!f.server.expectCommand("trx:0,true;") || !f.server.sendText("trx:0,true;")) return false;
    if (!f.events.pttChangesAre({ true })) return false;

    f.controller.ptt(false);
    if (!f.server.expectCommand("trx:0,false;") || !f.server.sendText("trx:0,false;")) return false;
    return f.events.pttChangesAre({ true, false }) && f.controller.getRigResponseTimeMicroseconds() > 0;
}

bool pttGoesAheadWithoutConfirmation()
{
    // A server that doesn't echo the change doesn't leave FreeDV waiting.
    Fixture f;
    if (!f.connect()) return false;

    f.controller.ptt(true);
    if (!f.server.expectCommand("trx:0,true;") || !f.events.pttChangesAre({ true })) return false;

    f.controller.ptt(false);
    return f.server.expectCommand("trx:0,false;") && f.events.pttChangesAre({ true, false });
}

bool waitsForPttOffBeforeKeyingAgain()
{
    // PTT on right after PTT off (VOX triggering again): AetherSDR answers
    // "still transmitting" while the radio unkeys and then drops the request,
    // so the on is held back until the server says the off is done.
    Fixture f;
    if (!f.connect()) return false;

    f.controller.ptt(true);
    if (!f.server.expectCommand("trx:0,true;") || !f.server.sendText("trx:0,true;")) return false;
    if (!f.events.pttChangesAre({ true })) return false;

    f.controller.ptt(false);
    f.controller.ptt(true);
    if (!f.server.expectCommand("trx:0,false;") || !f.server.sendsNothingFor(200)) return false;
    if (!f.server.sendText("trx:0,true;") || !f.server.sendsNothingFor(200)) return false;

    if (!f.server.sendText("trx:0,false;") || !f.server.expectCommand("trx:0,true;")) return false;
    if (!f.server.sendText("trx:0,true;")) return false;
    return f.events.pttChangesAre({ true, false, true });
}

bool keysAgainWhenOffNeverConfirmed()
{
    // The wait for the off to be done doesn't go on forever.
    Fixture f;
    if (!f.connect()) return false;

    f.controller.ptt(true);
    if (!f.server.expectCommand("trx:0,true;") || !f.server.sendText("trx:0,true;")) return false;
    if (!f.events.pttChangesAre({ true })) return false;

    f.controller.ptt(false);
    f.controller.ptt(true);
    if (!f.server.expectCommand("trx:0,false;") || !f.server.sendsNothingFor(500)) return false;
    return f.server.expectCommand("trx:0,true;", 1500);
}

bool rekeysAtOnceWithoutConfirmation()
{
    // A server that doesn't echo PTT changes isn't waited on for the off.
    Fixture f;
    if (!f.connect()) return false;

    f.controller.ptt(true);
    if (!f.server.expectCommand("trx:0,true;") || !f.events.pttChangesAre({ true })) return false;

    f.controller.ptt(false);
    f.controller.ptt(true);
    return f.server.expectCommand("trx:0,false;") && f.server.expectCommand("trx:0,true;", 300);
}

bool pttIgnoredWhenNotConnected()
{
    Fixture f;
    f.controller.ptt(true);
    if (!f.connect()) return false;
    return f.server.sendsNothingFor(500) && f.events.pttChangesAre({});
}

bool reportsRefusedPtt()
{
    // A TCI-X server says why it won't transmit.
    Fixture f;
    if (!f.connect()) return false;

    f.controller.ptt(true);
    if (!f.server.expectCommand("trx:0,true;")) return false;
    f.server.sendText("error:trx,busy;trx:0,false;");
    return f.events.reportedError() && f.events.pttChangesAre({});
}

bool waitsThroughOldPttState()
{
    // Some servers say PTT is still off before saying it's on (and the
    // other way round), which isn't an answer to the request.
    Fixture f;
    if (!f.connect()) return false;

    f.controller.ptt(true);
    if (!f.server.expectCommand("trx:0,true;") || !f.server.sendText("trx:0,false;")) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    if (!f.server.sendText("trx:0,true;") || !f.events.pttChangesAre({ true })) return false;

    f.controller.ptt(false);
    if (!f.server.expectCommand("trx:0,false;") || !f.server.sendText("trx:0,true;")) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    if (!f.server.sendText("trx:0,false;") || !f.events.pttChangesAre({ true, false })) return false;

    // Nothing's reported once the time it would have waited is up.
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    return f.events.noErrors() && f.events.pttChangesAre({ true, false });
}

bool reportsPttLeftOff()
{
    // A server that says PTT is still off, and nothing more, didn't key the
    // radio. That's reported soon, rather than taken as done.
    Fixture f;
    if (!f.connect()) return false;

    f.controller.ptt(true);
    if (!f.server.expectCommand("trx:0,true;") || !f.server.sendText("trx:0,false;")) return false;
    auto start = std::chrono::steady_clock::now();
    if (!f.events.reportedError()) return false;
    auto elapsed = std::chrono::steady_clock::now() - start;
    if (elapsed < std::chrono::milliseconds(500) || elapsed > std::chrono::milliseconds(2000))
    {
        std::cout << "[reported after " << std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count() << " ms] ";
        return false;
    }
    return f.events.pttChangesAre({});
}

bool keepsWaitingForPttLeftOn()
{
    // PTT left on when asked to turn it off isn't an error as such (the
    // radio may still be finishing), and the off is passed on once it comes.
    Fixture f;
    if (!f.connect()) return false;

    f.controller.ptt(true);
    if (!f.server.expectCommand("trx:0,true;") || !f.server.sendText("trx:0,true;")) return false;
    if (!f.events.pttChangesAre({ true })) return false;

    f.controller.ptt(false);
    if (!f.server.expectCommand("trx:0,false;") || !f.server.sendText("trx:0,true;")) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(2500));
    if (!f.events.noErrors() || !f.events.pttChangesAre({ true })) return false;

    return f.server.sendText("trx:0,false;") && f.events.pttChangesAre({ true, false });
}

//-------------------------------------------------------------------------
// Disconnecting
//-------------------------------------------------------------------------

bool disconnects()
{
    Fixture f;
    if (!f.connect()) return false;

    // (The controller only lets go once the server has answered its close
    // frame, so that's read first.)
    f.controller.disconnect();
    return f.server.clientCloses() && f.events.disconnected() && !f.controller.isConnected() && f.events.noErrors();
}

bool disconnectsWithoutCloseReply()
{
    Fixture f;
    if (!f.connect()) return false;

    // The server reads nothing, so never answers the close frame: the
    // controller gives up waiting for it.
    f.controller.disconnect();
    return f.events.disconnected() && !f.controller.isConnected() && f.events.noErrors();
}

bool unkeysAndRestoresOnDisconnect()
{
    Fixture f(0, true, false);
    if (!f.connect()) return false;

    f.controller.setFrequency(7177000);
    f.controller.setMode(IRigFrequencyController::LSB);
    f.controller.ptt(true);
    if (!f.server.expectCommand("trx:0,true;")) return false;

    f.controller.disconnect();
    return f.server.expectCommand("trx:0,false;") &&
        f.server.expectCommand("vfo:0,0,14236000;") &&
        f.server.expectCommand("modulation:0,usb;") &&
        f.server.clientCloses() &&
        f.events.disconnected();
}

bool reportsLostConnection()
{
    Fixture f;
    if (!f.connect()) return false;

    f.server.closeClient();
    return f.events.reportedError() && f.events.disconnected() && !f.controller.isConnected();
}

bool reconnectsAfterDisconnecting()
{
    Fixture f;
    if (!f.connect()) return false;

    f.controller.disconnect();
    if (!f.server.clientCloses() || !f.events.disconnected()) return false;

    f.controller.connect();
    return f.server.acceptAndInit() &&
        f.events.waitFor([&]() { return f.events.numConnects == 2; }) &&
        f.controller.isConnected();
}

bool destroysCleanlyWhileConnected()
{
    FakeTciServer server;
    {
        Events events;
        NeverReused<TciRigController> controller("127.0.0.1", server.port());
        events.listenTo(*controller);
        controller->connect();
        if (!server.acceptAndInit() || !events.connected()) return false;
        controller->ptt(true);
        if (!server.expectCommand("trx:0,true;")) return false;
    }

    // Unkeyed on the way out. (The server wasn't reading, so the controller
    // didn't wait for it to answer its close frame for long.)
    return server.expectCommand("trx:0,false;");
}

bool destroysCleanlyWhileConnecting()
{
    FakeTciServer server;
    NeverReused<TciRigController> controller("127.0.0.1", server.port());
    controller->connect();
    std::this_thread::sleep_for(100ms);
    return true;
}

//-------------------------------------------------------------------------
// Sharing a server
//-------------------------------------------------------------------------

bool sharesConnectionWithLaterClient()
{
    Fixture f;
    if (!f.connect()) return false;

    // The other transceiver's state changes before the second controller
    // comes along. (Seen to have been taken in once the change after it's
    // been passed on to the first.)
    f.server.sendText("vfo:1,0,7190000;modulation:1,DIGL;vfo:0,0,14250000;");
    if (!f.events.reportedFreqMode(14250000, IRigFrequencyController::USB)) return false;

    // The second is told the server's state without it being sent again.
    Events events1;
    NeverReused<TciRigController> second("127.0.0.1", f.server.port(), 1);
    events1.listenTo(*second);
    second->connect();
    if (!events1.connected() || !events1.reportedFreqMode(7190000, IRigFrequencyController::DIGL)) return false;

    // Both use the one connection.
    second->setFrequency(7150000);
    if (!f.server.expectCommand("vfo:1,0,7150000;")) return false;
    f.controller.setFrequency(14200000);
    if (!f.server.expectCommand("vfo:0,0,14200000;")) return false;

    // It stays up for as long as either needs it.
    f.controller.disconnect();
    if (!f.events.disconnected() || !f.server.sendsNothingFor(500)) return false;
    second->setFrequency(7160000);
    if (!f.server.expectCommand("vfo:1,0,7160000;")) return false;

    second->disconnect();
    return f.server.clientCloses() && events1.disconnected() && f.events.noErrors() && events1.noErrors();
}

bool sharesConnectionWhileConnecting()
{
    // Both ask before the server's answered: one connection is made.
    Fixture f;
    Events events1;
    NeverReused<TciRigController> second("127.0.0.1", f.server.port(), 1);
    events1.listenTo(*second);

    f.controller.connect();
    second->connect();
    return f.server.acceptAndInit() &&
        f.events.connected() && f.events.reportedFreqMode(14236000, IRigFrequencyController::USB) &&
        events1.connected() && events1.reportedFreqMode(7177000, IRigFrequencyController::LSB);
}

bool reportsLostConnectionToAll()
{
    Fixture f;
    if (!f.connect()) return false;

    Events events1;
    NeverReused<TciRigController> second("127.0.0.1", f.server.port(), 1);
    events1.listenTo(*second);
    second->connect();
    if (!events1.connected()) return false;

    f.server.closeClient();
    return f.events.reportedError() && f.events.disconnected() &&
        events1.reportedError() && events1.disconnected();
}

}

int main()
{
    ulog_set_quiet(true);

    // The fake server may close the connection while the client is still
    // writing to it: as in the app, that's a failed write rather than
    // SIGPIPE killing the process.
#if !defined(_WIN32)
    signal(SIGPIPE, SIG_IGN);
#endif // !defined(_WIN32)

    executeTestCase("parsesCommands", parsesCommands);
    executeTestCase("readsAndWritesText", readsAndWritesText);
    executeTestCase("mapsModes", mapsModes);
    executeTestCase("connectsAndReportsState", connectsAndReportsState);
    executeTestCase("controlsChosenTransceiver", controlsChosenTransceiver);
    executeTestCase("connectsWithoutReady", connectsWithoutReady);
    executeTestCase("reportsErrorWhenNoServer", reportsErrorWhenNoServer);
    executeTestCase("reportsErrorWhenServerSaysNothing", reportsErrorWhenServerSaysNothing);
    executeTestCase("appliesRequestsMadeBeforeConnecting", appliesRequestsMadeBeforeConnecting);
    executeTestCase("setsFrequencyAndMode", setsFrequencyAndMode);
    executeTestCase("frequencyAlreadySetIsNotPending", frequencyAlreadySetIsNotPending);
    executeTestCase("fallsBackToVoiceModeWithoutDataModes", fallsBackToVoiceModeWithoutDataModes);
    executeTestCase("reportsChangesMadeAtTheRadio", reportsChangesMadeAtTheRadio);
    executeTestCase("refreshesFrequencyAndMode", refreshesFrequencyAndMode);
    executeTestCase("keysAndUnkeysRadio", keysAndUnkeysRadio);
    executeTestCase("pttGoesAheadWithoutConfirmation", pttGoesAheadWithoutConfirmation);
    executeTestCase("waitsForPttOffBeforeKeyingAgain", waitsForPttOffBeforeKeyingAgain);
    executeTestCase("keysAgainWhenOffNeverConfirmed", keysAgainWhenOffNeverConfirmed);
    executeTestCase("rekeysAtOnceWithoutConfirmation", rekeysAtOnceWithoutConfirmation);
    executeTestCase("pttIgnoredWhenNotConnected", pttIgnoredWhenNotConnected);
    executeTestCase("reportsRefusedPtt", reportsRefusedPtt);
    executeTestCase("waitsThroughOldPttState", waitsThroughOldPttState);
    executeTestCase("reportsPttLeftOff", reportsPttLeftOff);
    executeTestCase("keepsWaitingForPttLeftOn", keepsWaitingForPttLeftOn);
    executeTestCase("disconnects", disconnects);
    executeTestCase("disconnectsWithoutCloseReply", disconnectsWithoutCloseReply);
    executeTestCase("unkeysAndRestoresOnDisconnect", unkeysAndRestoresOnDisconnect);
    executeTestCase("reportsLostConnection", reportsLostConnection);
    executeTestCase("reconnectsAfterDisconnecting", reconnectsAfterDisconnecting);
    executeTestCase("destroysCleanlyWhileConnected", destroysCleanlyWhileConnected);
    executeTestCase("destroysCleanlyWhileConnecting", destroysCleanlyWhileConnecting);
    executeTestCase("sharesConnectionWithLaterClient", sharesConnectionWithLaterClient);
    executeTestCase("sharesConnectionWhileConnecting", sharesConnectionWhileConnecting);
    executeTestCase("reportsLostConnectionToAll", reportsLostConnectionToAll);
    return testResult();
}
