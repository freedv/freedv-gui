//=========================================================================
// Name:            TciProbe.h
// Purpose:         Checks that a TCI server can be connected to, and asks
//                  what it is.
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

#ifndef TCI_PROBE_H
#define TCI_PROBE_H

#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

#include "TciSession.h"
#include "../CallbackGate.h"

// Connects to a TCI server, notes what it says about itself and disconnects
// again, without changing anything at the radio. The connection is a
// TciSession: if FreeDV is already connected to the server, that connection
// is used (and kept).
class TciProbe : private TciSession::Client
{
public:
    struct Result
    {
        std::string error;       // why it couldn't be connected to; empty if it could
        std::string device;      // the radio, e.g. "SunSDR2DX"; empty if the server didn't say
        int numTransceivers = 0; // 0 if the server didn't say
    };

    using DoneFn = std::function<void(Result const&)>;

    // Starts connecting. done is called once, on a thread of the probe's
    // own, with the result: that the server didn't answer if there's none
    // within the timeout.
    static std::shared_ptr<TciProbe> Start(std::string host, int port, std::chrono::milliseconds timeout, DoneFn done);

    virtual ~TciProbe() = default;

    TciProbe(TciProbe const&) = delete;
    TciProbe& operator=(TciProbe const&) = delete;

    // Gives up. done isn't running once this returns, and isn't called from
    // then on. Doesn't wait for the connection to be closed.
    void cancel();

private:
    std::string host_;
    int port_;
    std::chrono::milliseconds timeout_;
    DoneFn done_;
    CallbackGate gate_; // done_ is called through this

    std::mutex mtx_;
    std::condition_variable cv_;
    // Guarded by mtx_. The result doesn't change once finished_ is set.
    Result result_;
    bool finished_;

    // Use Start().
    TciProbe(std::string host, int port, std::chrono::milliseconds timeout, DoneFn done);

    void run_();
    void finish_(std::string const& error);

    // TciSession::Client; called on the session's thread.
    virtual void onTciReady() override;
    virtual void onTciCommand(TciSession::Command const& cmd) override;
    virtual void onTciClosed(std::string const& error) override;
};

#endif // TCI_PROBE_H
