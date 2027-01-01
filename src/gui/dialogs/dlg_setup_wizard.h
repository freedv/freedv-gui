//==========================================================================
// Name:            dlg_setup_wizard.h
// Purpose:         First-run setup wizard dialog
// Authors:         Mooneer Salem
//
// License:
//
//  This program is free software; you can redistribute it and/or modify
//  it under the terms of the GNU Lesser General Public License version 2.1,
//  as published by the Free Software Foundation.
//
//==========================================================================

#ifndef __DLG_SETUP_WIZARD_H__
#define __DLG_SETUP_WIZARD_H__

#include <wx/wx.h>
#include <wx/simplebook.h>
#include <wx/statline.h>
#include <memory>
#include <vector>
#include "audio/IAudioEngine.h"
#include "tci_server_test.h"
#include "../../main.h"
#include "Cm108DeviceList.h"
#include "RigControlChoice.h"

class SetupWizard : public wxDialog
{
public:
    SetupWizard(wxWindow* parent);
    virtual ~SetupWizard();

private:
    static constexpr int NUM_PAGES = 4;

    wxSimplebook* m_book;
    int           m_currentPage;

    // Navigation buttons
    wxButton* m_btnPrev;
    wxButton* m_btnNext;
    wxButton* m_btnFinish;

    // Page 0: Receive Audio
    wxComboBox*   m_cbRadioIn;
    wxComboBox*   m_cbSpeakerOut;

    // Page 0: Import settings from other programs (e.g. WSJT-X)
    struct ImportSource
    {
        wxString appName;
        wxString path;
    };
    std::vector<ImportSource> m_importSources;
    wxChoice*     m_chImportSource;
    wxButton*     m_btnImport;
    wxStaticText* m_stImportStatus;

    // Page 1: Transmit Audio
    wxCheckBox*   m_ckReceiveOnly;
    wxStaticText* m_stMicIn;
    wxComboBox*   m_cbMicIn;
    wxStaticText* m_stRadioOut;
    wxComboBox*   m_cbRadioOut;

    // Page 1: Radio Control — how the radio is controlled: one of the
    // sections below, the only one shown (see updateRadioState())
    wxChoice*      m_chRigControl;
    std::unique_ptr<RigControlChoice> m_rigControlChoice;
    wxSizer*       m_radioPageSizer;
    wxStaticBoxSizer* m_sizerHamlib;
    wxStaticBoxSizer* m_sizerSerialPtt;
    wxStaticBoxSizer* m_sizerCm108;
#if defined(WIN32)
    wxStaticBoxSizer* m_sizerOmniRig;
#endif
    wxStaticBoxSizer* m_sizerTci;
    bool rigControlIs(RigControlChoice::Type type) const { return m_rigControlChoice->selected() == type; }

    // Hamlib section
    wxStaticText*  m_stRigName;
    wxComboBox*    m_cbRigName;
    wxStaticText*  m_stSerialPort;
    wxComboBox*    m_cbSerialPort;
    wxStaticText*  m_stSerialRate;
    wxComboBox*    m_cbSerialRate;
    wxStaticText*  m_stSerialHandshake;
    wxComboBox*    m_cbSerialHandshake;
    wxStaticText*  m_stPttMethod;
    wxComboBox*    m_cbPttMethod;
    wxStaticText*  m_stPttSerialPort;
    wxComboBox*    m_cbPttSerialPort;
    // Serial PTT section
    wxStaticText*  m_stCtlDevice;
    wxComboBox*    m_cbCtlDevicePath;
    wxRadioButton* m_rbUseRTS;
    wxCheckBox*    m_ckRTSPos;
    wxRadioButton* m_rbUseDTR;
    wxCheckBox*    m_ckDTRPos;
    // CM108 PTT section
    wxStaticText*  m_stCm108Device;
    wxComboBox*    m_cbCm108Device;
    wxButton*      m_btnCm108Refresh;
    wxStaticText*  m_stCm108Gpio;
    wxComboBox*    m_cbCm108Gpio;
    std::unique_ptr<Cm108DeviceList> m_cm108DeviceList;
#if defined(WIN32)
    // OmniRig section (Windows only)
    wxStaticText*  m_stOmniRigId;
    wxComboBox*    m_cbOmniRigRigId;
#endif
    // TCI section
    wxStaticText*  m_stTciHost;
    wxTextCtrl*    m_txtTciHost;
    wxStaticText*  m_stTciPort;
    wxTextCtrl*    m_txtTciPort;
    wxStaticText*  m_stTciTrx;
    wxComboBox*    m_cbTciTrx;
    wxButton*      m_btnTestTci;
    wxStaticText*  m_stTciStatus;
    std::unique_ptr<TciServerTest> m_tciTest;
    bool           m_tciAudioListed; // whether the audio lists have the TCI sound device
    wxCheckBox*    m_ckUseAnalogModes;

    // Page 3: Reporting
    wxCheckBox*   m_ckReportingEnable;
    wxStaticText* m_stCallsign;
    wxTextCtrl*   m_txtCallsign;
    wxStaticText* m_stGridSquare;
    wxTextCtrl*   m_txtGridSquare;

    // Page factories
    wxPanel* makeReceivePage();
    wxPanel* makeTxPage();
    wxPanel* makeRadioPage();
    wxPanel* makeReportingPage();

    // Helpers
    void populateAudioCombo(wxComboBox* combo, IAudioEngine::AudioDirection dir);
    static void setAudioComboDevice(wxComboBox* combo, const wxString& devName);
    static wxString getAudioComboDevice(wxComboBox* combo);
    void autoSelectRadioDevices(IAudioEngine* engine);
    void findImportSources();
    void importSettings(const ImportSource& source);
    static bool selectImportedAudioDevice(wxComboBox* combo, const wxString& importedName,
                                          const std::vector<AudioDeviceSpecification>& devices);
    void populateSerialPorts();
    void populateBaudRates(int rigIndex = -1);
    void loadConfig();
    void saveConfig();
    void updateNavButtons();
    void fitToCurrentPage();
    void updateTxState();
    void updateRadioState();
    void updateTciAudioDevices();
    void updateReportingState();
    bool checkReportingSettings();

    // Event handlers
    void OnNext(wxCommandEvent&);
    void OnPrev(wxCommandEvent&);
    void OnFinish(wxCommandEvent&);
    void OnReceiveOnlyChanged(wxCommandEvent&);
    void OnRigControlChanged(wxCommandEvent&);
    void OnRigNameChanged(wxCommandEvent&);
    void OnReportingEnableChanged(wxCommandEvent&);
    void OnImport(wxCommandEvent&);
};

#endif // __DLG_SETUP_WIZARD_H__
