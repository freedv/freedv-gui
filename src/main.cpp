//==========================================================================
// Name:            main.cpp
//
// Purpose:         FreeDV main()
// Created:         Apr. 9, 2012
// Authors:         David Rowe, David Witten
//
// License:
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
//==========================================================================

#include <csignal>
#include <algorithm>
#include <inttypes.h>
#include <time.h>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <vector>
#include <deque>
#include <random>
#include <chrono>
#include <climits>
#include <mutex>
#include <wx/cmdline.h>
#include <wx/stdpaths.h>
#include <wx/uiaction.h>
#include <wx/translation.h>
#include <wx/filename.h>

#if wxCHECK_VERSION(3,2,0)
#include <wx/uilocale.h>
#endif // wxCHECK_VERSION(3,2,0)

#include "defines.h"
#include "git_version.h"
#include "build_date.h"
#include "main.h"
#include "os/os_interface.h"
#include "freedv_interface.h"
#if defined(ENABLE_TEST_AGENT)
#include "test_agent.h"

// Set by the test agent's hold_on_off, so that a GUI test can act while
// Start or Stop Modem is still being carried out: the worker waits here
// while it's set (for 30 seconds at most, so that a test that forgets to
// let go doesn't hang FreeDV).
std::atomic<bool> g_testAgentHoldOnOff(false);

static void waitWhileTestAgentHoldsOnOff_()
{
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (g_testAgentHoldOnOff.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}
#endif // defined(ENABLE_TEST_AGENT)
#include "audio/AudioEngineFactory.h"
#include "audio/TciAudioEngine.h"
#include "pipeline/TxRxThread.h"
#include "reporting/pskreporter.h"
#include "reporting/FreeDVReporter.h"
#include "reporting/CsvReporter.h"
#include "reporting/UdpReporter.h"

#include "logging/WSJTXNetworkLogger.h"

#include "gui/controls/plot_samples.h"
#include "gui/dialogs/dlg_options.h"
#include "gui/dialogs/dlg_setup_wizard.h"
#include "gui/dialogs/dlg_filter.h"
#include "gui/dialogs/freedv_reporter.h"
#include "gui/util/Callsign.h"
#include "gui/util/WindowPlacement.h"
#include "gui/util/WindowPositionRestore.h"
#include "gui/util/TabLayoutSerializer.h"

#include "util/logging/ulog.h"
#include "util/audio_spin_mutex.h"

#if defined(__WXGTK__) && defined(HAS_GTK3)
#include <gtk/gtk.h>
#endif // defined(__WXGTK__) && defined(HAS_GTK3)

#include "rade_api.h"

using namespace std::chrono_literals;
using namespace std::placeholders;

#define wxUSE_FILEDLG   1
#define wxUSE_LIBPNG    1
#define wxUSE_LIBJPEG   1
#define wxUSE_GIF       1
#define wxUSE_PCX       1
#define wxUSE_LIBTIFF   1

//-------------------------------------------------------------------
// Bunch of globals used for communication with sound card call
// back functions
// ------------------------------------------------------------------

// freedv states
int                 g_Nc;

FreeDVInterface     freedvInterface;
std::shared_ptr<TxRxThread> m_txThread;
std::shared_ptr<TxRxThread> m_rxThread;
float               g_pwr_scale;
int                 g_clip;

// test Frames
int                 g_testFrames;
int                 g_test_frame_sync_state;
int                 g_test_frame_count;
std::atomic<int>    g_resyncs;
float               g_sig_pwr_av = 0.0;
short              *g_error_hist, *g_error_histn;
std::atomic<float>    g_tone_phase;

// time averaged magnitude spectrum used for waterfall and spectrum display
GenericFIFO<float>  g_avmag(MODEM_STATS_NSPEC * 10 / DT); // 1s worth
float               g_avmag_waterfall[MODEM_STATS_NSPEC];
float               g_avmag_spectrum[MODEM_STATS_NSPEC];

// TX level for attenuation
int g_txLevel = 0;
std::atomic<float> g_txLevelScale;
int g_tuneLevel = 0;
std::atomic<float> g_tuneLevelScale;

// GUI controls that affect rx and tx processes
std::atomic<int>    g_analog;
std::atomic<bool>   g_tx;
float g_snr;
std::atomic<bool>  g_half_duplex;
std::atomic<bool>  g_voice_keyer_tx;
std::atomic<bool>  g_agcEnabled;
std::atomic<float> g_agcAppliedGainDb;

// In half duplex, RX (including the waterfall/spectrum) stays muted until this
// steady_clock time (in ns) after TX ends, so that we don't display or decode
// audio from the radio while it's still transmitting. See
// MainFrame::onRigPttChange_().
std::atomic<int64_t> g_rxMutedUntilNs(0);
std::atomic<int64_t> g_rxInputLatencyUs(0);

// Copies of configuration values read by the audio threads. The configuration
// elements themselves aren't thread-safe, so the UI thread must update these
// whenever the corresponding setting changes.
std::atomic<bool>  g_monitorTxAudio;
std::atomic<bool>  g_monitorVoiceKeyerAudio;
std::atomic<float> g_monitorTxAudioVol;
std::atomic<float> g_monitorVoiceKeyerAudioVol;
std::atomic<int>   g_noiseSNR;
std::atomic<bool>  g_noiseReductionEnabled;

std::atomic<bool>  g_bwExpandEnabled;

// tx/rx processing states
std::atomic<int>                 g_State, g_prev_State;
paCallBackData     *g_rxUserdata;
std::atomic<int>                 g_dump_fifo_state;
time_t              g_sync_time;

// FIFOs used for plotting waveforms
constexpr int PLOT_BUF_MULTIPLIER=8;
GenericFIFO<short>  g_plotDemodInFifo(PLOT_BUF_MULTIPLIER*WAVEFORM_PLOT_BUF);
GenericFIFO<short>  g_plotSpeechOutFifo(PLOT_BUF_MULTIPLIER*WAVEFORM_PLOT_BUF);
GenericFIFO<short>  g_plotSpeechInFifoAfterAGC(PLOT_BUF_MULTIPLIER*WAVEFORM_PLOT_BUF);

// Raw mic samples for the TX level meter, written directly from the sound
// card callback (OnTxInAudioData_()) alongside the TX pipeline's own input.
GenericFIFO<short>  g_levelMeterTxRawFifo(8*LEVEL_METER_TX_RAW_BUF_MAX);
// The same for a file played in place of the mic (e.g. the voice keyer),
// written by the TX pipeline as the file is read.
GenericFIFO<short>  g_levelMeterTxVkFifo(8*LEVEL_METER_TX_RAW_BUF_MAX);

// Soundcard config
std::atomic<int>         g_nSoundCards;

// PortAudio over/underflow counters

std::atomic<int>    g_infifo1_full;
std::atomic<int>    g_outfifo1_empty;
std::atomic<int>    g_outfifo1_emptyWhileTransmitting; // ...the times that mattered
std::atomic<int>    g_infifo2_full;
std::atomic<int>    g_outfifo2_empty;
// Input-side starvation: incremented when TxRxThread couldn't read a full
// frame from infifo1/infifo2 because too few samples had arrived yet, i.e.
// the demodulator/mic-encode path -- not just the speaker/radio output --
// went hungry for real-time data.
std::atomic<int>    g_infifo1_empty;
std::atomic<int>    g_infifo2_empty;
std::atomic<int>    g_AEstatus1[4];
std::atomic<int>    g_AEstatus2[4];

// playing and recording from sound files

extern std::atomic<SNDFILE*> g_sfPlayFile;
extern std::unique_ptr<VoiceKeyerMemoryReader> g_sfPlayFileReader;
extern std::atomic<bool>                g_playFileToMicIn;
extern std::atomic<bool>   g_loopPlayFileToMicIn;
extern int                 g_playFileToMicInEventId;

extern std::atomic<SNDFILE*> g_sfRecFile;
extern std::atomic<bool>     g_recFileFromRadio;
extern std::atomic<unsigned int> g_recFromRadioSamples;
extern int                 g_recFileFromRadioEventId;
extern int                 g_recFileFromDecoderEventId;

extern std::atomic<SNDFILE*> g_sfPlayFileFromRadio;
extern std::atomic<bool>                g_playFileFromRadio;
extern std::atomic<int>    g_sfFs;
extern std::atomic<int>    g_sfTxFs;
extern std::atomic<bool>   g_loopPlayFileFromRadio;
extern int                 g_playFileFromRadioEventId;

extern std::atomic<SNDFILE*>            g_sfRecFileFromModulator;
extern std::atomic<bool>                g_recFileFromModulator;
extern int                 g_recFileFromModulatorEventId;

extern std::atomic<SNDFILE*> g_sfRecMicFile;
extern std::atomic<bool>   g_recFileFromMic;
extern std::atomic<bool>   g_recVoiceKeyerFile;

extern std::atomic<SNDFILE*> g_sfRecDecoderFile;
extern std::atomic<bool>     g_recFileFromDecoder;

wxWindow           *g_parent;

// Click to tune rx and tx frequency offset states
std::atomic<float>  g_RxFreqOffsetHz;
std::atomic<float>  g_TxFreqOffsetHz;

// Mutex to protect data shared between non-RT audio processing threads and GUI.
wxMutex g_mutexProtectingCallbackData(wxMUTEX_RECURSIVE);

// Protects the lifetime of the SNDFILE handles read by PlaybackStep
// (g_sfPlayFile and g_sfPlayFileFromRadio). Kept separate from
// g_mutexProtectingCallbackData so that slow file reads/decodes on the
// playback thread can't stall the UI thread. If both are needed, take
// g_mutexProtectingCallbackData first.
std::mutex g_mutexProtectingPlayFiles;

// Protects the lifetime of the SNDFILE handles written by RecordStep
// (g_sfRecFile, g_sfRecFileFromModulator, g_sfRecDecoderFile and
// g_sfRecMicFile). Kept separate from g_mutexProtectingCallbackData so that
// slow writes on the recording thread can't stall the UI thread. If both
// are needed, take g_mutexProtectingCallbackData first.
std::mutex g_mutexProtectingRecordFiles;

// The rig controller and sound device handles are guarded by the mutexes
// behind the accessors declared at the end of main.h (defined in util.cpp,
// so the unit-test targets that link util.cpp also get them).

// End of TX state control
std::atomic<bool> endingTx;
extern std::atomic<bool> g_eoo_enqueued;

// Running state
std::atomic<bool> isModemRunning;

// Option test file to log samples

FILE *ftest;

// Config file management
wxConfigBase *pConfig = NULL;

// Name used for the separate state-store config object (distinct from the main
// app config so the last-used path is readable regardless of which backend is
// active).  On Windows this becomes HKCU\Software\CODEC2-Project\FreeDV-State;
// on macOS/Linux it becomes a file in the per-user config directory.
static const wxChar* const FREEDV_STATE_APP_NAME    = wxT("FreeDV-State");
static const wxChar* const FREEDV_VENDOR_NAME = wxT("CODEC2-Project");
static const wxChar* const LAST_USED_CONFIG_KEY     = wxT("/LastUsedConfigFile");

#if defined(ENABLE_TEST_AGENT) && defined(__WXMSW__)
// GUI tests (test/gui) keep FreeDV away from the registry, where its default
// configuration and the state above otherwise go on Windows, by giving a
// folder for them to be files in instead (as they are on Linux and macOS).
static wxString TestConfigFile_(const wxString& name)
{
    wxString folder;
    if (!wxGetEnv("FREEDV_TEST_CONFIG_DIR", &folder) || folder.IsEmpty())
    {
        return wxEmptyString;
    }
    return wxFileName(folder, name).GetFullPath();
}
#endif // defined(ENABLE_TEST_AGENT) && defined(__WXMSW__)

// Opens the default configuration: the one used when FreeDV isn't told which
// to use.
[[maybe_unused]] static wxConfigBase* CreateDefaultConfig_()
{
#if defined(ENABLE_TEST_AGENT) && defined(__WXMSW__)
    wxString testFile = TestConfigFile_(wxT("FreeDV.ini"));
    if (!testFile.IsEmpty())
    {
        return new wxFileConfig(wxT("FreeDV"), FREEDV_VENDOR_NAME, testFile, testFile, wxCONFIG_USE_LOCAL_FILE);
    }
#endif // defined(ENABLE_TEST_AGENT) && defined(__WXMSW__)
    return wxConfigBase::Create();
}

static std::unique_ptr<wxConfigBase> OpenStateConfig_()
{
#if defined(ENABLE_TEST_AGENT) && defined(__WXMSW__)
    wxString testFile = TestConfigFile_(wxT("FreeDV-State.ini"));
    if (!testFile.IsEmpty())
    {
        return std::make_unique<wxFileConfig>(FREEDV_STATE_APP_NAME, FREEDV_VENDOR_NAME, testFile, testFile, wxCONFIG_USE_LOCAL_FILE);
    }
#endif // defined(ENABLE_TEST_AGENT) && defined(__WXMSW__)
    return std::make_unique<wxConfig>(FREEDV_STATE_APP_NAME, FREEDV_VENDOR_NAME);
}

wxString getLastUsedConfigPath()
{
    auto stateConfig = OpenStateConfig_();
    wxString path;
    stateConfig->Read(LAST_USED_CONFIG_KEY, &path, wxEmptyString);
    return path;
}

void saveLastUsedConfigPath(const wxString& path)
{
    auto stateConfig = OpenStateConfig_();
    stateConfig->Write(LAST_USED_CONFIG_KEY, path);
    stateConfig->Flush();
}

void clearLastUsedConfigPath()
{
    auto stateConfig = OpenStateConfig_();
    stateConfig->Write(LAST_USED_CONFIG_KEY, wxEmptyString);
    stateConfig->Flush();
}

// Unit test management
wxString testName;
wxString utFreeDVMode;
wxString utTxFile;
wxString utTxOutFile;
wxString utRxFile;
wxString utRxOutFile;
std::string utTxFeatureFile;
std::string utRxFeatureFile;
long utTxTimeSeconds;
long utTxAttempts;

// GUI test management
long guiTestPort = 0;

// WxWidgets - initialize the application

IMPLEMENT_APP(MainApp);

std::mutex logMutex;
static void LogLockFunction_(bool lock, void *)
{
    if (lock)
    {
        logMutex.lock();
    }
    else
    {
        logMutex.unlock();
    }
}

// wxWidgets' default log target collects log messages into a modal message
// dialog, which blocks the main loop while it's open -- including at exit,
// where a message queued while windows are being torn down can keep that
// dialog (and thus the process) up forever. FreeDV surfaces log messages in
// its own log instead, so send wxWidgets' log messages there as well.
class UlogLogTarget : public wxLog
{
    void DoLogRecord(wxLogLevel level, const wxString& msg, const wxLogRecordInfo& /* info */) override
    {
        auto utf8 = msg.ToUTF8();
        const char* text = utf8.data();
        switch (level)
        {
            case wxLOG_Error:
                log_error("%s", text);
                break;
            case wxLOG_Warning:
                log_warn("%s", text);
                break;
            case wxLOG_Info:
            case wxLOG_Message:
                log_info("%s", text);
                break;
            default:
                log_debug("%s", text);
                break;
        }
    }
};

template<int soundCardId, bool isOut>
void MainFrame::handleAudioDeviceChange_(std::string const& newDeviceName)
{
    auto& audioConfig = wxGetApp().appConfiguration.audioConfiguration;
    ConfigurationDataElement<wxString>* deviceSetting = nullptr;
    wxString description;
    if constexpr (soundCardId == 1 && !isOut)
    {
        deviceSetting = &audioConfig.soundCard1In.deviceName;
        description = "Radio to FreeDV";
    }
    else if constexpr (soundCardId == 1 && isOut)
    {
        deviceSetting = &audioConfig.soundCard1Out.deviceName;
        description = (g_nSoundCards.load(std::memory_order_acquire) == 1) ? "FreeDV to Speaker" : "FreeDV to Radio";
    }
    else if constexpr (soundCardId == 2 && !isOut)
    {
        deviceSetting = &audioConfig.soundCard2In.deviceName;
        description = "Mic to FreeDV";
    }
    else
    {
        deviceSetting = &audioConfig.soundCard2Out.deviceName;
        description = "FreeDV to Speaker";
    }

    wxString oldDevName = deviceSetting->get();
    wxString devName = wxString::FromUTF8(newDeviceName.c_str());
    *deviceSetting = devName;
    wxGetApp().appConfiguration.save(pConfig);

    if (oldDevName == devName)
    {
        return;
    }

    // The sound server usually moves a stream because its device was
    // unplugged or failed (e.g. there wasn't enough USB bandwidth for it), so
    // the user is told rather than finding out the next time they transmit.
    // Tests don't stop for dialogs.
    if (testName != "")
    {
        return;
    }
    pendingAudioDeviceMoves_.push_back(wxString::Format("%s: now %s (was %s)", description, devName, oldDevName));
    if (!showingAudioDeviceMoves_ && !audioDeviceMovedTimer_.IsRunning())
    {
        audioDeviceMovedTimer_.StartOnce(1000);
    }
}

void MainFrame::onAudioDeviceMovedTimer_(wxTimerEvent&)
{
    if (pendingAudioDeviceMoves_.empty())
    {
        return;
    }

    std::vector<wxString> moves;
    moves.swap(pendingAudioDeviceMoves_);

    wxString message = "The sound server moved FreeDV's audio to other devices:\n\n";
    for (auto& move : moves)
    {
        message += move + "\n";
    }
    message += "\nThis usually means a device was unplugged or stopped working. "
        "FreeDV will use the new devices from now on. If you didn't expect this, "
        "check the devices in Tools > Audio Config.";

    // Moves while the dialog is open are shown after it's closed.
    showingAudioDeviceMoves_ = true;
    wxMessageBox(message, wxT("Audio Devices Moved"), wxOK | wxICON_WARNING, this);
    showingAudioDeviceMoves_ = false;

    if (!pendingAudioDeviceMoves_.empty())
    {
        audioDeviceMovedTimer_.StartOnce(1000);
    }
}

void MainApp::UnitTest_()
{
    SetThreadName("UnitTest");

    // List audio devices
    auto engine = AudioEngineFactory::GetAudioEngine();
    engine->start();
    for (auto& dev : engine->getAudioDeviceList(IAudioEngine::AUDIO_ENGINE_IN))
    {
        log_info("Input audio device: %s (ID %d, sample rate %d, valid channels: %d-%d)", (const char*)dev.name.ToUTF8(), dev.deviceId,  dev.defaultSampleRate, dev.minChannels, dev.maxChannels);
    }
    for (auto& dev : engine->getAudioDeviceList(IAudioEngine::AUDIO_ENGINE_OUT))
    {
        log_info("Output audio device: %s (ID %d, sample rate %d, valid channels: %d-%d)", (const char*)dev.name.ToUTF8(), dev.deviceId,  dev.defaultSampleRate, dev.minChannels, dev.maxChannels);
    }
    engine->stop();

    // Bring window to the front
    CallAfter([this]() {
        frame->Iconize(false);
        frame->SetFocus();
        frame->Raise();
        frame->Show(true);
    });
    
    // Wait 100ms for FreeDV to come to foreground
    std::this_thread::sleep_for(100ms);
    
    // Fire event to start FreeDV
    log_info("Firing start");
    CallAfter([this]() {
        frame->m_togBtnOnOff->SetValue(true);
        wxCommandEvent* onEvent = new wxCommandEvent(wxEVT_COMMAND_TOGGLEBUTTON_CLICKED, frame->m_togBtnOnOff->GetId());
        onEvent->SetEventObject(frame->m_togBtnOnOff);
        frame->OnTogBtnOnOff(*onEvent);
        delete onEvent;
        //QueueEvent(onEvent);
    });
    /*sim.MouseMove(frame->m_togBtnOnOff->GetScreenPosition());
    sim.MouseClick();*/
    
    // Wait for FreeDV to start
    while (!isModemRunning.load(std::memory_order_acquire))
    {
        std::this_thread::sleep_for(20ms);
    }
    std::this_thread::sleep_for(2s);
    
    // The loops below wait against the clock rather than counting their
    // sleeps: a sleep can last well past what's asked for (several times
    // over on some CI machines), so counting them stretches the waits out.
    constexpr auto MAX_TIME = 20min;
    if (testName == "tx")
    {
        if (utTxOutFile != "")
        {
            SF_INFO recSf;
            recSf.format     = SF_FORMAT_WAV | SF_FORMAT_PCM_16;
            recSf.channels   = 1;
            recSf.samplerate = RECORD_FILE_SAMPLE_RATE;

            g_sfRecFileFromModulator = sf_open((const char*)utTxOutFile.ToUTF8(), SFM_WRITE, &recSf);
            g_recFileFromModulator = true;
        }

        log_info("Transmitting %ld times", utTxAttempts);
        for (int numTimes = 0; numTimes < utTxAttempts; numTimes++)
        {
            // Fire event to begin TX
            //sim.MouseMove(frame->m_btnTogPTT->GetScreenPosition());
            //sim.MouseClick();
            
            if (utTxFile != "")
            {
                log_info("Using audio from file %s", (const char*)utTxFile.ToUTF8());
                
                // Transmit until file has finished playing
                SF_INFO     sfInfo;
                sfInfo.format = 0;
                g_sfPlayFile.store(sf_open((const char*)utTxFile.ToUTF8(), SFM_READ, &sfInfo), std::memory_order_release);
                g_sfTxFs.store(sfInfo.samplerate, std::memory_order_release);
                g_loopPlayFileToMicIn.store(false, std::memory_order_relaxed);
                g_playFileToMicIn.store(true, std::memory_order_release);

                log_info("Firing PTT");
                CallAfter([this]() {
                    frame->m_btnTogPTT->SetValue(true);
                    wxCommandEvent* txEvent = new wxCommandEvent(wxEVT_COMMAND_TOGGLEBUTTON_CLICKED, frame->m_btnTogPTT->GetId());
                    txEvent->SetEventObject(frame->m_btnTogPTT);
                    //QueueEvent(txEvent);
                    frame->OnTogBtnPTT(*txEvent);
                    delete txEvent;
                });

                auto giveUpAt = std::chrono::steady_clock::now() + MAX_TIME;
                while (g_playFileToMicIn.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < giveUpAt)
                {
                    std::this_thread::sleep_for(20ms);
                } 
            }
            else
            {
                log_info("Firing PTT");
                CallAfter([this]() {
                    frame->m_btnTogPTT->SetValue(true);
                    wxCommandEvent* txEvent = new wxCommandEvent(wxEVT_COMMAND_TOGGLEBUTTON_CLICKED, frame->m_btnTogPTT->GetId());
                    txEvent->SetEventObject(frame->m_btnTogPTT);
                    //QueueEvent(txEvent);
                    frame->OnTogBtnPTT(*txEvent);
                    delete txEvent;
                });

                // Transmit for user given time period (default 60 seconds)
                log_info("Sleeping for %ld seconds", utTxTimeSeconds);
                std::this_thread::sleep_for(std::chrono::seconds(utTxTimeSeconds));
            }
            
            // Stop transmitting
            log_info("Firing PTT");
            std::this_thread::sleep_for(1s);
            CallAfter([this]() {
                frame->m_btnTogPTT->SetValue(false);
                endingTx.store(true, std::memory_order_release);
                wxCommandEvent* rxEvent = new wxCommandEvent(wxEVT_COMMAND_TOGGLEBUTTON_CLICKED, frame->m_btnTogPTT->GetId());
                rxEvent->SetEventObject(frame->m_btnTogPTT);
                frame->OnTogBtnPTT(*rxEvent);
                delete rxEvent;
                //QueueEvent(rxEvent);
            });
            /*sim.MouseMove(frame->m_btnTogPTT->GetScreenPosition());
            sim.MouseClick();*/
            
            // Wait 5 seconds for FreeDV to stop. Add up to 500ms of additional
            // random delay to avoid mpp test failures.
            std::random_device rd;
            std::mt19937 gen(rd());
            std::uniform_int_distribution<> distrib(0, 500);
            std::this_thread::sleep_for(5s + std::chrono::milliseconds(distrib(gen)));
        }

        // Null out the handle (under the mutex RecordStep's drain takes
        // around sf_write_short) before closing it, so no pending drain can
        // write into a closed SNDFILE.
        SNDFILE* modulatorRecFile = NULL;
        {
            std::unique_lock<std::mutex> lkRecordFiles(g_mutexProtectingRecordFiles);
            g_recFileFromModulator = false;
            modulatorRecFile = g_sfRecFileFromModulator.exchange(NULL, std::memory_order_acq_rel);
            if (g_sfRecFile.load(std::memory_order_acquire) == modulatorRecFile)
            {
                g_sfRecFile.store(NULL, std::memory_order_release);
            }
        }
        if (modulatorRecFile != NULL)
        {
            sf_close(modulatorRecFile);
        }
    }
    else
    {
        if (utRxOutFile != "")
        {
            SF_INFO recSf;
            recSf.format     = SF_FORMAT_WAV | SF_FORMAT_PCM_16;
            recSf.channels   = 1;
            recSf.samplerate = RECORD_FILE_SAMPLE_RATE;

            g_sfRecDecoderFile.store(sf_open((const char*)utRxOutFile.ToUTF8(), SFM_WRITE, &recSf), std::memory_order_release);
            g_recFileFromDecoder.store(true, std::memory_order_release);
        }

        if (utRxFile != "")
        {
            // Receive until file has finished playing
            SF_INFO     sfInfo;
            sfInfo.format = 0;
            g_sfPlayFileFromRadio.store(sf_open((const char*)utRxFile.ToUTF8(), SFM_READ, &sfInfo), std::memory_order_release);
            g_sfFs.store(sfInfo.samplerate, std::memory_order_release);
            g_loopPlayFileFromRadio.store(false, std::memory_order_relaxed);
            g_playFileFromRadio.store(true, std::memory_order_release);

            auto sync = 0;
            auto giveUpAt = std::chrono::steady_clock::now() + MAX_TIME;
            while (g_playFileFromRadio.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < giveUpAt)
            {
                std::this_thread::sleep_for(20ms);
                auto newSync = freedvInterface.getSync();
                if (newSync != sync)
                {
                    log_info("Sync changed from %d to %d", sync, newSync);
                    sync = newSync;
                }
            }
        }
        else
        {
            // Receive for txtime seconds
            auto sync = 0;
            auto stopAt = std::chrono::steady_clock::now() + std::chrono::seconds(utTxTimeSeconds);
            while (std::chrono::steady_clock::now() < stopAt)
            {
                std::this_thread::sleep_for(20ms);
                auto newSync = freedvInterface.getSync();
                if (newSync != sync)
                {
                    log_info("Sync changed from %d to %d", sync, newSync);
                    sync = newSync;
                }
            } 
        }

        // Same drain-safe close as the modulator record file above.
        SNDFILE* decoderRecFile = NULL;
        {
            std::unique_lock<std::mutex> lkRecordFiles(g_mutexProtectingRecordFiles);
            g_recFileFromDecoder.store(false, std::memory_order_release);
            decoderRecFile = g_sfRecDecoderFile.exchange(NULL, std::memory_order_acq_rel);
        }
        if (decoderRecFile != NULL)
        {
            sf_close(decoderRecFile);
        }
    }
    
    // Wait a second to make sure we're not doing any more processing
    std::this_thread::sleep_for(1000ms);
 
    // Report CoreAudio/PortAudio-detected under/overflow counts before we
    // tear anything down -- these reflect the audio subsystem's own view of
    // whether our real-time threads got samples to it on time, as opposed to
    // our internal FIFO-empty counters which only see the symptom.
    log_info("Audio1: inUnderflow: %d inOverflow: %d outUnderflow: %d outOverflow: %d", g_AEstatus1[0].load(std::memory_order_relaxed), g_AEstatus1[1].load(std::memory_order_relaxed), g_AEstatus1[2].load(std::memory_order_relaxed), g_AEstatus1[3].load(std::memory_order_relaxed));
    log_info("Audio2: inUnderflow: %d inOverflow: %d outUnderflow: %d outOverflow: %d", g_AEstatus2[0].load(std::memory_order_relaxed), g_AEstatus2[1].load(std::memory_order_relaxed), g_AEstatus2[2].load(std::memory_order_relaxed), g_AEstatus2[3].load(std::memory_order_relaxed));
    // (The full/empty FIFO counts are in "Sound card FIFOs" below.)
    log_info("Input FIFOs ran short: radio in %d times, mic in %d times", g_infifo1_empty.load(std::memory_order_relaxed), g_infifo2_empty.load(std::memory_order_relaxed));

    // What the sound cards went through, for telling a failure that started
    // there from one that didn't. (Only the radio's output going short while
    // transmitting is of any account: otherwise there's nothing to send it.
    // Likewise the microphone's input overflowing while receiving, when
    // nothing's taking it.)
    log_info(
        "Sound card FIFOs: radio out short %d times while transmitting, radio in overflowed %d times, "
        "mic in overflowed %d times, speaker out short %d times",
        g_outfifo1_emptyWhileTransmitting.load(std::memory_order_relaxed), g_infifo1_full.load(std::memory_order_relaxed),
        g_infifo2_full.load(std::memory_order_relaxed), g_outfifo2_empty.load(std::memory_order_relaxed));

    // Fire event to stop FreeDV
    log_info("Firing stop");
    CallAfter([this]() {
        wxCommandEvent* offEvent = new wxCommandEvent(wxEVT_COMMAND_TOGGLEBUTTON_CLICKED, frame->m_togBtnOnOff->GetId());
        offEvent->SetEventObject(frame->m_togBtnOnOff);
        frame->m_togBtnOnOff->SetValue(false);
        //QueueEvent(offEvent);
        frame->OnTogBtnOnOff(*offEvent);
        delete offEvent;
    });
    //sim.MouseMove(frame->m_togBtnOnOff->GetScreenPosition());
    //sim.MouseClick();
    
    // Wait 5 seconds for FreeDV to stop
    std::this_thread::sleep_for(5s);
    
    if (frame->m_reporterDialog)
    {
        // Force deletion of FreeDV Reporter linkage to avoid spurious asan errors.
        CallAfter([this]() {
            frame->m_reporterDialog->setReporter(nullptr);
            wxGetApp().SafeYield(nullptr, false); // make sure we handle any remaining Reporter messages before dispose
        });
        
        std::this_thread::sleep_for(5s);
    }
    
    // Destroy main window to exit application. Must be done in UI thread to avoid problems.
    CallAfter([this]() {
        frame->Destroy();
    });
}

int64_t MainApp::frequencyDisplayOffsetHz()
{
    if (!appConfiguration.reportingConfiguration.reportingFrequencyAsCentre ||
        g_analog.load(std::memory_order_relaxed) != 0)
    {
        return 0;
    }
    return RADE_V2_CENTRE_OFFSET_HZ;
}

wxString MainApp::dialToDisplayedFrequency(uint64_t dialHz)
{
    bool asKhz = appConfiguration.reportingConfiguration.reportingFrequencyAsKhz;
    if (dialHz == 0)
    {
        return ReportingConfiguration::HzToDisplayedFrequency(0, asKhz);
    }
    return ReportingConfiguration::HzToDisplayedFrequency(dialHz + frequencyDisplayOffsetHz(), asKhz);
}

void MainApp::OnInitCmdLine(wxCmdLineParser& parser)
{
    wxApp::OnInitCmdLine(parser);
    parser.AddOption("f", "config", _("Use different configuration file instead of the default."));
    parser.AddOption("ut", "unit_test", "Execute FreeDV in unit test mode.");
    parser.AddOption("utmode", wxEmptyString, "Switch FreeDV to the given mode before UT execution.");
    parser.AddOption("rxfile", wxEmptyString, "In UT mode, pipes given WAV file through receive pipeline.");
    parser.AddOption("rxoutfile", wxEmptyString, "In UT mode, records RX output to the given WAV file.");
    parser.AddOption("txfile", wxEmptyString, "In UT mode, pipes given WAV file through transmit pipeline.");
    parser.AddOption("txoutfile", wxEmptyString, "In UT mode, records TX output to the given WAV file.");
    parser.AddOption("rxfeaturefile", wxEmptyString, "Capture RX features from RADE decoder into the provided file.");
    parser.AddOption("txfeaturefile", wxEmptyString, "Capture TX features from FARGAN encoder into the provided file.");
    parser.AddOption("txtime", "60", "In UT mode, the amount of time to transmit (default 60 seconds)", wxCMD_LINE_VAL_NUMBER);
    parser.AddOption("txattempts", "1", "In UT mode, the number of times to transmit (default 1)", wxCMD_LINE_VAL_NUMBER);
#if defined(ENABLE_TEST_AGENT)
    parser.AddOption("testport", wxEmptyString, "Take commands from the GUI test script listening on the given local port.", wxCMD_LINE_VAL_NUMBER);
#endif // defined(ENABLE_TEST_AGENT)
}

bool MainApp::OnCmdLineParsed(wxCmdLineParser& parser)
{
    ulog_set_lock(&LogLockFunction_, nullptr);
    ulog_set_prefix_fn([](ulog_Event *, char *prefix, size_t prefix_size) {
        static unsigned int counter = 0;
        snprintf(prefix, prefix_size, " [%u]", ++counter);
    });
        
    log_info("FreeDV version %s starting", GetFreeDVVersion().c_str());

    if (!wxApp::OnCmdLineParsed(parser))
    {
        return false;
    }

    wxString configPath;
    if (parser.Found("f", &configPath))
    {
        log_info("Loading configuration from %s", (const char*)configPath.ToUTF8());
        pConfig = new wxFileConfig(wxT("FreeDV"), FREEDV_VENDOR_NAME, configPath, configPath, wxCONFIG_USE_LOCAL_FILE);
        wxConfigBase::Set(pConfig);
        
        // On Linux/macOS, this replaces $HOME with "~" to shorten the title a bit.
        wxFileName fn(configPath);        
        customConfigFileName = fn.GetFullName();
        defaultConfigFilePath = fn.GetPath();

#if wxCHECK_VERSION(3,3,0) && defined(__linux__)
        // For Load Default Configuration (see below for why it's this).
        defaultConfigFile = wxFileConfig::GetLocalFile("freedv", wxCONFIG_USE_XDG | wxCONFIG_USE_SUBDIR).GetFullPath();
#else
        // Likewise: open the default configuration now, while wxWidgets
        // would find the same one as it does when FreeDV is started
        // without being given a configuration to use.
        wxConfigBase::Set(nullptr);
        defaultConfig = CreateDefaultConfig_();
        wxConfigBase::Set(pConfig);
#endif // wxCHECK_VERSION(3,3,0) && defined(__linux__)
    }
    else
    {
        wxString oldFileLocation = wxFileConfig::GetLocalFile("freedv", 0).GetFullPath();
        wxFileName tempOldFile(oldFileLocation);

#if wxCHECK_VERSION(3,3,0) && defined(__linux__)
        // Execute this early during the application startup, before the
        // global wxConfig object is created.
        bool migrateSuccess = true;
        wxString newFileLocation = wxFileConfig::GetLocalFile("freedv", wxCONFIG_USE_XDG | wxCONFIG_USE_SUBDIR).GetFullPath();
        wxString newFileDir = wxFileConfig::GetLocalFile("freedv", wxCONFIG_USE_XDG | wxCONFIG_USE_SUBDIR).GetPath();
        log_info("Determining if we need to migrate config file to standard location...");
        log_info("   Old location: %s", (const char*)oldFileLocation.ToUTF8());
        log_info("   New location: %s", (const char*)newFileLocation.ToUTF8());

        wxFileName tempNewFile(newFileLocation);
        if (!tempNewFile.IsFileReadable() && tempOldFile.IsFileReadable())
        {
            // Migration hasn't happened yet, try to copy to new location.
            // Note that the return value from Mkdir isn't reliable despite actually
            // creating the folder, so we should check for its existence separately.
            wxFileName::Mkdir(newFileDir, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
            if (!wxDirExists(newFileDir))
            {
                log_warn("Could not create folder %s. Migration will not proceed.", (const char*)newFileDir.ToUTF8());
                migrateSuccess = false;
            }
            else
            {
                bool copyResult = wxCopyFile(oldFileLocation, newFileLocation);
                if (!copyResult)
                {
                    log_warn("Could not copy %s to %s. Migration will not proceed.", (const char*)oldFileLocation.ToUTF8(), (const char*)newFileLocation.ToUTF8());
                    migrateSuccess = false;
                }
            }
        }
 
        // Prefer doing it only after successfully calling MigrateLocalFile(),
        // otherwise, i.e. if it failed, the old config file wouldn't be used.
        if (migrateSuccess)
        {
            wxStandardPaths::Get().SetFileLayout(wxStandardPaths::FileLayout_XDG);

            // Need to explicitly create the wxFileConfig on Linux so that we can force wxWidgets
            // to load configuration files under a subdirectory. Otherwise, simply FileLayout_XDG
            // above will use ~/.config/freedv.conf.
            pConfig = new wxFileConfig(wxT("FreeDV"), FREEDV_VENDOR_NAME, newFileLocation, newFileLocation, wxCONFIG_USE_LOCAL_FILE | wxCONFIG_USE_SUBDIR | wxCONFIG_USE_XDG);

            wxConfigBase::Set(pConfig);
            defaultConfigFilePath = tempNewFile.GetPath();
            defaultConfigFile = newFileLocation;
        }
#else
        defaultConfigFilePath = tempOldFile.GetPath();
        wxConfigBase::Set(CreateDefaultConfig_());
#endif // wxCHECK_VERSION(3,3,0) && defined(__linux__)

        // Whichever it is, this is the default configuration.
        defaultConfig = wxConfigBase::Get();

        // If a config file was previously loaded via "Use Configuration...",
        // restore it now so the user's last session is preserved.
        wxString lastUsedPath = getLastUsedConfigPath();
        if (!lastUsedPath.IsEmpty())
        {
            if (wxFileExists(lastUsedPath))
            {
                log_info("Restoring last-used configuration from %s",
                         (const char*)lastUsedPath.ToUTF8());
                pConfig = new wxFileConfig(wxT("FreeDV"), FREEDV_VENDOR_NAME,
                                           lastUsedPath, lastUsedPath,
                                           wxCONFIG_USE_LOCAL_FILE);
                wxConfigBase::Set(pConfig);
                wxFileName fn(lastUsedPath);
                customConfigFileName = fn.GetFullName();
                defaultConfigFilePath = fn.GetPath();
            }
            else
            {
                log_warn("Last-used config file '%s' no longer exists; reverting to default.",
                         (const char*)lastUsedPath.ToUTF8());
                clearLastUsedConfigPath();
            }
        }
    }

    pConfig = wxConfigBase::Get();
    pConfig->SetRecordDefaults();
    
    if (parser.Found("ut", &testName))
    {
        log_info("Executing test %s", (const char*)testName.ToUTF8());
        if (parser.Found("utmode", &utFreeDVMode))
        {
            log_info("Using mode %s for tests", (const char*)utFreeDVMode.ToUTF8());
        }

        if (parser.Found("rxfile", &utRxFile))
        {
            log_info("Piping %s through RX pipeline", (const char*)utRxFile.ToUTF8());
        }
        
        if (parser.Found("rxoutfile", &utRxOutFile))
        {
            log_info("Recording RX output to %s", (const char*)utRxOutFile.ToUTF8());
        }

        if (parser.Found("txfile", &utTxFile))
        {
            log_info("Piping %s through TX pipeline", (const char*)utTxFile.ToUTF8());
        }

        if (parser.Found("txoutfile", &utTxOutFile))
        {
            log_info("Recording TX output to %s", (const char*)utTxOutFile.ToUTF8());
        }

        if (parser.Found("txtime", &utTxTimeSeconds))
        {
            log_info("Will transmit for %ld seconds", utTxTimeSeconds);
        }
        else
        {
            utTxTimeSeconds = 60;
        }

        if (parser.Found("txattempts", &utTxAttempts))
        {
            log_info("Will transmit %ld time(s)", utTxAttempts);
        }
        else
        {
            utTxAttempts = 1;
        }
    }
    
#if defined(ENABLE_TEST_AGENT)
    if (parser.Found("testport", &guiTestPort))
    {
        log_info("Taking commands from GUI test script on port %d", (int)guiTestPort);
    }
#endif // defined(ENABLE_TEST_AGENT)

    wxString utRxFeatureFileTmp; 
    if (parser.Found("rxfeaturefile", &utRxFeatureFileTmp))
    {
        utRxFeatureFile = utRxFeatureFileTmp.ToUTF8();
        log_info("Capturing RADE RX features into file %s", utRxFeatureFile.c_str());
    }
   
    wxString utTxFeatureFileTmp; 
    if (parser.Found("txfeaturefile", &utTxFeatureFileTmp))
    {
        utTxFeatureFile = utTxFeatureFileTmp.ToUTF8();
        log_info("Capturing RADE TX features into file %s", utTxFeatureFile.c_str());
    }
    
    return true;
}

//-------------------------------------------------------------------------
#if defined(__WXGTK__) && defined(HAS_GTK3)
// Suppress the GTK theme :active (button-press) colour flash app-wide.
// Queries the theme's normal button background and installs a screen-level
// CSS rule so button:active renders identically to the resting state.
// Fails gracefully if the named colour variables are absent (non-Breeze themes).
static bool TryLookupThemeColour_(const char* name, GdkRGBA& out)
{
    GtkWidget* tmpButton = gtk_button_new();
    GtkWidget* tmpWindow = gtk_offscreen_window_new();
    gtk_container_add(GTK_CONTAINER(tmpWindow), tmpButton);
    gtk_widget_show_all(tmpWindow);
    GtkStyleContext* ctx = gtk_widget_get_style_context(tmpButton);
    bool found = gtk_style_context_lookup_color(ctx, name, &out);
    gtk_widget_destroy(tmpWindow);
    return found;
}

static void SuppressButtonPressFlicker_()
{
    GdkRGBA bg;
    bool found = false;
    // theme_button_background_normal is Breeze-specific; theme_bg_color is
    // a broader fallback. theme_base_color is deliberately excluded — it
    // resolves to the text-field background (white in light themes).
    const char* names[] = { "theme_button_background_normal", "theme_bg_color", nullptr };
    for (int i = 0; names[i] && !found; i++)
        found = TryLookupThemeColour_(names[i], bg);
    if (!found)
        return;

    gchar* cssColour = gdk_rgba_to_string(&bg);
    gchar* css = g_strdup_printf(
        "button:active {"
        "  background-color: %s;"
        "  background-image: none;"
        "  box-shadow: none;"
        "}", cssColour);
    GtkCssProvider* provider = gtk_css_provider_new();
    gtk_css_provider_load_from_data(provider, css, -1, nullptr);
    gtk_style_context_add_provider_for_screen(
        gdk_screen_get_default(),
        GTK_STYLE_PROVIDER(provider),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_free(css);
    g_free(cssColour);
    g_object_unref(provider);
}

#endif // defined(__WXGTK__) && defined(HAS_GTK3)

// OnInit()
//-------------------------------------------------------------------------
bool MainApp::OnInit()
{
#if !defined(_WIN32)
    // Writing to a socket whose peer has closed raises SIGPIPE, which by
    // default kills the process. That can happen whenever a server (e.g. FreeDV
    // Reporter) closes a connection just as we send to it, including inside
    // TLS library writes we can't flag individually. Ignore it so the write
    // fails with EPIPE and the connection code handles it as a disconnect.
    signal(SIGPIPE, SIG_IGN);
#endif // !defined(_WIN32)

#if wxCHECK_VERSION(3,3,0) && defined(__WXMSW__)
   // Opt into dark mode on Windows.
   // Note: This has an effect on macOS despite documentation indicating that it doesn't,
   // which is why we also have to limit this code to Windows.
   SetAppearance(Appearance::System);
#endif // wxCHECK_VERSION(3,3,0)

#if wxCHECK_VERSION(3,1,6) && defined(__WXGTK__)
    // Suppress spurious GTK logging.
    GTKSuppressDiagnostics();
#endif // wxCHECK_VERSION(3,1,6) && defined(__WXGTK__)

    // Route wxWidgets' own log messages (and any that GTK queues on its
    // behalf) through ulog rather than wxLogGui's message dialogs.
    wxLog::SetActiveTarget(new UlogLogTarget());

    // Initialize locale. Note that wxWidgets takes ownership of the wxTranslations
    // object, but clang-analyzer can't see that and reports a leak further down.
    // NOLINTBEGIN(clang-analyzer-cplusplus.NewDeleteLeaks)
#if wxCHECK_VERSION(3,2,0)
    wxUILocale::UseDefault();
    wxTranslations::Set(new wxTranslations());
#else
    m_locale.Init(); // also creates wxTranslations and loads wxWidgets' own catalog
#endif // wxCHECK_VERSION(3,2,0)

    // Load translations for the user's preferred language(s). On macOS these are
    // found automatically in the app bundle; elsewhere they're installed in
    // <prefix>/share/locale, relative to the executable's location in <prefix>/bin
    // (this also works when running directly from the build directory).
#if !defined(__WXOSX__)
    wxFileName localeDir(wxStandardPaths::Get().GetExecutablePath());
    localeDir.RemoveLastDir();
    localeDir.AppendDir("share");
    localeDir.AppendDir("locale");
    wxFileTranslationsLoader::AddCatalogLookupPathPrefix(localeDir.GetPath());
#endif // !defined(__WXOSX__)

    wxTranslations* translations = wxTranslations::Get();
    if (translations != nullptr)
    {
#if wxCHECK_VERSION(3,2,0)
        translations->AddStdCatalog();
#endif // wxCHECK_VERSION(3,2,0)
        translations->AddCatalog("freedv");
    }
    // NOLINTEND(clang-analyzer-cplusplus.NewDeleteLeaks)

    lastSelectedLoggingRow = LastSelectedRow::UNSELECTED;
    m_reporters.clear();
    m_reportCounter = 0;
    
    if(!wxApp::OnInit())
    {
        return false;
    }
#if defined(__WXGTK__) && defined(HAS_GTK3)
    SuppressButtonPressFlicker_();
#endif // defined(__WXGTK__) && defined(HAS_GTK3)
    SetVendorName(FREEDV_VENDOR_NAME);
    SetAppName(wxT("FreeDV"));      // not needed, it's the default value
    
#if defined(UNOFFICIAL_RELEASE)
    // Terminate the application if the current date > expiration date
    wxDateTime buildDate(wxInvalidDateTime); // silence UBSan error on some platforms
    wxString::const_iterator iter;
    buildDate.ParseDate(FREEDV_BUILD_DATE, &iter);
    
    auto expireDate = buildDate + EXPIRES_AFTER_TIMEFRAME;
    auto currentDate = wxDateTime::Now();
    
    if (currentDate > expireDate)
    {
        wxMessageBox(_("This version of FreeDV has expired. Please download a new version from freedv.org."), _("Application Expired"));
        return false;
    }
#endif // UNOFFICIAL_RELEASE
    
    // Initialize RADE.
    rade_initialize();
 
    m_rTopWindow = wxRect(0, 0, 0, 0);

     // Create the main application window

    frame = new MainFrame(NULL);
    SetTopWindow(frame);

    frame->Layout();    
    frame->Show();
    g_parent = frame;

    // Begin test execution
    if (testName != "")
    {
        std::thread utThread(std::bind(&MainApp::UnitTest_, this));
        utThread.detach();
    }

#if defined(ENABLE_TEST_AGENT)
    if (guiTestPort > 0)
    {
        testAgent_ = std::make_shared<TestAgent>((int)guiTestPort);
    }
#endif // defined(ENABLE_TEST_AGENT)
    
    return true;
}

//-------------------------------------------------------------------------
// OnExit()
//-------------------------------------------------------------------------
int MainApp::OnExit()
{
    testAgent_ = nullptr;
    return 0;
}

//-------------------------------------------------------------------------
// loadConfiguration_(): Loads or sets default configuration options.
//-------------------------------------------------------------------------
void MainFrame::loadConfiguration_()
{
    wxGetApp().appConfiguration.load(pConfig);
    updateTciAudioServer_();
    
    // restore frame position and size
    int x = wxGetApp().appConfiguration.mainWindowLeft;
    int y = wxGetApp().appConfiguration.mainWindowTop;
    int w = wxGetApp().appConfiguration.mainWindowWidth;
    int h = wxGetApp().appConfiguration.mainWindowHeight;

    // No size that's too big, nor too small to be of use (macOS, unlike
    // Linux's window managers, makes the window as small as it's asked to). The default,
    // for when none has been saved, and that limit are scaled to suit the
    // display: on Windows, sizes are in the screen's own pixels, and 800 of
    // those at 200% are only as wide as 400 elsewhere, leaving no room for
    // the plots beside everything else. (wxWidgets 3.0, which only Linux
    // builds use, has no FromDIP(), and needs none there.)
#if wxCHECK_VERSION(3,1,0)
    wxSize defaultSize = FromDIP(wxSize(800, 780));
    wxSize smallestSize = FromDIP(wxSize(300, 200));
#else
    wxSize defaultSize(800, 780);
    wxSize smallestSize(300, 200);
#endif // wxCHECK_VERSION(3,1,0)
    if (w < smallestSize.GetWidth() || w > 2048) w = defaultSize.GetWidth();
    if (h < smallestSize.GetHeight() || h > 2048) h = defaultSize.GetHeight();
    
    wxSize size = GetMinSize();

    if (w < size.GetWidth()) w = size.GetWidth();
    if (h < size.GetHeight()) h = size.GetHeight();

    // Keep the saved position if it's still on one of the displays (which
    // may be above or to the left of the primary one, where coordinates are
    // negative); otherwise, bring the window back onto the primary display.
    wxPoint placed = PlaceWindowOnScreen(this, wxRect(x, y, w, h)).GetPosition();
    x = placed.x;
    y = placed.y;

    RestoreWindowPosition(this, x, y);

    // XXX - with really short windows, wxWidgets sometimes doesn't size
    // the components properly until the user resizes the window (even if only
    // by a pixel or two). As a really hacky workaround, we emulate this behavior
    // when restoring window sizing. These resize events also happen after configuration
    // is restored but I'm not sure this is necessary.
    CallAfter([=, this]()
    {
        SetSize(w, h);
    });
    CallAfter([=, this]()
    {
        SetSize(w + 1, h + 1);
    });
    CallAfter([=, this]()
    {
        SetSize(w, h);
    });
    
    // Load AGC state
    g_agcEnabled.store(wxGetApp().appConfiguration.filterConfiguration.agcEnabled, std::memory_order_release);
    if (wxGetApp().appConfiguration.filterConfiguration.agcEnabled)
    {
        // Mic level should be reset to 0 if AGC is enabled.
        wxGetApp().appConfiguration.filterConfiguration.micInChannel.volInDB = 0;
    }

    // Load noise reduction state
    g_noiseReductionEnabled.store(wxGetApp().appConfiguration.filterConfiguration.noiseReductionEnable, std::memory_order_release);
    
    // Load TX/VK monitor state
    g_monitorTxAudio.store(wxGetApp().appConfiguration.monitorTxAudio, std::memory_order_release);
    g_monitorVoiceKeyerAudio.store(wxGetApp().appConfiguration.monitorVoiceKeyerAudio, std::memory_order_release);
    g_monitorTxAudioVol.store(wxGetApp().appConfiguration.monitorTxAudioVol, std::memory_order_release);
    g_monitorVoiceKeyerAudioVol.store(wxGetApp().appConfiguration.monitorVoiceKeyerAudioVol, std::memory_order_release);
    
    // Load BW expander state
    g_bwExpandEnabled.store(wxGetApp().appConfiguration.filterConfiguration.bwExpandEnabled, std::memory_order_release);
    
    g_txLevel = wxGetApp().appConfiguration.transmitLevel;
    float dbLoss = g_txLevel / 10.0;
    float scaleFactor = exp(dbLoss/20.0 * log(10.0));
    g_txLevelScale.store(scaleFactor, std::memory_order_release);

    wxString fmtString = wxString::Format(MIC_SPKR_LEVEL_FORMAT_STR, wxNumberFormatter::ToString((double)dbLoss, 1), DECIBEL_STR);
    m_txtTxLevelNum->SetLabel(fmtString);

    g_tuneLevel = wxGetApp().appConfiguration.tuneLevel;
    dbLoss = g_tuneLevel / 10.0;
    scaleFactor = exp(dbLoss/20.0 * log(10.0));
    g_tuneLevelScale.store(scaleFactor, std::memory_order_release);

    m_sliderMicSpkrLevel->SetValue(wxGetApp().appConfiguration.filterConfiguration.spkOutChannel.volInDB * 10);
    fmtString = wxString::Format(MIC_SPKR_LEVEL_FORMAT_STR, wxNumberFormatter::ToString((double)wxGetApp().appConfiguration.filterConfiguration.spkOutChannel.volInDB, 1), DECIBEL_STR);
    m_txtMicSpkrLevelNum->SetLabel(fmtString);

    // Adjust frequency entry labels
    wxListItem colInfo;
    m_lastReportedCallsignListView->GetColumn(1, colInfo);
    updateFreqBoxLabel_();
    updatePlotFrequencyLabels_();
    if (wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz)
    {
        colInfo.SetText(_("kHz"));
    }
    else
    {
        colInfo.SetText(_("MHz"));
    }
    m_lastReportedCallsignListView->SetColumn(1, colInfo);
    
    // PTT -------------------------------------------------------------------
    
    // Note: we're no longer using RigName but we need to bring over the old data
    // for backwards compatibility.    
    if (wxGetApp().appConfiguration.rigControlConfiguration.hamlibRigName == wxT(""))
    {
        wxGetApp().m_intHamlibRig = pConfig->ReadLong("/Hamlib/RigName", -1);
        if (wxGetApp().m_intHamlibRig >= 0)
        {
            wxGetApp().appConfiguration.rigControlConfiguration.hamlibRigName = HamlibRigController::RigIndexToName(wxGetApp().m_intHamlibRig);
        }
    }
    else
    {
        wxGetApp().m_intHamlibRig = HamlibRigController::RigNameToIndex(std::string(wxGetApp().appConfiguration.rigControlConfiguration.hamlibRigName.get().ToUTF8()));
    }
    
    // -----------------------------------------------------------------------
    if (wxGetApp().appConfiguration.debugVerbose)
    {
        ulog_set_level(LOG_TRACE);
    }
    else
    {
        ulog_set_level(LOG_INFO);
    }

    wxGetApp().m_tone = 0;
    wxGetApp().m_tone_freq_hz = 1000;
    wxGetApp().m_tone_amplitude = 500;
    
    // General reporting parameters

    // wxString::Format() doesn't respect locale but C++ iomanip should. Use the latter instead.
    if (wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency > 0)
    {
        setReportFrequencyBoxText_(wxGetApp().dialToDisplayedFrequency(
            wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency));
        updateFreqBoxTooltip_();
    }

    m_textBits->SetLabel(BITS_UNK_LABEL);
    m_textErrors->SetLabel(ERRS_UNK_LABEL);
    m_textBER->SetLabel(BER_UNK_LABEL);
    m_textFreqOffset->SetLabel(FRQ_OFF_UNK_LABEL);
    m_textSyncMetric->SetLabel(SYNC_UNK_LABEL);
    m_textCodec2Var->SetLabel(VAR_UNK_LABEL);
    m_textClockOffset->SetLabel(CLK_OFF_UNK_LABEL);
    
    pConfig->SetPath(wxT("/"));
    
    m_togBtnAnalog->Disable();
    m_btnTogPTT->Disable();
    m_togBtnVoiceKeyer->Disable();

    // SNR settings

    m_ckboxSNR->SetValue(wxGetApp().appConfiguration.snrSlow);
    setsnrBeta(wxGetApp().appConfiguration.snrSlow);
    
    // Show/hide frequency box based on CAT control status
    m_freqBox->Show(isFrequencyControlEnabled_());

    restoreCallsignListFromCsv_();
    m_logQSO->Enable(canLogQso_());

    // Show/hide callsign combo box based on reporting enablement
    if (wxGetApp().appConfiguration.reportingConfiguration.reportingEnabled)
    {
        m_cboLastReportedCallsigns->Show();
        m_txtCtrlCallSign->Hide();
        m_cboLastReportedCallsigns->Enable(m_lastReportedCallsignListView->GetItemCount() > 0);
    }
    else
    {
        m_cboLastReportedCallsigns->Hide();
        m_txtCtrlCallSign->Show();
    }

    // Enable/disable FreeDV Reporter quick options
    m_reporterHidden->Enable(
        wxGetApp().appConfiguration.reportingConfiguration.reportingEnabled &&
        wxGetApp().appConfiguration.reportingConfiguration.freedvReporterEnabled);
    m_reporterHidden->SetValue(
        wxGetApp().appConfiguration.reportingConfiguration.freedvReporterForcedOff);
    if (wxGetApp().appConfiguration.reportingConfiguration.freedvReporterForcedOff)
    {
        m_reporterHidden->SetLabel(_("Turn On"));
    }
    else
    {
        m_reporterHidden->SetLabel(_("Turn Off"));
    }
    
    // Ensure that sound card count is correct. Otherwise the Audio Options won't show
    // the correct devices prior to start.
    bool hasSoundCard1InDevice = wxGetApp().appConfiguration.audioConfiguration.soundCard1In.deviceName != "none";
    bool hasSoundCard1OutDevice = wxGetApp().appConfiguration.audioConfiguration.soundCard1Out.deviceName != "none";
    bool hasSoundCard2InDevice = wxGetApp().appConfiguration.audioConfiguration.soundCard2In.deviceName != "none";
    bool hasSoundCard2OutDevice = wxGetApp().appConfiguration.audioConfiguration.soundCard2Out.deviceName != "none";
    
    g_nSoundCards.store(0, std::memory_order_release);
    if (hasSoundCard1InDevice && hasSoundCard1OutDevice) {
        g_nSoundCards.store(1, std::memory_order_release);
        if (hasSoundCard2InDevice && hasSoundCard2OutDevice)
            g_nSoundCards.store(2, std::memory_order_release);
    }
    
    // Update the reporting list as needed.
    updateReportingFreqList_();
    
    // Relayout window so that the changes can take effect.
    auto currentSizer = m_panel->GetSizer();
    m_panel->SetSizerAndFit(currentSizer, false);
    m_panel->Layout();
    
    // Load default voice keyer file as current.
    if (wxGetApp().appConfiguration.voiceKeyerWaveFile != "")
    {
        wxFileName fullVKPath(wxGetApp().appConfiguration.voiceKeyerWaveFilePath, wxGetApp().appConfiguration.voiceKeyerWaveFile);
        vkFileName_ = fullVKPath.GetFullPath().mb_str();
        vkFileCache_.preload(vkFileName_);
        
        m_togBtnVoiceKeyer->SetToolTip(wxString::Format(_("Toggle Voice Keyer using file %s. Right-click for additional options."), wxGetApp().appConfiguration.voiceKeyerWaveFile.get()));
        
        wxString fileNameWithoutExt;
        wxFileName::SplitPath(wxGetApp().appConfiguration.voiceKeyerWaveFile, nullptr, &fileNameWithoutExt, nullptr);
        setVoiceKeyerButtonLabel_(fileNameWithoutExt);
    }
    else
    {
        vkFileName_ = "";
    }
    
    // Cache this now rather than re-reading the live config value at exit time: the
    // checkbox can be toggled mid-session without reloading/reapplying a layout (that
    // only happens here, at startup), so exit-time save must be gated on the same
    // flag value the load decision above used, not whatever it's since been changed to.
    tabLayoutPersistenceEnabledAtStartup_ = wxGetApp().appConfiguration.experimentalFeatures;
    if (tabLayoutPersistenceEnabledAtStartup_ && wxGetApp().appConfiguration.tabLayout != "")
    {
#if wxCHECK_VERSION(3, 3, 0)
        TabLayoutDeserializer deserializer(wxGetApp().appConfiguration.tabLayout);
        m_auiNbookCtrl->LoadLayout("notebook", deserializer);
#else
        ((TabFreeAuiNotebook*)m_auiNbookCtrl)->LoadPerspective(wxGetApp().appConfiguration.tabLayout);
#endif // wxCHECK_VERSION(3, 3, 0)
        const_cast<wxAuiManager&>(m_auiNbookCtrl->GetAuiManager()).Update();

        // Select previous active tab.
        m_auiNbookCtrl->ChangeSelection(wxGetApp().appConfiguration.currentNotebookTab);
    }
    
    statsBox->Show(wxGetApp().appConfiguration.showDecodeStats);

    // Initialize FreeDV Reporter as required
    CallAfter(&MainFrame::initializeFreeDVReporter_);
    
    // If the FreeDV Reporter window was open on last execution, reopen it now.
    CallAfter([&]() {
        if (wxGetApp().appConfiguration.reporterWindowVisible)
        {
            wxCommandEvent event;
            OnToolsFreeDVReporter(event);
        }
    });
}

//-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=--=-=-=-=
// Class MainFrame(wxFrame* pa->ent) : TopFrame(parent)
//-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=--=-=-=-=
MainFrame::MainFrame(wxWindow *parent) : TopFrame(parent, wxID_ANY, wxT("FreeDV ") + wxString::FromUTF8(GetFreeDVVersion().c_str())),

    // Create needed strings in advance so we don't need to continually 
    // reallocate memory every time through OnTimer() below. We prioritize
    // the strings that are used when RADE is selected as this mode is not
    // fully optimized for real-time use yet (i.e. it dynamically allocates
    // memory while processing audio).
    SNR_FORMAT_STR("%ddB"),
    // TRANSLATORS: %s is the name of the FreeDV mode (e.g. RADEV2, 700D).
    MODE_FORMAT_STR(_("Mode: %s")),
    MODE_RADE_FORMAT_STR(wxString::Format(MODE_FORMAT_STR, "RADEV2")),
    NO_SNR_LABEL("--"),
    EMPTY_STR(""),
    // TRANSLATORS: Shown in the Sync box on the main window.
    MODEM_LABEL(_("Modem")),
    // TRANSLATORS: "unk" = unknown. The labels in the Stats box are abbreviated to save space.
    BITS_UNK_LABEL(_("Bits: unk")),
    ERRS_UNK_LABEL(_("Errs: unk")),
    BER_UNK_LABEL(_("BER: unk")),
    FRQ_OFF_UNK_LABEL(_("FrqOff: unk")),
    SYNC_UNK_LABEL(_("Sync: unk")),
    VAR_UNK_LABEL(_("Var: unk")),
    CLK_OFF_UNK_LABEL(_("ClkOff: unk")),
    MIC_SPKR_LEVEL_FORMAT_STR("%s%s"),
    DECIBEL_STR("dB"),
    CURRENT_TIME_FORMAT_STR("%s %s"),
    SNR_FORMAT_STR_NO_DB("%0.1f"),
    BITS_FMT(_("Bits: %d")),
    ERRS_FMT(_("Errs: %d")),
    BER_FMT(_("BER: %4.3f")),
    RESYNC_FMT(_("Resyncs: %d")),
    FRQ_OFF_FMT(_("FrqOff: %3.1f")),
    SYNC_FMT(_("Sync: %3.2f")),
    VAR_FMT(_("Var: %4.1f")),
    CLK_OFF_FMT(_("ClkOff: %+-d"))
{
    SetThreadName("GUI");

    terminating_ = false;
    closingReporterDialog_ = false;
    realigned_ = false;
    syncState_ = false;
    lastReportedFrequency_ = 0;
    tabLayoutPersistenceEnabledAtStartup_ = false;
    txChangeoverOccurring_ = false;

    // Add config file name to title bar if provided at the command line.
    if (wxGetApp().customConfigFileName != "")
    {
        SetTitle(wxString::Format("%s (%s)", wxT("FreeDV ") + wxString::FromUTF8(GetFreeDVVersion().c_str()), wxGetApp().customConfigFileName));
    }
    
#if defined(UNOFFICIAL_RELEASE)
    wxDateTime buildDate(wxInvalidDateTime); // silence UBSan warning on some platforms
    wxString::const_iterator iter;
    buildDate.ParseDate(FREEDV_BUILD_DATE, &iter);
    
    auto expireDate = buildDate + EXPIRES_AFTER_TIMEFRAME;
    auto currentTitle = GetTitle();
    
    currentTitle += wxString::Format(_(" [Expires %s]"), expireDate.FormatDate());
    SetTitle(currentTitle);
#endif // defined(UNOFFICIAL_RELEASE)
    
    m_reporterDialog = nullptr;
    m_filterDialog = nullptr;
    optionsDlg = nullptr;

    // Initialize panel pointers to null before creation since "page changed" 
    // events fire as we're adding these (and we compare against these pointers
    // inside the handler).
    m_panelSpectrum = nullptr;
    m_panelWaterfall = nullptr;
    m_panelSpeechIn = nullptr;
    m_panelSpeechOut = nullptr;
    m_panelDemodIn = nullptr;
    m_panelSNR = nullptr;

    suppressFreqModeUpdates_ = false;
    reportFrequencyBoxAsKhz_ = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz;
    reportFrequencyBoxOffsetHz_ = 0;
    reportedSideband_ = IReporter::Sideband::UNKNOWN;
    firstFreqUpdateOnConnect_ = false;
    lastBand_ = BAND_OTHER;
    
    tools->AppendSeparator();
    wxMenuItem* m_menuItemToolsConfigDelete;
    m_menuItemToolsConfigDelete = new wxMenuItem(tools, wxID_ANY, wxString(_("&Restore defaults")) , _("Delete config file/keys and restore defaults"), wxITEM_NORMAL);
    this->Connect(m_menuItemToolsConfigDelete->GetId(), wxEVT_COMMAND_MENU_SELECTED, wxCommandEventHandler(MainFrame::OnDeleteConfig));
    this->Connect(m_menuItemToolsConfigDelete->GetId(), wxEVT_UPDATE_UI, wxUpdateUIEventHandler(MainFrame::OnDeleteConfigUI));

    tools->Append(m_menuItemToolsConfigDelete);
    
    // Add Waterfall Plot window
    m_panelWaterfall = new PlotWaterfall(m_auiNbookCtrl, g_avmag_waterfall, false, 0);
    m_panelWaterfall->SetToolTip(_("Double click to tune, middle click to re-center"));
    m_auiNbookCtrl->AddPage(m_panelWaterfall, _("Waterfall"), true, wxNullBitmap);

    // Add Spectrum Plot window
    m_panelSpectrum = new PlotSpectrum(m_auiNbookCtrl, g_avmag_spectrum,
                                       MODEM_STATS_NSPEC*((float)MAX_F_HZ/MODEM_STATS_MAX_F_HZ));
    m_panelSpectrum->SetToolTip(_("Double click to tune, middle click to re-center"));    
    m_auiNbookCtrl->AddPage(m_panelSpectrum, _("Spectrum"), false, wxNullBitmap);

    // Add Demod Input window
    m_panelDemodIn = new PlotScalar(m_auiNbookCtrl, WAVEFORM_PLOT_TIME, 1.0/WAVEFORM_PLOT_FS, -1, 1, 1, 0.2, "%2.1f");
    m_auiNbookCtrl->AddPage(m_panelDemodIn, _("Frm Radio"), false, wxNullBitmap);

    // Add Speech Input window
    m_panelSpeechIn = new PlotScalar(m_auiNbookCtrl, WAVEFORM_PLOT_TIME, 1.0/WAVEFORM_PLOT_FS, -1, 1, 1, 0.2, "%2.1f");
    m_auiNbookCtrl->AddPage(m_panelSpeechIn, _("Frm Mic"), false, wxNullBitmap);

    // Add Speech Output window
    m_panelSpeechOut = new PlotScalar(m_auiNbookCtrl, WAVEFORM_PLOT_TIME, 1.0/WAVEFORM_PLOT_FS, -1, 1, 1, 0.2, "%2.1f");
    m_auiNbookCtrl->AddPage(m_panelSpeechOut, _("Frm Decoder"), false, wxNullBitmap);

    // Add SNR window
    m_panelSNR = new PlotScalar(m_auiNbookCtrl, SNR_PLOT_SECONDS, DT, NO_SNR_VAL, MAX_SNR_VAL, SNR_PLOT_SECONDS / SNR_PLOT_SECOND_SEGMENTS, 5, "%.0f", "", true, NO_SNR_VAL);
    m_auiNbookCtrl->AddPage(m_panelSNR, _("SNR"), false, wxNullBitmap);

    // AGC gain plot -- evaluation aid only, see AGC_GAIN_PLOT_* in defines.h.
    m_panelAgcGain = new PlotScalar(m_auiNbookCtrl, AGC_GAIN_PLOT_SECONDS, LEVEL_METER_TX_REFRESH_PERIOD_SEC, MIN_AGC_GAIN_PLOT_VAL, MAX_AGC_GAIN_PLOT_VAL, AGC_GAIN_PLOT_SECONDS / AGC_GAIN_PLOT_SECOND_SEGMENTS, 3, "%.1f", "", true, 0);
    m_panelAgcGain->setLineWidth(2); // easier to see on the dark background
    m_auiNbookCtrl->AddPage(m_panelAgcGain, _("AGC dB"), false, wxNullBitmap);

    // Names for automated GUI testing.
    m_panelWaterfall->SetName("main.plotWaterfall");
    m_panelSpectrum->SetName("main.plotSpectrum");
    m_panelDemodIn->SetName("main.plotFromRadio");
    m_panelSpeechIn->SetName("main.plotFromMic");
    m_panelSpeechOut->SetName("main.plotFromDecoder");
    m_panelSNR->SetName("main.plotSNR");
    m_panelAgcGain->SetName("main.plotAgcGain");

    m_togBtnOnOff->Connect(wxEVT_UPDATE_UI, wxUpdateUIEventHandler(MainFrame::OnTogBtnOnOffUI), NULL, this);
    m_togBtnAnalog->Connect(wxEVT_UPDATE_UI, wxUpdateUIEventHandler(MainFrame::OnTogBtnAnalogClickUI), NULL, this);
    m_btnTogPTT->Bind(wxEVT_LEFT_DOWN, &MainFrame::OnTogBtnPTTMouseDown, this);
    m_btnTogPTT->Bind(wxEVT_LEFT_DCLICK, &MainFrame::OnTogBtnPTTMouseDown, this);
    m_btnTogPTT->Bind(wxEVT_LEAVE_WINDOW, &MainFrame::OnTogBtnPTTMouseLeave, this);

    loadConfiguration_();
    
#ifdef _USE_TIMER
    Bind(wxEVT_TIMER, &MainFrame::OnTimer, this);       // ID_MY_WINDOW);
    m_plotWaterfallTimer.SetOwner(this, ID_TIMER_WATERFALL);
    m_plotSpectrumTimer.SetOwner(this, ID_TIMER_SPECTRUM);
    m_plotSpeechInTimer.SetOwner(this, ID_TIMER_SPEECH_IN);
    m_levelMeterTxTimer.SetOwner(this, ID_TIMER_LEVEL_METER_TX);
    m_plotSpeechOutTimer.SetOwner(this, ID_TIMER_SPEECH_OUT);
    m_plotDemodInTimer.SetOwner(this, ID_TIMER_DEMOD_IN);
    m_plotSNRTimer.SetOwner(this, ID_TIMER_SNR);

    m_plotTimer.SetOwner(this, ID_TIMER_UPDATE_OTHER);
    m_pskReporterTimer.SetOwner(this, ID_TIMER_PSKREPORTER);
    m_updFreqStatusTimer.SetOwner(this,ID_TIMER_UPD_FREQ);

    m_totTimer.SetOwner(this, ID_TIMER_TOT);
    Bind(wxEVT_TIMER, &MainFrame::OnTOTTimer, this, ID_TIMER_TOT);
    m_totWarningTimer.SetOwner(this, ID_TIMER_TOT_WARNING);
    Bind(wxEVT_TIMER, &MainFrame::OnTOTWarningTimer, this, ID_TIMER_TOT_WARNING);

    // Settings changed while running (by Settings, merging what was edited
    // in it into the configuration) are applied to the running session.
    wxGetApp().appConfiguration.onChanged += [this](uint32_t effects) {
        onSettingsChanged_(effects);
    };

    audioDeviceMovedTimer_.SetOwner(this, ID_TIMER_AUDIO_DEVICE_MOVED);
    Bind(wxEVT_TIMER, &MainFrame::onAudioDeviceMovedTimer_, this, ID_TIMER_AUDIO_DEVICE_MOVED);

    m_pttKeyPollTimer.SetOwner(this, ID_TIMER_PTT_KEY_POLL);
    Bind(wxEVT_TIMER, &MainFrame::OnPttKeyPollTimer, this, ID_TIMER_PTT_KEY_POLL);
#endif
    
    // Create voice keyer popup menu.
    voiceKeyerPopupMenu_ = new wxMenu();
    assert(voiceKeyerPopupMenu_ != nullptr);

    chooseVKFileMenuItem_ = voiceKeyerPopupMenu_->Append(wxID_ANY, _("&Use another voice keyer file..."));
    voiceKeyerPopupMenu_->Connect(
        chooseVKFileMenuItem_->GetId(), wxEVT_COMMAND_MENU_SELECTED, 
        wxCommandEventHandler(MainFrame::OnChooseAlternateVoiceKeyerFile),
        NULL,
        this);
        
    recordNewVoiceKeyerFileMenuItem_ = voiceKeyerPopupMenu_->Append(wxID_ANY, _("&Record new voice keyer file..."));
    voiceKeyerPopupMenu_->Connect(
        recordNewVoiceKeyerFileMenuItem_->GetId(), wxEVT_COMMAND_MENU_SELECTED, 
        wxCommandEventHandler(MainFrame::OnRecordNewVoiceKeyerFile),
        NULL,
        this);
    
    voiceKeyerPopupMenu_->AppendSeparator();
    
    auto monitorVKMenuItem = voiceKeyerPopupMenu_->AppendCheckItem(wxID_ANY, _("Monitor transmitted audio"));
    voiceKeyerPopupMenu_->Check(monitorVKMenuItem->GetId(), wxGetApp().appConfiguration.monitorVoiceKeyerAudio);
    voiceKeyerPopupMenu_->Connect(
        monitorVKMenuItem->GetId(), wxEVT_COMMAND_MENU_SELECTED, 
        wxCommandEventHandler(MainFrame::OnSetMonitorVKAudio),
        NULL,
        this);
        
    adjustMonitorVKVolMenuItem_ = voiceKeyerPopupMenu_->Append(wxID_ANY, _("Adjust Monitor Volume..."));
    adjustMonitorVKVolMenuItem_->Enable(wxGetApp().appConfiguration.monitorVoiceKeyerAudio);
    voiceKeyerPopupMenu_->Connect(
        adjustMonitorVKVolMenuItem_->GetId(), wxEVT_COMMAND_MENU_SELECTED,
        wxCommandEventHandler(MainFrame::OnSetMonitorVKAudioVol),
        NULL,
        this
        );
        
    // Create PTT popup menu
    pttPopupMenu_ = new wxMenu();
    assert(pttPopupMenu_ != nullptr);
    
    auto monitorMenuItem = pttPopupMenu_->AppendCheckItem(wxID_ANY, _("Monitor transmitted audio"));
    pttPopupMenu_->Check(monitorMenuItem->GetId(), wxGetApp().appConfiguration.monitorTxAudio);
    pttPopupMenu_->Connect(
        monitorMenuItem->GetId(), wxEVT_COMMAND_MENU_SELECTED, 
        wxCommandEventHandler(MainFrame::OnSetMonitorTxAudio),
        NULL,
        this);
        
    adjustMonitorPttVolMenuItem_ = pttPopupMenu_->Append(wxID_ANY, _("Adjust Monitor Volume..."));
    adjustMonitorPttVolMenuItem_->Enable(wxGetApp().appConfiguration.monitorTxAudio);
    pttPopupMenu_->Connect(
        adjustMonitorPttVolMenuItem_->GetId(), wxEVT_COMMAND_MENU_SELECTED,
        wxCommandEventHandler(MainFrame::OnSetMonitorTxAudioVol),
        NULL,
        this
        );

    m_RxRunning.store(false, std::memory_order_release);

    m_txThread = nullptr;
    m_rxThread = nullptr;
    wxGetApp().linkStep = nullptr;
    

    g_sfPlayFile.store(NULL, std::memory_order_release);
    g_playFileToMicIn.store(false, std::memory_order_release);
    g_loopPlayFileToMicIn.store(false, std::memory_order_relaxed);

    g_sfRecFile.store(NULL, std::memory_order_release);
    g_recFileFromRadio.store(false, std::memory_order_release);

    g_sfPlayFileFromRadio.store(NULL, std::memory_order_release);
    g_playFileFromRadio.store(false, std::memory_order_release);
    g_loopPlayFileFromRadio.store(false, std::memory_order_relaxed);

    g_sfRecFileFromModulator = NULL;
    g_recFileFromModulator = false;
    
    g_sfRecMicFile.store(nullptr, std::memory_order_release);
    g_recFileFromMic.store(false, std::memory_order_relaxed);
    g_recVoiceKeyerFile.store(false, std::memory_order_relaxed);

    // init click-tune states

    g_RxFreqOffsetHz.store(0.0f, std::memory_order_relaxed);
    m_panelWaterfall->setRxFreq(FDMDV_FCENTRE - g_RxFreqOffsetHz.load(std::memory_order_relaxed));
    m_panelSpectrum->setRxFreq(FDMDV_FCENTRE - g_RxFreqOffsetHz.load(std::memory_order_relaxed));

    g_TxFreqOffsetHz.store(0.0f, std::memory_order_relaxed);

    g_tx.store(false, std::memory_order_release);
    g_voice_keyer_tx.store(false, std::memory_order_release);

    sox_biquad_start();

    g_testFrames = 0;
    g_test_frame_sync_state = 0;
    g_resyncs.store(0, std::memory_order_relaxed);
    g_tone_phase.store(0.0f, std::memory_order_relaxed);

    vk_state = VK_IDLE;

    m_timeSinceSyncLoss = 0;

    // Init optional Windows debug console so we can see all those printfs

#ifdef __WXMSW__
    if (wxGetApp().appConfiguration.debugConsoleEnabled || wxGetApp().appConfiguration.firstTimeUse) {
        // somewhere to send printfs while developing
        int ret = AllocConsole();
        freopen("CONOUT$", "w", stdout);
        freopen("CONOUT$", "w", stderr);
        log_info("AllocConsole: %d m_debug_console: %d", ret, wxGetApp().appConfiguration.debugConsoleEnabled.get());
    }
#endif
    
    // Print RADE API version. This also forces the RADE library to be linked.
    log_info("Using RADE API version %d", rade_version());

    if (wxGetApp().appConfiguration.firstTimeUse)
    {
        // Initial setup — show the setup wizard.
        CallAfter([&]() {
            SetupWizard wizard(this);
            wizard.ShowModal();
        });
    }
    else if (wxGetApp().appConfiguration.autoStartOnLaunch)
    {
        // Simulate a press of the Start button once the main window is up,
        // but only if the audio configuration is actually valid. Checking
        // silently first avoids popping up error dialogs (or the Easy Setup
        // dialog) at launch for users who haven't fully configured audio yet.
        CallAfter([&]() {
            if (!validateSoundCardSetup(true)) return;

            m_togBtnOnOff->SetValue(true);
            wxCommandEvent onEvent(wxEVT_COMMAND_TOGGLEBUTTON_CLICKED, m_togBtnOnOff->GetId());
            onEvent.SetEventObject(m_togBtnOnOff);
            OnTogBtnOnOff(onEvent);
        });
    }

    wxGetApp().appConfiguration.firstTimeUse = false;

    //#define FTEST
    #ifdef FTEST
    ftest = fopen("ftest.raw", "wb");
    assert(ftest != NULL);
    #endif

    g_dump_fifo_state.store(0, std::memory_order_relaxed);
}

void MainFrame::restoreCallsignListFromCsv_()
{
    auto csvPath = wxGetApp().appConfiguration.reportingConfiguration.csvLogFilePath.get();
    if (csvPath.IsEmpty())
        return;

    std::ifstream file(csvPath.ToStdString());
    if (!file.is_open())
        return;

    std::vector<std::string> lines;
    std::string line;
    bool firstLine = true;
    while (std::getline(file, line))
    {
        if (firstLine) { firstLine = false; continue; } // skip CSV header
        if (!line.empty())
            lines.push_back(line);
    }

    const int MAX_RESTORE_ROWS = 100;
    if ((int)lines.size() > MAX_RESTORE_ROWS)
        lines.erase(lines.begin(), lines.begin() + ((int)lines.size() - MAX_RESTORE_ROWS));

    bool freqAsKhz = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz;

    for (auto& csvLine : lines)
    {
        // CSV columns: date,time,callsign,mode,frequency_hz,snr_db, then
        // sideband in files started since that was added (not used here).
        std::istringstream ss(csvLine);
        std::string date, time, callsign, mode, freqStr, snrStr;
        if (!std::getline(ss, date, ',')) continue;
        if (!std::getline(ss, time, ',')) continue;
        if (!std::getline(ss, callsign, ',')) continue;
        if (!std::getline(ss, mode, ',')) continue;
        if (!std::getline(ss, freqStr, ',')) continue;
        if (!std::getline(ss, snrStr, ',')) continue;

        // (std::stoull() takes a minus sign, and wraps what follows it into
        // a huge frequency: only digits are taken.)
        uint64_t freqHz = 0;
        if (freqStr.empty() || freqStr.find_first_not_of("0123456789") != std::string::npos) continue;
        try { freqHz = std::stoull(freqStr); } catch (...) { continue; }

        wxString freqDisplay;
        if (freqAsKhz)
            freqDisplay = wxNumberFormatter::ToString(freqHz / 1000.0, 1);
        else
            freqDisplay = wxNumberFormatter::ToString(freqHz / 1000000.0, 4);

        wxString dateTime = wxString::Format("%s %s", date, time);

        int snrInt = 0;
        try { snrInt = std::stoi(snrStr); } catch (...) { continue; }
        wxString snrDisplay;
        snrDisplay.Printf(SNR_FORMAT_STR_NO_DB, (float)snrInt);

        // The log gets a row for every time a callsign is decoded, but while
        // on the air repeated decodes of the same station on the same
        // frequency only update the SNR of the top row. Do the same here so
        // the list looks the same after a restart.
        if (m_lastReportedCallsignListView->GetItemCount() > 0 &&
            m_lastReportedCallsignListView->GetItemText(0, 0) == wxString(callsign) &&
            m_lastReportedCallsignListView->GetItemText(0, 1) == freqDisplay)
        {
            m_lastReportedCallsignListView->SetItem(0, 3, snrDisplay);
            continue;
        }

        auto index = m_lastReportedCallsignListView->InsertItem(0, wxString(callsign), 0);
        m_lastReportedCallsignListView->SetItem(index, 1, freqDisplay);
        m_lastReportedCallsignListView->SetItem(index, 2, dateTime);
        m_lastReportedCallsignListView->SetItem(index, 3, snrDisplay);
        m_lastReportedCallsignListView->SetItemTextColour(index, wxColour(160, 160, 160));
    }

    for (int col = 0; col < 4; col++)
        m_lastReportedCallsignListView->SetColumnWidth(col, getIdealStationsHeardColumnLength_(col));
}

static std::recursive_mutex stoppingMutex;

void MainFrame::setConfiguration_(wxConfigBase* config)
{
    pConfig = config;
    wxConfigBase::Set(pConfig);
        
    if (wxGetApp().m_sharedReporterObject)
    {
        wxGetApp().m_sharedReporterObject = nullptr;
    }

    if (m_reporterDialog != nullptr)
    {
        m_reporterDialog->setReporter(nullptr);
        wxGetApp().SafeYield(nullptr, false); // make sure we handle any remaining Reporter messages before dispose
        m_reporterDialog->Close();
        m_reporterDialog->Destroy();
        m_reporterDialog = nullptr;
    }
    
    // Resets all configuration to defaults.
    loadConfiguration_();
}

void MainFrame::exportConfiguration_(wxConfigBase* config)
{
    if (!IsIconized()) {
        int w = 0;
        int h = 0;
        int x = 0;
        int y = 0;
        GetSize(&w, &h);
        GetPosition(&x, &y);
        
        wxGetApp().appConfiguration.mainWindowLeft = x;
        wxGetApp().appConfiguration.mainWindowTop = y;
        wxGetApp().appConfiguration.mainWindowWidth = w;
        wxGetApp().appConfiguration.mainWindowHeight = h;
    }

    if (tabLayoutPersistenceEnabledAtStartup_)
    {
#if wxCHECK_VERSION(3, 3, 0)
        TabLayoutSerializer serializer;
        m_auiNbookCtrl->SaveLayout("notebook", serializer);
        wxGetApp().appConfiguration.tabLayout = serializer.GetLayout();
#else
        wxGetApp().appConfiguration.tabLayout = ((TabFreeAuiNotebook*)m_auiNbookCtrl)->SavePerspective();
#endif // wxCHECK_VERSION(3, 3, 0)
    }

    wxGetApp().appConfiguration.transmitLevel = g_txLevel;
    autoSaveCurrentBandLevels_(false);
    wxGetApp().appConfiguration.save(config);
}

//-------------------------------------------------------------------------
// ~MainFrame()
//-------------------------------------------------------------------------
MainFrame::~MainFrame()
{
    // The configuration outlives this window.
    wxGetApp().appConfiguration.onChanged.clear();

    // Close the frequency list now if it's open. Otherwise ~wxComboCtrlBase()
    // closes it once this window is partly destroyed, and on macOS working out
    // where the mouse is then asserts ("TopLevel Window missing").
    if (m_cboReportFrequency->IsPopupShown())
    {
        m_cboReportFrequency->Dismiss();
    }

    delete voiceKeyerPopupMenu_;
    
    if (m_filterDialog != nullptr)
    {
        m_filterDialog->Close();
    }
    
    if (m_reporterDialog != nullptr)
    {
        // Grab and save the final position explicitly rather than relying
        // solely on OnMove's live tracking -- Close()/Destroy() below
        // trigger one last stray wxEVT_MOVE reporting a position with the
        // title bar's height already stripped off, so position tracking
        // must be stopped first or that stray event silently overwrites
        // the correct value saved here.
        auto pos = m_reporterDialog->GetPosition();
        wxGetApp().appConfiguration.reporterWindowLeft = pos.x;
        wxGetApp().appConfiguration.reporterWindowTop = pos.y;
        m_reporterDialog->stopTrackingPosition();

        m_reporterDialog->setReporter(nullptr);
        wxGetApp().SafeYield(nullptr, false); // make sure we handle any remaining Reporter messages before dispose
        m_reporterDialog->Close();
        m_reporterDialog->Destroy();
        m_reporterDialog = nullptr;
    }
    
#ifdef FTEST
    fclose(ftest);
    #endif

    // If the modem was stopped just before closing, the rig may still be
    // disconnecting on the threads started by performFreeDVOff_(), and will
    // call back into this object when it's done. Give that a bounded chance
    // to finish first, as OnTogBtnOnOff() does when closing while running.
    waitForRigDisconnect_();

    // Whatever hasn't finished by now (an unresponsive radio), and the PTT
    // input port's teardown below, mustn't call into what's left of us.
    rigCallbackGate_->close();

    takeRigPttController();
    takeRigFrequencyController();
    takePTTInSerialPort();
    
    exportConfiguration_(pConfig);

    m_togBtnOnOff->Disconnect(wxEVT_UPDATE_UI, wxUpdateUIEventHandler(MainFrame::OnTogBtnOnOffUI), NULL, this);
    m_togBtnAnalog->Disconnect(wxEVT_UPDATE_UI, wxUpdateUIEventHandler(MainFrame::OnTogBtnAnalogClickUI), NULL, this);

    {
        std::unique_lock<std::recursive_mutex> lk(stoppingMutex);
        if (m_RxRunning.load(std::memory_order_acquire))
        {
            stopRxStream();
            freedvInterface.stop();
        }  
    }
    sox_biquad_finish();

    {
        std::unique_lock<std::mutex> lk(g_mutexProtectingPlayFiles);
        auto playFile = g_sfPlayFile.load(std::memory_order_acquire);
        if (playFile != NULL)
        {
            sf_close(playFile);
            g_sfPlayFile.store(NULL, std::memory_order_release);
            g_sfPlayFileReader = nullptr;
        }
    }
    // Detached from the pipeline the same way as everywhere else: the
    // handles go null under the mutex RecordStep's drain takes around
    // sf_write_short, and only then are the files closed.
    std::vector<SNDFILE*> recordFilesToClose;
    {
        std::unique_lock<std::mutex> lkRecordFiles(g_mutexProtectingRecordFiles);
        recordFilesToClose.push_back(g_sfRecFile.exchange(NULL, std::memory_order_acq_rel));
        recordFilesToClose.push_back(g_sfRecFileFromModulator.exchange(NULL, std::memory_order_acq_rel));
        recordFilesToClose.push_back(g_sfRecDecoderFile.exchange(NULL, std::memory_order_acq_rel));
        // The voice keyer/mic recording too: without this the file is never
        // finalized (sf_close writes the lengths the header still owes) and
        // RecordStep's file thread keeps writing into a handle that dies
        // with the process.
        recordFilesToClose.push_back(g_sfRecMicFile.exchange(NULL, std::memory_order_acq_rel));
    }
    for (size_t fileIndex = 0; fileIndex < recordFilesToClose.size(); fileIndex++)
    {
        auto recordFile = recordFilesToClose[fileIndex];
        // The modulator's file is the same SNDFILE as the radio's when both
        // are being recorded, so close each one only once.
        if (recordFile != NULL &&
            std::find(recordFilesToClose.begin(), recordFilesToClose.begin() + fileIndex, recordFile)
                == recordFilesToClose.begin() + fileIndex)
        {
            sf_close(recordFile);
        }
    }
    audioDeviceMovedTimer_.Stop();
#ifdef _USE_TIMER
    if(m_pskReporterTimer.IsRunning())
    {
        m_pskReporterTimer.Stop();
    }
    if(m_plotTimer.IsRunning())
    {
        m_plotTimer.Stop();
        m_plotWaterfallTimer.Stop();
        m_plotSpectrumTimer.Stop();
        m_plotSpeechInTimer.Stop();
        m_levelMeterTxTimer.Stop();
        m_plotSpeechOutTimer.Stop();
        m_plotDemodInTimer.Stop();
        m_plotSNRTimer.Stop();
        Unbind(wxEVT_TIMER, &MainFrame::OnTimer, this);
    }
#endif //_USE_TIMER


    if (optionsDlg != NULL) {
        delete optionsDlg;
        optionsDlg = NULL;
    }

    takeRigFrequencyController();
    takeRigPttController();
    wxGetApp().m_reporters.clear();

    // Clean up RADE.
    rade_finalize();
    
    auto engine = AudioEngineFactory::GetAudioEngine();
    engine->stop();
    engine->setOnEngineError(nullptr, nullptr);
}



int MainFrame::getIdealStationsHeardColumnLength_(int col)
{
    int curColWidth = m_lastReportedCallsignListView->GetColumnWidth(col);
    
    for (int index = 0; index < m_lastReportedCallsignListView->GetItemCount(); index++)
    {
        auto itemText = m_lastReportedCallsignListView->GetItemText(index, col);
        wxSize itemSize = m_togBtnVoiceKeyer->GetTextExtent(itemText);
        
        curColWidth = std::max(curColWidth, itemSize.GetWidth() + 10); // 10px buffer around text
    }
    
    return curColWidth;
}

#ifdef _USE_TIMER

// The demodulator only reports how far off the signal is while its RX chain
// runs. That chain is muted while transmitting half duplex, and bypassed in
// analog mode and while TX audio is monitored (see TxRxThread's
// eitherOrRfDemodulationStep): drop the last verdict rather than painting it
// for as long as that lasts.
// shortcut: like the pipeline, stays muted briefly after releasing PTT
// (g_rxMutedUntilNs), so the arrow can be up to that late; include it here if
// that ever shows.
MistuneState MainFrame::plotMistuneState_()
{
    bool tx = g_tx.load(std::memory_order_relaxed);
    bool demodBypassed =
        g_analog.load(std::memory_order_relaxed) ||
        g_recVoiceKeyerFile.load(std::memory_order_relaxed) ||
        (g_voice_keyer_tx.load(std::memory_order_relaxed) && g_monitorVoiceKeyerAudio.load(std::memory_order_relaxed)) ||
        (tx && g_monitorTxAudio.load(std::memory_order_relaxed));
    if ((g_half_duplex.load(std::memory_order_relaxed) && tx) || demodBypassed)
    {
        return MistuneState::UNKNOWN;
    }
    return freedvInterface.getMistuneState();
}
//----------------------------------------------------------------
// OnTimer()
//
// when the timer fires every DT seconds we update the GUI displays.
// the tabs only the plot that is visible actually gets updated, this
// keeps CPU load reasonable
//----------------------------------------------------------------
void MainFrame::OnTimer(wxTimerEvent &evt)
{
    short speechInRawSamplesTxLevel[LEVEL_METER_TX_RAW_BUF_MAX];
    // Room for everything a plot FIFO can hold: each tick takes whatever is
    // there rather than a fixed chunk (see DrainPlotFifo()).
    short speechInPlotSamplesAfterAGC[PLOT_BUF_MULTIPLIER * WAVEFORM_PLOT_BUF];
    short speechOutPlotSamples[PLOT_BUF_MULTIPLIER * WAVEFORM_PLOT_BUF];
    short demodInPlotSamples[PLOT_BUF_MULTIPLIER * WAVEFORM_PLOT_BUF];
    int numDemodIn = 0; // valid samples in demodInPlotSamples, also used by the RX level meter
    bool txState = false;
    bool halfDuplexState = false;
    int syncState = 0;

    auto& timer = evt.GetTimer();
    auto timerId = timer.GetId();
    if (!m_RxRunning.load(std::memory_order_acquire) || !timer.IsRunning())
    {
        return;
    }
    
    // Most plots don't need TX/sync state.
    if (timerId == ID_TIMER_UPDATE_OTHER || timerId == ID_TIMER_SNR || timerId == ID_TIMER_DEMOD_IN ||
        timerId == ID_TIMER_LEVEL_METER_TX)
    {
        txState = g_tx.load(std::memory_order_relaxed);
        halfDuplexState = g_half_duplex.load(std::memory_order_relaxed);
        syncState_ = freedvInterface.getSync();
    }
    syncState = syncState_;

    if (timerId == ID_TIMER_PSKREPORTER)
    {
        // Reporter timer fired; send in-progress packet.
        for (auto& obj : wxGetApp().m_reporters)
        {
            obj->send();
        }
    }
    else if (timerId == ID_TIMER_UPD_FREQ)
    {
        // show freq. and mode [UP]
        auto rigController = snapshotRigFrequencyController();
        if (rigController && rigController->isConnected()) 
        {
            log_debug("update freq and mode ...."); 
            rigController->requestCurrentFrequencyMode();
        }

        // Settings saved while transmitting, now perhaps back on receive.
        tryApplyPendingSettings_();
     }
     else if (timerId == ID_TIMER_WATERFALL)
     {
          if (m_panelWaterfall->checkDT()) {
              m_panelWaterfall->setRxFreq(FDMDV_FCENTRE - g_RxFreqOffsetHz.load(std::memory_order_relaxed));
              m_panelWaterfall->m_newdata = true;
              m_panelWaterfall->setColor(wxGetApp().appConfiguration.waterfallColor);
              m_panelWaterfall->addOffset(freedvInterface.getCurrentRxModemOffset());
              m_panelWaterfall->setMistuneState(plotMistuneState_());
              m_panelWaterfall->setSync(syncState ? true : false);
              m_panelWaterfall->Refresh();
          }
      }
      else if (timerId == ID_TIMER_SPECTRUM)
      {
          m_panelSpectrum->setRxFreq(FDMDV_FCENTRE - g_RxFreqOffsetHz.load(std::memory_order_relaxed));
    
          // Note: each element in this combo box is a numeric value starting from 1,
          // so just incrementing the selected index should get us the correct results.
          m_panelSpectrum->setNumAveraging(wxGetApp().appConfiguration.currentSpectrumAveraging + 1);
          m_panelSpectrum->addOffset(freedvInterface.getCurrentRxModemOffset());
          m_panelSpectrum->setSync(syncState ? true : false);
          m_panelSpectrum->setMistuneState(plotMistuneState_());
          m_panelSpectrum->m_newdata = true;
          m_panelSpectrum->Refresh();
      }
      else if (timerId == ID_TIMER_SPEECH_IN)
      {
          int numSpeechIn = DrainPlotFifo(g_plotSpeechInFifoAfterAGC, speechInPlotSamplesAfterAGC,
                                          WAVEFORM_PLOT_BUF, PLOT_BUF_MULTIPLIER * WAVEFORM_PLOT_BUF, plotSpeechInEmptyTicks_);
          if (numSpeechIn > 0)
          {
              m_panelSpeechIn->add_new_short_samples(speechInPlotSamplesAfterAGC, numSpeechIn, 32767);
              m_panelSpeechIn->refreshData();
          }
      }
      else if (timerId == ID_TIMER_SPEECH_OUT)
      {
          int numSpeechOut = DrainPlotFifo(g_plotSpeechOutFifo, speechOutPlotSamples,
                                           WAVEFORM_PLOT_BUF, PLOT_BUF_MULTIPLIER * WAVEFORM_PLOT_BUF, plotSpeechOutEmptyTicks_);
          if (numSpeechOut > 0)
          {
              m_panelSpeechOut->add_new_short_samples(speechOutPlotSamples, numSpeechOut, 32767);
              m_panelSpeechOut->refreshData();
          }
      }
      else if (timerId == ID_TIMER_DEMOD_IN)
      {
          numDemodIn = DrainPlotFifo(g_plotDemodInFifo, demodInPlotSamples,
                                     WAVEFORM_PLOT_BUF, PLOT_BUF_MULTIPLIER * WAVEFORM_PLOT_BUF, plotDemodInEmptyTicks_);
          if (numDemodIn > 0)
          {
              m_panelDemodIn->add_new_short_samples(demodInPlotSamples, numDemodIn, 32767);
              m_panelDemodIn->refreshData();
          }
      }
      else if (timerId == ID_TIMER_LEVEL_METER_TX)
      {
          // Level meter only, handled below. Kept out of the branch below,
          // which (e.g. the voice keyer) expects to run once per DT.
      }
      else if (timerId == ID_TIMER_SNR)
      {
          // Only the SNR plot here: everything below goes by time passing
          // (the SNR filter, the voice keyer, how long since sync was lost)
          // and so must only happen once per DT, on ID_TIMER_UPDATE_OTHER.
          if (!halfDuplexState || !txState)
          {
              float snr = freedvInterface.getSync() ? g_snr : NO_SNR_VAL;
              snr = std::min(snr, (float)MAX_SNR_VAL);
              snr = std::max(snr, (float)NO_SNR_VAL);
              m_panelSNR->add_new_sample(snr);
              m_panelSNR->refreshData();
          }
      }
      else
      {
         // Update average magnitudes
         float rxSpectrum[MODEM_STATS_NSPEC];
         memset(rxSpectrum, 0, sizeof(float) * MODEM_STATS_NSPEC);
         bool txNotInFullDuplex = halfDuplexState && txState;
         if (!txNotInFullDuplex)
         {
             while (g_avmag.numUsed() >= MODEM_STATS_NSPEC)
             {
                 g_avmag.read(rxSpectrum, MODEM_STATS_NSPEC);
                 for (int index = 0; index < MODEM_STATS_NSPEC; index++)
                 {
                     g_avmag_waterfall[index] = BETA * g_avmag_waterfall[index] + (1.0 - BETA) * rxSpectrum[index];
                 }
                 memcpy(g_avmag_spectrum, g_avmag_waterfall, sizeof(g_avmag_waterfall));
              }
         }
         else
         {
            // Assume zero spectrum to avoid waterfall artifacts. Note:
            // this display's dB scale runs 0 (loudest) to MIN_MAG_DB
            // (quietest) -- memset()'ing to zero bytes sets every bin to
            // 0.0 dB, the *loudest* possible value, not silence, which
            // painted the waterfall solid instead of blanking it. Fill
            // with MIN_MAG_DB instead so it actually reads as quiet/black.
            std::fill_n(g_avmag_waterfall, MODEM_STATS_NSPEC, MIN_MAG_DB);
            memcpy(g_avmag_spectrum, g_avmag_waterfall, sizeof(g_avmag_waterfall));
         }

         // Synchronize changes with Filter dialog
         if (m_filterDialog != nullptr)
         {
             // Sync Filter dialog as well
             m_filterDialog->syncVolumes();

             if (m_filterDialog->haveVolumesBeenChanged())
             {
                syncSpeakerLevelWithConfiguration();
            }
         }

        // SNR text box and gauge ------------------------------------------------------------

        // LP filter freedvInterface.getCurrentRxModemStats()->snr_est some more to stabilise the
        // display. freedvInterface.getCurrentRxModemStats()->snr_est already has some low pass filtering
        // but we need it fairly fast to activate squelch.  So we
        // optionally perform some further filtering for the display
        // version of SNR.  The "Slow" checkbox controls the amount of
        // filtering.  The filtered snr also controls the squelch

        float snr_limited;
        // some APIs pass us invalid values, so lets trap it rather than bombing
        float snrEstimate = freedvInterface.getSNREstimate();
        if (!(isnan(snrEstimate) || isinf(snrEstimate)) && syncState) {
            g_snr = m_snrBeta*g_snr + (1.0 - m_snrBeta)*snrEstimate;
        }
        snr_limited = g_snr;
        if (snr_limited < -5.0) snr_limited = -5.0;
        if (snr_limited > 40.0) snr_limited = 40.0;
        wxString snrString = wxString::Format(SNR_FORMAT_STR, (int)(g_snr + 0.5));

        if (syncState)
        {
            m_textSNR->SetLabel(snrString);
            m_gaugeSNR->SetValue((int)(snr_limited+5));
        }
        else
        {
            m_textSNR->SetLabel(NO_SNR_LABEL);
            m_gaugeSNR->SetValue(0);
        }

        // sync LED (Colours don't work on Windows) ------------------------

        auto state = g_State.load(std::memory_order_acquire);
        if (m_textSync->IsEnabled())
        {
            auto oldColor = m_textSync->GetForegroundColour();
            wxColour newColor = state ? wxColour( 0, 255, 0 ) : wxColour( 255, 0, 0 ); // green if sync, red otherwise
        
            if (state) 
            {
                if (g_prev_State.load(std::memory_order_acquire) == 0) 
                {
                    g_resyncs.fetch_add(1, std::memory_order_relaxed);
                
                    // Auto-reset stats if we've gone long enough since losing sync.
                    // NOTE: m_timeSinceSyncLoss is in milliseconds.
                    if (m_timeSinceSyncLoss >= wxGetApp().appConfiguration.statsResetTimeSecs * 1000)
                    {
                        resetStats_();
                        
                        // Clear RX text to reduce the incidence of incorrect callsigns extracted with
                        // the PSK Reporter callsign extraction logic.
                        m_txtCtrlCallSign->SetValue(EMPTY_STR);
                        m_cboLastReportedCallsigns->SetValue(EMPTY_STR);
                        m_cboLastReportedCallsigns->Enable(m_lastReportedCallsignListView->GetItemCount() > 0);
                        memset(m_callsign, 0, MAX_CALLSIGN);
                        m_pcallsign = m_callsign;
            
                        // Get current time to enforce minimum sync time requirement for PSK Reporter.
                        g_sync_time = time(0);
            
                        freedvInterface.resetReliableText();
                    }
                }
                m_timeSinceSyncLoss = 0;
            }
            else
            {
                // Counts the amount of time since losing sync. Once we exceed
                // wxGetApp().appConfiguration.statsResetTimeSecs, we will reset the stats. 
                m_timeSinceSyncLoss += _REFRESH_TIMER_PERIOD;
            }
        
            if (oldColor != newColor)
            {
                m_textSync->SetForegroundColour(newColor);
                m_textSync->SetLabel(MODEM_LABEL);
                m_textSync->Refresh();
            }
        }
        g_prev_State.store(state, std::memory_order_release);

        // We should only report to reporters when all of the following are true:
        // a) The callsign encoder indicates a valid callsign has been received.
        // b) We detect a valid format callsign in the text (see https://en.wikipedia.org/wiki/Amateur_radio_call_signs).
        // c) We don't currently have a pending report to add to the outbound list for the active callsign.
        // When the above is true, capture the callsign and current SNR and add to the PSK Reporter object's outbound list.
        if (!syncState)
        {
            // The over has ended (or sync was lost): the next decode, even of
            // the same callsign on the same frequency, is a new report.
            syncedCallsign_.clear();
            lastReportedCallsign_.clear();
            lastReportedFrequency_ = 0;
        }
        if (wxGetApp().m_reporters.size() > 0 && wxGetApp().appConfiguration.reportingConfiguration.reportingEnabled)
        {
            const char* text = freedvInterface.getReliableText();
            assert(text != nullptr);

            wxString wxCallsign; 
            if (text != nullptr && strlen(text) > 0) wxCallsign = text;

            delete[] text;
        
            auto pendingSnr = (int)(g_snr + 0.5);
            if (wxCallsign.Length() > 0)
            {
                freedvInterface.resetReliableText();

                // The whole received text has to be the callsign: matching any
                // callsign-like part of it reported "109HA2376" as "109HA".
                if (Callsign::IsValid(wxCallsign))
                {
                    const wxString& rxCallsign = wxCallsign;
                    std::string pendingCallsign = rxCallsign.ToStdString();

                    wxString freqString;
                    if (wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz)
                    {
                        double freq = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency.get() / 1000.0;
                        freqString = wxNumberFormatter::ToString(freq, 1);
                    }
                    else
                    {
                        double freq = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency.get() / 1000000.0;
                        freqString = wxNumberFormatter::ToString(freq, 4);
                    }

                    if ((m_lastReportedCallsignListView->GetItemCount() == 0 || 
                        m_lastReportedCallsignListView->GetItemText(0, 0) != rxCallsign ||
                        m_lastReportedCallsignListView->GetItemText(0, 1) != freqString) ||
                        (m_lastReportedCallsignListView->GetItemCount() > 0 && m_lastReportedCallsignListView->GetItemTextColour(0) == wxColour(160, 160, 160)))
                    {
                        auto currentTime = wxDateTime::Now();
                        wxString currentTimeAsString = EMPTY_STR;
                        
                        if (wxGetApp().appConfiguration.reportingConfiguration.useUTCForReporting)
                        {
                            currentTime = currentTime.ToUTC();
                        }
                        currentTimeAsString.Printf(CURRENT_TIME_FORMAT_STR, currentTime.FormatISODate(), currentTime.FormatISOTime());
                        
                        auto index = m_lastReportedCallsignListView->InsertItem(0, rxCallsign, 0);
                        m_lastReportedCallsignListView->SetItem(index, 1, freqString);
                        m_lastReportedCallsignListView->SetItem(index, 2, currentTimeAsString);

                        // Make sure all columns are wide enough to show contents
                        m_lastReportedCallsignListView->SetColumnWidth(0, getIdealStationsHeardColumnLength_(0));
                        m_lastReportedCallsignListView->SetColumnWidth(1, getIdealStationsHeardColumnLength_(1));
                        m_lastReportedCallsignListView->SetColumnWidth(2, getIdealStationsHeardColumnLength_(2));
                    }
                    
                    wxString snrAsString;
                    snrAsString.Printf(SNR_FORMAT_STR_NO_DB, g_snr);
                    auto index = m_lastReportedCallsignListView->GetTopItem();
                    m_lastReportedCallsignListView->SetItem(index, 3, snrAsString);
                    m_lastReportedCallsignListView->SetColumnWidth(3, getIdealStationsHeardColumnLength_(3));
                    
                    m_cboLastReportedCallsigns->SetText(rxCallsign);
                    m_cboLastReportedCallsigns->Enable(m_lastReportedCallsignListView->GetItemCount() > 0);
           
                    if (wxGetApp().appConfiguration.rigControlConfiguration.hamlibUseForPTT)
                    {
                        auto rigController = snapshotRigFrequencyController();
                        if (rigController != nullptr)
                        {
                            rigController->requestCurrentFrequencyMode();
                        }
                    }
            
                    int64_t freq = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency;

                    // Only report if there's a valid reporting frequency and if we're not playing 
                    // a recording through ourselves (to avoid false reports).
                    if (freq > 0)
                    {
                        long long freqLongLong = freq;
                        log_info(
                            "Reporting callsign %s @ SNR %d, freq %lld to reporting services.\n", 
                            pendingCallsign.c_str(), 
                            pendingSnr,
                            freqLongLong);
        
                        // (A new callsign, or the same one on another frequency,
                        // is a new report, as is the first decode of each over;
                        // the same one again within an over is only passed to
                        // FreeDV Reporter, to keep the station highlighted
                        // there. Neither while playing a recording through
                        // ourselves, which would be a false report.)
                        bool newReport = pendingCallsign != lastReportedCallsign_ || freq != lastReportedFrequency_;
                        syncedCallsign_ = pendingCallsign;
                        if (g_playFileFromRadio.load(std::memory_order_acquire))
                        {
                            // Nothing reported.
                        }
                        else if (newReport)
                        {
                            lastReportedCallsign_ = pendingCallsign;
                            lastReportedFrequency_ = freq;
                            for (auto& obj : wxGetApp().m_reporters)
                            {
                                obj->addReceiveRecord(
                                    pendingCallsign,
                                    freedvInterface.getCurrentModeStr(),
                                    freq,
                                    pendingSnr);
                            }
                        }
                        else if (wxGetApp().m_sharedReporterObject)
                        {
                            wxGetApp().m_sharedReporterObject->addReceiveRecord(
                                pendingCallsign,
                                freedvInterface.getCurrentModeStr(),
                                freq,
                                pendingSnr
                            );
                        }
                    }
                }
                else
                {
                    log_info("Received text \"%s\" is not a callsign; not reporting it",
                             (const char*)wxCallsign.ToUTF8());
                }
            }
            else if (
                wxGetApp().m_sharedReporterObject && 
                syncState)
            {               
                // Special case for RADE: report that we're receiving *something*
                // while there's sync but no new callsign - as the station
                // decoded since sync was gained, or '--' if none has been yet.
                int64_t freq = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency;

                // Only report if there's a valid reporting frequency and if we're not playing 
                // a recording through ourselves (to avoid false reports).
                wxGetApp().m_reportCounter = (wxGetApp().m_reportCounter + 1) % 10;
                if (freq > 0 && wxGetApp().m_reportCounter == 0)
                {
                    wxGetApp().m_reportCounter = 0;
                    if (!g_playFileFromRadio.load(std::memory_order_acquire))
                    {                
                        wxGetApp().m_sharedReporterObject->addReceiveRecord(
                            syncedCallsign_,
                            freedvInterface.getCurrentModeStr(),
                            freq,
                            pendingSnr
                        );
                    }
                }
            }
        }
    
        // Run time update of EQ filters -----------------------------------

        g_mutexProtectingCallbackData.Lock();

        bool micEqEnableOld = g_rxUserdata->micInEQEnable.load(std::memory_order_relaxed);
        bool spkrEqEnableOld = g_rxUserdata->spkOutEQEnable.load(std::memory_order_relaxed);

        if (m_newMicInFilter.load(std::memory_order_relaxed) || m_newSpkOutFilter.load(std::memory_order_relaxed) ||
            micEqEnableOld != wxGetApp().appConfiguration.filterConfiguration.micInChannel.eqEnable ||
            spkrEqEnableOld != wxGetApp().appConfiguration.filterConfiguration.spkOutChannel.eqEnable) {
            
            deleteEQFilters(g_rxUserdata);
        
            g_rxUserdata->micInEQEnable.store(wxGetApp().appConfiguration.filterConfiguration.micInChannel.eqEnable, std::memory_order_relaxed);
            g_rxUserdata->spkOutEQEnable.store(wxGetApp().appConfiguration.filterConfiguration.spkOutChannel.eqEnable, std::memory_order_relaxed);

            if (m_newMicInFilter.load(std::memory_order_relaxed) || m_newSpkOutFilter.load(std::memory_order_relaxed))
            {
                if (g_nSoundCards.load(std::memory_order_relaxed) == 1)
                {
                    designEQFilters(g_rxUserdata, wxGetApp().appConfiguration.audioConfiguration.soundCard1Out.sampleRate, 0);
                }
                else
                {   
                    designEQFilters(g_rxUserdata, wxGetApp().appConfiguration.audioConfiguration.soundCard2Out.sampleRate, wxGetApp().appConfiguration.audioConfiguration.soundCard2In.sampleRate);
                }
            }

            m_newMicInFilter.store(false, std::memory_order_relaxed);
            m_newSpkOutFilter.store(false, std::memory_order_relaxed);
        }
        g_mutexProtectingCallbackData.Unlock();

        // update stats on main page
        wxString modeString; 
        modeString = MODE_RADE_FORMAT_STR; // optimization to reduce allocs
        bool relayout = 
            m_textCurrentDecodeMode->GetLabel() != modeString &&
            !realigned_;
        m_textCurrentDecodeMode->SetLabel(modeString);
        if (relayout)
        {
            // XXX - force resize events to make mode string re-center itself.
            wxSize minSize = GetSize();
            auto w = minSize.GetWidth();
            auto h = minSize.GetHeight();

            CallAfter([=, this]()
            {
                SetSize(w, h);
            });
            CallAfter([=, this]()
            {
                SetSize(w + 1, h + 1);
            });
            CallAfter([=, this]()
            {
                SetSize(w, h);
            });
            
            realigned_ = true;
        }

        wxString freqOffset = wxString::Format(FRQ_OFF_FMT, freedvInterface.getCurrentRxModemOffset());
        m_textFreqOffset->SetLabel(freqOffset);

        m_textBits->SetLabel(BITS_UNK_LABEL);
        m_textErrors->SetLabel(ERRS_UNK_LABEL);
        m_textBER->SetLabel(BER_UNK_LABEL);
        m_textSyncMetric->SetLabel(SYNC_UNK_LABEL);
        m_textCodec2Var->SetLabel(VAR_UNK_LABEL);
        m_textClockOffset->SetLabel(CLK_OFF_UNK_LABEL);

        /* FIFO and PortAudio under/overflow debug counters */
        if (optionsDlg != nullptr)
        {
            optionsDlg->DisplayFifoPACounters();
        }

    
        // Voice Keyer state machine
        VoiceKeyerProcessEvent(VK_DT);
    }
    
    if (timerId == ID_TIMER_DEMOD_IN && !txState && m_RxRunning.load(std::memory_order_acquire))
    {
        // Level meter, RX: peak level of the radio's audio. Peak reading,
        // instant attack, then decays the linear peak by LEVEL_BETA per tick.
        // Only the samples this tick read are valid (see DrainPlotFifo()).
        int maxDemodIn = 0;
        for(int i=0; i<numDemodIn; i++)
        {
            if (maxDemodIn < abs(demodInPlotSamples[i]))
            {
                maxDemodIn = abs(demodInPlotSamples[i]);
            }
        }

        if (maxDemodIn > m_maxLevel)
            m_maxLevel = maxDemodIn;

        float maxScaled = m_maxLevel == 0 ? -LEVEL_GAUGE_MIN_DB : 20.0f * std::log10((float)m_maxLevel/32767.0f); // log(0) is undefined
        m_gaugeLevel->SetZoneColours(false);
        m_gaugeLevel->SetLevelDb(maxScaled);
        m_maxLevel *= LEVEL_BETA;
    }
    else if (timerId == ID_TIMER_LEVEL_METER_TX && txState)
    {
        // Level meter, TX: peak level of the raw mic audio, read from the
        // sound card callback rather than the TX pipeline (whose input
        // arrives in bursts paced by the modem's frame size). PPM-style
        // ballistics: instant attack, constant dB/sec decay. While a file
        // plays in place of the mic (e.g. the voice keyer), the file's level
        // is shown instead.
        bool playingFile = g_playFileToMicIn.load(std::memory_order_acquire);
        GenericFIFO<short>& levelFifo = playingFile ? g_levelMeterTxVkFifo : g_levelMeterTxRawFifo;
        (playingFile ? g_levelMeterTxRawFifo : g_levelMeterTxVkFifo).reset();
        int available = levelFifo.numUsed();
        int toRead = std::min(available, LEVEL_METER_TX_RAW_BUF_MAX);
        int maxSpeechIn = 0;
        if (toRead > 0 && levelFifo.read(speechInRawSamplesTxLevel, toRead) == 0)
        {
            for (int i = 0; i < toRead; i++)
            {
                if (maxSpeechIn < abs(speechInRawSamplesTxLevel[i]))
                {
                    maxSpeechIn = abs(speechInRawSamplesTxLevel[i]);
                }
            }
        }

        float instantDb = maxSpeechIn == 0 ? -LEVEL_GAUGE_MIN_DB : 20.0f * std::log10((float)maxSpeechIn/32767.0f); // log(0) is undefined
        if (instantDb > m_maxLevelDbTx)
        {
            m_maxLevelDbTx = instantDb;
        }
        else
        {
            m_maxLevelDbTx -= LEVEL_METER_TX_DECAY_DB_PER_SEC * LEVEL_METER_TX_REFRESH_PERIOD_SEC;
            if (m_maxLevelDbTx < -LEVEL_GAUGE_MIN_DB)
            {
                m_maxLevelDbTx = -LEVEL_GAUGE_MIN_DB;
            }
        }

        m_gaugeLevel->SetZoneColours(true);
        m_gaugeLevel->SetLevelDb(m_maxLevelDbTx);

        // AGC gain plot (evaluation aid, see AGC_GAIN_PLOT_* in defines.h).
        m_panelAgcGain->add_new_sample(g_agcAppliedGainDb.load(std::memory_order_relaxed));
        m_panelAgcGain->refreshData();
    }
    else if (timerId == ID_TIMER_LEVEL_METER_TX)
    {
        // Not transmitting: discard what the mic callback (or a file playing
        // to the mic) captured so the next transmission doesn't start by
        // displaying stale audio.
        g_levelMeterTxRawFifo.reset();
        g_levelMeterTxVkFifo.reset();
    }
}
#endif

void MainFrame::topFrame_OnClose( wxCloseEvent& event )
{
    if (terminating_)
    {
        // A previous close request already kicked off the async RX/PTT
        // shutdown below, which calls Destroy() itself once done (see
        // OnTogBtnOnOff()) -- nothing left to do here. This guards more than
        // just the m_reporterDialog dereference below: m_RxRunning isn't
        // cleared until deep inside that shutdown (stopRxStream(), called
        // after the rig-disconnect code), so a repeat close request arriving
        // first would otherwise fall into the `if (m_RxRunning)` block again
        // and re-enter OnTogBtnOnOff() a second time concurrently with the
        // shutdown already in progress.
        return;
    }

    if (onOffInProgress_)
    {
        // A Start or Stop is still being carried out on its own thread, and
        // closing now would destroy this window under it: stopRxStream()
        // lets go of stoppingMutex while it waits for the UI thread, and the
        // flag the close would check (m_RxRunning) has already been cleared
        // by then, so nothing here would wait for it to finish. The user
        // can close once the On/Off button is back.
        if (event.CanVeto())
        {
            event.Veto();
            return;
        }

        // Nothing to veto with: the session is ending around us (a log out,
        // the window manager forcing the close), and refusing would leave
        // the process behind. Wait the worker out instead -- briefly, and
        // pumping the loop, because it's a UI turn that runs what the worker
        // queued there, and that's what clears the flag.
        auto offDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (onOffInProgress_ && std::chrono::steady_clock::now() < offDeadline)
        {
            wxGetApp().SafeYield(nullptr, false);
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }

        if (onOffInProgress_)
        {
            // Going on anyway, as the close can't be refused, but it can't
            // be done cleanly either. With the session up, the Stop asked
            // for below can't begin while the On/Off button is disabled:
            // the window then goes only once a Stop that's already running
            // finishes (a Start's worker doesn't close it). With m_RxRunning
            // already clear, the window is destroyed while the worker may
            // still be using it.
            log_warn("On/Off still running after 10s; going on with the close without it finishing");
        }
    }

    if (closingReporterDialog_)
    {
        // Another request to close (say, a second click on the close button)
        // while the one before it waits below for the Reporter dialog's last
        // messages. Going on would destroy the dialog, and this window, out
        // from under that one, which finishes closing by itself.
        if (event.CanVeto())
        {
            event.Veto();
        }
        return;
    }

    if (m_reporterDialog != nullptr)
    {
        // Grab and save the final position explicitly rather than relying
        // solely on OnMove's live tracking -- Close()/Destroy() below trigger
        // one last stray wxEVT_MOVE reporting a position with the title bar's
        // height already stripped off, so position tracking must be stopped
        // first or that stray event silently overwrites the correct value
        // saved here.
        auto pos = m_reporterDialog->GetPosition();
        wxGetApp().appConfiguration.reporterWindowLeft = pos.x;
        wxGetApp().appConfiguration.reporterWindowTop = pos.y;
        m_reporterDialog->stopTrackingPosition();

        m_reporterDialog->setReporter(nullptr);
        closingReporterDialog_ = true;
        wxGetApp().SafeYield(nullptr, false); // make sure we handle any remaining Reporter messages before dispose
        closingReporterDialog_ = false;
        m_reporterDialog->Close();
        m_reporterDialog->Destroy();
        m_reporterDialog = nullptr;
    }

    if (m_RxRunning.load(std::memory_order_acquire))
    {
        if (m_btnTogPTT->GetValue())
        {
            // Stop PTT first
            togglePTT();
        }
        
        // Stop execution.
        terminating_ = true;
        wxCommandEvent* offEvent = new wxCommandEvent(wxEVT_COMMAND_TOGGLEBUTTON_CLICKED, m_togBtnOnOff->GetId());
        offEvent->SetEventObject(m_togBtnOnOff);
        m_togBtnOnOff->SetValue(false);
        OnTogBtnOnOff(*offEvent);
        delete offEvent;
    } 
    else
    {
        TopFrame::topFrame_OnClose(event);
    }
}

//-------------------------------------------------------------------------
// OnExit()
//-------------------------------------------------------------------------
void MainFrame::OnExit(wxCommandEvent&)
{
    if (onOffInProgress_)
    {
        // As in topFrame_OnClose().
        return;
    }

    if (m_RxRunning.load(std::memory_order_acquire))
    {
        if (m_btnTogPTT->GetValue())
        {
            // Stop PTT first
            togglePTT();
        }
        
        // Stop execution.
        terminating_ = true;
        wxCommandEvent* offEvent = new wxCommandEvent(wxEVT_COMMAND_TOGGLEBUTTON_CLICKED, m_togBtnOnOff->GetId());
        offEvent->SetEventObject(m_togBtnOnOff);
        m_togBtnOnOff->SetValue(false);
        OnTogBtnOnOff(*offEvent);
        delete offEvent;
    } 
    else
    {
        Destroy();
    }
}

void MainFrame::performFreeDVOn_()
{
    log_debug("Start .....");
    isModemRunning.store(false, std::memory_order_release);
    endingTx.store(false, std::memory_order_release);
    g_voice_keyer_tx.store(false, std::memory_order_release);
    g_tx.store(false, std::memory_order_release);

    // Nothing from a previous session should keep RX muted.
    g_rxMutedUntilNs.store(0, std::memory_order_release);
    
    m_timeSinceSyncLoss = 0;
    syncState_ = false;
    lastReportedCallsign_.clear();
    lastReportedFrequency_ = 0;
    syncedCallsign_.clear();

    executeOnUiThreadAndWait_([&]() 
    {
        // Blank out spectrum plots. Note: this display's dB scale runs 0
        // (loudest) to MIN_MAG_DB (quietest) -- memset()'ing to zero bytes
        // sets every bin to 0.0 dB, the *loudest* possible value, not
        // silence. Fill with MIN_MAG_DB instead so it actually reads as
        // quiet/black.
        std::fill_n(g_avmag_waterfall, MODEM_STATS_NSPEC, MIN_MAG_DB);
        std::fill_n(g_avmag_spectrum, MODEM_STATS_NSPEC, MIN_MAG_DB);

        // Reset plot FIFOs
        g_plotDemodInFifo.reset();
        g_plotSpeechOutFifo.reset();
        g_levelMeterTxRawFifo.reset();
        g_plotSpeechInFifoAfterAGC.reset();

        // m_callsign/m_pcallsign are also written by UI handlers (callsign
        // clear/edit controls stay live while this worker runs), so reset
        // them here, on the UI thread.
        memset(m_callsign, 0, sizeof(m_callsign));
        m_pcallsign = m_callsign;
        m_txtCtrlCallSign->SetValue(wxT(""));
        m_lastReportedCallsignListView->DeleteAllItems();
        restoreCallsignListFromCsv_();
        m_cboLastReportedCallsigns->Enable(m_lastReportedCallsignListView->GetItemCount() > 0);
        m_cboLastReportedCallsigns->SetText(wxT(""));
        
        m_logQSO->Disable();
    });
    
    freedvInterface.resetReliableText();
    
    //
    // Start Running -------------------------------------------------
    //

    vk_state = VK_IDLE;

    // modify some button states when running
    executeOnUiThreadAndWait_([&]() 
    {
        m_textSync->Enable();
        m_textCurrentDecodeMode->Enable();
        
        // Default voice keyer sample rate to 8K. The exact voice keyer
        // sample rate will be determined when the .wav file is loaded.
        g_sfTxFs.store(FS, std::memory_order_release);
    
        startModem_();

        // Create logger object
        if (wxGetApp().appConfiguration.reportingConfiguration.reportingEnabled &&
            wxGetApp().appConfiguration.reportingConfiguration.udpReportingEnabled)
        {
            wxGetApp().logger = std::make_shared<WSJTXNetworkLogger>(
                (const char*)wxGetApp().appConfiguration.reportingConfiguration.udpReportingHostname.get().ToUTF8(),
                wxGetApp().appConfiguration.reportingConfiguration.udpReportingPort);
        }
    
        g_error_hist = new short[MODEM_STATS_NC_MAX*2];
        g_error_histn = new short[MODEM_STATS_NC_MAX*2];
        int i;
        for(i=0; i<2*MODEM_STATS_NC_MAX; i++) {
            g_error_hist[i] = 0;
            g_error_histn[i] = 0;
        }

        // This session starts with the settings as they are now: only
        // changes from here on need applying to it.
        pendingChangeEffects_ = 0;
    });

    g_State.store(0, std::memory_order_release);
    g_prev_State.store(0, std::memory_order_release);
    g_snr = 0.0;
    g_half_duplex.store(wxGetApp().appConfiguration.halfDuplexMode, std::memory_order_release);

    m_maxLevel = 0;
    m_maxLevelDbTx = -LEVEL_GAUGE_MIN_DB;
    executeOnUiThreadAndWait_([&]() 
    {
        m_gaugeLevel->Reset();
        
        if (wxGetApp().logger != nullptr)
        {
            m_logQSO->Enable(true);
        }
    });
    
    // attempt to start sound cards and tx/rx processing
    std::promise<bool> tmpPromise;
    std::future<bool> tmpFuture = tmpPromise.get_future();

    // Note: this executes on the UI thread as macOS may need to display popups
    // to process this request.
    CallAfter([&]() {
        VerifyMicrophonePermissions(tmpPromise);
    });

    tmpFuture.wait();
    
    if (tmpFuture.get())
    {
        bool soundCardSetupValid = false;
        executeOnUiThreadAndWait_([&]() {
            soundCardSetupValid = validateSoundCardSetup();
        });
        
        if (soundCardSetupValid)
        {
            // The reporter list is used from the UI thread, so it's only
            // changed there.
            executeOnUiThreadAndWait_([&]() {
                wxGetApp().m_reporters.clear();
            });
            
            startRxStream();

            if (m_RxRunning.load(std::memory_order_acquire))
            {
                // Enable Tune button if TX is valid.
                if (g_nSoundCards.load(std::memory_order_acquire) > 1)
                {
                    executeOnUiThreadAndWait_([&]() {
                        m_btnTogTune->Enable(true);
                    });
                }

                openRigControllers_();
                    
                startReporting_();

                if (wxGetApp().appConfiguration.rigControlConfiguration.useSerialPTTInput)
                {
                    OpenPTTInPort();
                }

                executeOnUiThreadAndWait_([&]() 
                {
                    m_sliderMicSpkrLevel->Enable(true);
                    startSessionTimers_();
                });

                isModemRunning.store(true, std::memory_order_release);
            }
        }
    }
    else
    {
        executeOnUiThreadAndWait_([&]() 
        {
            wxMessageBox(_("Microphone permissions must be granted to FreeDV for it to function properly."), _("Error"), wxOK | wxICON_ERROR, this);
        });
    }
}

void MainFrame::performFreeDVOff_()
{
    log_debug("Stop .....");
    
    //
    // Stop Running -------------------------------------------------
    //

    isModemRunning.store(false, std::memory_order_release);

#ifdef _USE_TIMER
    executeOnUiThreadAndWait_([&]() 
    {
        // Disable Tune mode if needed
        if (m_btnTogTune->GetValue())
        {
            m_btnTogTune->SetValue(false);
            
            // Ensures that Tune button actions are actually run to stop transmitting the tone.
            wxCommandEvent tmpEvent;
            OnTogBtnTune(tmpEvent);
        }
        
        m_sliderMicSpkrLevel->Enable(false);
        m_btnTogTune->Enable(false);

        stopSessionTimers_();

        // Whatever Settings changed for this session goes with it: the next
        // Start reads it all afresh.
        pendingChangeEffects_ = 0;
    });
#endif // _USE_TIMER
    
    closeRigControllers_();

    // Whether or not it's still set to be used: it may have been turned off
    // in Settings since it was opened.
    ClosePTTInPort();
    
    executeOnUiThreadAndWait_([&]() 
    {
        m_btnTogPTT->SetValue(false);
        VoiceKeyerProcessEvent(VK_SPACE_BAR);
    });
    
    stopRxStream();

    // A file standing in for the radio, and any recording, stop with the
    // radio: otherwise the status bar and the Tools menu go on saying
    // they're running, and the files stay open, which leaves a recording
    // without the lengths its header still owes (so unreadable) until
    // FreeDV exits. Only once the streams have stopped: the pipeline's
    // record steps write what's still queued for their files as they're
    // torn down, so closing the files before then would lose the end of
    // each recording.
    executeOnUiThreadAndWait_([&]()
    {
        StopPlaybackFileFromRadio();
        StopRecFileFromRadio();
        StopRecFileFromDecoder();
        StopRecFileFromMic();
    });

    stopReporting_();
    
    // FreeDV clean up.
    delete[] g_error_hist;
    g_error_hist = nullptr;
    delete[] g_error_histn;
    g_error_histn = nullptr;
    stopModem_();
    
    m_newMicInFilter.store(true, std::memory_order_release);
    m_newSpkOutFilter.store(true, std::memory_order_release);
    

    executeOnUiThreadAndWait_([&]() 
    {
        m_textSync->Disable();
        m_textCurrentDecodeMode->Disable();

        m_togBtnAnalog->Disable();
        m_btnTogPTT->Disable();
        m_togBtnVoiceKeyer->Disable();
        
        m_logQSO->Enable(canLogQso_());

        // Make sure QSY button becomes disabled after stop.
        if (m_reporterDialog != nullptr)
        {
            m_reporterDialog->refreshQSYButtonState();
        }
    });
}

void MainFrame::setReliableTextCallsign_()
{
    // As much of the callsign as RADE's reliable text carries (V2 streams it
    // alongside the voice, so compound callsigns fit).
    constexpr size_t MAX_CALLSIGN_LENGTH = REPORTING_CALLSIGN_MAX_LENGTH;
    char callsign[MAX_CALLSIGN_LENGTH + 1] = { 0 };
    strncpy(callsign, wxGetApp().appConfiguration.reportingConfiguration.reportingCallsign.get().ToUTF8(), MAX_CALLSIGN_LENGTH);
    log_info("Setting callsign to %s", callsign);
    freedvInterface.setReliableText(callsign);
}

void MainFrame::startModem_()
{
    freedvInterface.start(wxGetApp().appConfiguration.fifoSizeMs, wxGetApp().appConfiguration.reportingConfiguration.reportingEnabled, wxGetApp().appConfiguration.debugVerbose);

    // Text field/callsign callbacks.
    if (wxGetApp().appConfiguration.reportingConfiguration.reportingEnabled)
    {
        setReliableTextCallsign_();
    }

    log_debug("freedv_get_n_speech_samples(tx): %d", freedvInterface.getTxNumSpeechSamples());
    log_debug("freedv_get_speech_sample_rate(tx): %d", freedvInterface.getTxSpeechSampleRate());

    // adjust spectrum and waterfall freq scaling base on mode
    m_panelSpectrum->setFreqScale(MODEM_STATS_NSPEC*((float)MAX_F_HZ/(freedvInterface.getTxModemSampleRate()/2)));
    m_panelWaterfall->setFs(freedvInterface.getTxModemSampleRate());
}

void MainFrame::stopModem_()
{
    // stop() is also reachable from OnExit() while a worker is mid-shutdown;
    // serialize with the same mutex OnExit uses so only one of them actually
    // runs it (stop() itself is idempotent as a backstop).
    std::unique_lock<std::recursive_mutex> lk(stoppingMutex);
    freedvInterface.stop();
}

void MainFrame::startReporting_()
{
    // Initialize PSK Reporter reporting.
    if (wxGetApp().appConfiguration.reportingConfiguration.reportingEnabled)
    {        
        if (wxGetApp().appConfiguration.reportingConfiguration.reportingCallsign.get().ToStdString() == "" || wxGetApp().appConfiguration.reportingConfiguration.reportingGridSquare.get().ToStdString() == "")
        {
            executeOnUiThreadAndWait_([&]() 
            {
                wxMessageBox(_("Reporting requires a valid callsign and grid square in Tools->Settings. Reporting will be disabled."), _("Error"), wxOK | wxICON_ERROR, this);
            });
        }
        else
        {
            std::vector<std::shared_ptr<IReporter>> reporters;
            auto csvPath = wxGetApp().appConfiguration.reportingConfiguration.csvLogFilePath.get();
            reporters.push_back(std::make_shared<CsvReporter>(csvPath.ToStdString()));

            if (wxGetApp().appConfiguration.reportingConfiguration.pskReporterEnabled)
            {
                auto pskReporter =
                    std::make_shared<PskReporter>(
                        wxGetApp().appConfiguration.reportingConfiguration.reportingCallsign.get().ToStdString(),
                        wxGetApp().appConfiguration.reportingConfiguration.reportingGridSquare.get().ToStdString(),
                        std::string("FreeDV ") + GetFreeDVVersion());
                assert(pskReporter != nullptr);
                reporters.push_back(pskReporter);
            }

            if (wxGetApp().appConfiguration.reportingConfiguration.udpBroadcastEnabled)
            {
                auto udpBroadcastReporter = std::make_shared<UdpReporter>(
                    wxGetApp().appConfiguration.reportingConfiguration.udpBroadcastAddress.get().ToStdString(),
                    wxGetApp().appConfiguration.reportingConfiguration.udpBroadcastPort);
                reporters.push_back(udpBroadcastReporter);
            }

            executeOnUiThreadAndWait_([&]() 
            {
                wxGetApp().m_reporters = std::move(reporters);

                if (wxGetApp().appConfiguration.reportingConfiguration.freedvReporterEnabled)
                {
                    wxGetApp().m_reporters.push_back(wxGetApp().m_sharedReporterObject);

                    if (!m_reporterHidden->GetValue())
                    {
                        wxGetApp().m_sharedReporterObject->showOurselves();
                    }
                }

                // Enable FreeDV Reporter timer (every 5 minutes).
                m_pskReporterTimer.Start(5 * 60 * 1000);

                // Make sure QSY button becomes enabled after start.
                if (m_reporterDialog != nullptr)
                {
                    m_reporterDialog->refreshQSYButtonState();
                }

                // Immediately transmit selected TX mode and frequency to avoid UI glitches.
                for (auto& obj : wxGetApp().m_reporters)
                {
                    obj->transmit(freedvInterface.getCurrentTxModeStr(), g_tx.load(std::memory_order_acquire) && reportsTransmitTo_(obj));
                    obj->freqChange(wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency);
                    // (The reporters made here start out not knowing the
                    // sideband.)
                    obj->sidebandChange(reportedSideband_);
                }
            });
        }
    }
    else
    {
        executeOnUiThreadAndWait_([&]() {
            wxGetApp().m_reporters.clear();
        });
    }
}

void MainFrame::stopReporting_()
{
    executeOnUiThreadAndWait_([&]() 
    {
        m_pskReporterTimer.Stop();
        wxGetApp().m_reporters.clear();
        if (wxGetApp().m_sharedReporterObject)
        {
            wxGetApp().m_sharedReporterObject->hideFromView();
        }
        // The Log QSO dialog copies this handle on the UI thread; null it
        // there too so the copy can't race with the reset (and run the
        // logger's destructor under a reader's feet).
        wxGetApp().logger = nullptr;
    });
}

void MainFrame::openRigControllers_()
{
    // A quick Stop then Start can get here while the last
    // session's rig is still disconnecting (see
    // performFreeDVOff_()), and still holding its serial port.
    waitForRigDisconnect_();

    // attempt to start PTT ......            
    if (wxGetApp().appConfiguration.rigControlConfiguration.hamlibUseForPTT)
    {
        OpenHamlibRig();
    }
    else if (wxGetApp().appConfiguration.rigControlConfiguration.useSerialPTT) 
    {
        OpenSerialPort();
    }
    else if (wxGetApp().appConfiguration.rigControlConfiguration.useCm108PTT)
    {
        OpenCm108Ptt();
    }
    else
    {
        publishRigPttController(nullptr);
    }

    #if defined(WIN32)
    if (wxGetApp().appConfiguration.rigControlConfiguration.useOmniRig)
    {
        // OmniRig can be anbled along with serial port PTT.
        // The logic below will ensure we don't overwrite the serial PTT
        // handler.
        OpenOmniRig();
    }
    #endif // defined(WIN32)

    if (wxGetApp().appConfiguration.rigControlConfiguration.useTci)
    {
        // Like OmniRig, TCI can be enabled along with serial port (or CM108)
        // PTT.
        OpenTciRig();
    }

    // The radio is set to FreeDV's frequency and mode once it's connected,
    // by onRadioConnected_(). Asking for it here too queued a second request
    // behind that one, which could put the radio back after it had been
    // tuned elsewhere in the meantime.
}

void MainFrame::closeRigControllers_()
{
    // Always end with PTT in rx state. Move both rig handles out of
    // wxGetApp() under the handle lock first: UI reads (togglePTT() etc.)
    // then either see the handle or its absence, never a half-updated one,
    // and these threads hold the only remaining references.
    std::shared_ptr<IRigPttController> pttControllerToClose = takeRigPttController();
    std::shared_ptr<IRigFrequencyController> freqControllerToClose = takeRigFrequencyController();

    // Queue PTT off and the disconnects here, before the audio is shut
    // down below: these only enqueue onto each controller's own thread, so
    // they don't block, and the radio is told to unkey before it stops
    // getting audio.
    // The handlers stay in place: on stopping, the application is still
    // there to hear the disconnection (it clears the radio's mode from the
    // Stats box). This teardown, and what a controller does while it's being
    // destroyed below, can land after MainFrame is gone, so the handlers go
    // through rigCallbackGate_, which ~MainFrame() closes.
    if (pttControllerToClose != nullptr && pttControllerToClose->isConnected())
    {
        pttControllerToClose->ptt(false);
        pttControllerToClose->disconnect();
    }
    if (freqControllerToClose != nullptr && freqControllerToClose->isConnected())
    {
        freqControllerToClose->disconnect();
    }

    // Dropping the last shared_ptr reference below runs the controller's
    // destructor, which blocks until the rig actually finishes
    // disconnecting. Against an unresponsive radio (e.g. powered off, via
    // rigctld) that can take far longer than Hamlib's own client-side
    // timeout/retry settings suggest, since those don't bound however long
    // rigctld itself waits on the physical radio it's talking to. Move the
    // last reference onto a detached thread so that wait can't hold up
    // turning the modem off (or app shutdown) -- the controller stays
    // alive exactly as long as it needs to, just off to the side rather
    // than blocking here. The associated future lets a terminating shutdown
    // (see OnTogBtnOnOff()) wait a bounded amount of time for this to finish
    // before the process exits out from under the thread.
    std::promise<void> pttDisconnectProm;
    rigPttDisconnectFuture_ = pttDisconnectProm.get_future();
    std::thread([ptr = std::move(pttControllerToClose), prom = std::move(pttDisconnectProm)]() mutable
    {
        SetThreadName("RigPttDisconnect");
        ptr = nullptr;
        prom.set_value();
    }).detach();

    std::promise<void> freqDisconnectProm;
    rigFreqDisconnectFuture_ = freqDisconnectProm.get_future();
    std::thread([ptr = std::move(freqControllerToClose), prom = std::move(freqDisconnectProm)]() mutable
    {
        SetThreadName("RigFreqDisconnect");
        ptr = nullptr;
        prom.set_value();
    }).detach();
}

void MainFrame::startSessionTimers_()
{
#ifdef _USE_TIMER
    m_plotTimer.Start(_REFRESH_TIMER_PERIOD, wxTIMER_CONTINUOUS);
    m_plotWaterfallTimer.Start(_REFRESH_TIMER_PERIOD, wxTIMER_CONTINUOUS);
    m_plotSpectrumTimer.Start(_REFRESH_TIMER_PERIOD, wxTIMER_CONTINUOUS);
    m_plotSpeechInTimer.Start(_REFRESH_TIMER_PERIOD, wxTIMER_CONTINUOUS);
    m_levelMeterTxTimer.Start(LEVEL_METER_TX_REFRESH_TIMER_PERIOD, wxTIMER_CONTINUOUS);
    m_plotSpeechOutTimer.Start(_REFRESH_TIMER_PERIOD, wxTIMER_CONTINUOUS);
    m_plotDemodInTimer.Start(_REFRESH_TIMER_PERIOD, wxTIMER_CONTINUOUS);
    m_plotSNRTimer.Start(_REFRESH_TIMER_PERIOD, wxTIMER_CONTINUOUS);

    m_updFreqStatusTimer.Start(1000); // every 1 second[UP]
#endif // _USE_TIMER
}

void MainFrame::stopSessionTimers_()
{
#ifdef _USE_TIMER
    m_plotTimer.Stop();
    m_plotWaterfallTimer.Stop();
    m_plotSpectrumTimer.Stop();
    m_plotSpeechInTimer.Stop();
    m_levelMeterTxTimer.Stop();
    m_plotSpeechOutTimer.Stop();
    m_plotDemodInTimer.Stop();
    m_plotSNRTimer.Stop();
    m_pskReporterTimer.Stop();
    m_updFreqStatusTimer.Stop(); // [UP]
#endif // _USE_TIMER
}

void MainFrame::updateRunningAudio_()
{
    // g_rxUserdata is only made and deleted by a Start, Stop or apply, all of
    // which run with onOffInProgress_ set: otherwise it stays as it is.
    if (onOffInProgress_ || g_rxUserdata == nullptr)
    {
        return;
    }

    // The radio's audio callback reads this as it goes.
    g_rxUserdata->leftChannelVoxTone.store(
        wxGetApp().appConfiguration.rigControlConfiguration.leftChannelVoxTone, std::memory_order_release);
}

bool MainFrame::isTransmitBusy_()
{
    return 
        g_tx.load(std::memory_order_acquire) ||
        endingTx.load(std::memory_order_acquire) ||
        txChangeoverOccurring_ ||
        vk_state != VK_IDLE ||
        m_btnTogTune->GetValue() ||
        g_playFileToMicIn.load(std::memory_order_acquire) ||
        g_recVoiceKeyerFile.load(std::memory_order_acquire) ||
        g_recFileFromMic.load(std::memory_order_acquire);
}

void MainFrame::updateTciAudioServer_()
{
    // The radio's audio is offered as a device when it's controlled via TCI.
    auto& rigConfig = wxGetApp().appConfiguration.rigControlConfiguration;
    TciAudioEngine::SetServer(rigConfig.useTci, (const char*)rigConfig.tciHost.get().ToUTF8(), (int)rigConfig.tciPort.get(), (int)rigConfig.tciTrx.get());
}

void MainFrame::onSettingsChanged_(uint32_t effects)
{
    if (effects & ConfigChange::RECONNECTS_RADIO)
    {
        updateTciAudioServer_();

        // The TCI sound device connects to the TCI server on its own, so it
        // has to be opened again to follow the radio to another server.
        auto& audioConfig = wxGetApp().appConfiguration.audioConfiguration;
        for (auto* deviceName : { &audioConfig.soundCard1In.deviceName, &audioConfig.soundCard1Out.deviceName,
                                  &audioConfig.soundCard2In.deviceName, &audioConfig.soundCard2Out.deviceName })
        {
            if (deviceName->get() == TciAudioEngine::DEVICE_NAME)
            {
                effects |= ConfigChange::RESTARTS_AUDIO;
            }
        }
    }

    if (effects & ConfigChange::UPDATES_RUNNING_AUDIO)
    {
        updateRunningAudio_();
        effects &= ~ConfigChange::UPDATES_RUNNING_AUDIO;
    }

    if (effects & ConfigChange::UPDATES_RUNNING_TOT)
    {
        applyTotSettingsMidTx_();
        effects &= ~ConfigChange::UPDATES_RUNNING_TOT;
    }

    if (effects == ConfigChange::NONE ||
        (!m_RxRunning.load(std::memory_order_acquire) && !onOffInProgress_))
    {
        // Nothing running to apply them to: Start reads them for itself.
        return;
    }

    // Applied now, or once a Start that's under way (and took its settings
    // before they changed) is done, or once off the air. A Stop that's
    // under way makes this moot (see performFreeDVOff_()).
    pendingChangeEffects_ |= effects;
    tryApplyPendingSettings_();
}

void MainFrame::tryApplyPendingSettings_()
{
    if (pendingChangeEffects_ == 0 || applyingSettings_ || onOffInProgress_ || terminating_ ||
        !m_RxRunning.load(std::memory_order_acquire))
    {
        return;
    }

    if (isTransmitBusy_())
    {
        // Tried again each second until it's done (see OnTimer()).
        log_info("Settings changed while transmitting; applying them once back on receive");
        return;
    }

    uint32_t effects = pendingChangeEffects_;
    pendingChangeEffects_ = 0;

    // Carried out the way a Start or Stop is, and with the same protection:
    // the On/Off, PTT, voice keyer and Tune buttons wait for it, and closing
    // the window waits for it too (see topFrame_OnClose()).
    // Disabling the button that has the focus moves it on, and it can land
    // in the frequency box, which stops the radio's frequency being shown
    // while it's there (see OnReportFrequencySetFocus()). It's put back
    // elsewhere afterwards, as after a Start, unless it was already there.
    auto isInFrequencyBox = [this](wxWindow* window) {
        return window != nullptr && (window == m_cboReportFrequency || m_cboReportFrequency->IsDescendant(window));
    };
    bool frequencyBoxHadFocus = isInFrequencyBox(wxWindow::FindFocus());

    applyingSettings_ = true;
    onOffInProgress_ = true;
    m_togBtnOnOff->Enable(false);
    m_togBtnAnalog->Enable(false);
    m_togBtnVoiceKeyer->Enable(false);
    m_btnTogPTT->Enable(false);
    m_btnTogTune->Enable(false);

    std::thread applyExec([this, effects, frequencyBoxHadFocus, isInFrequencyBox]()
    {
        SetThreadName("ApplySettings");

        try
        {
            applySettingsWhileRunning_(effects);
        }
        catch (const std::exception& ex)
        {
            log_error("Applying settings threw: %s", ex.what());
        }
        catch (...)
        {
            log_error("Applying settings threw an unknown error.");
        }

        executeOnUiThreadAndWait_([&]() {
            bool running = m_RxRunning.load(std::memory_order_acquire);
            updateTransmitControls_();
            if (!running)
            {
                // The audio couldn't be brought back up, and the session went
                // down with it, as a Start that fails does.
                m_togBtnOnOff->SetValue(false);
                m_togBtnOnOff->SetLabel(_("&Start Modem"));
            }
            if (optionsDlg != nullptr)
            {
                optionsDlg->setSessionActive(running);
            }
            m_togBtnOnOff->Enable(true);
            onOffInProgress_ = false;
            applyingSettings_ = false;
            updateRunningAudio_();

            if (!frequencyBoxHadFocus && isInFrequencyBox(wxWindow::FindFocus()))
            {
                m_auiNbookCtrl->SetFocus();
            }

            // Anything saved while this was going on.
            tryApplyPendingSettings_();
        });
    });
    applyExec.detach();
}

bool MainFrame::reportsTransmitTo_(std::shared_ptr<IReporter> const& reporter)
{
    // FreeDV Reporter's server shows a TX report from a station that said
    // it only receives like anyone else's, so it isn't sent one.
    return reporter != wxGetApp().m_sharedReporterObject || !isReceiveOnly();
}

void MainFrame::updateTransmitControls_()
{
    bool running = m_RxRunning.load(std::memory_order_acquire);
    // "Force RX Only reporting" only changes what FreeDV Reporter is told;
    // transmitting is still possible.
    bool txEnabled = running && canTransmit();

    m_togBtnAnalog->Enable(running);
    m_togBtnVoiceKeyer->Enable(txEnabled);
    m_btnTogPTT->Enable(txEnabled);
    m_btnTogTune->Enable(running && g_nSoundCards.load(std::memory_order_acquire) > 1);
}

void MainFrame::applySettingsWhileRunning_(uint32_t effects)
{
    bool restartAudio = (effects & ConfigChange::RESTARTS_AUDIO) != 0;
    bool reopenRig = (effects & ConfigChange::RECONNECTS_RADIO) != 0;
    bool reopenPttInput = (effects & ConfigChange::REOPENS_PTT_INPUT) != 0;

    // FreeDV Reporter is reconnected only if something it's told about this
    // station changed, so it isn't dropped from the list over, say, a new
    // UDP port.
    bool reconnectFreeDVReporter = (effects & ConfigChange::RECONNECTS_FREEDV_REPORTER) != 0;
    bool restartReporting = reconnectFreeDVReporter || (effects & ConfigChange::RESTARTS_REPORTING) != 0;

    log_info(
        "Applying settings changed while running: audio %d, rig %d, PTT input %d, reporting %d",
        restartAudio, reopenRig, reopenPttInput, restartReporting);

    if (reopenPttInput)
    {
        // First, so that it can't key the radio while the rest is changing.
        ClosePTTInPort();
    }

    if (reopenRig)
    {
        // As at Stop, the radio goes back to the frequency it had before
        // Start (if it's set to), and is then tuned as at Start: the
        // connection may well be to some other radio now.
        closeRigControllers_();
    }

    if (restartAudio)
    {
        int soundCardsBefore = g_nSoundCards.load(std::memory_order_acquire);
        bool canStart = false;

        executeOnUiThreadAndWait_([&]() {
            stopSessionTimers_();

            // Recordings and playback are of the audio being restarted, at
            // its sample rate.
            StopRecFileFromRadio();
            StopRecFileFromDecoder();
            StopPlaybackFileFromRadio();
        });

        isModemRunning.store(false, std::memory_order_release);
        stopRxStream();
        stopModem_();

        executeOnUiThreadAndWait_([&]() {
            startModem_();
            canStart = validateSoundCardSetup();
        });

        if (canStart)
        {
            startRxStream();
        }

        if (!m_RxRunning.load(std::memory_order_acquire))
        {
            // The new devices didn't come up (startRxStream() has said why).
            // What's left of the session comes down as after a failed Start.
            log_warn("Audio didn't restart with the new settings; stopping");
            performFreeDVOff_();
            return;
        }

        isModemRunning.store(true, std::memory_order_release);
        executeOnUiThreadAndWait_([&]() {
            startSessionTimers_();
        });

        // Going between receiving only and transmitting too changes what
        // FreeDV Reporter is told about this station.
        if (g_nSoundCards.load(std::memory_order_acquire) != soundCardsBefore)
        {
            restartReporting = true;
            reconnectFreeDVReporter = true;
        }
    }

    if (reopenRig)
    {
        openRigControllers_();
    }

    if (reopenPttInput && wxGetApp().appConfiguration.rigControlConfiguration.useSerialPTTInput)
    {
        OpenPTTInPort();
    }

    if (restartReporting)
    {
        stopReporting_();

        executeOnUiThreadAndWait_([&]() {
            if (!restartAudio && wxGetApp().appConfiguration.reportingConfiguration.reportingEnabled)
            {
                // A restarted modem already has the new callsign.
                setReliableTextCallsign_();
            }

            if (reconnectFreeDVReporter)
            {
                // With the new callsign, grid square, server and so on.
                initializeFreeDVReporter_();
            }

            if (wxGetApp().appConfiguration.reportingConfiguration.reportingEnabled &&
                wxGetApp().appConfiguration.reportingConfiguration.udpReportingEnabled)
            {
                wxGetApp().logger = std::make_shared<WSJTXNetworkLogger>(
                    (const char*)wxGetApp().appConfiguration.reportingConfiguration.udpReportingHostname.get().ToUTF8(),
                    wxGetApp().appConfiguration.reportingConfiguration.udpReportingPort);
            }
            m_logQSO->Enable(wxGetApp().logger != nullptr);
        });

        startReporting_();
    }
}

//-------------------------------------------------------------------------
// OnTogBtnOnOff()
//-------------------------------------------------------------------------
void MainFrame::OnTogBtnOnOff(wxCommandEvent&)
{
    if (!m_togBtnOnOff->IsEnabled()) return;

    m_togBtnOnOff->SetFocus();
    
    // Disable buttons while on/off is occurring
    m_togBtnOnOff->Enable(false);
    m_togBtnAnalog->Enable(false);
    m_togBtnVoiceKeyer->Enable(false);
    m_btnTogPTT->Enable(false);

    // Until the worker below is done; closing the window waits for it (see
    // topFrame_OnClose()). A Start counts too, as one that fails is undone
    // by the same Stop.
    onOffInProgress_ = true;

    // we are attempting to start

    if (!m_RxRunning.load(std::memory_order_acquire))
    {
        std::thread onOffExec([this]() 
        {
            SetThreadName("TurningOn");
#if defined(ENABLE_TEST_AGENT)
            waitWhileTestAgentHoldsOnOff_();
#endif // defined(ENABLE_TEST_AGENT)

            // Anything a start that threw left running comes down with it, as
            // it would on any other failed start, whatever it threw.
            auto stopAfterThrow = [this]() {
                try
                {
                    performFreeDVOff_();
                }
                catch (const std::exception& offEx)
                {
                    log_error("Stopping after that threw too: %s", offEx.what());
                }
                catch (...)
                {
                    log_error("Stopping after that threw too.");
                }
            };

            try
            {
                performFreeDVOn_();

                if (!m_RxRunning.load(std::memory_order_acquire))
                {
                    // Startup failed.
                    performFreeDVOff_();
                }
            }
            catch (const std::exception& ex)
            {
                // Logged, and the code below still runs: with onOffInProgress_
                // set the window refuses to close, so a start that dies on the
                // way out would leave the app impossible to quit.
                log_error("Turning FreeDV on threw: %s", ex.what());
                stopAfterThrow();
            }
            catch (...)
            {
                log_error("Turning FreeDV on threw an unknown error.");
                stopAfterThrow();
            }

            // On/Off actions complete, re-enable button.
            executeOnUiThreadAndWait_([&]() {
                updateTransmitControls_();
                if (optionsDlg != nullptr)
                {
                    optionsDlg->setSessionActive(m_RxRunning.load(std::memory_order_acquire));
                }

                if (m_RxRunning.load(std::memory_order_acquire))
                {
                    m_togBtnOnOff->SetLabel(_("&Stop Modem"));
                }
                m_togBtnOnOff->SetValue(m_RxRunning.load(std::memory_order_acquire));
                m_togBtnOnOff->Enable(true);
                onOffInProgress_ = false;

                // Settings saved while this was starting, after it read them.
                updateRunningAudio_();
                tryApplyPendingSettings_();

                // On some systems the Report Frequency box ends up getting
                // focus after clicking on Start. This causes the frequency
                // to never update. To avoid this, we force focus to be elsewhere
                // in the window.
                m_auiNbookCtrl->SetFocus();
            });
        });
        onOffExec.detach();
    }
    else
    {
        std::thread onOffExec([this]() 
        {
            SetThreadName("TurningOff");
#if defined(ENABLE_TEST_AGENT)
            waitWhileTestAgentHoldsOnOff_();
#endif // defined(ENABLE_TEST_AGENT)

            try
            {
                performFreeDVOff_();

                if (terminating_)
                {
                    // We're about to destroy the frame and let the process exit,
                    // which would kill the detached rig-disconnect threads from
                    // performFreeDVOff_() mid-flight if a slow/unresponsive rig
                    // hasn't finished with them yet -- e.g. a queued ptt(false)
                    // might never reach the radio. Give them a bounded chance to
                    // finish first; an unresponsive rig still can't hang shutdown
                    // indefinitely, it just gets abandoned after the grace period.
                    waitForRigDisconnect_();
                }
            }
            catch (const std::exception& ex)
            {
                // Logged, and the code below still runs: with onOffInProgress_
                // set the window refuses to close, so a stop that dies on the
                // way out would leave the app impossible to quit.
                log_error("Turning FreeDV off threw: %s", ex.what());
            }
            catch (...)
            {
                log_error("Turning FreeDV off threw an unknown error.");
            }

            // On/Off actions complete, re-enable button.
            executeOnUiThreadAndWait_([&]() {
                m_togBtnAnalog->Enable(m_RxRunning.load(std::memory_order_acquire));
                m_togBtnVoiceKeyer->Enable(m_RxRunning.load(std::memory_order_acquire));
                m_btnTogPTT->Enable(m_RxRunning.load(std::memory_order_acquire));
                if (optionsDlg != nullptr)
                {
                    optionsDlg->setSessionActive(m_RxRunning.load(std::memory_order_acquire));
                }
                m_togBtnOnOff->SetValue(m_RxRunning.load(std::memory_order_acquire));
                m_togBtnOnOff->SetLabel(_("&Start Modem"));
                m_togBtnOnOff->Enable(true);
                onOffInProgress_ = false;

                if (terminating_)
                {
                    CallAfter([&]() { Destroy(); });
                }
            });
        });
        onOffExec.detach();
    }
}

//-------------------------------------------------------------------------
// stopRxStream()
//-------------------------------------------------------------------------
void MainFrame::stopRxStream()
{
    std::unique_lock<std::recursive_mutex> lk(stoppingMutex);

    // What's up has to come down even when the flag says nothing is: a
    // start that got as far as starting the processing threads and then
    // found a device that wasn't running leaves m_RxRunning false with the
    // threads still turning and the devices still open.
    if (m_RxRunning.load(std::memory_order_acquire) ||
        m_txThread != nullptr || m_rxThread != nullptr)
    {
        if (m_RxRunning.load(std::memory_order_acquire))
        {
            StopLowLatencyActivity();
        }

        m_RxRunning.store(false, std::memory_order_release);

        if (m_txThread)
        {
            m_txThread->stop();
            
            {
                // Out from under the lock before stopping: stop() can block
                // for a while, and togglePTT() on the UI thread takes it.
                auto txIn = takeSoundDevice(txInSoundDevice);
                auto txOut = takeSoundDevice(txOutSoundDevice);
                if (txIn)
                {
                    txIn->stop();
                }
                
                if (txOut)
                {
                    txOut->stop();
                }
            }
            
            m_txThread = nullptr;

            // The TX thread saved the leveler's final gain state into the
            // in-memory config as it exited; write it out now. Flush() so
            // it reaches disk on every Stop, not only at app exit. This
            // reads settings the UI thread can change while we're stopping
            // (e.g. the reporting frequency, as the radio goes back to where
            // it was before Start), so do it there. At exit we're already
            // on the UI thread and waiting for it would never return.
            auto saveConfig = [&]() {
                wxGetApp().appConfiguration.save(pConfig);
                pConfig->Flush();
            };

            // Out from under stoppingMutex for the hop to the UI thread:
            // OnExit() takes that mutex on the UI thread, so waiting for
            // the UI thread while holding it can leave the two of them
            // waiting for each other.
            lk.unlock();
            executeOnUiThreadAndWait_(saveConfig);
            lk.lock();
        }

        if (m_rxThread)
        {
            m_rxThread->stop();
            
            {
                // As for the TX devices above.
                auto rxIn = takeSoundDevice(rxInSoundDevice);
                auto rxOut = takeSoundDevice(rxOutSoundDevice);
                if (rxIn)
                {
                    rxIn->stop();
                }
            
                if (rxOut)
                {
                    rxOut->stop();
                }
            }
            
            m_rxThread = nullptr;
        }

        // A start that failed before the RX thread was made (a TX device
        // didn't come up) leaves the RX devices with no thread above to take
        // them down with it. They were never started, so letting go of them
        // is all that's left.
        releaseSoundDevices_();

        // Another stop may have taken everything down while we were on the
        // UI thread (stoppingMutex is let go there, so OnExit can reach this
        // from the UI thread's own stop): what's left belongs to that one.
        if (g_rxUserdata == nullptr)
        {
            return;
        }

        wxGetApp().linkStep = nullptr;
        destroy_fifos();
        
        // Free memory allocated for filters.
        m_newMicInFilter.store(true, std::memory_order_relaxed);
        m_newSpkOutFilter.store(true, std::memory_order_relaxed);
        deleteEQFilters(g_rxUserdata);
        delete g_rxUserdata;
        g_rxUserdata = nullptr;
        
        auto engine = AudioEngineFactory::GetAudioEngine();
        engine->stop();
        engine->setOnEngineError(nullptr, nullptr);
    }
}

void MainFrame::waitForRigDisconnect_()
{
    auto rigDisconnectDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    if (rigPttDisconnectFuture_.valid())
    {
        rigPttDisconnectFuture_.wait_until(rigDisconnectDeadline);
    }
    if (rigFreqDisconnectFuture_.valid())
    {
        rigFreqDisconnectFuture_.wait_until(rigDisconnectDeadline);
    }
}

void MainFrame::releaseSoundDevices_()
{
    auto rxIn = takeSoundDevice(rxInSoundDevice);
    auto rxOut = takeSoundDevice(rxOutSoundDevice);
    auto txIn = takeSoundDevice(txInSoundDevice);
    auto txOut = takeSoundDevice(txOutSoundDevice);
}

void MainFrame::destroy_fifos(void)
{
    if (g_rxUserdata == nullptr) return;

    if (g_rxUserdata->infifo1) delete g_rxUserdata->infifo1;
    if (g_rxUserdata->outfifo1) delete g_rxUserdata->outfifo1;
    if (g_rxUserdata->infifo2) delete g_rxUserdata->infifo2;
    if (g_rxUserdata->outfifo2) delete g_rxUserdata->outfifo2;
    
    g_rxUserdata->infifo1 = nullptr;
    g_rxUserdata->infifo2 = nullptr;
    g_rxUserdata->outfifo1 = nullptr;
    g_rxUserdata->outfifo2 = nullptr;
}

//-------------------------------------------------------------------------
// MakeTxRxUiHooks()
// Wires TxRxThread's callbacks into the UI/app. TxRxThread invokes these
// from its real-time thread; CallAfter() defers the UI work to the main
// thread, and the tone getters read MainApp's atomics directly.
//-------------------------------------------------------------------------
static TxRxThreadUiHooks MakeTxRxUiHooks()
{
    TxRxThreadUiHooks hooks;
    hooks.playFileToMicInFinished = []() { g_parent->CallAfter(&MainFrame::StopPlayFileToMicIn); };
    hooks.recFileFromRadioFinished = []() { g_parent->CallAfter(&MainFrame::StopRecFileFromRadio); };
    hooks.playFileFromRadioFinished = []() { g_parent->CallAfter(&MainFrame::StopPlaybackFileFromRadio); };
    hooks.toneFreqHz = +[]() FREEDV_NONBLOCKING -> float {
        FREEDV_BEGIN_VERIFIED_SAFE
        auto value = (float)wxGetApp().m_tone_freq_hz.load(std::memory_order_acquire);
        FREEDV_END_VERIFIED_SAFE
        return value;
    };
    hooks.toneAmplitude = +[]() FREEDV_NONBLOCKING -> float {
        FREEDV_BEGIN_VERIFIED_SAFE
        auto value = (float)wxGetApp().m_tone_amplitude.load(std::memory_order_acquire);
        FREEDV_END_VERIFIED_SAFE
        return value;
    };
    hooks.toneEnabled = +[]() FREEDV_NONBLOCKING -> bool {
        FREEDV_BEGIN_VERIFIED_SAFE
        auto value = wxGetApp().m_tone.load(std::memory_order_acquire);
        FREEDV_END_VERIFIED_SAFE
        return value;
    };

    // The saved leveler state only applies to the TX input device it was
    // saved with (see FilterConfiguration::levelerMicDeviceName). No device
    // name saved means state from before this was recorded, which is kept.
    auto& filterConfig = wxGetApp().appConfiguration.filterConfiguration;
    wxString micDeviceName = wxGetApp().appConfiguration.audioConfiguration.soundCard2In.deviceName.get();
    wxString savedMicDeviceName = filterConfig.levelerMicDeviceName.get();
    if (savedMicDeviceName.IsEmpty() || savedMicDeviceName == micDeviceName)
    {
        hooks.levelerGainDb = filterConfig.levelerGainDb.getWithoutProcessing();
        hooks.levelerIntegralErrorDb = filterConfig.levelerIntegralErrorDb.getWithoutProcessing();
    }
    else
    {
        log_info("TX input device changed from %s, leveler starting from 0dB", (const char*)savedMicDeviceName.ToUTF8());
    }
    hooks.levelerTargetLufs = filterConfig.levelerTargetLufs.getWithoutProcessing();
    hooks.saveLevelerState = [micDeviceName](float gainDb, float integralErrorDb) {
        auto& filterConfig = wxGetApp().appConfiguration.filterConfiguration;
        filterConfig.levelerGainDb.setWithoutProcessing(gainDb);
        filterConfig.levelerIntegralErrorDb.setWithoutProcessing(integralErrorDb);
        filterConfig.levelerMicDeviceName.setWithoutProcessing(micDeviceName);
    };
    return hooks;
}

//-------------------------------------------------------------------------
// startRxStream()
//-------------------------------------------------------------------------
void MainFrame::startRxStream()
{
    log_debug("startRxStream .....");
    if(!m_RxRunning.load(std::memory_order_acquire)) {
        m_RxRunning.store(true, std::memory_order_release);
        
        auto engine = AudioEngineFactory::GetAudioEngine();
        engine->setOnEngineError([](IAudioEngine& dev, std::string const& error, void* state) { 
            MainFrame* castedThis = (MainFrame*)state;
            castedThis->onAudioEngineError_(dev, error, state); 
        }, this);
        engine->start();

        IAudioDevice::AudioErrorCallbackFn errorCallback = &MainFrame::OnAudioDeviceError_;
        
        // Init call back data structure ----------------------------------------------

        g_rxUserdata = new paCallBackData;
                
        // create FIFOs used to interface between IAudioEngine and txRx
        // processing loop, which iterates about once every 10-40ms
        // (depending on platform/audio library). Sample rate conversion, 
        // stats for spectral plots, and transmit processng are all performed 
        // in the tx/rxProcessing loop.
        //
        // Note that soundCard[12]InFifoSizeSamples are significantly larger than
        // the other FIFO sizes. This is to better handle PulseAudio/pipewire
        // behavior on some devices, where the system sends multiple *seconds*
        // of audio samples at once followed by long periods with no samples at
        // all. Without a very large FIFO size (or a way to dynamically change
        // FIFO sizes, which isn't recommended for real-time operation), we will
        // definitely lose audio.
        constexpr int MAX_INCOMING_AUDIO_SEC = 75;
        int m_fifoSize_ms = wxGetApp().appConfiguration.fifoSizeMs;
        int soundCard1InFifoSizeSamples = MAX_INCOMING_AUDIO_SEC * wxGetApp().appConfiguration.audioConfiguration.soundCard1In.sampleRate;
                
        // Guards against FIFO sizes accidentally being too small to fit an entier TX block.
        // Theoretically allows up to three TX packets to be queued at a time at minimum
        // (depending on mode).
        // (In 64 bits: the size in ms times the rate doesn't always fit in an
        // int, even when the number of samples it gives does.)
        int soundCard1OutFifoSizeSamples = std::max(
            3 * (freedvInterface.getTxNNomModemSamples() * wxGetApp().appConfiguration.audioConfiguration.soundCard1Out.sampleRate) / freedvInterface.getTxModemSampleRate(),
            (int)((int64_t)m_fifoSize_ms * wxGetApp().appConfiguration.audioConfiguration.soundCard1Out.sampleRate / 1000));

        if (g_nSoundCards.load(std::memory_order_acquire) == 2)
        {
            int soundCard2InFifoSizeSamples = MAX_INCOMING_AUDIO_SEC * wxGetApp().appConfiguration.audioConfiguration.soundCard2In.sampleRate;

            // Guards against FIFO sizes accidentally being too small to fit an entier TX block.
            // Theoretically allows up to three RX packets to be queued at a time at minimum
            // (depending on mode).
            int soundCard2OutFifoSizeSamples = std::max(
                3 * (freedvInterface.getRxNumSpeechSamples() * wxGetApp().appConfiguration.audioConfiguration.soundCard2Out.sampleRate) / freedvInterface.getRxSpeechSampleRate(),
                (int)((int64_t)m_fifoSize_ms * wxGetApp().appConfiguration.audioConfiguration.soundCard2Out.sampleRate / 1000));
            g_rxUserdata->outfifo1 = new GenericFIFO<short>(soundCard1OutFifoSizeSamples);
            g_rxUserdata->infifo2 = new GenericFIFO<short>(soundCard2InFifoSizeSamples);
            g_rxUserdata->infifo1 = new GenericFIFO<short>(soundCard1InFifoSizeSamples);
            g_rxUserdata->outfifo2 = new GenericFIFO<short>(soundCard2OutFifoSizeSamples);
        
            log_debug("fifoSize_ms:  %d infifo2: %d/outfilo2: %d",
                wxGetApp().appConfiguration.fifoSizeMs.get(), soundCard2InFifoSizeSamples, soundCard2OutFifoSizeSamples);

            g_rxUserdata->tmpReadRxBuffer_ = std::make_unique<short[]>(std::max(soundCard1InFifoSizeSamples, soundCard2InFifoSizeSamples));
            g_rxUserdata->tmpReadTxBuffer_ = std::make_unique<short[]>(std::max(soundCard1InFifoSizeSamples, soundCard2InFifoSizeSamples));
            g_rxUserdata->tmpWriteRxBuffer_ = std::make_unique<short[]>(std::max(soundCard1OutFifoSizeSamples, soundCard2OutFifoSizeSamples));
            g_rxUserdata->tmpWriteTxBuffer_ = std::make_unique<short[]>(std::max(soundCard1OutFifoSizeSamples, soundCard2OutFifoSizeSamples));
        }
        else
        {
            g_rxUserdata->infifo1 = new GenericFIFO<short>(soundCard1InFifoSizeSamples);
            g_rxUserdata->outfifo1 = new GenericFIFO<short>(soundCard1OutFifoSizeSamples);
            g_rxUserdata->infifo2 = nullptr;
            g_rxUserdata->outfifo2 = nullptr;

            g_rxUserdata->tmpReadRxBuffer_ = std::make_unique<short[]>(soundCard1InFifoSizeSamples);
            g_rxUserdata->tmpReadTxBuffer_ = std::make_unique<short[]>(soundCard1InFifoSizeSamples);
            g_rxUserdata->tmpWriteRxBuffer_ = std::make_unique<short[]>(soundCard1OutFifoSizeSamples);
            g_rxUserdata->tmpWriteTxBuffer_ = std::make_unique<short[]>(soundCard1OutFifoSizeSamples);
        }

        log_debug("fifoSize_ms: %d infifo1: %d/outfilo1 %d",
                wxGetApp().appConfiguration.fifoSizeMs.get(), soundCard1InFifoSizeSamples, soundCard1OutFifoSizeSamples);

        if (g_nSoundCards.load(std::memory_order_acquire) == 0) 
        {
            executeOnUiThreadAndWait_([&]() {
                wxMessageBox(_("No Sound Cards configured, use Tools->Settings to configure"), _("Error"), wxOK);
            });
            
            // As the device failures below: the FIFOs just allocated for
            // this start go with it, and so does the engine.
            stopRxStream();
            return;
        }
        else if (g_nSoundCards.load(std::memory_order_acquire) == 1)
        {
            // RX-only setup.
            // Note: we assume 2 channels, but IAudioEngine will automatically downgrade to 1 channel if needed.
            publishSoundDevice(rxInSoundDevice, engine->getAudioDevice(wxGetApp().appConfiguration.audioConfiguration.soundCard1In.deviceName, IAudioEngine::AUDIO_ENGINE_IN, wxGetApp().appConfiguration.audioConfiguration.soundCard1In.sampleRate, 2));
            publishSoundDevice(rxOutSoundDevice, engine->getAudioDevice(wxGetApp().appConfiguration.audioConfiguration.soundCard1Out.deviceName, IAudioEngine::AUDIO_ENGINE_OUT, wxGetApp().appConfiguration.audioConfiguration.soundCard1Out.sampleRate, 2));
            
            bool failed = false;
            if (!rxInSoundDevice)
            {
                executeOnUiThreadAndWait_([&]() {
                    wxMessageBox(wxString::Format(_("Could not find RX input sound device '%s'. Please check settings and try again."), wxGetApp().appConfiguration.audioConfiguration.soundCard1In.deviceName.get()), _("Error"), wxOK);
                });
                failed = true;
            }
            else
            {
                rxInSoundDevice->setDescription("Radio to FreeDV");
                rxInSoundDevice->setOnAudioDeviceChanged([](IAudioDevice&, std::string newDeviceName, void* state) {
                    MainFrame* castedThis = (MainFrame*)state;
                    castedThis->CallAfter(&MainFrame::handleAudioDeviceChange_<1, false>, std::move(newDeviceName));
                }, this);
            }
            
            if (!rxOutSoundDevice && !failed)
            {
                executeOnUiThreadAndWait_([]() {
                    wxMessageBox(wxString::Format(_("Could not find RX output sound device '%s'. Please check settings and try again."), wxGetApp().appConfiguration.audioConfiguration.soundCard1Out.deviceName.get()), _("Error"), wxOK);
                });
                failed = true;
            }
            else if (!failed)
            {
                rxOutSoundDevice->setDescription("FreeDV to Speaker");
                rxOutSoundDevice->setOnAudioDeviceChanged([](IAudioDevice&, std::string newDeviceName, void* state) {
                    MainFrame* castedThis = (MainFrame*)state;
                    castedThis->CallAfter(&MainFrame::handleAudioDeviceChange_<1, true>, std::move(newDeviceName));
                }, this);
            }
 
            if (failed)
            {
                // As above: the FIFOs and the engine go with it.
                stopRxStream();
                return;
            }
            else
            {
                // Re-save sample rates in case they were somehow invalid before
                // device creation.
                wxGetApp().appConfiguration.audioConfiguration.soundCard1In.sampleRate = rxInSoundDevice->getSampleRate();
                wxGetApp().appConfiguration.audioConfiguration.soundCard1Out.sampleRate = rxOutSoundDevice->getSampleRate();
            }
        }
        else
        {
            // RX + TX setup
            // Same note as above re: number of channels.
            // Note: TX devices are started here as RX device sample rates could change as a result (e.g. Bluetooth on macOS).
            bool failed = false;
            
            publishSoundDevice(txInSoundDevice, engine->getAudioDevice(wxGetApp().appConfiguration.audioConfiguration.soundCard2In.deviceName, IAudioEngine::AUDIO_ENGINE_IN, wxGetApp().appConfiguration.audioConfiguration.soundCard2In.sampleRate, 2));
            
            if (!txInSoundDevice)
            {
                executeOnUiThreadAndWait_([]() {
                    wxMessageBox(wxString::Format(_("Could not find TX input sound device '%s'. Please check settings and try again."), wxGetApp().appConfiguration.audioConfiguration.soundCard2In.deviceName.get()), _("Error"), wxOK);
                });
                failed = true;
            }
            else
            {
                txInSoundDevice->setDescription("Mic to FreeDV");
                txInSoundDevice->setOnAudioDeviceChanged([](IAudioDevice&, std::string newDeviceName, void* state) {
                    MainFrame* castedThis = (MainFrame*)state;
                    castedThis->CallAfter(&MainFrame::handleAudioDeviceChange_<2, false>, std::move(newDeviceName));
                }, this);
                txInSoundDevice->setOnAudioData(&OnTxInAudioData_, g_rxUserdata);
        
                txInSoundDevice->setOnAudioOverflow([](IAudioDevice&, void*)
                {
                    g_AEstatus2[1].fetch_add(1, std::memory_order_relaxed);
                }, nullptr);
        
                txInSoundDevice->setOnAudioUnderflow([](IAudioDevice&, void*)
                {
                    g_AEstatus2[0].fetch_add(1, std::memory_order_relaxed);
                }, nullptr);
                
                txInSoundDevice->setOnAudioError(errorCallback, this);                
                txInSoundDevice->start();
            }

            publishSoundDevice(txOutSoundDevice, engine->getAudioDevice(wxGetApp().appConfiguration.audioConfiguration.soundCard1Out.deviceName, IAudioEngine::AUDIO_ENGINE_OUT, wxGetApp().appConfiguration.audioConfiguration.soundCard1Out.sampleRate, 2));
            
            if (!txOutSoundDevice && !failed)
            {
                executeOnUiThreadAndWait_([]() {
                    wxMessageBox(wxString::Format(_("Could not find TX output sound device '%s'. Please check settings and try again."), wxGetApp().appConfiguration.audioConfiguration.soundCard1Out.deviceName.get()), _("Error"), wxOK);
                });
                failed = true;
            }
            else if (!failed)
            {
                txOutSoundDevice->setDescription("FreeDV to Radio");
                txOutSoundDevice->setOnAudioDeviceChanged([](IAudioDevice&, std::string newDeviceName, void* state) {
                    MainFrame* castedThis = (MainFrame*)state;
                    castedThis->CallAfter(&MainFrame::handleAudioDeviceChange_<1, true>, std::move(newDeviceName));
                }, this);
                txOutSoundDevice->setOnAudioData(&OnTxOutAudioData_, g_rxUserdata);
        
                txOutSoundDevice->setOnAudioOverflow([](IAudioDevice&, void*)
                {
                    g_AEstatus1[3].fetch_add(1, std::memory_order_relaxed);
                }, nullptr);
        
                txOutSoundDevice->setOnAudioUnderflow([](IAudioDevice&, void*)
                {
                    g_AEstatus1[2].fetch_add(1, std::memory_order_relaxed);
                }, nullptr);
            
                txOutSoundDevice->setOnAudioError(errorCallback, this);
                txOutSoundDevice->start();
            }
            
            publishSoundDevice(rxInSoundDevice, engine->getAudioDevice(wxGetApp().appConfiguration.audioConfiguration.soundCard1In.deviceName, IAudioEngine::AUDIO_ENGINE_IN, wxGetApp().appConfiguration.audioConfiguration.soundCard1In.sampleRate, 2));

            publishSoundDevice(rxOutSoundDevice, engine->getAudioDevice(wxGetApp().appConfiguration.audioConfiguration.soundCard2Out.deviceName, IAudioEngine::AUDIO_ENGINE_OUT, wxGetApp().appConfiguration.audioConfiguration.soundCard2Out.sampleRate, 2));
            
            if (!rxInSoundDevice && !failed)
            {
                executeOnUiThreadAndWait_([]() {
                    wxMessageBox(wxString::Format(_("Could not find RX input sound device '%s'. Please check settings and try again."), wxGetApp().appConfiguration.audioConfiguration.soundCard1In.deviceName.get()), _("Error"), wxOK);
                });
                failed = true;
            }
            else if (!failed)
            {
                rxInSoundDevice->setDescription("Radio to FreeDV");
                rxInSoundDevice->setOnAudioDeviceChanged([](IAudioDevice&, std::string newDeviceName, void* state) {
                    MainFrame* castedThis = (MainFrame*)state;
                    castedThis->CallAfter(&MainFrame::handleAudioDeviceChange_<1, false>, std::move(newDeviceName));
                }, this);
            }
 
            if (!rxOutSoundDevice && !failed)
            {
                executeOnUiThreadAndWait_([]() {
                    wxMessageBox(wxString::Format(_("Could not find RX output sound device '%s'. Please check settings and try again."), wxGetApp().appConfiguration.audioConfiguration.soundCard2Out.deviceName.get()), _("Error"), wxOK);
                });
                failed = true;
            }
            else if (!failed)
            {
                rxOutSoundDevice->setDescription("FreeDV to Speaker");
                rxOutSoundDevice->setOnAudioDeviceChanged([](IAudioDevice&, std::string newDeviceName, void* state) {
                    MainFrame* castedThis = (MainFrame*)state;
                    castedThis->CallAfter(&MainFrame::handleAudioDeviceChange_<2, true>, std::move(newDeviceName));
                }, this);
            }
 
            if (failed)
            {
                if (txInSoundDevice)
                {
                    txInSoundDevice->stop();
                }
                
                if (txOutSoundDevice)
                {
                    txOutSoundDevice->stop();
                }

                // Brought down the way a Stop would be. Deleting
                // g_rxUserdata on its own leaves the four FIFOs it points
                // at behind -- paCallBackData has no destructor -- and
                // those are sized in minutes of audio, so a user retrying a
                // bad device piles up tens of megabytes each time.
                stopRxStream();
                return;
            }
            else
            {
                // Re-save sample rates in case they were somehow invalid before
                // device creation.
                wxGetApp().appConfiguration.audioConfiguration.soundCard1In.sampleRate = rxInSoundDevice->getSampleRate();
                wxGetApp().appConfiguration.audioConfiguration.soundCard2Out.sampleRate = rxOutSoundDevice->getSampleRate();

                wxGetApp().appConfiguration.audioConfiguration.soundCard2In.sampleRate = txInSoundDevice->getSampleRate();
                wxGetApp().appConfiguration.audioConfiguration.soundCard1Out.sampleRate = txOutSoundDevice->getSampleRate();
            }
        }

        // reset debug stats for FIFOs

        g_infifo1_full.store(0, std::memory_order_relaxed);
        g_outfifo1_empty.store(0, std::memory_order_relaxed);
        g_outfifo1_emptyWhileTransmitting.store(0, std::memory_order_relaxed);
        g_infifo2_full.store(0, std::memory_order_relaxed);
        g_outfifo2_empty.store(0, std::memory_order_relaxed);
        g_infifo1_empty.store(0, std::memory_order_relaxed);
        g_infifo2_empty.store(0, std::memory_order_relaxed);
        for (int i=0; i<4; i++) {
            g_AEstatus1[i].store(0, std::memory_order_relaxed);
            g_AEstatus2[i].store(0, std::memory_order_relaxed);
        }

        // These FIFOs interface between the 20ms tx/rxProcessing()
        // loop and the demodulator, which requires a variable number
        // of input samples to adjust for timing clock differences
        // between remote tx and rx.  These FIFOs also help with the
        // different processing block size of different FreeDV modes.

        // TODO: might be able to tune these on a per waveform basis, or refactor
        // to a neater design with less layers of FIFOs

        int modem_samplerate, rxInFifoSizeSamples, rxOutFifoSizeSamples;
        modem_samplerate = freedvInterface.getRxModemSampleRate();
        rxInFifoSizeSamples = freedvInterface.getRxNumModemSamples();
        rxOutFifoSizeSamples = freedvInterface.getRxNumSpeechSamples();

        // add an extra 40ms to give a bit of headroom for processing loop adding samples
        // which operates on 20ms buffers

        rxInFifoSizeSamples += 0.04*modem_samplerate;
        rxOutFifoSizeSamples += 0.04*modem_samplerate;

        log_debug("rxInFifoSizeSamples: %d rxOutFifoSizeSamples: %d", rxInFifoSizeSamples, rxOutFifoSizeSamples);

        // Init Equaliser Filters ------------------------------------------------------

        m_newMicInFilter = m_newSpkOutFilter = true;
        g_mutexProtectingCallbackData.Lock();

        g_rxUserdata->micInEQEnable.store(wxGetApp().appConfiguration.filterConfiguration.micInChannel.eqEnable, std::memory_order_relaxed);
        g_rxUserdata->spkOutEQEnable.store(wxGetApp().appConfiguration.filterConfiguration.spkOutChannel.eqEnable, std::memory_order_relaxed);

        if (g_nSoundCards == 1)
        {
            designEQFilters(
                g_rxUserdata, 
                wxGetApp().appConfiguration.audioConfiguration.soundCard1Out.sampleRate, 
                0);
        }
        else
        {
            designEQFilters(
                g_rxUserdata, 
                wxGetApp().appConfiguration.audioConfiguration.soundCard2Out.sampleRate, 
                wxGetApp().appConfiguration.audioConfiguration.soundCard2In.sampleRate);
        }

        m_newMicInFilter = m_newSpkOutFilter = false;
        g_mutexProtectingCallbackData.Unlock();

        // optional tone in left channel to reliably trigger vox

        g_rxUserdata->leftChannelVoxTone = wxGetApp().appConfiguration.rigControlConfiguration.leftChannelVoxTone;

        // Set sound card callbacks
        rxInSoundDevice->setOnAudioData(&OnRxInAudioData_, g_rxUserdata);
        
        rxInSoundDevice->setOnAudioOverflow([](IAudioDevice&, void*)
        {
            g_AEstatus1[1].fetch_add(1, std::memory_order_relaxed);
        }, nullptr);
        
        rxInSoundDevice->setOnAudioUnderflow([](IAudioDevice&, void*)
        {
            g_AEstatus1[0].fetch_add(1, std::memory_order_relaxed);
        }, nullptr);
        
        rxInSoundDevice->setOnAudioError(errorCallback, this);
        rxOutSoundDevice->setOnAudioError(errorCallback, this);
        
        if (txInSoundDevice && txOutSoundDevice)
        {
            rxOutSoundDevice->setOnAudioData(&OnRxOutAudioData_, g_rxUserdata);
            
            rxOutSoundDevice->setOnAudioOverflow([](IAudioDevice&, void*)
            {
                g_AEstatus2[3].fetch_add(1, std::memory_order_relaxed);
            }, nullptr);
        
            rxOutSoundDevice->setOnAudioUnderflow([](IAudioDevice&, void*)
            {
                g_AEstatus2[2].fetch_add(1, std::memory_order_relaxed);
            }, nullptr);
        }
        else
        {
            rxOutSoundDevice->setOnAudioData([](IAudioDevice& dev, void* data, size_t size, void* state) FREEDV_NONBLOCKING {
                paCallBackData* cbData = static_cast<paCallBackData*>(state);
                short* audioData = static_cast<short*>(data);
                short* tmpOutput = cbData->tmpWriteRxBuffer_.get();

                auto toRead = std::min((size_t)cbData->outfifo1->numUsed(), size);
                if (toRead < size)
                {
                    g_outfifo1_empty.fetch_add(1, std::memory_order_relaxed);
                }

                if (toRead > 0 && cbData->outfifo1->read(tmpOutput, toRead) != 0)
                {
                    // A concurrent reset() (e.g. on a TX/RX transition) can make a
                    // read that numUsed() just reported as available fail. Treat
                    // that as silence rather than replaying whatever was left over
                    // in tmpOutput from the previous callback.
                    toRead = 0;
                }
                auto numChannels = dev.getNumChannels();
                for (size_t count = 0; count < size; count++)
                {
                    for (int j = 0; j < numChannels; j++)
                    {
                        *audioData++ = (count < toRead) ? tmpOutput[count] : 0;
                    }
                }
            }, g_rxUserdata);
            
            rxOutSoundDevice->setOnAudioOverflow([](IAudioDevice&, void*)
            {
                g_AEstatus1[3].fetch_add(1, std::memory_order_relaxed);
            }, nullptr);
        
            rxOutSoundDevice->setOnAudioUnderflow([](IAudioDevice&, void*)
            {
                g_AEstatus1[2].fetch_add(1, std::memory_order_relaxed);
            }, nullptr);
        }
        
        // Create link to allow monitoring TX/VK audio
        wxGetApp().linkStep = std::make_shared<LinkStep>(rxOutSoundDevice->getSampleRate());
        
        // Nothing's left over from an earlier start that got no further
        // than this (below, when a device couldn't be opened): its
        // processing threads were never started, and mustn't be mistaken
        // for this start's, e.g. on changing to receiving only.
        m_txThread = nullptr;
        m_rxThread = nullptr;

        // start tx/rx processing thread
        if (txInSoundDevice && txOutSoundDevice)
        {
            m_txThread = std::make_shared<TxRxThread>(true, txInSoundDevice->getSampleRate(), txOutSoundDevice->getSampleRate(), wxGetApp().linkStep, txInSoundDevice, MakeTxRxUiHooks());
            
            if (!txInSoundDevice->isRunning())
            {
                // A device that didn't come up: bring the half-started
                // session down the way a Stop would, so the engine, the
                // FIFOs and the thread objects don't linger on a start that
                // failed -- and so the engine isn't left with this window
                // registered as its error handler.
                stopRxStream();
                return;
            }

            if (!txOutSoundDevice->isRunning())
            {
                // As above.
                stopRxStream();
                return;
            }
        }

        m_rxThread = std::make_shared<TxRxThread>(false, rxInSoundDevice->getSampleRate(), rxOutSoundDevice->getSampleRate(), wxGetApp().linkStep, rxInSoundDevice, MakeTxRxUiHooks());

        rxInSoundDevice->start();
        if (!rxInSoundDevice->isRunning())
        {
            // As above.
            stopRxStream();
            return;
        }

        rxOutSoundDevice->start();
        if (!rxOutSoundDevice->isRunning())
        {
            // Same as the device failures above.
            stopRxStream();
            return;
        }

        // Both processing threads are only started now, once every device
        // is open: a thread that was started but never signalled to start
        // (what the failures above would leave behind) can't be stopped,
        // and FreeDV then hangs when it exits.
        if (m_txThread != nullptr)
        {
            m_txThread->start();
        }

        m_rxThread->start();

        // Logic to ensure that both TX/RX threads start work at the 
        // same time. This makes sure there are no dropouts at the beginning
        // of full duplex TX.
        m_rxThread->waitForReady();
        if (m_txThread != nullptr)
        {
            m_txThread->waitForReady();
        }
        m_rxThread->signalToStart();
        if (m_txThread != nullptr)
        {
            m_txThread->signalToStart();
        }
    
        log_debug("starting tx/rx processing thread");

        // Work around an issue where the buttons stay disabled even if there
        // is an error opening one or more audio device(s).
        bool txDevicesRunning = 
            (!txInSoundDevice || txInSoundDevice->isRunning()) &&
            (!txOutSoundDevice || txOutSoundDevice->isRunning());
        bool rxDevicesRunning = 
            (rxInSoundDevice && rxInSoundDevice->isRunning()) &&
            (rxOutSoundDevice && rxOutSoundDevice->isRunning());
        m_RxRunning.store(txDevicesRunning && rxDevicesRunning, std::memory_order_release);
    }

    if (m_RxRunning.load(std::memory_order_acquire))
    {
        StartLowLatencyActivity();
    }
}

bool MainFrame::validateSoundCardSetup(bool silent)
{
    bool canRun = true;

    // Translate device names to IDs
    auto engine = AudioEngineFactory::GetAudioEngine();
    engine->setOnEngineError([this, silent](IAudioEngine&, std::string error, void*) {
        if (silent) return;
        CallAfter([this, error = std::move(error)]() {
            wxMessageBox(wxString::Format(
                _("Error encountered while initializing the audio engine: %s."),
                error), _("Error"), wxOK, this);
        });
    }, nullptr);
    engine->start();
    
    auto defaultInputDevice = engine->getDefaultAudioDevice(IAudioEngine::AUDIO_ENGINE_IN);
    auto defaultOutputDevice = engine->getDefaultAudioDevice(IAudioEngine::AUDIO_ENGINE_OUT);
    
    bool hasSoundCard1InDevice = wxGetApp().appConfiguration.audioConfiguration.soundCard1In.deviceName != "none";
    bool hasSoundCard1OutDevice = wxGetApp().appConfiguration.audioConfiguration.soundCard1Out.deviceName != "none";
    bool hasSoundCard2InDevice = wxGetApp().appConfiguration.audioConfiguration.soundCard2In.deviceName != "none";
    bool hasSoundCard2OutDevice = wxGetApp().appConfiguration.audioConfiguration.soundCard2Out.deviceName != "none";
    
    g_nSoundCards.store(0, std::memory_order_release);
    if (hasSoundCard1InDevice && hasSoundCard1OutDevice) {
        g_nSoundCards.store(1, std::memory_order_release);
        if (hasSoundCard2InDevice && hasSoundCard2OutDevice)
            g_nSoundCards.store(2, std::memory_order_release);
    }
    
    // For the purposes of validation, number of channels isn't necessary.
    auto soundCard1InDevice = engine->getAudioDevice(wxGetApp().appConfiguration.audioConfiguration.soundCard1In.deviceName, IAudioEngine::AUDIO_ENGINE_IN, wxGetApp().appConfiguration.audioConfiguration.soundCard1In.sampleRate, 1);
    auto soundCard1OutDevice = engine->getAudioDevice(wxGetApp().appConfiguration.audioConfiguration.soundCard1Out.deviceName, IAudioEngine::AUDIO_ENGINE_OUT, wxGetApp().appConfiguration.audioConfiguration.soundCard1Out.sampleRate, 1);
    auto soundCard2InDevice = engine->getAudioDevice(wxGetApp().appConfiguration.audioConfiguration.soundCard2In.deviceName, IAudioEngine::AUDIO_ENGINE_IN, wxGetApp().appConfiguration.audioConfiguration.soundCard2In.sampleRate, 1);
    auto soundCard2OutDevice = engine->getAudioDevice(wxGetApp().appConfiguration.audioConfiguration.soundCard2Out.deviceName, IAudioEngine::AUDIO_ENGINE_OUT, wxGetApp().appConfiguration.audioConfiguration.soundCard2Out.sampleRate, 1);

    wxString failedDeviceName;
    if (wxGetApp().appConfiguration.audioConfiguration.soundCard1In.deviceName != "none" && !soundCard1InDevice)
    {
        failedDeviceName = wxGetApp().appConfiguration.audioConfiguration.soundCard1In.deviceName.get();
        canRun = false;
    }
    else if (canRun && wxGetApp().appConfiguration.audioConfiguration.soundCard1Out.deviceName != "none" && !soundCard1OutDevice)
    {
        failedDeviceName = wxGetApp().appConfiguration.audioConfiguration.soundCard1Out.deviceName.get();
        canRun = false;
    }
    else if (canRun && wxGetApp().appConfiguration.audioConfiguration.soundCard2In.deviceName != "none" && !soundCard2InDevice)
    {
        failedDeviceName = wxGetApp().appConfiguration.audioConfiguration.soundCard2In.deviceName.get();
        canRun = false;
    }
    else if (canRun && wxGetApp().appConfiguration.audioConfiguration.soundCard2Out.deviceName != "none" && !soundCard2OutDevice)
    {
        failedDeviceName = wxGetApp().appConfiguration.audioConfiguration.soundCard2Out.deviceName.get();
        canRun = false;
    }
    
    if (canRun && g_nSoundCards.load(std::memory_order_acquire) == 0)
    {
        if (!silent)
        {
            // No audio devices configured — open Options so the user can set them up.
            CallAfter([&]() {
                wxCommandEvent dummy;
                OnToolsOptions(dummy);
            });
        }
        canRun = false;
    }
    else if (!canRun)
    {
        if (!silent)
        {
            wxMessageBox(wxString::Format(
                _("Your %s device cannot be found and may have been removed from your system. Please reattach this device, close this message box and retry. If this fails, go to Tools->Settings to check your settings."),
                failedDeviceName), _("Sound Device Not Found"), wxOK, this);
        }
    }
    else
    {
        // Below 8 kHz, FreeDV can't run at all. Mic and speaker devices
        // below 16 kHz still work (audio is resampled), but they can't carry
        // the upper half of RADE's 8 kHz audio bandwidth, so warn instead.
        const int MIN_SAMPLE_RATE = 8000;
        const int MIN_SAMPLE_RATE_ANALOG_RECOMMENDED = 16000;
        auto& audioConfig = wxGetApp().appConfiguration.audioConfiguration;
        bool oneSoundCard = g_nSoundCards.load(std::memory_order_acquire) == 1;

        struct DeviceToCheck
        {
            wxString deviceName;
            int sampleRate;
            bool isAnalog;
        };
        DeviceToCheck devicesToCheck[] = {
            { audioConfig.soundCard1In.deviceName, audioConfig.soundCard1In.sampleRate, false },
            { audioConfig.soundCard1Out.deviceName, audioConfig.soundCard1Out.sampleRate, oneSoundCard },
            { audioConfig.soundCard2In.deviceName, audioConfig.soundCard2In.sampleRate, true },
            { audioConfig.soundCard2Out.deviceName, audioConfig.soundCard2Out.sampleRate, true },
        };

        std::vector<wxString> lowRateDeviceList;
        wxString lowRateAnalogDevices;
        for (auto& device : devicesToCheck)
        {
            const wxString& deviceName = device.deviceName;
            if (deviceName == "none")
            {
                continue;
            }

            if (device.sampleRate < MIN_SAMPLE_RATE)
            {
                if (!silent)
                {
                    wxMessageBox(wxString::Format(
                        _("Your %s device is set to use a sample rate of %d, which is less than the minimum of %d. Please go to Tools->Settings to check your settings."),
                        deviceName, device.sampleRate, MIN_SAMPLE_RATE), _("Sample Rate Too Low"), wxOK, this);
                }
                canRun = false;
                break;
            }
            else if (device.isAnalog && device.sampleRate < MIN_SAMPLE_RATE_ANALOG_RECOMMENDED)
            {
                log_warn("%s is using a sample rate of %d; audio above %d Hz will be lost", (const char*)deviceName.ToUTF8(), device.sampleRate, device.sampleRate / 2);
                wxString lowRateDeviceString = wxString::Format("%s (%d Hz)", deviceName, device.sampleRate);
                bool found = false;
                for (auto& str : lowRateDeviceList)
                {
                    if (str == lowRateDeviceString)
                    {
                        found = true;
                        break;
                    }
                }
                if (!found) lowRateDeviceList.push_back(lowRateDeviceString);
            }
        }

        // Only warn once per session so that each Start doesn't bring this up again.
        for (auto& str : lowRateDeviceList)
        {
            lowRateAnalogDevices += wxString::Format("\n%s", str);
        }

        static bool lowRateWarningShown = false;
        if (canRun && !silent && !lowRateAnalogDevices.IsEmpty() && !lowRateWarningShown)
        {
            lowRateWarningShown = true;
            wxMessageBox(wxString::Format(
                _("The following microphone/speaker devices are set to a sample rate below the recommended minimum of %d Hz:\n%s\n\nFreeDV will still work, but speech will sound muffled to you or to other stations, depending on which device it is. If your device supports a sample rate higher than 16 kHz, consider enabling it."),
                MIN_SAMPLE_RATE_ANALOG_RECOMMENDED, lowRateAnalogDevices), _("Low Sample Rate"), wxOK | wxICON_WARNING, this);
        }
    }
    
    engine->stop();
    engine->setOnEngineError(nullptr, nullptr);
    
    return canRun;
}

void MainFrame::initializeFreeDVReporter_()
{
    bool receiveOnly = isReceiveOnly();
    
    auto oldReporterObject = wxGetApp().m_sharedReporterObject;
    wxGetApp().m_sharedReporterObject =
        std::make_shared<FreeDVReporter>(
            wxGetApp().appConfiguration.reportingConfiguration.freedvReporterHostname.get().ToStdString(),
            wxGetApp().appConfiguration.reportingConfiguration.reportingCallsign.get().ToStdString(),
            wxGetApp().appConfiguration.reportingConfiguration.reportingGridSquare.get().ToStdString(),
            std::string("FreeDV ") + GetFreeDVVersion(),
            receiveOnly,
            false,
            wxGetApp().appConfiguration.reportingConfiguration.freedvReporterUseTls);
    assert(wxGetApp().m_sharedReporterObject);
    
    // If we're running, remove any existing reporter object.
    if (oldReporterObject != nullptr)
    {
        for (auto& ptr : wxGetApp().m_reporters)
        {
            if (ptr == oldReporterObject)
            {
                oldReporterObject = nullptr;
                ptr = wxGetApp().m_sharedReporterObject;
                break;
            }
        }
    }
    
    // Make built in FreeDV Reporter client available.
    if (m_reporterDialog == nullptr)
    {
        m_reporterDialog = new FreeDVReporterDialog(this);
    }
        
    m_reporterDialog->setReporter(wxGetApp().m_sharedReporterObject);
    m_reporterDialog->refreshLayout();
    
    // Set up QSY request handler
    wxGetApp().m_sharedReporterObject->setOnQSYRequestWithSidebandFn(std::bind(&MainFrame::onQsyRequest_, this, _1, _2, _3, _4));

    // The server refusing to let us report (it doesn't accept the callsign)
    // otherwise only shows as an empty FreeDV Reporter window.
    wxGetApp().m_sharedReporterObject->setReportingRefusedFn(std::bind(&MainFrame::onReportingRefused_, this, _1));
    
    auto txStatus = g_tx.load(std::memory_order_acquire);
    if (!freedvInterface.isRunning())
    {
        wxGetApp().m_sharedReporterObject->hideFromView();
    }
    else
    {
        wxGetApp().m_sharedReporterObject->transmit(freedvInterface.getCurrentTxModeStr(), txStatus && !receiveOnly);
        wxGetApp().m_sharedReporterObject->freqChange(wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency);
        // (Not a repeat: the FreeDVReporter made above is new, and doesn't
        // know the sideband until told. It then keeps it across reconnects.)
        wxGetApp().m_sharedReporterObject->sidebandChange(reportedSideband_);
    }
    wxGetApp().m_sharedReporterObject->connect();
}

void MainFrame::onReportingRefused_(std::string const& reason)
{
    // Called on the reporter's thread. The backend retries as a viewer after a
    // refusal, so this runs once per connect(), not once per retry.
    CallAfter([this, reason]() {
        // The reporter connects (and asks to report) even with reporting off,
        // so a bad callsign left behind by an older version must not warn
        // someone who isn't reporting at all.
        if (!wxGetApp().appConfiguration.reportingConfiguration.reportingEnabled ||
            !wxGetApp().appConfiguration.reportingConfiguration.freedvReporterEnabled)
        {
            return;
        }

        wxString callsign = wxGetApp().appConfiguration.reportingConfiguration.reportingCallsign;
        wxString message = wxString::Format(
            _("FreeDV Reporter refused to let \"%s\" report, so your station won't be reported. "
              "The other stations are still shown.\n\n"
              "FreeDV Reporter accepts amateur radio callsigns only (e.g. W1AW, 2E0ABC or 3DA0RU). "
              "Correct the callsign in Settings->Edit Settings."),
            callsign);
        if (!reason.empty())
        {
            message += wxString::Format(_("\n\nThe server said: %s"), wxString::FromUTF8(reason.c_str(), reason.size()));
        }
        wxMessageBox(message, _("FreeDV Reporter"), wxOK | wxICON_WARNING, this);
    });
}

void MainFrame::onQsyRequest_(std::string callsign, uint64_t freqHz, std::string message, IReporter::Sideband sideband)
{
    // A separate object needs to be created here since wxWidgets doesn't support more
    // than two arguments for CallAfter().
    QsyRequestArgs* args = new QsyRequestArgs;
    assert(args != nullptr);
    args->callsign = std::move(callsign);
    args->freqHz = freqHz;
    args->message = std::move(message);
    args->sideband = sideband;

    CallAfter(&MainFrame::onQsyRequestUIThread_, args);
}

void MainFrame::onQsyRequestUIThread_(QsyRequestArgs* args)
{
    // Copy passed-in args and delete args carrier object.
    std::string callsign = args->callsign;
    uint64_t freqHz = args->freqHz;
    std::string message = args->message;
    IReporter::Sideband sideband = args->sideband;
    delete args;

    wxString fmtMsg;
    wxString sidebandString;
    if (sideband == IReporter::Sideband::USB || sideband == IReporter::Sideband::LSB)
    {
        // The sideband they're on, where they've said.
        sidebandString = (sideband == IReporter::Sideband::USB) ? wxT("USB") : wxT("LSB");
        // TRANSLATORS: First %s is a callsign, second %s is a frequency and third %s is the sideband (USB or LSB).
        fmtMsg = _("%s has requested that you QSY to %s kHz %s.");
    }
    else
    {
        // TRANSLATORS: First %s is a callsign, second %s is a frequency.
        fmtMsg = _("%s has requested that you QSY to %s kHz.");
    }
        
    if (!wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz)
    {
        if (!sidebandString.IsEmpty())
        {
            // TRANSLATORS: First %s is a callsign, second %s is a frequency and third %s is the sideband (USB or LSB).
            fmtMsg = _("%s has requested that you QSY to %s MHz %s.");
        }
        else
        {
            // TRANSLATORS: First %s is a callsign, second %s is a frequency.
            fmtMsg = _("%s has requested that you QSY to %s MHz.");
        }
    }
        
    // (As the frequency box shows it, dial or centre: it's put there below.)
    wxString freqString = wxGetApp().dialToDisplayedFrequency(freqHz);
    
    wxString fullMessage = sidebandString.IsEmpty() ?
        wxString::Format(fmtMsg, callsign, freqString) :
        wxString::Format(fmtMsg, callsign, freqString, sidebandString);
    int dialogStyle = wxOK | wxICON_INFORMATION | wxCENTRE;
        
    auto rigController = snapshotRigFrequencyController();
    if (rigController != nullptr && 
        (wxGetApp().appConfiguration.rigControlConfiguration.hamlibEnableFreqModeChanges || wxGetApp().appConfiguration.rigControlConfiguration.hamlibEnableFreqChangesOnly))
    {
        // TRANSLATORS: %s is the QSY request message.
        fullMessage = wxString::Format(_("%s Would you like to change to that frequency now?"), fullMessage);
        dialogStyle = wxYES_NO | wxICON_QUESTION | wxCENTRE;
    }
        
    wxMessageDialog messageDialog(this, fullMessage, _("FreeDV Reporter"), dialogStyle);

    if (dialogStyle & wxYES_NO)
    {
        messageDialog.SetYesNoLabels(_("Change Frequency"), _("Cancel"));
    }

    auto answer = ShowMessageDialog(messageDialog);
    if (answer == wxID_YES)
    {
        // On their sideband too, while there (see getCurrentMode_()).
        wxGetApp().followSideband(freqHz, sideband);

        // This will implicitly cause Hamlib to change the frequency and mode
        // (OnChangeReportFrequency())... Compared as OnChangeReportFrequency()
        // does, not with what's in the box: "14.25" typed in is already
        // 14.2500.
        bool frequencyChanges = freqString != wxGetApp().dialToDisplayedFrequency(
            wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency);
        setReportFrequencyBoxText_(freqString);

        // ...if the frequency changes. If FreeDV's already there, it may
        // still need to change sideband.
        auto rigController = snapshotRigFrequencyController();
        if (!frequencyChanges && rigController != nullptr && sideband != IReporter::Sideband::UNKNOWN &&
            wxGetApp().appConfiguration.rigControlConfiguration.hamlibEnableFreqModeChanges)
        {
            rigController->setMode(getCurrentMode_());
        }
    }
}

void MainFrame::onAudioEngineError_(IAudioEngine&, std::string const& error, void*)
{
     // Reported without waiting for the UI thread, as the device errors are:
     // this runs on whichever thread the engine reported from, which can be
     // one the UI thread is itself waiting on (the engine's COM thread on
     // Windows), or one holding a lock the UI thread wants (PulseAudio's
     // start/stop lock, held around its error reports). Logged as a warning
     // in case the window closes before the message box can be shown; the
     // message box is how the error is reported.
     log_warn("%s", error.c_str());
     CallAfter([this, error]() {
         wxMessageBox(wxString::Format(
                          _("Error encountered while initializing the audio engine: %s."),
                          error), _("Error"), wxOK, this);
     });
}

void MainFrame::onAudioDeviceError_(std::string const& error)
{
    // Some devices' messages are in the catalog (TCI audio's, which are
    // TciSession's); for the others this changes nothing.
    wxMessageBox(wxString::Format(_("Error encountered while processing audio: %s"), wxGetTranslation(wxString(error))), _("Error"), wxOK);
}

void MainFrame::OnAudioDeviceError_(IAudioDevice&, std::string const& error, void* state)
{
    MainFrame* castedState = (MainFrame*)state;
    log_error("%s", error.c_str());
    castedState->CallAfter(&MainFrame::onAudioDeviceError_, error);
}

void MainFrame::OnTxInAudioData_(IAudioDevice& dev, void* data, size_t size, void* state) FREEDV_NONBLOCKING
{
    paCallBackData* cbData = static_cast<paCallBackData*>(state);
    short* audioData = static_cast<short*>(data);
    short* tmpInput = cbData->tmpReadTxBuffer_.get();

    if (!endingTx.load(std::memory_order_acquire)) 
    {
        auto numChannels = dev.getNumChannels();
        for(size_t i = 0; i < size; i++, audioData += numChannels)
        {
            tmpInput[i] = audioData[0];
        }
        if (isModemRunning.load(std::memory_order_acquire) && cbData->infifo2->write(tmpInput, size)) 
        {
            g_infifo2_full.fetch_add(1, std::memory_order_relaxed);
        }

        // Separate copy for the TX level meter (see g_levelMeterTxRawFifo).
        g_levelMeterTxRawFifo.write(tmpInput, size);
    }
}

void MainFrame::OnTxOutAudioData_(IAudioDevice& dev, void* data, size_t size, void* state) FREEDV_NONBLOCKING
{
    paCallBackData* cbData = static_cast<paCallBackData*>(state);
    short* audioData = static_cast<short*>(data);
    short* tmpOutput = cbData->tmpWriteTxBuffer_.get();

    auto toRead = std::min((size_t)cbData->outfifo1->numUsed(), size);
    auto isTuning = cbData->isTuning.load(std::memory_order_acquire);
    bool underflow = toRead < size && !isTuning;
    if (underflow)
    {
        g_outfifo1_empty.fetch_add(1, std::memory_order_relaxed);
        if (g_tx.load(std::memory_order_acquire))
        {
            g_outfifo1_emptyWhileTransmitting.fetch_add(1, std::memory_order_relaxed);
        }
    }

    // At the end of an over, once the EOO is queued, what's left in outfifo1
    // is the end of it (and of the silence after it), which needn't fill a
    // whole callback. togglePTT() takes this underflow to mean that all of it
    // has gone out, and anything still in outfifo1 is thrown away when TX
    // ends, so play it now, padded with silence. Mid-over, a short FIFO is
    // left as it is so that the audio stays in one piece once it catches up.
    bool playPartial = underflow && toRead > 0 &&
        endingTx.load(std::memory_order_acquire) &&
        g_eoo_enqueued.load(std::memory_order_acquire);

    if (!underflow || playPartial)
    {
        if (playPartial && cbData->outfifo1->read(tmpOutput, toRead) != 0)
        {
            toRead = 0;
        }
        else if (!playPartial && toRead >= size && cbData->outfifo1->read(tmpOutput, size) != 0)
        {
            // Raced with a concurrent reset(); nothing was actually copied
            // into tmpOutput, so fall back to silence below instead of
            // replaying stale samples from the previous callback.
            toRead = 0;
        }

        auto numChannels = dev.getNumChannels();
        auto enableVoxTone = g_tx.load(std::memory_order_acquire) && cbData->leftChannelVoxTone.load(std::memory_order_acquire);
        auto sr = dev.getSampleRate();

        if (isTuning)
        {
            // This may be better as a pipeline step but would also add additional
            // complexity (i.e. additional decision steps to let through the sine wave
            // vs. regular TX).
            auto txLevel = g_tuneLevelScale.load(std::memory_order_acquire) * (SHRT_MAX / 2);

            // Load once before the loop and store once after to avoid per-sample atomic
            // memory barriers, which can cause the audio callback to overrun its deadline.
            auto sineWaveSampleNumber = cbData->tuneSineWaveSampleNumber.load(std::memory_order_acquire);
            const double phaseIncrement = 2.0 * M_PI * FDMDV_FCENTRE / sr;
            for (unsigned long index = 0; index < size; index++)
            {
                auto carrierSample = txLevel * sin(phaseIncrement * sineWaveSampleNumber);
                for (int i = 0; i < numChannels; i++)
                {
                    *audioData++ = carrierSample;
                }
                // Conditional branch is cheaper than integer division (% sr).
                if (++sineWaveSampleNumber >= (int)sr)
                    sineWaveSampleNumber = 0;
            }
            cbData->tuneSineWaveSampleNumber.store(sineWaveSampleNumber, std::memory_order_release);
        }
        else
        {
            for (size_t count = 0; count < size; count++, audioData += numChannels)
            {
                 auto output = (count < toRead) ? tmpOutput[count] : 0;

                // write signal to all channels to start. This is so that
                // the compiler can optimize for the most common case.
                for (auto j = 0; j < numChannels; j++)
                {
                    audioData[j] = output;
                }
                        
                // If VOX tone is enabled, go back through and add the VOX tone
                // on the left channel.
                if (enableVoxTone)
                {
                    cbData->voxTonePhase += 2.0*M_PI*VOX_TONE_FREQ/sr;
                    cbData->voxTonePhase -= 2.0*M_PI*floor(cbData->voxTonePhase/(2.0*M_PI));
                    audioData[0] = VOX_TONE_AMP*cos(cbData->voxTonePhase);
                }
            }
        }
    }
}

void MainFrame::OnRxInAudioData_(IAudioDevice& dev, void* data, size_t size, void* state) FREEDV_NONBLOCKING
{
    paCallBackData* cbData = static_cast<paCallBackData*>(state);
    short* audioData = static_cast<short*>(data);
    short* tmpInput = cbData->tmpReadRxBuffer_.get();

    auto numChannels = dev.getNumChannels();
    for (size_t i = 0; i < size; i++, audioData += numChannels)
    {
        tmpInput[i] = audioData[0];
    }
    if (isModemRunning.load(std::memory_order_acquire) && cbData->infifo1->write(tmpInput, size)) 
    {
        g_infifo1_full.fetch_add(1, std::memory_order_relaxed);
    }
}

void MainFrame::OnRxOutAudioData_(IAudioDevice& dev, void* data, size_t size, void* state) FREEDV_NONBLOCKING
{
    paCallBackData* cbData = static_cast<paCallBackData*>(state);
    short* audioData = static_cast<short*>(data);
    short* tmpOutput = cbData->tmpWriteRxBuffer_.get();

    auto toRead = std::min((size_t)cbData->outfifo2->numUsed(), size);
    if (toRead < size)
    {
        g_outfifo2_empty.fetch_add(1, std::memory_order_relaxed);
    }

    if (toRead > 0 && cbData->outfifo2->read(tmpOutput, toRead) != 0)
    {
        // Raced with a concurrent reset(); nothing was actually copied
        // into tmpOutput, so fall back to silence below instead of
        // replaying stale samples from the previous callback.
        toRead = 0;
    }

    auto numChannels = dev.getNumChannels();
    for (size_t count = 0; count < size; count++)
    {
        for (int j = 0; j < numChannels; j++)
        {
            *audioData++ = (count < toRead) ? tmpOutput[count] : 0;
        }
    }
}

