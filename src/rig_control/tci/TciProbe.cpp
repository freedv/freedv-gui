//=========================================================================
// Name:            TciProbe.cpp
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

#include <cstdint>
#include <thread>
#include <utility>

#include "TciProbe.h"
#include "TciText.h"
#include "../RigMessages.h"
#include "logging/ulog.h"

// The most transceivers taken to be meant by a server's TRX_COUNT.
static constexpr uint64_t TCI_MAX_TRX_COUNT = 1000;

std::shared_ptr<TciProbe> TciProbe::Start(std::string host, int port, std::chrono::milliseconds timeout, DoneFn done)
{
    // (The constructor's private, so not std::make_shared.)
    auto probe = std::shared_ptr<TciProbe>(new TciProbe(std::move(host), port, timeout, std::move(done)));

    // On a thread of its own that nobody waits for, as letting go of the
    // session can take as long as the system does to give up connecting.
    std::thread([probe]() { probe->run_(); }).detach();
    return probe;
}

TciProbe::TciProbe(std::string host, int port, std::chrono::milliseconds timeout, DoneFn done)
    : host_(std::move(host))
    , port_(port)
    , timeout_(timeout)
    , done_(std::move(done))
    , finished_(false)
{
    // empty
}

void TciProbe::cancel()
{
    gate_.close();
    finish_("");
}

void TciProbe::run_()
{
    auto session = TciSession::Get(host_, port_);
    session->attach(this);

    Result result;
    {
        std::unique_lock<std::mutex> lk(mtx_);
        if (!cv_.wait_for(lk, timeout_, [this]() { return finished_; }))
        {
            log_warn("TCI: no answer from %s port %d", host_.c_str(), port_);
            finished_ = true;
            result_.error = RIG_TRANSLATE("The TCI server did not answer. Make sure the host and port are those of a TCI server.");
        }
        result = result_;
    }
    gate_.run([&]() { done_(result); });

    // Nothing's passed on by the session once this is done. That closes the
    // connection, unless something else is using it.
    session->detach(this).wait();
}

void TciProbe::finish_(std::string const& error)
{
    {
        std::unique_lock<std::mutex> lk(mtx_);
        if (finished_)
        {
            return;
        }
        finished_ = true;
        result_.error = error;
    }
    cv_.notify_one();
}

void TciProbe::onTciReady()
{
    finish_("");
}

void TciProbe::onTciCommand(TciSession::Command const& cmd)
{
    std::unique_lock<std::mutex> lk(mtx_);
    if (finished_)
    {
        return;
    }

    if (cmd.name == "device")
    {
        result_.device.clear();
        for (auto& arg : cmd.args)
        {
            if (!result_.device.empty()) result_.device += ',';
            result_.device += arg;
        }
    }
    else if (cmd.name == "trx_count" && !cmd.args.empty())
    {
        uint64_t count = 0;
        if (TciText::ParseUnsigned(cmd.args[0], count) && count <= TCI_MAX_TRX_COUNT)
        {
            result_.numTransceivers = (int)count;
        }
    }
}

void TciProbe::onTciClosed(std::string const& error)
{
    finish_(error);
}
