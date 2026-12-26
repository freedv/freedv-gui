//=========================================================================
// Name:            TciAudioEngine.cpp
// Purpose:         Adds TCI audio to the system's audio devices.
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

#include "TciAudioEngine.h"
#include "TciAudioDevice.h"

namespace
{

// Some number that isn't -1 (which marks a device as invalid).
constexpr int TCI_DEVICE_ID = 0x7c1;

}

const char* const TciAudioEngine::DEVICE_NAME = "TCI";

std::mutex TciAudioEngine::ServerMutex_;
TciAudioEngine::Server TciAudioEngine::Server_;

TciAudioEngine::TciAudioEngine(std::shared_ptr<IAudioEngine> systemEngine)
    : systemEngine_(std::move(systemEngine))
{
    // The system engine's errors are reported as this one's.
    systemEngine_->setOnEngineError([this](IAudioEngine&, std::string const& error, void*) {
        reportEngineError(error);
    }, nullptr);
}

TciAudioEngine::~TciAudioEngine()
{
    systemEngine_->setOnEngineError(nullptr, nullptr);
}

void TciAudioEngine::SetServer(bool enabled, std::string const& host, int port, int trx)
{
    std::unique_lock<std::mutex> lk(ServerMutex_);
    Server_.enabled = enabled;
    Server_.host = host;
    Server_.port = port;
    Server_.trx = trx;
}

TciAudioEngine::Server TciAudioEngine::GetServer_()
{
    std::unique_lock<std::mutex> lk(ServerMutex_);
    return Server_;
}

void TciAudioEngine::start()
{
    systemEngine_->start();
}

void TciAudioEngine::stop()
{
    systemEngine_->stop();
}

std::vector<AudioDeviceSpecification> TciAudioEngine::getAudioDeviceList(AudioDirection direction)
{
    auto result = systemEngine_->getAudioDeviceList(direction);
    if (GetServer_().enabled)
    {
        AudioDeviceSpecification device = AudioDeviceSpecification::GetInvalidDevice();
        device.deviceId = TCI_DEVICE_ID;
        device.name = DEVICE_NAME;
        device.cardName = DEVICE_NAME;
        device.apiName = "TCI";
        device.defaultSampleRate = TciSession::AUDIO_SAMPLE_RATE;
        device.minChannels = 1;
        device.maxChannels = 1;
        result.push_back(device);
    }
    return result;
}

AudioDeviceSpecification TciAudioEngine::getDefaultAudioDevice(AudioDirection direction)
{
    return systemEngine_->getDefaultAudioDevice(direction);
}

std::shared_ptr<IAudioDevice> TciAudioEngine::getAudioDevice(wxString deviceName, AudioDirection direction, int sampleRate, int numChannels)
{
    auto server = GetServer_();
    if (server.enabled && deviceName == DEVICE_NAME)
    {
        // Always at the rate TCI is asked for, in mono.
        return std::make_shared<TciAudioDevice>(server.host, server.port, server.trx, direction);
    }
    return systemEngine_->getAudioDevice(deviceName, direction, sampleRate, numChannels);
}

std::vector<int> TciAudioEngine::getSupportedSampleRates(wxString deviceName, AudioDirection direction)
{
    if (GetServer_().enabled && deviceName == DEVICE_NAME)
    {
        return { TciSession::AUDIO_SAMPLE_RATE };
    }
    return systemEngine_->getSupportedSampleRates(deviceName, direction);
}
