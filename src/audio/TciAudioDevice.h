//=========================================================================
// Name:            TciAudioDevice.h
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

#ifndef TCI_AUDIO_DEVICE_H
#define TCI_AUDIO_DEVICE_H

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "IAudioEngine.h"
#include "IAudioDevice.h"
#include "../rig_control/tci/TciSession.h"

// A transceiver's audio, exchanged with a TCI server (over the connection
// shared with TCI rig control): as an input, the audio it receives; as an
// output, audio for it to transmit. Mono, at TciSession::AUDIO_SAMPLE_RATE.
//
// The server asks for audio to transmit (with TX_CHRONO frames) only while
// it's keyed with TCI as the source, which TciRigController does when an
// output device is in use. In between, the output device takes the audio
// it's given at the real rate and drops it, as a sound card would play it.
class TciAudioDevice : public IAudioDevice, private TciSession::Client
{
public:
    TciAudioDevice(std::string host, int port, int trx, IAudioEngine::AudioDirection direction);
    virtual ~TciAudioDevice();

    TciAudioDevice(TciAudioDevice const&) = delete;
    TciAudioDevice& operator=(TciAudioDevice const&) = delete;

    virtual int getNumChannels() FREEDV_NONBLOCKING override { return 1; }
    virtual int getSampleRate() const FREEDV_NONBLOCKING override { return TciSession::AUDIO_SAMPLE_RATE; }

    virtual void start() override;
    virtual void stop() override;

    virtual bool isRunning() override;

    virtual int64_t getLatencyInMicroseconds() override;

private:
    // The most audio exchanged with the server at once.
    static constexpr size_t MAX_REQUEST_FRAMES = 8192;

    // What a TX_CHRONO frame asks for.
    struct TxRequest
    {
        size_t frames;
        uint32_t channels;
    };

    std::string host_;
    int port_;
    int trx_;
    IAudioEngine::AudioDirection direction_;

    // Makes start() and stop() do nothing when already done. They're called
    // from one thread at a time, so it guards nothing else and is relaxed;
    // isRunning() only reports it.
    std::atomic<bool> running_;
    std::shared_ptr<TciSession> session_;

    // Input: only used on the session's thread.
    std::array<short, MAX_REQUEST_FRAMES> rxBuffer_;

    // Output.
    std::thread txThread_;
    std::mutex txMutex_;
    std::condition_variable txCondition_;
    bool txRunning_; // guarded by txMutex_
    std::vector<TxRequest> txRequests_; // guarded by txMutex_
    std::array<short, MAX_REQUEST_FRAMES> txBuffer_; // only used on txThread_

    // TciSession::Client; called on the session's thread.
    virtual void onTciReady() override;
    virtual void onTciCommand(TciSession::Command const& cmd) override;
    virtual void onTciClosed(std::string const& error) override;
    virtual void onTciBinary(std::string const& frame) override;
    virtual int tciAudioTrx() const override { return trx_; }
    virtual bool tciSendsTxAudio() const override { return direction_ == IAudioEngine::AUDIO_ENGINE_OUT; }

    void stopImpl_();
    void txLoop_();
    void sendTxAudio_(TxRequest const& request);

    // Takes audio to play from the application (silence if it has none).
    void pullAudio_(size_t frames);
};

#endif // TCI_AUDIO_DEVICE_H
