//=========================================================================
// Name:            TciAudioDevice.cpp
// Purpose:         An audio device for a radio's audio over TCI.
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
#include <cmath>
#include <limits>

#include "TciAudioDevice.h"
#include "../rig_control/tci/TciStream.h"
#include "../util/logging/ulog.h"

using namespace std::chrono_literals;

namespace
{

// How often the output device's thread wakes up, and how long it goes on
// waiting for the server's requests for audio before taking audio at its
// own pace again.
constexpr auto TX_POLL_INTERVAL = 10ms;
constexpr auto TX_CHRONO_TIMEOUT = 200ms;

// The most audio taken from the application in one go.
constexpr size_t MAX_PULL_FRAMES = 256;

using ShortLimits = std::numeric_limits<short>;

}

static short ToShort_(float sample)
{
    auto value = std::lround(sample * ShortLimits::max());
    return (short)std::clamp<long>(value, ShortLimits::min(), ShortLimits::max());
}

static float ToFloat_(short sample)
{
    return sample / -(float)ShortLimits::min();
}

TciAudioDevice::TciAudioDevice(std::string host, int port, int trx, IAudioEngine::AudioDirection direction)
    : host_(std::move(host))
    , port_(port)
    , trx_(trx)
    , direction_(direction)
    , running_(false)
    , rxBuffer_{}
    , txRunning_(false)
    , txBuffer_{}
{
    // empty
}

TciAudioDevice::~TciAudioDevice()
{
    stopImpl_();
}

void TciAudioDevice::start()
{
    if (running_.exchange(true, std::memory_order_relaxed))
    {
        return;
    }

    log_info("TCI audio: starting %s of transceiver %d (%s port %d)",
        direction_ == IAudioEngine::AUDIO_ENGINE_IN ? "input" : "output", trx_, host_.c_str(), port_);

    session_ = TciSession::Get(host_, port_);
    if (direction_ == IAudioEngine::AUDIO_ENGINE_OUT)
    {
        {
            std::unique_lock<std::mutex> lk(txMutex_);
            txRunning_ = true;
            txRequests_.clear();
        }
        txThread_ = std::thread(&TciAudioDevice::txLoop_, this);
    }
    session_->attach(this);
}

void TciAudioDevice::stop()
{
    stopImpl_();
}

void TciAudioDevice::stopImpl_()
{
    if (!running_.exchange(false, std::memory_order_relaxed))
    {
        return;
    }

    // Nothing comes from the session once detached.
    session_->detach(this).wait();

    if (txThread_.joinable())
    {
        {
            std::unique_lock<std::mutex> lk(txMutex_);
            txRunning_ = false;
        }
        txCondition_.notify_all();
        txThread_.join();
    }

    session_.reset();
    log_info("TCI audio: stopped %s of transceiver %d",
        direction_ == IAudioEngine::AUDIO_ENGINE_IN ? "input" : "output", trx_);
}

bool TciAudioDevice::isRunning()
{
    return running_.load(std::memory_order_relaxed);
}

int64_t TciAudioDevice::getLatencyInMicroseconds()
{
    return (int64_t)TciSession::AUDIO_FRAME_SAMPLES * 1000000 / TciSession::AUDIO_SAMPLE_RATE;
}

void TciAudioDevice::onTciReady()
{
    log_info("TCI audio: transceiver %d ready", trx_);
}

void TciAudioDevice::onTciCommand(TciSession::Command const&)
{
    // nothing needed
}

void TciAudioDevice::onTciClosed(std::string const& error)
{
    log_error("TCI audio: %s of transceiver %d (%s port %d): %s",
        direction_ == IAudioEngine::AUDIO_ENGINE_IN ? "input" : "output", trx_, host_.c_str(), port_, error.c_str());

    // The session's message as it is, so the GUI can translate it.
    if (onAudioErrorFunction)
    {
        onAudioErrorFunction(*this, error, onAudioErrorState);
    }
}

void TciAudioDevice::onTciBinary(std::string const& frame)
{
    TciStream stream;
    if (!TciStream::Parse(frame, stream) || stream.receiver != (uint32_t)trx_)
    {
        return;
    }

    if (direction_ == IAudioEngine::AUDIO_ENGINE_IN && stream.type == TciStream::RX_AUDIO)
    {
        // Mono, so only the first channel's taken if there are more.
        size_t channels = std::max<uint32_t>(stream.channels, 1);
        size_t frames = std::min(stream.samples.size() / channels, MAX_REQUEST_FRAMES);
        for (size_t index = 0; index < frames; index++)
        {
            rxBuffer_[index] = ToShort_(stream.samples[index * channels]);
        }

        if (frames > 0 && onAudioDataFunction)
        {
            onAudioDataFunction(*this, rxBuffer_.data(), frames, onAudioDataState);
        }
    }
    else if (direction_ == IAudioEngine::AUDIO_ENGINE_OUT && stream.type == TciStream::TX_CHRONO)
    {
        TxRequest request;
        request.channels = std::clamp<uint32_t>(stream.channels, 1, 2);
        request.frames = std::min(stream.frames(), MAX_REQUEST_FRAMES);
        if (request.frames == 0)
        {
            return;
        }

        {
            std::unique_lock<std::mutex> lk(txMutex_);
            txRequests_.push_back(request);
        }
        txCondition_.notify_all();
    }
}

void TciAudioDevice::txLoop_()
{
    auto lastPull = std::chrono::steady_clock::now();
    auto lastRequest = lastPull - TX_CHRONO_TIMEOUT;

    std::unique_lock<std::mutex> lk(txMutex_);
    while (txRunning_)
    {
        txCondition_.wait_for(lk, TX_POLL_INTERVAL, [this]() { return !txRunning_ || !txRequests_.empty(); });
        if (!txRunning_)
        {
            break;
        }

        auto requests = std::move(txRequests_);
        txRequests_.clear();
        lk.unlock();

        auto now = std::chrono::steady_clock::now();
        if (!requests.empty())
        {
            for (auto& request : requests)
            {
                sendTxAudio_(request);
            }
            lastRequest = now;
            lastPull = now;
        }
        else if (now - lastRequest < TX_CHRONO_TIMEOUT)
        {
            // Transmitting: the server sets the pace.
            lastPull = now;
        }
        else
        {
            // Not transmitting over TCI: take the audio at the real rate,
            // and drop it.
            auto elapsedUs = std::chrono::duration_cast<std::chrono::microseconds>(now - lastPull).count();
            auto frames = (size_t)(elapsedUs * TciSession::AUDIO_SAMPLE_RATE / 1000000);
            if (frames > MAX_REQUEST_FRAMES)
            {
                // Fallen far behind (e.g. the thread wasn't run for a while).
                frames = MAX_REQUEST_FRAMES;
                lastPull = now;
            }
            else
            {
                lastPull += std::chrono::microseconds((int64_t)frames * 1000000 / TciSession::AUDIO_SAMPLE_RATE);
            }
            if (frames > 0)
            {
                pullAudio_(frames);
            }
        }

        lk.lock();
    }
}

void TciAudioDevice::sendTxAudio_(TxRequest const& request)
{
    pullAudio_(request.frames);

    TciStream stream;
    stream.receiver = trx_;
    stream.sampleRate = TciSession::AUDIO_SAMPLE_RATE;
    stream.type = TciStream::TX_AUDIO;
    stream.channels = request.channels;
    stream.samples.resize(request.frames * request.channels);
    for (size_t index = 0; index < request.frames; index++)
    {
        float sample = ToFloat_(txBuffer_[index]);
        for (uint32_t channel = 0; channel < request.channels; channel++)
        {
            stream.samples[index * request.channels + channel] = sample;
        }
    }

    session_->sendBinary(stream.build());
}

void TciAudioDevice::pullAudio_(size_t frames)
{
    // (Zeroed first: the application leaves the buffer as it is when it
    // has nothing to play.)
    std::fill(txBuffer_.begin(), txBuffer_.begin() + frames, 0);
    if (!onAudioDataFunction)
    {
        return;
    }

    // In small pieces, as the application only gives audio if it has all
    // that's asked for.
    for (size_t offset = 0; offset < frames; offset += MAX_PULL_FRAMES)
    {
        auto count = std::min(MAX_PULL_FRAMES, frames - offset);
        onAudioDataFunction(*this, txBuffer_.data() + offset, count, onAudioDataState);
    }
}
