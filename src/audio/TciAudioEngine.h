//=========================================================================
// Name:            TciAudioEngine.h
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

#ifndef TCI_AUDIO_ENGINE_H
#define TCI_AUDIO_ENGINE_H

#include <memory>
#include <mutex>
#include <string>

#include "IAudioEngine.h"

// The system's audio engine, with one more device, input and output, while
// TCI is set up: the audio of the radio controlled through TCI (see
// TciAudioDevice). Everything else is the system engine's.
class TciAudioEngine : public IAudioEngine
{
public:
    // The name the TCI device goes by.
    static const char* const DEVICE_NAME;

    explicit TciAudioEngine(std::shared_ptr<IAudioEngine> systemEngine);
    virtual ~TciAudioEngine();

    TciAudioEngine(TciAudioEngine const&) = delete;
    TciAudioEngine& operator=(TciAudioEngine const&) = delete;

    // The TCI server and transceiver whose audio the TCI device is; there's
    // no TCI device unless enabled. Can be called from any thread; devices
    // already made aren't affected.
    static void SetServer(bool enabled, std::string const& host, int port, int trx);

    virtual void start() override;
    virtual void stop() override;
    virtual std::vector<AudioDeviceSpecification> getAudioDeviceList(AudioDirection direction) override;
    virtual AudioDeviceSpecification getDefaultAudioDevice(AudioDirection direction) override;
    virtual std::shared_ptr<IAudioDevice> getAudioDevice(wxString deviceName, AudioDirection direction, int sampleRate, int numChannels) override;
    virtual std::vector<int> getSupportedSampleRates(wxString deviceName, AudioDirection direction) override;

private:
    struct Server
    {
        bool enabled = false;
        std::string host;
        int port = 0;
        int trx = 0;
    };

    static std::mutex ServerMutex_;
    static Server Server_;

    std::shared_ptr<IAudioEngine> systemEngine_;

    static Server GetServer_();
};

#endif // TCI_AUDIO_ENGINE_H
