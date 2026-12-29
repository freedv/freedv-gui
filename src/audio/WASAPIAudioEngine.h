//=========================================================================
// Name:            WASAPIAudioEngine.h
// Purpose:         Defines the main interface to the Windows audio system.
//
// Authors:         Mooneer Salem
// License:
//
//  All rights reserved.
//
//  This program is free software; you can redistribute it and/or modify
//  it under the terms of the GNU Lesser General Public License version 2.1,
//  as published by the Free Software Foundation.  This program is
//  distributed in the hope that it will be useful, but WITHOUT ANY
//  WARRANTY; without even the implied warranty of MERCHANTABILITY or
//  FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
//  License for more details.
//
//  You should have received a copy of the GNU Lesser General Public License
//  along with this program; if not, see <http://www.gnu.org/licenses/>.
//
//=========================================================================

#ifndef WASAPI_AUDIO_ENGINE_H
#define WASAPI_AUDIO_ENGINE_H

#include <memory>
#include <string>
#include <vector>
#include <functional>
#include <initguid.h>
#include <mmdeviceapi.h>
#include "Win32COMObject.h"
#include "Win32COMPointer.h"
#include "IAudioEngine.h"

class WASAPIAudioEngine : public Win32COMObject, public IAudioEngine
{
public:
    WASAPIAudioEngine();
    virtual ~WASAPIAudioEngine();

    virtual void start() override;
    virtual void stop() override;
    virtual std::vector<AudioDeviceSpecification> getAudioDeviceList(AudioDirection direction) override;
    virtual AudioDeviceSpecification getDefaultAudioDevice(AudioDirection direction) override;
    virtual std::shared_ptr<IAudioDevice> getAudioDevice(wxString deviceName, AudioDirection direction, int sampleRate, int numChannels) override;
    virtual std::vector<int> getSupportedSampleRates(wxString deviceName, AudioDirection direction) override;
    
protected:
    // Makes the device enumerator that start() asks for devices. Called on
    // the engine's COM thread. Tests replace it with one that stands in for
    // the PC's devices (for example, a PC with no microphone).
    virtual HRESULT createDeviceEnumerator_(IMMDeviceEnumerator** enumerator);

private:
    ComPtr<IMMDeviceEnumerator> devEnumerator_;
    ComPtr<IMMDeviceCollection> inputDeviceList_;
    ComPtr<IMMDeviceCollection> outputDeviceList_;
    
    std::vector<AudioDeviceSpecification> cachedInputDeviceList_;
    std::vector<AudioDeviceSpecification> cachedOutputDeviceList_;

    AudioDeviceSpecification getDeviceSpecification_(ComPtr<IMMDevice> device);
    std::string getUTF8String_(LPWSTR str);
};

#endif // WASAPI_AUDIO_ENGINE_H
