//=========================================================================
// Name:            TciRigController.h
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

#ifndef TCI_RIG_CONTROLLER_H
#define TCI_RIG_CONTROLLER_H

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <vector>

#include "ThreadedObject.h"
#include "ThreadedTimer.h"
#include "TciSession.h"
#include "../IRigFrequencyController.h"
#include "../IRigPttController.h"

// Frequency, mode and PTT control of a radio through a TCI server: an SDR
// program (ExpertSDR, Thetis, AetherSDR, ...) or a server for other radios.
// The connection to the server is a TciSession, shared with anything else
// using it.
class TciRigController : public ThreadedObject, public IRigFrequencyController, public IRigPttController, private TciSession::Client
{
public:
    static constexpr int DEFAULT_PORT = 40001;

    using Command = TciSession::Command;

    // trx is the transceiver to control (0 for the first one).
    TciRigController(std::string host, int port, int trx = 0, bool restoreFreqModeOnDisconnect = false, bool freqOnly = false);
    virtual ~TciRigController();

    virtual void connect() override;
    virtual void disconnect() override;
    virtual bool isConnected() override;
    virtual void ptt(bool state) override;
    virtual void setFrequency(uint64_t frequency) override;
    virtual void setMode(IRigFrequencyController::Mode mode) override;
    virtual void requestCurrentFrequencyMode() override;

    virtual int getRigResponseTimeMicroseconds() override;

    // The mode a TCI modulation name stands for (UNKNOWN if none).
    static Mode ModeFromTciName(std::string const& name);

    // The TCI modulation name to use for a mode, given the ones the server
    // listed in MODULATIONS_LIST (all of TCI's if that's empty). A data mode
    // falls back to its voice counterpart if the server lacks it.
    static std::string TciNameForMode(Mode mode, std::vector<std::string> const& supported);

private:
    enum class State
    {
        Disconnected,
        Connecting,
        Connected,
    };

    std::string host_;
    int port_;
    int trx_;
    bool restoreOnDisconnect_;
    bool freqOnly_;

    // Everything below is only used on this object's thread, except where
    // noted.
    //
    // The atomics are written on this object's thread (destroying_ by the
    // destructor), and all use relaxed ordering. Nothing else is published
    // through them: whatever they guard is only touched on this thread, and
    // the hand-offs between threads (the task queues, the session's attach
    // and detach, starting the timer) already order what's needed.
    std::atomic<State> state_; // also read by isConnected()
    // Changes with every connection made and dropped. Read when an event is
    // queued from the session or the timer, and again when it's run, to drop
    // events from a connection that's since gone. The session only passes
    // events on between attach() and the end of detach(), and the epoch
    // changes on this thread before the one and after the other.
    std::atomic<uint64_t> epoch_;
    std::shared_ptr<TciSession> session_;
    std::vector<std::string> modulations_;

    uint64_t origFreq_;
    std::string origMode_;
    uint64_t currFreq_;
    IRigFrequencyController::Mode currMode_;
    std::string currModeName_;

    // Asked for while not connected; applied once connected.
    uint64_t pendingFreq_;
    IRigFrequencyController::Mode pendingMode_;

    bool pttSet_;        // last PTT state asked for
    bool pttReported_;   // last PTT state passed on through onPttChange
    bool pttAckPending_; // waiting for the server to say it's done
    bool pttEchoed_;     // the server's answered a PTT change before
    bool pttOnDeferred_; // PTT on held back until the server's finished turning it off
    bool pttContrary_;   // the server's reported the other PTT state while waiting
    std::chrono::steady_clock::time_point pttRequestedAt_;
    std::atomic<int> rigResponseTime_; // a statistic, read by getRigResponseTimeMicroseconds()
    std::atomic<bool> destroying_; // set by the destructor, before it queues the disconnect

    ThreadedTimer pttAckTimer_;

    void connectImpl_();
    void disconnectImpl_();
    void pttImpl_(bool state);
    void sendPtt_(bool state);
    void setFrequencyImpl_(uint64_t frequencyHz);
    void setModeImpl_(IRigFrequencyController::Mode mode);
    void requestCurrentFrequencyModeImpl_();

    // TciSession::Client; called on the session's thread.
    virtual void onTciReady() override;
    virtual void onTciCommand(Command const& cmd) override;
    virtual void onTciClosed(std::string const& error) override;

    void onSessionClosed_(std::string const& error);
    void onPttAckTimeout_();

    void handleCommand_(Command const& cmd);
    void handlePttReport_(bool state);
    void onReady_();
    void failConnect_(std::string const& error);
    void dropConnection_();
    void reportFreqMode_();
    // Sends "name:trx,args...;" for this object's transceiver.
    void send_(std::string const& name, std::vector<std::string> const& args = {});
    void notePttAnswered_();
    bool isOurTrx_(Command const& cmd);
};

#endif // TCI_RIG_CONTROLLER_H
