//==========================================================================
// Name:            dlg_options.h
// Purpose:         Dialog for controlling misc FreeDV options
// Created:         Nov 25 2012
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

#ifndef __OPTIONS_DIALOG__
#define __OPTIONS_DIALOG__

#include <wx/clrpicker.h>
#include <wx/listctrl.h>
#include <map>
#include <vector>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <functional>
#include "rig_control/CallbackGate.h"
#include "Cm108DeviceList.h"
#include "RigControlChoice.h"
#include <wx/propgrid/property.h>
#include <wx/propgrid/props.h>

#include "../../main.h"
#include "defines.h"
#include "audio/IAudioEngine.h"
#include "tci_server_test.h"

//-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=--=-=-=-=
// Class OptionsDlg
//-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=--=-=-=-=
class OptionsDlg : public wxDialog
{
    public:
    OptionsDlg( wxWindow* parent,
                wxWindowID id = wxID_ANY, const wxString& title = _("Settings"), 
                const wxPoint& pos = wxDefaultPosition, 
                const wxSize& size = wxDefaultSize, 
                long style = wxDEFAULT_DIALOG_STYLE|wxRESIZE_BORDER|wxTAB_TRAVERSAL );
        ~OptionsDlg();

        void    ExchangeData(int inout, bool storePersistent);

        void DisplayFifoPACounters();
        
        void setSessionActive(bool active);

        // Ends a TCI Test PTT still running before the dialog's hidden.
        void EndModal(int retCode) override;

        // Whether Apply saved the settings while the dialog was last shown
        // (so that they're in use even if it was then closed with Cancel).
        bool changesApplied() const { return changesApplied_; }
        
    protected:

        // Handlers for events.

        void    OnOK(wxCommandEvent& event);
        void    OnCancel(wxCommandEvent& event);
        void    OnApply(wxCommandEvent& event);
        void    OnClose(wxCloseEvent& event);
        void    OnInitDialog(wxInitDialogEvent& event);
 
        void    OnDebugConsole(wxScrollEvent& event);

        void    OnFifoReset(wxCommandEvent& event);
        
        void    OnReportingEnable(wxCommandEvent& event);
        void    OnToneStateEnable(wxCommandEvent& event);
        void    OnFreqModeChangeEnable(wxCommandEvent& event);
        void    OnEnableSpacebarForPTT(wxCommandEvent& event);
        void    OnSetPTTKey(wxCommandEvent& event);
        void    OnTOTTimerEnable(wxCommandEvent& event);
        void    OnDialogCharHook(wxKeyEvent& event);
        void    OnPTTKeyCapture(wxKeyEvent& event);
        void    enterPTTCaptureMode_();
        void    exitPTTCaptureMode_(bool accept, int keyCode = 0);

        wxCheckBox* m_ckHalfDuplex;

        wxNotebook  *m_notebook;
        wxNotebookPage *m_radioTab; // Radio (CAT/PTT Config)
        wxNotebookPage *m_reportingTab; // txt msg/PSK Reporter
        wxNotebookPage *m_rigControlTab; // Rig Control
        wxNotebookPage *m_displayTab; // Waterfall color, other display config
        wxNotebookPage *m_rxAudioTab; // Receive Audio devices
        wxNotebookPage *m_txAudioTab; // Transmit Audio devices
        wxNotebookPage *m_voiceKeyerTab; // Voice Keyer / Quick Record
        wxNotebookPage *m_modemTab; // 700/OFDM/duplex
        wxNotebookPage *m_debugTab; // Debug

        /* Radio tab - VOX PTT Settings */
        wxCheckBox* m_ckLeftChannelVoxTone;

        /* Radio tab - how the radio is controlled: one of the sections
           below, the only one shown (see updateRadioControlState()) */
        wxChoice *m_chRigControl;
        std::unique_ptr<RigControlChoice> m_rigControlChoice;
        wxStaticBoxSizer *m_sizerHamlib;
        wxStaticBoxSizer *m_sizerSerialPtt;
        wxStaticBoxSizer *m_sizerCm108;
        wxStaticBoxSizer *m_sizerTci;

        bool rigControlIs_(RigControlChoice::Type type) const { return m_rigControlChoice->selected() == type; }

        /* Radio tab - Hamlib Settings */
        wxComboBox *m_cbRigName;
        wxComboBox *m_cbSerialPort;
        wxComboBox *m_cbPttSerialPort;
        wxComboBox *m_cbSerialRate;
        wxComboBox *m_cbSerialHandshake;
        wxStaticText *m_stIcomCIVHex;
        wxTextCtrl *m_tcIcomCIVHex;
        wxComboBox *m_cbPttMethod;
        wxCheckBox *m_ckForceRTSOn;
        wxCheckBox *m_ckForceDTROn;

        /* Radio tab - Serial Port Settings */
        wxStaticText  *m_staticTextSerialDevice;
        wxComboBox    *m_cbCtlDevicePath;
        wxRadioButton *m_rbUseDTR;
        wxCheckBox    *m_ckRTSPos;
        wxRadioButton *m_rbUseRTS;
        wxCheckBox    *m_ckDTRPos;

        /* Radio tab - PTT In Settings */
        wxCheckBox    *m_ckUsePTTInput;
        wxStaticText  *m_pttInSerialDeviceLabel;
        wxCheckBox    *m_ckCTSPos;
        wxComboBox    *m_cbCtlDevicePathPttIn;

        /* Radio tab - CM108 PTT Settings */
        wxComboBox    *m_cbCm108Device;
        wxButton      *m_btnCm108Refresh;
        wxComboBox    *m_cbCm108Gpio;
        std::unique_ptr<Cm108DeviceList> m_cm108DeviceList;

#if defined(WIN32)
        /* Radio tab - OmniRig Settings */
        wxStaticBoxSizer *m_sizerOmniRig;
        wxComboBox    *m_cbOmniRigRigId;
#endif

        /* Radio tab - TCI Settings */
        wxTextCtrl    *m_tcTciHost;
        wxTextCtrl    *m_tcTciPort;
        wxComboBox    *m_cbTciTrx;
        wxButton      *m_buttonTestTci;
        wxStaticText  *m_stTciStatus;
        std::unique_ptr<TciServerTest> m_tciTest;

        wxButton* m_buttonTestPTT;
        
        /* Hamlib options */
        wxCheckBox    *m_ckboxUseAnalogModes;
        wxCheckBox    *m_ckboxSaveRestoreFrequency;
        wxRadioButton *m_ckboxEnableFreqModeChanges;
        wxRadioButton *m_ckboxEnableFreqChangesOnly;
        wxRadioButton *m_ckboxNoFreqModeChanges;
        wxCheckBox    *m_ckboxEnableSpacebarForPTT;
        wxCheckBox    *m_ckboxPTTMomentaryMode;
        wxTextCtrl    *m_txtPTTKeyName;
        wxButton      *m_btnSetPTTKey;
        int            m_selectedPTTKeyCode;
        bool           m_capturingPTTKey;
        wxTextCtrl    *m_txtTxRxDelayMilliseconds;
        wxCheckBox    *m_ckboxFrequencyEntryAsKHz;
        wxRadioButton *m_rbFrequencyDial;
        wxRadioButton *m_rbFrequencyCentre;

        // What the frequency list's shown moved by from the dial frequencies
        // it's kept as (the centre offset, while the main window shows
        // centre frequencies).
        int64_t        freqListOffsetHz_ = 0;

        /* Time-Out Timer options */
        wxCheckBox    *m_ckboxTOTTimerEnabled;
        wxTextCtrl    *m_txtTOTTimerSecs;
        
        /* Waterfall color */
        wxRadioButton *m_waterfallColorScheme1; // Multicolored
        wxRadioButton *m_waterfallColorScheme2; // Black & white
        wxRadioButton *m_waterfallColorScheme3; // Blue tint?

        /* FreeDV Reporter colors */
        wxColourPickerCtrl* m_freedvReporterTxBackgroundColor;
        wxColourPickerCtrl* m_freedvReporterTxForegroundColor;
        wxColourPickerCtrl* m_freedvReporterRxBackgroundColor;
        wxColourPickerCtrl* m_freedvReporterRxForegroundColor;
        wxColourPickerCtrl* m_freedvReporterMsgBackgroundColor;
        wxColourPickerCtrl* m_freedvReporterMsgForegroundColor;
        
        /* Spectrum plot averaging */
        wxComboBox*             m_cbxNumSpectrumAveraging;

        /* Voice Keyer */

        wxButton     *m_buttonChooseVoiceKeyerWaveFilePath;
        wxTextCtrl   *m_txtCtrlVoiceKeyerWaveFilePath;
        wxTextCtrl   *m_txtCtrlVoiceKeyerRxPause;
        wxTextCtrl   *m_txtCtrlVoiceKeyerRepeats;

        /* Quick Record */
        wxButton     *m_buttonChooseQuickRecordRawPath;
        wxTextCtrl   *m_txtCtrlQuickRecordRawPath;
        wxButton     *m_buttonChooseQuickRecordDecodedPath;
        wxTextCtrl   *m_txtCtrlQuickRecordDecodedPath;

        /* Audio tab - device selection lists */
        wxListCtrl* m_lcSoundCard1InDevice;
        wxListCtrl* m_lcSoundCard1OutDevice;
        wxListCtrl* m_lcSoundCard2InDevice;
        wxListCtrl* m_lcSoundCard2OutDevice;

        /* Audio tab - selected device text controls (readonly) */
        wxTextCtrl* m_tcSoundCard1InDevice;
        wxTextCtrl* m_tcSoundCard1OutDevice;
        wxTextCtrl* m_tcSoundCard2InDevice;
        wxTextCtrl* m_tcSoundCard2OutDevice;

        /* Audio tab - test buttons */
        wxButton*    m_btnSoundCard1InTest;
        wxButton*    m_btnSoundCard1OutTest;
        wxButton*    m_btnSoundCard2InTest;
        wxButton*    m_btnSoundCard2OutTest;

        /* Audio tab - refresh buttons */
        wxButton*    m_btnRefreshRxAudio;
        wxButton*    m_btnRefreshTxAudio;

        /* Audio tab - receive only */
        wxCheckBox*  m_ckTxReceiveOnly;

        void OnSoundCard1InTest(wxCommandEvent& event);
        void OnSoundCard1OutTest(wxCommandEvent& event);
        void OnSoundCard2InTest(wxCommandEvent& event);
        void OnSoundCard2OutTest(wxCommandEvent& event);
        void OnSoundCard1InDeviceSelect(wxListEvent& event);
        void OnSoundCard1OutDeviceSelect(wxListEvent& event);
        void OnSoundCard2InDeviceSelect(wxListEvent& event);
        void OnSoundCard2OutDeviceSelect(wxListEvent& event);
        void OnTxReceiveOnlyChanged(wxCommandEvent& event);
        void OnRefreshAudioDevices(wxCommandEvent& event);

        /* test frames, other simulated channel impairments */
        wxCheckBox   *m_ckboxTone;
        wxTextCtrl   *m_txtToneFreqHz;
        wxTextCtrl   *m_txtToneAmplitude;

        wxCheckBox   *m_ckboxAutoStartOnLaunch;

        wxRadioButton *m_rb_textEncoding1;
        wxRadioButton *m_rb_textEncoding2;

        wxCheckBox    *m_ckboxReportingEnable;
        wxTextCtrl    *m_txt_callsign;
        wxTextCtrl    *m_txt_grid_square;
        
        wxCheckBox    *m_ckboxManualFrequencyReporting;
        
        wxCheckBox    *m_ckboxPskReporterEnable;
        
        wxCheckBox    *m_ckboxFreeDVReporterEnable;
        wxTextCtrl    *m_freedvReporterHostname;
        wxCheckBox    *m_ckboxFreeDVReporterUseTls;
        wxCheckBox    *m_useMetricDistances;
        wxCheckBox    *m_useCardinalDirections;
        wxCheckBox    *m_ckboxFreeDVReporterForceReceiveOnly;
        
        wxCheckBox    *m_ckboxUDPReportingEnable;
        wxTextCtrl    *m_udpHostname;
        wxTextCtrl    *m_udpPort;

        wxCheckBox    *m_ckboxUDPBroadcastEnable;
        wxTextCtrl    *m_udpBroadcastAddress;
        wxTextCtrl    *m_udpBroadcastPort;

        wxTextCtrl    *m_txtCtrlCsvLogFilePath;
        wxButton      *m_buttonChooseCsvLogFilePath;
        
        wxButton*     m_BtnFifoReset;
        wxStaticText  *m_textFifos;
        wxStaticText  *m_textPA1;
        wxStaticText  *m_textPA2;
        wxTextCtrl    *m_txtCtrlFifoSize;
        wxCheckBox    *m_ckboxTxRxDumpFifoState;
        wxCheckBox    *m_ckboxVerbose;
        wxCheckBox    *m_experimentalFeatures;
        wxCheckBox    *m_showDecodeStats;
        
        wxButton*     m_sdbSizer5OK;
        wxButton*     m_sdbSizer5Cancel;
        wxButton*     m_sdbSizer5Apply;

        wxCheckBox   *m_ckboxDebugConsole;

        wxTextCtrl*  m_statsResetTime;
        
        wxCheckBox*  m_ckbox_use_utc_time;
        
        wxListBox*  m_freqList;
        wxStaticText* m_labelEnterFreq;
        wxTextCtrl* m_txtCtrlNewFrequency;
        wxButton*   m_freqListAdd;
        wxButton*   m_freqListRemove;
        
        unsigned int  event_in_serial, event_out_serial;

        void OnChooseVoiceKeyerWaveFilePath(wxCommandEvent& event);
        void OnChooseQuickRecordPath(wxCommandEvent& event);
        void OnChooseCsvLogFilePath(wxCommandEvent& event);

        /* Radio tab event handlers */
        void OnRigControlChanged(wxCommandEvent& event);
        void OnCm108Refresh(wxCommandEvent& event);
        void OnTciServerChanged(wxCommandEvent& event);
        void PTTUseSerialInputClicked(wxCommandEvent& event);
        void HamlibRigNameChanged(wxCommandEvent& event);
        void OnHamlibSerialPortChanged(wxCommandEvent& event);
        void OnHamlibPttMethodChanged(wxCommandEvent& event);
        void resetIcomCIVStatus();
        void OnTestPTT(wxCommandEvent& event);
        
        void OnReportingFreqSelectionChange(wxCommandEvent& event);
        void OnReportingFreqTextChange(wxCommandEvent& event);
        void OnReportingFreqAdd(wxCommandEvent& event);
        void OnReportingFreqRemove(wxCommandEvent& event);
        
     private:
         // The row of the frequency list holding the frequency text gives, or
         // wxNOT_FOUND: by value (to the precision the list shows), so that
         // "10.136" finds the "10.1360" shown.
         int findFrequency_(wxString const& text) const;

         void updateReportingState();
         bool checkReportingSettings_();
         void updateChannelNoiseState();
         void updateToneState();
         void updateRigControlState();
         void updateRadioControlState();
         void populatePortList();
         void populateBaudRateList(int min = 0, int max = 0);

         void populateAudioDeviceList(wxListCtrl* list, IAudioEngine::AudioDirection direction);
         void repopulateAudioDeviceLists_();
         void updateTciAudioServer_();
         void updateTciAudioDevices_();
         void selectListDevice(wxListCtrl* list, wxTextCtrl* tc, const wxString& devName);
         void onAudioDeviceSelected(wxListCtrl* list, wxTextCtrl* tc, long index);
         static wxString getSelectedAudioDeviceName(wxTextCtrl* tc);
         void testAudioOutput(const wxString& devName, wxButton* btn);
         void testAudioInput(const wxString& inDevName, const wxString& outDevName, wxButton* btn);

         bool sessionActive_;
         bool changesApplied_;

         // What's shown and edited: a copy of the configuration as it was
         // when it was shown (or last applied), and that copy as edited.
         // Their differences are merged into wxGetApp().appConfiguration
         // (see ExchangeData()).
         FreeDVConfiguration originalConfig_;
         FreeDVConfiguration editedConfig_;

         // Notes shown while FreeDV is running, on the pages whose settings
         // restart or reconnect something when they're applied.
         struct RunningNote
         {
             wxStaticText* note;
             wxString text;
             int wrappedWidth; // what the label is wrapped to now, or -1
         };
         std::vector<RunningNote> runningNotes_;
         wxStaticText* addRunningNote_(wxWindow* page, wxString const& text, const char* name);
         void wrapRunningNote_(RunningNote& entry);
         void fitNotebookToPages_();
         wxSize radioPageMinSize_();
         bool isTesting_;
         bool tciAudioListed_ = false; // whether the audio device lists have the TCI sound device
         std::thread* m_audioPlotThread;

         // What a Test PTT's thread waits on. The dialog keeps hold of them so
         // that closing it can end the wait and see the thread out, rather
         // than leave it waiting for a dialog that's gone and holding the radio.
         std::shared_ptr<std::mutex> m_testPttMtx;
         std::shared_ptr<std::condition_variable> m_testPttCv;
         std::shared_ptr<bool> m_testPttFinished;
         std::thread m_testPttThread;
         void endTestPtt_();

         // Whether the Test PTT running (or last run) is a TCI one, which
         // closing Settings ends: see EndModal().
         bool m_testPttIsTci = false;
         void endTciTestPtt_();

         // While FreeDV is running it's connected to the radio already, and
         // a second connection to the same port can't be opened (on Windows,
         // a serial port is only ever open once). So Test PTT then keys the
         // radio through FreeDV's connection, which only tests what's on the
         // Radio tab if that's what it was made with: the tab's PTT settings
         // as last loaded or applied, to compare with (see
         // radioPttSettings_()).
         wxString radioPttSettings_();
         wxString appliedRadioPttSettings_;
         void testPttWithRunningRadio_();

         // What a Test PTT's handlers, and the thread that finally lets go of
         // its controller, do to this dialog goes through here, and it's
         // closed when the dialog goes away: the controller can outlive it.
         std::shared_ptr<CallbackGate> m_testPttGate = std::make_shared<CallbackGate>();

         // Internal (config) device names for each row of the audio device lists.
         // The lists themselves show the user-friendly names.
         std::map<wxListCtrl*, std::vector<wxString>> audioDeviceNames_;
};

#endif // __OPTIONS_DIALOG__
