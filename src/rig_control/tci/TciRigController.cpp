//=========================================================================
// Name:            TciRigController.cpp
// Purpose:         Interface for control via TCI (Transceiver Control
//                  Interface, https://github.com/ExpertSDR3/TCI).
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
#include <future>

#include "TciRigController.h"
#include "TciText.h"
#include "../RigMessages.h"
#include "logging/ulog.h"

using TciText::ToLower;
using TciText::ParseUnsigned;

// How long the server has to confirm a PTT change.
#define TCI_PTT_ACK_TIMEOUT_MS (1000)

TciRigController::TciRigController(std::string host, int port, int trx, bool restoreOnDisconnect, bool freqOnly)
    : ThreadedObject("TciRigController")
    , host_(std::move(host))
    , port_(port)
    , trx_(trx)
    , restoreOnDisconnect_(restoreOnDisconnect)
    , freqOnly_(freqOnly)
    , state_(State::Disconnected)
    , epoch_(0)
    , origFreq_(0)
    , currFreq_(0)
    , currMode_(UNKNOWN)
    , pendingFreq_(0)
    , pendingMode_(UNKNOWN)
    , pttSet_(false)
    , pttReported_(false)
    , pttAckPending_(false)
    , pttEchoed_(false)
    , pttOnDeferred_(false)
    , pttContrary_(false)
    , rigResponseTime_(0)
    , destroying_(false)
    , pttAckTimer_(TCI_PTT_ACK_TIMEOUT_MS, [this](ThreadedTimer&) {
        auto epoch = epoch_.load(std::memory_order_relaxed);
        enqueue_([this, epoch]() {
            if (epoch == epoch_.load(std::memory_order_relaxed)) onPttAckTimeout_();
        });
    }, false)
{
    // empty
}

TciRigController::~TciRigController()
{
    destroying_.store(true, std::memory_order_relaxed);

    // Disconnect in a synchronous fashion before killing our thread.
    auto prom = std::make_shared<std::promise<void>>();
    auto fut = prom->get_future();
    enqueue_([this, prom]() {
        disconnectImpl_();
        prom->set_value();
    });
    fut.wait();

    // The timer's callback queues work on this object, so it's stopped
    // before the queue is drained for the last time.
    pttAckTimer_.stop();

    waitForAllTasksComplete_();
}

void TciRigController::connect()
{
    enqueue_(std::bind(&TciRigController::connectImpl_, this));
}

void TciRigController::disconnect()
{
    enqueue_(std::bind(&TciRigController::disconnectImpl_, this));
}

bool TciRigController::isConnected()
{
    return state_.load(std::memory_order_relaxed) == State::Connected;
}

void TciRigController::ptt(bool state)
{
    enqueue_(std::bind(&TciRigController::pttImpl_, this, state));
}

void TciRigController::setFrequency(uint64_t frequency)
{
    noteRequestedFrequency_(frequency);
    enqueue_(std::bind(&TciRigController::setFrequencyImpl_, this, frequency));
}

void TciRigController::setMode(IRigFrequencyController::Mode mode)
{
    enqueue_(std::bind(&TciRigController::setModeImpl_, this, mode));
}

void TciRigController::requestCurrentFrequencyMode()
{
    enqueue_(std::bind(&TciRigController::requestCurrentFrequencyModeImpl_, this));
}

int TciRigController::getRigResponseTimeMicroseconds()
{
    return rigResponseTime_.load(std::memory_order_relaxed);
}

IRigFrequencyController::Mode TciRigController::ModeFromTciName(std::string const& name)
{
    auto lower = ToLower(name);
    if (lower == "usb") return USB;
    if (lower == "lsb") return LSB;
    if (lower == "digu") return DIGU;
    if (lower == "digl") return DIGL;
    if (lower == "nfm" || lower == "fm" || lower == "wfm") return FM;
    if (lower == "am" || lower == "sam") return AM;
    return UNKNOWN;
}

std::string TciRigController::TciNameForMode(Mode mode, std::vector<std::string> const& supported)
{
    std::vector<std::string> candidates;
    switch (mode)
    {
        case USB:
            candidates = { "usb" };
            break;
        case DIGU:
            candidates = { "digu", "usb" };
            break;
        case LSB:
            candidates = { "lsb" };
            break;
        case DIGL:
            candidates = { "digl", "lsb" };
            break;
        case FM:
        case DIGFM:
            candidates = { "nfm", "fm" };
            break;
        case AM:
            candidates = { "am" };
            break;
        default:
            return "";
    }

    for (auto& candidate : candidates)
    {
        if (supported.empty() || std::find(supported.begin(), supported.end(), candidate) != supported.end())
        {
            return candidate;
        }
    }

    // None of them were listed: try the usual name anyway.
    return candidates.front();
}

void TciRigController::connectImpl_()
{
    if (state_.load(std::memory_order_relaxed) != State::Disconnected)
    {
        log_warn("TCI: connect() called while already connected or connecting; ignoring");
        return;
    }

    state_.store(State::Connecting, std::memory_order_relaxed);
    epoch_.fetch_add(1, std::memory_order_relaxed);

    modulations_.clear();
    origFreq_ = 0;
    origMode_.clear();
    currFreq_ = 0;
    currMode_ = UNKNOWN;
    currModeName_.clear();
    pttSet_ = false;
    pttReported_ = false;
    pttAckPending_ = false;
    pttEchoed_ = false;
    pttOnDeferred_ = false;

    log_info("TCI: connecting to %s port %d (transceiver %d)", host_.c_str(), port_, trx_);
    session_ = TciSession::Get(host_, port_);
    session_->attach(this);
}

void TciRigController::disconnectImpl_()
{
    auto state = state_.load(std::memory_order_relaxed);
    if (state == State::Disconnected)
    {
        return;
    }

    pttAckTimer_.stop();

    if (state == State::Connected)
    {
        // Don't leave the radio transmitting.
        if (pttSet_ || pttReported_)
        {
            send_("trx", {"false"});
        }

        if (restoreOnDisconnect_)
        {
            if (origFreq_ > 0)
            {
                send_("vfo", {"0", std::to_string(origFreq_)});
            }
            if (!freqOnly_ && !origMode_.empty())
            {
                send_("modulation", {origMode_});
            }
        }
    }

    // If nothing else is using the server, the connection's closed once the
    // above has been sent.
    dropConnection_();

    // Only requests made from here on should be pushed on the next connect.
    pendingFreq_ = 0;
    pendingMode_ = UNKNOWN;

    if (state == State::Connected)
    {
        onRigDisconnected(this);
    }
}

void TciRigController::pttImpl_(bool state)
{
    if (state_.load(std::memory_order_relaxed) != State::Connected)
    {
        log_warn("TCI: not connected, ignoring PTT %s", state ? "on" : "off");
        return;
    }

    auto wasSet = pttSet_;
    pttSet_ = state;
    pttAckPending_ = true;
    pttOnDeferred_ = false;
    pttContrary_ = false;
    pttRequestedAt_ = std::chrono::steady_clock::now();
    pttAckTimer_.restart();

    // PTT on asked for again before the server's said it has finished
    // turning PTT off (e.g. VOX triggering again). Some servers (AetherSDR)
    // answer "trx:N,true" to that while the radio is still unkeying, as it's
    // still transmitting, and then drop it, leaving the radio in receive.
    // Wait for the off to be done, as long as this server says when it is.
    if (state && !wasSet && pttReported_ && pttEchoed_)
    {
        log_info("TCI: waiting for the server to finish turning PTT off before turning it back on");
        pttOnDeferred_ = true;
        return;
    }

    sendPtt_(state);
}

void TciRigController::sendPtt_(bool state)
{
    std::vector<std::string> args = { state ? "true" : "false" };

    // Keying with TCI as the source has the server transmit the audio sent
    // to it over TCI (by a TCI audio device) rather than its usual input.
    if (state && session_ && session_->hasTxAudio(trx_))
    {
        args.push_back("tci");
    }
    send_("trx", args);
}

void TciRigController::setFrequencyImpl_(uint64_t frequencyHz)
{
    if (state_.load(std::memory_order_relaxed) != State::Connected)
    {
        pendingFreq_ = frequencyHz;
        return;
    }

    if (frequencyHz == 0)
    {
        return;
    }

    if (frequencyHz == currFreq_)
    {
        // Nothing to send, and so no report of it to come either.
        noteFrequencyReached_(frequencyHz);
        return;
    }

    log_info("TCI: set frequency to %llu", (unsigned long long)frequencyHz);
    send_("vfo", {"0", std::to_string(frequencyHz)});
}

void TciRigController::setModeImpl_(IRigFrequencyController::Mode mode)
{
    if (state_.load(std::memory_order_relaxed) != State::Connected)
    {
        pendingMode_ = mode;
        return;
    }

    auto name = TciNameForMode(mode, modulations_);
    if (name.empty())
    {
        onRigError(this, RIG_TRANSLATE("Unknown mode passed into TCI."));
        return;
    }

    if (name == currModeName_)
    {
        return;
    }

    log_info("TCI: set mode to %s", name.c_str());
    send_("modulation", {name});
}

void TciRigController::requestCurrentFrequencyModeImpl_()
{
    // The server tells us about changes as they happen, so this is only a
    // refresh. Not while transmitting, as with other kinds of rig control.
    if (state_.load(std::memory_order_relaxed) == State::Connected && !pttSet_)
    {
        send_("vfo", {"0"});
        send_("modulation");
    }
}

void TciRigController::onTciReady()
{
    auto epoch = epoch_.load(std::memory_order_relaxed);
    enqueue_([this, epoch]() {
        if (epoch == epoch_.load(std::memory_order_relaxed) && state_.load(std::memory_order_relaxed) == State::Connecting) onReady_();
    });
}

void TciRigController::onTciCommand(Command const& cmd)
{
    auto epoch = epoch_.load(std::memory_order_relaxed);
    enqueue_([this, epoch, cmd]() {
        if (epoch == epoch_.load(std::memory_order_relaxed)) handleCommand_(cmd);
    });
}

void TciRigController::onTciClosed(std::string const& error)
{
    auto epoch = epoch_.load(std::memory_order_relaxed);
    enqueue_([this, epoch, error]() {
        if (epoch == epoch_.load(std::memory_order_relaxed)) onSessionClosed_(error);
    });
}

void TciRigController::onSessionClosed_(std::string const& error)
{
    auto state = state_.load(std::memory_order_relaxed);
    if (state == State::Connecting)
    {
        failConnect_(error);
    }
    else if (state == State::Connected)
    {
        dropConnection_();
        onRigError(this, error);
        onRigDisconnected(this);
    }
}

void TciRigController::onPttAckTimeout_()
{
    if (!pttAckPending_ || state_.load(std::memory_order_relaxed) != State::Connected)
    {
        return;
    }

    if (pttOnDeferred_)
    {
        log_warn("TCI: server didn't confirm PTT off, turning PTT on anyway");
        pttOnDeferred_ = false;
        sendPtt_(true);
        pttAckTimer_.restart();
        return;
    }

    if (pttContrary_)
    {
        // The server's said it's still in the old state, and hasn't changed
        // its mind since.
        pttAckPending_ = false;
        pttContrary_ = false;
        if (pttSet_)
        {
            log_warn("TCI: server left PTT off when asked to turn it on");
            onRigError(this, RIG_TRANSLATE("The TCI server didn't key the radio."));
        }
        else
        {
            // Not an error as such: it may yet finish turning PTT off.
            log_warn("TCI: server left PTT on when asked to turn it off");
        }
        return;
    }

    // Some servers may not echo the change back. Go ahead as if they had,
    // so that e.g. receive resumes after transmitting.
    log_warn("TCI: server didn't confirm PTT %s, assuming it's done", pttSet_ ? "on" : "off");
    notePttAnswered_();
    if (pttReported_ != pttSet_)
    {
        handlePttReport_(pttSet_);
    }
}

bool TciRigController::isOurTrx_(Command const& cmd)
{
    uint64_t trx = 0;
    return !cmd.args.empty() && ParseUnsigned(cmd.args[0], trx) && trx == (uint64_t)trx_;
}

void TciRigController::handleCommand_(Command const& cmd)
{
    if (cmd.name == "modulations_list")
    {
        modulations_.clear();
        for (auto& arg : cmd.args)
        {
            modulations_.push_back(ToLower(arg));
        }
    }
    else if (cmd.name == "vfo")
    {
        // vfo:trx,channel,frequency; channel 0 (A) is the one tuned.
        uint64_t channel = 0;
        uint64_t freq = 0;
        if (isOurTrx_(cmd) && cmd.args.size() >= 3 && ParseUnsigned(cmd.args[1], channel) && channel == 0 &&
            ParseUnsigned(cmd.args[2], freq) && freq > 0)
        {
            currFreq_ = freq;
            if (origFreq_ == 0)
            {
                origFreq_ = freq;
            }
            if (state_.load(std::memory_order_relaxed) == State::Connected)
            {
                reportFreqMode_();
            }
        }
    }
    else if (cmd.name == "modulation")
    {
        if (isOurTrx_(cmd) && cmd.args.size() >= 2 && !cmd.args[1].empty())
        {
            currModeName_ = ToLower(cmd.args[1]);
            currMode_ = ModeFromTciName(currModeName_);
            if (origMode_.empty())
            {
                origMode_ = currModeName_;
            }
            if (state_.load(std::memory_order_relaxed) == State::Connected)
            {
                reportFreqMode_();
            }
        }
    }
    else if (cmd.name == "trx")
    {
        if (isOurTrx_(cmd) && cmd.args.size() >= 2)
        {
            bool state = ToLower(cmd.args[1]) == "true";
            log_info("TCI: server reports PTT %s", state ? "on" : "off");
            if (pttOnDeferred_)
            {
                // Only the server finishing the earlier PTT off ends the
                // wait; "still on" doesn't answer anything.
                if (!state)
                {
                    pttOnDeferred_ = false;
                    sendPtt_(true);
                    pttAckTimer_.restart();
                }
            }
            else if (pttAckPending_)
            {
                pttEchoed_ = true;
                if (state == pttSet_)
                {
                    pttContrary_ = false;
                    notePttAnswered_();
                }
                else if (!pttContrary_)
                {
                    // Not necessarily the answer: some servers report the
                    // old state first (e.g. while getting ready to
                    // transmit). Give the change a little longer to come.
                    pttContrary_ = true;
                    pttAckTimer_.restart();
                }
            }
            if (state_.load(std::memory_order_relaxed) == State::Connected)
            {
                handlePttReport_(state);
            }
            else
            {
                pttReported_ = state;
            }
        }
    }
    else if (cmd.name == "error")
    {
        // TCI-X servers say why they refused something.
        std::string args;
        for (auto& arg : cmd.args)
        {
            if (!args.empty()) args += ',';
            args += arg;
        }
        log_warn("TCI: server reported error: %s", args.c_str());

        if (!cmd.args.empty() && ToLower(cmd.args[0]) == "trx" && pttAckPending_ && pttSet_ && !pttOnDeferred_)
        {
            notePttAnswered_();
            // What it said is logged above.
            onRigError(this, RIG_TRANSLATE("The TCI server refused to key the radio. FreeDV's log shows what it answered."));
        }
    }
}

void TciRigController::handlePttReport_(bool state)
{
    if (state == pttReported_)
    {
        return;
    }

    pttReported_ = state;
    onPttChange(this, state);

    if (!state && !destroying_.load(std::memory_order_relaxed))
    {
        requestCurrentFrequencyMode();
    }
}

void TciRigController::notePttAnswered_()
{
    pttAckPending_ = false;
    pttAckTimer_.stop();

    auto elapsed = std::chrono::steady_clock::now() - pttRequestedAt_;
    auto elapsedUs = (int)std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count();
    rigResponseTime_.store(std::max(rigResponseTime_.load(std::memory_order_relaxed), elapsedUs), std::memory_order_relaxed);
}

void TciRigController::onReady_()
{
    state_.store(State::Connected, std::memory_order_relaxed);
    log_info("TCI: transceiver %d ready (frequency %llu Hz, mode %s)", trx_, (unsigned long long)currFreq_, currModeName_.c_str());

    onRigConnected(this);

    // Anything requested prior to connect is held in pendingFreq_/pendingMode_.
    auto pendingFreq = pendingFreq_;
    auto pendingMode = pendingMode_;
    pendingFreq_ = 0;
    pendingMode_ = UNKNOWN;

    // The server's sent its state already.
    reportFreqMode_();

    if (pendingFreq > 0)
    {
        setFrequencyImpl_(pendingFreq);
    }

    if (pendingMode != UNKNOWN)
    {
        setModeImpl_(pendingMode);
    }
}

void TciRigController::failConnect_(std::string const& error)
{
    log_error("TCI: %s", error.c_str());
    dropConnection_();
    onRigError(this, error);
}

void TciRigController::dropConnection_()
{
    pttAckTimer_.stop();

    // Nothing more comes from the session once detached, and anything
    // already queued from it is ignored.
    if (session_)
    {
        session_->detach(this).wait();
        session_.reset();
    }
    epoch_.fetch_add(1, std::memory_order_relaxed);

    pttAckPending_ = false;
    pttOnDeferred_ = false;
    pttContrary_ = false;
    state_.store(State::Disconnected, std::memory_order_relaxed);
}

void TciRigController::reportFreqMode_()
{
    if (currFreq_ > 0)
    {
        onFreqModeChange(this, currFreq_, currMode_);
    }
}

void TciRigController::send_(std::string const& name, std::vector<std::string> const& args)
{
    if (session_)
    {
        std::vector<std::string> allArgs = { std::to_string(trx_) };
        allArgs.insert(allArgs.end(), args.begin(), args.end());
        session_->sendText(TciText::FormatCommand(name, allArgs));
    }
}
