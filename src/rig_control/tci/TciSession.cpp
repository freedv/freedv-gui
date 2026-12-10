//=========================================================================
// Name:            TciSession.cpp
// Purpose:         A connection to a TCI server, shared by everything in
//                  FreeDV that uses that server.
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
#include <cctype>
#include <map>
#include <mutex>
#include <set>
#include <sstream>

#include "TciSession.h"
#include "TciWebSocket.h"
#include "logging/ulog.h"

// How long the server has to complete the WebSocket handshake once the TCP
// connection's made.
#define TCI_CONNECT_TIMEOUT_MS (5000)

// How long to wait for READY (sent once the server has told us its state)
// after the handshake. Servers that don't send it are taken to be ready then.
#define TCI_READY_TIMEOUT_MS (2000)

// Received text without a ';' in it is dropped beyond this.
#define TCI_MAX_PENDING_TEXT (64 * 1024)

namespace
{

std::string ToLower_(std::string str)
{
    std::transform(str.begin(), str.end(), str.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return str;
}

std::string Trim_(std::string const& str)
{
    auto begin = str.find_first_not_of(" \t\r\n");
    if (begin == std::string::npos)
    {
        return "";
    }
    auto end = str.find_last_not_of(" \t\r\n");
    return str.substr(begin, end - begin + 1);
}

// How many of a command's leading arguments say what it's about (which
// transceiver, which of its channels): a later command with the same ones
// replaces it in the server's state. Commands not listed are about the
// server as a whole.
size_t NumKeyArgs_(std::string const& name)
{
    static const std::set<std::string> perChannel = {
        "vfo", "if", "rx_channel_enable", "rx_balance",
    };
    static const std::set<std::string> perTrx = {
        "dds", "modulation", "trx", "tune", "drive", "tune_drive", "rx_enable", "split_enable",
        "rit_enable", "xit_enable", "rit_offset", "xit_offset", "rx_filter_band", "rx_mute",
        "sql_enable", "sql_level", "rx_volume", "lock",
    };

    if (perChannel.count(name) > 0) return 2;
    if (perTrx.count(name) > 0) return 1;
    return 0;
}

bool SameSubject_(TciSession::Command const& a, TciSession::Command const& b)
{
    if (a.name != b.name)
    {
        return false;
    }

    auto numKeyArgs = NumKeyArgs_(a.name);
    for (size_t index = 0; index < numKeyArgs; index++)
    {
        bool aHas = index < a.args.size();
        bool bHas = index < b.args.size();
        if (aHas != bHas || (aHas && a.args[index] != b.args[index]))
        {
            return false;
        }
    }
    return true;
}

std::mutex RegistryMutex_;
std::map<std::string, std::weak_ptr<TciSession>> Registry_;

std::string RegistryKey_(std::string const& host, int port)
{
    return host + ":" + std::to_string(port);
}

}

std::shared_ptr<TciSession> TciSession::Get(std::string const& host, int port)
{
    std::unique_lock<std::mutex> lk(RegistryMutex_);
    auto& entry = Registry_[RegistryKey_(host, port)];
    auto session = entry.lock();
    if (!session)
    {
        // (The constructor's private, so not std::make_shared.)
        session = std::shared_ptr<TciSession>(new TciSession(host, port));
        entry = session;
    }
    return session;
}

TciSession::TciSession(std::string host, int port)
    : ThreadedObject("TCI")
    , host_(std::move(host))
    , port_(port)
    , state_(State::Disconnected)
    , generation_(0)
    , wsOpen_(false)
    , audioFormatSet_(false)
    , connectTimer_(TCI_CONNECT_TIMEOUT_MS, [this](ThreadedTimer&) {
        auto generation = generation_.load();
        enqueue_([this, generation]() {
            if (generation == generation_.load()) onConnectTimeout_();
        });
    }, false)
{
    // empty
}

TciSession::~TciSession()
{
    {
        std::unique_lock<std::mutex> lk(RegistryMutex_);
        auto it = Registry_.find(RegistryKey_(host_, port_));
        if (it != Registry_.end() && it->second.expired())
        {
            Registry_.erase(it);
        }
    }

    // Every client should have detached by now; close in a synchronous
    // fashion before killing our thread.
    auto prom = std::make_shared<std::promise<void>>();
    auto fut = prom->get_future();
    enqueue_([this, prom]() {
        if (ws_ && wsOpen_)
        {
            ws_->close().wait();
        }
        dropConnection_();
        prom->set_value();
    });
    fut.wait();

    // The timer's callback queues work on this object, so it's stopped
    // before the queue is drained for the last time.
    connectTimer_.stop();
    waitForAllTasksComplete_();
}

void TciSession::attach(Client* client)
{
    enqueue_(std::bind(&TciSession::attachImpl_, this, client));
}

std::future<void> TciSession::detach(Client* client)
{
    auto prom = std::make_shared<std::promise<void>>();
    auto fut = prom->get_future();
    enqueue_([this, client, prom]() {
        detachImpl_(client);
        prom->set_value();
    });
    return fut;
}

void TciSession::sendText(std::string const& text)
{
    enqueue_([this, text]() {
        if (ws_ && state_ != State::Disconnected)
        {
            log_debug("TCI: sending %s", text.c_str());
            ws_->sendText(text);
        }
    });
}

void TciSession::sendBinary(std::string data)
{
    enqueue_([this, data = std::move(data)]() mutable {
        if (ws_ && state_ == State::Ready)
        {
            ws_->sendBinary(std::move(data));
        }
    });
}

bool TciSession::hasTxAudio(int trx)
{
    std::unique_lock<std::mutex> lk(txAudioMutex_);
    auto it = txAudioClients_.find(trx);
    return it != txAudioClients_.end() && it->second > 0;
}

std::vector<TciSession::Command> TciSession::ParseCommands(std::string& buffer)
{
    std::vector<Command> result;

    size_t start = 0;
    size_t end = 0;
    while ((end = buffer.find(';', start)) != std::string::npos)
    {
        std::string text = Trim_(buffer.substr(start, end - start));
        start = end + 1;
        if (text.empty())
        {
            continue;
        }

        Command cmd;
        auto colon = text.find(':');
        cmd.name = ToLower_(Trim_(text.substr(0, colon)));
        if (colon != std::string::npos)
        {
            std::stringstream args(text.substr(colon + 1));
            std::string arg;
            while (std::getline(args, arg, ','))
            {
                cmd.args.push_back(Trim_(arg));
            }
        }

        if (!cmd.name.empty())
        {
            result.push_back(std::move(cmd));
        }
    }

    buffer.erase(0, start);
    return result;
}

void TciSession::attachImpl_(Client* client)
{
    if (std::find(clients_.begin(), clients_.end(), client) != clients_.end())
    {
        return;
    }
    clients_.push_back(client);
    noteTxAudio_(client, 1);

    switch (state_)
    {
        case State::Disconnected:
            connectImpl_();
            break;
        case State::Connecting:
            // Told along with the others once the server's ready.
            break;
        case State::Ready:
            tellReady_(client);
            updateAudio_();
            break;
    }
}

void TciSession::detachImpl_(Client* client)
{
    auto it = std::find(clients_.begin(), clients_.end(), client);
    if (it == clients_.end())
    {
        return;
    }
    clients_.erase(it);
    noteTxAudio_(client, -1);

    if (clients_.empty() && state_ != State::Disconnected)
    {
        log_info("TCI: closing the connection to %s port %d", host_.c_str(), port_);
        if (ws_ && wsOpen_)
        {
            // Waits until anything queued before it has been sent.
            ws_->close().wait();
        }
        dropConnection_();
    }
    else
    {
        updateAudio_();
    }
}

void TciSession::connectImpl_()
{
    state_ = State::Connecting;
    auto generation = ++generation_;

    wsOpen_ = false;
    rxBuffer_.clear();
    stateCache_.clear();

    // The socket's events are handed over to this object's thread. Those of
    // a connection that's since been dropped are ignored.
    ws_ = std::make_unique<TciWebSocket>(
        [this, generation]() {
            enqueue_([this, generation]() {
                if (generation == generation_.load()) onWsOpen_();
            });
        },
        [this, generation]() {
            enqueue_([this, generation]() {
                if (generation == generation_.load()) onWsClose_();
            });
        },
        [this, generation](std::string const& text) {
            enqueue_([this, generation, text]() {
                if (generation == generation_.load()) onWsText_(text);
            });
        },
        [this, generation](std::string const& data) {
            enqueue_([this, generation, data]() {
                if (generation == generation_.load()) onWsBinary_(data);
            });
        });

    log_info("TCI: connecting to %s port %d", host_.c_str(), port_);
    if (!ws_->open(host_, port_))
    {
        std::stringstream ss;
        ss << "Could not connect to the TCI server at " << host_ << " port " << port_
           << ". Make sure the radio's software is running and its TCI server is enabled.";
        fail_(ss.str());
        return;
    }

    connectTimer_.setTimeout(TCI_CONNECT_TIMEOUT_MS);
    connectTimer_.start();
}

void TciSession::onWsOpen_()
{
    if (state_ != State::Connecting)
    {
        return;
    }

    log_info("TCI: WebSocket open, waiting for the server's state");
    wsOpen_ = true;
    connectTimer_.stop();
    connectTimer_.setTimeout(TCI_READY_TIMEOUT_MS);
    connectTimer_.start();
}

void TciSession::onWsClose_()
{
    if (state_ == State::Connecting)
    {
        std::stringstream ss;
        ss << "The TCI server at " << host_ << " port " << port_
           << " closed the connection. Make sure the host and port are those of a TCI server.";
        fail_(ss.str());
    }
    else if (state_ == State::Ready)
    {
        log_warn("TCI: connection to %s port %d lost", host_.c_str(), port_);
        fail_("The connection to the TCI server was lost.");
    }
}

void TciSession::onWsText_(std::string const& text)
{
    rxBuffer_ += text;
    for (auto& cmd : ParseCommands(rxBuffer_))
    {
        if (cmd.name == "ready")
        {
            if (state_ == State::Connecting)
            {
                onReady_();
            }
            continue;
        }

        cacheCommand_(cmd);

        if (cmd.name == "protocol" || cmd.name == "device")
        {
            std::string args;
            for (auto& arg : cmd.args)
            {
                if (!args.empty()) args += ',';
                args += arg;
            }
            log_info("TCI: %s %s", cmd.name.c_str(), args.c_str());
        }

        if (state_ == State::Ready)
        {
            // Copied, as a client may be detached by its handler.
            auto clients = clients_;
            for (auto* client : clients)
            {
                client->onTciCommand(cmd);
            }
        }
    }

    if (rxBuffer_.size() > TCI_MAX_PENDING_TEXT)
    {
        log_warn("TCI: dropping %d bytes received without a ';'", (int)rxBuffer_.size());
        rxBuffer_.clear();
    }
}

void TciSession::onWsBinary_(std::string const& data)
{
    if (state_ != State::Ready)
    {
        return;
    }

    auto clients = clients_;
    for (auto* client : clients)
    {
        client->onTciBinary(data);
    }
}

void TciSession::onConnectTimeout_()
{
    if (state_ != State::Connecting)
    {
        return;
    }

    if (wsOpen_)
    {
        log_warn("TCI: no READY from the server, carrying on without it");
        onReady_();
    }
    else
    {
        std::stringstream ss;
        ss << "The TCI server at " << host_ << " port " << port_
           << " did not answer. Make sure the host and port are those of a TCI server.";
        fail_(ss.str());
    }
}

void TciSession::onReady_()
{
    connectTimer_.stop();
    state_ = State::Ready;
    log_info("TCI: connected to %s port %d", host_.c_str(), port_);

    auto clients = clients_;
    for (auto* client : clients)
    {
        tellReady_(client);
    }
    updateAudio_();
}

void TciSession::tellReady_(Client* client)
{
    for (auto& cmd : stateCache_)
    {
        client->onTciCommand(cmd);
    }
    client->onTciReady();
}

void TciSession::cacheCommand_(Command const& cmd)
{
    if (cmd.name == "error")
    {
        return;
    }

    auto it = std::find_if(stateCache_.begin(), stateCache_.end(), [&](Command const& cached) {
        return SameSubject_(cached, cmd);
    });
    if (it != stateCache_.end())
    {
        *it = cmd;
    }
    else if (state_ == State::Connecting || NumKeyArgs_(cmd.name) > 0)
    {
        // Everything the server says before it's ready is its state; after
        // that, new state only comes about for things it has several of.
        stateCache_.push_back(cmd);
    }
}

void TciSession::updateAudio_()
{
    if (state_ != State::Ready)
    {
        return;
    }

    std::set<int> wanted;
    for (auto* client : clients_)
    {
        if (client->tciAudioTrx() >= 0)
        {
            wanted.insert(client->tciAudioTrx());
        }
    }

    std::string commands;
    for (int trx : wanted)
    {
        if (audioStarted_.count(trx) == 0)
        {
            if (!audioFormatSet_)
            {
                // Mono: in TCI, two channels of a data mode are I and Q.
                commands += "audio_samplerate:" + std::to_string(AUDIO_SAMPLE_RATE) + ";";
                commands += "audio_stream_sample_type:float32;";
                commands += "audio_stream_channels:1;";
                commands += "audio_stream_samples:" + std::to_string(AUDIO_FRAME_SAMPLES) + ";";
                audioFormatSet_ = true;
            }
            commands += "audio_start:" + std::to_string(trx) + ";";
            log_info("TCI: starting audio of transceiver %d", trx);
        }
    }
    for (int trx : audioStarted_)
    {
        if (wanted.count(trx) == 0)
        {
            commands += "audio_stop:" + std::to_string(trx) + ";";
            log_info("TCI: stopping audio of transceiver %d", trx);
        }
    }
    audioStarted_ = wanted;

    if (!commands.empty() && ws_)
    {
        log_debug("TCI: sending %s", commands.c_str());
        ws_->sendText(commands);
    }
}

void TciSession::noteTxAudio_(Client* client, int change)
{
    if (client->tciAudioTrx() >= 0 && client->tciSendsTxAudio())
    {
        std::unique_lock<std::mutex> lk(txAudioMutex_);
        txAudioClients_[client->tciAudioTrx()] += change;
    }
}

void TciSession::fail_(std::string const& error)
{
    log_error("TCI: %s", error.c_str());

    auto clients = clients_;
    clients_.clear();
    for (auto* client : clients)
    {
        noteTxAudio_(client, -1);
    }
    dropConnection_();

    for (auto* client : clients)
    {
        client->onTciClosed(error);
    }
}

void TciSession::dropConnection_()
{
    connectTimer_.stop();

    // Anything still to come from this connection is ignored.
    generation_++;
    ws_.reset();

    wsOpen_ = false;
    rxBuffer_.clear();
    stateCache_.clear();
    audioStarted_.clear();
    audioFormatSet_ = false;
    state_ = State::Disconnected;
}
