#include <atomic>
#include <iostream>
#include <string>

#include <wx/init.h>

#include "../WASAPIAudioEngine.h"
#include "../../test/UnitTestCommon.h"

// On a PC with no active recording device (no microphone plugged in, for
// example), Windows has no default input and says so with "not found". That
// isn't an audio engine error: FreeDV used to show one at startup for it
// (PR #1728). These tests stand in for Windows' list of devices, so they
// don't depend on what the PC running them has.

namespace {

// Starts out held once, by whoever made it; deleted on the last Release().
class RefCounted
{
protected:
    virtual ~RefCounted() = default;

    ULONG addRef_() { return refs_.fetch_add(1) + 1; }
    ULONG release_()
    {
        ULONG left = refs_.fetch_sub(1) - 1;
        if (left == 0)
        {
            delete this;
        }
        return left;
    }

private:
    std::atomic<ULONG> refs_{1};
};

// A list of devices with nothing in it.
class EmptyDeviceCollection : public IMMDeviceCollection, private RefCounted
{
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override
    {
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, __uuidof(IMMDeviceCollection)))
        {
            *object = static_cast<IMMDeviceCollection*>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return addRef_(); }
    ULONG STDMETHODCALLTYPE Release() override { return release_(); }

    HRESULT STDMETHODCALLTYPE GetCount(UINT* count) override
    {
        *count = 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Item(UINT, IMMDevice** device) override
    {
        *device = nullptr;
        return E_INVALIDARG;
    }
};

// Windows' device enumerator on a PC with no devices: the lists are empty,
// and asking for a default device gets the answer the test sets.
class NoDevicesEnumerator : public IMMDeviceEnumerator, private RefCounted
{
public:
    NoDevicesEnumerator(HRESULT defaultDeviceResult, std::atomic<int>* defaultDeviceAsks)
        : defaultDeviceResult_(defaultDeviceResult)
        , defaultDeviceAsks_(defaultDeviceAsks)
    {
        // empty
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override
    {
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, __uuidof(IMMDeviceEnumerator)))
        {
            *object = static_cast<IMMDeviceEnumerator*>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return addRef_(); }
    ULONG STDMETHODCALLTYPE Release() override { return release_(); }

    HRESULT STDMETHODCALLTYPE EnumAudioEndpoints(EDataFlow, DWORD, IMMDeviceCollection** devices) override
    {
        *devices = new EmptyDeviceCollection();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDefaultAudioEndpoint(EDataFlow, ERole, IMMDevice** endpoint) override
    {
        defaultDeviceAsks_->fetch_add(1);
        *endpoint = nullptr;
        return defaultDeviceResult_;
    }
    HRESULT STDMETHODCALLTYPE GetDevice(LPCWSTR, IMMDevice** device) override
    {
        *device = nullptr;
        return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    }
    HRESULT STDMETHODCALLTYPE RegisterEndpointNotificationCallback(IMMNotificationClient*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE UnregisterEndpointNotificationCallback(IMMNotificationClient*) override { return S_OK; }

private:
    HRESULT defaultDeviceResult_;
    std::atomic<int>* defaultDeviceAsks_;
};

// The real engine, but asking the stand-in above for devices.
class NoDevicesEngine : public WASAPIAudioEngine
{
public:
    explicit NoDevicesEngine(HRESULT defaultDeviceResult)
        : defaultDeviceResult_(defaultDeviceResult)
    {
        setOnEngineError([](IAudioEngine&, std::string error, void* state) {
            auto engine = static_cast<NoDevicesEngine*>(state);
            engine->errors.fetch_add(1);
            std::cout << "[engine error: " << error << "] ";
        }, this);
    }

    ~NoDevicesEngine() override
    {
        setOnEngineError(nullptr, nullptr);
    }

    std::atomic<int> errors{0};
    std::atomic<int> defaultDeviceAsks{0};

protected:
    HRESULT createDeviceEnumerator_(IMMDeviceEnumerator** enumerator) override
    {
        *enumerator = new NoDevicesEnumerator(defaultDeviceResult_, &defaultDeviceAsks);
        return S_OK;
    }

private:
    HRESULT defaultDeviceResult_;
};

// Asks for the default device in one direction, and checks what came back
// and how many engine errors were reported for it.
bool askForDefault(HRESULT defaultDeviceResult, IAudioEngine::AudioDirection direction, int expectedErrors)
{
    NoDevicesEngine engine(defaultDeviceResult);
    engine.start();

    auto device = engine.getDefaultAudioDevice(direction);

    if (engine.defaultDeviceAsks.load() != 1)
    {
        // Otherwise the test isn't checking anything.
        std::cout << "[Windows was asked for the default device " << engine.defaultDeviceAsks.load() << " times, not once] ";
        return false;
    }
    if (device.isValid())
    {
        std::cout << "[got a default device: " << device.name.ToUTF8() << "] ";
        return false;
    }
    if (engine.errors.load() != expectedErrors)
    {
        std::cout << "[" << engine.errors.load() << " engine errors, expected " << expectedErrors << "] ";
        return false;
    }
    return true;
}

// No microphone: no default input, and no error.
bool noDefaultInputIsNotAnEngineError()
{
    return askForDefault(HRESULT_FROM_WIN32(ERROR_NOT_FOUND), IAudioEngine::AUDIO_ENGINE_IN, 0);
}

// The same with no speakers.
bool noDefaultOutputIsNotAnEngineError()
{
    return askForDefault(HRESULT_FROM_WIN32(ERROR_NOT_FOUND), IAudioEngine::AUDIO_ENGINE_OUT, 0);
}

// Any other failure to get the default device is still reported.
bool otherFailuresAreStillReported()
{
    return askForDefault(E_FAIL, IAudioEngine::AUDIO_ENGINE_IN, 1);
}

} // namespace

int main()
{
    wxInitializer initializer;
    if (!initializer.IsOk())
    {
        std::cout << "Could not initialize wxWidgets" << std::endl;
        return -1;
    }

    executeTestCase("noDefaultInputIsNotAnEngineError", noDefaultInputIsNotAnEngineError);
    executeTestCase("noDefaultOutputIsNotAnEngineError", noDefaultOutputIsNotAnEngineError);
    executeTestCase("otherFailuresAreStillReported", otherFailuresAreStillReported);

    return testResult();
}
