/*
  ongui.cpp

  The simpler GUI event handlers.
*/

#include <sstream>
#include <iomanip>
#include <locale>
#include <cmath>
#include <cstring>
#include <vector>

#include "main.h"
#include "defines.h"

#include "git_version.h"
#include "build_date.h"
#include <wx/tooltip.h>
#include "gui/dialogs/dlg_filter.h"
#include "gui/dialogs/dlg_options.h"
#include "gui/dialogs/dlg_setup_wizard.h"
#include "gui/dialogs/freedv_reporter.h"
#include "gui/dialogs/monitor_volume_adj.h"
#include "gui/dialogs/log_entry.h"
#include "gui/util/FrequencyOps.h"
#include "gui/util/FrequencyListText.h"

#if defined(WIN32)
#include "rig_control/omnirig/OmniRigController.h"
#endif // defined(WIN32)

extern std::atomic<int>   g_analog;
extern std::atomic<bool>   g_tx;
extern std::atomic<int64_t> g_rxMutedUntilNs;
extern std::atomic<int64_t> g_rxInputLatencyUs;

// Maximum time to keep RX muted after TX while waiting for the radio to
// confirm that it has stopped transmitting.
static constexpr auto RX_MUTE_MAX_WAIT_FOR_RADIO = std::chrono::milliseconds(2000);

// Longest audio device latency that's believed. Some sound systems report
// ones that can't be right (e.g. about 2055 seconds for record streams on
// some PipeWire versions, #1601), and waiting that long after TX would keep
// RX muted, or hold up going back to RX.
static constexpr int64_t MAX_AUDIO_LATENCY_US = 1000000;

static int64_t GetPlausibleLatencyUs_(const std::shared_ptr<IAudioDevice>& device, const char* which)
{
    if (!device)
    {
        return 0;
    }

    int64_t latency = device->getLatencyInMicroseconds();
    if (latency < 0 || latency > MAX_AUDIO_LATENCY_US)
    {
        int64_t used = latency < 0 ? 0 : MAX_AUDIO_LATENCY_US;
        log_warn(
            "The %s device reported a latency of %lld us; using %lld us instead",
            which, (long long)latency, (long long)used);
        latency = used;
    }
    return latency;
}

extern std::atomic<bool>  g_monitorTxAudio;
extern std::atomic<float> g_monitorTxAudioVol;
extern std::atomic<int>   g_State, g_prev_State;
extern FreeDVInterface freedvInterface;
extern short *g_error_hist, *g_error_histn;
extern std::atomic<int> g_resyncs;
extern int g_Nc;
extern int g_txLevel;
extern std::atomic<float> g_txLevelScale;
extern int g_tuneLevel;
extern std::atomic<float> g_tuneLevelScale;

extern wxConfigBase *pConfig;
extern std::atomic<bool> endingTx;
extern std::atomic<int> g_outfifo1_empty;
extern std::atomic<bool> g_voice_keyer_tx;
extern paCallBackData* g_rxUserdata;

extern std::atomic<SNDFILE*>            g_sfRecFileFromModulator;
extern std::atomic<bool>                g_recFileFromModulator;
extern std::atomic<SNDFILE*> g_sfRecFile;
extern std::atomic<bool> g_recFileFromRadio;

extern std::atomic<bool>                g_playFileFromRadio;

extern std::atomic<SNDFILE*> g_sfRecMicFile;

extern wxMutex g_mutexProtectingCallbackData;

extern std::atomic<bool>     g_totBeepActive;

static wxString bandNameForFilter(FilterFrequency band);

extern std::atomic<bool> g_eoo_enqueued;

void clickTune(float frequency); // callback to pass new click freq

//-------------------------------------------------------------------------
// Forces redraw of main panels on window resize.
//-------------------------------------------------------------------------
void MainFrame::topFrame_OnSize( wxSizeEvent& event )
{
    m_auiNbookCtrl->Refresh();
    TopFrame::topFrame_OnSize(event);
}

void MainFrame::OnActivateWindow(wxActivateEvent& event)
{
    if (m_reporterDialog != nullptr)
    {
        m_reporterDialog->closeTooltip();
    }
    
    event.Skip();
}

//-------------------------------------------------------------------------
// OnToolsFreeDVReporter()
//-------------------------------------------------------------------------
void MainFrame::OnToolsFreeDVReporter(wxCommandEvent&)
{
    if (m_reporterDialog == nullptr)
    {
        m_reporterDialog = new FreeDVReporterDialog(this);
    }

    m_reporterDialog->refreshLayout();
    m_reporterDialog->Show();
    m_reporterDialog->Iconize(false); // undo minimize if required
    m_reporterDialog->Raise(); // brings from background to foreground if required
}

//-------------------------------------------------------------------------
// OnToolsFreeDVReporterUI()
//-------------------------------------------------------------------------
void MainFrame::OnToolsFreeDVReporterUI(wxUpdateUIEvent& event)
{
    event.Enable(wxGetApp().appConfiguration.reportingConfiguration.freedvReporterHostname.get().ToStdString() != "");
}

//-------------------------------------------------------------------------
// OnToolsSetupWizard()
//-------------------------------------------------------------------------
void MainFrame::OnToolsSetupWizard(wxCommandEvent&)
{
    SetupWizard wizard(this);
    wizard.ShowModal();
}

void MainFrame::OnToolsSetupWizardUI(wxUpdateUIEvent& event)
{
    // (m_RxRunning is briefly clear while settings are applied, as the audio restarts.)
    event.Enable(!m_RxRunning.load(std::memory_order_acquire) && !applyingSettings_);
}

//-------------------------------------------------------------------------
// OnToolsFilter()
//-------------------------------------------------------------------------
void MainFrame::OnToolsFilter(wxCommandEvent& event)
{
    wxUnusedVar(event);
    
    if (m_filterDialog == nullptr)
    {
         m_filterDialog = new FilterDlg(NULL, m_RxRunning.load(std::memory_order_acquire), &m_newMicInFilter, &m_newSpkOutFilter);
    }
    else
    {
        m_filterDialog->Iconize(false);
        m_filterDialog->SetFocus();
        m_filterDialog->Raise();
    }
    
    m_filterDialog->Show();
}

//-------------------------------------------------------------------------
// OnToolsRadeVersion(): Tools > RADE Version. While running, the modem is
// restarted with the other version the way it is for new audio settings:
// the rig connection, FreeDV Reporter and the session stay as they are.
// Not while transmitting (greyed out then).
//-------------------------------------------------------------------------
void MainFrame::OnToolsRadeVersion(wxCommandEvent& event)
{
    auto version = event.GetId() == ID_RADE_V1 ? FreeDVInterface::RadeVersion::V1 : FreeDVInterface::RadeVersion::V2;
    if (version == freedvInterface.getRadeVersion())
    {
        return;
    }

    if (m_RxRunning.load(std::memory_order_acquire))
    {
        if (applyingSettings_ || onOffInProgress_ || terminating_ || isTransmitBusy_())
        {
            return;
        }
        log_info("Changing RADE version while running");
        pendingRadeVersion_ = version == FreeDVInterface::RadeVersion::V1 ? 1 : 2;
        pendingChangeEffects_ |= ConfigChange::RESTARTS_AUDIO;
        tryApplyPendingSettings_();
        return;
    }

    changeRadeVersion_(version, false);
}

//-------------------------------------------------------------------------
// changeRadeVersion_(): with the modem stopped. retuneRig: the session is
// running, so the radio is moved if the dial moves (at Start otherwise).
//-------------------------------------------------------------------------
void MainFrame::changeRadeVersion_(FreeDVInterface::RadeVersion version, bool retuneRig)
{
    auto& config = wxGetApp().appConfiguration;
    uint64_t oldDial = config.reportingConfiguration.reportingFrequency;
    uint64_t centre = wxGetApp().frequencyDisplay().centreForDial(oldDial);

    // The version's TX levels (by band and otherwise) go with it.
    autoSaveCurrentBandLevels_();
    freedvInterface.setRadeVersion(version);
    config.radeVersion = version == FreeDVInterface::RadeVersion::V1 ? 1 : 2;
    loadTxAttenForBand_(FreeDVReporterDialog::getFilterForFrequency_(oldDial));
    applyTxLevel();

    // Going between LSB and USB, the dial moves 3 kHz to stay on the same
    // signal (in analog, the sideband doesn't change). The radio's put there
    // on Start.
    if (oldDial != 0 && g_analog.load(std::memory_order_relaxed) == 0)
    {
        uint64_t newDial = wxGetApp().frequencyDisplay().dialForCentre(centre);
        if (newDial != oldDial)
        {
            config.reportingConfiguration.reportingFrequency = newDial;
            wxGetApp().forgetFollowedSidebandUnlessAt(newDial);

            auto rigController = snapshotRigFrequencyController();
            if (retuneRig && rigController != nullptr &&
                (config.rigControlConfiguration.hamlibEnableFreqModeChanges || config.rigControlConfiguration.hamlibEnableFreqChangesOnly))
            {
                rigController->setFrequency(newDial);
                if (config.rigControlConfiguration.hamlibEnableFreqModeChanges)
                {
                    rigController->setMode(getCurrentMode_());
                }
            }
        }
    }
    config.save(pConfig);

    // The list, the box and FreeDV Reporter show frequencies for the version.
    updateReportingFreqList_();
    if (m_reporterDialog != nullptr)
    {
        m_reporterDialog->refreshLayout();
    }
    // (FreeDV Reporter stays connected while stopped. The other reporters are
    // made on Start.)
    if (retuneRig)
    {
        for (auto& reporter : wxGetApp().m_reporters)
        {
            reporter->transmit(freedvInterface.getCurrentTxModeStr(), false);
            reporter->freqChange(config.reportingConfiguration.reportingFrequency);
        }
    }
    else if (wxGetApp().m_sharedReporterObject)
    {
        wxGetApp().m_sharedReporterObject->transmit(freedvInterface.getCurrentTxModeStr(), false);
        wxGetApp().m_sharedReporterObject->freqChange(config.reportingConfiguration.reportingFrequency);
    }
    m_textSync->SetLabel(freedvInterface.getCurrentModeStr());
    m_textSync->GetParent()->Layout();
    log_info("RADE version set to %s", freedvInterface.getCurrentModeStr());
}

void MainFrame::OnToolsRadeVersionUI(wxUpdateUIEvent& event)
{
    bool isV1 = freedvInterface.getRadeVersion() == FreeDVInterface::RadeVersion::V1;
    event.Check((event.GetId() == ID_RADE_V1) == isV1);
    event.Enable(!applyingSettings_ && m_togBtnOnOff->IsEnabled() && !isTransmitBusy_());
}

//-------------------------------------------------------------------------
// OnToolsOptions()
//-------------------------------------------------------------------------
void MainFrame::OnToolsOptions(wxCommandEvent& event)
{
    bool oldFreqAsKHz = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz;

    wxUnusedVar(event);

    if (optionsDlg != nullptr && optionsDlg->IsModal())
    {
        // Already showing: e.g. applying what it saved couldn't find a sound
        // card, which opens Settings to fix that.
        optionsDlg->Raise();
        return;
    }

    if (optionsDlg == nullptr)
    {
        optionsDlg = new OptionsDlg(NULL);
        // Initialize the session-active state so controls are displayed
        // correctly in case a session is already running.
        optionsDlg->setSessionActive(m_RxRunning.load(std::memory_order_acquire));
    }
    else
    {
        // The same dialog is shown each time, and still has the return code it
        // was closed with the last time. wxWidgets 3.3.4 on GTK takes one that's
        // already set to mean that the dialog closed itself while being set up,
        // and so wouldn't show it a second time.
        optionsDlg->SetReturnCode(0);
    }

    // After Apply then Cancel, what Apply saved is what FreeDV now uses, so
    // the main window is brought up to date with it as after OK (or it would
    // go on showing, say, the frequency in the units it had).
    int result = optionsDlg->ShowModal();
    if (result == wxOK || optionsDlg->changesApplied())
    {
        // Enable/disable FreeDV Reporter quick options
        m_reporterHidden->Enable(
            wxGetApp().appConfiguration.reportingConfiguration.reportingEnabled &&
            wxGetApp().appConfiguration.reportingConfiguration.freedvReporterEnabled);

        // Update reporting list.
        updateReportingFreqList_();

        // UDP logging may have been turned on or off.
        if (!m_RxRunning.load(std::memory_order_acquire))
        {
            m_logQSO->Enable(canLogQso_());
        }
    
        // Show/hide frequency box based on CAT control configuration.
        m_freqBox->Show(isFrequencyControlEnabled_());
        
        // Show/hide stats box
        statsBox->Show(wxGetApp().appConfiguration.showDecodeStats);

        // XXX - with really short windows, wxWidgets sometimes doesn't size
        // the components properly until the user resizes the window (even if only
        // by a pixel or two). As a really hacky workaround, we emulate this behavior
        // when restoring window sizing. These resize events also happen after configuration
        // is restored but I'm not sure this is necessary.
        wxSize size = GetSize();
        auto w = size.GetWidth();
        auto h = size.GetHeight();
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

        // Show/hide callsign combo box based on reporting Status
        if (wxGetApp().appConfiguration.reportingConfiguration.reportingEnabled)
        {
            m_cboLastReportedCallsigns->Show();
            m_txtCtrlCallSign->Hide();
        }
        else
        {
            m_cboLastReportedCallsigns->Hide();
            m_txtCtrlCallSign->Show();
        }
        
        // Update voice keyer file if different
        wxFileName fullVKPath(wxGetApp().appConfiguration.voiceKeyerWaveFilePath, wxGetApp().appConfiguration.voiceKeyerWaveFile);
        if (wxString::FromUTF8(vkFileName_.c_str()) != fullVKPath.GetFullPath())
        {
            // Clear filename to force reselection next time VK is triggered.
            vkFileName_ = "";
            vkFileCache_.preload(vkFileName_);
            wxGetApp().appConfiguration.voiceKeyerWaveFile = "";
            setVoiceKeyerButtonLabel_("");
        }
        
        // Adjust frequency labels on main window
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

        // If the "Frequency as kHz" option has changed, update the frequencies
        // in the main window's callsign list.
        if (oldFreqAsKHz != wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz)
        {
            for (int index = 0; index < m_lastReportedCallsignListView->GetItemCount(); index++)
            {
                wxString newFreq = "";
                wxString freq = m_lastReportedCallsignListView->GetItemText(index, 1);
                double freqDouble = 0;
                if (!wxNumberFormatter::FromString(freq, &freqDouble) || !std::isfinite(freqDouble))
                {
                    // A row with no frequency stays that way.
                    continue;
                }

                if (wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz)
                {
                    freqDouble *= 1000.0;
                    newFreq = wxNumberFormatter::ToString(freqDouble, 1);
                }
                else
                {
                    freqDouble /= 1000.0;
                    newFreq = wxNumberFormatter::ToString(freqDouble, 4);
                }

                m_lastReportedCallsignListView->SetItem(index, 1, newFreq);
            }
        }

        // Initialize FreeDV Reporter if required. While running, it's done
        // if need be as the new settings are applied (see onSettingsChanged_()).
        if (!m_RxRunning.load(std::memory_order_acquire) && !applyingSettings_)
        {
            initializeFreeDVReporter_();
        }
        
        // Refresh distance column label in case setting was changed.
        if (m_reporterDialog != nullptr)
        {
            m_reporterDialog->refreshLayout();
        }

        // Relayout window so that the changes can take effect.
        m_panel->Layout();
    }
}

//-------------------------------------------------------------------------
// OnToolsOptionsUI()
//-------------------------------------------------------------------------
void MainFrame::OnToolsOptionsUI(wxUpdateUIEvent&)
{
}

//-------------------------------------------------------------------------
// OnHelpCheckUpdates()
//-------------------------------------------------------------------------
void MainFrame::OnHelpCheckUpdates(wxCommandEvent&)
{
    LaunchBrowser("https://github.com/freedv/freedv-gui/releases");
}

//-------------------------------------------------------------------------
// OnHelpCheckUpdatesUI()
//-------------------------------------------------------------------------
void MainFrame::OnHelpCheckUpdatesUI(wxUpdateUIEvent& event)
{
    event.Enable(!m_RxRunning.load(std::memory_order_acquire));
}

//-------------------------------------------------------------------------
// OnHelpManual()
//-------------------------------------------------------------------------
void MainFrame::OnHelpManual( wxCommandEvent& )
{
    LaunchBrowser("https://github.com/freedv/freedv-gui/blob/master/USER_MANUAL.pdf");
}

//-------------------------------------------------------------------------
// OnHelp()
//-------------------------------------------------------------------------
void MainFrame::OnHelp( wxCommandEvent& )
{
    LaunchBrowser("https://freedv.org/#getting-help");
}

//-------------------------------------------------------------------------
//OnHelpAbout()
//-------------------------------------------------------------------------
void MainFrame::OnHelpAbout(wxCommandEvent& event)
{
    wxUnusedVar(event);
    wxString msg;
    wxString version = wxString::FromUTF8(GetFreeDVVersion().c_str());

    // TRANSLATORS: The first two %s are the FreeDV version, the third is the git
    // commit hash and the fourth is the Hamlib version.
    msg.Printf( _("FreeDV GUI %s\n\n"
                "For Help and Support visit: http://freedv.org\n\n"

                "GNU Public License V2.1\n\n"
                "Created by David Witten KD0EAG and David Rowe VK5DGR (2012).  "
                "Currently maintained by Mooneer Salem K6AQ and David Rowe VK5DGR.\n\n"
		"Icon by Louie & Luka from Parakeet.co\n\n"
		"freedv-gui version: %s\n"
                "freedv-gui git hash: %s\n"
                "Using %s\n")
                , version, version, FREEDV_GIT_HASH, hamlib_version
                );

    wxMessageBox(msg, _("About"), wxOK | wxICON_INFORMATION, this);
}

void MainFrame::onFrequencyModeChange_(IRigFrequencyController*, uint64_t freq, IRigFrequencyController::Mode mode)
{
    CallAfter([&, mode, freq]() {
        if (firstFreqUpdateOnConnect_)
        {
            firstFreqUpdateOnConnect_ = false;
            return;
        }

        // The sideband goes to the reporters along with the frequency, so
        // only when that's the radio's: one typed in (manual frequency
        // reporting) may well not be what the radio is on.
        IReporter::Sideband sideband = IReporter::Sideband::UNKNOWN;
        if (!wxGetApp().appConfiguration.reportingConfiguration.reportingEnabled ||
            !wxGetApp().appConfiguration.reportingConfiguration.manualFrequencyReporting)
        {
            if (mode == IRigFrequencyController::USB || mode == IRigFrequencyController::DIGU)
            {
                sideband = IReporter::Sideband::USB;
            }
            else if (mode == IRigFrequencyController::LSB || mode == IRigFrequencyController::DIGL)
            {
                sideband = IReporter::Sideband::LSB;
            }
        }
        // (Sent ahead of the frequency below, so for a moment the new sideband
        // goes with the old frequency: the reverse order has the same moment
        // the other way round. The server batches the two, so its clients
        // usually see both at once. Where the frequency isn't sent below, the
        // radio's frequency is stale or isn't being reported, and FreeDV's
        // still reporting the frequency it was on.)
        reportSideband_(sideband);

        // Update string value.
        switch(mode)
        {
            case IRigFrequencyController::USB:
                m_txtModeStatus->SetLabel(wxT("USB"));
                m_txtModeStatus->Enable(true);
                break;
            case IRigFrequencyController::DIGU:
                m_txtModeStatus->SetLabel(wxT("USB-D"));
                m_txtModeStatus->Enable(true);
                break;
            case IRigFrequencyController::LSB:
                m_txtModeStatus->SetLabel(wxT("LSB"));
                m_txtModeStatus->Enable(true);
                break;
            case IRigFrequencyController::DIGL:
                m_txtModeStatus->SetLabel(wxT("LSB-D"));
                m_txtModeStatus->Enable(true);
                break;
            case IRigFrequencyController::FM:
                m_txtModeStatus->SetLabel(wxT("FM"));
                m_txtModeStatus->Enable(true);
                break;
            case IRigFrequencyController::DIGFM:
                m_txtModeStatus->SetLabel(wxT("FM-D"));
                m_txtModeStatus->Enable(true);
                break;
            case IRigFrequencyController::AM:
                m_txtModeStatus->SetLabel(wxT("AM"));
                m_txtModeStatus->Enable(true);
                break;
            default:
                m_txtModeStatus->SetLabel(_("unk"));
                m_txtModeStatus->Enable(false);
                break;
        }

        // Round to the nearest 100 Hz.
        uint64_t wholeFreq = freq / 100;
        uint64_t remainder = freq % 100;

        if (remainder >= 50)
        {
            wholeFreq++;
        }

        auto newFreq = wholeFreq * 100;

        // Update color based on the mode and current frequency: the mode FreeDV
        // would put the radio in there (on the usual sideband, or a station's
        // after going to it), or for digital, either mode on that sideband.
        auto expectedMode = GetModeForSideband(
            newFreq, wxGetApp().followedSidebandAt(newFreq),
            wxGetApp().appConfiguration.rigControlConfiguration.hamlibUseAnalogModes, g_analog, wxGetApp().frequencyDisplay().radeV1);
        bool isSidebandMode =
            mode == IRigFrequencyController::USB || mode == IRigFrequencyController::DIGU ||
            mode == IRigFrequencyController::LSB || mode == IRigFrequencyController::DIGL;
        bool isMatchingMode = g_analog ?
            (mode == expectedMode) :
            (isSidebandMode && IsLowerSidebandMode(mode) == IsLowerSidebandMode(expectedMode));

        if (isMatchingMode)
        {
            m_txtModeStatus->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT));
        }
        else
        {
            m_txtModeStatus->SetForegroundColour(wxColor(*wxRED));
        }

        // Update frequency box, unless what's reported was read from the
        // radio before the frequency FreeDV last asked for was set: that would
        // put FreeDV back where it was for a moment (and anything done in that
        // moment, e.g. switching to analog, would go by the old frequency).
        auto rigController = snapshotRigFrequencyController();
        bool staleFrequency = rigController != nullptr &&
            rigController->isFrequencyChangePending(freq);
        if (!suppressFreqModeUpdates_ && !staleFrequency && (
            !wxGetApp().appConfiguration.reportingConfiguration.reportingEnabled ||
            !wxGetApp().appConfiguration.reportingConfiguration.manualFrequencyReporting))
        {
            // (Dial or centre, as the box shows it.)
            wxString freqString = wxGetApp().dialToDisplayedFrequency(newFreq);
            
            // Set internal reporting frequency to ensure we don't immediately request
            // a frequency change from the radio (i.e. if rapidly changing frequency
            // on the radio side). Note that this also causes reporting to not fire 
            // by m_cboReportFrequency's change handler, so we should fire off reporting
            // here.
            auto oldFreq = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency.get();
            wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency = newFreq;
            // (The radio tuned elsewhere, e.g. by its own dial: as when a
            // frequency's typed in, see OnChangeReportFrequency().)
            wxGetApp().forgetFollowedSidebandUnlessAt(newFreq);
            if (oldFreq != newFreq)
            {
                for (auto& ptr : wxGetApp().m_reporters)
                {
                    ptr->freqChange(wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency);
                }
            }
            
            setReportFrequencyBoxText_(freqString);
        }
        // (The tooltip names the radio's mode too, so it follows a mode
        // change even when the frequency box doesn't change.)
        updateFreqBoxTooltip_();
        m_txtModeStatus->Refresh();

        // Auto-save outgoing band levels, then load the new band's levels
        auto newBandEnum = FreeDVReporterDialog::getFilterForFrequency_(newFreq);
        if (!staleFrequency && newBandEnum != BAND_OTHER && newBandEnum != lastBand_)
        {
            autoSaveCurrentBandLevels_();
            lastBand_ = newBandEnum;
            loadTxAttenForBand_(newBandEnum);
            loadTuneAttenForBand_(newBandEnum);
            applyTxLevel(); // apply both loaded values in one call
        }
    });
}

void MainFrame::onRadioConnected_(IRigController*)
{
    // If the user doesn't want frequencies saved and restored, the radio
    // keeps its current frequency (and FreeDV picks it up from the radio).
    bool saveRestoreFrequency = wxGetApp().appConfiguration.rigControlConfiguration.hamlibSaveRestoreFrequency;
    auto rigController = snapshotRigFrequencyController();
    if (rigController && 
        (wxGetApp().appConfiguration.rigControlConfiguration.hamlibEnableFreqModeChanges || wxGetApp().appConfiguration.rigControlConfiguration.hamlibEnableFreqChangesOnly) &&
        (!saveRestoreFrequency || wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency > 0))
    {
        if (saveRestoreFrequency)
        {
            // Suppress the frequency update message that will occur immediately after
            // connect; this will prevent overwriting of whatever's in the text box.
            firstFreqUpdateOnConnect_ = true;

            // Set frequency/mode to the one pre-selected by the user before start.
            rigController->setFrequency(wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency);
        }
        
        if (wxGetApp().appConfiguration.rigControlConfiguration.hamlibEnableFreqModeChanges)
        {
            rigController->setMode(getCurrentMode_());
        }
    }
}

void MainFrame::onRadioDisconnected_(IRigController*)
{
    CallAfter([&]() {
        m_txtModeStatus->SetLabel(_("unk"));
        m_txtModeStatus->Enable(false);
        updateFreqBoxTooltip_();

        // Nothing's known about the sideband without the radio.
        reportSideband_(IReporter::Sideband::UNKNOWN);
    });
}

//-------------------------------------------------------------------------
// reportSideband_(): tells the reporters which sideband the radio is on
// (UNKNOWN if not known), if that's changed. On the UI thread, as
// m_reporters is changed there.
//-------------------------------------------------------------------------
void MainFrame::reportSideband_(IReporter::Sideband sideband)
{
    if (sideband == reportedSideband_)
    {
        return;
    }

    reportedSideband_ = sideband;
    for (auto& ptr : wxGetApp().m_reporters)
    {
        ptr->sidebandChange(sideband);
    }
}

//-------------------------------------------------------------------------
// onRigPttChange_(): called (from the rig control thread) once the radio
// has acknowledged a PTT change.
//-------------------------------------------------------------------------
void MainFrame::onRigPttChange_(bool pttState)
{
    if (pttState)
    {
        return;
    }
    
    // The radio is back in RX. If we're still waiting for that after TX,
    // resume RX once audio captured while it was transmitting has made it
    // through the input device.
    auto now = std::chrono::steady_clock::now();
    auto nowInNanoseconds = std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
    if (g_rxMutedUntilNs.load(std::memory_order_acquire) > nowInNanoseconds)
    {
        auto resumeAt = now + std::chrono::microseconds(g_rxInputLatencyUs.load(std::memory_order_acquire));
        g_rxMutedUntilNs.store(
            std::chrono::duration_cast<std::chrono::nanoseconds>(resumeAt.time_since_epoch()).count(),
            std::memory_order_release);
        log_info("Radio confirmed PTT off, resuming RX in %d us", (int)g_rxInputLatencyUs.load(std::memory_order_acquire));
    }
}

// Attempt to talk to rig using Hamlib

bool MainFrame::OpenHamlibRig() {
    if (wxGetApp().appConfiguration.rigControlConfiguration.hamlibUseForPTT != true)
       return false;
    
    int rig = wxGetApp().m_intHamlibRig;    
    if (rig == -1)
    {
        CallAfter([&]() {
            wxMessageBox(_("The radio's model is empty. This is likely due to changes in Hamlib between FreeDV releases. Please click Stop Modem, double-check your CAT settings and push Start Modem again."), _("Error"), wxOK | wxICON_ERROR, this);
        });
        return false;
    }
    
    wxString port = wxGetApp().appConfiguration.rigControlConfiguration.hamlibSerialPort;
    wxString pttPort = wxGetApp().appConfiguration.rigControlConfiguration.hamlibPttSerialPort;
    wxString handshake = wxGetApp().appConfiguration.rigControlConfiguration.hamlibSerialHandshake;
    auto pttType = (HamlibRigController::PttType)wxGetApp().appConfiguration.rigControlConfiguration.hamlibPTTType.get();
    
    int serial_rate = wxGetApp().appConfiguration.rigControlConfiguration.hamlibSerialRate;
    if (wxGetApp().CanAccessSerialPort((const char*)port.ToUTF8()) && (
        pttType == HamlibRigController::PTT_VIA_CAT || pttType == HamlibRigController::PTT_VIA_NONE || wxGetApp().CanAccessSerialPort((const char*)pttPort.ToUTF8())))
    {
        auto tmp = std::make_shared<HamlibRigController>(
            rig, (const char*)port.mb_str(wxConvUTF8), serial_rate, wxGetApp().appConfiguration.rigControlConfiguration.hamlibIcomCIVAddress,
            pttType, pttType == HamlibRigController::PTT_VIA_CAT || pttType == HamlibRigController::PTT_VIA_NONE ? (const char*)port.mb_str(wxConvUTF8) : (const char*)pttPort.mb_str(wxConvUTF8),
            (wxGetApp().appConfiguration.rigControlConfiguration.hamlibEnableFreqModeChanges || wxGetApp().appConfiguration.rigControlConfiguration.hamlibEnableFreqChangesOnly) &&
                wxGetApp().appConfiguration.rigControlConfiguration.hamlibSaveRestoreFrequency,
            wxGetApp().appConfiguration.rigControlConfiguration.hamlibEnableFreqChangesOnly,
            wxGetApp().appConfiguration.rigControlConfiguration.hamlibForceRTSOn,
            wxGetApp().appConfiguration.rigControlConfiguration.hamlibForceDTROn,
            std::string((const char*)handshake.mb_str(wxConvUTF8)));

        // Hamlib also controls PTT.
        firstFreqUpdateOnConnect_ = false;
        
        // (Each through rigCallbackGate_, as the controller can outlive us.)
        auto gate = rigCallbackGate_;
        tmp->onRigError += [this, gate](IRigController*, std::string const& err)
        {
            gate->run([&]() {
                CallAfter([&, err]() {
                    // TRANSLATORS: %s is the error message returned by Hamlib.
                    wxString fullErr = wxString::Format(_("Couldn't connect to Radio with hamlib: %s"), wxString::FromUTF8(err.c_str()));
                    wxMessageBox(fullErr, _("Error"), wxOK | wxICON_ERROR, this);
                });
            });
        };

        tmp->onRigConnected += [this, gate](IRigController* ptr) {
            gate->run([&]() { onRadioConnected_(ptr); });
        };

        tmp->onRigDisconnected += [this, gate](IRigController* ptr) {
            gate->run([&]() { onRadioDisconnected_(ptr); });
        };

        tmp->onFreqModeChange += [this, gate](IRigFrequencyController* ptr, uint64_t freq, IRigFrequencyController::Mode mode) {
            gate->run([&]() { onFrequencyModeChange_(ptr, freq, mode); });
        };
        
        tmp->onPttChange += [this, gate](IRigPttController*, bool state) {
            gate->run([&]() { onRigPttChange_(state); });
        };
        // Publish once the handlers are wired but before connecting: this
        // runs on either the UI thread (Settings) or the "TurningOn" worker,
        // and onRadioConnected_() (on the rig's thread, possibly right after
        // connect()) looks the controller up.
        publishRigFrequencyController(tmp);
        publishRigPttController(tmp);
        tmp->connect();
        return true;
    }
    else
    {
        return false;
    }
}

#if defined(WIN32)
// TBD -- a lot of this can be combined with the Hamlib logic above.
void MainFrame::OpenOmniRig() 
{
    auto tmp = std::make_shared<OmniRigController>(
        wxGetApp().appConfiguration.rigControlConfiguration.omniRigRigId,
        (wxGetApp().appConfiguration.rigControlConfiguration.hamlibEnableFreqModeChanges || wxGetApp().appConfiguration.rigControlConfiguration.hamlibEnableFreqChangesOnly) &&
            wxGetApp().appConfiguration.rigControlConfiguration.hamlibSaveRestoreFrequency,
        wxGetApp().appConfiguration.rigControlConfiguration.hamlibEnableFreqChangesOnly);

    // OmniRig also controls PTT. Wire handlers on the local object first,
    // then publish under the handle lock; this runs on either the UI
    // thread (Settings) or the "TurningOn" worker.
    // (Each through rigCallbackGate_, as the controller can outlive us.)
    auto gate = rigCallbackGate_;
    tmp->onRigError += [this, gate](IRigController*, std::string err)
    {
        gate->run([&]() {
            CallAfter([&, err]() {
                // TRANSLATORS: %s is the error message returned by OmniRig.
                wxString fullErr = wxString::Format(_("Couldn't connect to Radio with OmniRig: %s"), wxString::FromUTF8(err.c_str()));
                wxMessageBox(fullErr, _("Error"), wxOK | wxICON_ERROR, this);
            });
        });
    };

    tmp->onRigConnected += [this, gate](IRigController* ptr) {
        gate->run([&]() { onRadioConnected_(ptr); });
    };

    tmp->onRigDisconnected += [this, gate](IRigController* ptr) {
        gate->run([&]() { onRadioDisconnected_(ptr); });
    };

    tmp->onFreqModeChange += [this, gate](IRigFrequencyController* ptr, uint64_t freq, IRigFrequencyController::Mode mode) {
        gate->run([&]() { onFrequencyModeChange_(ptr, freq, mode); });
    };

    if (!snapshotRigPttController())
    {
        tmp->onPttChange += [this, gate](IRigPttController*, bool state) {
            gate->run([&]() { onRigPttChange_(state); });
        };
        publishRigPttController(tmp);
    }

    // Before connecting, as onRadioConnected_() looks the controller up.
    publishRigFrequencyController(tmp);
    tmp->connect();
}
#endif // defined(WIN32)

//-------------------------------------------------------------------------
// OnTop()
//-------------------------------------------------------------------------
void MainFrame::OnTop(wxCommandEvent& event)
{
    auto style = GetWindowStyle();

    // Clear wxSTAY_ON_TOP first if it's already set.
    style &= ~wxSTAY_ON_TOP;
    
    // (Re)set wxSTAY_ON_TOP depending on whether the menu option is checked.
    if (event.IsChecked())
    {
        style |= wxSTAY_ON_TOP;
    }

    SetWindowStyle(style);
}

//-------------------------------------------------------------------------
// OnDeleteConfig()
//-------------------------------------------------------------------------
void MainFrame::OnDeleteConfig(wxCommandEvent&)
{
    wxMessageDialog messageDialog(
        this, _("Would you like to restore configuration to defaults?"), _("Restore Defaults"),
        wxYES_NO | wxICON_QUESTION | wxCENTRE);

    auto answer = ShowMessageDialog(messageDialog);
    if (answer == wxID_YES)
    {
        if(pConfig->DeleteAll())
        {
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

            wxMessageBox(_("Config file/registry key successfully deleted."), _("Restore Defaults"), wxOK | wxICON_INFORMATION, this);
        }
        else
        {
            wxMessageBox(_("Deleting config file/registry key failed."), _("Restore Defaults"), wxOK | wxICON_ERROR, this);
        }
    }
}

//-------------------------------------------------------------------------
// OnDeleteConfigUI()
//-------------------------------------------------------------------------
void MainFrame::OnDeleteConfigUI( wxUpdateUIEvent& event )
{
    // (m_RxRunning is briefly clear while settings are applied, as the audio restarts.)
    event.Enable(!m_RxRunning.load(std::memory_order_acquire) && !applyingSettings_);
}

//-------------------------------------------------------------------------
// bandNameForFilter() - maps FilterFrequency enum to config key string
//-------------------------------------------------------------------------
static wxString bandNameForFilter(FilterFrequency band)
{
    switch (band)
    {
        case BAND_160M:    return "160m";
        case BAND_80M:     return "80m";
        case BAND_60M:     return "60m";
        case BAND_40M:     return "40m";
        case BAND_30M:     return "30m";
        case BAND_20M:     return "20m";
        case BAND_17M:     return "17m";
        case BAND_15M:     return "15m";
        case BAND_12M:     return "12m";
        case BAND_10M:     return "10m";
        case BAND_VHF_UHF: return "vhfuhf";
        default:           return "";
    }
}

// autoSaveCurrentBandLevels_() - if the current band has saved per-band
// values, update them with the current live levels.
//-------------------------------------------------------------------------
void MainFrame::autoSaveCurrentBandLevels_(bool writeConfig)
{
    // Use lastBand_ (not the current reporting frequency) so that on a band
    // change we save the *outgoing* band's levels before loading the new one.
    wxString bandName = bandNameForFilter(lastBand_);
    if (bandName.IsEmpty())
        return;
    bool changed = false;
    txAttenByBandConfig_().update([&](auto& txAtten) {
        if (txAtten.find(bandName) != txAtten.end())
        {
            txAtten.insert_or_assign(bandName, g_txLevel);
            changed = true;
        }
    });
    wxGetApp().appConfiguration.tuneAttenByBand.update([&](auto& tuneAtten) {
        if (tuneAtten.find(bandName) != tuneAtten.end())
        {
            tuneAtten.insert_or_assign(bandName, g_tuneLevel);
            changed = true;
        }
    });
    if (changed && writeConfig)
        wxGetApp().appConfiguration.save(pConfig);
}

// txLevelConfig_(), txAttenByBandConfig_() - where the TX level and the TX
// attenuation by band are kept for the RADE version in use
//-------------------------------------------------------------------------
ConfigurationDataElement<int>& MainFrame::txLevelConfig_()
{
    auto& config = wxGetApp().appConfiguration;
    return freedvInterface.getRadeVersion() == FreeDVInterface::RadeVersion::V1 ? config.transmitLevelV1 : config.transmitLevel;
}

ConfigurationDataElement<std::map<wxString, int>>& MainFrame::txAttenByBandConfig_()
{
    auto& config = wxGetApp().appConfiguration;
    return freedvInterface.getRadeVersion() == FreeDVInterface::RadeVersion::V1 ? config.txAttenByBandV1 : config.txAttenByBand;
}

// savedTxLevel_() - the TX level for the RADE version in use. V1 starts out
// at V2's until it's been set.
//-------------------------------------------------------------------------
int MainFrame::savedTxLevel_()
{
    int level = txLevelConfig_();
    return level > TX_ATTENUATION_MAX ? (int)wxGetApp().appConfiguration.transmitLevel : level;
}

// loadTxAttenForBand_() - load saved TX attenuation for the given band
//-------------------------------------------------------------------------
void MainFrame::loadTxAttenForBand_(FilterFrequency band)
{
    wxString bandName = bandNameForFilter(band);
    auto atten = txAttenByBandConfig_().get();
    auto it = atten.find(bandName);
    g_txLevel = (it != atten.end()) ? it->second : savedTxLevel_();
    txLoadedLevel_ = g_txLevel; // snapshot for Restore
    // Caller is responsible for calling applyTxLevel() after all band values are loaded.
}

// loadTuneAttenForBand_() - load saved tune attenuation for the given band
//-------------------------------------------------------------------------
void MainFrame::loadTuneAttenForBand_(FilterFrequency band)
{
    wxString bandName = bandNameForFilter(band);
    auto atten = wxGetApp().appConfiguration.tuneAttenByBand.get();
    auto it = atten.find(bandName);
    g_tuneLevel = (it != atten.end()) ? it->second : (int)wxGetApp().appConfiguration.tuneLevel;
    tuneLoadedLevel_ = g_tuneLevel; // snapshot for Restore
    // Caller is responsible for calling applyTxLevel() after all band values are loaded.
}

// applyTxLevel() - shared helper to apply g_txLevel and update the UI
//-------------------------------------------------------------------------
void MainFrame::applyTxLevel()
{
    bool isTuning = m_btnTogTune->GetValue();
    wxString fmtString;

    if (g_txLevel < TX_ATTENUATION_MIN) g_txLevel = TX_ATTENUATION_MIN;
    if (g_txLevel > TX_ATTENUATION_MAX) g_txLevel = TX_ATTENUATION_MAX;
    g_txLevelScale.store(exp(g_txLevel / 10.0 / 20.0 * log(10.0)), std::memory_order_release);

    if (g_tuneLevel < TX_ATTENUATION_MIN) g_tuneLevel = TX_ATTENUATION_MIN;
    if (g_tuneLevel > TX_ATTENUATION_MAX) g_tuneLevel = TX_ATTENUATION_MAX;
    g_tuneLevelScale.store(exp(g_tuneLevel / 10.0 / 20.0 * log(10.0)), std::memory_order_release);

    if (isTuning)
        fmtString = wxString::Format(MIC_SPKR_LEVEL_FORMAT_STR, wxNumberFormatter::ToString((double)g_tuneLevel/10.0, 1), DECIBEL_STR);
    else
        fmtString = wxString::Format(MIC_SPKR_LEVEL_FORMAT_STR, wxNumberFormatter::ToString((double)g_txLevel/10.0, 1), DECIBEL_STR);

    m_txtTxLevelNum->SetLabel(fmtString);

    // Only update the global defaults when the current band has no per-band
    // override, so that per-band values don't contaminate the global default.
    // Use the current reporting frequency directly rather than lastBand_ to
    // avoid stale state before the first band-change event fires.
    wxString bandName = bandNameForFilter(FreeDVReporterDialog::getFilterForFrequency_(
        wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency));
    if (isTuning)
    {
        auto tuneMap = wxGetApp().appConfiguration.tuneAttenByBand.get();
        if (bandName.IsEmpty() || tuneMap.find(bandName) == tuneMap.end())
            wxGetApp().appConfiguration.tuneLevel = g_tuneLevel;
    }
    else
    {
        auto txMap = txAttenByBandConfig_().get();
        if (bandName.IsEmpty() || txMap.find(bandName) == txMap.end())
            txLevelConfig_() = g_txLevel;
    }
}

void MainFrame::OnTxLevelDecrBig( wxCommandEvent& ) { if (m_btnTogTune->GetValue()) g_tuneLevel -= TX_ATTENUATION_LARGE_STEP; else g_txLevel -= TX_ATTENUATION_LARGE_STEP; applyTxLevel(); }
void MainFrame::OnTxLevelDecr( wxCommandEvent& )    { if (m_btnTogTune->GetValue()) g_tuneLevel -= TX_ATTENUATION_SMALL_STEP;  else g_txLevel -= TX_ATTENUATION_SMALL_STEP;  applyTxLevel(); }
void MainFrame::OnTxLevelIncr( wxCommandEvent& )    { if (m_btnTogTune->GetValue()) g_tuneLevel += TX_ATTENUATION_SMALL_STEP;  else g_txLevel += TX_ATTENUATION_SMALL_STEP;  applyTxLevel(); }
void MainFrame::OnTxLevelIncrBig( wxCommandEvent& ) { if (m_btnTogTune->GetValue()) g_tuneLevel += TX_ATTENUATION_LARGE_STEP; else g_txLevel += TX_ATTENUATION_LARGE_STEP; applyTxLevel(); }

void MainFrame::OnTxLevelMouseWheel( wxMouseEvent& event )
{
    int delta = (event.GetWheelRotation() > 0) ? TX_ATTENUATION_SMALL_STEP : -TX_ATTENUATION_SMALL_STEP;
    if (m_btnTogTune->GetValue()) g_tuneLevel += delta; else g_txLevel += delta;
    applyTxLevel();
}

void MainFrame::OnTxLevelContextMenu( wxContextMenuEvent& )
{
    uint64_t freq = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency;
    FilterFrequency bandEnum = FreeDVReporterDialog::getFilterForFrequency_(freq);
    wxString bandName = bandNameForFilter(bandEnum); // string used for display labels and map keys

    if (bandName.IsEmpty())
        return;

    auto attenMap = txAttenByBandConfig_().get();
    bool hasSaved = (attenMap.find(bandName) != attenMap.end());

    wxMenu menu;
    wxString toggleLabel = hasSaved
        ? wxString::Format(_("Disable auto-save of TX atten for %s"), bandName)
        : wxString::Format(_("Enable auto-save of TX atten for %s"),  bandName);
    auto toggleItem  = menu.Append(wxID_ANY, toggleLabel);
    auto restoreItem = menu.Append(wxID_ANY, wxString::Format(_("Restore TX atten level for %s"), bandName));
    restoreItem->Enable(hasSaved);

    // Toggle: Enable saves the current level and opts the band into auto-save;
    // Disable removes the entry so the band reverts to the global default.
    menu.Bind(wxEVT_MENU, [this, bandName, hasSaved](wxCommandEvent&) {
        if (hasSaved)
        {
            txAttenByBandConfig_().update([&](auto& atten) {
                atten.erase(bandName);
            });
        }
        else
        {
            txLoadedLevel_ = g_txLevel; // record restore point at Enable time
            txAttenByBandConfig_().update([&](auto& atten) {
                atten.insert_or_assign(bandName, g_txLevel);
            });
        }
        wxGetApp().appConfiguration.save(pConfig);
    }, toggleItem->GetId());
    // Restore reverts to txLoadedLevel_: the value active when this band was
    // entered or when Enable was last clicked, whichever is more recent.
    // Using a snapshot avoids the case where auto-save on band departure has
    // already overwritten the map entry with the adjusted value.
    menu.Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        g_txLevel = txLoadedLevel_;
        applyTxLevel();
    }, restoreItem->GetId());

    ShowPopupMenu(this, &menu);
}

void MainFrame::OnTuneAttenContextMenu( wxContextMenuEvent& )
{
    wxMenu menu;

    auto minItem = menu.Append(wxID_ANY, _("Set tune output to minimum (-30 dB)"));
    menu.Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        g_tuneLevel = TX_ATTENUATION_MIN;
        applyTxLevel();
    }, minItem->GetId());

    uint64_t freq = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency;
    FilterFrequency bandEnum = FreeDVReporterDialog::getFilterForFrequency_(freq);
    wxString bandName = bandNameForFilter(bandEnum);

    if (!bandName.IsEmpty())
    {
        menu.AppendSeparator();
        auto attenMap = wxGetApp().appConfiguration.tuneAttenByBand.get();
        bool hasSaved = (attenMap.find(bandName) != attenMap.end());

        wxString toggleLabel = hasSaved
            ? wxString::Format(_("Disable auto-save of tune atten for %s"), bandName)
            : wxString::Format(_("Enable auto-save of tune atten for %s"),  bandName);
        auto toggleItem  = menu.Append(wxID_ANY, toggleLabel);
        auto restoreItem = menu.Append(wxID_ANY, wxString::Format(_("Restore tune atten level for %s"), bandName));
        restoreItem->Enable(hasSaved);

        menu.Bind(wxEVT_MENU, [this, bandName, hasSaved](wxCommandEvent&) {
            if (hasSaved)
            {
                wxGetApp().appConfiguration.tuneAttenByBand.update([&](auto& atten) {
                    atten.erase(bandName);
                });
            }
            else
            {
                tuneLoadedLevel_ = g_tuneLevel;
                wxGetApp().appConfiguration.tuneAttenByBand.update([&](auto& atten) {
                    atten.insert_or_assign(bandName, g_tuneLevel);
                });
            }
            wxGetApp().appConfiguration.save(pConfig);
        }, toggleItem->GetId());
        menu.Bind(wxEVT_MENU, [this](wxCommandEvent&) {
            g_tuneLevel = tuneLoadedLevel_;
            applyTxLevel();
        }, restoreItem->GetId());
    }

    ShowPopupMenu(this, &menu);
}

//-------------------------------------------------------------------------
// OnChangeMicSpkrLevel()
//-------------------------------------------------------------------------
void MainFrame::OnChangeMicSpkrLevel( wxScrollEvent& )
{
    auto sliderLevel = (double)m_sliderMicSpkrLevel->GetValue() / 10.0;
    wxGetApp().appConfiguration.filterConfiguration.spkOutChannel.volInDB = sliderLevel;
    m_newSpkOutFilter.store(true, std::memory_order_release);
    
    wxString fmtString = wxString::Format(MIC_SPKR_LEVEL_FORMAT_STR, wxNumberFormatter::ToString((double)sliderLevel, 1), DECIBEL_STR);
    m_txtMicSpkrLevelNum->SetLabel(fmtString);
}

void MainFrame::syncSpeakerLevelWithConfiguration()
{
    double sliderVal = wxGetApp().appConfiguration.filterConfiguration.spkOutChannel.volInDB;

    if ((sliderVal * 10) != m_sliderMicSpkrLevel->GetValue())
    {
        m_sliderMicSpkrLevel->SetValue(sliderVal * 10);
        m_sliderMicSpkrLevel->Refresh();
        wxString fmt = wxString::Format(MIC_SPKR_LEVEL_FORMAT_STR, wxNumberFormatter::ToString(sliderVal, 1), DECIBEL_STR);
        m_txtMicSpkrLevelNum->SetLabel(fmt);
    }
}

void MainFrame::setsnrBeta(bool snrSlow)
{
    if(snrSlow)
    {
        m_snrBeta = 0.95; // make this closer to 1.0 to smooth SNR est further
    }
    else
    {
        m_snrBeta = 0.0; // no smoothing of SNR estimate from demodulator
    }
}

//-------------------------------------------------------------------------
// OnCheckSQClick()
//-------------------------------------------------------------------------
void MainFrame::OnCheckSNRClick(wxCommandEvent&)
{
    wxGetApp().appConfiguration.snrSlow = m_ckboxSNR->GetValue();
    setsnrBeta(wxGetApp().appConfiguration.snrSlow);
}

static bool PttKeyDown_ = false;
int MainApp::FilterEvent(wxEvent& event)
{
    if ((event.GetEventType() == wxEVT_KEY_DOWN) &&
        (((wxKeyEvent&)event).GetKeyCode() == wxGetApp().appConfiguration.pttKeyCode))
        {
            bool pttKeyChanging = !PttKeyDown_;
            PttKeyDown_ = true;

            // only use space to toggle PTT if we are running and no modal dialogs (like options) up
            bool mainWindowActive = frame->IsActive();
            bool reporterActiveButNotUpdatingTextMessage =
                frame->m_reporterDialog != nullptr && frame->m_reporterDialog->IsActive() &&
                !frame->m_reporterDialog->isTextMessageFieldInFocus();
            bool totWarningActive = frame->m_totWarningDialog_ != nullptr && frame->m_totWarningDialog_->IsActive();
            bool tuneActive = frame->m_btnTogTune->GetValue();

            // m_pttKeyRequireRelease_ blocks a key held through a forced TX stop
            // (e.g. TOT) from immediately restarting TX -- see main.h.
            if (frame->m_RxRunning.load(std::memory_order_acquire) && !tuneActive && !frame->m_pttKeyRequireRelease_ &&
                (mainWindowActive || totWarningActive || reporterActiveButNotUpdatingTextMessage) &&
                wxGetApp().appConfiguration.enableSpaceBarForPTT && frame->canTransmit()) {

                // space bar controls tx/rx if keyer not running
                if (frame->vk_state == VK_IDLE) {
                    if (wxGetApp().appConfiguration.pttMomentaryMode) {
                        // Momentary mode: start TX only on the initial key press (not repeated events).
                        if (!g_tx.load(std::memory_order_acquire)) {
                            frame->m_btnTogPTT->SetValue(true);
                            frame->m_btnTogPTT->SetBackgroundColour(*wxRED);
                            frame->togglePTT();
                        }
                    } else if (pttKeyChanging) {
                        // Latching mode: toggle TX state on each key press.
                        if (frame->m_btnTogPTT->GetValue())
                            frame->m_btnTogPTT->SetValue(false);
                        else
                            frame->m_btnTogPTT->SetValue(true);

                        frame->togglePTT();
                    }
                }
                else // space bar stops keyer
                    frame->VoiceKeyerProcessEvent(VK_SPACE_BAR);

                return Event_Processed; // absorb key so we don't toggle control with focus (e.g. Start)

            }
        }

    // In momentary mode, stop TX when the PTT key is released.
    if ((event.GetEventType() == wxEVT_KEY_UP) &&
        (((wxKeyEvent&)event).GetKeyCode() == wxGetApp().appConfiguration.pttKeyCode))
        {
            PttKeyDown_ = false;

            bool mainWindowActive = frame->IsActive();
            bool reporterActiveButNotUpdatingTextMessage =
                frame->m_reporterDialog != nullptr && frame->m_reporterDialog->IsActive() &&
                !frame->m_reporterDialog->isTextMessageFieldInFocus();
            bool totWarningActive = frame->m_totWarningDialog_ != nullptr && frame->m_totWarningDialog_->IsActive();
            if (frame->m_RxRunning.load(std::memory_order_acquire) && (mainWindowActive || totWarningActive || reporterActiveButNotUpdatingTextMessage) &&
                wxGetApp().appConfiguration.enableSpaceBarForPTT && frame->canTransmit() &&
                wxGetApp().appConfiguration.pttMomentaryMode) {

                if (frame->vk_state == VK_IDLE) {
                    if (g_tx.load(std::memory_order_acquire)) {
                        frame->m_btnTogPTT->SetValue(false);
                        frame->m_btnTogPTT->SetBackgroundColour(wxNullColour);
                        frame->togglePTT();
                    } else if (frame->m_btnTogPTT->GetValue()) {
                        // Key released before g_tx caught up -- likely still inside
                        // togglePTT()'s TX/RX delay loop for the start that's in
                        // progress. Calling togglePTT() here would no-op against its
                        // re-entrancy guard, so remember the release and let
                        // togglePTT() action it once the start finishes -- see
                        // m_momentaryKeyReleasedDuringChangeover_ in main.h.
                        log_info("PTT key released mid-changeover -- deferring momentary stop");
                        frame->m_momentaryKeyReleasedDuringChangeover_ = true;
                    }
                }
                return Event_Processed;
            }
        }

    return Event_Skip;
}

void MainFrame::OnSetMonitorTxAudio( wxCommandEvent& event )
{
    wxGetApp().appConfiguration.monitorTxAudio = event.IsChecked();
    g_monitorTxAudio.store(wxGetApp().appConfiguration.monitorTxAudio, std::memory_order_release);
    adjustMonitorPttVolMenuItem_->Enable(wxGetApp().appConfiguration.monitorTxAudio);
}

void MainFrame::OnSetMonitorTxAudioVol( wxCommandEvent& )
{
    auto popup = new MonitorVolumeAdjPopup(this, wxGetApp().appConfiguration.monitorTxAudioVol, g_monitorTxAudioVol);
    popup->Popup();
}

//-------------------------------------------------------------------------
// OnTogBtnPTTRightClick(): show right-click menu for PTT button
//-------------------------------------------------------------------------
void MainFrame::OnTogBtnPTTRightClick( wxContextMenuEvent& )
{
    ShowPopupMenu(m_btnTogPTT, pttPopupMenu_, LeftOffsetContextMenuPosition(m_btnTogPTT));
}

//-------------------------------------------------------------------------
// OnTogBtnPTTMouseDown()
// Set TX colour immediately on mouse press when going RX->TX, avoiding a GTK
// blue-flash during the TX delay before togglePTT() sets it on release.
// Only fires when the pipeline is genuinely in RX (g_tx false); during the
// TX->RX drain g_tx is still true, so clicks there are correctly ignored.
// NOTE for upstream: this is a simple cosmetic fix. A fuller alternative would
// be to start TX here on press and suppress the togglePTT() call on release.
//-------------------------------------------------------------------------
void MainFrame::OnTogBtnPTTMouseDown(wxMouseEvent& event)
{
    if (txChangeoverOccurring_) return;
    event.Skip();
}

//-------------------------------------------------------------------------
// OnTogBtnPTTMouseLeave()
// Reset premature TX colour if mouse leaves button before release and TX
// has not actually started, preventing a stuck-red button.
//-------------------------------------------------------------------------
void MainFrame::OnTogBtnPTTMouseLeave(wxMouseEvent& event)
{
    if (!m_btnTogPTT->GetValue() && !g_tx.load(std::memory_order_acquire))
    {
        m_btnTogPTT->SetBackgroundColour(wxNullColour);
#if !defined(__APPLE__)
        // macOS limitations prevent the foreground color of toggle buttons from being 
        // reliably set, so don't mess with it in the first place.
        m_btnTogPTT->SetForegroundColour(wxNullColour);
#endif // !defined(__APPLE__)
        m_btnTogPTT->Refresh();
    }
    event.Skip();
}

//-------------------------------------------------------------------------
// OnTogBtnPTT ()
//-------------------------------------------------------------------------
void MainFrame::OnTogBtnPTT (wxCommandEvent&)
{
    if (vk_state == VK_TX)
    {
        // Disable TX via VK code to prevent state inconsistencies.
        VoiceKeyerProcessEvent(VK_SPACE_BAR);
    }
    else 
    {
        togglePTT();
    }
}

void MainFrame::playTotBeep_()
{
    log_info("Playing TOT beep");

    if (g_totBeepActive.load(std::memory_order_acquire))
        return;

    g_totBeepActive.store(true, std::memory_order_release);
}

void MainFrame::stopTotBeep_()
{
    log_info("Stopping TOT beep");
    m_totLastBeepTime_ = {};
    if (!g_totBeepActive.load(std::memory_order_acquire))
        return;

    g_totBeepActive.store(false, std::memory_order_release);
}

//-------------------------------------------------------------------------
// OnTOTTimer()
// Time-Out Timer handler: fires when the configured TX time limit expires.
//-------------------------------------------------------------------------
void MainFrame::OnTOTTimer(wxTimerEvent&)
{
    if (!g_tx.load(std::memory_order_acquire))
        return;

    log_info("Time-Out Timer (TOT) expired — stopping transmit");

    if (m_totWarningTimer.IsRunning())
        m_totWarningTimer.Stop();

    if (m_totWarningDialog_)
    {
        auto dlg = m_totWarningDialog_;
        m_totWarningDialog_ = nullptr;
        dlg->Destroy();
    }
    m_totCurrentDurationMs = 0;
    stopTotBeep_();

    if (vk_state == VK_TX)
    {
        VoiceKeyerProcessEvent(VK_SPACE_BAR);
    }
    else
    {
        m_btnTogPTT->SetValue(false);
        endingTx.store(true, std::memory_order_release);
        togglePTT();

        // If the spacebar PTT key is still physically held down (e.g. something
        // resting on the keyboard), holding it through the timeout must not be
        // able to immediately re-key the rig -- that would defeat the whole
        // point of the TOT. wxEVT_KEY_UP/DOWN aren't reliable for detecting
        // "still held" here: on some platforms, a held key generates real
        // key-up/key-down event pairs at the OS repeat rate rather than a
        // single sustained key-down, so we poll the actual OS key state
        // instead and keep the spacebar disabled until it genuinely goes up.
        if (wxGetApp().appConfiguration.pttMomentaryMode &&
            PttKeyDown_)
        {
            log_info("TOT fired while PTT key still held -- blocking restart until key is released");
            m_pttKeyRequireRelease_ = true;
            m_pttKeyPollTimer.Start(30, wxTIMER_CONTINUOUS);
        }
    }
}

//-------------------------------------------------------------------------
// applyTotSettingsMidTx_()
// The TOT reads its settings when TX starts. Apply changes made in the
// Settings dialog during TX (OK or Apply) to the TOT already running.
//-------------------------------------------------------------------------
void MainFrame::applyTotSettingsMidTx_()
{
    // Not transmitting, or TX starting/ending: togglePTT() handles the TOT.
    if (!g_tx.load(std::memory_order_acquire) || txChangeoverOccurring_)
        return;

    auto& rigConfig = wxGetApp().appConfiguration.rigControlConfiguration;
    bool enabled = rigConfig.totTimerEnabled && rigConfig.totTimerSecs > 0;

    if (!enabled)
    {
        if (m_totCurrentDurationMs <= 0)
            return;

        log_info("Time-Out Timer (TOT) disabled during TX");
        if (m_totTimer.IsRunning())
            m_totTimer.Stop();
        if (m_totWarningTimer.IsRunning())
            m_totWarningTimer.Stop();
        if (m_totWarningDialog_)
        {
            auto dlg = m_totWarningDialog_;
            m_totWarningDialog_ = nullptr;
            dlg->Destroy();
        }
        m_totCurrentDurationMs = 0;
        stopTotBeep_();
        return;
    }

    int newMs = rigConfig.totTimerSecs * 1000;

    if (m_totCurrentDurationMs <= 0 || newMs != m_totCurrentDurationMs)
    {
        // Enabled, or length changed, during TX: start the new period from now.
        log_info("Time-Out Timer (TOT) %s during TX -- restarting (%d seconds)",
                 m_totCurrentDurationMs <= 0 ? "enabled" : "changed",
                 rigConfig.totTimerSecs.get());
        m_totTxStartTime = std::chrono::high_resolution_clock::now();
        m_totCurrentDurationMs = newMs;
        m_totTimer.Start(newMs, wxTIMER_ONE_SHOT);
        if (!m_totWarningTimer.IsRunning())
            m_totWarningTimer.Start(500, wxTIMER_CONTINUOUS);
        // OnTOTWarningTimer() closes or updates any warning already showing
        // and resets the beep.
    }
}

void MainFrame::OnPttKeyPollTimer(wxTimerEvent&)
{
    if (!PttKeyDown_)
    {
        log_info("PTT key released -- spacebar PTT re-armed");
        m_pttKeyRequireRelease_ = false;
        m_pttKeyPollTimer.Stop();
    }
}

void MainFrame::OnTOTWarningTimer(wxTimerEvent&)
{
    if (!g_tx.load(std::memory_order_acquire) || m_totCurrentDurationMs <= 0)
        return;

    auto now = std::chrono::high_resolution_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_totTxStartTime).count();
    int remaining = m_totCurrentDurationMs - (int)elapsed;

    if (remaining > 0 && remaining <= 15000)
    {
        // Beep once when the window pops up.
        bool firstBeep = (m_totLastBeepTime_ == decltype(m_totLastBeepTime_){});
        if (firstBeep) {
            playTotBeep_();
            m_totLastBeepTime_ = now;
        }

        if (!m_totWarningDialog_)
        {
            // The TOT can expire (or TX end) while a click on this dialog is
            // still in the queue: Destroy() only defers the delete, so the
            // click still reaches a live dialog whose member pointer has
            // already been cleared.
            m_totWarningDialog_ = new TotWarningDialog(
                this, remaining,
                [this]() {
                    if (!m_totWarningDialog_)
                    {
                        log_info("Time-Out Timer warning already closed; not resetting the timer");
                        return;
                    }
                    m_totWarningDialog_->Destroy();
                    m_totWarningDialog_ = nullptr;
                    
                    if (!g_tx.load(std::memory_order_acquire) || m_totCurrentDurationMs <= 0)
                        return;
                    if (!wxGetApp().appConfiguration.rigControlConfiguration.totTimerEnabled ||
                        wxGetApp().appConfiguration.rigControlConfiguration.totTimerSecs <= 0)
                        return;

                    m_totCurrentDurationMs = wxGetApp().appConfiguration.rigControlConfiguration.totTimerSecs * 1000;
                    m_totTxStartTime = std::chrono::high_resolution_clock::now();
                    m_totTimer.Start(m_totCurrentDurationMs, wxTIMER_ONE_SHOT);
                    m_totLastBeepTime_ = decltype(m_totLastBeepTime_){};
                    log_info("Time-Out Timer (TOT) extended — %d ms remaining", m_totCurrentDurationMs);
                }
            );
            m_totWarningDialog_->Show();
            m_totWarningDialog_->Iconize(false); // undo minimize if required
            m_totWarningDialog_->Raise(); // brings from background to foreground if required
        }
        else
        {
            m_totWarningDialog_->updateRemainingTime(remaining);
        }
    }
    else if (remaining > 15000 && m_totWarningDialog_)
    {
        auto dlg = m_totWarningDialog_;
        m_totWarningDialog_ = nullptr;
        dlg->Destroy();
        m_totLastBeepTime_ = decltype(m_totLastBeepTime_){};
    }
}

// Returns the notebook page index that should be restored once we're done showing
// "Frm Mic" (e.g. on RX, or after voice keyer recording finishes).
//
// GetSelection() isn't the right choice here since more than one tab group can be
// visible at the same time once tabs have been split (e.g. via a saved custom tab
// layout) - see https://forums.wxwidgets.org/viewtopic.php?t=14721. Instead, ask the
// specific tab group that "Frm Mic" lives in what's actually active there.
int MainFrame::captureCurrentMicGroupTab_()
{
    auto savedTab = m_auiNbookCtrl->GetSelection();

#if wxCHECK_VERSION(3,1,4)
    wxAuiTabCtrl* fromMicTabControl = nullptr;
    int fromMicTabIndex = 0;
    if (m_panelSpeechIn != nullptr &&
        m_auiNbookCtrl->FindTab(m_panelSpeechIn, &fromMicTabControl, &fromMicTabIndex))
    {
        int localActiveIdx = fromMicTabControl->GetActivePage();
        if (localActiveIdx >= 0 && localActiveIdx < (int)fromMicTabControl->GetPageCount())
        {
            wxWindow* activeWindow = fromMicTabControl->GetWindowFromIdx(localActiveIdx);
            savedTab = m_auiNbookCtrl->GetPageIndex(activeWindow);
        }
    }
#endif // wxCHECK_VERSION(3,1,4)

    return savedTab;
}

void MainFrame::togglePTT(void) {
    // Guard against re-entrant calls during the TX drain (Yield() processes events).
    // This is necessary because we are not disabling the button during the changeover,
    // as doing so causes the text on the button to be unreadable.
    if (txChangeoverOccurring_) 
    {
        return;
    }

    // Settings are being applied, which can mean the audio is being
    // restarted: there's nothing to transmit with until that's done. The
    // PTT button is disabled meanwhile; this covers the PTT key and a PTT
    // input port, which go straight here.
    if (applyingSettings_)
    {
        m_btnTogPTT->SetValue(g_tx.load(std::memory_order_acquire));
        return;
    }
    txChangeoverOccurring_ = true;

    // If we're playing a RX file, we want to stop it before TX.
    if (g_playFileFromRadio.load(std::memory_order_acquire))
    {
        StopPlaybackFileFromRadio();
    }

    std::chrono::high_resolution_clock highResClock;

    // Record direction now; button value may be toggled by a stray click during
    // the drain loops below, which would corrupt newTx at the end if not checked.
    const bool wasInTx = g_tx.load(std::memory_order_acquire);

    // Change tabbed page in centre panel depending on PTT state

    if (wasInTx)
    {
        // Amber during TX->RX drain: distinct from TX (red) and RX (default),
        // black text readable throughout. Foreground is pinned explicitly
        // (not just left to the GTK theme) since some themes/window states
        // - e.g. backdrop while the TOT warning dialog has focus - would
        // otherwise dim or recolour the default text away from black.
        m_btnTogPTT->SetBackgroundColour(wxColour(255, 165, 0));
#if !defined(__APPLE__)
        // macOS limitations prevent the foreground color of toggle buttons from being 
        // reliably set, so don't mess with it in the first place.
        m_btnTogPTT->SetForegroundColour(*wxBLACK);
#endif // !defined(__APPLE__)
        m_btnTogPTT->SetLabel(_("TX Ending"));
        m_btnTogPTT->Refresh();

        // Stop Time-Out Timer on TX->RX transition (user stopped, VK finished, or TOT fired).
        if (m_totTimer.IsRunning())
            m_totTimer.Stop();
        if (m_totWarningTimer.IsRunning())
            m_totWarningTimer.Stop();
        if (m_totWarningDialog_)
        {
            auto dlg = m_totWarningDialog_;
            m_totWarningDialog_ = nullptr;
            dlg->Destroy();
        }
        m_totCurrentDurationMs = 0;
        stopTotBeep_();

        // If PTT input is enabled, suspend further changes until after EOO is sent.
        auto pttInPortSuspend = snapshotPTTInSerialPort();
        if (pttInPortSuspend)
        {
            pttInPortSuspend->suspendChanges(true);
        }
        
        // Sleep for long enough that we get the remaining [blocksize] ms of audio.
        int msSleep = (1000 * freedvInterface.getTxNumSpeechSamples()) / freedvInterface.getTxSpeechSampleRate();
        log_debug("Sleeping for %d ms prior to ending TX", msSleep);

        auto before = highResClock.now();

        while(true)
        {
            auto diff = highResClock.now() - before;
            if (diff >= std::chrono::milliseconds(msSleep))
            {
                break;
            }

            wxThread::Sleep(1);
            wxGetApp().Yield(true);
        }
        
        // Amount of audio (in ms) currently queued in the given FIFO. Used to size
        // the timeouts below so that they can't expire while audio we still need
        // to send (in particular the EOO) is waiting to go out.
        auto fifoDurationMs = [](GenericFIFO<short>* fifo, int sampleRate) {
            if (fifo == nullptr || sampleRate <= 0)
            {
                return 0;
            }
            return (int)((int64_t)fifo->numUsed() * 1000 / sampleRate);
        };
        auto& audioConfig = wxGetApp().appConfiguration.audioConfiguration;

        // Trigger end of TX processing. This causes us to wait for the remaining samples
        // to flow through the system before toggling PTT. Any mic audio still waiting
        // in infifo2 gets encoded (gated on space in outfifo1) before the EOO, so the
        // timeout covers that in addition to a fixed backup amount -- but no more of it
        // than the TX thread sends once TX is ending (MAX_TX_TAIL_MS; it drops the rest).
        //
        // g_eoo_enqueued may still be set from the end of the previous over, so clear
        // it first to avoid treating the stale value as this over's EOO.
        int eooTimeoutMs = 2000 +
            std::min(fifoDurationMs(g_rxUserdata->infifo2, audioConfig.soundCard2In.sampleRate), MAX_TX_TAIL_MS) +
            fifoDurationMs(g_rxUserdata->outfifo1, audioConfig.soundCard1Out.sampleRate);
        log_info("Waiting for EOO to be queued (timeout = %d ms)", eooTimeoutMs);
        g_eoo_enqueued.store(false, std::memory_order_release);
        endingTx.store(true, std::memory_order_release);

        auto beginTime = std::chrono::high_resolution_clock::now();
        while(true)
        {
            if (g_eoo_enqueued.load(std::memory_order_acquire))
            {
                log_info("Detected that EOO has been enqueued");
                break;
            }

            wxThread::Sleep(1);
            wxGetApp().Yield(true);

            auto endTime = std::chrono::high_resolution_clock::now();
            if ((endTime - beginTime) >= std::chrono::milliseconds(eooTimeoutMs))
            {
                log_warn("Timed out waiting for EOO to be enqueued");
                break;
            }
        }

        // outfifo1 is kept close to full during TX and is sized to fit several EOO
        // blocks, so it can hold around a second of audio once the EOO is queued.
        // Wait for at least as long as it takes to play out everything in it rather
        // than a fixed amount, otherwise we could drop PTT partway through the EOO.
        int sample = g_outfifo1_empty.load(std::memory_order_relaxed);
        int drainTimeoutMs = std::max(
            1000,
            fifoDurationMs(g_rxUserdata->outfifo1, audioConfig.soundCard1Out.sampleRate) + 500);
        before = highResClock.now();
        while(true)
        {
            auto diff = highResClock.now() - before;
            auto tmp = g_outfifo1_empty.load(std::memory_order_relaxed);
            if (diff >= std::chrono::milliseconds(drainTimeoutMs) || (tmp != sample))
            {
                log_info("All TX finished (diff = %d ms, fifo_empty = %d, sample = %d), going out of PTT", (int)std::chrono::duration_cast<std::chrono::milliseconds>(diff).count(), tmp, sample);
                break;
            }

            wxThread::Sleep(1);

            // Yield() used to avoid lack of UI responsiveness during delay.
            wxGetApp().Yield(true);
        }
        
        // Wait for a minimum amount of time before stopping TX to ensure that
        // remaining audio gets piped to the radio from the operating system.
        int latency = (int)GetPlausibleLatencyUs_(snapshotSoundDevice(txOutSoundDevice), "TX output");

        log_info(
            "Pausing for a minimum of %d us before TX->RX to allow remaining audio to go out", 
            latency);
        before = highResClock.now();
        while(true)
        {
            auto diff = highResClock.now() - before;
            if (diff >= std::chrono::microseconds(latency))
            {
                break;
            }

            wxThread::Sleep(1);

            // Yield() used to avoid lack of UI responsiveness during delay.
            wxGetApp().Yield(true);
        }
                
        // Wait an additional configured timeframe before actually clearing PTT (below)
        if (wxGetApp().appConfiguration.txRxDelayMilliseconds > 0)
        {
            // Delay outbound TX audio if going into TX.
            // Yield() used to avoid lack of UI responsiveness during delay.
            before = highResClock.now();
            while(true)
            {
                auto diff = highResClock.now() - before;
                if (diff >= std::chrono::milliseconds(wxGetApp().appConfiguration.txRxDelayMilliseconds.get()))
                {
                    break;
                }

                wxThread::Sleep(1);
                wxGetApp().Yield(true);
            }
        }
        // The radio keeps transmitting until it has processed the PTT-off
        // request below, so keep RX muted until it confirms (see
        // onRigPttChange_()). If it never does, give up after a timeout.
        auto rigPtt = snapshotRigPttController();
        if (rigPtt != nullptr && rigPtt->isConnected())
        {
            g_rxInputLatencyUs.store(GetPlausibleLatencyUs_(snapshotSoundDevice(rxInSoundDevice), "RX input"), std::memory_order_release);
            g_rxMutedUntilNs.store(
                std::chrono::duration_cast<std::chrono::nanoseconds>(
                    (std::chrono::steady_clock::now() + RX_MUTE_MAX_WAIT_FOR_RADIO).time_since_epoch()).count(),
                std::memory_order_release);
        }
        
        g_tx.store(false, std::memory_order_release);
        endingTx.store(false, std::memory_order_release);
        
        auto pttInPortResume = snapshotPTTInSerialPort();
        if (pttInPortResume)
        {
            pttInPortResume->suspendChanges(false);
        }
        
        // tx-> rx transition, swap to the page we were on for last rx
        m_auiNbookCtrl->ChangeSelection(wxGetApp().appConfiguration.currentNotebookTab);
        for (size_t index = 0; index < m_auiNbookCtrl->GetPageCount(); index++)
        {
            auto page = m_auiNbookCtrl->GetPage(index);
            page->Refresh();
        }

        // enable sync text

        m_textSync->Enable();
        m_textCurrentDecodeMode->Enable();
        
        // Re-enable buttons.
        m_togBtnOnOff->Enable(true);
        m_togBtnAnalog->Enable(true);
        m_togBtnVoiceKeyer->Enable(true);
    }
    else
    {
        // Force PTT button colors ASAP to avoid latency after mouse up.
        m_btnTogPTT->SetBackgroundColour(*wxRED);
#if !defined(__APPLE__)
        // macOS limitations prevent the foreground color of toggle buttons from being 
        // reliably set, so don't mess with it in the first place.
        m_btnTogPTT->SetForegroundColour(*wxBLACK);
#endif // !defined(__APPLE__)
        wxGetApp().Yield(true);

        // If PTT input is enabled, suspend further changes until we actually start TX.
        auto pttInPort = snapshotPTTInSerialPort();
        if (pttInPort)
        {
            pttInPort->suspendChanges(true);
        }
        
        // rx-> tx transition, swap to Mic In page to monitor speech

        // Save currently visible plot so we can go back to it on RX.
        wxGetApp().appConfiguration.currentNotebookTab = captureCurrentMicGroupTab_();

        // Note: GetPageIndex sometimes returns the incorrect results, so iterating and finding
        // the current page ourselves is a better bet.
        size_t index = 0;
        for (; index < m_auiNbookCtrl->GetPageCount(); index++)
        {
            auto page = m_auiNbookCtrl->GetPage(index);
            if (page != nullptr && page == (wxWindow *)m_panelSpeechIn)
            {
                m_auiNbookCtrl->ChangeSelection(index);
                page->Refresh();
                break;
            }
        }

        // disable sync text

        m_textSync->Disable();
        m_textCurrentDecodeMode->Disable();

        // Disable On/Off button.
        m_togBtnOnOff->Enable(false);
    }

    // Use wasInTx to determine direction: don't let a stray click during the drain
    // flip newTx and leave the radio keyed with the pipeline in the wrong state.
    auto newTx = !wasInTx;
    auto rigPtt = snapshotRigPttController();
    if (rigPtt != nullptr && rigPtt->isConnected())
    {
        rigPtt->ptt(newTx);
    }

    // reset level gauge

    m_maxLevel = 0;
    m_maxLevelDbTx = -LEVEL_GAUGE_MIN_DB;
    m_gaugeLevel->Reset();
    m_gaugeLevel->SetZoneColours(newTx);
    
    // Report TX change to registered reporters (except FreeDV Reporter, if
    // it's been told this station only receives).
    for (auto& obj : wxGetApp().m_reporters)
    {
        if (reportsTransmitTo_(obj))
        {
            obj->transmit(freedvInterface.getCurrentTxModeStr(), newTx);
        }
    }
    
    // If we're recording, switch to/from modulator and radio.
    if (g_sfRecFile.load(std::memory_order_acquire) != nullptr)
    {
        if (!newTx)
        {
            g_recFileFromModulator = false;
            g_recFileFromRadio.store(true, std::memory_order_release);
        }
        else
        {
            g_recFileFromRadio.store(false, std::memory_order_release);
            g_recFileFromModulator = true;
        }
    }

    if (newTx)
    {
        endingTx.store(false, std::memory_order_release);
            
        if (wxGetApp().appConfiguration.txRxDelayMilliseconds > 0)
        {
            // Delay outbound TX audio if going into TX.
            // Note: Yield() used here to avoid lack of UI responsiveness during delay.
            auto before = highResClock.now();
            while(true)
            {
                auto diff = highResClock.now() - before;
                if (diff >= std::chrono::milliseconds(wxGetApp().appConfiguration.txRxDelayMilliseconds.get()))
                {
                    break;
                }

                wxThread::Sleep(1);
                wxGetApp().Yield(true);
            }
        }

        // g_tx governs when audio actually goes out during TX, so don't set to true until
        // after the delay occurs.
        g_tx.store(true, std::memory_order_release);

        // Start Time-Out Timer if enabled.
        if (wxGetApp().appConfiguration.rigControlConfiguration.totTimerEnabled &&
            wxGetApp().appConfiguration.rigControlConfiguration.totTimerSecs > 0)
        {
            int totMs = wxGetApp().appConfiguration.rigControlConfiguration.totTimerSecs * 1000;
            log_info("Starting Time-Out Timer (%d seconds)", wxGetApp().appConfiguration.rigControlConfiguration.totTimerSecs.get());
            m_totTimer.Start(totMs, wxTIMER_ONE_SHOT);

            m_totTxStartTime = std::chrono::high_resolution_clock::now();
            m_totCurrentDurationMs = totMs;
            m_totWarningTimer.Start(500, wxTIMER_CONTINUOUS);
        }

        auto pttInPort = snapshotPTTInSerialPort();
        if (pttInPort)
        {
            pttInPort->suspendChanges(false);
        }
    }
    
    // wxWidgets should already be doing the below logic,
    // but for some reason this intermittently doesn't happen
    // on Windows. Just to be sure, we force the correct state
    // here (similar to what's already done for ending TX while
    // using the voice keyer).
    m_btnTogPTT->SetValue(newTx);
    m_btnTogPTT->SetLabel(_("&XMIT"));
    m_btnTogPTT->SetBackgroundColour(m_btnTogPTT->GetValue() ? *wxRED : wxNullColour);
#if !defined(__APPLE__)
    // macOS limitations prevent the foreground color of toggle buttons from being 
    // reliably set, so don't mess with it in the first place.
    m_btnTogPTT->SetForegroundColour(m_btnTogPTT->GetValue() ? *wxBLACK : wxNullColour);
#endif // !defined(__APPLE__)
    
    // The Report Frequency drop-down should not be modifiable during TX.
    // Additionally, tuning during normal TX is verboten.
    m_cboReportFrequency->Enable(!newTx);
    m_btnTogTune->Enable(!newTx);

    CallAfter([&]() {
        txChangeoverOccurring_ = false;
    });

    if (newTx && m_momentaryKeyReleasedDuringChangeover_)
    {
        // The momentary PTT key was released while this start was still in
        // progress (see the wxEVT_KEY_UP handler in FilterEvent). Queued
        // after the CallAfter() above so it runs once txChangeoverOccurring_
        // has cleared, rather than no-opping against it.
        m_momentaryKeyReleasedDuringChangeover_ = false;
        log_info("Momentary PTT key was released while TX was starting -- stopping now");
        CallAfter([this]() {
            m_btnTogPTT->SetValue(false);
            m_btnTogPTT->SetBackgroundColour(wxNullColour);
            togglePTT();
        });
    }
}

void MainFrame::OnTogBtnTune(wxCommandEvent&)
{
    // Ensure background is correct for button.
    bool newTx = m_btnTogTune->GetValue();
    m_btnTogTune->SetBackgroundColour(newTx ? *wxRED : wxNullColour);

    // Update PTT state
    auto rigPtt = snapshotRigPttController();
    if (rigPtt != nullptr && rigPtt->isConnected()) 
    {
        rigPtt->ptt(newTx);
    }

    // Disable actual TX controls if needed
    m_togBtnVoiceKeyer->Enable(!newTx);
    m_btnTogPTT->Enable(!newTx);
    m_cboReportFrequency->Enable(!newTx);

    // Enable tuning carrier
    g_rxUserdata->tuneSineWaveSampleNumber.store(0, std::memory_order_release);
    g_rxUserdata->isTuning.store(newTx, std::memory_order_release);

    wxString fmtString;
    if (newTx)
    {
        fmtString = wxString::Format(MIC_SPKR_LEVEL_FORMAT_STR, wxNumberFormatter::ToString((double)g_tuneLevel/10.0, 1), DECIBEL_STR);
        m_txLevelBox->SetLabel(_("Tune &Attenuation"));
    }
    else
    {
        fmtString = wxString::Format(MIC_SPKR_LEVEL_FORMAT_STR, wxNumberFormatter::ToString((double)g_txLevel/10.0, 1), DECIBEL_STR);
        m_txLevelBox->SetLabel(_("TX &Attenuation"));
    }

    m_txtTxLevelNum->SetLabel(fmtString);

    // Make sure focus on Tune button is actually cleared once tune state is switched.
    // Seems to be a common problem on some Linux systems for some reason.
    m_auiNbookCtrl->SetFocus();
}

HamlibRigController::Mode MainFrame::getCurrentMode_()
{
    bool useAnalog = g_analog.load(std::memory_order_relaxed);
    uint64_t frequency = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency;
    // (On the sideband of a station FreeDV's gone to, while it's there.)
    return GetModeForSideband(
        frequency,
        wxGetApp().followedSidebandAt(frequency),
        wxGetApp().appConfiguration.rigControlConfiguration.hamlibUseAnalogModes,
        useAnalog,
        freedvInterface.getRadeVersion() == FreeDVInterface::RadeVersion::V1);
}

//-------------------------------------------------------------------------
// OnTogBtnAnalogClick()
//-------------------------------------------------------------------------
void MainFrame::OnTogBtnAnalogClick (wxCommandEvent& event)
{
    auto oldMode = getCurrentMode_();

    if (g_analog.load(std::memory_order_relaxed) == 0) {
        g_analog.store(1, std::memory_order_relaxed);
        m_panelSpectrum->setFreqScale(MODEM_STATS_NSPEC*((float)MAX_F_HZ/(FS/2)));
        m_panelWaterfall->setFs(FS);
        
        m_togBtnAnalog->SetLabel(_("Switch to Di&gital"));
    }
    else {
        g_analog.store(0, std::memory_order_relaxed);
        m_panelSpectrum->setFreqScale(MODEM_STATS_NSPEC*((float)MAX_F_HZ/(freedvInterface.getRxModemSampleRate()/2)));
        m_panelWaterfall->setFs(freedvInterface.getRxModemSampleRate());
        
        m_togBtnAnalog->SetLabel(_("Switch to A&nalog"));
    }

    // Report analog change to registered reporters
    for (auto& obj : wxGetApp().m_reporters)
    {
        if (obj != wxGetApp().m_sharedReporterObject || !m_reporterHidden->GetValue())
        {
            obj->inAnalogMode(g_analog.load(std::memory_order_relaxed));
        }
    }
    
    auto rigController = snapshotRigFrequencyController();
    if (rigController != nullptr && 
        wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency > 0 &&
        wxGetApp().appConfiguration.rigControlConfiguration.hamlibEnableFreqModeChanges)
    {
        // Request mode change on the radio side
        auto currentMode = getCurrentMode_();

        // The shift keeps the stretch of band the radio was hearing when the
        // switch changes sideband: USB (and DIGU) hear above the dial, LSB
        // (and DIGL) below.
        constexpr int LSB_USB_FREQ_SHIFT_HZ = 3000;
        bool wasLowerSideband = IsLowerSidebandMode(oldMode);
        bool isLowerSideband = IsLowerSidebandMode(currentMode);
        if (wasLowerSideband != isLowerSideband)
        {
            auto& reportingFrequency = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency;
            reportingFrequency = isLowerSideband
                ? reportingFrequency + LSB_USB_FREQ_SHIFT_HZ
                : reportingFrequency - LSB_USB_FREQ_SHIFT_HZ;
            rigController->setFrequency(reportingFrequency);

            if (!g_analog)
            {
                // FreeDV's listed again after being hidden in analog, so tell
                // the server where the radio actually is.
                for (auto& obj : wxGetApp().m_reporters)
                {
                    if (obj != wxGetApp().m_sharedReporterObject || !m_reporterHidden->GetValue())
                    {
                        obj->freqChange(reportingFrequency);
                    }
                }
            }
        }

        rigController->setMode(currentMode);
    }

    // Centre frequencies aren't shown in analog (the radio's SSB dial is), so
    // the box, the list and the plots' labels change over with it.
    if (wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsCentre)
    {
        updateReportingFreqList_();
        updatePlotFrequencyLabels_();
        if (m_reporterDialog != nullptr)
        {
            m_reporterDialog->refreshLayout();
        }
    }

    g_State.store(0, std::memory_order_release);
    g_prev_State.store(0, std::memory_order_release);;
    freedvInterface.getCurrentRxModemStats()->snr_est = 0;

    event.Skip();
}

void MainFrame::OnCallSignReset(wxCommandEvent&)
{
    m_pcallsign = m_callsign;
    memset(m_callsign, 0, MAX_CALLSIGN);
    wxString s;
    s.Printf("%s", m_callsign);
    m_txtCtrlCallSign->SetValue(s);
    
    m_lastReportedCallsignListView->DeleteAllItems();
    m_cboLastReportedCallsigns->SetText(wxT(""));
}

void MainFrame::OnLogQSO(wxCommandEvent&)
{
    wxString dxCall;
    wxString dxGrid;
    wxString dxFreq;
    wxString logTime;
    wxString snrString;
    wxDateTime logTimeObj = wxDateTime::Now();
    uint64_t dxFreqHz = 0;
    double snr = ILogger::UNKNOWN_SNR;
    
    auto selected = m_lastReportedCallsignListView->GetFirstSelected();
    if (wxGetApp().lastSelectedLoggingRow == MainApp::MAIN_WINDOW && selected != -1)
    {        
        // Get callsign and RX frequency
        dxCall = m_lastReportedCallsignListView->GetItemText(selected, 0);
        dxFreq = m_lastReportedCallsignListView->GetItemText(selected, 1);
        logTime = m_lastReportedCallsignListView->GetItemText(selected, 2);
        snrString = m_lastReportedCallsignListView->GetItemText(selected, 3);
        
        // (Shown by FreeDV itself, but checked all the same: a row with no
        // frequency, or one that isn't, is logged without one.)
        dxFreqHz = ReportingConfiguration::DisplayedFrequencyToHz(
            dxFreq, wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz);
        if (!wxNumberFormatter::FromString(snrString, &snr) || !std::isfinite(snr) || std::fabs(snr) > 1000)
        {
            snr = ILogger::UNKNOWN_SNR;
        }
        
        wxString::const_iterator end;
        logTimeObj.ParseDateTime(logTime, &end);

        if (wxGetApp().appConfiguration.reportingConfiguration.useUTCForReporting)
        {
            // String was stored in UTC; ParseDateTime assumes local — reinterpret as UTC.
            logTimeObj.MakeFromTimezone(wxDateTime::UTC);
        }
        
        // If connected to FreeDV Reporter, get DX grid
        if (m_reporterDialog != nullptr && dxFreq != "")
        {
            dxGrid = m_reporterDialog->getGridSquareForCallsign(dxCall);
        }
        
        log_info("Logging %s/%s at %" PRIu64 " Hz from main window drop-down list", (const char*)dxCall.ToUTF8(), (const char*)dxGrid.ToUTF8(), dxFreqHz);
    }
    else if (
        m_reporterDialog != nullptr && 
        wxGetApp().lastSelectedLoggingRow == MainApp::FREEDV_REPORTER &&
        m_reporterDialog->getSelectedCallsignInfo(dxCall, dxGrid, dxFreqHz))
    {
        log_info("Logging %s/%s at %" PRIu64 " Hz from FreeDV Reporter", (const char*)dxCall.ToUTF8(), (const char*)dxGrid.ToUTF8(), dxFreqHz);
    }
    else
    {
        // What's in the frequency box, if it's a frequency: one that isn't
        // (words, a negative, one too big) is logged as no frequency, rather
        // than one cast out of it.
        dxFreq = m_cboReportFrequency->GetValue();
        dxFreqHz = ReportingConfiguration::DisplayedFrequencyToHz(dxFreq, reportFrequencyBoxAsKhz_);

        // Logged as the dial, as the other two sources are: a centre
        // frequency in the box is turned back into it (see
        // OnChangeReportFrequency()).
        dxFreqHz = reportFrequencyBoxDisplay_.dialForShown(dxFreqHz);

        log_info("No rows selected, defaulting logging to %" PRIu64 " Hz", dxFreqHz);
    }

    // Show log contact dialog 
    auto logDialog = new LogEntryDialog(this);
    logDialog->ShowDialog(dxCall.ToUTF8(), dxGrid.ToUTF8(), logTimeObj, (int64_t)dxFreqHz, (int)snr);
    logDialog->Destroy();
}

// Deselects item on right-click
void MainFrame::OnRightClickCallsignList(wxMouseEvent&)
{
    auto index = m_lastReportedCallsignListView->GetFirstSelected();
    while (index != -1)
    {
        wxGetApp().lastSelectedLoggingRow = MainApp::UNSELECTED;
        m_lastReportedCallsignListView->Select(index, false);
        index = m_lastReportedCallsignListView->GetFirstSelected();
    }
    // Deselect only -- leave the displayed callsign text alone, consistent
    // with how the FreeDV Reporter list's right-click-to-deselect behaves.
    // See OnCloseCallsignList() for why this is deferred and followed by a
    // forced repaint.
    CallAfter([this]() {
        m_BtnCallSignReset->SetFocus();
        m_cboLastReportedCallsigns->Refresh();
        m_cboLastReportedCallsigns->Update();
    });
}

void MainFrame::OnOpenCallsignList( wxCommandEvent& event )
{
    wxGetApp().lastSelectedLoggingRow = MainApp::MAIN_WINDOW;
    event.Skip();
}

void MainFrame::OnCloseCallsignList( wxCommandEvent& event )
{
    auto index = m_lastReportedCallsignListView->GetFirstSelected();
    if (index == -1)
    {
        // Make sure we're not selected if no callsigns selected.
        wxGetApp().lastSelectedLoggingRow = MainApp::UNSELECTED;

        // Deferred via CallAfter so it runs once the popup's own dismissal
        // processing has fully finished.
        CallAfter([this]() {
            m_BtnCallSignReset->SetFocus();

            // The popup window overlaps the combo's own value area while
            // open; on dismiss GTK doesn't always damage/repaint that
            // region, so the combo can be left showing its stale
            // "focused/selected" look from before the popup covered it.
            // Force a fresh, synchronous repaint.
            m_cboLastReportedCallsigns->Refresh();
            m_cboLastReportedCallsigns->Update();
        });
    }
    event.Skip();
}

void MainFrame::resetStats_()
{
    if (m_RxRunning.load(std::memory_order_acquire))  {
        g_resyncs.store(0, std::memory_order_relaxed);
        int i;
        for(i=0; i<2*g_Nc; i++) {
            g_error_hist[i] = 0;
            g_error_histn[i] = 0;
        }
    }
}

void MainFrame::OnBerReset(wxCommandEvent&)
{
    resetStats_();
}

void MainFrame::OnChangeReportFrequencyVerify( wxCommandEvent& event )
{
    if (snapshotRigFrequencyController() != nullptr && suppressFreqModeUpdates_)
    {
        return;
    }
    
    OnChangeReportFrequency(event);
}

void MainFrame::OnChangeReportFrequency( wxCommandEvent& )
{    
    wxString freqStr = m_cboReportFrequency->GetValue();
    auto oldFreq = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency.get();

    // Read as the box's text was written: in those units, and with that
    // offset from the dial (centre or dial frequency). They aren't yet the
    // ones chosen in Settings if this runs as Settings closes, before the box
    // is rewritten in them: on Windows, the box loses the focus then if it
    // had it. Read in the new units, "14.2500" would be 14.25 kHz; read as a
    // centre frequency, a dial frequency would move the radio 1.5 kHz down.
    bool boxAsKhz = reportFrequencyBoxAsKhz_;
    auto boxDisplay = reportFrequencyBoxDisplay_;
    wxString oldFreqString = ReportingConfiguration::HzToDisplayedFrequency(
        boxDisplay.shownForDial(oldFreq), boxAsKhz);

    // Whether what's in the box can be used: empty (no frequency) or a
    // frequency.
    bool entryUsable = true;
    if (freqStr.Length() > 0)
    {
        // Rounded to the nearest 100 Hz, as it's used.
        uint64_t hz = ReportingConfiguration::DisplayedFrequencyToHz(freqStr, boxAsKhz);
        hz = (hz + 50) / 100 * 100;

        // To the dial frequency, if it's a centre frequency in the box.
        hz = boxDisplay.dialForShown(hz);

        if (hz > 0)
        {
            wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency = hz;
            m_cboReportFrequency->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT));
        }
        else
        {
            // Not a frequency (words, a negative, one too big, or one that
            // rounds to nothing), so it's shown as such. The radio's still
            // on the frequency it had, so that's kept, and nothing is sent
            // to the reporters or the rig, rather than a frequency being
            // made up from what's typed (or what's half typed: this runs on
            // each keystroke).
            entryUsable = false;
            m_cboReportFrequency->SetForegroundColour(wxColor(*wxRED));
        }
    }
    else
    {
        wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency = 0;
        m_cboReportFrequency->SetForegroundColour(wxColor(*wxRED));
    }

    if (entryUsable && freqStr != oldFreqString)
    {
        log_info("Request frequency change to %" PRIu64 " Hz", wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency.get());

        // Somewhere other than the station whose sideband FreeDV went to:
        // the sideband usual here, now and if FreeDV comes back.
        wxGetApp().forgetFollowedSidebandUnlessAt(wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency);

        // Report current frequency to reporters
        for (auto& ptr : wxGetApp().m_reporters)
        {
            ptr->freqChange(wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency);
        }
        
        auto rigController = snapshotRigFrequencyController();
        if (rigController != nullptr && 
            wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency > 0 && 
            (wxGetApp().appConfiguration.rigControlConfiguration.hamlibEnableFreqModeChanges || wxGetApp().appConfiguration.rigControlConfiguration.hamlibEnableFreqChangesOnly))
        {
            // Request frequency/mode change on the radio side
            rigController->setFrequency(wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency);
            if (wxGetApp().appConfiguration.rigControlConfiguration.hamlibEnableFreqModeChanges)
            {
                rigController->setMode(getCurrentMode_());
            }
        }
    }

    updateFreqBoxTooltip_();

    if (m_reporterDialog != nullptr)
    {
        m_reporterDialog->refreshQSYButtonState();
    }

    // Auto-save outgoing band levels, then load the new band's levels
    if (wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency > 0)
    {
        auto newBandEnum = FreeDVReporterDialog::getFilterForFrequency_(
            wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency);
        if (newBandEnum != BAND_OTHER && newBandEnum != lastBand_)
        {
            autoSaveCurrentBandLevels_();
            lastBand_ = newBandEnum;
            loadTxAttenForBand_(newBandEnum);
            loadTuneAttenForBand_(newBandEnum);
            applyTxLevel(); // apply both loaded values in one call
        }
    }
}

void MainFrame::OnReportFrequencySetFocus(wxFocusEvent& event)
{
    suppressFreqModeUpdates_ = true;
    TopFrame::OnReportFrequencySetFocus(event);
}

void MainFrame::OnReportFrequencyKillFocus(wxFocusEvent& event)
{
    suppressFreqModeUpdates_ = false;
    
    // Handle any frequency changes as appropriate.
    wxCommandEvent tmpEvent;
    OnChangeReportFrequency(tmpEvent);

    TopFrame::OnReportFrequencyKillFocus(event);
}

void MainFrame::OnSystemColorChanged(wxSysColourChangedEvent& event)
{
    // Works around issues on wxWidgets with certain controls not changing colors
    // when the user switches between light and dark mode. (Red for what's in
    // the box, as when it was typed: a frequency kept from before something
    // that isn't one was typed over it doesn't make that right.)
    if (!reportFrequencyListString_(m_cboReportFrequency->GetValue()).IsEmpty())
    {
        m_cboReportFrequency->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT));
    }
    else
    {
        m_cboReportFrequency->SetForegroundColour(*wxRED);
    }
    TopFrame::OnSystemColorChanged(event);
}

void MainFrame::OnCenterRx(wxCommandEvent&)
{
    clickTune(FDMDV_FCENTRE);
}

// Puts text into the frequency box, noting how it's written (in the units
// chosen in Settings, and as the centre or dial frequency, as shown now) for
// how it's read (see OnChangeReportFrequency()).
void MainFrame::setReportFrequencyBoxText_(wxString const& text)
{
    reportFrequencyBoxAsKhz_ = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz;
    reportFrequencyBoxDisplay_ = wxGetApp().frequencyDisplay();
    m_cboReportFrequency->SetValue(text);
}

// The frequency typed or shown in the box as the predefined list shows it
// (rounded to 100 Hz, as it's used), or empty if it isn't a frequency.
wxString MainFrame::reportFrequencyListString_(wxString const& text)
{
    return ReportingConfiguration::ListedFrequency(
        text, wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz);
}

// Adds a frequency (as reportFrequencyListString_() gives it) to the
// predefined list in its place in ascending order, and saves the list.
void MainFrame::addReportFrequencyToList_(wxString const& freq)
{
    // The list's kept as dial frequencies, whichever the box shows.
    wxString dialFreq = listDialString_(freq);
    double value = 0;
    wxNumberFormatter::FromString(dialFreq, &value);

    auto list = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyList.get();
    if (dialFreq.IsEmpty() || std::find(list.begin(), list.end(), dialFreq) != list.end())
    {
        return;
    }
    size_t index = ReportingConfiguration::SortedFrequencyIndex(list, value);
    list.insert(list.begin() + index, dialFreq);
    wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyList = list;
    wxGetApp().appConfiguration.save(pConfig);

    m_reportFrequencyList->Insert(freq, index);
}

// Right-click on the frequency box: add what's in it to the predefined
// list. The entry's own menu is replaced, so its editing items are here too.
void MainFrame::OnReportFrequencyContextMenu(wxContextMenuEvent&)
{
    if (!m_cboReportFrequency->IsEnabled())
    {
        return;
    }

    wxString freq = reportFrequencyListString_(m_cboReportFrequency->GetValue());
    auto const& list = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyList.get();
    bool listed = std::find(list.begin(), list.end(), listDialString_(freq)) != list.end();
    wxString units = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz ? _("kHz") : _("MHz");

    wxMenu menu;
    // Built a step at a time rather than with ?:, so that the choice isn't on
    // the Format line, whose branches the coverage job doesn't count.
    wxString addLabel = _("&Add frequency to list");
    if (!freq.IsEmpty())
    {
        addLabel = wxString::Format(_("&Add %s%s to list"), freq, units);
    }
    wxMenuItem* addItem = menu.Append(wxID_ANY, addLabel);
    addItem->Enable(!freq.IsEmpty() && !listed);
    menu.Bind(wxEVT_MENU, [this, freq](wxCommandEvent&) { addReportFrequencyToList_(freq); }, addItem->GetId());

    wxTextCtrl* text = m_cboReportFrequency->GetTextCtrl();
    menu.AppendSeparator();
    menu.Append(wxID_CUT, _("&Cut"))->Enable(text->CanCut());
    menu.Append(wxID_COPY, _("C&opy"))->Enable(text->CanCopy());
    menu.Append(wxID_PASTE, _("&Paste"))->Enable(text->CanPaste());
    menu.Bind(wxEVT_MENU, [text](wxCommandEvent&) { text->Cut(); }, wxID_CUT);
    menu.Bind(wxEVT_MENU, [text](wxCommandEvent&) { text->Copy(); }, wxID_COPY);
    menu.Bind(wxEVT_MENU, [text](wxCommandEvent&) { text->Paste(); }, wxID_PASTE);

    ShowPopupMenu(m_cboReportFrequency, &menu);
}

// Right-click on a frequency in the open list: delete it. The list closes
// for the menu, so open it again afterwards where it was, ready for the
// next one.
void MainFrame::OnReportFrequencyItemMenu(int item)
{
    if (item < 0 || (unsigned)item >= m_reportFrequencyList->GetCount())
    {
        return;
    }

    wxString units = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz ? _("kHz") : _("MHz");
#if wxCHECK_VERSION(3, 1, 0)
    int top = m_reportFrequencyList->GetTopItem();
#else
    // GetTopItem() needs wxWidgets 3.1+; without it the list reopens at the top.
    int top = wxNOT_FOUND;
#endif // wxCHECK_VERSION(3, 1, 0)

    wxMenu menu;
    wxMenuItem* deleteItem = menu.Append(wxID_ANY,
        wxString::Format(_("&Delete %s%s from list"), m_reportFrequencyList->GetString(item), units));
    menu.Bind(wxEVT_MENU, [this, item, top](wxCommandEvent&) {
        OnReportFrequencyItemDelete(item);
        CallAfter([this, top]() {
            if (m_reportFrequencyList->GetCount() == 0)
            {
                return;
            }
            m_cboReportFrequency->Popup();
            if (top != wxNOT_FOUND)
            {
                m_reportFrequencyList->SetFirstItem(std::min(top, (int)m_reportFrequencyList->GetCount() - 1));
            }
        });
    }, deleteItem->GetId());

    ShowPopupMenu(m_cboReportFrequency, &menu);
}

// Deletes a frequency from the predefined list (Del on it in the open list,
// or its right-click menu), and saves the list.
void MainFrame::OnReportFrequencyItemDelete(int item)
{
    if (item < 0 || (unsigned)item >= m_reportFrequencyList->GetCount())
    {
        return;
    }

    wxString freq = listDialString_(m_reportFrequencyList->GetString(item));
    auto list = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyList.get();
    auto it = std::find(list.begin(), list.end(), freq);
    if (it != list.end())
    {
        list.erase(it);
        wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyList = list;
        wxGetApp().appConfiguration.save(pConfig);
    }

    m_reportFrequencyList->Delete(item);
}

void MainFrame::updateReportingFreqList_()
{
    wxString prevSelected = wxGetApp().dialToDisplayedFrequency(
        wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency);
    m_reportFrequencyList->Clear();

    // Stored as dial frequencies; shown as the box shows them.
    bool asKhz = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz;
    auto display = wxGetApp().frequencyDisplay();
    for (auto& item : wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyList.get())
    {
        wxString shown = ShownListFrequency(display, item, asKhz);
        m_reportFrequencyList->Append(shown.IsEmpty() ? item : shown);
    }

    m_reportFrequencyList->SetStringValue(prevSelected);
    setReportFrequencyBoxText_(prevSelected);
    
    // Update associated label if the units or dial/centre have changed
    updateFreqBoxLabel_();
}

// A frequency as the list in the box shows it, as the list's kept: dial.
wxString MainFrame::listDialString_(wxString const& shown)
{
    return KeptListFrequency(
        wxGetApp().frequencyDisplay(), shown, wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz);
}

void MainFrame::updateFreqBoxLabel_()
{
    bool asKhz = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz;
    if (wxGetApp().showingCentreFrequency())
    {
        m_freqBox->SetLabel(asKhz ? _("Center Freq. (kHz)") : _("Center Freq. (MHz)"));
    }
    else
    {
        m_freqBox->SetLabel(asKhz ? _("Radio Freq. (kHz)") : _("Radio Freq. (MHz)"));
    }

    updateFreqBoxTooltip_();
}

// With centre frequencies shown, each frequency in the open list gives its
// dial frequency in the list's tooltip, as the box does, with the sideband
// the centre's worked out for.
wxString MainFrame::ReportFrequencyItemToolTip(int item)
{
    auto const& list = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyList.get();
    if (!wxGetApp().showingCentreFrequency() || item < 0 || item >= (int)list.size())
    {
        return wxEmptyString;
    }

    bool asKhz = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz;
    uint64_t listedHz = ReportingConfiguration::DisplayedFrequencyToHz(list[item], asKhz);
    if (listedHz == 0)
    {
        return wxEmptyString;
    }
    auto display = wxGetApp().frequencyDisplay();
    uint64_t dialHz = display.dialForShown(display.shownForListed(listedHz));
    wxString dialFreqString = ReportingConfiguration::HzToDisplayedFrequency(dialHz, asKhz);
    dialFreqString += asKhz ? _("kHz") : _("MHz");
    return wxString::Format(_("%s %s dial"), dialFreqString, display.lowerSideband(dialHz) ? wxT("LSB") : wxT("USB"));
}

// With centre frequencies shown, the radio's dial frequency goes in the box's
// tooltip, with the mode the radio reports (as the mode status beside Clear
// shows it, e.g. a wrong "LSB"), or the sideband the centre is worked out for
// when the radio's mode isn't known.
void MainFrame::updateFreqBoxTooltip_()
{
    auto freq = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency.get();
    if (freq == 0 || !wxGetApp().showingCentreFrequency())
    {
        m_cboReportFrequency->UnsetToolTip();
        return;
    }

    wxString dialFreqString = ReportingConfiguration::HzToDisplayedFrequency(
        freq, wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz);
    dialFreqString += wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz ? _("kHz") : _("MHz");

    // A new wxToolTip each time: wxComboCtrl only passes its tooltip on to
    // the text box and button inside it when the tooltip object is set, so
    // changing the text of the existing one would leave theirs out of date.
    // (Just the sideband: USB-D is still a USB dial. The mode status keeps
    // the "-D".)
    wxString modeString = m_txtModeStatus->IsEnabled() ? m_txtModeStatus->GetLabel() :
        wxString(wxGetApp().frequencyDisplay().lowerSideband(freq) ? wxT("LSB") : wxT("USB"));
    modeString.EndsWith(wxT("-D"), &modeString);

    // TRANSLATORS: the first %s is a frequency with its units, e.g.
    // 14.2345MHz; the second the radio's mode, e.g. USB or LSB.
    m_cboReportFrequency->SetToolTip(new wxToolTip(wxString::Format(_("%s %s dial"), dialFreqString, modeString)));
}

// The spectrum and waterfall label their frequencies from the centre while
// centre frequencies are shown, and across the audio passband otherwise.
void MainFrame::updatePlotFrequencyLabels_()
{
    bool centred = wxGetApp().showingCentreFrequency();
    m_panelSpectrum->setCentredLabels(centred);
    m_panelWaterfall->setCentredLabels(centred);
}

void MainFrame::OnResetMicSpkrLevel(wxMouseEvent&)
{
    auto sliderLevel = 0;
    wxGetApp().appConfiguration.filterConfiguration.spkOutChannel.volInDB = sliderLevel;
    m_newSpkOutFilter.store(true, std::memory_order_release);
    
    wxString fmtString = wxString::Format(MIC_SPKR_LEVEL_FORMAT_STR, wxNumberFormatter::ToString((double)sliderLevel, 1), DECIBEL_STR);
    m_txtMicSpkrLevelNum->SetLabel(fmtString);
    m_sliderMicSpkrLevel->SetValue(sliderLevel);
}

void MainFrame::OnToggleReporterVisibility (wxCommandEvent&)
{
    if (m_RxRunning.load(std::memory_order_acquire) && !g_analog.load(std::memory_order_relaxed) && wxGetApp().appConfiguration.reportingConfiguration.freedvReporterEnabled)
    {
        if (m_reporterHidden->GetValue())
        {
            wxGetApp().m_sharedReporterObject->hideFromView();
        }
        else
        {
            wxGetApp().m_sharedReporterObject->showOurselves();
        }
    }

    if (m_reporterHidden->GetValue())
    {
        m_reporterHidden->SetLabel(_("Turn On"));
    }
    else
    {
        m_reporterHidden->SetLabel(_("Turn Off"));
    }
    
    wxGetApp().appConfiguration.reportingConfiguration.freedvReporterForcedOff = m_reporterHidden->GetValue();
}

void MainFrame::OnToolsExportConfigUI(wxUpdateUIEvent& event)
{
    // (m_RxRunning is briefly clear while settings are applied, as the audio restarts.)
    event.Enable(!m_RxRunning.load(std::memory_order_acquire) && !applyingSettings_);
}

void MainFrame::OnToolsImportConfigUI(wxUpdateUIEvent& event)
{
    // (m_RxRunning is briefly clear while settings are applied, as the audio restarts.)
    event.Enable(!m_RxRunning.load(std::memory_order_acquire) && !applyingSettings_);
}

void MainFrame::OnToolsExportConfig(wxCommandEvent& event)
{
    wxUnusedVar(event);

    wxFileDialog saveFileDialog(
        this,
        _("Export FreeDV Configuration"),
        wxGetApp().defaultConfigFilePath,
        wxEmptyString,
        _("FreeDV configuration files (*.conf)") + wxT("|*.conf|") + _("All files (*.*)") + wxT("|*.*"),
        wxFD_SAVE | wxFD_OVERWRITE_PROMPT
    );

    wxString path;
    if (ShowPathDialog(saveFileDialog, path) == wxID_CANCEL)
        return;

    wxFileConfig* exportConfig = new wxFileConfig(wxT("FreeDV"), wxT("CODEC2-Project"), path, path, wxCONFIG_USE_LOCAL_FILE);
    exportConfiguration_(exportConfig);
    exportConfig->Flush();
    delete exportConfig;
}

void MainFrame::OnToolsImportConfig(wxCommandEvent& event)
{
    wxUnusedVar(event);

    wxFileDialog openFileDialog(
        this,
        _("Import FreeDV Configuration"),
        wxGetApp().defaultConfigFilePath,
        wxEmptyString,
        _("FreeDV configuration files (*.conf)") + wxT("|*.conf|") + _("All files (*.*)") + wxT("|*.*"),
        wxFD_OPEN | wxFD_FILE_MUST_EXIST
    );

    wxString path;
    if (ShowPathDialog(openFileDialog, path) == wxID_CANCEL)
        return;


    if (!wxFileExists(path))
    {
        wxMessageBox(_("The selected file does not exist."), _("Import Error"), wxOK | wxICON_ERROR, this);
        return;
    }

    wxFileConfig* importConfig = new wxFileConfig(wxT("FreeDV"), wxT("CODEC2-Project"), path, path, wxCONFIG_USE_LOCAL_FILE);

    if (importConfig->GetNumberOfGroups() == 0 && importConfig->GetNumberOfEntries() == 0)
    {
        delete importConfig;
        wxMessageBox(_("The selected file could not be parsed as a FreeDV configuration."), _("Import Error"), wxOK | wxICON_ERROR, this);
        return;
    }

    // On Linux/macOS, this replaces $HOME with "~" to shorten the title a bit.
    wxFileName fn(path);
    wxGetApp().customConfigFileName = fn.GetFullName();

    SetTitle(wxString::Format("%s (%s)", wxT("FreeDV ") + wxString::FromUTF8(GetFreeDVVersion().c_str()), wxGetApp().customConfigFileName));
#if defined(UNOFFICIAL_RELEASE)
    wxDateTime buildDate(wxInvalidDateTime);
    wxString::const_iterator iter;
    buildDate.ParseDate(FREEDV_BUILD_DATE, &iter);
    auto expireDate = buildDate + EXPIRES_AFTER_TIMEFRAME;
    SetTitle(GetTitle() + wxString::Format(_(" [Expires %s]"), expireDate.FormatDate()));
#endif // defined(UNOFFICIAL_RELEASE)
    setConfiguration_(importConfig);

    // Remember this file so it is automatically restored on the next startup.
    saveLastUsedConfigPath(path);
}

void MainFrame::OnToolsLoadDefaultConfigUI(wxUpdateUIEvent& event)
{
    // (m_RxRunning is briefly clear while settings are applied, as the audio restarts.)
    event.Enable(!m_RxRunning.load(std::memory_order_acquire) && !applyingSettings_);
}

void MainFrame::OnToolsLoadDefaultConfig(wxCommandEvent& event)
{
    wxUnusedVar(event);

    wxMessageDialog messageDialog(
        this, _("This will load the default FreeDV configuration. Are you sure?"),
        _("Load Default Configuration"),
        wxYES_NO | wxICON_QUESTION | wxCENTRE);

    if (ShowMessageDialog(messageDialog) != wxID_YES)
        return;

    // The default configuration is platform-appropriate: on Windows it's in
    // the registry (wxRegConfig); on macOS/Linux, a file in the default
    // location (wxFileConfig). It becomes the active pConfig going forward.
    //
    // The default configuration is the one that was opened at startup, if
    // it was (see MainApp::OnCmdLineParsed()). Finding it again from here
    // isn't reliable: wxConfigBase::Create() just hands back whichever
    // configuration is in use and, with that out of the way, looks under the
    // application's name as it is now rather than as it was at startup.
    wxConfigBase* defaultConfig = wxGetApp().defaultConfig;
#if wxCHECK_VERSION(3,3,0) && defined(__linux__)
    if (defaultConfig == nullptr && !wxGetApp().defaultConfigFile.IsEmpty())
    {
        // Startup would have had to say where the default configuration is,
        // so the same goes here. That place was worked out then, as
        // wxWidgets gives a different answer once it's been set up to use it.
        wxString defaultLocation = wxGetApp().defaultConfigFile;
        defaultConfig = new wxFileConfig(wxT("FreeDV"), wxT("CODEC2-Project"), defaultLocation, defaultLocation, wxCONFIG_USE_LOCAL_FILE | wxCONFIG_USE_SUBDIR | wxCONFIG_USE_XDG);
    }
#endif // wxCHECK_VERSION(3,3,0) && defined(__linux__)
    if (defaultConfig == nullptr)
    {
        wxConfigBase::Set(nullptr);
        defaultConfig = wxConfigBase::Create();
    }
    wxGetApp().defaultConfig = defaultConfig;
    
    setConfiguration_(defaultConfig);

    // Remove the last-used config path so startup reverts to the default next time.
    clearLastUsedConfigPath();

    // Clear any custom config file indicator from the title bar.
    wxGetApp().customConfigFileName = wxEmptyString;
    SetTitle(wxT("FreeDV ") + wxString::FromUTF8(GetFreeDVVersion().c_str()));
#if defined(UNOFFICIAL_RELEASE)
    wxDateTime buildDate(wxInvalidDateTime);
    wxString::const_iterator iter;
    buildDate.ParseDate(FREEDV_BUILD_DATE, &iter);
    auto expireDate = buildDate + EXPIRES_AFTER_TIMEFRAME;
    SetTitle(GetTitle() + wxString::Format(_(" [Expires %s]"), expireDate.FormatDate()));
#endif // defined(UNOFFICIAL_RELEASE)
}
