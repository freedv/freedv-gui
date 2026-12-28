//=========================================================================
// Name:            TciAudioTest.cpp
// Purpose:         Unit tests for TCI audio (TciStream, TciAudioDevice and
//                  keying for it), against a fake TCI server on the
//                  loopback interface.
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

#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <functional>
#include <future>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "FakeTciServer.h"
#include "../tci/TciRigController.h"
#include "../tci/TciStream.h"
#include "audio/TciAudioDevice.h"
#include "logging/ulog.h"
#include "../../test/UnitTestCommon.h"

using namespace std::chrono_literals;

namespace {

constexpr auto TIMEOUT = 5s;

bool WaitUntil(std::function<bool()> const& condition, std::chrono::milliseconds timeout = TIMEOUT)
{
    auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!condition())
    {
        if (std::chrono::steady_clock::now() > deadline) return false;
        std::this_thread::sleep_for(5ms);
    }
    return true;
}

// The commands a client sends when it first wants audio.
bool ExpectAudioStart(FakeTciServer& server, int trx)
{
    return server.expectCommand("audio_samplerate:48000;") &&
        server.expectCommand("audio_stream_sample_type:float32;") &&
        server.expectCommand("audio_stream_channels:1;") &&
        server.expectCommand("audio_stream_samples:960;") &&
        server.expectCommand("audio_start:" + std::to_string(trx) + ";");
}

std::string AudioFrame(TciStream::Type type, uint32_t receiver, uint32_t channels, std::vector<float> samples)
{
    TciStream stream;
    stream.receiver = receiver;
    stream.sampleRate = 48000;
    stream.type = type;
    stream.channels = channels;
    stream.samples = std::move(samples);
    return stream.build();
}

std::string ChronoFrame(uint32_t receiver, uint32_t channels, uint32_t length)
{
    // Header only, as servers send it.
    std::string frame = AudioFrame(TciStream::TX_CHRONO, receiver, channels, {});
    memcpy(&frame[5 * sizeof(uint32_t)], &length, sizeof(length));
    return frame;
}

// What an audio device has passed to, or taken from, the application.
// Played samples count up from 1 to RAMP_LENGTH, then start again.
constexpr int RAMP_LENGTH = 20000;

// The most received audio kept: the audio callback mustn't allocate.
constexpr size_t MAX_RECEIVED = 1 << 16;

// A lock the audio callback can take, as it mustn't block (which the
// real-time sanitizer checks).
class SpinLock
{
public:
    void lock() FREEDV_NONBLOCKING
    {
        while (flag_.test_and_set(std::memory_order_acquire))
        {
            // spin
        }
    }

    void unlock() FREEDV_NONBLOCKING
    {
        flag_.clear(std::memory_order_release);
    }

private:
    std::atomic_flag flag_ = ATOMIC_FLAG_INIT;
};

struct AudioData
{
    SpinLock mtx;
    bool isInput = false;
    std::vector<short> received;
    std::vector<std::string> errors;
    int numPlayed = 0;

    AudioData()
    {
        received.reserve(MAX_RECEIVED);
    }

    void listenTo(IAudioDevice& device)
    {
        device.setOnAudioData([](IAudioDevice& dev, void* data, size_t frames, void* state) FREEDV_NONBLOCKING {
            auto self = static_cast<AudioData*>(state);
            auto samples = static_cast<short*>(data);
            std::unique_lock<SpinLock> lk(self->mtx);
            for (size_t index = 0; index < frames * dev.getNumChannels(); index++)
            {
                if (self->isInput)
                {
                    if (self->received.size() < MAX_RECEIVED)
                    {
                        self->received.push_back(samples[index]);
                    }
                }
                else
                {
                    samples[index] = (short)(self->numPlayed++ % RAMP_LENGTH + 1);
                }
            }
        }, this);
        device.setOnAudioError([](IAudioDevice&, std::string const& error, void* state) {
            auto self = static_cast<AudioData*>(state);
            std::unique_lock<SpinLock> lk(self->mtx);
            self->errors.push_back(error);
        }, this);
    }

    size_t numReceived()
    {
        std::unique_lock<SpinLock> lk(mtx);
        return received.size();
    }

    bool hasError()
    {
        std::unique_lock<SpinLock> lk(mtx);
        return !errors.empty();
    }

    std::string firstError()
    {
        std::unique_lock<SpinLock> lk(mtx);
        return errors.empty() ? "" : errors.front();
    }
};

struct Device
{
    FakeTciServer& server;
    AudioData data;
    TciAudioDevice device;

    Device(FakeTciServer& server, IAudioEngine::AudioDirection direction, int trx = 0)
        : server(server)
        , device("127.0.0.1", server.port(), trx, direction)
    {
        data.isInput = direction == IAudioEngine::AUDIO_ENGINE_IN;
        data.listenTo(device);
    }

    ~Device()
    {
        // The server goes first, so that a device still running doesn't
        // wait for it to answer its close frame.
        server.closeClient();
        device.stop();
    }

    // Stops the device while the server reads what it sends, answering its
    // close frame; returns whether the client closed the connection.
    bool stopAndClose()
    {
        auto stopped = std::async(std::launch::async, [this]() { device.stop(); });
        bool closes = server.clientCloses();
        stopped.wait();
        return closes;
    }
};

//-------------------------------------------------------------------------
// Frames
//-------------------------------------------------------------------------

bool readsAndWritesFrames()
{
    std::string frame = AudioFrame(TciStream::RX_AUDIO, 1, 2, { 0.5f, -0.5f, 0.25f, -0.25f });
    TciStream stream;
    if (frame.size() != 64 + 4 * sizeof(float) || !TciStream::Parse(frame, stream)) return false;

    return stream.receiver == 1 && stream.sampleRate == 48000 && stream.type == TciStream::RX_AUDIO &&
        stream.channels == 2 && stream.length == 4 && stream.frames() == 2 &&
        stream.samples == std::vector<float>({ 0.5f, -0.5f, 0.25f, -0.25f });
}

bool readsIntegerFormats()
{
    // 16 bit: -16384 and 16384; 24 bit: -4194304; 32 bit: 1073741824.
    auto check = [](uint32_t format, std::string const& payload, std::vector<float> const& expected) {
        std::string frame = AudioFrame(TciStream::RX_AUDIO, 0, 1, {});
        uint32_t length = (uint32_t)expected.size();
        memcpy(&frame[2 * sizeof(uint32_t)], &format, sizeof(format));
        memcpy(&frame[5 * sizeof(uint32_t)], &length, sizeof(length));
        frame += payload;

        TciStream stream;
        if (!TciStream::Parse(frame, stream) || stream.samples.size() != expected.size()) return false;
        for (size_t index = 0; index < expected.size(); index++)
        {
            if (std::fabs(stream.samples[index] - expected[index]) > 1e-6) return false;
        }
        return true;
    };

    return check(TciStream::INT16, std::string("\x00\xc0\x00\x40", 4), { -0.5f, 0.5f }) &&
        check(TciStream::INT24, std::string("\x00\x00\xc0", 3), { -0.5f }) &&
        check(TciStream::INT32, std::string("\x00\x00\x00\x40", 4), { 0.5f });
}

bool readsNoMoreThanFrameHas()
{
    // A header claiming more samples than there are.
    std::string frame = AudioFrame(TciStream::RX_AUDIO, 0, 1, { 0.5f, 0.5f });
    uint32_t length = 100;
    memcpy(&frame[5 * sizeof(uint32_t)], &length, sizeof(length));

    TciStream stream;
    return TciStream::Parse(frame, stream) && stream.samples.size() == 2 &&
        !TciStream::Parse(std::string(10, '\0'), stream);
}

//-------------------------------------------------------------------------
// Receiving
//-------------------------------------------------------------------------

bool startsAndStopsAudio()
{
    FakeTciServer server;
    Device input(server, IAudioEngine::AUDIO_ENGINE_IN);
    input.device.start();
    if (!server.acceptAndInit() || !ExpectAudioStart(server, 0) || !input.device.isRunning()) return false;

    return input.stopAndClose() && !input.device.isRunning();
}

bool passesOnReceivedAudio()
{
    FakeTciServer server;
    Device input(server, IAudioEngine::AUDIO_ENGINE_IN, 1);
    input.device.start();
    if (!server.acceptAndInit() || !ExpectAudioStart(server, 1)) return false;

    // Another transceiver's audio, then ours (stereo: only the first
    // channel's taken).
    server.sendBinary(AudioFrame(TciStream::RX_AUDIO, 0, 1, { 0.1f, 0.1f }));
    server.sendBinary(AudioFrame(TciStream::RX_AUDIO, 1, 2, { 0.5f, 0.9f, -0.5f, 0.9f, 0.25f, 0.9f }));
    if (!WaitUntil([&]() { return input.data.numReceived() >= 3; })) return false;

    std::unique_lock<SpinLock> lk(input.data.mtx);
    if (input.data.received != std::vector<short>({ 16384, -16384, 8192 }))
    {
        std::cout << "[received";
        for (auto sample : input.data.received) std::cout << " " << sample;
        std::cout << "] ";
        return false;
    }
    return true;
}

bool reportsLostConnection()
{
    FakeTciServer server;
    Device input(server, IAudioEngine::AUDIO_ENGINE_IN);
    input.device.start();
    if (!server.acceptAndInit() || !ExpectAudioStart(server, 0)) return false;

    server.closeClient();
    if (!WaitUntil([&]() { return input.data.hasError(); })) return false;

    // As TciSession says it, which is what the GUI looks up to translate.
    auto error = input.data.firstError();
    if (error != "The connection to the TCI server was lost.")
    {
        std::cout << "[error: " << error << "] ";
        return false;
    }
    return true;
}

//-------------------------------------------------------------------------
// Transmitting
//-------------------------------------------------------------------------

bool answersRequestsForAudio()
{
    FakeTciServer server;
    Device output(server, IAudioEngine::AUDIO_ENGINE_OUT);
    output.device.start();
    if (!server.acceptAndInit() || !ExpectAudioStart(server, 0)) return false;

    // Asked for 300 samples of each of two channels (600 in all).
    server.sendBinary(ChronoFrame(0, 2, 600));
    std::string reply;
    TciStream stream;
    if (!server.expectBinary(reply) || !TciStream::Parse(reply, stream)) return false;

    if (stream.type != TciStream::TX_AUDIO || stream.receiver != 0 || stream.sampleRate != 48000 ||
        stream.format != TciStream::FLOAT32 || stream.channels != 2 || stream.length != 600 ||
        stream.samples.size() != 600)
    {
        std::cout << "[type " << stream.type << ", channels " << stream.channels << ", length " << stream.length << "] ";
        return false;
    }

    // The application's audio, the same in both channels, one sample after
    // another.
    for (size_t index = 0; index + 1 < 300; index++)
    {
        float left = stream.samples[index * 2];
        float right = stream.samples[index * 2 + 1];
        float nextLeft = stream.samples[index * 2 + 2];
        auto step = (std::lround((nextLeft - left) * 32768.0f) + RAMP_LENGTH) % RAMP_LENGTH;
        if (left != right || step != 1)
        {
            std::cout << "[sample " << index << ": " << left * 32768 << "/" << right * 32768 << " then " << nextLeft * 32768 << "] ";
            return false;
        }
    }
    return true;
}

bool takesAudioWhenNotAskedFor()
{
    // As a sound card plays it, so the application's audio doesn't pile up.
    FakeTciServer server;
    Device output(server, IAudioEngine::AUDIO_ENGINE_OUT);
    output.device.start();
    if (!server.acceptAndInit() || !ExpectAudioStart(server, 0)) return false;

    std::this_thread::sleep_for(300ms);
    std::unique_lock<SpinLock> lk(output.data.mtx);
    // About 14400 samples' worth in 300 ms, at 48 kHz.
    int taken = output.data.numPlayed;
    if (taken < 4800 || taken > 24000)
    {
        std::cout << "[took " << taken << " samples] ";
        return false;
    }
    return true;
}

bool keysWithTciAsSource()
{
    FakeTciServer server;
    NeverReused<TciRigController> controller("127.0.0.1", server.port());
    controller->connect();
    if (!server.acceptAndInit() || !WaitUntil([&]() { return controller->isConnected(); })) return false;

    // Without a TCI output, the radio's usual audio input is used.
    controller->ptt(true);
    if (!server.expectCommand("trx:0,true;")) return false;
    controller->ptt(false);
    if (!server.expectCommand("trx:0,false;")) return false;

    Device output(server, IAudioEngine::AUDIO_ENGINE_OUT);
    output.device.start();
    if (!ExpectAudioStart(server, 0)) return false;

    controller->ptt(true);
    if (!server.expectCommand("trx:0,true,tci;")) return false;
    controller->ptt(false);
    if (!server.expectCommand("trx:0,false;")) return false;

    // Not once it's gone; the connection stays up for rig control.
    output.device.stop();
    if (!server.expectCommand("audio_stop:0;")) return false;
    controller->ptt(true);
    return server.expectCommand("trx:0,true;");
}

bool sharesConnectionBetweenInputAndOutput()
{
    FakeTciServer server;
    Device input(server, IAudioEngine::AUDIO_ENGINE_IN);
    Device output(server, IAudioEngine::AUDIO_ENGINE_OUT);
    input.device.start();
    if (!server.acceptAndInit() || !ExpectAudioStart(server, 0)) return false;

    // Audio's already been asked for; it isn't again.
    output.device.start();
    if (!server.sendsNothingFor(300)) return false;

    // Both work over the one connection.
    server.sendBinary(AudioFrame(TciStream::RX_AUDIO, 0, 1, { 0.5f }));
    server.sendBinary(ChronoFrame(0, 1, 100));
    std::string reply;
    if (!server.expectBinary(reply) || !WaitUntil([&]() { return input.data.numReceived() == 1; })) return false;

    // Audio's stopped once neither wants it.
    input.device.stop();
    if (!server.sendsNothingFor(300)) return false;
    return output.stopAndClose();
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

    executeTestCase("readsAndWritesFrames", readsAndWritesFrames);
    executeTestCase("readsIntegerFormats", readsIntegerFormats);
    executeTestCase("readsNoMoreThanFrameHas", readsNoMoreThanFrameHas);
    executeTestCase("startsAndStopsAudio", startsAndStopsAudio);
    executeTestCase("passesOnReceivedAudio", passesOnReceivedAudio);
    executeTestCase("reportsLostConnection", reportsLostConnection);
    executeTestCase("answersRequestsForAudio", answersRequestsForAudio);
    executeTestCase("takesAudioWhenNotAskedFor", takesAudioWhenNotAskedFor);
    executeTestCase("keysWithTciAsSource", keysWithTciAsSource);
    executeTestCase("sharesConnectionBetweenInputAndOutput", sharesConnectionBetweenInputAndOutput);
    return testResult();
}
