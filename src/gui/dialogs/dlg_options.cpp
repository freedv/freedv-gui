//==========================================================================
// Name:            dlg_options.cpp
// Purpose:         Dialog for controlling misc FreeDV options
// Date:            May 24 2013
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

#include <wx/gbsizer.h>
#include <wx/listctrl.h>
#include <wx/statline.h>
#include <wx/scrolwin.h>
#include <wx/numformatter.h>
#include "dlg_options.h"

#ifdef __WXMSW__
#include <wx/msw/registry.h>
#else
#include <glob.h>
#include <string.h>
#endif

#include <thread>
#include <mutex>
#include <condition_variable>
#include <algorithm>
#include <climits>
#include <chrono>
#include <atomic>

#include "rig_control/HamlibRigController.h"
#include "rig_control/SerialPortOutRigController.h"

#if defined(WIN32)
#include "rig_control/omnirig/OmniRigController.h"
#endif
#include "rig_control/tci/TciRigController.h"
#include "rig_control/cm108/Cm108PttController.h"

#include "audio/AudioEngineFactory.h"
#include "audio/TciAudioEngine.h"
#include "audio/IAudioDevice.h"
#include "samplerate.h"
#include "../util/CallsignEntry.h"
#include "../util/GridSquareEntry.h"

using namespace std::chrono_literals;

#define OPTIONS_AUDIO_TEST_DURATION_SECS   2
#define OPTIONS_AUDIO_RECORD_DURATION_SECS 5

extern FreeDVInterface freedvInterface;

// F13-F24 on Linux (and possibly other platforms) return values different
// than how they're defined in wxWidgets. These constants are so we can
// check for these as well and do the right thing for key->name mapping.
constexpr int WXK_F13_LINUX = 436;
constexpr int WXK_F24_LINUX = WXK_F13_LINUX + 11;

// Space either side of the notes about what applying settings does while running.
constexpr int RUNNING_NOTE_BORDER = 5;

// Returns a human-readable name for a PTT key code.
// A whole number typed into a settings field (in base), or false if what's
// there isn't one: a field left empty or filled with something else keeps the
// setting it had, rather than being given a made-up value. Read as a long
// long, so a long run of digits isn't wrapped around into some other number
// on its way to the setting (see Clamped() below).
static bool ReadWholeNumber(wxString text, long long& value, int base = 10)
{
    text.Trim(true).Trim(false);
    return text.ToLongLong(&value, base);
}

// value, brought within [minVal, maxVal] and then into the setting's type.
// For a setting with limits of its own (ConfigurationDataElement::setLimits()),
// [minVal, maxVal] is the type's range, and the setting does the rest.
template<typename T>
static T Clamped(long long value, long long minVal, long long maxVal)
{
    return (T)std::clamp(value, minVal, maxVal);
}

static wxString getPTTKeyName(int keyCode)
{
    if (keyCode >= 'A' && keyCode <= 'Z')
    {
        return wxString((char)keyCode);
    }
    else if (keyCode >= '0' && keyCode <= '9')
    {
        return wxString((char)keyCode);
    }
    else if (keyCode >= WXK_F1 && keyCode <= WXK_F24)
    {
        return wxString::Format(_("F%d"), (keyCode - WXK_F1) + 1);
    }
    else if (keyCode >= WXK_F13_LINUX && keyCode <= WXK_F24_LINUX)
    {
        return wxString::Format(_("F%d"), (keyCode - WXK_F13_LINUX) + 13);
    }

    switch (keyCode)
    {
        case WXK_SPACE:    return _("Space");
        case WXK_TAB:      return _("Tab");
        case WXK_RETURN:   return _("Enter");
        case WXK_ESCAPE:   return _("Escape");
        case WXK_BACK:     return _("Backspace");
        case WXK_DELETE:   return _("Delete");
        case WXK_INSERT:   return _("Insert");
        case WXK_HOME:     return _("Home");
        case WXK_END:      return _("End");
        case WXK_PAGEUP:   return _("Page Up");
        case WXK_PAGEDOWN: return _("Page Down");
        case WXK_UP:       return _("Up");
        case WXK_DOWN:     return _("Down");
        case WXK_LEFT:     return _("Left");
        case WXK_RIGHT:    return _("Right");
        default:
            if (keyCode > 32 && keyCode < 127)
                return wxString((char)keyCode);
            return wxString::Format(_("Key(%d)"), keyCode);
    }
}

// PortAudio over/underflow counters

extern std::atomic<int>    g_noiseSNR;
extern std::atomic<int>    g_infifo1_full;
extern std::atomic<int>    g_outfifo1_empty;
extern std::atomic<int>    g_infifo2_full;
extern std::atomic<int>    g_outfifo2_empty;
extern std::atomic<int>    g_infifo1_empty;
extern std::atomic<int>    g_infifo2_empty;
extern std::atomic<int>    g_AEstatus1[4];
extern std::atomic<int>    g_AEstatus2[4];
extern wxDatagramSocket    *g_sock;
extern std::atomic<bool>   g_half_duplex;
extern std::atomic<bool>   g_tx;
extern std::atomic<int>    g_dump_fifo_state;
extern wxConfigBase *pConfig;

//-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=--=-=-=-=
// Class OptionsDlg
//-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=--=-=-=-=
OptionsDlg::OptionsDlg(wxWindow* parent, wxWindowID id, const wxString& title, const wxPoint& pos, const wxSize& size, long style) : wxDialog(parent, id, title, pos, size, style)
{
    WXWIDGETS_SET_LAYOUT_DIRECTION;
    
    if (wxGetApp().customConfigFileName != "")
    {
        SetTitle(wxString::Format("%s (%s)", title, wxGetApp().customConfigFileName));
    }
    
    sessionActive_ = false;
    changesApplied_ = false;
    isTesting_ = false;
    m_audioPlotThread = nullptr;

    wxPanel* panel = new wxPanel(this);

    wxBoxSizer* bSizer30;
    bSizer30 = new wxBoxSizer(wxVERTICAL);

    // Create notebook and tabs.
    m_notebook = new wxNotebook(panel, wxID_ANY);
    // Each page scrolls, rather than squeezing what's on it, where the
    // window can't be made tall enough for it (a screen 768 pixels high,
    // say, with the notes shown while running).
    auto newPage_ = [this]() {
        auto page = new wxScrolledWindow(m_notebook, wxID_ANY);
        page->SetScrollRate(5, 5);
        return page;
    };
    m_radioTab = newPage_();
    m_reportingTab = newPage_();
    m_rigControlTab = newPage_();
    m_displayTab = newPage_();
    m_rxAudioTab = newPage_();
    m_txAudioTab = newPage_();
    m_voiceKeyerTab = newPage_();
    m_modemTab = newPage_();
    m_debugTab = newPage_();

    m_notebook->AddPage(m_rxAudioTab, _("RX Audio"));
    m_notebook->AddPage(m_txAudioTab, _("TX Audio"));
    m_notebook->AddPage(m_radioTab, _("Radio"));
    m_notebook->AddPage(m_rigControlTab, _("Rig Control"));
    m_notebook->AddPage(m_reportingTab, _("Reporting"));
    m_notebook->AddPage(m_voiceKeyerTab, _("Voice Keyer"));
    m_notebook->AddPage(m_displayTab, _("Display"));
    m_notebook->AddPage(m_modemTab, _("Modem"));
    m_notebook->AddPage(m_debugTab, _("Debugging"));
    
    bSizer30->Add(m_notebook, 1, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 3);

    // Radio tab (CAT and PTT Config)
    wxBoxSizer* sizerRadio = new wxBoxSizer(wxVERTICAL);

    // VOX tone option
    wxStaticBox* voxBox = new wxStaticBox(m_radioTab, wxID_ANY, _("VOX PTT Settings"));
    wxStaticBoxSizer* sizerVox = new wxStaticBoxSizer(voxBox, wxHORIZONTAL);
    m_ckLeftChannelVoxTone = new wxCheckBox(voxBox, wxID_ANY, _("Left Channel Vox Tone"), wxDefaultPosition, wxSize(-1,-1), 0);
    sizerVox->Add(m_ckLeftChannelVoxTone, 0, wxALIGN_LEFT|static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);
    sizerRadio->Add(sizerVox, 0, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), 5);
    sizerRadio->Add(
        addRunningNote_(m_radioTab, _("FreeDV is running: CAT and PTT port changes reconnect to the radio when applied."), "runningNoteRadio"),
        0, static_cast<int>(wxEXPAND) | static_cast<int>(wxLEFT) | static_cast<int>(wxRIGHT), RUNNING_NOTE_BORDER);

    // How the radio is controlled (one way at a time). Only the chosen
    // one's settings are shown below it.
    wxBoxSizer* sizerRigControlChoice = new wxBoxSizer(wxHORIZONTAL);
    sizerRigControlChoice->Add(new wxStaticText(m_radioTab, wxID_ANY, _("Radio control:"), wxDefaultPosition, wxDefaultSize, 0),
                               0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);
    m_chRigControl = new wxChoice(m_radioTab, wxID_ANY);
    m_chRigControl->SetToolTip(_("How FreeDV keys the radio (and, with Hamlib, OmniRig or TCI, follows and changes its frequency and mode). None: keying with VOX or by hand"));
    m_rigControlChoice = std::make_unique<RigControlChoice>(m_chRigControl);
    sizerRigControlChoice->Add(m_chRigControl, 0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);
    sizerRadio->Add(sizerRigControlChoice, 0, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), 5);

    // Hamlib settings
    wxStaticBox* hamlibBox = new wxStaticBox(m_radioTab, wxID_ANY, _("Hamlib Settings"));
    wxStaticBoxSizer* sizerHamlib = new wxStaticBoxSizer(hamlibBox, wxHORIZONTAL);
    m_sizerHamlib = sizerHamlib;
    wxGridSizer* gridSizerhl = new wxGridSizer(0, 2, 0, 0);
    sizerHamlib->Add(gridSizerhl, 1, static_cast<int>(wxEXPAND)|wxALIGN_LEFT, 5);

    gridSizerhl->Add(new wxStaticText(hamlibBox, wxID_ANY, _("Rig Model:"), wxDefaultPosition, wxDefaultSize, 0),
                      0, static_cast<int>(wxALIGN_CENTER_VERTICAL) | wxALIGN_RIGHT, 20);
    m_cbRigName = new wxComboBox(hamlibBox, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(250, -1), 0, NULL, wxCB_DROPDOWN | wxCB_READONLY);
    {
        auto numHamlibDevices = HamlibRigController::GetNumberSupportedRadios();
        for (auto index = 0; index < numHamlibDevices; index++)
        {
            m_cbRigName->Append(HamlibRigController::RigIndexToName(index));
        }
        m_cbRigName->SetSelection(wxGetApp().m_intHamlibRig);
    }
    gridSizerhl->Add(m_cbRigName, 0, static_cast<int>(wxEXPAND), 0);

    gridSizerhl->Add(new wxStaticText(hamlibBox, wxID_ANY, _("Serial Device (or hostname:port):"), wxDefaultPosition, wxDefaultSize, 0),
                      0, static_cast<int>(wxALIGN_CENTER_VERTICAL) | wxALIGN_RIGHT, 20);
    m_cbSerialPort = new wxComboBox(hamlibBox, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, 0, NULL, wxCB_DROPDOWN);
    m_cbSerialPort->SetMinSize(wxSize(140, -1));
    gridSizerhl->Add(m_cbSerialPort, 0, static_cast<int>(wxEXPAND), 0);

    m_stIcomCIVHex = new wxStaticText(hamlibBox, wxID_ANY, _("Radio Address:"), wxDefaultPosition, wxDefaultSize, 0);
    gridSizerhl->Add(m_stIcomCIVHex, 0, static_cast<int>(wxALIGN_CENTER_VERTICAL) | wxALIGN_RIGHT, 20);
    m_tcIcomCIVHex = new wxTextCtrl(hamlibBox, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(35, -1), 0, wxNumericPropertyValidator(wxNumericPropertyValidator::Unsigned, 16));
    m_tcIcomCIVHex->SetMaxLength(2);
    gridSizerhl->Add(m_tcIcomCIVHex, 0, static_cast<int>(wxALIGN_CENTER_VERTICAL), 0);

    gridSizerhl->Add(new wxStaticText(hamlibBox, wxID_ANY, _("Serial Rate:"), wxDefaultPosition, wxDefaultSize, 0),
                      0, static_cast<int>(wxALIGN_CENTER_VERTICAL) | wxALIGN_RIGHT, 20);
    m_cbSerialRate = new wxComboBox(hamlibBox, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(140, -1), 0, NULL, wxCB_DROPDOWN);
    gridSizerhl->Add(m_cbSerialRate, 0, static_cast<int>(wxALIGN_CENTER_VERTICAL), 0);

    gridSizerhl->Add(new wxStaticText(hamlibBox, wxID_ANY, _("Serial Handshake:"), wxDefaultPosition, wxDefaultSize, 0),
                      0, static_cast<int>(wxALIGN_CENTER_VERTICAL) | wxALIGN_RIGHT, 20);
    m_cbSerialHandshake = new wxComboBox(hamlibBox, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(140, -1), 0, NULL, wxCB_DROPDOWN | wxCB_READONLY);
    m_cbSerialHandshake->SetToolTip(_("Flow control on the Hamlib serial port; choose None for radios whose USB interface has no RTS/CTS lines"));
    // In the order of HamlibRigController::SERIAL_HANDSHAKE_VALUES.
    m_cbSerialHandshake->Append(_("Default"));
    m_cbSerialHandshake->Append(_("None"));
    m_cbSerialHandshake->Append(_("Hardware"));
    m_cbSerialHandshake->Append(wxT("XONXOFF"));
    gridSizerhl->Add(m_cbSerialHandshake, 0, static_cast<int>(wxALIGN_CENTER_VERTICAL), 0);

    gridSizerhl->Add(new wxStaticText(hamlibBox, wxID_ANY, _("PTT uses:"), wxDefaultPosition, wxDefaultSize, 0),
                      0, static_cast<int>(wxALIGN_CENTER_VERTICAL) | wxALIGN_RIGHT, 20);
    m_cbPttMethod = new wxComboBox(hamlibBox, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, 0, NULL, wxCB_DROPDOWN | wxCB_READONLY);
    m_cbPttMethod->SetSize(wxSize(140, -1));
    gridSizerhl->Add(m_cbPttMethod, 0, static_cast<int>(wxALIGN_CENTER_VERTICAL), 0);

    gridSizerhl->Add(new wxStaticText(hamlibBox, wxID_ANY, _("PTT Serial Device:"), wxDefaultPosition, wxDefaultSize, 0),
                      0, static_cast<int>(wxALIGN_CENTER_VERTICAL) | wxALIGN_RIGHT, 20);
    m_cbPttSerialPort = new wxComboBox(hamlibBox, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, 0, NULL, wxCB_DROPDOWN);
    m_cbPttSerialPort->SetMinSize(wxSize(140, -1));
    gridSizerhl->Add(m_cbPttSerialPort, 0, static_cast<int>(wxEXPAND), 0);

    m_cbPttMethod->Append(wxT("CAT"));
    m_cbPttMethod->Append(wxT("RTS"));
    m_cbPttMethod->Append(wxT("DTR"));
    m_cbPttMethod->Append(_("None"));
    m_cbPttMethod->Append(_("CAT via Data port"));

    wxBoxSizer* forceRtsSizer = new wxBoxSizer(wxHORIZONTAL);
    m_ckForceRTSOn = new wxCheckBox(hamlibBox, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(-1, -1), 0);
    m_ckForceRTSOn->SetToolTip(_("Always assert RTS on the Hamlib serial port (e.g. to power a radio interface)"));
    forceRtsSizer->Add(m_ckForceRTSOn, 0, static_cast<int>(wxALIGN_CENTER_VERTICAL), 0);
    forceRtsSizer->Add(new wxStaticText(hamlibBox, wxID_ANY, _("Force RTS"), wxDefaultPosition, wxDefaultSize, 0),
                       0, static_cast<int>(wxALIGN_CENTER_VERTICAL) | wxLEFT, 5);
    gridSizerhl->Add(forceRtsSizer, 0, static_cast<int>(wxALIGN_CENTER_VERTICAL) | wxALIGN_RIGHT, 0);

    wxBoxSizer* forceDtrSizer = new wxBoxSizer(wxHORIZONTAL);
    m_ckForceDTROn = new wxCheckBox(hamlibBox, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(-1, -1), 0);
    m_ckForceDTROn->SetToolTip(_("Always assert DTR on the Hamlib serial port (e.g. to power a radio interface)"));
    forceDtrSizer->Add(m_ckForceDTROn, 0, static_cast<int>(wxALIGN_CENTER_VERTICAL) | wxLEFT, 10);
    forceDtrSizer->Add(new wxStaticText(hamlibBox, wxID_ANY, _("Force DTR"), wxDefaultPosition, wxDefaultSize, 0),
                       0, static_cast<int>(wxALIGN_CENTER_VERTICAL) | wxLEFT, 5);
    gridSizerhl->Add(forceDtrSizer, 0, static_cast<int>(wxALIGN_CENTER_VERTICAL), 0);

    sizerRadio->Add(sizerHamlib, 0, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), 5);

    // Serial port PTT
    wxStaticBox* serialSettingsBox = new wxStaticBox(m_radioTab, wxID_ANY, _("Serial Port Settings"));
    wxStaticBoxSizer* sizerSerialSettings = new wxStaticBoxSizer(serialSettingsBox, wxVERTICAL);
    m_sizerSerialPtt = sizerSerialSettings;
    sizerRadio->Add(sizerSerialSettings, 0, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), 5);

    wxStaticBox* pttBox = new wxStaticBox(serialSettingsBox, wxID_ANY, _("PTT Port"));
    wxStaticBoxSizer* sizerPttPort = new wxStaticBoxSizer(pttBox, wxVERTICAL);
    sizerSerialSettings->Add(sizerPttPort, 0, static_cast<int>(wxEXPAND), 5);

    wxGridSizer* gridSizer200 = new wxGridSizer(1, 2, 0, 0);

    m_staticTextSerialDevice = new wxStaticText(pttBox, wxID_ANY, _("Serial Device:  "), wxDefaultPosition, wxDefaultSize, 0);
    m_staticTextSerialDevice->Wrap(-1);
    gridSizer200->Add(m_staticTextSerialDevice, 1, wxALIGN_RIGHT|static_cast<int>(wxALIGN_CENTER_VERTICAL), 2);

    m_cbCtlDevicePath = new wxComboBox(pttBox, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, 0, NULL, wxCB_DROPDOWN);
    m_cbCtlDevicePath->SetMinSize(wxSize(140, -1));
    gridSizer200->Add(m_cbCtlDevicePath, 1, static_cast<int>(wxEXPAND), 2);

    sizerPttPort->Add(gridSizer200, 0, static_cast<int>(wxEXPAND), 1);

    wxGridSizer* gridSizer17radio = new wxGridSizer(2, 2, 0, 0);

    m_rbUseDTR = new wxRadioButton(pttBox, wxID_ANY, _("Use DTR"), wxDefaultPosition, wxSize(-1,-1), wxRB_GROUP);
    m_rbUseDTR->SetToolTip(_("Toggle DTR line for PTT"));
    m_rbUseDTR->SetValue(1);
    gridSizer17radio->Add(m_rbUseDTR, 0, wxALIGN_CENTER|static_cast<int>(wxALIGN_CENTER_VERTICAL), 2);

    m_rbUseRTS = new wxRadioButton(pttBox, wxID_ANY, _("Use RTS"), wxDefaultPosition, wxSize(-1,-1), 0);
    m_rbUseRTS->SetToolTip(_("Toggle the RTS pin for PTT"));
    m_rbUseRTS->SetValue(1);
    gridSizer17radio->Add(m_rbUseRTS, 0, wxALIGN_CENTER, 2);

    m_ckDTRPos = new wxCheckBox(pttBox, wxID_ANY, _("DTR = +V"), wxDefaultPosition, wxSize(-1,-1), 0);
    m_ckDTRPos->SetToolTip(_("Set Polarity of the DTR line"));
    m_ckDTRPos->SetValue(false);
    gridSizer17radio->Add(m_ckDTRPos, 0, wxALIGN_CENTER, 2);

    m_ckRTSPos = new wxCheckBox(pttBox, wxID_ANY, _("RTS = +V"), wxDefaultPosition, wxSize(-1,-1), 0);
    m_ckRTSPos->SetValue(false);
    m_ckRTSPos->SetToolTip(_("Set Polarity of the RTS line"));
    gridSizer17radio->Add(m_ckRTSPos, 0, wxALIGN_CENTER, 2);

    sizerPttPort->Add(gridSizer17radio, 0, static_cast<int>(wxEXPAND), 2);

    m_rbUseDTR->MoveBeforeInTabOrder(m_rbUseRTS);
    m_rbUseRTS->MoveBeforeInTabOrder(m_ckDTRPos);
    m_ckDTRPos->MoveBeforeInTabOrder(m_ckRTSPos);


    // CM108 GPIO PTT: keys the radio through a pin of the USB sound
    // interface (as many radio interfaces with C-Media sound chips do).
    wxStaticBox* cm108Box = new wxStaticBox(m_radioTab, wxID_ANY, _("CM108 PTT Settings"));
    wxStaticBoxSizer* cm108BoxSizer = new wxStaticBoxSizer(cm108Box, wxHORIZONTAL);
    m_sizerCm108 = cm108BoxSizer;

    cm108BoxSizer->Add(new wxStaticText(cm108Box, wxID_ANY, _("Device:"), wxDefaultPosition, wxDefaultSize, 0),
                      0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);
    m_cbCm108Device = new wxComboBox(cm108Box, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, 0, NULL, wxCB_DROPDOWN | wxCB_READONLY);
    m_cbCm108Device->SetMinSize(wxSize(220, -1));
    m_cbCm108Device->SetToolTip(_("The USB sound interface that the radio's PTT line is wired to"));
    m_cm108DeviceList = std::make_unique<Cm108DeviceList>(m_cbCm108Device);
    cm108BoxSizer->Add(m_cbCm108Device, 1, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);

    m_btnCm108Refresh = new wxButton(cm108Box, wxID_ANY, _("Refresh"), wxDefaultPosition, wxDefaultSize, 0);
    m_btnCm108Refresh->SetToolTip(_("Look again for USB sound interfaces (e.g. after plugging one in)"));
    cm108BoxSizer->Add(m_btnCm108Refresh, 0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);

    cm108BoxSizer->Add(new wxStaticText(cm108Box, wxID_ANY, _("GPIO:"), wxDefaultPosition, wxDefaultSize, 0),
                      0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);
    m_cbCm108Gpio = new wxComboBox(cm108Box, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, 0, NULL, wxCB_DROPDOWN | wxCB_READONLY);
    for (int gpio = Cm108PttController::MIN_GPIO; gpio <= Cm108PttController::MAX_GPIO; gpio++)
    {
        m_cbCm108Gpio->Append(wxString::Format(wxT("GPIO%d"), gpio));
    }
    m_cbCm108Gpio->SetToolTip(_("The pin wired to the radio's PTT line (GPIO3 on most interfaces)"));
    cm108BoxSizer->Add(m_cbCm108Gpio, 0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);
    sizerRadio->Add(cm108BoxSizer, 0, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), 5);

#if defined(WIN32)
    wxStaticBox* omniRigBox = new wxStaticBox(m_radioTab, wxID_ANY, _("OmniRig Settings"));
    wxStaticBoxSizer* omniRigBoxSizer = new wxStaticBoxSizer(omniRigBox, wxHORIZONTAL);
    m_sizerOmniRig = omniRigBoxSizer;

    omniRigBoxSizer->Add(new wxStaticText(omniRigBox, wxID_ANY, _("Rig ID:"), wxDefaultPosition, wxDefaultSize, 0),
                      0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);
    m_cbOmniRigRigId = new wxComboBox(omniRigBox, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(50, -1), 0, NULL, wxCB_DROPDOWN | wxCB_READONLY);
    m_cbOmniRigRigId->Append("1");
    m_cbOmniRigRigId->Append("2");
    omniRigBoxSizer->Add(m_cbOmniRigRigId, 0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);
    sizerRadio->Add(omniRigBoxSizer, 0, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), 5);
#endif

    // TCI (Transceiver Control Interface): frequency, mode and PTT through
    // the TCI server of SDR software.
    wxStaticBox* tciBox = new wxStaticBox(m_radioTab, wxID_ANY, _("TCI Settings"));
    wxStaticBoxSizer* tciBoxSizer = new wxStaticBoxSizer(tciBox, wxVERTICAL);
    m_sizerTci = tciBoxSizer;
    wxBoxSizer* tciServerSizer = new wxBoxSizer(wxHORIZONTAL);

    tciServerSizer->Add(new wxStaticText(tciBox, wxID_ANY, _("Host:"), wxDefaultPosition, wxDefaultSize, 0),
                      0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);
    m_tcTciHost = new wxTextCtrl(tciBox, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(140, -1), 0);
    m_tcTciHost->SetToolTip(_("Host name or IP address of the computer running the TCI server"));
    tciServerSizer->Add(m_tcTciHost, 0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);

    tciServerSizer->Add(new wxStaticText(tciBox, wxID_ANY, _("Port:"), wxDefaultPosition, wxDefaultSize, 0),
                      0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);
    m_tcTciPort = new wxTextCtrl(tciBox, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(70, -1), 0, wxTextValidator(wxFILTER_DIGITS));
    tciServerSizer->Add(m_tcTciPort, 0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);

    tciServerSizer->Add(new wxStaticText(tciBox, wxID_ANY, _("Transceiver:"), wxDefaultPosition, wxDefaultSize, 0),
                      0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);
    m_cbTciTrx = new wxComboBox(tciBox, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(50, -1), 0, NULL, wxCB_DROPDOWN | wxCB_READONLY);
    m_cbTciTrx->SetToolTip(_("Which of the TCI server's transceivers (receivers) to control"));
    tciServerSizer->Add(m_cbTciTrx, 0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);
    tciBoxSizer->Add(tciServerSizer, 0, static_cast<int>(wxEXPAND), 0);

    wxBoxSizer* tciTestSizer = new wxBoxSizer(wxHORIZONTAL);
    m_buttonTestTci = new wxButton(tciBox, wxID_ANY, _("Test Connection"), wxDefaultPosition, wxDefaultSize, 0);
    tciTestSizer->Add(m_buttonTestTci, 0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);
    m_stTciStatus = new wxStaticText(tciBox, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxST_NO_AUTORESIZE | wxST_ELLIPSIZE_END);
    tciTestSizer->Add(m_stTciStatus, 1, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);
    tciBoxSizer->Add(tciTestSizer, 0, static_cast<int>(wxEXPAND), 0);

    // Lists the transceivers as well.
    m_tciTest = std::make_unique<TciServerTest>(this,
        TciServerTest::Controls { m_tcTciHost, m_tcTciPort, m_cbTciTrx, m_buttonTestTci, m_stTciStatus },
        [this]() {
            isTesting_ = m_tciTest->running();
            updateRadioControlState();
            updateTciAudioServer_();
        });
    sizerRadio->Add(tciBoxSizer, 0, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), 5);

    // PTT input (e.g. a foot switch), which goes with any of the above.
    wxStaticBox* pttInBox = new wxStaticBox(m_radioTab, wxID_ANY, _("PTT In"));
    wxStaticBoxSizer* pttInBoxSizer = new wxStaticBoxSizer(pttInBox, wxVERTICAL);
    sizerRadio->Add(pttInBoxSizer, 0, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), 5);

    wxGridSizer* gridSizerPttIn = new wxGridSizer(2, 3, 0, 0);

    m_ckUsePTTInput = new wxCheckBox(pttInBox, wxID_ANY, _("Enable PTT Input"), wxDefaultPosition, wxSize(-1,-1), 0);
    m_ckUsePTTInput->SetValue(false);
    gridSizerPttIn->Add(m_ckUsePTTInput, 1, wxALIGN_CENTER|static_cast<int>(wxALIGN_CENTER_VERTICAL), 2);

    m_pttInSerialDeviceLabel = new wxStaticText(pttInBox, wxID_ANY, _("Serial Device:  "), wxDefaultPosition, wxDefaultSize, 0);
    m_pttInSerialDeviceLabel->Wrap(-1);
    gridSizerPttIn->Add(m_pttInSerialDeviceLabel, 1, wxALIGN_RIGHT|static_cast<int>(wxALIGN_CENTER_VERTICAL), 2);

    m_cbCtlDevicePathPttIn = new wxComboBox(pttInBox, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, 0, NULL, wxCB_DROPDOWN);
    m_cbCtlDevicePathPttIn->SetMinSize(wxSize(140, -1));
    gridSizerPttIn->Add(m_cbCtlDevicePathPttIn, 1, static_cast<int>(wxEXPAND), 2);

    gridSizerPttIn->AddSpacer(1);

    m_ckCTSPos = new wxCheckBox(pttInBox, wxID_ANY, _("CTS = +V"), wxDefaultPosition, wxSize(-1,-1), 0);
    m_ckCTSPos->SetValue(false);
    m_ckCTSPos->SetToolTip(_("Set Polarity of the CTS line"));
    gridSizerPttIn->Add(m_ckCTSPos, 1, wxALIGN_CENTER, 5);

    pttInBoxSizer->Add(gridSizerPttIn, 0, static_cast<int>(wxEXPAND), 5);

    // Test PTT button
    wxBoxSizer* testButtonSizer = new wxBoxSizer(wxVERTICAL);
    m_buttonTestPTT = new wxButton(m_radioTab, wxID_ANY, _("Test PTT"), wxDefaultPosition, wxDefaultSize, 0);
    testButtonSizer->Add(m_buttonTestPTT, 0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_HORIZONTAL), 5);
    sizerRadio->Add(testButtonSizer, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);

    m_radioTab->SetSizer(sizerRadio);

    // Reporting tab
    wxBoxSizer* sizerReporting = new wxBoxSizer(wxVERTICAL);
     
    //----------------------------------------------------------
    // Reporting Options 
    //----------------------------------------------------------

    wxStaticBoxSizer* sbSizerReportingRows;
    wxBoxSizer* sbSizerReportingGeneral = new wxBoxSizer(wxHORIZONTAL);
    
    wxStaticBox* sbReporting = new wxStaticBox(m_reportingTab, wxID_ANY, _("Reporting"));
    
    sbSizerReportingRows = new wxStaticBoxSizer(sbReporting, wxVERTICAL);
    m_ckboxReportingEnable = new wxCheckBox(sbReporting, wxID_ANY, _("Enable Reporting"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    sbSizerReportingGeneral->Add(m_ckboxReportingEnable, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    
    wxStaticText* labelPskCallsign = new wxStaticText(sbReporting, wxID_ANY, _("Callsign:"), wxDefaultPosition, wxDefaultSize, 0);
    sbSizerReportingGeneral->Add(labelPskCallsign, 0,  static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    
    m_txt_callsign = new wxTextCtrl(sbReporting, wxID_ANY,  wxEmptyString, wxDefaultPosition, wxSize(180,-1), 0, CallsignEntry::Validator());
    m_txt_callsign->SetMaxLength(REPORTING_CALLSIGN_MAX_LENGTH);
    sbSizerReportingGeneral->Add(m_txt_callsign, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    m_txt_callsign->Bind(wxEVT_TEXT, [this](wxCommandEvent& event) {
        CallsignEntry::ShowValidity(m_txt_callsign);
        event.Skip();
    });
    
    wxStaticText* labelPskGridSquare = new wxStaticText(sbReporting, wxID_ANY, _("Grid Square/Locator:"), wxDefaultPosition, wxDefaultSize, 0);
    sbSizerReportingGeneral->Add(labelPskGridSquare, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    
    m_txt_grid_square = new wxTextCtrl(sbReporting, wxID_ANY,  wxEmptyString, wxDefaultPosition, wxSize(180,-1), 0, wxTextValidator(wxFILTER_ALPHANUMERIC));
    sbSizerReportingGeneral->Add(m_txt_grid_square, 0,  static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    m_txt_grid_square->Bind(wxEVT_TEXT, [this](wxCommandEvent& event) {
        ShowGridSquareValidity(m_txt_grid_square);
        event.Skip();
    });
    
    sbSizerReportingRows->Add(sbSizerReportingGeneral, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);
    
    wxBoxSizer* sbSizerReportingManualFrequency = new wxBoxSizer(wxHORIZONTAL);
    m_ckboxManualFrequencyReporting = new wxCheckBox(sbReporting, wxID_ANY, _("Manual Frequency Reporting"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    sbSizerReportingManualFrequency->Add(m_ckboxManualFrequencyReporting, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);
    sbSizerReportingRows->Add(sbSizerReportingManualFrequency, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);
    
    // PSK Reporter options
    wxBoxSizer* sbSizerReportingPSK = new wxBoxSizer(wxHORIZONTAL);
    m_ckboxPskReporterEnable = new wxCheckBox(sbReporting, wxID_ANY, _("Report to PSK Reporter"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    sbSizerReportingPSK->Add(m_ckboxPskReporterEnable, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    sbSizerReportingRows->Add(sbSizerReportingPSK, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);
    
    // FreeDV Reporter options
    wxBoxSizer* sbSizerReportingFreeDV = new wxBoxSizer(wxHORIZONTAL);
    m_ckboxFreeDVReporterEnable = new wxCheckBox(sbReporting, wxID_ANY, _("Report to FreeDV Reporter"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    sbSizerReportingFreeDV->Add(m_ckboxFreeDVReporterEnable, 0,  static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    sbSizerReportingRows->Add(sbSizerReportingFreeDV, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);
    
    // UDP reporting options
    wxBoxSizer* sbSizerReportingUDP = new wxBoxSizer(wxHORIZONTAL);
    m_ckboxUDPReportingEnable = new wxCheckBox(sbReporting, wxID_ANY, _("Enable QSO Logging"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    m_ckboxUDPReportingEnable->SetToolTip(_("Enables QSO logging using the WSJT-X support in your preferred logging program."));
    sbSizerReportingUDP->Add(m_ckboxUDPReportingEnable, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    wxStaticText* labelUDPHostName = new wxStaticText(sbReporting, wxID_ANY, _("IP Address:"), wxDefaultPosition, wxDefaultSize, 0);
    sbSizerReportingUDP->Add(labelUDPHostName, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    m_udpHostname = new wxTextCtrl(sbReporting, wxID_ANY,  wxEmptyString, wxDefaultPosition, wxSize(150,-1), 0);
    sbSizerReportingUDP->Add(m_udpHostname, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    wxStaticText* labelUDPPort = new wxStaticText(sbReporting, wxID_ANY, _("Port:"), wxDefaultPosition, wxDefaultSize, 0);
    sbSizerReportingUDP->Add(labelUDPPort, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    m_udpPort = new wxTextCtrl(sbReporting, wxID_ANY,  wxEmptyString, wxDefaultPosition, wxSize(60,-1), 0);
    sbSizerReportingUDP->Add(m_udpPort, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    
    sbSizerReportingRows->Add(sbSizerReportingUDP, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);

    // UDP broadcast reporting options (UdpReporter)
    wxBoxSizer* sbSizerReportingUDPBroadcast = new wxBoxSizer(wxHORIZONTAL);
    m_ckboxUDPBroadcastEnable = new wxCheckBox(sbReporting, wxID_ANY, _("Enable UDP Broadcast"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    m_ckboxUDPBroadcastEnable->SetToolTip(_("Broadcasts received callsign/frequency data as JSON UDP datagrams (e.g. to a multicast group or a local listener)."));
    sbSizerReportingUDPBroadcast->Add(m_ckboxUDPBroadcastEnable, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    wxStaticText* labelUDPBroadcastAddr = new wxStaticText(sbReporting, wxID_ANY, _("IP Address:"), wxDefaultPosition, wxDefaultSize, 0);
    sbSizerReportingUDPBroadcast->Add(labelUDPBroadcastAddr, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    m_udpBroadcastAddress = new wxTextCtrl(sbReporting, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(150, -1), 0);
    sbSizerReportingUDPBroadcast->Add(m_udpBroadcastAddress, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    wxStaticText* labelUDPBroadcastPort = new wxStaticText(sbReporting, wxID_ANY, _("Port:"), wxDefaultPosition, wxDefaultSize, 0);
    sbSizerReportingUDPBroadcast->Add(labelUDPBroadcastPort, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    m_udpBroadcastPort = new wxTextCtrl(sbReporting, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(60, -1), 0);
    sbSizerReportingUDPBroadcast->Add(m_udpBroadcastPort, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    sbSizerReportingRows->Add(sbSizerReportingUDPBroadcast, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);

    // CSV log file path
    wxBoxSizer* sbSizerCsvLog = new wxBoxSizer(wxHORIZONTAL);
    wxStaticText* labelCsvLogPath = new wxStaticText(sbReporting, wxID_ANY, _("Stations Heard Log File:"), wxDefaultPosition, wxDefaultSize, 0);
    sbSizerCsvLog->Add(labelCsvLogPath, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    m_txtCtrlCsvLogFilePath = new wxTextCtrl(sbReporting, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(200, -1), 0);
    sbSizerCsvLog->Add(m_txtCtrlCsvLogFilePath, 1, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    m_buttonChooseCsvLogFilePath = new wxButton(sbReporting, wxID_ANY, _("Choose"), wxDefaultPosition, wxSize(-1, -1), 0);
    m_buttonChooseCsvLogFilePath->SetMinSize(wxSize(120, -1));
    sbSizerCsvLog->Add(m_buttonChooseCsvLogFilePath, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    sbSizerReportingRows->Add(sbSizerCsvLog, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);

    sizerReporting->Add(sbSizerReportingRows, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);
    
    // FreeDV Reporter options that don't depend on Reporting checkboxes
    wxStaticBox* sbReportingFreeDV = new wxStaticBox(m_reportingTab, wxID_ANY, _("FreeDV Reporter"));
    wxStaticBoxSizer* sbSizerReportingFreeDVNoCall = new wxStaticBoxSizer(sbReportingFreeDV, wxHORIZONTAL);

    wxStaticText* labelFreeDVHostName = new wxStaticText(sbReportingFreeDV, wxID_ANY, _("Hostname:"), wxDefaultPosition, wxDefaultSize, 0);
    m_freedvReporterHostname = new wxTextCtrl(sbReportingFreeDV, wxID_ANY,  wxEmptyString, wxDefaultPosition, wxSize(250, -1), 0);
    sbSizerReportingFreeDVNoCall->Add(labelFreeDVHostName, 0,  static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    sbSizerReportingFreeDVNoCall->Add(m_freedvReporterHostname, 0,  static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_ckboxFreeDVReporterUseTls = new wxCheckBox(sbReportingFreeDV, wxID_ANY, _("Secure Connection"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    sbSizerReportingFreeDVNoCall->Add(m_ckboxFreeDVReporterUseTls, 0,  static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_useMetricDistances = new wxCheckBox(sbReportingFreeDV, wxID_ANY, _("Distances in km"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    sbSizerReportingFreeDVNoCall->Add(m_useMetricDistances, 0,  static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_useCardinalDirections = new wxCheckBox(sbReportingFreeDV, wxID_ANY, _("Show cardinal directions"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    sbSizerReportingFreeDVNoCall->Add(m_useCardinalDirections, 0,  static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_ckboxFreeDVReporterForceReceiveOnly = new wxCheckBox(sbReportingFreeDV, wxID_ANY, _("Force RX Only reporting"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    sbSizerReportingFreeDVNoCall->Add(m_ckboxFreeDVReporterForceReceiveOnly, 0,  static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    
    sizerReporting->Add(sbSizerReportingFreeDVNoCall, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);

    // Callsign list settings
    wxStaticBoxSizer* sbSizer_callsign_list;
    wxStaticBox* sb_callsignList = new wxStaticBox(m_reportingTab, wxID_ANY, _("Callsign List"));
    sbSizer_callsign_list = new wxStaticBoxSizer(sb_callsignList, wxHORIZONTAL);
    m_ckbox_use_utc_time = new wxCheckBox(sb_callsignList, wxID_ANY, _("Use UTC Time"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    sbSizer_callsign_list->Add(m_ckbox_use_utc_time, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    
    sizerReporting->Add(sbSizer_callsign_list,0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);
    
    m_reportingTab->SetSizer(sizerReporting);
    
    // Rig Control tab
    wxBoxSizer* sizerRigControl = new wxBoxSizer(wxVERTICAL);
    
    //------------------------------
    // Rig Control options
    //------------------------------
    
    wxStaticBoxSizer* sbSizer_ptt;
    wxStaticBox *sb_ptt = new wxStaticBox(m_rigControlTab, wxID_ANY, _("PTT Options"));
    sbSizer_ptt = new wxStaticBoxSizer(sb_ptt, wxVERTICAL);
    
    wxSizer* pttKeySizer = new wxBoxSizer(wxHORIZONTAL);
    m_ckboxEnableSpacebarForPTT = new wxCheckBox(sb_ptt, wxID_ANY, _("Enable key for PTT:"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    pttKeySizer->Add(m_ckboxEnableSpacebarForPTT, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_txtPTTKeyName = new wxTextCtrl(sb_ptt, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(120, -1), wxTE_READONLY | wxTE_PROCESS_ENTER);
    m_txtPTTKeyName->SetToolTip(_("The key currently assigned to PTT."));
    pttKeySizer->Add(m_txtPTTKeyName, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_btnSetPTTKey = new wxButton(sb_ptt, wxID_ANY, _("Change..."), wxDefaultPosition, wxDefaultSize);
    pttKeySizer->Add(m_btnSetPTTKey, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    sbSizer_ptt->Add(pttKeySizer, 0, static_cast<int>(wxALL), 0);

    m_ckboxPTTMomentaryMode = new wxCheckBox(sb_ptt, wxID_ANY, _("Momentary PTT (hold key to transmit)"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    m_ckboxPTTMomentaryMode->SetToolTip(_("When enabled, you must hold the PTT button or key to keep transmitting. Releasing it returns to receive."));
    sbSizer_ptt->Add(m_ckboxPTTMomentaryMode, 0, static_cast<int>(wxALL), 5);

    wxSizer* txRxDelaySizer = new wxBoxSizer(wxHORIZONTAL);

    auto txRxDelayLabel = new wxStaticText(sb_ptt, wxID_ANY, _("TX/RX Delay (milliseconds): "));
    txRxDelaySizer->Add(txRxDelayLabel, 0, static_cast<int>(wxALL) | wxALIGN_LEFT | wxALIGN_CENTER_VERTICAL, 5);

    m_txtTxRxDelayMilliseconds = new wxTextCtrl(sb_ptt, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(80,-1), 0, wxTextValidator(wxFILTER_DIGITS));
    m_txtTxRxDelayMilliseconds->SetToolTip(_("The amount of time to wait between toggling PTT and stopping/starting TX audio in milliseconds."));
    txRxDelaySizer->Add(m_txtTxRxDelayMilliseconds, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    sbSizer_ptt->Add(txRxDelaySizer, 0, static_cast<int>(wxALL), 0);

    wxSizer* totTimerSizer = new wxBoxSizer(wxHORIZONTAL);

    m_ckboxTOTTimerEnabled = new wxCheckBox(sb_ptt, wxID_ANY, _("Enable Time-Out Timer (TOT):"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    m_ckboxTOTTimerEnabled->SetToolTip(_("When enabled, FreeDV will automatically stop transmitting after the configured time period has elapsed."));
    totTimerSizer->Add(m_ckboxTOTTimerEnabled, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_txtTOTTimerSecs = new wxTextCtrl(sb_ptt, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(80, -1), 0, wxTextValidator(wxFILTER_DIGITS));
    m_txtTOTTimerSecs->SetToolTip(_("The number of seconds FreeDV will transmit before automatically dropping back to receive."));
    totTimerSizer->Add(m_txtTOTTimerSecs, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    auto totTimerSecsLabel = new wxStaticText(sb_ptt, wxID_ANY, _("seconds"));
    totTimerSizer->Add(totTimerSecsLabel, 0, static_cast<int>(wxALL) | wxALIGN_LEFT | wxALIGN_CENTER_VERTICAL, 5);

    sbSizer_ptt->Add(totTimerSizer, 0, static_cast<int>(wxALL), 0);

    m_ckboxTOTTimerEnabled->Connect(wxEVT_CHECKBOX, wxCommandEventHandler(OptionsDlg::OnTOTTimerEnable), NULL, this);

    sizerRigControl->Add(sbSizer_ptt,0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);
    
    wxStaticBoxSizer* sbSizer_hamlib;
    wxStaticBox *sb_hamlib = new wxStaticBox(m_rigControlTab, wxID_ANY, _("Frequency/Mode Control Options"));
    sbSizer_hamlib = new wxStaticBoxSizer(sb_hamlib, wxVERTICAL);
    
    wxSizer* freqModeSizer = new wxBoxSizer(wxHORIZONTAL);
    m_ckboxEnableFreqModeChanges = new wxRadioButton(sb_hamlib, wxID_ANY, _("Enable frequency and mode changes"), wxDefaultPosition, wxDefaultSize, wxRB_GROUP);
    freqModeSizer->Add(m_ckboxEnableFreqModeChanges, 0, static_cast<int>(wxALL) | wxALIGN_LEFT, 5);
    
    m_ckboxEnableFreqChangesOnly = new wxRadioButton(sb_hamlib, wxID_ANY, _("Enable frequency changes only"), wxDefaultPosition, wxDefaultSize);
    freqModeSizer->Add(m_ckboxEnableFreqChangesOnly, 0, static_cast<int>(wxALL) | wxALIGN_LEFT, 5);
    
    m_ckboxNoFreqModeChanges = new wxRadioButton(sb_hamlib, wxID_ANY, _("No frequency or mode changes"), wxDefaultPosition, wxDefaultSize);
    freqModeSizer->Add(m_ckboxNoFreqModeChanges, 0, static_cast<int>(wxALL) | wxALIGN_LEFT, 5);
    
    sbSizer_hamlib->Add(freqModeSizer, 0, static_cast<int>(wxALL) | wxALIGN_LEFT, 5);
    
    m_ckboxUseAnalogModes = new wxCheckBox(sb_hamlib, wxID_ANY, _("Use USB instead of DIGU"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    sbSizer_hamlib->Add(m_ckboxUseAnalogModes, 0, static_cast<int>(wxALL) | wxALIGN_LEFT, 5);

    m_ckboxSaveRestoreFrequency = new wxCheckBox(sb_hamlib, wxID_ANY, _("Save and restore the frequency on start and stop"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    m_ckboxSaveRestoreFrequency->SetToolTip(_("When checked, Start sets the radio to the frequency FreeDV last used, and Stop returns the radio to the frequency and mode it had before Start. When unchecked, FreeDV shows the radio's current frequency on Start and leaves the radio where it is on Stop."));
    sbSizer_hamlib->Add(m_ckboxSaveRestoreFrequency, 0, static_cast<int>(wxALL) | wxALIGN_LEFT, 5);
    
    m_ckboxFrequencyEntryAsKHz = new wxCheckBox(sb_hamlib, wxID_ANY, _("Frequency entry in kHz"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    sbSizer_hamlib->Add(m_ckboxFrequencyEntryAsKHz, 0, static_cast<int>(wxALL) | wxALIGN_LEFT, 5);

    // Dial or centre (display only), on its own row.
    wxSizer* freqDisplaySizer = new wxBoxSizer(wxHORIZONTAL);
    wxString freqDisplayTip = _("Center shows and takes frequencies as the center of the signal, 1.5kHz above the USB dial, including in FreeDV Reporter's Frequency column. Analog mode always shows the dial. Only the display changes: the radio, FreeDV Reporter, PSK Reporter and logs still use the dial frequency.");
    wxStaticText* labelFreqDisplay = new wxStaticText(sb_hamlib, wxID_ANY, _("Show frequencies as:"), wxDefaultPosition, wxDefaultSize, 0);
    labelFreqDisplay->SetToolTip(freqDisplayTip);
    freqDisplaySizer->Add(labelFreqDisplay, 0, static_cast<int>(wxLEFT) | static_cast<int>(wxTOP) | static_cast<int>(wxBOTTOM) | wxALIGN_CENTER_VERTICAL, 5);
    freqDisplaySizer->AddSpacer(15);
    m_rbFrequencyDial = new wxRadioButton(sb_hamlib, wxID_ANY, _("Dial"), wxDefaultPosition, wxDefaultSize, wxRB_GROUP);
    m_rbFrequencyDial->SetToolTip(freqDisplayTip);
    freqDisplaySizer->Add(m_rbFrequencyDial, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    m_rbFrequencyCentre = new wxRadioButton(sb_hamlib, wxID_ANY, _("Center"), wxDefaultPosition, wxDefaultSize);
    m_rbFrequencyCentre->SetToolTip(freqDisplayTip);
    freqDisplaySizer->Add(m_rbFrequencyCentre, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    sbSizer_hamlib->Add(freqDisplaySizer, 0, static_cast<int>(wxALL) | wxALIGN_LEFT, 0);

    sizerRigControl->Add(sbSizer_hamlib,0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);
    sizerRigControl->Add(
        addRunningNote_(m_rigControlTab, _("FreeDV is running: frequency/mode control changes reconnect to the radio when applied."), "runningNoteRigControl"),
        0, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), RUNNING_NOTE_BORDER);
    
    wxStaticBoxSizer* sbSizer_freqList;
    wxStaticBox *sb_freqList = new wxStaticBox(m_rigControlTab, wxID_ANY, _("Predefined Frequencies"));
    sbSizer_freqList = new wxStaticBoxSizer(sb_freqList, wxVERTICAL);
    
    wxGridBagSizer* gridSizer = new wxGridBagSizer(5, 5);
    
    m_freqList = new wxListBox(sb_freqList, wxID_ANY, wxDefaultPosition, wxSize(350,150), 0, NULL, wxLB_SINGLE | wxLB_NEEDED_SB);
    gridSizer->Add(m_freqList, wxGBPosition(0, 0), wxGBSpan(1, 2), static_cast<int>(wxEXPAND));

    // Add and Remove stacked at the top beside the list, rather than spread
    // over its height.
    const int FREQ_LIST_BUTTON_WIDTH = 100; 
    const int FREQ_LIST_BUTTON_HEIGHT = -1;
    wxBoxSizer* freqListButtons = new wxBoxSizer(wxVERTICAL);
    m_freqListAdd = new wxButton(sb_freqList, wxID_ANY, _("Add"), wxDefaultPosition, wxSize(FREQ_LIST_BUTTON_WIDTH,FREQ_LIST_BUTTON_HEIGHT), 0);
    freqListButtons->Add(m_freqListAdd, 0, static_cast<int>(wxEXPAND) | wxBOTTOM, 5);
    m_freqListRemove = new wxButton(sb_freqList, wxID_ANY, _("Remove"), wxDefaultPosition, wxSize(FREQ_LIST_BUTTON_WIDTH,FREQ_LIST_BUTTON_HEIGHT), 0);
    freqListButtons->Add(m_freqListRemove, 0, static_cast<int>(wxEXPAND));
    gridSizer->Add(freqListButtons, wxGBPosition(0, 2), wxDefaultSpan, wxALIGN_TOP);
    
    if (wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz)
    {
        m_labelEnterFreq = new wxStaticText(sb_freqList, wxID_ANY, _("Enter frequency (kHz):"), wxDefaultPosition, wxDefaultSize, 0);
    }
    else
    {
        m_labelEnterFreq = new wxStaticText(sb_freqList, wxID_ANY, _("Enter frequency (MHz):"), wxDefaultPosition, wxDefaultSize, 0);
    }
    gridSizer->Add(m_labelEnterFreq, wxGBPosition(1, 0), wxDefaultSpan, wxALIGN_CENTER_VERTICAL);
    
    m_txtCtrlNewFrequency = new wxTextCtrl(sb_freqList, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, 0);
    gridSizer->Add(m_txtCtrlNewFrequency, wxGBPosition(1, 1), wxGBSpan(1, 2), static_cast<int>(wxEXPAND));
    
    sbSizer_freqList->Add(gridSizer, 0, static_cast<int>(wxALL), 5);
    
    sizerRigControl->Add(sbSizer_freqList,0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);
    
    m_rigControlTab->SetSizer(sizerRigControl);
        
    // Display tab
    wxBoxSizer* sizerDisplay = new wxBoxSizer(wxVERTICAL);
    
    //----------------------------------------------------------
    // Waterfall color 
    //----------------------------------------------------------
    wxStaticBox* sb_waterfall = new wxStaticBox(m_displayTab, wxID_ANY, _("Waterfall Style"));
    wxStaticBoxSizer* sbSizer_waterfallColor =  new wxStaticBoxSizer(sb_waterfall, wxHORIZONTAL);
    
    m_waterfallColorScheme1 = new wxRadioButton(sb_waterfall, wxID_ANY, _("Multicolor"), wxDefaultPosition, wxDefaultSize, wxRB_GROUP);
    sbSizer_waterfallColor->Add(m_waterfallColorScheme1, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    m_waterfallColorScheme2 = new wxRadioButton(sb_waterfall, wxID_ANY, _("Black && White"), wxDefaultPosition, wxDefaultSize);
    sbSizer_waterfallColor->Add(m_waterfallColorScheme2, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    m_waterfallColorScheme3 = new wxRadioButton(sb_waterfall, wxID_ANY, _("Blue Tint"), wxDefaultPosition, wxDefaultSize);
    sbSizer_waterfallColor->Add(m_waterfallColorScheme3, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    
    sizerDisplay->Add(sbSizer_waterfallColor, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);

    //----------------------------------------------------------
    // FreeDV Reporter colors
    //----------------------------------------------------------
    wxStaticBox* sb_reporterColor = new wxStaticBox(m_displayTab, wxID_ANY, _("FreeDV Reporter colors"));
    wxStaticBoxSizer* sbSizer_reporterColor =  new wxStaticBoxSizer(sb_reporterColor, wxVERTICAL);

    wxFlexGridSizer* reporterColorSizer = new wxFlexGridSizer(5, wxSize(5, 5));

    // TX colors
    wxStaticText* labelReporterTxStation = new wxStaticText(sb_reporterColor, wxID_ANY, _("TX Stations:"), wxDefaultPosition, wxDefaultSize, 0);
    reporterColorSizer->Add(labelReporterTxStation, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    wxStaticText* labelReporterTxBackgroundColor = new wxStaticText(sb_reporterColor, wxID_ANY, _("Background"), wxDefaultPosition, wxDefaultSize, 0);
    reporterColorSizer->Add(labelReporterTxBackgroundColor, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_freedvReporterTxBackgroundColor = new wxColourPickerCtrl(sb_reporterColor, wxID_ANY);
    reporterColorSizer->Add(m_freedvReporterTxBackgroundColor, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    
    wxStaticText* labelReporterTxForegroundColor = new wxStaticText(sb_reporterColor, wxID_ANY, _("Foreground"), wxDefaultPosition, wxDefaultSize, 0);
    reporterColorSizer->Add(labelReporterTxForegroundColor, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_freedvReporterTxForegroundColor = new wxColourPickerCtrl(sb_reporterColor, wxID_ANY);
    reporterColorSizer->Add(m_freedvReporterTxForegroundColor, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    // RX colors
    wxStaticText* labelReporterRxStation = new wxStaticText(sb_reporterColor, wxID_ANY, _("RX Stations:"), wxDefaultPosition, wxDefaultSize, 0);
    reporterColorSizer->Add(labelReporterRxStation, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    wxStaticText* labelReporterRxBackgroundColor = new wxStaticText(sb_reporterColor, wxID_ANY, _("Background"), wxDefaultPosition, wxDefaultSize, 0);
    reporterColorSizer->Add(labelReporterRxBackgroundColor, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_freedvReporterRxBackgroundColor = new wxColourPickerCtrl(sb_reporterColor, wxID_ANY);
    reporterColorSizer->Add(m_freedvReporterRxBackgroundColor, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    
    wxStaticText* labelReporterRxForegroundColor = new wxStaticText(sb_reporterColor, wxID_ANY, _("Foreground"), wxDefaultPosition, wxDefaultSize, 0);
    reporterColorSizer->Add(labelReporterRxForegroundColor, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_freedvReporterRxForegroundColor = new wxColourPickerCtrl(sb_reporterColor, wxID_ANY);
    reporterColorSizer->Add(m_freedvReporterRxForegroundColor, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    // Message colors
    wxStaticText* labelReporterMsgStation = new wxStaticText(sb_reporterColor, wxID_ANY, _("Message updates:"), wxDefaultPosition, wxDefaultSize, 0);
    reporterColorSizer->Add(labelReporterMsgStation, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    wxStaticText* labelReporterMsgBackgroundColor = new wxStaticText(sb_reporterColor, wxID_ANY, _("Background"), wxDefaultPosition, wxDefaultSize, 0);
    reporterColorSizer->Add(labelReporterMsgBackgroundColor, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_freedvReporterMsgBackgroundColor = new wxColourPickerCtrl(sb_reporterColor, wxID_ANY);
    reporterColorSizer->Add(m_freedvReporterMsgBackgroundColor, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    
    wxStaticText* labelReporterMsgForegroundColor = new wxStaticText(sb_reporterColor, wxID_ANY, _("Foreground"), wxDefaultPosition, wxDefaultSize, 0);
    reporterColorSizer->Add(labelReporterMsgForegroundColor, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_freedvReporterMsgForegroundColor = new wxColourPickerCtrl(sb_reporterColor, wxID_ANY);
    reporterColorSizer->Add(m_freedvReporterMsgForegroundColor, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    sbSizer_reporterColor->Add(reporterColorSizer, 0, static_cast<int>(wxALL), 5);

    sizerDisplay->Add(sbSizer_reporterColor, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);
    
    // Plot settings
    wxStaticBox* sb_PlotSettings = new wxStaticBox(m_displayTab, wxID_ANY, _("Plot settings"));
    wxStaticBoxSizer* sbSizer_PlotSettings =  new wxStaticBoxSizer(sb_PlotSettings, wxVERTICAL);

    wxBoxSizer* spectrumPanelControlSizer = new wxBoxSizer(wxHORIZONTAL);
    
    wxStaticText* labelAveraging = new wxStaticText(sb_PlotSettings, wxID_ANY, _("Average spectrum plot across"), wxDefaultPosition, wxDefaultSize, 0);
    spectrumPanelControlSizer->Add(labelAveraging, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    
    wxString samplingChoices[] = {
        "1",
        "2",
        "3"
    };
    m_cbxNumSpectrumAveraging = new wxComboBox(sb_PlotSettings, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, 3, samplingChoices, wxCB_DROPDOWN | wxCB_READONLY);
    m_cbxNumSpectrumAveraging->SetSelection(wxGetApp().appConfiguration.currentSpectrumAveraging);
    spectrumPanelControlSizer->Add(m_cbxNumSpectrumAveraging, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    
    wxStaticText* labelSamples = new wxStaticText(sb_PlotSettings, wxID_ANY, _("sample(s)"), wxDefaultPosition, wxDefaultSize, 0);
    spectrumPanelControlSizer->Add(labelSamples, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    
    sbSizer_PlotSettings->Add(spectrumPanelControlSizer, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);
    sizerDisplay->Add(sbSizer_PlotSettings, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);

    m_displayTab->SetSizer(sizerDisplay);
    
    //----------------------------------------------------------------------
    // Receive Audio tab
    //----------------------------------------------------------------------
    {
        wxBoxSizer* sizerRxAudio = new wxBoxSizer(wxVERTICAL);
        sizerRxAudio->Add(
            addRunningNote_(m_rxAudioTab, _("FreeDV is running: changes on this page briefly restart the audio when applied."), "runningNoteRxAudio"),
            0, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), RUNNING_NOTE_BORDER);

        // SC1 In
        sizerRxAudio->Add(new wxStaticText(m_rxAudioTab, wxID_ANY, _("Input To Computer From Radio:")), 0, wxLEFT | wxTOP, 5);
        {
            wxBoxSizer* row = new wxBoxSizer(wxHORIZONTAL);
            m_lcSoundCard1InDevice = new wxListCtrl(m_rxAudioTab, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLC_REPORT | wxLC_HRULES | wxLC_VRULES | wxLC_SINGLE_SEL);
            row->Add(m_lcSoundCard1InDevice, 1, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), 3);
            m_btnSoundCard1InTest = new wxButton(m_rxAudioTab, wxID_ANY, _("Test"));
            row->Add(m_btnSoundCard1InTest, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 3);
            sizerRxAudio->Add(row, 1, static_cast<int>(wxEXPAND) | wxLEFT | wxRIGHT, 2);
        }
        {
            wxBoxSizer* selRow = new wxBoxSizer(wxHORIZONTAL);
            selRow->Add(new wxStaticText(m_rxAudioTab, wxID_ANY, _("Selected:")), 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 3);
            m_tcSoundCard1InDevice = new wxTextCtrl(m_rxAudioTab, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxTE_READONLY);
            selRow->Add(m_tcSoundCard1InDevice, 1, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), 3);
            sizerRxAudio->Add(selRow, 0, static_cast<int>(wxEXPAND) | wxLEFT | wxRIGHT, 2);
        }

        {
            wxPanel* divider = new wxPanel(m_rxAudioTab, wxID_ANY, wxDefaultPosition, wxSize(-1, 3));
            divider->SetBackgroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNSHADOW));
            sizerRxAudio->Add(divider, 0, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), 18);
        }

        // SC1 Out
        sizerRxAudio->Add(new wxStaticText(m_rxAudioTab, wxID_ANY, _("Output From Computer To Speaker/Headphones:")), 0, wxLEFT | wxTOP, 5);
        {
            wxBoxSizer* row = new wxBoxSizer(wxHORIZONTAL);
            m_lcSoundCard1OutDevice = new wxListCtrl(m_rxAudioTab, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLC_REPORT | wxLC_HRULES | wxLC_VRULES | wxLC_SINGLE_SEL);
            row->Add(m_lcSoundCard1OutDevice, 1, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), 3);
            m_btnSoundCard1OutTest = new wxButton(m_rxAudioTab, wxID_ANY, _("Test"));
            row->Add(m_btnSoundCard1OutTest, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 3);
            sizerRxAudio->Add(row, 1, static_cast<int>(wxEXPAND) | wxLEFT | wxRIGHT, 2);
        }
        {
            wxBoxSizer* selRow = new wxBoxSizer(wxHORIZONTAL);
            selRow->Add(new wxStaticText(m_rxAudioTab, wxID_ANY, _("Selected:")), 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 3);
            m_tcSoundCard1OutDevice = new wxTextCtrl(m_rxAudioTab, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxTE_READONLY);
            selRow->Add(m_tcSoundCard1OutDevice, 1, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), 3);
            sizerRxAudio->Add(selRow, 0, static_cast<int>(wxEXPAND) | wxLEFT | wxRIGHT | wxBOTTOM, 2);
        }

        {
            wxBoxSizer* refreshRow = new wxBoxSizer(wxHORIZONTAL);
            refreshRow->AddStretchSpacer();
            m_btnRefreshRxAudio = new wxButton(m_rxAudioTab, wxID_ANY, _("Refresh Device List"));
            refreshRow->Add(m_btnRefreshRxAudio, 0, static_cast<int>(wxALL), 3);
            sizerRxAudio->Add(refreshRow, 0, static_cast<int>(wxEXPAND) | wxLEFT | wxRIGHT | wxBOTTOM, 2);
        }

        m_rxAudioTab->SetSizer(sizerRxAudio);
    }

    //----------------------------------------------------------------------
    // Transmit Audio tab
    //----------------------------------------------------------------------
    {
        wxBoxSizer* sizerTxAudio = new wxBoxSizer(wxVERTICAL);
        sizerTxAudio->Add(
            addRunningNote_(m_txAudioTab, _("FreeDV is running: changes on this page briefly restart the audio when applied."), "runningNoteTxAudio"),
            0, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), RUNNING_NOTE_BORDER);

        m_ckTxReceiveOnly = new wxCheckBox(m_txAudioTab, wxID_ANY, _("Receive only (I will not be transmitting)"));
        sizerTxAudio->Add(m_ckTxReceiveOnly, 0, wxALL, 5);

        // SC2 In
        sizerTxAudio->Add(new wxStaticText(m_txAudioTab, wxID_ANY, _("Input From Microphone To Computer:")), 0, wxLEFT | wxTOP, 5);
        {
            wxBoxSizer* row = new wxBoxSizer(wxHORIZONTAL);
            m_lcSoundCard2InDevice = new wxListCtrl(m_txAudioTab, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLC_REPORT | wxLC_HRULES | wxLC_VRULES | wxLC_SINGLE_SEL);
            row->Add(m_lcSoundCard2InDevice, 1, static_cast<int>(wxEXPAND) | wxALL, 3);
            m_btnSoundCard2InTest = new wxButton(m_txAudioTab, wxID_ANY, _("Test"));
            row->Add(m_btnSoundCard2InTest, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 3);
            sizerTxAudio->Add(row, 1, static_cast<int>(wxEXPAND) | wxLEFT | wxRIGHT, 2);
        }
        {
            wxBoxSizer* selRow = new wxBoxSizer(wxHORIZONTAL);
            selRow->Add(new wxStaticText(m_txAudioTab, wxID_ANY, _("Selected:")), 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 3);
            m_tcSoundCard2InDevice = new wxTextCtrl(m_txAudioTab, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxTE_READONLY);
            selRow->Add(m_tcSoundCard2InDevice, 1, static_cast<int>(wxEXPAND) | wxALL, 3);
            sizerTxAudio->Add(selRow, 0, static_cast<int>(wxEXPAND) | wxLEFT | wxRIGHT, 2);
        }

        {
            wxPanel* divider = new wxPanel(m_txAudioTab, wxID_ANY, wxDefaultPosition, wxSize(-1, 3));
            divider->SetBackgroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNSHADOW));
            sizerTxAudio->Add(divider, 0, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), 18);
        }

        // SC2 Out
        sizerTxAudio->Add(new wxStaticText(m_txAudioTab, wxID_ANY, _("Output From Computer To Radio:")), 0, wxLEFT | wxTOP, 5);
        {
            wxBoxSizer* row = new wxBoxSizer(wxHORIZONTAL);
            m_lcSoundCard2OutDevice = new wxListCtrl(m_txAudioTab, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLC_REPORT | wxLC_HRULES | wxLC_VRULES | wxLC_SINGLE_SEL);
            row->Add(m_lcSoundCard2OutDevice, 1, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), 3);
            m_btnSoundCard2OutTest = new wxButton(m_txAudioTab, wxID_ANY, _("Test"));
            row->Add(m_btnSoundCard2OutTest, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 3);
            sizerTxAudio->Add(row, 1, static_cast<int>(wxEXPAND) | wxLEFT | wxRIGHT, 2);
        }
        {
            wxBoxSizer* selRow = new wxBoxSizer(wxHORIZONTAL);
            selRow->Add(new wxStaticText(m_txAudioTab, wxID_ANY, _("Selected:")), 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 3);
            m_tcSoundCard2OutDevice = new wxTextCtrl(m_txAudioTab, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxTE_READONLY);
            selRow->Add(m_tcSoundCard2OutDevice, 1, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), 3);
            sizerTxAudio->Add(selRow, 0, static_cast<int>(wxEXPAND) | wxLEFT | wxRIGHT | wxBOTTOM, 2);
        }

        {
            wxBoxSizer* refreshRow = new wxBoxSizer(wxHORIZONTAL);
            refreshRow->AddStretchSpacer();
            m_btnRefreshTxAudio = new wxButton(m_txAudioTab, wxID_ANY, _("Refresh Device List"));
            refreshRow->Add(m_btnRefreshTxAudio, 0, static_cast<int>(wxALL), 3);
            sizerTxAudio->Add(refreshRow, 0, static_cast<int>(wxEXPAND) | wxLEFT | wxRIGHT | wxBOTTOM, 2);
        }

        m_txAudioTab->SetSizer(sizerTxAudio);
    }

    //----------------------------------------------------------------------
    // Voice Keyer tab
    //----------------------------------------------------------------------

    wxBoxSizer* sizerVoiceKeyer = new wxBoxSizer(wxVERTICAL);

    wxStaticBox* voiceKeyerBox = new wxStaticBox(m_voiceKeyerTab, wxID_ANY, _("Voice Keyer"));
    wxStaticBoxSizer* staticBoxSizer28a = new wxStaticBoxSizer(voiceKeyerBox, wxVERTICAL);

    wxBoxSizer* voiceKeyerSizer1 = new wxBoxSizer(wxHORIZONTAL);
    wxBoxSizer* voiceKeyerSizer2 = new wxBoxSizer(wxHORIZONTAL);

    wxStaticText *m_staticText28b = new wxStaticText(voiceKeyerBox, wxID_ANY, _("File location: "), wxDefaultPosition, wxDefaultSize, 0);
    voiceKeyerSizer1->Add(m_staticText28b, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_txtCtrlVoiceKeyerWaveFilePath = new wxTextCtrl(voiceKeyerBox, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(450,-1), 0);
    m_txtCtrlVoiceKeyerWaveFilePath->SetToolTip(_("Path to Voice Keyer audio files"));
    voiceKeyerSizer1->Add(m_txtCtrlVoiceKeyerWaveFilePath, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_buttonChooseVoiceKeyerWaveFilePath = new wxButton(voiceKeyerBox, wxID_APPLY, _("Choose"), wxDefaultPosition, wxSize(-1,-1), 0);
    m_buttonChooseVoiceKeyerWaveFilePath->SetMinSize(wxSize(120, -1));
    voiceKeyerSizer1->Add(m_buttonChooseVoiceKeyerWaveFilePath, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    wxStaticText *m_staticText28c = new wxStaticText(voiceKeyerBox, wxID_ANY, _("Rx Pause:"), wxDefaultPosition, wxDefaultSize, 0);
    voiceKeyerSizer2->Add(m_staticText28c, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_txtCtrlVoiceKeyerRxPause = new wxTextCtrl(voiceKeyerBox, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(50,-1), 0);
    m_txtCtrlVoiceKeyerRxPause->SetToolTip(_("How long to wait in Rx mode before repeat"));
    voiceKeyerSizer2->Add(m_txtCtrlVoiceKeyerRxPause, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    wxStaticText *m_staticText28d = new wxStaticText(voiceKeyerBox, wxID_ANY, _("Repeats:"), wxDefaultPosition, wxDefaultSize, 0);
    voiceKeyerSizer2->Add(m_staticText28d, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_txtCtrlVoiceKeyerRepeats = new wxTextCtrl(voiceKeyerBox, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(50,-1), 0);
    m_txtCtrlVoiceKeyerRepeats->SetToolTip(_("How long to wait in Rx mode before repeat"));
    voiceKeyerSizer2->Add(m_txtCtrlVoiceKeyerRepeats, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    staticBoxSizer28a->Add(voiceKeyerSizer1);
    staticBoxSizer28a->Add(voiceKeyerSizer2);

    sizerVoiceKeyer->Add(staticBoxSizer28a,0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);
    
    //------------------------------
    // Quick Record
    //------------------------------

    wxStaticBox* quickRecordBox = new wxStaticBox(m_voiceKeyerTab, wxID_ANY, _("Quick Record"));
    wxStaticBoxSizer* sbsQuickRecord = new wxStaticBoxSizer(quickRecordBox, wxVERTICAL);

    wxFlexGridSizer* quickRecordSizer = new wxFlexGridSizer(2, 3, 5, 5);
    quickRecordSizer->AddGrowableCol(1);

    wxStaticText *staticTextQRPath = new wxStaticText(quickRecordBox, wxID_ANY, _("Location to save raw recordings: "), wxDefaultPosition, wxDefaultSize, 0);
    quickRecordSizer->Add(staticTextQRPath, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_txtCtrlQuickRecordRawPath = new wxTextCtrl(quickRecordBox, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(450,-1), 0);
    m_txtCtrlQuickRecordRawPath->SetToolTip(_("Location which to save raw recordings started via the Record button in the main window."));
    quickRecordSizer->Add(m_txtCtrlQuickRecordRawPath, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_buttonChooseQuickRecordRawPath = new wxButton(quickRecordBox, wxID_APPLY, _("Choose"), wxDefaultPosition, wxSize(-1,-1), 0);
    m_buttonChooseQuickRecordRawPath->SetMinSize(wxSize(120, -1));
    quickRecordSizer->Add(m_buttonChooseQuickRecordRawPath, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    
    staticTextQRPath = new wxStaticText(quickRecordBox, wxID_ANY, _("Location to save decoded recordings: "), wxDefaultPosition, wxDefaultSize, 0);
    quickRecordSizer->Add(staticTextQRPath, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_txtCtrlQuickRecordDecodedPath = new wxTextCtrl(quickRecordBox, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(450,-1), 0);
    m_txtCtrlQuickRecordDecodedPath->SetToolTip(_("Location which to save decoded recordings started via the Record button in the main window."));
    quickRecordSizer->Add(m_txtCtrlQuickRecordDecodedPath, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_buttonChooseQuickRecordDecodedPath = new wxButton(quickRecordBox, wxID_APPLY, _("Choose"), wxDefaultPosition, wxSize(-1,-1), 0);
    m_buttonChooseQuickRecordDecodedPath->SetMinSize(wxSize(120, -1));
    quickRecordSizer->Add(m_buttonChooseQuickRecordDecodedPath, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    sbsQuickRecord->Add(quickRecordSizer);

    sizerVoiceKeyer->Add(sbsQuickRecord,0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);

    m_voiceKeyerTab->SetSizer(sizerVoiceKeyer);

    // Modem tab
    wxBoxSizer* sizerModem = new wxBoxSizer(wxVERTICAL);
    
    wxStaticBoxSizer* sbSizer_freedv700;
    wxStaticBox *sb_freedv700 = new wxStaticBox(m_modemTab, wxID_ANY, _("Modem Options"));
    sbSizer_freedv700 = new wxStaticBoxSizer(sb_freedv700, wxHORIZONTAL);

    m_ckboxAutoStartOnLaunch = new wxCheckBox(sb_freedv700, wxID_ANY, _("Start Automatically on Launch"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    sbSizer_freedv700->Add(m_ckboxAutoStartOnLaunch, 0, static_cast<int>(wxALL) | wxALIGN_LEFT, 5);

    sizerModem->Add(sbSizer_freedv700, 0, static_cast<int>(wxALL)|static_cast<int>(wxEXPAND), 5);

    //------------------------------
    // Half/Full duplex selection
    //------------------------------

    wxStaticBox *sb_duplex = new wxStaticBox(m_modemTab, wxID_ANY, _("Half/Full Duplex Operation"));
    wxStaticBoxSizer* sbSizer_duplex = new wxStaticBoxSizer(sb_duplex, wxHORIZONTAL);

    m_ckHalfDuplex = new wxCheckBox(sb_duplex, wxID_ANY, _("Half Duplex"), wxDefaultPosition, wxSize(-1,-1), 0);
    sbSizer_duplex->Add(m_ckHalfDuplex, 0, static_cast<int>(wxALL) | wxALIGN_LEFT|wxALIGN_CENTER_VERTICAL, 5);

    sizerModem->Add(sbSizer_duplex,0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);
    
    wxStaticBox *sb_modemstats = new wxStaticBox(m_modemTab, wxID_ANY, _("Modem Statistics"));
    wxStaticBoxSizer* sbSizer_modemstats = new wxStaticBoxSizer(sb_modemstats, wxVERTICAL);

    m_showDecodeStats = new wxCheckBox(sb_modemstats, wxID_ANY, _("Show Decode Stats"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    sbSizer_modemstats->Add(m_showDecodeStats, 0, static_cast<int>(wxALL) | wxALIGN_LEFT, 5); 
    
    wxBoxSizer* sbSizer_statsResetTime = new wxBoxSizer(wxHORIZONTAL);
    wxStaticText *m_staticTextResetTime = new wxStaticText(sb_modemstats, wxID_ANY, _("Time before resetting stats (in seconds):"), wxDefaultPosition, wxDefaultSize, 0);
    sbSizer_statsResetTime->Add(m_staticTextResetTime, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_statsResetTime = new wxTextCtrl(sb_modemstats, wxID_ANY,  wxEmptyString, wxDefaultPosition, wxSize(50,-1), 0, wxTextValidator(wxFILTER_DIGITS));
    sbSizer_statsResetTime->Add(m_statsResetTime, 0, static_cast<int>(wxALL) | wxALIGN_LEFT | wxALIGN_CENTER_VERTICAL, 5);

    sbSizer_modemstats->Add(sbSizer_statsResetTime, 0, wxALIGN_LEFT, 0);
    
    sizerModem->Add(sbSizer_modemstats,0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 5);
        
    m_modemTab->SetSizer(sizerModem);

    // Debug tab
    wxBoxSizer* sizerDebug = new wxBoxSizer(wxVERTICAL);
    
#ifdef __WXMSW__
    //------------------------------
    // debug console, for WIndows build make console pop up for debug messages
    //------------------------------

    wxStaticBoxSizer* sbSizer_console;
    wxStaticBox *sb_console = new wxStaticBox(m_debugTab, wxID_ANY, _("Debug: Windows"));
    sbSizer_console = new wxStaticBoxSizer(sb_console, wxHORIZONTAL);

    m_ckboxDebugConsole = new wxCheckBox(sb_console, wxID_ANY, _("Show Console"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    sbSizer_console->Add(m_ckboxDebugConsole, 0, wxALIGN_LEFT, 5);

    sizerDebug->Add(sbSizer_console,0, static_cast<int>(wxALL)|static_cast<int>(wxEXPAND), 5);

#endif // __WXMSW__
    
    //----------------------------------------------------------
    // FIFO and under/overflow counters used for debug
    //----------------------------------------------------------

    wxStaticBox* sb_fifo = new wxStaticBox(m_debugTab, wxID_ANY, _("Debug: FIFO and Under/Over Flow Counters"));
    wxStaticBoxSizer* sbSizer_fifo = new wxStaticBoxSizer(sb_fifo, wxVERTICAL);

    wxBoxSizer* sbSizer_fifo1 = new wxBoxSizer(wxHORIZONTAL);

    // FIFO size in ms

    wxStaticText *m_staticTextFifo1 = new wxStaticText(sb_fifo, wxID_ANY, _("Fifo Size (ms):"), wxDefaultPosition, wxDefaultSize, 0);
    sbSizer_fifo1->Add(m_staticTextFifo1, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);
    m_txtCtrlFifoSize = new wxTextCtrl(sb_fifo, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(80,-1), 0);
    sbSizer_fifo1->Add(m_txtCtrlFifoSize, 0, static_cast<int>(wxALL), 5);

    // Reset stats button
    
    m_BtnFifoReset = new wxButton(sb_fifo, wxID_ANY, _("Reset"), wxDefaultPosition, wxDefaultSize, 0);
    sbSizer_fifo1->Add(m_BtnFifoReset, 0,  wxALIGN_LEFT | wxALIGN_CENTER_VERTICAL, 5);
    sbSizer_fifo->Add(sbSizer_fifo1);

    // text lines with fifo counters
    
    m_textPA1 = new wxStaticText(sb_fifo, wxID_ANY, wxT(""), wxDefaultPosition, wxDefaultSize, wxALIGN_LEFT);
    sbSizer_fifo->Add(m_textPA1, 0, wxALIGN_LEFT, 1);
    m_textPA2 = new wxStaticText(sb_fifo, wxID_ANY, wxT(""), wxDefaultPosition, wxDefaultSize, wxALIGN_LEFT);
    sbSizer_fifo->Add(m_textPA2, 0, wxALIGN_LEFT, 1);

    m_textFifos = new wxStaticText(sb_fifo, wxID_ANY, wxT(""), wxDefaultPosition, wxDefaultSize, wxALIGN_LEFT);
    sbSizer_fifo->Add(m_textFifos, 0, wxALIGN_LEFT, 1);

    // 2nd line
    
    wxStaticBox* sb_fifo2 = new wxStaticBox(m_debugTab, wxID_ANY, _("Debug: Application Options"));
    wxStaticBoxSizer* sbSizer_fifo2 = new wxStaticBoxSizer(sb_fifo2, wxVERTICAL);

    wxBoxSizer* sbDebugOptionsSizer = new wxBoxSizer(wxHORIZONTAL);
    wxBoxSizer* sbDebugOptionsSizer2 = new wxBoxSizer(wxHORIZONTAL);

    m_ckboxVerbose = new wxCheckBox(sb_fifo2, wxID_ANY, _("Verbose"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    sbDebugOptionsSizer->Add(m_ckboxVerbose, 0, static_cast<int>(wxALL) | wxALIGN_LEFT, 5);   
    m_ckboxTxRxDumpFifoState = new wxCheckBox(sb_fifo2, wxID_ANY, wxT("txRxDumpFifoState"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    sbDebugOptionsSizer->Add(m_ckboxTxRxDumpFifoState, 0, static_cast<int>(wxALL) | wxALIGN_LEFT, 5);   
    
    m_experimentalFeatures = new wxCheckBox(sb_fifo2, wxID_ANY, _("Enable Experimental Features"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    sbDebugOptionsSizer2->Add(m_experimentalFeatures, 0, static_cast<int>(wxALL) | wxALIGN_LEFT, 5);   

    sbSizer_fifo2->Add(sbDebugOptionsSizer, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND) | 0);
    sbSizer_fifo2->Add(sbDebugOptionsSizer2, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND) | 0);

    sizerDebug->Add(
        addRunningNote_(m_debugTab, _("FreeDV is running: FIFO size and Verbose changes briefly restart the audio when applied."), "runningNoteDebug"),
        0, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), RUNNING_NOTE_BORDER);
    sizerDebug->Add(sbSizer_fifo,0, static_cast<int>(wxALL)|static_cast<int>(wxEXPAND), 3);
    sizerDebug->Add(sbSizer_fifo2,0, static_cast<int>(wxALL)|static_cast<int>(wxEXPAND), 3);

    //------------------------------
    // Interfering tone
    //------------------------------

    wxStaticBoxSizer* sbSizer_tone;
    wxStaticBox *sb_tone = new wxStaticBox(m_debugTab, wxID_ANY, _("Simulated Interference Tone"));
    sbSizer_tone = new wxStaticBoxSizer(sb_tone, wxHORIZONTAL);

    m_ckboxTone = new wxCheckBox(sb_tone, wxID_ANY, _("Tone"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    sbSizer_tone->Add(m_ckboxTone, 0, static_cast<int>(wxALL) | wxALIGN_LEFT | wxALIGN_CENTER_VERTICAL, 5);

    wxStaticText *toneFreqLabel = new wxStaticText(sb_tone, wxID_ANY, _("Freq (Hz):"), wxDefaultPosition, wxDefaultSize, 0);
    sbSizer_tone->Add(toneFreqLabel, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_txtToneFreqHz = new wxTextCtrl(sb_tone, wxID_ANY,  "1000", wxDefaultPosition, wxSize(90,-1), 0, wxTextValidator(wxFILTER_DIGITS));
    sbSizer_tone->Add(m_txtToneFreqHz, 0, static_cast<int>(wxALL) | wxALIGN_LEFT | wxALIGN_CENTER_VERTICAL, 5);

    wxStaticText *m_staticTextta = new wxStaticText(sb_tone, wxID_ANY, _("Amplitude (pk): "), wxDefaultPosition, wxDefaultSize, 0);
    sbSizer_tone->Add(m_staticTextta, 0, static_cast<int>(wxALL) | wxALIGN_CENTER_VERTICAL, 5);

    m_txtToneAmplitude = new wxTextCtrl(sb_tone, wxID_ANY,  "1000", wxDefaultPosition, wxSize(90,-1), 0, wxTextValidator(wxFILTER_DIGITS));
    sbSizer_tone->Add(m_txtToneAmplitude, 0, static_cast<int>(wxALL) | wxALIGN_LEFT | wxALIGN_CENTER_VERTICAL, 5);

    sizerDebug->Add(sbSizer_tone,0, static_cast<int>(wxALL)|wxEXPAND, 5);

    m_debugTab->SetSizer(sizerDebug);

    //------------------------------
    // OK - Cancel - Apply Buttons 
    //------------------------------

    wxBoxSizer* bSizer31 = new wxBoxSizer(wxHORIZONTAL);

    m_sdbSizer5OK = new wxButton(panel, wxID_OK);
    bSizer31->Add(m_sdbSizer5OK, 0, static_cast<int>(wxALL), 2);

    m_sdbSizer5Cancel = new wxButton(panel, wxID_CANCEL);
    bSizer31->Add(m_sdbSizer5Cancel, 0, static_cast<int>(wxALL), 2);

    m_sdbSizer5Apply = new wxButton(panel, wxID_APPLY);
    bSizer31->Add(m_sdbSizer5Apply, 0, static_cast<int>(wxALL), 2);

    bSizer30->Add(bSizer31, 0, static_cast<int>(wxALL) | wxALIGN_CENTER, 5);

    panel->SetSizer(bSizer30);
    fitNotebookToPages_();
    
    wxBoxSizer* winSizer = new wxBoxSizer(wxVERTICAL);
    winSizer->Add(panel, 1, static_cast<int>(wxEXPAND));
    
    this->SetSizerAndFit(winSizer);
    this->Layout();
    this->Centre(wxBOTH);

    //-------------------
    // Tab ordering for accessibility
    //-------------------
#if 0
    m_ckboxReportingEnable->MoveBeforeInTabOrder(m_txt_callsign);
    m_txt_callsign->MoveBeforeInTabOrder(m_txt_grid_square);
    
    m_txt_grid_square->MoveBeforeInTabOrder(m_ckboxManualFrequencyReporting);
    m_ckboxManualFrequencyReporting->MoveBeforeInTabOrder(m_ckboxPskReporterEnable);
    m_ckboxPskReporterEnable->MoveBeforeInTabOrder(m_ckboxFreeDVReporterEnable);
    m_ckboxFreeDVReporterEnable->MoveBeforeInTabOrder(m_freedvReporterHostname);
    m_freedvReporterHostname->MoveBeforeInTabOrder(m_useMetricDistances);
    
    m_waterfallColorScheme1->MoveBeforeInTabOrder(m_waterfallColorScheme2);
    m_waterfallColorScheme2->MoveBeforeInTabOrder(m_waterfallColorScheme3);
    
    m_txtCtrlVoiceKeyerWaveFilePath->MoveBeforeInTabOrder(m_buttonChooseVoiceKeyerWaveFilePath);
    m_buttonChooseVoiceKeyerWaveFilePath->MoveBeforeInTabOrder(m_txtCtrlVoiceKeyerRxPause);
    m_txtCtrlVoiceKeyerRxPause->MoveBeforeInTabOrder(m_txtCtrlVoiceKeyerRepeats);
    
    m_ckboxSingleRxThread->MoveBeforeInTabOrder(m_statsResetTime);
    
    m_ckboxTone->MoveBeforeInTabOrder(m_txtToneFreqHz);
    m_txtToneFreqHz->MoveBeforeInTabOrder(m_txtToneAmplitude);
    
    // Tab ordering for Debug tab.    
#ifdef __WXMSW__
    sb_console->MoveBeforeInTabOrder(sb_fifo);
#endif // __WXMSW__
    sb_fifo->MoveBeforeInTabOrder(sb_fifo2);

    m_txtCtrlFifoSize->MoveBeforeInTabOrder(m_BtnFifoReset);
    m_BtnFifoReset->MoveBeforeInTabOrder(m_ckboxVerbose);

    m_ckboxVerbose->MoveBeforeInTabOrder(m_ckboxTxRxDumpFifoState);

#ifdef __WXMSW__
    m_ckboxDebugConsole->MoveBeforeInTabOrder(m_txtCtrlFifoSize);
#endif // __WXMSW__
    
    m_rxAudioTab->MoveBeforeInTabOrder(m_txAudioTab);
    m_txAudioTab->MoveBeforeInTabOrder(m_reportingTab);
    m_reportingTab->MoveBeforeInTabOrder(m_voiceKeyerTab);
    m_voiceKeyerTab->MoveBeforeInTabOrder(m_rigControlTab);
    m_rigControlTab->MoveBeforeInTabOrder(m_displayTab);
    m_displayTab->MoveBeforeInTabOrder(m_modemTab);
    m_modemTab->MoveBeforeInTabOrder(m_debugTab);
    
    m_notebook->MoveBeforeInTabOrder(m_sdbSizer5OK);
    m_sdbSizer5OK->MoveBeforeInTabOrder(m_sdbSizer5Cancel);
    m_sdbSizer5Cancel->MoveBeforeInTabOrder(m_sdbSizer5Apply);
#endif
    
    // Connect Events -------------------------------------------------------

    this->Connect(wxEVT_INIT_DIALOG, wxInitDialogEventHandler(OptionsDlg::OnInitDialog));

    // Window names, used by GUI test scripts to find controls (see test/gui).
    SetName("settings");
    m_notebook->SetName("settings.notebook");
    m_ckHalfDuplex->SetName("settings.ckHalfDuplex");
    m_ckLeftChannelVoxTone->SetName("settings.ckLeftChannelVoxTone");
    m_chRigControl->SetName("settings.chRigControl");
    m_cbRigName->SetName("settings.cbRigName");
    m_cbSerialPort->SetName("settings.cbSerialPort");
    m_cbPttSerialPort->SetName("settings.cbPttSerialPort");
    m_cbSerialRate->SetName("settings.cbSerialRate");
    m_cbSerialHandshake->SetName("settings.cbSerialHandshake");
    m_tcIcomCIVHex->SetName("settings.tcIcomCIVHex");
    m_cbPttMethod->SetName("settings.cbPttMethod");
    m_ckForceRTSOn->SetName("settings.ckForceRTSOn");
    m_ckForceDTROn->SetName("settings.ckForceDTROn");
    m_cbCtlDevicePath->SetName("settings.cbCtlDevicePath");
    m_rbUseDTR->SetName("settings.rbUseDTR");
    m_ckRTSPos->SetName("settings.ckRTSPos");
    m_rbUseRTS->SetName("settings.rbUseRTS");
    m_ckDTRPos->SetName("settings.ckDTRPos");
    m_ckUsePTTInput->SetName("settings.ckUsePTTInput");
    m_ckCTSPos->SetName("settings.ckCTSPos");
    m_cbCtlDevicePathPttIn->SetName("settings.cbCtlDevicePathPttIn");
    m_cbCm108Device->SetName("settings.cbCm108Device");
    m_btnCm108Refresh->SetName("settings.btnCm108Refresh");
    m_cbCm108Gpio->SetName("settings.cbCm108Gpio");
    m_buttonTestPTT->SetName("settings.buttonTestPTT");
    m_ckboxUseAnalogModes->SetName("settings.ckboxUseAnalogModes");
    m_ckboxSaveRestoreFrequency->SetName("settings.ckboxSaveRestoreFrequency");
    m_ckboxEnableFreqModeChanges->SetName("settings.ckboxEnableFreqModeChanges");
    m_ckboxEnableFreqChangesOnly->SetName("settings.ckboxEnableFreqChangesOnly");
    m_ckboxNoFreqModeChanges->SetName("settings.ckboxNoFreqModeChanges");
    m_ckboxEnableSpacebarForPTT->SetName("settings.ckboxEnableSpacebarForPTT");
    m_ckboxPTTMomentaryMode->SetName("settings.ckboxPTTMomentaryMode");
    m_txtPTTKeyName->SetName("settings.txtPTTKeyName");
    m_btnSetPTTKey->SetName("settings.btnSetPTTKey");
    m_txtTxRxDelayMilliseconds->SetName("settings.txtTxRxDelayMilliseconds");
    m_ckboxFrequencyEntryAsKHz->SetName("settings.ckboxFrequencyEntryAsKHz");
    m_rbFrequencyDial->SetName("settings.rbFrequencyDial");
    m_rbFrequencyCentre->SetName("settings.rbFrequencyCentre");
    m_ckboxTOTTimerEnabled->SetName("settings.ckboxTOTTimerEnabled");
    m_txtTOTTimerSecs->SetName("settings.txtTOTTimerSecs");
    m_waterfallColorScheme1->SetName("settings.waterfallColorScheme1");
    m_waterfallColorScheme2->SetName("settings.waterfallColorScheme2");
    m_waterfallColorScheme3->SetName("settings.waterfallColorScheme3");
    m_freedvReporterTxBackgroundColor->SetName("settings.freedvReporterTxBackgroundColor");
    m_freedvReporterTxForegroundColor->SetName("settings.freedvReporterTxForegroundColor");
    m_freedvReporterRxBackgroundColor->SetName("settings.freedvReporterRxBackgroundColor");
    m_freedvReporterRxForegroundColor->SetName("settings.freedvReporterRxForegroundColor");
    m_freedvReporterMsgBackgroundColor->SetName("settings.freedvReporterMsgBackgroundColor");
    m_freedvReporterMsgForegroundColor->SetName("settings.freedvReporterMsgForegroundColor");
    m_cbxNumSpectrumAveraging->SetName("settings.cbxNumSpectrumAveraging");
    m_buttonChooseVoiceKeyerWaveFilePath->SetName("settings.buttonChooseVoiceKeyerWaveFilePath");
    m_txtCtrlVoiceKeyerWaveFilePath->SetName("settings.txtCtrlVoiceKeyerWaveFilePath");
    m_txtCtrlVoiceKeyerRxPause->SetName("settings.txtCtrlVoiceKeyerRxPause");
    m_txtCtrlVoiceKeyerRepeats->SetName("settings.txtCtrlVoiceKeyerRepeats");
    m_buttonChooseQuickRecordRawPath->SetName("settings.buttonChooseQuickRecordRawPath");
    m_txtCtrlQuickRecordRawPath->SetName("settings.txtCtrlQuickRecordRawPath");
    m_buttonChooseQuickRecordDecodedPath->SetName("settings.buttonChooseQuickRecordDecodedPath");
    m_txtCtrlQuickRecordDecodedPath->SetName("settings.txtCtrlQuickRecordDecodedPath");
    m_lcSoundCard1InDevice->SetName("settings.lcSoundCard1InDevice");
    m_lcSoundCard1OutDevice->SetName("settings.lcSoundCard1OutDevice");
    m_lcSoundCard2InDevice->SetName("settings.lcSoundCard2InDevice");
    m_lcSoundCard2OutDevice->SetName("settings.lcSoundCard2OutDevice");
    m_tcSoundCard1InDevice->SetName("settings.tcSoundCard1InDevice");
    m_tcSoundCard1OutDevice->SetName("settings.tcSoundCard1OutDevice");
    m_tcSoundCard2InDevice->SetName("settings.tcSoundCard2InDevice");
    m_tcSoundCard2OutDevice->SetName("settings.tcSoundCard2OutDevice");
    m_btnSoundCard1InTest->SetName("settings.btnSoundCard1InTest");
    m_btnSoundCard1OutTest->SetName("settings.btnSoundCard1OutTest");
    m_btnSoundCard2InTest->SetName("settings.btnSoundCard2InTest");
    m_btnSoundCard2OutTest->SetName("settings.btnSoundCard2OutTest");
    m_btnRefreshRxAudio->SetName("settings.btnRefreshRxAudio");
    m_btnRefreshTxAudio->SetName("settings.btnRefreshTxAudio");
    m_ckTxReceiveOnly->SetName("settings.ckTxReceiveOnly");
    m_ckboxTone->SetName("settings.ckboxTone");
    m_txtToneFreqHz->SetName("settings.txtToneFreqHz");
    m_txtToneAmplitude->SetName("settings.txtToneAmplitude");
    m_ckboxAutoStartOnLaunch->SetName("settings.ckboxAutoStartOnLaunch");
    m_ckboxReportingEnable->SetName("settings.ckboxReportingEnable");
    m_txt_callsign->SetName("settings.txt_callsign");
    m_txt_grid_square->SetName("settings.txt_grid_square");
    m_ckboxManualFrequencyReporting->SetName("settings.ckboxManualFrequencyReporting");
    m_ckboxPskReporterEnable->SetName("settings.ckboxPskReporterEnable");
    m_ckboxFreeDVReporterEnable->SetName("settings.ckboxFreeDVReporterEnable");
    m_freedvReporterHostname->SetName("settings.freedvReporterHostname");
    m_ckboxFreeDVReporterUseTls->SetName("settings.ckboxFreeDVReporterUseTls");
    m_useMetricDistances->SetName("settings.useMetricDistances");
    m_useCardinalDirections->SetName("settings.useCardinalDirections");
    m_ckboxFreeDVReporterForceReceiveOnly->SetName("settings.ckboxFreeDVReporterForceReceiveOnly");
    m_ckboxUDPReportingEnable->SetName("settings.ckboxUDPReportingEnable");
    m_udpHostname->SetName("settings.udpHostname");
    m_udpPort->SetName("settings.udpPort");
    m_ckboxUDPBroadcastEnable->SetName("settings.ckboxUDPBroadcastEnable");
    m_udpBroadcastAddress->SetName("settings.udpBroadcastAddress");
    m_udpBroadcastPort->SetName("settings.udpBroadcastPort");
    m_txtCtrlCsvLogFilePath->SetName("settings.txtCtrlCsvLogFilePath");
    m_buttonChooseCsvLogFilePath->SetName("settings.buttonChooseCsvLogFilePath");
    m_BtnFifoReset->SetName("settings.BtnFifoReset");
    m_txtCtrlFifoSize->SetName("settings.txtCtrlFifoSize");
    m_ckboxTxRxDumpFifoState->SetName("settings.ckboxTxRxDumpFifoState");
    m_ckboxVerbose->SetName("settings.ckboxVerbose");
    m_experimentalFeatures->SetName("settings.experimentalFeatures");
    m_showDecodeStats->SetName("settings.showDecodeStats");
    m_sdbSizer5OK->SetName("settings.sdbSizer5OK");
    m_sdbSizer5Cancel->SetName("settings.sdbSizer5Cancel");
    m_sdbSizer5Apply->SetName("settings.sdbSizer5Apply");
    m_statsResetTime->SetName("settings.statsResetTime");
    m_ckbox_use_utc_time->SetName("settings.ckbox_use_utc_time");
    m_freqList->SetName("settings.freqList");
    m_txtCtrlNewFrequency->SetName("settings.txtCtrlNewFrequency");
    m_freqListAdd->SetName("settings.freqListAdd");
    m_freqListRemove->SetName("settings.freqListRemove");
    m_textFifos->SetName("settings.textFifos");
    m_labelEnterFreq->SetName("settings.labelEnterFreq");
    m_stIcomCIVHex->SetName("settings.stIcomCIVHex");
#if defined(WIN32)
    m_ckboxDebugConsole->SetName("settings.ckboxDebugConsole");
    m_cbOmniRigRigId->SetName("settings.cbOmniRigRigId");
#endif // defined(WIN32)
    m_tcTciHost->SetName("settings.tcTciHost");
    m_tcTciPort->SetName("settings.tcTciPort");
    m_cbTciTrx->SetName("settings.cbTciTrx");
    m_buttonTestTci->SetName("settings.buttonTestTci");
    m_stTciStatus->SetName("settings.stTciStatus");

    m_sdbSizer5OK->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnOK), NULL, this);
    m_sdbSizer5Cancel->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnCancel), NULL, this);
    m_sdbSizer5Apply->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnApply), NULL, this);

#ifdef __WXMSW__
    m_ckboxDebugConsole->Connect(wxEVT_COMMAND_CHECKBOX_CLICKED, wxScrollEventHandler(OptionsDlg::OnDebugConsole), NULL, this);
#endif

    m_buttonChooseVoiceKeyerWaveFilePath->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnChooseVoiceKeyerWaveFilePath), NULL, this);

    m_buttonChooseQuickRecordRawPath->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnChooseQuickRecordPath), NULL, this);
    m_buttonChooseQuickRecordDecodedPath->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnChooseQuickRecordPath), NULL, this);

    m_buttonChooseCsvLogFilePath->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnChooseCsvLogFilePath), NULL, this);

    m_BtnFifoReset->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnFifoReset), NULL, this);

    m_ckboxReportingEnable->Connect(wxEVT_COMMAND_CHECKBOX_CLICKED, wxCommandEventHandler(OptionsDlg::OnReportingEnable), NULL, this);
    m_ckboxFreeDVReporterEnable->Connect(wxEVT_COMMAND_CHECKBOX_CLICKED, wxCommandEventHandler(OptionsDlg::OnReportingEnable), NULL, this);
    m_ckboxUDPReportingEnable->Connect(wxEVT_COMMAND_CHECKBOX_CLICKED, wxCommandEventHandler(OptionsDlg::OnReportingEnable), NULL, this);
    m_ckboxUDPBroadcastEnable->Connect(wxEVT_COMMAND_CHECKBOX_CLICKED, wxCommandEventHandler(OptionsDlg::OnReportingEnable), NULL, this);
    m_ckboxTone->Connect(wxEVT_COMMAND_CHECKBOX_CLICKED, wxCommandEventHandler(OptionsDlg::OnToneStateEnable), NULL, this);
        
    m_ckboxEnableFreqModeChanges->Connect(wxEVT_RADIOBUTTON, wxCommandEventHandler(OptionsDlg::OnFreqModeChangeEnable), NULL, this);
    m_ckboxEnableFreqChangesOnly->Connect(wxEVT_RADIOBUTTON, wxCommandEventHandler(OptionsDlg::OnFreqModeChangeEnable), NULL, this);
    m_ckboxNoFreqModeChanges->Connect(wxEVT_RADIOBUTTON, wxCommandEventHandler(OptionsDlg::OnFreqModeChangeEnable), NULL, this);

    m_ckboxEnableSpacebarForPTT->Connect(wxEVT_COMMAND_CHECKBOX_CLICKED, wxCommandEventHandler(OptionsDlg::OnEnableSpacebarForPTT), NULL, this);
    m_btnSetPTTKey->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnSetPTTKey), NULL, this);
    m_txtPTTKeyName->Bind(wxEVT_KEY_DOWN, &OptionsDlg::OnPTTKeyCapture, this);
    m_txtPTTKeyName->Bind(wxEVT_CHAR, &OptionsDlg::OnPTTKeyCapture, this);
    this->Bind(wxEVT_CHAR_HOOK, &OptionsDlg::OnDialogCharHook, this);
    
    m_freqList->Connect(wxEVT_LISTBOX, wxCommandEventHandler(OptionsDlg::OnReportingFreqSelectionChange), NULL, this);
    m_txtCtrlNewFrequency->Connect(wxEVT_TEXT, wxCommandEventHandler(OptionsDlg::OnReportingFreqTextChange), NULL, this);
    m_freqListAdd->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnReportingFreqAdd), NULL, this);
    m_freqListRemove->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnReportingFreqRemove), NULL, this);

    // Radio tab events
    m_chRigControl->Connect(wxEVT_CHOICE, wxCommandEventHandler(OptionsDlg::OnRigControlChanged), NULL, this);
#if defined(WIN32)
#endif
    m_btnCm108Refresh->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnCm108Refresh), NULL, this);
    m_tcTciHost->Connect(wxEVT_TEXT, wxCommandEventHandler(OptionsDlg::OnTciServerChanged), NULL, this);
    m_tcTciPort->Connect(wxEVT_TEXT, wxCommandEventHandler(OptionsDlg::OnTciServerChanged), NULL, this);
    m_cbTciTrx->Connect(wxEVT_COMBOBOX, wxCommandEventHandler(OptionsDlg::OnTciServerChanged), NULL, this);
    m_ckUsePTTInput->Connect(wxEVT_COMMAND_CHECKBOX_CLICKED, wxCommandEventHandler(OptionsDlg::PTTUseSerialInputClicked), NULL, this);
    m_cbRigName->Connect(wxEVT_COMBOBOX, wxCommandEventHandler(OptionsDlg::HamlibRigNameChanged), NULL, this);
    m_buttonTestPTT->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnTestPTT), NULL, this);
    m_cbSerialPort->Connect(wxEVT_TEXT, wxCommandEventHandler(OptionsDlg::OnHamlibSerialPortChanged), NULL, this);
    m_cbPttMethod->Connect(wxEVT_TEXT, wxCommandEventHandler(OptionsDlg::OnHamlibPttMethodChanged), NULL, this);

    // Audio tab events
    m_btnSoundCard1InTest->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnSoundCard1InTest), NULL, this);
    m_btnSoundCard1OutTest->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnSoundCard1OutTest), NULL, this);
    m_btnSoundCard2InTest->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnSoundCard2InTest), NULL, this);
    m_btnSoundCard2OutTest->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnSoundCard2OutTest), NULL, this);
    m_lcSoundCard1InDevice->Connect(wxEVT_LIST_ITEM_SELECTED, wxListEventHandler(OptionsDlg::OnSoundCard1InDeviceSelect), NULL, this);
    m_lcSoundCard1OutDevice->Connect(wxEVT_LIST_ITEM_SELECTED, wxListEventHandler(OptionsDlg::OnSoundCard1OutDeviceSelect), NULL, this);
    m_lcSoundCard2InDevice->Connect(wxEVT_LIST_ITEM_SELECTED, wxListEventHandler(OptionsDlg::OnSoundCard2InDeviceSelect), NULL, this);
    m_lcSoundCard2OutDevice->Connect(wxEVT_LIST_ITEM_SELECTED, wxListEventHandler(OptionsDlg::OnSoundCard2OutDeviceSelect), NULL, this);
    m_ckTxReceiveOnly->Connect(wxEVT_CHECKBOX, wxCommandEventHandler(OptionsDlg::OnTxReceiveOnlyChanged), NULL, this);
    m_btnRefreshRxAudio->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnRefreshAudioDevices), NULL, this);
    m_btnRefreshTxAudio->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnRefreshAudioDevices), NULL, this);

    event_in_serial = 0;
    event_out_serial = 0;
}

//-------------------------------------------------------------------------
// ~OptionsDlg()
//-------------------------------------------------------------------------
OptionsDlg::~OptionsDlg()
{

    // Disconnect Events

    this->Disconnect(wxEVT_INIT_DIALOG, wxInitDialogEventHandler(OptionsDlg::OnInitDialog));

    m_sdbSizer5OK->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnOK), NULL, this);
    m_sdbSizer5Cancel->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnCancel), NULL, this);
    m_sdbSizer5Apply->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnApply), NULL, this);

    m_buttonChooseVoiceKeyerWaveFilePath->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnChooseVoiceKeyerWaveFilePath), NULL, this);
    m_buttonChooseQuickRecordRawPath->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnChooseQuickRecordPath), NULL, this);
    m_buttonChooseQuickRecordDecodedPath->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnChooseQuickRecordPath), NULL, this);
    m_buttonChooseCsvLogFilePath->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnChooseCsvLogFilePath), NULL, this);

    m_BtnFifoReset->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnFifoReset), NULL, this);

#ifdef __WXMSW__
    m_ckboxDebugConsole->Disconnect(wxEVT_COMMAND_CHECKBOX_CLICKED, wxScrollEventHandler(OptionsDlg::OnDebugConsole), NULL, this);
#endif
    
    m_ckboxReportingEnable->Disconnect(wxEVT_COMMAND_CHECKBOX_CLICKED, wxCommandEventHandler(OptionsDlg::OnReportingEnable), NULL, this);
    m_ckboxFreeDVReporterEnable->Disconnect(wxEVT_COMMAND_CHECKBOX_CLICKED, wxCommandEventHandler(OptionsDlg::OnReportingEnable), NULL, this);
    m_ckboxUDPReportingEnable->Disconnect(wxEVT_COMMAND_CHECKBOX_CLICKED, wxCommandEventHandler(OptionsDlg::OnReportingEnable), NULL, this);
    m_ckboxUDPBroadcastEnable->Disconnect(wxEVT_COMMAND_CHECKBOX_CLICKED, wxCommandEventHandler(OptionsDlg::OnReportingEnable), NULL, this);
    m_ckboxTone->Disconnect(wxEVT_COMMAND_CHECKBOX_CLICKED, wxCommandEventHandler(OptionsDlg::OnToneStateEnable), NULL, this);
        
    m_ckboxEnableFreqModeChanges->Disconnect(wxEVT_RADIOBUTTON, wxCommandEventHandler(OptionsDlg::OnFreqModeChangeEnable), NULL, this);
    m_ckboxEnableFreqChangesOnly->Disconnect(wxEVT_RADIOBUTTON, wxCommandEventHandler(OptionsDlg::OnFreqModeChangeEnable), NULL, this);
    m_ckboxNoFreqModeChanges->Disconnect(wxEVT_RADIOBUTTON, wxCommandEventHandler(OptionsDlg::OnFreqModeChangeEnable), NULL, this);

    m_ckboxEnableSpacebarForPTT->Disconnect(wxEVT_COMMAND_CHECKBOX_CLICKED, wxCommandEventHandler(OptionsDlg::OnEnableSpacebarForPTT), NULL, this);
    m_btnSetPTTKey->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnSetPTTKey), NULL, this);
    m_txtPTTKeyName->Unbind(wxEVT_KEY_DOWN, &OptionsDlg::OnPTTKeyCapture, this);
    m_txtPTTKeyName->Unbind(wxEVT_CHAR, &OptionsDlg::OnPTTKeyCapture, this);
    this->Unbind(wxEVT_CHAR_HOOK, &OptionsDlg::OnDialogCharHook, this);
    
    m_freqList->Disconnect(wxEVT_LISTBOX, wxCommandEventHandler(OptionsDlg::OnReportingFreqSelectionChange), NULL, this);
    m_txtCtrlNewFrequency->Disconnect(wxEVT_TEXT, wxCommandEventHandler(OptionsDlg::OnReportingFreqTextChange), NULL, this);
    m_freqListAdd->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnReportingFreqAdd), NULL, this);
    m_freqListRemove->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnReportingFreqRemove), NULL, this);

    // Radio tab events
    m_chRigControl->Disconnect(wxEVT_CHOICE, wxCommandEventHandler(OptionsDlg::OnRigControlChanged), NULL, this);
    m_tcTciHost->Disconnect(wxEVT_TEXT, wxCommandEventHandler(OptionsDlg::OnTciServerChanged), NULL, this);
    m_tcTciPort->Disconnect(wxEVT_TEXT, wxCommandEventHandler(OptionsDlg::OnTciServerChanged), NULL, this);
    m_cbTciTrx->Disconnect(wxEVT_COMBOBOX, wxCommandEventHandler(OptionsDlg::OnTciServerChanged), NULL, this);
    m_ckUsePTTInput->Disconnect(wxEVT_COMMAND_CHECKBOX_CLICKED, wxCommandEventHandler(OptionsDlg::PTTUseSerialInputClicked), NULL, this);
    m_btnCm108Refresh->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnCm108Refresh), NULL, this);
    m_cbRigName->Disconnect(wxEVT_COMBOBOX, wxCommandEventHandler(OptionsDlg::HamlibRigNameChanged), NULL, this);
    m_buttonTestPTT->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnTestPTT), NULL, this);
    m_cbSerialPort->Disconnect(wxEVT_TEXT, wxCommandEventHandler(OptionsDlg::OnHamlibSerialPortChanged), NULL, this);
    m_cbPttMethod->Disconnect(wxEVT_TEXT, wxCommandEventHandler(OptionsDlg::OnHamlibPttMethodChanged), NULL, this);

    // Audio tab events
    m_btnSoundCard1InTest->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnSoundCard1InTest), NULL, this);
    m_btnSoundCard1OutTest->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnSoundCard1OutTest), NULL, this);
    m_btnSoundCard2InTest->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnSoundCard2InTest), NULL, this);
    m_btnSoundCard2OutTest->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnSoundCard2OutTest), NULL, this);
    m_lcSoundCard1InDevice->Disconnect(wxEVT_LIST_ITEM_SELECTED, wxListEventHandler(OptionsDlg::OnSoundCard1InDeviceSelect), NULL, this);
    m_lcSoundCard1OutDevice->Disconnect(wxEVT_LIST_ITEM_SELECTED, wxListEventHandler(OptionsDlg::OnSoundCard1OutDeviceSelect), NULL, this);
    m_lcSoundCard2InDevice->Disconnect(wxEVT_LIST_ITEM_SELECTED, wxListEventHandler(OptionsDlg::OnSoundCard2InDeviceSelect), NULL, this);
    m_lcSoundCard2OutDevice->Disconnect(wxEVT_LIST_ITEM_SELECTED, wxListEventHandler(OptionsDlg::OnSoundCard2OutDeviceSelect), NULL, this);
    m_ckTxReceiveOnly->Disconnect(wxEVT_CHECKBOX, wxCommandEventHandler(OptionsDlg::OnTxReceiveOnlyChanged), NULL, this);
    m_btnRefreshRxAudio->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnRefreshAudioDevices), NULL, this);
    m_btnRefreshTxAudio->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(OptionsDlg::OnRefreshAudioDevices), NULL, this);

    // A Test PTT still running would otherwise wait for a dialog that isn't
    // there to tell it it's over, holding the radio while it does.
    endTestPtt_();

    if (m_audioPlotThread != nullptr)
    {
        m_audioPlotThread->join();
        delete m_audioPlotThread;
        m_audioPlotThread = nullptr;
    }
}

// Ends a Test PTT and waits for its thread to hand the radio off. Its
// controller can live on after that (see OnTestPTT()), so the gate is closed
// first: wxWidgets drops what this dialog had queued, and the gate stops
// anything new being queued for it.
void OptionsDlg::endTestPtt_()
{
    // First, so that nothing a controller still running does from here on
    // (an error from a slow connect, say) reaches this dialog.
    m_testPttGate->close();

    if (m_testPttFinished == nullptr) return;

    {
        std::lock_guard<std::mutex> lk(*m_testPttMtx);
        *m_testPttFinished = true;
    }
    m_testPttCv->notify_all();

    if (m_testPttThread.joinable()) m_testPttThread.join();

    m_testPttFinished = nullptr;
}

// Settings is hidden rather than destroyed when it's closed, and shown again
// next time. A Test PTT still waiting for the radio would leave everything
// greyed out until FreeDV was restarted, so a TCI one is ended here, as is a
// test of the connection to a TCI server.
void OptionsDlg::EndModal(int retCode)
{
    m_tciTest->cancel();
    endTciTestPtt_();
    wxDialog::EndModal(retCode);
}

// Tells a TCI Test PTT it's over without waiting for it: its thread lets go
// of the radio, unkeying it if need be, and makes Test PTT usable again. Not
// done for the others: those keep the radio keyed until their own handlers
// unkey it, and their controller can be gone before that.
void OptionsDlg::endTciTestPtt_()
{
    if (!m_testPttIsTci || m_testPttFinished == nullptr) return;

    {
        std::lock_guard<std::mutex> lk(*m_testPttMtx);
        *m_testPttFinished = true;
    }
    m_testPttCv->notify_all();
}


//-------------------------------------------------------------------------
// ExchangeData()
//-------------------------------------------------------------------------
void OptionsDlg::ExchangeData(int inout, bool storePersistent)
{
    if(inout == EXCHANGE_DATA_IN)
    {
        // What's shown is a copy of the configuration, which nothing else
        // changes: what the user changes in it is merged into the one FreeDV
        // runs with on OK or Apply (see below), leaving anything else
        // changed meanwhile (e.g. the frequency, from the radio) as it is.
        originalConfig_.copyFrom(wxGetApp().appConfiguration);
        editedConfig_.copyFrom(wxGetApp().appConfiguration);

        // Radio tab
        populatePortList();
        m_ckLeftChannelVoxTone->SetValue(editedConfig_.rigControlConfiguration.leftChannelVoxTone);

        m_rigControlChoice->select(RigControlChoice::FromConfiguration(editedConfig_.rigControlConfiguration));
        m_cbRigName->SetSelection(wxGetApp().m_intHamlibRig);
        resetIcomCIVStatus();
        m_cbSerialPort->SetValue(editedConfig_.rigControlConfiguration.hamlibSerialPort);
        m_cbPttSerialPort->SetValue(editedConfig_.rigControlConfiguration.hamlibPttSerialPort);

        {
            auto selectedRig = m_cbRigName->GetCurrentSelection();
            if (selectedRig >= 0)
            {
                auto minBaudRate = HamlibRigController::GetMinimumSerialBaudRate(selectedRig);
                auto maxBaudRate = HamlibRigController::GetMaximumSerialBaudRate(selectedRig);
                populateBaudRateList(minBaudRate, maxBaudRate);
            }
            else
            {
                populateBaudRateList();
            }
        }
        if (editedConfig_.rigControlConfiguration.hamlibSerialRate == 0) {
            m_cbSerialRate->SetSelection(0);
        } else {
            m_cbSerialRate->SetValue(wxString::Format(wxT("%i"), editedConfig_.rigControlConfiguration.hamlibSerialRate.get()));
        }

        m_tcIcomCIVHex->SetValue(wxString::Format(wxT("%02X"), editedConfig_.rigControlConfiguration.hamlibIcomCIVAddress.get()));
        // Anything the list doesn't offer (a hand-edited config, say) falls
        // back to "Default".
        m_cbSerialHandshake->SetSelection(HamlibRigController::SerialHandshakeIndex(
            std::string(editedConfig_.rigControlConfiguration.hamlibSerialHandshake.get().ToUTF8())));
        m_cbPttMethod->SetSelection((int)editedConfig_.rigControlConfiguration.hamlibPTTType);
        m_ckForceRTSOn->SetValue(editedConfig_.rigControlConfiguration.hamlibForceRTSOn);
        m_ckForceDTROn->SetValue(editedConfig_.rigControlConfiguration.hamlibForceDTROn);

        m_cbCtlDevicePath->SetValue(editedConfig_.rigControlConfiguration.serialPTTPort);
        m_rbUseRTS->SetValue(editedConfig_.rigControlConfiguration.serialPTTUseRTS);
        m_ckRTSPos->SetValue(editedConfig_.rigControlConfiguration.serialPTTPolarityRTS);
        m_rbUseDTR->SetValue(editedConfig_.rigControlConfiguration.serialPTTUseDTR);
        m_ckDTRPos->SetValue(editedConfig_.rigControlConfiguration.serialPTTPolarityDTR);

        m_ckUsePTTInput->SetValue(editedConfig_.rigControlConfiguration.useSerialPTTInput);
        m_cbCtlDevicePathPttIn->SetValue(editedConfig_.rigControlConfiguration.serialPTTInputPort);
        m_ckCTSPos->SetValue(editedConfig_.rigControlConfiguration.serialPTTInputPolarityCTS);

        m_cm108DeviceList->populate({
            editedConfig_.rigControlConfiguration.cm108PTTDevicePath,
            editedConfig_.rigControlConfiguration.cm108PTTVendorId,
            editedConfig_.rigControlConfiguration.cm108PTTProductId });
        m_cbCm108Gpio->SetSelection((int)editedConfig_.rigControlConfiguration.cm108PTTGpio.get() - Cm108PttController::MIN_GPIO);

#if defined(WIN32)
        m_cbOmniRigRigId->SetSelection(editedConfig_.rigControlConfiguration.omniRigRigId);
#endif

        m_tcTciHost->SetValue(editedConfig_.rigControlConfiguration.tciHost);
        m_tcTciPort->SetValue(wxString::Format("%u", editedConfig_.rigControlConfiguration.tciPort.get()));
        auto tciTrx = (int)editedConfig_.rigControlConfiguration.tciTrx.get();
        m_cbTciTrx->SetSelection(tciTrx < (int)m_cbTciTrx->GetCount() ? tciTrx : 0);

        updateRadioControlState();

        // Populate FreeDV Reporter color settings
        wxColour rxBackgroundColor(editedConfig_.reportingConfiguration.freedvReporterRxRowBackgroundColor);
        wxColour rxForegroundColor(editedConfig_.reportingConfiguration.freedvReporterRxRowForegroundColor);
        wxColour txBackgroundColor(editedConfig_.reportingConfiguration.freedvReporterTxRowBackgroundColor);
        wxColour txForegroundColor(editedConfig_.reportingConfiguration.freedvReporterTxRowForegroundColor);
        wxColour msgBackgroundColor(editedConfig_.reportingConfiguration.freedvReporterMsgRowBackgroundColor);
        wxColour msgForegroundColor(editedConfig_.reportingConfiguration.freedvReporterMsgRowForegroundColor);

        m_freedvReporterRxBackgroundColor->SetColour(rxBackgroundColor);
        m_freedvReporterRxForegroundColor->SetColour(rxForegroundColor);
        m_freedvReporterTxBackgroundColor->SetColour(txBackgroundColor);
        m_freedvReporterTxForegroundColor->SetColour(txForegroundColor);
        m_freedvReporterMsgBackgroundColor->SetColour(msgBackgroundColor);
        m_freedvReporterMsgForegroundColor->SetColour(msgForegroundColor);

        // Populate reporting frequency list: kept as dial frequencies, shown
        // as the main window shows them.
        freqListOffsetHz_ = wxGetApp().frequencyDisplayOffsetHz();
        bool listAsKhz = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz;
        for (auto& item : editedConfig_.reportingConfiguration.reportingFrequencyList.get())
        {
            wxString shown = freqListOffsetHz_ != 0 ? ReportingConfiguration::OffsetDisplayedFrequency(item, listAsKhz, freqListOffsetHz_) : item;
            m_freqList->Append(shown.IsEmpty() ? item : shown);
        }
        if (freqListOffsetHz_ != 0)
        {
            m_labelEnterFreq->SetLabel(listAsKhz ? _("Enter center frequency (kHz):") : _("Enter center frequency (MHz):"));
        }
        else
        {
            m_labelEnterFreq->SetLabel(listAsKhz ? _("Enter frequency (kHz):") : _("Enter frequency (MHz):"));
        }
        
        m_ckboxEnableSpacebarForPTT->SetValue(editedConfig_.enableSpaceBarForPTT);
        m_ckboxPTTMomentaryMode->SetValue(editedConfig_.pttMomentaryMode);
        m_selectedPTTKeyCode = editedConfig_.pttKeyCode;
        m_capturingPTTKey = false;
        m_txtPTTKeyName->SetValue(getPTTKeyName(m_selectedPTTKeyCode));
        m_txtPTTKeyName->SetEditable(false);
        bool pttEnabled = editedConfig_.enableSpaceBarForPTT;
        m_txtPTTKeyName->Enable(pttEnabled);
        m_btnSetPTTKey->Enable(pttEnabled);
        m_txtTxRxDelayMilliseconds->SetValue(wxString::Format("%d", editedConfig_.txRxDelayMilliseconds.get()));

        m_ckboxTOTTimerEnabled->SetValue(editedConfig_.rigControlConfiguration.totTimerEnabled);
        m_txtTOTTimerSecs->SetValue(wxString::Format("%d", editedConfig_.rigControlConfiguration.totTimerSecs.get()));
        m_txtTOTTimerSecs->Enable(editedConfig_.rigControlConfiguration.totTimerEnabled);

        m_ckboxUseAnalogModes->SetValue(editedConfig_.rigControlConfiguration.hamlibUseAnalogModes);
        m_ckboxSaveRestoreFrequency->SetValue(editedConfig_.rigControlConfiguration.hamlibSaveRestoreFrequency);
        m_ckboxEnableFreqModeChanges->SetValue(editedConfig_.rigControlConfiguration.hamlibEnableFreqModeChanges);
        m_ckboxEnableFreqChangesOnly->SetValue(editedConfig_.rigControlConfiguration.hamlibEnableFreqChangesOnly);
        m_ckboxNoFreqModeChanges->SetValue(!editedConfig_.rigControlConfiguration.hamlibEnableFreqModeChanges && !editedConfig_.rigControlConfiguration.hamlibEnableFreqChangesOnly);
        m_ckboxFrequencyEntryAsKHz->SetValue(editedConfig_.reportingConfiguration.reportingFrequencyAsKhz);
        m_rbFrequencyDial->SetValue(!editedConfig_.reportingConfiguration.reportingFrequencyAsCentre);
        m_rbFrequencyCentre->SetValue(editedConfig_.reportingConfiguration.reportingFrequencyAsCentre);
        
        /* Plot settings */
        m_cbxNumSpectrumAveraging->SetSelection(editedConfig_.currentSpectrumAveraging);
         
        /* Voice Keyer */

        m_txtCtrlVoiceKeyerWaveFilePath->SetValue(editedConfig_.voiceKeyerWaveFilePath);
        m_txtCtrlVoiceKeyerRxPause->SetValue(wxString::Format(wxT("%i"), editedConfig_.voiceKeyerRxPause.get()));
        m_txtCtrlVoiceKeyerRepeats->SetValue(wxString::Format(wxT("%i"), editedConfig_.voiceKeyerRepeats.get()));

        m_txtCtrlQuickRecordRawPath->SetValue(editedConfig_.quickRecordRawPath);
        m_txtCtrlQuickRecordDecodedPath->SetValue(editedConfig_.quickRecordDecodedPath);

        // Audio device selection. The TCI sound device is listed while TCI
        // is chosen (see updateTciAudioDevices_()).
        updateTciAudioServer_();
        tciAudioListed_ = rigControlIs_(RigControlChoice::TCI);
        populateAudioDeviceList(m_lcSoundCard1InDevice,  IAudioEngine::AUDIO_ENGINE_IN);
        populateAudioDeviceList(m_lcSoundCard1OutDevice, IAudioEngine::AUDIO_ENGINE_OUT);
        populateAudioDeviceList(m_lcSoundCard2InDevice,  IAudioEngine::AUDIO_ENGINE_IN);
        populateAudioDeviceList(m_lcSoundCard2OutDevice, IAudioEngine::AUDIO_ENGINE_OUT);

        selectListDevice(m_lcSoundCard1InDevice, m_tcSoundCard1InDevice, editedConfig_.audioConfiguration.soundCard1In.deviceName);
        selectListDevice(m_lcSoundCard2InDevice, m_tcSoundCard2InDevice, editedConfig_.audioConfiguration.soundCard2In.deviceName);

        {
            wxString sc2in  = editedConfig_.audioConfiguration.soundCard2In.deviceName;
            wxString sc2out = editedConfig_.audioConfiguration.soundCard2Out.deviceName;
            bool rxOnly = (sc2in.IsEmpty() || sc2in == "none") &&
                          (sc2out.IsEmpty() || sc2out == "none");
            m_ckTxReceiveOnly->SetValue(rxOnly);
            if (rxOnly)
            {
                // 1-card mode: SC1Out is speakers
                selectListDevice(m_lcSoundCard1OutDevice, m_tcSoundCard1OutDevice, editedConfig_.audioConfiguration.soundCard1Out.deviceName);
            }
            else
            {
                // 2-card mode: SC2Out is speakers, SC1Out is radio TX output
                selectListDevice(m_lcSoundCard1OutDevice, m_tcSoundCard1OutDevice, editedConfig_.audioConfiguration.soundCard2Out.deviceName);
                selectListDevice(m_lcSoundCard2OutDevice, m_tcSoundCard2OutDevice, editedConfig_.audioConfiguration.soundCard1Out.deviceName);
            }
            m_lcSoundCard2InDevice->Enable(!rxOnly);
            m_tcSoundCard2InDevice->Enable(!rxOnly);
            m_lcSoundCard2OutDevice->Enable(!rxOnly);
            m_tcSoundCard2OutDevice->Enable(!rxOnly);
            m_btnSoundCard2InTest->Enable(!rxOnly);
            m_btnSoundCard2OutTest->Enable(!rxOnly);
        }

        m_ckHalfDuplex->SetValue(editedConfig_.halfDuplexMode);

        m_ckboxTone->SetValue(wxGetApp().m_tone);
        m_txtToneFreqHz->SetValue(wxString::Format(wxT("%i"),wxGetApp().m_tone_freq_hz.load(std::memory_order_acquire)));
        m_txtToneAmplitude->SetValue(wxString::Format(wxT("%i"),wxGetApp().m_tone_amplitude.load(std::memory_order_acquire)));

        m_txtCtrlFifoSize->SetValue(wxString::Format(wxT("%i"),editedConfig_.fifoSizeMs.get()));

        m_ckboxTxRxDumpFifoState->SetValue(g_dump_fifo_state.load(std::memory_order_relaxed));
        m_ckboxVerbose->SetValue(editedConfig_.debugVerbose);
        m_showDecodeStats->SetValue(editedConfig_.showDecodeStats);

        m_experimentalFeatures->SetValue(editedConfig_.experimentalFeatures);

        m_ckboxAutoStartOnLaunch->SetValue(editedConfig_.autoStartOnLaunch);

#ifdef __WXMSW__
        m_ckboxDebugConsole->SetValue(editedConfig_.debugConsoleEnabled);
#endif
        
        // General reporting config
        m_ckboxReportingEnable->SetValue(editedConfig_.reportingConfiguration.reportingEnabled);
        m_txt_callsign->SetValue(editedConfig_.reportingConfiguration.reportingCallsign);
        m_txt_grid_square->SetValue(editedConfig_.reportingConfiguration.reportingGridSquare);
        m_ckboxManualFrequencyReporting->SetValue(editedConfig_.reportingConfiguration.manualFrequencyReporting);
        
        // PSK Reporter options
        m_ckboxPskReporterEnable->SetValue(editedConfig_.reportingConfiguration.pskReporterEnabled);
        
        // FreeDV Reporter options
        m_ckboxFreeDVReporterEnable->SetValue(editedConfig_.reportingConfiguration.freedvReporterEnabled);
        m_freedvReporterHostname->SetValue(editedConfig_.reportingConfiguration.freedvReporterHostname);
        m_ckboxFreeDVReporterUseTls->SetValue(editedConfig_.reportingConfiguration.freedvReporterUseTls);
        m_useMetricDistances->SetValue(editedConfig_.reportingConfiguration.useMetricDistances);
        m_useCardinalDirections->SetValue(editedConfig_.reportingConfiguration.reportingDirectionAsCardinal);
        m_ckboxFreeDVReporterForceReceiveOnly->SetValue(editedConfig_.reportingConfiguration.freedvReporterForceReceiveOnly);
        
        // UDP reporting options
        m_ckboxUDPReportingEnable->SetValue(editedConfig_.reportingConfiguration.udpReportingEnabled);
        m_udpHostname->SetValue(editedConfig_.reportingConfiguration.udpReportingHostname);
        m_udpPort->SetValue(wxString::Format(wxT("%i"), editedConfig_.reportingConfiguration.udpReportingPort.get()));

        // UDP broadcast options (UdpReporter)
        m_ckboxUDPBroadcastEnable->SetValue(editedConfig_.reportingConfiguration.udpBroadcastEnabled);
        m_udpBroadcastAddress->SetValue(editedConfig_.reportingConfiguration.udpBroadcastAddress);
        m_udpBroadcastPort->SetValue(wxString::Format(wxT("%i"), editedConfig_.reportingConfiguration.udpBroadcastPort.get()));

        // CSV log file path
        m_txtCtrlCsvLogFilePath->SetValue(editedConfig_.reportingConfiguration.csvLogFilePath);

        // Callsign list config
        m_ckbox_use_utc_time->SetValue(editedConfig_.reportingConfiguration.useUTCForReporting);
        
        // Stats reset time
        m_statsResetTime->SetValue(wxString::Format(wxT("%i"), editedConfig_.statsResetTimeSecs.get()));
        
        // Waterfall color
        switch (editedConfig_.waterfallColor)
        {
            case 1:
                m_waterfallColorScheme1->SetValue(false);
                m_waterfallColorScheme2->SetValue(true);
                m_waterfallColorScheme3->SetValue(false);
                break;
            case 2:
                m_waterfallColorScheme1->SetValue(false);
                m_waterfallColorScheme2->SetValue(false);
                m_waterfallColorScheme3->SetValue(true);
                break;
            case 0:
            default:
                m_waterfallColorScheme1->SetValue(true);
                m_waterfallColorScheme2->SetValue(false);
                m_waterfallColorScheme3->SetValue(false);
                break;
        };
        
        if (m_waterfallColorScheme1->GetValue())
        {
            editedConfig_.waterfallColor = 0;
        }
        else if (m_waterfallColorScheme2->GetValue())
        {
            editedConfig_.waterfallColor = 1;
        }
        else if (m_waterfallColorScheme3->GetValue())
        {
            editedConfig_.waterfallColor = 2;
        }
        
        // (Says "center" when the list shows centre frequencies, as set above.)
        if (freqListOffsetHz_ != 0)
        {
            m_labelEnterFreq->SetLabel(editedConfig_.reportingConfiguration.reportingFrequencyAsKhz ?
                _("Enter center frequency (kHz):") : _("Enter center frequency (MHz):"));
        }
        else if (editedConfig_.reportingConfiguration.reportingFrequencyAsKhz)
        {
            m_labelEnterFreq->SetLabel(_("Enter frequency (kHz):"));
        }
        else
        {
            m_labelEnterFreq->SetLabel(_("Enter frequency (MHz):"));
        }
        
        // Update control state based on checkbox state.
        updateReportingState();
        updateToneState();
        updateRigControlState();

        wxCommandEvent tmpEvent;
        OnReportingFreqTextChange(tmpEvent);
    }

    if(inout == EXCHANGE_DATA_OUT)
    {
        // Populate FreeDV Reporter color settings
        wxColour rxBackgroundColor = m_freedvReporterRxBackgroundColor->GetColour();
        editedConfig_.reportingConfiguration.freedvReporterRxRowBackgroundColor = rxBackgroundColor.GetAsString(wxC2S_HTML_SYNTAX);

        wxColour rxForegroundColor = m_freedvReporterRxForegroundColor->GetColour();
        editedConfig_.reportingConfiguration.freedvReporterRxRowForegroundColor = rxForegroundColor.GetAsString(wxC2S_HTML_SYNTAX);

        wxColour txBackgroundColor = m_freedvReporterTxBackgroundColor->GetColour();
        editedConfig_.reportingConfiguration.freedvReporterTxRowBackgroundColor = txBackgroundColor.GetAsString(wxC2S_HTML_SYNTAX);

        wxColour txForegroundColor = m_freedvReporterTxForegroundColor->GetColour();
        editedConfig_.reportingConfiguration.freedvReporterTxRowForegroundColor = txForegroundColor.GetAsString(wxC2S_HTML_SYNTAX);

        wxColour msgBackgroundColor = m_freedvReporterMsgBackgroundColor->GetColour();
        editedConfig_.reportingConfiguration.freedvReporterMsgRowBackgroundColor = msgBackgroundColor.GetAsString(wxC2S_HTML_SYNTAX);

        wxColour msgForegroundColor = m_freedvReporterMsgForegroundColor->GetColour();
        editedConfig_.reportingConfiguration.freedvReporterMsgRowForegroundColor = msgForegroundColor.GetAsString(wxC2S_HTML_SYNTAX);

        // Save new reporting frequency list.
        std::vector<wxString> tmpList;
        tmpList.reserve(m_freqList->GetCount());
        for (unsigned int index = 0; index < m_freqList->GetCount(); index++)
        {
            wxString item = m_freqList->GetString(index);
            if (freqListOffsetHz_ != 0)
            {
                // Back to the dial frequency it's kept as.
                wxString dial = ReportingConfiguration::OffsetDisplayedFrequency(
                    item, wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz, -freqListOffsetHz_);
                // One the offset can't apply to (not a frequency, or below
                // the offset) was shown as it's stored, so it's kept as it
                // is, as it would be with Dial.
                if (!dial.IsEmpty())
                {
                    item = dial;
                }
            }
            tmpList.push_back(item);
        }
        editedConfig_.reportingConfiguration.reportingFrequencyList = tmpList;
        
        editedConfig_.enableSpaceBarForPTT = m_ckboxEnableSpacebarForPTT->GetValue();
        editedConfig_.pttKeyCode = m_selectedPTTKeyCode;
        editedConfig_.pttMomentaryMode = m_ckboxPTTMomentaryMode->GetValue();

        long long number;
        if (ReadWholeNumber(m_txtTxRxDelayMilliseconds->GetValue(), number))
        {
            editedConfig_.txRxDelayMilliseconds = Clamped<int>(number, INT_MIN, INT_MAX);
        }

        editedConfig_.rigControlConfiguration.totTimerEnabled = m_ckboxTOTTimerEnabled->GetValue();
        if (ReadWholeNumber(m_txtTOTTimerSecs->GetValue(), number))
        {
            // (At least a second when it's typed in, as before.)
            editedConfig_.rigControlConfiguration.totTimerSecs = Clamped<int>(number, 1, INT_MAX);
        }

        editedConfig_.rigControlConfiguration.hamlibUseAnalogModes = m_ckboxUseAnalogModes->GetValue();
        editedConfig_.rigControlConfiguration.hamlibSaveRestoreFrequency = m_ckboxSaveRestoreFrequency->GetValue();
        
        editedConfig_.rigControlConfiguration.hamlibEnableFreqModeChanges = m_ckboxEnableFreqModeChanges->GetValue();
        editedConfig_.rigControlConfiguration.hamlibEnableFreqChangesOnly = m_ckboxEnableFreqChangesOnly->GetValue();
        
        editedConfig_.halfDuplexMode = m_ckHalfDuplex->GetValue();
        
        /* Plot settings */
        editedConfig_.currentSpectrumAveraging = m_cbxNumSpectrumAveraging->GetSelection();
        
        /* Voice Keyer */

        editedConfig_.voiceKeyerWaveFilePath = m_txtCtrlVoiceKeyerWaveFilePath->GetValue();
        
        if (ReadWholeNumber(m_txtCtrlVoiceKeyerRxPause->GetValue(), number))
        {
            editedConfig_.voiceKeyerRxPause = Clamped<int>(number, INT_MIN, INT_MAX);
        }
        if (ReadWholeNumber(m_txtCtrlVoiceKeyerRepeats->GetValue(), number))
        {
            editedConfig_.voiceKeyerRepeats = Clamped<int>(number, INT_MIN, INT_MAX);
        }
        
        editedConfig_.quickRecordRawPath = m_txtCtrlQuickRecordRawPath->GetValue();
        editedConfig_.quickRecordDecodedPath = m_txtCtrlQuickRecordDecodedPath->GetValue();

        // Audio device config — save names and look up default sample rates.
        // Mapping: 1-card (receive-only): SC1Out = speakers, SC2* = "none"
        //          2-card (RX+TX):        SC1Out = radio TX, SC2Out = speakers
        {
            auto audioEngine = AudioEngineFactory::GetAudioEngine();
            audioEngine->start();

            auto getSR = [&](const wxString& name, IAudioEngine::AudioDirection dir) -> int {
                if (name.IsEmpty() || name == "none") return 0;
                for (auto& dev : audioEngine->getAudioDeviceList(dir))
                    if (dev.name.IsSameAs(name)) return dev.defaultSampleRate;
                return 0;
            };

            wxString sc1in   = getSelectedAudioDeviceName(m_tcSoundCard1InDevice);
            wxString spk     = getSelectedAudioDeviceName(m_tcSoundCard1OutDevice); // "Output From Computer To Speaker/Headphones"
            wxString sc2in   = getSelectedAudioDeviceName(m_tcSoundCard2InDevice);
            wxString radioTx = getSelectedAudioDeviceName(m_tcSoundCard2OutDevice); // "Output From Computer To Radio"

            if (m_ckTxReceiveOnly->GetValue())
            {
                editedConfig_.audioConfiguration.soundCard1In.deviceName  = sc1in;
                editedConfig_.audioConfiguration.soundCard1Out.deviceName = spk;
                editedConfig_.audioConfiguration.soundCard2In.deviceName  = "none";
                editedConfig_.audioConfiguration.soundCard2Out.deviceName = "none";
                int r;
                r = getSR(sc1in, IAudioEngine::AUDIO_ENGINE_IN);  if (r > 0) editedConfig_.audioConfiguration.soundCard1In.sampleRate  = r;
                r = getSR(spk,   IAudioEngine::AUDIO_ENGINE_OUT); if (r > 0) editedConfig_.audioConfiguration.soundCard1Out.sampleRate = r;
            }
            else
            {
                editedConfig_.audioConfiguration.soundCard1In.deviceName  = sc1in;
                editedConfig_.audioConfiguration.soundCard1Out.deviceName = radioTx;
                editedConfig_.audioConfiguration.soundCard2In.deviceName  = sc2in;
                editedConfig_.audioConfiguration.soundCard2Out.deviceName = spk;
                int r;
                r = getSR(sc1in,   IAudioEngine::AUDIO_ENGINE_IN);  if (r > 0) editedConfig_.audioConfiguration.soundCard1In.sampleRate  = r;
                r = getSR(radioTx, IAudioEngine::AUDIO_ENGINE_OUT); if (r > 0) editedConfig_.audioConfiguration.soundCard1Out.sampleRate = r;
                r = getSR(sc2in,   IAudioEngine::AUDIO_ENGINE_IN);  if (r > 0) editedConfig_.audioConfiguration.soundCard2In.sampleRate  = r;
                r = getSR(spk,     IAudioEngine::AUDIO_ENGINE_OUT); if (r > 0) editedConfig_.audioConfiguration.soundCard2Out.sampleRate = r;
            }

            audioEngine->stop();
        }

        wxGetApp().m_tone    = m_ckboxTone->GetValue();
        // The tone is generated from these as they stand: an audible
        // frequency, and a peak a 16 bit sample can hold.
        if (ReadWholeNumber(m_txtToneFreqHz->GetValue(), number))
        {
            wxGetApp().m_tone_freq_hz = Clamped<int>(number, 1, 20000);
        }
        if (ReadWholeNumber(m_txtToneAmplitude->GetValue(), number))
        {
            wxGetApp().m_tone_amplitude = Clamped<int>(number, 0, 32767);
        }

        // (Kept within what the FIFOs, allocated from it, can be by the
        // setting itself.)
        if (ReadWholeNumber(m_txtCtrlFifoSize->GetValue(), number))
        {
            editedConfig_.fifoSizeMs = Clamped<int>(number, INT_MIN, INT_MAX);
        }

        g_dump_fifo_state.store(m_ckboxTxRxDumpFifoState->GetValue(), std::memory_order_relaxed);
        editedConfig_.debugVerbose = m_ckboxVerbose->GetValue();

        editedConfig_.showDecodeStats = m_showDecodeStats->GetValue();
        
        editedConfig_.autoStartOnLaunch = m_ckboxAutoStartOnLaunch->GetValue();

#ifdef __WXMSW__
        editedConfig_.debugConsoleEnabled = m_ckboxDebugConsole->GetValue();
#endif

        editedConfig_.experimentalFeatures = m_experimentalFeatures->GetValue();

        // General reporting config
        editedConfig_.reportingConfiguration.reportingEnabled = m_ckboxReportingEnable->GetValue();
        // (FreeDV Reporter's server refuses a callsign that isn't in the usual
        // format, and FreeDV then can't report at all. So one like that isn't
        // saved, and the callsign FreeDV already had is used. The box shows in
        // red when this is about to happen.)
        editedConfig_.reportingConfiguration.reportingCallsign =
            Callsign::AcceptedValue(m_txt_callsign->GetValue(),
                                    editedConfig_.reportingConfiguration.reportingCallsign);
        // (With reporting on, OK and Apply only get here with a grid square
        // that is one - see checkReportingSettings_(). With it off, a typo
        // like "DM1", or a non-locator an older version saved, isn't saved:
        // the grid square FreeDV already had is kept, as with the ports
        // below. The box shows in red when this is about to happen.)
        editedConfig_.reportingConfiguration.reportingGridSquare =
            GridSquare::AcceptedValue(m_txt_grid_square->GetValue(),
                                      editedConfig_.reportingConfiguration.reportingGridSquare);
        editedConfig_.reportingConfiguration.manualFrequencyReporting = m_ckboxManualFrequencyReporting->GetValue();
        
        // PSK Reporter options
        editedConfig_.reportingConfiguration.pskReporterEnabled = m_ckboxPskReporterEnable->GetValue();
        
        // FreeDV Reporter options
        editedConfig_.reportingConfiguration.freedvReporterEnabled = m_ckboxFreeDVReporterEnable->GetValue();
        editedConfig_.reportingConfiguration.freedvReporterHostname = m_freedvReporterHostname->GetValue();
        editedConfig_.reportingConfiguration.freedvReporterUseTls = m_ckboxFreeDVReporterUseTls->GetValue();
        editedConfig_.reportingConfiguration.useMetricDistances = m_useMetricDistances->GetValue();
        editedConfig_.reportingConfiguration.freedvReporterForceReceiveOnly = m_ckboxFreeDVReporterForceReceiveOnly->GetValue();
        editedConfig_.reportingConfiguration.reportingDirectionAsCardinal = m_useCardinalDirections->GetValue();
        
        // UDP reporting options
        editedConfig_.reportingConfiguration.udpReportingEnabled = m_ckboxUDPReportingEnable->GetValue();
        editedConfig_.reportingConfiguration.udpReportingHostname = m_udpHostname->GetValue();

        // A port outside 1-65535 isn't one: rather than the nearest one,
        // which isn't what was meant either, the port stays as it was.
        if (ReadWholeNumber(m_udpPort->GetValue(), number) && number >= 1 && number <= 65535)
        {
            editedConfig_.reportingConfiguration.udpReportingPort = (int)number;
        }

        // UDP broadcast options (UdpReporter)
        editedConfig_.reportingConfiguration.udpBroadcastEnabled = m_ckboxUDPBroadcastEnable->GetValue();
        editedConfig_.reportingConfiguration.udpBroadcastAddress = m_udpBroadcastAddress->GetValue();

        if (ReadWholeNumber(m_udpBroadcastPort->GetValue(), number) && number >= 1 && number <= 65535)
        {
            editedConfig_.reportingConfiguration.udpBroadcastPort = (int)number;
        }

        // CSV log file path
        editedConfig_.reportingConfiguration.csvLogFilePath = m_txtCtrlCsvLogFilePath->GetValue();

        // Callsign list config
        editedConfig_.reportingConfiguration.useUTCForReporting = m_ckbox_use_utc_time->GetValue();
        
        // Waterfall color
        if (m_waterfallColorScheme1->GetValue())
        {
            editedConfig_.waterfallColor = 0;
        }
        else if (m_waterfallColorScheme2->GetValue())
        {
            editedConfig_.waterfallColor = 1;
        }
        else if (m_waterfallColorScheme3->GetValue())
        {
            editedConfig_.waterfallColor = 2;
        }
        
        // Stats reset time
        if (ReadWholeNumber(m_statsResetTime->GetValue(), number))
        {
            editedConfig_.statsResetTimeSecs = Clamped<unsigned int>(number, 0, UINT_MAX);
        }
        
        // Radio tab settings
        editedConfig_.rigControlConfiguration.leftChannelVoxTone = m_ckLeftChannelVoxTone->GetValue();

        RigControlChoice::ToConfiguration(m_rigControlChoice->selected(), editedConfig_.rigControlConfiguration);
        wxGetApp().m_intHamlibRig = m_cbRigName->GetSelection();
        editedConfig_.rigControlConfiguration.hamlibRigName =
            (wxGetApp().m_intHamlibRig >= 0) ? HamlibRigController::RigIndexToName(wxGetApp().m_intHamlibRig) : "";
        editedConfig_.rigControlConfiguration.hamlibSerialPort = m_cbSerialPort->GetValue();
        editedConfig_.rigControlConfiguration.hamlibPttSerialPort = m_cbPttSerialPort->GetValue();

        {
            // Empty for Hamlib's own address (0). Otherwise a byte: one
            // that's too big, like a port, isn't rounded to the nearest one.
            wxString civText = m_tcIcomCIVHex->GetValue();
            civText.Trim(true).Trim(false);
            long long hexAddr = 0;
            if (civText.IsEmpty())
            {
                editedConfig_.rigControlConfiguration.hamlibIcomCIVAddress = 0;
            }
            else if (ReadWholeNumber(civText, hexAddr, 16) && hexAddr >= 0 && hexAddr <= 0xFF)
            {
                editedConfig_.rigControlConfiguration.hamlibIcomCIVAddress = (unsigned int)hexAddr;
            }
        }
        {
            wxString rateStr = m_cbSerialRate->GetValue();
            if (rateStr == "default") {
                editedConfig_.rigControlConfiguration.hamlibSerialRate = 0;
            } else if (ReadWholeNumber(rateStr, number) && number > 0) {
                editedConfig_.rigControlConfiguration.hamlibSerialRate = Clamped<unsigned int>(number, 0, UINT_MAX);
            }
        }

        editedConfig_.rigControlConfiguration.hamlibSerialHandshake = wxString::FromUTF8(
            HamlibRigController::SerialHandshakeValue(m_cbSerialHandshake->GetSelection()).c_str());
        editedConfig_.rigControlConfiguration.hamlibPTTType = m_cbPttMethod->GetSelection();
        editedConfig_.rigControlConfiguration.hamlibForceRTSOn = m_ckForceRTSOn->GetValue();
        editedConfig_.rigControlConfiguration.hamlibForceDTROn = m_ckForceDTROn->GetValue();

        editedConfig_.rigControlConfiguration.serialPTTPort = m_cbCtlDevicePath->GetValue();
        editedConfig_.rigControlConfiguration.serialPTTUseRTS = m_rbUseRTS->GetValue();
        editedConfig_.rigControlConfiguration.serialPTTPolarityRTS = m_ckRTSPos->IsChecked();
        editedConfig_.rigControlConfiguration.serialPTTUseDTR = m_rbUseDTR->GetValue();
        editedConfig_.rigControlConfiguration.serialPTTPolarityDTR = m_ckDTRPos->IsChecked();

        editedConfig_.rigControlConfiguration.useSerialPTTInput = m_ckUsePTTInput->IsChecked();
        editedConfig_.rigControlConfiguration.serialPTTInputPort = m_cbCtlDevicePathPttIn->GetValue();
        editedConfig_.rigControlConfiguration.serialPTTInputPolarityCTS = m_ckCTSPos->IsChecked();

        {
            auto device = m_cm108DeviceList->chosen();
            editedConfig_.rigControlConfiguration.cm108PTTDevicePath = device.path;
            editedConfig_.rigControlConfiguration.cm108PTTVendorId = device.vendorId;
            editedConfig_.rigControlConfiguration.cm108PTTProductId = device.productId;
        }
        if (m_cbCm108Gpio->GetSelection() >= 0)
        {
            editedConfig_.rigControlConfiguration.cm108PTTGpio = m_cbCm108Gpio->GetSelection() + Cm108PttController::MIN_GPIO;
        }

#if defined(WIN32)
        editedConfig_.rigControlConfiguration.omniRigRigId = m_cbOmniRigRigId->GetCurrentSelection();
#endif

        // As with the UDP port: a host or port that isn't one leaves the
        // setting as it was.
        wxString tciHost = m_tcTciHost->GetValue();
        tciHost.Trim(true).Trim(false);
        if (!tciHost.IsEmpty())
        {
            editedConfig_.rigControlConfiguration.tciHost = tciHost;
        }
        if (ReadWholeNumber(m_tcTciPort->GetValue(), number) && number >= 1 && number <= 65535)
        {
            editedConfig_.rigControlConfiguration.tciPort = (unsigned int)number;
        }
        if (m_cbTciTrx->GetCurrentSelection() >= 0)
        {
            editedConfig_.rigControlConfiguration.tciTrx = m_cbTciTrx->GetCurrentSelection();
        }

        // The frequency units last, as the frequency list is converted to
        // what's stored using the units it was entered in.
        editedConfig_.reportingConfiguration.reportingFrequencyAsKhz = m_ckboxFrequencyEntryAsKHz->GetValue();
        editedConfig_.reportingConfiguration.reportingFrequencyAsCentre = m_rbFrequencyCentre->GetValue();

        // Into the configuration FreeDV runs with. Settings that something
        // running only reads at Start are then applied to it (see
        // FreeDVConfiguration::onChanged); the rest take effect below or as
        // they're next used.
        auto& config = wxGetApp().appConfiguration;
        config.mergeChangesFrom(originalConfig_, editedConfig_);
        originalConfig_.copyFrom(editedConfig_);

        // Read by the audio threads as they go, so it applies while running too.
        g_half_duplex.store(config.halfDuplexMode, std::memory_order_release);

        if (config.debugVerbose)
        {
            ulog_set_level(LOG_TRACE);
        }
        else
        {
            ulog_set_level(LOG_INFO);
        }

        if (storePersistent) {
            // Then reloaded, so that the frequencies are shown in the units chosen.
            config.save(pConfig);
            config.load(pConfig);
        }
    }
}

//-------------------------------------------------------------------------
// checkReportingSettings_()
//
// Reporting needs a callsign FreeDV Reporter's server accepts and a grid
// square that is one, so with it on, OK and Apply save nothing without both: the Reporting tab is shown with
// the box that needs filling in, and a message says why. With reporting off
// neither is used - and the boxes can't be edited - so whatever they hold,
// perhaps a non-locator saved by an older version, doesn't stop the save
// (ExchangeData() keeps the grid square FreeDV had in that case).
//-------------------------------------------------------------------------
bool OptionsDlg::checkReportingSettings_()
{
    if (!m_ckboxReportingEnable->GetValue())
    {
        return true;
    }

    wxString callsign = m_txt_callsign->GetValue();
    callsign.Trim(true).Trim(false);
    wxString gridSquare = m_txt_grid_square->GetValue();
    gridSquare.Trim(true).Trim(false);

    wxTextCtrl* needsFillingIn = nullptr;
    if (!Callsign::IsValid(callsign))
    {
        needsFillingIn = m_txt_callsign;
    }
    else if (!GridSquare::IsValid(gridSquare))
    {
        needsFillingIn = m_txt_grid_square;
    }
    if (needsFillingIn == nullptr)
    {
        return true;
    }

    m_notebook->SetSelection(m_notebook->FindPage(m_reportingTab));
    needsFillingIn->SetFocus();
    wxMessageBox(
        _("Reporting needs a callsign FreeDV Reporter accepts (an amateur radio callsign, e.g. W1AW, "
          "2E0ABC or 3DA0RU) and a valid grid square/locator (e.g. FN31 or FN31pr). "
          "Enter them, or turn off reporting, and try again."),
        _("Settings"), wxOK | wxICON_WARNING, this);
    return false;
}

//-------------------------------------------------------------------------
// OnOK()
//-------------------------------------------------------------------------
void OptionsDlg::OnOK(wxCommandEvent&)
{
    if (!checkReportingSettings_())
    {
        return;
    }

    ExchangeData(EXCHANGE_DATA_OUT, true);
    //this->EndModal(wxID_OK);
    EndModal(wxOK);
    
    // Clear frequency list to prevent sizing issues on re-display.
    // EXCHANGE_DATA_IN will repopulate then.
    m_freqList->Clear();
}

//-------------------------------------------------------------------------
// OnCancel()
//-------------------------------------------------------------------------
void OptionsDlg::OnCancel(wxCommandEvent&)
{
    // (Before the below, as the test ending sets the server again.)
    m_tciTest->cancel();

    // The TCI sound device goes back to the server in use.
    auto& rigConfig = wxGetApp().appConfiguration.rigControlConfiguration;
    TciAudioEngine::SetServer(rigConfig.useTci, (const char*)rigConfig.tciHost.get().ToUTF8(), (int)rigConfig.tciPort.get(), (int)rigConfig.tciTrx.get());

    //this->EndModal(wxID_CANCEL);
    EndModal(wxCANCEL);
    
    // Clear frequency list to prevent sizing issues on re-display.
    // EXCHANGE_DATA_IN will repopulate then.
    m_freqList->Clear();
}

//-------------------------------------------------------------------------
// OnApply()
//-------------------------------------------------------------------------
void OptionsDlg::OnApply(wxCommandEvent&)
{
    if (!checkReportingSettings_())
    {
        return;
    }

    bool oldFreqAsKHz = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz;
    
    ExchangeData(EXCHANGE_DATA_OUT, true);
    changesApplied_ = true;
    
    bool khzChanged = 
        wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz != oldFreqAsKHz;
    
    // If there's something in the frequency entry textbox (i.e. if the user pushes Apply),
    // convert to the correct units.
    // (What isn't a frequency is left as it was typed.)
    auto freqString = m_txtCtrlNewFrequency->GetValue();
    uint64_t freqHz = ReportingConfiguration::DisplayedFrequencyToHz(freqString, oldFreqAsKHz);
    if (freqHz > 0 && khzChanged)
    {
        if (wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz)
        {
            m_txtCtrlNewFrequency->SetValue(wxNumberFormatter::ToString(freqHz / 1000.0, 1));
        }
        else
        {
            m_txtCtrlNewFrequency->SetValue(wxNumberFormatter::ToString(freqHz / 1000000.0, 4));
        }
    }
        
    // Reload saved data to ensure the frequency list is properly displayed.
    m_freqList->Clear();
    ExchangeData(EXCHANGE_DATA_IN, false);
    appliedRadioPttSettings_ = radioPttSettings_();
}

//-------------------------------------------------------------------------
// OnInitDialog()
//-------------------------------------------------------------------------
void OptionsDlg::OnInitDialog(wxInitDialogEvent&)
{
    changesApplied_ = false;
    m_tciTest->reset(); // its result was for when Settings was last shown
    ExchangeData(EXCHANGE_DATA_IN, false);
    appliedRadioPttSettings_ = radioPttSettings_();
}

// immediately change flags rather using ExchangeData() so we can switch on and off at run time

void OptionsDlg::OnChooseVoiceKeyerWaveFilePath(wxCommandEvent&) {
    wxDirDialog pathDialog(
                                this,
                                _("Voice Keyer file location"),
                                wxGetApp().appConfiguration.voiceKeyerWaveFilePath
                                );
                                
    wxString path;
    if(ShowPathDialog(pathDialog, path) == wxID_CANCEL) {
        return;     // the user changed their mind...
    }
    
    m_txtCtrlVoiceKeyerWaveFilePath->SetValue(path);
}

void OptionsDlg::OnChooseQuickRecordPath(wxCommandEvent& event) {
    wxString defaultLocation = 
        (event.GetEventObject() == m_buttonChooseQuickRecordRawPath) ?
        wxGetApp().appConfiguration.quickRecordRawPath :
        wxGetApp().appConfiguration.quickRecordDecodedPath;
     wxDirDialog pathDialog(
                                 this,
                                 _("Choose Quick Record save location"),
                                 defaultLocation
                                 );
     wxString path;
     if(ShowPathDialog(pathDialog, path) == wxID_CANCEL) {
         return;     // the user changed their mind...
     }

     if (event.GetEventObject() == m_buttonChooseQuickRecordRawPath)
     {
        m_txtCtrlQuickRecordRawPath->SetValue(path);
     }
     else
     {
        m_txtCtrlQuickRecordDecodedPath->SetValue(path);
     }
}

void OptionsDlg::OnChooseCsvLogFilePath(wxCommandEvent&) {
    wxFileDialog fileDialog(
        this,
        _("Choose CSV log file location"),
        wxPathOnly(m_txtCtrlCsvLogFilePath->GetValue()),
        wxFileNameFromPath(m_txtCtrlCsvLogFilePath->GetValue()),
        _("CSV files (*.csv)") + wxT("|*.csv|") + _("All files (*.*)") + wxT("|*.*"),
        wxFD_SAVE | wxFD_OVERWRITE_PROMPT
    );

    wxString path;
    if (ShowPathDialog(fileDialog, path) == wxID_CANCEL) {
        return;
    }

    m_txtCtrlCsvLogFilePath->SetValue(path);
}

void OptionsDlg::OnDebugConsole(wxScrollEvent&) {
    wxGetApp().appConfiguration.debugConsoleEnabled = m_ckboxDebugConsole->GetValue();
#ifdef __WXMSW__
    // somewhere to send printfs while developing, causes conmsole to pop up on Windows
    if (wxGetApp().appConfiguration.debugConsoleEnabled) {
        int ret = AllocConsole();
        freopen("CONOUT$", "w", stdout); 
        freopen("CONOUT$", "w", stderr); 
        log_info("AllocConsole: %d m_debug_console: %d", ret, wxGetApp().appConfiguration.debugConsoleEnabled.get());
    } 
#endif
}


void OptionsDlg::OnFifoReset(wxCommandEvent&)
{
    g_infifo1_full.store(0, std::memory_order_relaxed);
    g_outfifo1_empty.store(0, std::memory_order_relaxed);
    g_infifo2_full.store(0, std::memory_order_relaxed);
    g_outfifo2_empty.store(0, std::memory_order_relaxed);
    g_infifo1_empty.store(0, std::memory_order_relaxed);
    g_infifo2_empty.store(0, std::memory_order_relaxed);
    for (int i=0; i<4; i++) {
        g_AEstatus1[i].store(0, std::memory_order_relaxed);
        g_AEstatus2[i].store(0, std::memory_order_relaxed);
    }
}

void OptionsDlg::updateReportingState()
{    
    // All of these can be changed while FreeDV is running too: the reporters
    // reconnect with the new settings once they're applied.
    {
        m_ckbox_use_utc_time->Enable(true);
        m_ckboxReportingEnable->Enable(true);
        m_useMetricDistances->Enable(true);
        m_freedvReporterHostname->Enable(true);
        m_ckboxFreeDVReporterUseTls->Enable(true);

        if (m_ckboxReportingEnable->GetValue())
        {
            m_txt_callsign->Enable(true);
            m_txt_grid_square->Enable(true);
            m_ckboxManualFrequencyReporting->Enable(true);
            m_ckboxPskReporterEnable->Enable(true);
            m_ckboxFreeDVReporterEnable->Enable(true);
            m_ckboxFreeDVReporterForceReceiveOnly->Enable(true);
            m_useCardinalDirections->Enable(true);
            m_ckboxUDPReportingEnable->Enable(true);

            if (m_ckboxUDPReportingEnable->GetValue())
            {
                m_udpHostname->Enable(true);
                m_udpPort->Enable(true);
            }
            else
            {
                m_udpHostname->Enable(false);
                m_udpPort->Enable(false);
            }

            m_ckboxUDPBroadcastEnable->Enable(true);

            if (m_ckboxUDPBroadcastEnable->GetValue())
            {
                m_udpBroadcastAddress->Enable(true);
                m_udpBroadcastPort->Enable(true);
            }
            else
            {
                m_udpBroadcastAddress->Enable(false);
                m_udpBroadcastPort->Enable(false);
            }
        }
        else
        {
            m_txt_callsign->Enable(false);
            m_txt_grid_square->Enable(false);
            m_ckboxPskReporterEnable->Enable(false);
            m_ckboxFreeDVReporterEnable->Enable(false);
            m_ckboxManualFrequencyReporting->Enable(false);
            m_ckboxFreeDVReporterForceReceiveOnly->Enable(true);
            m_useCardinalDirections->Enable(true);
            m_udpHostname->Enable(false);
            m_udpPort->Enable(false);
            m_ckboxUDPReportingEnable->Enable(false);
            m_udpBroadcastAddress->Enable(false);
            m_udpBroadcastPort->Enable(false);
            m_ckboxUDPBroadcastEnable->Enable(false);
        }
    }
}

void OptionsDlg::updateToneState()
{
    m_txtToneFreqHz->Enable(m_ckboxTone->GetValue());
    m_txtToneAmplitude->Enable(m_ckboxTone->GetValue());
}

void OptionsDlg::updateRigControlState()
{
    // These can be changed while FreeDV is running too: the radio is
    // reconnected with them once they're applied.
    m_ckboxEnableFreqModeChanges->Enable(true);
    m_ckboxEnableFreqChangesOnly->Enable(true);
    m_ckboxNoFreqModeChanges->Enable(true);
    m_ckboxUseAnalogModes->Enable(m_ckboxEnableFreqModeChanges->GetValue());
    m_ckboxSaveRestoreFrequency->Enable(!m_ckboxNoFreqModeChanges->GetValue());
}

void OptionsDlg::setSessionActive(bool active)
{
    sessionActive_ = active;

    updateReportingState();
    updateRigControlState();

    for (auto& entry : runningNotes_)
    {
        if (active)
        {
            wrapRunningNote_(entry);
        }
        entry.note->Show(active);
        entry.note->GetParent()->Layout();
        // (And how far it scrolls.)
        if (auto page = wxDynamicCast(entry.note->GetParent(), wxScrolledWindow))
        {
            page->FitInside();
        }
    }

    // A note makes its page taller than the window was fitted to (with the
    // notes hidden), which would leave the Radio tab's Test PTT button, at
    // the bottom of it, out of sight. So the window grows to fit, where the
    // screen has room (and keeps that size afterwards, which leaves room to
    // spare rather than too little); where it hasn't, the page scrolls.
    fitNotebookToPages_();
    InvalidateBestSize();
    wxSize fit = GetSizer()->ComputeFittingWindowSize(this);
    wxSize current = GetSize();
    wxSize wanted(std::max(current.GetWidth(), fit.GetWidth()), std::max(current.GetHeight(), fit.GetHeight()));
    if (wanted != current)
    {
        SetSize(wanted);
    }
    Layout();
}

// Wrapped to the page it's on, so that it stays on one line wherever it fits,
// and wraps rather than being cut off where it doesn't (e.g. in a longer
// translation).
void OptionsDlg::wrapRunningNote_(RunningNote& entry)
{
    int width = entry.note->GetParent()->GetClientSize().GetWidth() - 2 * RUNNING_NOTE_BORDER;
    if (width <= 0 || width == entry.wrappedWidth)
    {
        return;
    }

    entry.wrappedWidth = width;
    entry.note->SetLabel(entry.text);
    entry.note->Wrap(width);
}

// The pages scroll, so they don't ask for room for what's on them: the
// notebook's made big enough for the biggest of them instead, which the
// window's then fitted to as it would be without scrolling.
void OptionsDlg::fitNotebookToPages_()
{
    wxSize biggest;
    for (size_t index = 0; index < m_notebook->GetPageCount(); index++)
    {
        auto page = m_notebook->GetPage(index);
        if (page == m_radioTab)
        {
            biggest.IncTo(radioPageMinSize_());
        }
        else if (page->GetSizer() != nullptr)
        {
            biggest.IncTo(page->GetSizer()->GetMinSize());
        }
    }
    m_notebook->SetMinSize(wxDefaultSize);
    m_notebook->SetMinSize(m_notebook->CalcSizeFromPage(biggest));
    m_notebook->InvalidateBestSize();
}

// Only the chosen way of controlling the radio has its settings shown (see
// updateRigControlState()), so the Radio tab needs room for the biggest of
// them, rather than for all of them at once: whichever's chosen, so the
// window doesn't change size as the choice does.
wxSize OptionsDlg::radioPageMinSize_()
{
    wxSizer* sizer = m_radioTab->GetSizer();
    std::vector<wxSizer*> sections = { m_sizerHamlib, m_sizerSerialPtt, m_sizerCm108, m_sizerTci };
#if defined(WIN32)
    sections.push_back(m_sizerOmniRig);
#endif

    // Showing a section shows everything in it, including what's hidden for
    // other reasons (e.g. the Icom radio address), so it's all put back as
    // it was afterwards.
    std::vector<std::pair<wxWindow*, bool>> windows;
    std::function<void(wxWindow*)> remember = [&](wxWindow* window) {
        for (auto child : window->GetChildren())
        {
            windows.push_back({ child, child->IsShown() });
            remember(child);
        }
    };
    remember(m_radioTab);
    std::vector<bool> sectionsShown;
    sectionsShown.reserve(sections.size());
    for (auto section : sections)
    {
        sectionsShown.push_back(sizer->IsShown(section));
    }

    wxSize biggest;
    for (auto section : sections)
    {
        for (auto other : sections)
        {
            sizer->Show(other, other == section, true);
        }
        biggest.IncTo(sizer->GetMinSize());
    }

    for (size_t index = 0; index < sections.size(); index++)
    {
        sizer->Show(sections[index], sectionsShown[index], true);
    }
    for (auto& [window, shown] : windows)
    {
        window->Show(shown);
    }
    return biggest;
}

wxStaticText* OptionsDlg::addRunningNote_(wxWindow* page, wxString const& text, const char* name)
{
    auto note = new wxStaticText(page, wxID_ANY, text);
    note->SetName(wxString("settings.") + name);
    note->Hide();
    runningNotes_.push_back({ note, text, -1 });

    // GTK only gives the pages their sizes once the window is shown, and a
    // page that's never been looked at not even then; until it does, a page
    // is a few dozen pixels wide, which a note wrapped then would be held
    // to, a word per line. So each note is wrapped again whenever its page
    // is resized. (By index: runningNotes_ moves as it grows.)
    size_t index = runningNotes_.size() - 1;
    page->Bind(wxEVT_SIZE, [this, index](wxSizeEvent& event) {
        event.Skip(); // the page still lays itself out afterwards
        auto& entry = runningNotes_[index];
        if (entry.note->IsShown())
        {
            wrapRunningNote_(entry);
        }
    });
    return note;
}
    
void OptionsDlg::OnReportingEnable(wxCommandEvent&)
{
    updateReportingState();
}

void OptionsDlg::OnToneStateEnable(wxCommandEvent&)
{
    updateToneState();
}

void OptionsDlg::OnFreqModeChangeEnable(wxCommandEvent&)
{
    updateRigControlState();
}

void OptionsDlg::OnEnableSpacebarForPTT(wxCommandEvent&)
{
    bool enabled = m_ckboxEnableSpacebarForPTT->GetValue();
    m_txtPTTKeyName->Enable(enabled);
    m_btnSetPTTKey->Enable(enabled);
    if (!enabled)
        exitPTTCaptureMode_(false);
}

void OptionsDlg::OnTOTTimerEnable(wxCommandEvent&)
{
    m_txtTOTTimerSecs->Enable(m_ckboxTOTTimerEnabled->GetValue());
}

void OptionsDlg::OnSetPTTKey(wxCommandEvent&)
{
    if (m_capturingPTTKey)
        exitPTTCaptureMode_(false);
    else
        enterPTTCaptureMode_();
}

void OptionsDlg::OnDialogCharHook(wxKeyEvent& event)
{
    // wxEVT_CHAR_HOOK reaches the dialog before wxEVT_KEY_DOWN reaches any child
    // control, so this is the only place to intercept Escape while in capture mode
    // — otherwise wxDialog's built-in handler closes the dialog first.
    if (m_capturingPTTKey && event.GetKeyCode() == WXK_ESCAPE)
    {
        exitPTTCaptureMode_(false);
        return; // consume — do not let the dialog treat Escape as Cancel
    }
    event.Skip();
}

void OptionsDlg::OnPTTKeyCapture(wxKeyEvent& event)
{
    if (!m_capturingPTTKey) { event.Skip(); return; }

    int keyCode = event.GetKeyCode();
    // Normalize lowercase letters to match wxEVT_KEY_DOWN uppercase convention.
    if (keyCode >= 'a' && keyCode <= 'z')
        keyCode -= ('a' - 'A');

    if (keyCode == WXK_TAB)
    {
        exitPTTCaptureMode_(false);
        event.Skip();
        return;
    }
    // Ignore bare modifier keys.
    if (keyCode == WXK_SHIFT || keyCode == WXK_CONTROL || keyCode == WXK_ALT ||
        keyCode == WXK_CAPITAL || keyCode == WXK_NUMLOCK || keyCode == WXK_SCROLL ||
        keyCode == WXK_NONE || keyCode == WXK_WINDOWS_LEFT || keyCode == WXK_WINDOWS_RIGHT ||
        keyCode == WXK_WINDOWS_MENU || keyCode == WXK_COMMAND)
    {
        return;
    }
    exitPTTCaptureMode_(true, keyCode);
    // Don't Skip() — prevents the key from typing into the text field.
}

void OptionsDlg::enterPTTCaptureMode_()
{
    m_capturingPTTKey = true;
    m_txtPTTKeyName->SetEditable(true);
    m_txtPTTKeyName->SetValue(_("Press any key..."));
    m_txtPTTKeyName->SetFocus();
    m_btnSetPTTKey->SetLabel(_("Cancel"));
}

void OptionsDlg::exitPTTCaptureMode_(bool accept, int keyCode)
{
    m_capturingPTTKey = false;
    if (accept)
        m_selectedPTTKeyCode = keyCode;
    m_txtPTTKeyName->SetValue(getPTTKeyName(m_selectedPTTKeyCode));
    m_txtPTTKeyName->SetEditable(false);
    m_btnSetPTTKey->SetLabel(_("Change..."));
}

void OptionsDlg::DisplayFifoPACounters() {
    if (IsShownOnScreen())
    {
        wxString fifo_counters = wxString::Format(wxT("Fifos: infull1: %d outempty1: %d infull2: %d outempty2: %d inempty1: %d inempty2: %d"), g_infifo1_full.load(std::memory_order_relaxed), g_outfifo1_empty.load(std::memory_order_relaxed), g_infifo2_full.load(std::memory_order_relaxed), g_outfifo2_empty.load(std::memory_order_relaxed), g_infifo1_empty.load(std::memory_order_relaxed), g_infifo2_empty.load(std::memory_order_relaxed));
        m_textFifos->SetLabel(fifo_counters);

        // input: underflow overflow output: underflow overflow
        wxString pa_counters_1 = wxString::Format(wxT("Audio1: inUnderflow: %d inOverflow: %d outUnderflow %d outOverflow %d"), g_AEstatus1[0].load(std::memory_order_relaxed), g_AEstatus1[1].load(std::memory_order_relaxed), g_AEstatus1[2].load(std::memory_order_relaxed), g_AEstatus1[3].load(std::memory_order_relaxed));
        m_textPA1->SetLabel(pa_counters_1);

        // input: underflow overflow output: underflow overflow
        wxString pa_counters_2 = wxString::Format(wxT("Audio2: inUnderflow: %d inOverflow: %d outUnderflow %d outOverflow %d"), g_AEstatus2[0].load(std::memory_order_relaxed), g_AEstatus2[1].load(std::memory_order_relaxed), g_AEstatus2[2].load(std::memory_order_relaxed), g_AEstatus2[3].load(std::memory_order_relaxed));
        m_textPA2->SetLabel(pa_counters_2);
    }
}

void OptionsDlg::OnReportingFreqSelectionChange(wxCommandEvent&)
{
    auto sel = m_freqList->GetSelection();
    if (sel >= 0)
    {
        m_txtCtrlNewFrequency->SetValue(m_freqList->GetString(sel));
    }
    else
    {
        m_txtCtrlNewFrequency->SetValue("");
    }
}

void OptionsDlg::OnReportingFreqTextChange(wxCommandEvent&)
{
    // (A frequency the list can hold: not just a number, but not a negative,
    // one too big for one, or one too small for the list to show one either.)
    bool listable = !ReportingConfiguration::ListedFrequency(
        m_txtCtrlNewFrequency->GetValue(), wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz).IsEmpty();

    auto idx = findFrequency_(m_txtCtrlNewFrequency->GetValue());
    if (idx != wxNOT_FOUND)
    {
        m_freqListAdd->Enable(false);
        m_freqListRemove->Enable(true);
    }
    else if (listable)
    {
        m_freqListAdd->Enable(true);
        m_freqListRemove->Enable(false);
    }
    else
    {
        m_freqListAdd->Enable(false);
        m_freqListRemove->Enable(false);
    }
}

void OptionsDlg::OnReportingFreqAdd(wxCommandEvent&)
{
    // (Only a frequency the list can show goes into it, whatever got here.)
    bool asKhz = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz;
    wxString val = ReportingConfiguration::ListedFrequency(m_txtCtrlNewFrequency->GetValue(), asKhz);
    if (val.IsEmpty())
    {
        return;
    }

    uint64_t hz = ReportingConfiguration::DisplayedFrequencyToHz(val, asKhz);
    double dVal = asKhz ? hz / 1000.0 : hz / 1000000.0;
    // Keep the list in ascending order: a new entry goes straight into its
    // place rather than at the end.
    auto strings = m_freqList->GetStrings();
    std::vector<wxString> list(strings.begin(), strings.end());
    m_freqList->Insert(val, ReportingConfiguration::SortedFrequencyIndex(list, dVal));
    m_txtCtrlNewFrequency->SetValue("");
}

int OptionsDlg::findFrequency_(wxString const& text) const
{
    // By its value, written as Add would list it: everything in the list is
    // written that way (by Add, or by the configuration as it loads the
    // list), so "10.136" finds the "10.1360" there -- as does "10.13604",
    // which would be listed as that too.
    wxString shown = ReportingConfiguration::ListedFrequency(
        text, wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz);
    return shown.IsEmpty() ? wxNOT_FOUND : m_freqList->FindString(shown);
}

void OptionsDlg::OnReportingFreqRemove(wxCommandEvent&)
{
    auto idx = findFrequency_(m_txtCtrlNewFrequency->GetValue());
    if (idx >= 0)
    {
        m_freqList->Delete(idx);
    }
    m_txtCtrlNewFrequency->SetValue("");
}

//-------------------------------------------------------------------------
// Radio tab helper methods
//-------------------------------------------------------------------------

void OptionsDlg::populateBaudRateList(int min, int max)
{
    wxString serialRates[] = {"default", "300", "1200", "2400", "4800", "9600", "19200", "38400", "57600", "115200", "230400", "460800", "500000", "576000", "921600", "1000000", "1152000", "1500000", "2000000"};

    auto prevSelection = m_cbSerialRate->GetCurrentSelection();
    int oldBaud = 0;
    if (prevSelection > 0)
        oldBaud = wxAtoi(serialRates[prevSelection]);
    m_cbSerialRate->Clear();

    for (unsigned int i = 0; i < WXSIZEOF(serialRates); i++) {
        auto rateAsInt = wxAtoi(serialRates[i]);
        if (i > 0 && min > 0 && max > 0) {
            if (min > rateAsInt || rateAsInt > max)
                continue;
        }
        m_cbSerialRate->Append(serialRates[i]);
        if (rateAsInt == oldBaud)
            m_cbSerialRate->SetSelection(m_cbSerialRate->GetCount() - 1);
        else if (i == 0 && prevSelection == 0)
            m_cbSerialRate->SetSelection(0);
    }
}

void OptionsDlg::populatePortList()
{
    populateBaudRateList();
    m_cbSerialPort->Clear();
    m_cbCtlDevicePath->Clear();
    m_cbPttSerialPort->Clear();
    m_cbCtlDevicePathPttIn->Clear();

    std::vector<wxString> portList;

#ifdef __WXMSW__
    wxRegKey key(wxRegKey::HKLM, _T("HARDWARE\\DEVICEMAP\\SERIALCOMM"));
    if (key.Exists() && key.Open(wxRegKey::Read))
    {
        size_t subkeys, values;
        if (key.GetKeyInfo(&subkeys, NULL, &values, NULL) && key.HasValues())
        {
            wxString key_name;
            long el = 1;
            key.GetFirstValue(key_name, el);
            for (unsigned int i = 0; i < values; i++)
            {
                wxString key_data;
                key.QueryValue(key_name, key_data);
                portList.push_back(key_data);
                key.GetNextValue(key_name, el);
            }
        }
    }
#endif
#if defined(__WXGTK__) || defined(__WXOSX__)
#if defined(__FreeBSD__) || defined(__WXOSX__)
    glob_t gl;
#if defined(__FreeBSD__)
    if (glob("/dev/tty*", GLOB_MARK, NULL, &gl) == 0 ||
#else
    if (glob("/dev/tty.*", GLOB_MARK, NULL, &gl) == 0 || // NOLINT
#endif
        glob("/dev/cu.*", GLOB_MARK, NULL, &gl) == 0) { // NOLINT
        for (unsigned int i = 0; i < gl.gl_pathc; i++) {
            if (gl.gl_pathv[i][strlen(gl.gl_pathv[i])-1] == '/')
                continue;
#if defined(__FreeBSD__)
            if (gl.gl_pathv[i][8] >= 'l' && gl.gl_pathv[i][8] <= 's') continue;
            if (gl.gl_pathv[i][8] >= 'L' && gl.gl_pathv[i][8] <= 'S') continue;
            if (gl.gl_pathv[i][8] == 'v') continue;
#else
            if (!strcmp("/dev/cu.wlan-debug", gl.gl_pathv[i])) continue;
#endif
#ifndef __WXOSX__
            if (strchr(gl.gl_pathv[i], '.') != NULL) continue;
#endif
            portList.push_back(gl.gl_pathv[i]);
        }
        globfree(&gl);
    }
#else
    glob_t gl;
    // The GCOVR_EXCL_BR_LINE below: whether these entries exist is a property
    // of the machine, and the coverage job makes sure two of them do.
    if (glob("/sys/class/tty/*/device/driver", GLOB_MARK, NULL, &gl) == 0) // NOLINT GCOVR_EXCL_BR_LINE
    {
        wxRegEx pathRegex("/sys/class/tty/([^/]+)");
        for (unsigned int i = 0; i < gl.gl_pathc; i++) {
            wxString path = gl.gl_pathv[i];
            if (pathRegex.Matches(path)) // GCOVR_EXCL_BR_LINE: see the globs above
                portList.push_back("/dev/" + pathRegex.GetMatch(path, 1));
        }
        globfree(&gl);
    }
    if (glob("/dev/serial/by-id/*", GLOB_MARK, NULL, &gl) == 0) // NOLINT GCOVR_EXCL_BR_LINE
    {
        for (unsigned int i = 0; i < gl.gl_pathc; i++)
            portList.push_back(gl.gl_pathv[i]);
        globfree(&gl);
    }
    if (glob("/dev/rfcomm*", GLOB_MARK, NULL, &gl) == 0) // NOLINT GCOVR_EXCL_BR_LINE
    {
        for (unsigned int i = 0; i < gl.gl_pathc; i++)
            portList.push_back(gl.gl_pathv[i]);
        globfree(&gl);
    }
#endif
#endif

    std::sort(portList.begin(), portList.end(), [](const wxString& first, const wxString& second) {
        wxRegEx portRegex("^([^0-9]+)([0-9]+)$");
        wxString firstName, firstNumber, secondName, secondNumber;
        int firstNum = 0, secondNum = 0;
        if (portRegex.Matches(first)) {
            firstName = portRegex.GetMatch(first, 1);
            firstNumber = portRegex.GetMatch(first, 2);
            firstNum = atoi(firstNumber.c_str());
        } else { firstName = first; }
        if (portRegex.Matches(second)) {
            secondName = portRegex.GetMatch(second, 1);
            secondNumber = portRegex.GetMatch(second, 2);
            secondNum = atoi(secondNumber.c_str());
        } else { secondName = second; }
        return (firstName < secondName) || (firstName == secondName && firstNum < secondNum);
    });

    for (wxString& port : portList) {
        m_cbSerialPort->Append(port);
        m_cbPttSerialPort->Append(port);
        m_cbCtlDevicePath->Append(port);
        m_cbCtlDevicePathPttIn->Append(port);
    }
}

void OptionsDlg::resetIcomCIVStatus()
{
    auto curSel = m_cbRigName->GetCurrentSelection();
    std::string rigName = curSel >= 0 ? m_cbRigName->GetString(curSel).ToStdString() : "";
    if (rigName.find("Icom") == 0) {
        m_stIcomCIVHex->Show();
        m_tcIcomCIVHex->Show();
    } else {
        m_stIcomCIVHex->Hide();
        m_tcIcomCIVHex->Hide();
    }
    Layout();
}

void OptionsDlg::updateRadioControlState()
{
    m_ckLeftChannelVoxTone->Enable(!isTesting_);
    m_chRigControl->Enable(!isTesting_);
    m_ckUsePTTInput->Enable(!isTesting_);

    // Only the chosen way's settings are shown. (PTT input's, which go with
    // any of them, always are.)
    wxSizer* radioSizer = m_radioTab->GetSizer();
    radioSizer->Show(m_sizerHamlib, rigControlIs_(RigControlChoice::HAMLIB), true);
    radioSizer->Show(m_sizerSerialPtt, rigControlIs_(RigControlChoice::SERIAL_PTT), true);
    radioSizer->Show(m_sizerCm108, rigControlIs_(RigControlChoice::CM108_PTT), true);
#if defined(WIN32)
    radioSizer->Show(m_sizerOmniRig, rigControlIs_(RigControlChoice::OMNIRIG), true);
#endif
    radioSizer->Show(m_sizerTci, rigControlIs_(RigControlChoice::TCI), true);
    if (rigControlIs_(RigControlChoice::HAMLIB))
    {
        // (Showing Hamlib's showed the radio address too, which is only
        // for Icom radios.)
        resetIcomCIVStatus();
    }
    m_radioTab->Layout();

    m_cbRigName->Enable(!isTesting_ && rigControlIs_(RigControlChoice::HAMLIB));
    m_cbSerialPort->Enable(!isTesting_ && rigControlIs_(RigControlChoice::HAMLIB));
    m_cbSerialRate->Enable(!isTesting_ && rigControlIs_(RigControlChoice::HAMLIB));
    m_cbSerialHandshake->Enable(!isTesting_ && rigControlIs_(RigControlChoice::HAMLIB));
    m_tcIcomCIVHex->Enable(!isTesting_ && rigControlIs_(RigControlChoice::HAMLIB));
    m_cbPttMethod->Enable(!isTesting_ && rigControlIs_(RigControlChoice::HAMLIB));
    m_cbPttSerialPort->Enable(!isTesting_ && rigControlIs_(RigControlChoice::HAMLIB));

    m_cbCtlDevicePath->Enable(!isTesting_ && rigControlIs_(RigControlChoice::SERIAL_PTT));
    m_rbUseDTR->Enable(!isTesting_ && rigControlIs_(RigControlChoice::SERIAL_PTT));
    m_ckRTSPos->Enable(!isTesting_ && rigControlIs_(RigControlChoice::SERIAL_PTT));
    m_rbUseRTS->Enable(!isTesting_ && rigControlIs_(RigControlChoice::SERIAL_PTT));
    m_ckDTRPos->Enable(!isTesting_ && rigControlIs_(RigControlChoice::SERIAL_PTT));

    m_cbCtlDevicePathPttIn->Enable(!isTesting_ && m_ckUsePTTInput->GetValue());
    m_ckCTSPos->Enable(!isTesting_ && m_ckUsePTTInput->GetValue());

    m_cbCm108Device->Enable(!isTesting_ && rigControlIs_(RigControlChoice::CM108_PTT));
    m_btnCm108Refresh->Enable(!isTesting_ && rigControlIs_(RigControlChoice::CM108_PTT));
    m_cbCm108Gpio->Enable(!isTesting_ && rigControlIs_(RigControlChoice::CM108_PTT));

#if defined(WIN32)
    m_cbOmniRigRigId->Enable(!isTesting_ && rigControlIs_(RigControlChoice::OMNIRIG));
#endif

    bool tci = rigControlIs_(RigControlChoice::TCI);
    m_tcTciHost->Enable(!isTesting_ && tci);
    m_tcTciPort->Enable(!isTesting_ && tci);
    m_cbTciTrx->Enable(!isTesting_ && tci);
    m_buttonTestTci->Enable(!isTesting_ && tci);
    if (!tci)
    {
        m_tciTest->reset();
    }

    m_buttonTestPTT->Enable(!isTesting_ && !rigControlIs_(RigControlChoice::NONE));
    m_sdbSizer5OK->Enable(!isTesting_);
    m_sdbSizer5Cancel->Enable(!isTesting_);
    m_sdbSizer5Apply->Enable(!isTesting_);

    // A separate serial device for PTT only applies when keying with RTS or DTR.
    if (m_cbPttMethod->GetSelection() != HamlibRigController::PTT_VIA_RTS && m_cbPttMethod->GetSelection() != HamlibRigController::PTT_VIA_DTR)
        m_cbPttSerialPort->Enable(false);
}

void OptionsDlg::OnRigControlChanged(wxCommandEvent&)
{
    updateRadioControlState();
    updateTciAudioDevices_();
}

void OptionsDlg::OnCm108Refresh(wxCommandEvent&)
{
    m_cm108DeviceList->refresh();
}

void OptionsDlg::PTTUseSerialInputClicked(wxCommandEvent&)
{
    updateRadioControlState();
}

void OptionsDlg::OnTciServerChanged(wxCommandEvent&)
{
    m_tciTest->serverChanged();
    updateTciAudioServer_();
}

//-------------------------------------------------------------------------
// updateTciAudioServer_() - points the TCI sound device (see TciAudioEngine)
// at the TCI server set up here, so that testing it here uses that server.
// As when saving, a host or port that isn't one leaves the saved one.
//-------------------------------------------------------------------------
void OptionsDlg::updateTciAudioServer_()
{
    auto& rigConfig = editedConfig_.rigControlConfiguration;

    wxString host = m_tcTciHost->GetValue();
    host.Trim(true).Trim(false);
    if (host.IsEmpty())
    {
        host = rigConfig.tciHost.get();
    }

    long long number = 0;
    int port = (int)rigConfig.tciPort.get();
    if (ReadWholeNumber(m_tcTciPort->GetValue(), number) && number >= 1 && number <= 65535)
    {
        port = (int)number;
    }

    int trx = m_cbTciTrx->GetCurrentSelection();
    if (trx < 0)
    {
        trx = (int)rigConfig.tciTrx.get();
    }

    TciAudioEngine::SetServer(rigControlIs_(RigControlChoice::TCI), (const char*)host.ToUTF8(), port, trx);
}

//-------------------------------------------------------------------------
// updateTciAudioDevices_() - lists the TCI sound device, or stops listing
// it, as TCI is chosen or not.
//-------------------------------------------------------------------------
void OptionsDlg::updateTciAudioDevices_()
{
    updateTciAudioServer_();

    bool useTci = rigControlIs_(RigControlChoice::TCI);
    if (useTci != tciAudioListed_)
    {
        tciAudioListed_ = useTci;
        repopulateAudioDeviceLists_();
    }
}

void OptionsDlg::HamlibRigNameChanged(wxCommandEvent&)
{
    resetIcomCIVStatus();
    auto selected = m_cbRigName->GetCurrentSelection();
    if (selected >= 0) {
        auto minBaud = HamlibRigController::GetMinimumSerialBaudRate(selected);
        auto maxBaud = HamlibRigController::GetMaximumSerialBaudRate(selected);
        populateBaudRateList(minBaud, maxBaud);
    } else {
        populateBaudRateList();
    }
}

void OptionsDlg::OnHamlibSerialPortChanged(wxCommandEvent&)
{
    if (m_cbPttMethod->GetSelection() == HamlibRigController::PTT_VIA_CAT)
        m_cbPttSerialPort->SetValue(m_cbSerialPort->GetValue());
}

void OptionsDlg::OnHamlibPttMethodChanged(wxCommandEvent&)
{
    updateRadioControlState();
}

// The Radio tab's settings that say how the radio is keyed, as one string.
wxString OptionsDlg::radioPttSettings_()
{
    wxString settings;
    auto add = [&settings](wxString const& value) { settings += value + wxT("\n"); };
    auto addFlag = [&add](bool value) { add(value ? wxT("1") : wxT("0")); };

    addFlag(rigControlIs_(RigControlChoice::HAMLIB));
    add(wxString::Format(wxT("%d"), m_cbRigName->GetSelection()));
    add(m_cbSerialPort->GetValue());
    add(m_cbSerialRate->GetValue());
    add(m_tcIcomCIVHex->GetValue());
    add(wxString::Format(wxT("%d"), m_cbSerialHandshake->GetSelection()));
    add(wxString::Format(wxT("%d"), m_cbPttMethod->GetSelection()));
    add(m_cbPttSerialPort->GetValue());
    addFlag(m_ckForceRTSOn->GetValue());
    addFlag(m_ckForceDTROn->GetValue());

    addFlag(rigControlIs_(RigControlChoice::SERIAL_PTT));
    add(m_cbCtlDevicePath->GetValue());
    addFlag(m_rbUseRTS->GetValue());
    addFlag(m_ckRTSPos->GetValue());
    addFlag(m_rbUseDTR->GetValue());
    addFlag(m_ckDTRPos->GetValue());

    addFlag(rigControlIs_(RigControlChoice::CM108_PTT));
    add(m_cm108DeviceList->chosen().path);
    add(wxString::Format(wxT("%d"), m_cbCm108Gpio->GetSelection()));

    addFlag(rigControlIs_(RigControlChoice::TCI));
    add(m_tcTciHost->GetValue());
    add(m_tcTciPort->GetValue());
    add(wxString::Format(wxT("%d"), m_cbTciTrx->GetCurrentSelection()));

#if defined(WIN32)
    addFlag(rigControlIs_(RigControlChoice::OMNIRIG));
    add(wxString::Format(wxT("%d"), m_cbOmniRigRigId->GetCurrentSelection()));
#endif // defined(WIN32)
    return settings;
}

void OptionsDlg::testPttWithRunningRadio_()
{
    if (radioPttSettings_() != appliedRadioPttSettings_)
    {
        wxMessageBox(
            _("FreeDV is running, so Test PTT uses its connection to the radio. Apply the changes on this page first; the radio is then reconnected with them, and Test PTT tests them."),
            _("Test PTT"), wxOK | wxICON_INFORMATION, this);
        return;
    }
    if (g_tx.load(std::memory_order_acquire))
    {
        wxMessageBox(_("FreeDV is transmitting. Test PTT once it's back to receiving."),
            _("Test PTT"), wxOK | wxICON_INFORMATION, this);
        return;
    }

    auto controller = snapshotRigPttController();
    if (controller == nullptr || !controller->isConnected())
    {
        wxMessageBox(_("FreeDV is running but isn't connected to the radio for PTT. Check the connection, or stop FreeDV and test again."),
            _("Error"), wxOK | wxICON_ERROR, this);
        return;
    }

    if (m_testPttThread.joinable()) m_testPttThread.join();

    // As OnTestPTT() does, so that closing the dialog ends the wait and sees
    // the thread out.
    m_testPttMtx = std::make_shared<std::mutex>();
    m_testPttCv = std::make_shared<std::condition_variable>();
    m_testPttFinished = std::make_shared<bool>(false);
    auto mtx = m_testPttMtx;
    auto cv = m_testPttCv;
    auto finished = m_testPttFinished;
    auto gate = m_testPttGate;

    isTesting_ = true;
    updateRadioControlState();

    // Keyed for a second, as with a connection of its own. FreeDV itself
    // only acts on its radio going back to receive while it's waiting for
    // that after a transmission (see MainFrame::onRigPttChange_()).
    m_testPttThread = std::thread([this, controller, mtx, cv, finished, gate]() {
        controller->ptt(true);
        {
            std::unique_lock<std::mutex> lk(*mtx);
            cv->wait_for(lk, 1s, [finished]() { return *finished; });
        }
        // Unless FreeDV's started transmitting meanwhile (e.g. from the
        // space bar in the main window): the radio's its to let go of then.
        if (!g_tx.load(std::memory_order_acquire))
        {
            controller->ptt(false);
        }
        gate->run([this]() {
            CallAfter([this]() { isTesting_ = false; updateRadioControlState(); });
        });
    });
}

void OptionsDlg::OnTestPTT(wxCommandEvent&)
{
    if (sessionActive_)
    {
        testPttWithRunningRadio_();
        return;
    }

    // The previous test's thread has run out by the time the button can be
    // pressed again (its controller is gone, too: see releaseController
    // below), but it still has to be collected before a new one starts.
    if (m_testPttThread.joinable()) m_testPttThread.join();

    m_testPttMtx = std::make_shared<std::mutex>();
    m_testPttCv = std::make_shared<std::condition_variable>();

    // Says the test is over. Kept track of, rather than only signalled: a
    // port that can't be opened says so before the thread below has
    // started waiting for it, and that thread would otherwise wait forever.
    // Held by the dialog so that closing it can say the same thing.
    m_testPttFinished = std::make_shared<bool>(false);

    auto mtx = m_testPttMtx;
    auto cv = m_testPttCv;
    auto finished = m_testPttFinished;
    auto finish = [mtx, cv, finished]() {
        {
            std::unique_lock<std::mutex> lk(*mtx);
            *finished = true;
        }
        cv->notify_one();
    };

    // Lets go of a controller off to the side -- its destructor waits for
    // the disconnection, which can be long against an unresponsive radio,
    // and the test's thread is joined when the dialog closes -- and only
    // then lets Test PTT be clicked again. (A new connection made while
    // rigctld is closing the old one can be dropped by it, and a serial port
    // still open can't be opened again.) The dialog may be gone by then.
    auto gate = m_testPttGate;
    auto releaseController = [this, gate](std::shared_ptr<IRigController> controller) {
        std::thread([this, gate, controller = std::move(controller)]() mutable {
            controller = nullptr;
            gate->run([this]() {
                CallAfter([this]() { isTesting_ = false; updateRadioControlState(); });
            });
        }).detach();
    };

    m_testPttIsTci = false;

    if (m_ckLeftChannelVoxTone->GetValue()) {
        wxMessageBox(_("Testing of tone based PTT not supported; try PTT after pressing Start on main window"),
                     _("Error"), wxOK | wxICON_ERROR, this);
    }

    isTesting_ = true;
    updateRadioControlState();

    if (rigControlIs_(RigControlChoice::HAMLIB)) {
        int rig = m_cbRigName->GetSelection();
        wxString port = m_cbSerialPort->GetValue();
        wxString pttPort = m_cbPttSerialPort->GetValue();
        // As they'd be saved (see ExchangeData()), except that what isn't a
        // rate or an address is tried as Hamlib's own (0).
        int serial_rate = 0;
        {
            wxString s = m_cbSerialRate->GetValue();
            long long tmp;
            if (s != "default" && ReadWholeNumber(s, tmp) && tmp > 0 && tmp <= 4000000) {
                serial_rate = (int)tmp;
            }
        }
        long hexAddress = 0;
        {
            long long tmp;
            if (ReadWholeNumber(m_tcIcomCIVHex->GetValue(), tmp, 16) && tmp >= 0 && tmp <= 0xFF) {
                hexAddress = (long)tmp;
            }
        }
        auto pttType = (HamlibRigController::PttType)m_cbPttMethod->GetSelection();

        if (wxGetApp().CanAccessSerialPort((const char*)port.ToUTF8())) {
            std::shared_ptr<HamlibRigController> hamlib =
                std::make_shared<HamlibRigController>(
                    rig, (const char*)port.mb_str(wxConvUTF8), serial_rate, hexAddress, pttType,
                    (pttType == HamlibRigController::PTT_VIA_CAT) ? (const char*)port.mb_str(wxConvUTF8) : (const char*)pttPort.mb_str(wxConvUTF8),
                    false, false,
                    m_ckForceRTSOn->GetValue(),
                    m_ckForceDTROn->GetValue(),
                    HamlibRigController::SerialHandshakeValue(m_cbSerialHandshake->GetSelection()));

            hamlib->onRigError += [=, this](IRigController*, std::string const& error) {
                gate->run([&]() {
                    CallAfter([=, this]() {
                        // TRANSLATORS: %s is the error message returned by Hamlib.
                        wxMessageBox(wxString::Format(_("Couldn't connect to Radio with Hamlib (%s). Make sure the Hamlib serial Device, Rate, and Params match your radio"), error),
                            _("Error"), wxOK | wxICON_ERROR, this);
                    });
                });
                finish();
            };
            // These handlers are held by the controller itself, so they mustn't
            // hold it back: that's a cycle, and the controller's own thread is
            // only joined by its destructor, so a test would leave a thread and
            // a controller running for as long as the program does.
            std::weak_ptr<HamlibRigController> weakHamlib = hamlib;
            hamlib->onRigConnected += [=](IRigController*) {
                if (auto rig = weakHamlib.lock()) rig->ptt(true);
            };
            hamlib->onPttChange += [=](IRigController*, bool state) {
                if (state) { std::this_thread::sleep_for(1s); if (auto rig = weakHamlib.lock()) rig->ptt(false); }
                else        { finish(); }
            };

            m_testPttThread = std::thread([=]() mutable {
                hamlib->connect();
                {
                    std::unique_lock<std::mutex> lk(*mtx);
                    cv->wait(lk, [finished]() { return *finished; });
                }
                // Let go of the radio: disconnect() only asks for it, and it's
                // the controller's destructor that waits until it's done.
                hamlib->disconnect();
                releaseController(std::move(hamlib));
            });
        } else {
            isTesting_ = false;
            updateRadioControlState();
        }
    } else if (rigControlIs_(RigControlChoice::SERIAL_PTT)) {
        wxString ctrlport = m_cbCtlDevicePath->GetValue();
        if (wxGetApp().CanAccessSerialPort((const char*)ctrlport.ToUTF8())) {
            std::shared_ptr<SerialPortOutRigController> serialPort =
                std::make_shared<SerialPortOutRigController>(
                    (const char*)ctrlport.c_str(),
                    m_rbUseRTS->GetValue(), m_ckRTSPos->IsChecked(),
                    m_rbUseDTR->GetValue(), m_ckDTRPos->IsChecked());

            serialPort->onRigError += [=, this](IRigController*, std::string const& error) {
                gate->run([&]() {
                    CallAfter([=, this]() {
                        // TRANSLATORS: The first %s is the serial port and the second is the error message returned by the operating system.
                        wxMessageBox(wxString::Format(_("Couldn't open serial port %s (%s). This is likely due to not having permission to access the chosen port."), ctrlport, error),
                            _("Error"), wxOK | wxICON_ERROR, this);
                    });
                });
                finish();
            };
            serialPort->onRigConnected += [=](IRigController*) { finish(); };

            m_testPttThread = std::thread([=]() mutable {
                serialPort->connect();
                {
                    std::unique_lock<std::mutex> lk(*mtx);
                    cv->wait(lk, [finished]() { return *finished; });
                }
                if (serialPort->isConnected()) {
                    serialPort->ptt(true);
                    wxSleep(1);
                    serialPort->ptt(false);
                    serialPort->disconnect();
                }
                // ptt() and disconnect() only queue the work; the controller's
                // destructor waits for it.
                releaseController(std::move(serialPort));
            });
        } else {
            isTesting_ = false;
            updateRadioControlState();
        }
    } else if (rigControlIs_(RigControlChoice::CM108_PTT)) {
        auto device = m_cm108DeviceList->chosen();
        int gpioSelection = m_cbCm108Gpio->GetSelection();
        int gpio = gpioSelection >= 0 ? gpioSelection + Cm108PttController::MIN_GPIO : Cm108PttController::DEFAULT_GPIO;
        std::shared_ptr<Cm108PttController> cm108 =
            std::make_shared<Cm108PttController>(
                (const char*)device.path.ToUTF8(), (uint16_t)device.vendorId, (uint16_t)device.productId, gpio);

        // (The problem's read here, on the controller's thread, as it's raised.)
        auto controller = cm108.get();
        cm108->onRigError += [=, this](IRigController*, std::string const& error) {
            auto problem = controller->lastProblem();
            gate->run([&]() {
                CallAfter([=, this]() {
                    wxMessageBox(Cm108ErrorMessage(problem, error), _("Error"), wxOK | wxICON_ERROR, this);
                });
            });
            finish();
        };
        cm108->onRigConnected += [=](IRigController*) { finish(); };

        m_testPttThread = std::thread([=]() mutable {
            cm108->connect();
            {
                std::unique_lock<std::mutex> lk(*mtx);
                cv->wait(lk, [finished]() { return *finished; });
            }
            if (cm108->isConnected()) {
                cm108->ptt(true);
                wxSleep(1);
                cm108->ptt(false);
                cm108->disconnect();
            }
            // (As above: the controller's destructor waits for the work.)
            releaseController(std::move(cm108));
        });
    }
#if defined(WIN32)
    else if (rigControlIs_(RigControlChoice::OMNIRIG)) {
        std::shared_ptr<OmniRigController> omniRig =
            std::make_shared<OmniRigController>(m_cbOmniRigRigId->GetCurrentSelection());

        omniRig->onRigError += [=, this](IRigController*, std::string error) {
            gate->run([&]() {
                CallAfter([=, this]() {
                    // TRANSLATORS: %s is the error message returned by OmniRig.
                    wxMessageBox(wxString::Format(_("Couldn't connect to Radio with OmniRig (%s). Make sure the rig ID and OmniRig configuration is correct."), error),
                        _("Error"), wxOK | wxICON_ERROR, this);
                });
            });
            finish();
        };
        // (As above: the handlers the controller holds mustn't hold it back.)
        std::weak_ptr<OmniRigController> weakOmniRig = omniRig;
        omniRig->onRigConnected += [=](IRigController*) {
            if (auto rig = weakOmniRig.lock()) rig->ptt(true);
        };
        omniRig->onPttChange += [=](IRigController*, bool state) {
            if (state) { std::this_thread::sleep_for(1s); if (auto rig = weakOmniRig.lock()) rig->ptt(false); }
            else        { finish(); }
        };

        m_testPttThread = std::thread([=]() mutable {
            omniRig->connect();
            {
                std::unique_lock<std::mutex> lk(*mtx);
                cv->wait(lk, [finished]() { return *finished; });
            }
            // (As above: let go of the radio.)
            omniRig->disconnect();
            releaseController(std::move(omniRig));
        });
    }
#endif
    else if (rigControlIs_(RigControlChoice::TCI)) {
        wxString host = m_tcTciHost->GetValue();
        host.Trim(true).Trim(false);
        long long port = 0;
        if (host.IsEmpty() || !ReadWholeNumber(m_tcTciPort->GetValue(), port) || port < 1 || port > 65535) {
            wxMessageBox(_("Please enter the host name and port of the TCI server."),
                _("Error"), wxOK | wxICON_ERROR, this);
            isTesting_ = false;
            updateRadioControlState();
            return;
        }

        std::shared_ptr<TciRigController> tciRig =
            std::make_shared<TciRigController>(
                (const char*)host.ToUTF8(), (int)port,
                m_cbTciTrx->GetCurrentSelection() >= 0 ? m_cbTciTrx->GetCurrentSelection() : 0);

        m_testPttIsTci = true;

        // How far the test got, for saying where it stopped if the server
        // never answers. A server can also answer PTT on by saying it's
        // still off (or PTT off by saying it's still on): nothing then
        // changes, so nothing else would end the test.
        enum { CONNECTING, KEYING, UNKEYING };
        auto stage = std::make_shared<std::atomic<int>>(CONNECTING); // relaxed: nothing else depends on it

        tciRig->onRigError += [=, this](IRigController*, std::string const& error) {
            // Not once the test has been given up on (or Settings closed):
            // e.g. a connection that's only now failed.
            bool over;
            {
                std::lock_guard<std::mutex> lk(*mtx);
                over = *finished;
            }
            if (!over) {
                gate->run([&]() {
                    CallAfter([=, this]() {
                        // TRANSLATORS: %s is the error message from TCI rig control.
                        wxMessageBox(wxString::Format(_("Couldn't control the radio via TCI (%s)"), wxGetTranslation(wxString::FromUTF8(error.c_str()))),
                            _("Error"), wxOK | wxICON_ERROR, this);
                    });
                });
            }
            finish();
        };
        // (As above: the handlers the controller holds mustn't hold it back.)
        std::weak_ptr<TciRigController> weakTciRig = tciRig;
        tciRig->onRigConnected += [=](IRigController*) {
            stage->store(KEYING, std::memory_order_relaxed);
            if (auto rig = weakTciRig.lock()) rig->ptt(true);
        };
        tciRig->onPttChange += [=](IRigController*, bool state) {
            if (state) {
                stage->store(UNKEYING, std::memory_order_relaxed);
                std::this_thread::sleep_for(1s);
                if (auto rig = weakTciRig.lock()) rig->ptt(false);
            }
            else { finish(); }
        };

        m_testPttThread = std::thread([=, this]() mutable {
            tciRig->connect();
            bool timedOut = false;
            {
                // Longer than connecting (TciSession gives the handshake 5 s
                // and READY 2 s) and keying the radio for a second, with a
                // second to confirm each change, take.
                std::unique_lock<std::mutex> lk(*mtx);
                if (!cv->wait_for(lk, 15s, [finished]() { return *finished; })) {
                    timedOut = true;
                    *finished = true;
                }
            }
            if (timedOut) {
                int where = stage->load(std::memory_order_relaxed);
                log_warn("TCI: Test PTT got no answer from the server (%s)",
                    where == CONNECTING ? "connecting" : where == KEYING ? "turning PTT on" : "turning PTT off");
                gate->run([&]() {
                    CallAfter([=, this]() {
                        wxString message;
                        if (where == CONNECTING) {
                            // TRANSLATORS: %s is the TCI server's host name and %d its port.
                            message = wxString::Format(_("The TCI server at %s port %d didn't answer. Make sure the radio's software is running and its TCI server is enabled."), host, (int)port);
                        } else if (where == KEYING) {
                            message = _("The TCI server didn't key the radio. FreeDV's log shows what it answered.");
                        } else {
                            message = _("The TCI server didn't confirm that the radio stopped transmitting. FreeDV has asked it again; make sure the radio isn't still transmitting.");
                        }
                        wxMessageBox(message, _("Error"), wxOK | wxICON_ERROR, this);
                    });
                });
            }
            // (As above: let go of the radio. Disconnecting turns PTT off if
            // it was turned on.)
            tciRig->disconnect();
            releaseController(std::move(tciRig));
        });
    }
}

//-------------------------------------------------------------------------
// populateAudioDeviceList()
//-------------------------------------------------------------------------
void OptionsDlg::populateAudioDeviceList(wxListCtrl* list, IAudioEngine::AudioDirection direction)
{
    list->ClearAll();

    wxListItem col;
    col.SetAlign(wxLIST_FORMAT_LEFT);
    col.SetText(_("Device"));
    list->InsertColumn(0, col);

    col.SetAlign(wxLIST_FORMAT_LEFT);
    col.SetText(_("API"));
    list->InsertColumn(1, col);

    col.SetAlign(wxLIST_FORMAT_CENTRE);
    col.SetText(_("Default Sample Rate"));
    list->InsertColumn(2, col);

    auto engine = AudioEngineFactory::GetAudioEngine();
    engine->start();
    auto devList = engine->getAudioDeviceList(direction);
    engine->stop();

    auto& names = audioDeviceNames_[list];
    names.clear();
    for (auto& dev : devList)
    {
        long idx = list->InsertItem(list->GetItemCount(), dev.getDisplayName());
        list->SetItem(idx, 1, dev.apiName);
        list->SetItem(idx, 2, wxString::Format("%d Hz", dev.defaultSampleRate));
        names.push_back(dev.name);
    }
    // TRANSLATORS: Shown in the audio device lists to indicate that no device is selected.
    list->InsertItem(list->GetItemCount(), _("none"));
    names.push_back("none");

    list->SetColumnWidth(0, wxLIST_AUTOSIZE_USEHEADER);
    list->SetColumnWidth(1, wxLIST_AUTOSIZE_USEHEADER);
    list->SetColumnWidth(2, wxLIST_AUTOSIZE_USEHEADER);

    // Resize column 0 to use remaining space
    auto spaceUsed = list->GetColumnWidth(1) + list->GetColumnWidth(2);
    auto spaceAvailable = list->GetClientSize().GetWidth() - 50; // to ensure scrollbar doesn't appear
    auto spaceNeeded = spaceAvailable - spaceUsed;
    if (list->GetColumnWidth(0) < spaceNeeded)
    {
        list->SetColumnWidth(0, spaceNeeded);
    }
}

//-------------------------------------------------------------------------
// selectListDevice()
//-------------------------------------------------------------------------
void OptionsDlg::selectListDevice(wxListCtrl* list, wxTextCtrl* tc, const wxString& devName)
{
    wxString target = devName.IsEmpty() ? wxString("none") : devName;
    auto& names = audioDeviceNames_[list];
    for (long i = 0; i < list->GetItemCount() && i < (long)names.size(); i++)
    {
        if (names[i].IsSameAs(target))
        {
            list->SetItemState(i, wxLIST_STATE_SELECTED | wxLIST_STATE_FOCUSED,
                                  wxLIST_STATE_SELECTED | wxLIST_STATE_FOCUSED);
            list->EnsureVisible(i);
            onAudioDeviceSelected(list, tc, i);
            return;
        }
    }
    tc->SetValue(wxEmptyString);
    tc->SetClientObject(nullptr);
}

//-------------------------------------------------------------------------
// onAudioDeviceSelected() - shows the user-friendly name of the selected
// device while retaining its internal name for saving to the config.
//-------------------------------------------------------------------------
void OptionsDlg::onAudioDeviceSelected(wxListCtrl* list, wxTextCtrl* tc, long index)
{
    auto& names = audioDeviceNames_[list];
    tc->SetValue(list->GetItemText(index, 0));
    tc->SetClientObject(index < (long)names.size() ? new wxStringClientData(names[index]) : nullptr);
}

wxString OptionsDlg::getSelectedAudioDeviceName(wxTextCtrl* tc)
{
    auto data = static_cast<wxStringClientData*>(tc->GetClientObject());
    return data != nullptr ? data->GetData() : wxString(wxEmptyString);
}

void OptionsDlg::OnSoundCard1InDeviceSelect(wxListEvent& evt)
{
    onAudioDeviceSelected(m_lcSoundCard1InDevice, m_tcSoundCard1InDevice, evt.GetIndex());
}

void OptionsDlg::OnSoundCard1OutDeviceSelect(wxListEvent& evt)
{
    onAudioDeviceSelected(m_lcSoundCard1OutDevice, m_tcSoundCard1OutDevice, evt.GetIndex());
}

void OptionsDlg::OnSoundCard2InDeviceSelect(wxListEvent& evt)
{
    onAudioDeviceSelected(m_lcSoundCard2InDevice, m_tcSoundCard2InDevice, evt.GetIndex());
}

void OptionsDlg::OnSoundCard2OutDeviceSelect(wxListEvent& evt)
{
    onAudioDeviceSelected(m_lcSoundCard2OutDevice, m_tcSoundCard2OutDevice, evt.GetIndex());
}

void OptionsDlg::OnTxReceiveOnlyChanged(wxCommandEvent&)
{
    bool rxOnly = m_ckTxReceiveOnly->GetValue();
    m_lcSoundCard2InDevice->Enable(!rxOnly);
    m_tcSoundCard2InDevice->Enable(!rxOnly);
    m_lcSoundCard2OutDevice->Enable(!rxOnly);
    m_tcSoundCard2OutDevice->Enable(!rxOnly);
    m_btnSoundCard2InTest->Enable(!rxOnly);
    m_btnSoundCard2OutTest->Enable(!rxOnly);
}

void OptionsDlg::OnRefreshAudioDevices(wxCommandEvent&)
{
    // Restart engine so it re-enumerates available devices
    auto engine = AudioEngineFactory::GetAudioEngine();
    engine->stop();
    engine->start();

    repopulateAudioDeviceLists_();
}

//-------------------------------------------------------------------------
// repopulateAudioDeviceLists_() - lists the audio devices again, keeping
// the ones chosen where they're still there.
//-------------------------------------------------------------------------
void OptionsDlg::repopulateAudioDeviceLists_()
{
    // Preserve the user's current selections so they survive the repopulation
    wxString sel1In  = getSelectedAudioDeviceName(m_tcSoundCard1InDevice);
    wxString sel1Out = getSelectedAudioDeviceName(m_tcSoundCard1OutDevice);
    wxString sel2In  = getSelectedAudioDeviceName(m_tcSoundCard2InDevice);
    wxString sel2Out = getSelectedAudioDeviceName(m_tcSoundCard2OutDevice);

    // Repopulate all four lists with fresh device data
    populateAudioDeviceList(m_lcSoundCard1InDevice,  IAudioEngine::AUDIO_ENGINE_IN);
    populateAudioDeviceList(m_lcSoundCard1OutDevice, IAudioEngine::AUDIO_ENGINE_OUT);
    populateAudioDeviceList(m_lcSoundCard2InDevice,  IAudioEngine::AUDIO_ENGINE_IN);
    populateAudioDeviceList(m_lcSoundCard2OutDevice, IAudioEngine::AUDIO_ENGINE_OUT);

    // Reselect previously chosen devices (falls back to empty if device disappeared)
    selectListDevice(m_lcSoundCard1InDevice,  m_tcSoundCard1InDevice,  sel1In);
    selectListDevice(m_lcSoundCard1OutDevice, m_tcSoundCard1OutDevice, sel1Out);
    selectListDevice(m_lcSoundCard2InDevice,  m_tcSoundCard2InDevice,  sel2In);
    selectListDevice(m_lcSoundCard2OutDevice, m_tcSoundCard2OutDevice, sel2Out);
}

//-------------------------------------------------------------------------
// disableAllAudioTestButtons() / enableAllAudioTestButtons() - helpers
//-------------------------------------------------------------------------
static void setAudioTestButtonsEnabled(bool enabled,
    wxButton* b1in, wxButton* b1out, wxButton* b2in, wxButton* b2out)
{
    b1in->Enable(enabled);
    b1out->Enable(enabled);
    b2in->Enable(enabled);
    b2out->Enable(enabled);
}

//-------------------------------------------------------------------------
// testAudioOutput() - plays a 400 Hz sine wave on the selected output device
//-------------------------------------------------------------------------
void OptionsDlg::testAudioOutput(const wxString& devName, wxButton* btn)
{
    if (devName.IsEmpty() || devName == "none")
    {
        wxMessageBox(_("Please select an audio output device first."), _("Audio Test"), wxOK | wxICON_INFORMATION, this);
        return;
    }

    setAudioTestButtonsEnabled(false, m_btnSoundCard1InTest, m_btnSoundCard1OutTest, m_btnSoundCard2InTest, m_btnSoundCard2OutTest);
    btn->SetLabel(_("Playing"));

    m_audioPlotThread = new std::thread([&](wxString const& devName, wxButton* btn) {
        auto engine = AudioEngineFactory::GetAudioEngine();
        engine->start();
        auto devList = engine->getAudioDeviceList(IAudioEngine::AUDIO_ENGINE_OUT);
        for (auto& devInfo : devList)
        {
            if (devInfo.name.IsSameAs(devName))
            {
                int n = 0;
                auto device = engine->getAudioDevice(devInfo.name, IAudioEngine::AUDIO_ENGINE_OUT, devInfo.defaultSampleRate, 1);
                if (device)
                {
                    device->setOnAudioData([](IAudioDevice& dev, void* data, size_t numSamples, void* state) FREEDV_NONBLOCKING {
                        int* np = static_cast<int*>(state);
                        if (data != nullptr)
                        {
                            short* out = static_cast<short*>(data);
                            for (size_t j = 0; j < numSamples; j++, (*np)++)
                            {
                                out[j] = (short)(2000.0 * cos(6.2832 * (*np) * 400.0 / dev.getSampleRate()));
                            }
                        }
                    }, &n);
                    device->setDescription("Options Audio Output Test");
                    device->start();
                    std::this_thread::sleep_for(std::chrono::seconds(OPTIONS_AUDIO_TEST_DURATION_SECS));
                    device->stop();
                }
                break;
            }
        }
        engine->stop();

        CallAfter([&, btn]() {
            m_audioPlotThread->join();
            delete m_audioPlotThread;
            m_audioPlotThread = nullptr;
            btn->SetLabel(_("Test"));
            setAudioTestButtonsEnabled(true, m_btnSoundCard1InTest, m_btnSoundCard1OutTest, m_btnSoundCard2InTest, m_btnSoundCard2OutTest);
        });
    }, devName, btn);
}

//-------------------------------------------------------------------------
// testAudioInput() - records 5 s on the input device then plays back on output
//-------------------------------------------------------------------------
void OptionsDlg::testAudioInput(const wxString& inDevName, const wxString& outDevName, wxButton* btn)
{
    if (inDevName.IsEmpty() || inDevName == "none")
    {
        wxMessageBox(_("Please select an audio input device first."), _("Audio Test"), wxOK | wxICON_INFORMATION, this);
        return;
    }

    setAudioTestButtonsEnabled(false, m_btnSoundCard1InTest, m_btnSoundCard1OutTest, m_btnSoundCard2InTest, m_btnSoundCard2OutTest);
    btn->SetLabel(_("Recording"));

    m_audioPlotThread = new std::thread([&](wxString const& inDev, wxString const& outDev, wxButton* btn) {
        auto engine = AudioEngineFactory::GetAudioEngine();
        engine->start();
        auto inDevList = engine->getAudioDeviceList(IAudioEngine::AUDIO_ENGINE_IN);
        for (auto& devInfo : inDevList)
        {
            if (!devInfo.name.IsSameAs(inDev))
                continue;

            int inSampleRate = devInfo.defaultSampleRate;
            int inTotalSamples = inSampleRate * OPTIONS_AUDIO_RECORD_DURATION_SECS;
            std::vector<short> recordBuf(inTotalSamples, 0);

            struct RecordState { std::vector<short>* buf; int pos; };
            RecordState recState = { &recordBuf, 0 };

            auto inDevice = engine->getAudioDevice(devInfo.name, IAudioEngine::AUDIO_ENGINE_IN, inSampleRate, 1);
            if (inDevice)
            {
                inDevice->setOnAudioData([](IAudioDevice&, void* data, size_t numSamples, void* state) FREEDV_NONBLOCKING {
                    auto* s = static_cast<RecordState*>(state);
                    if (data != nullptr)
                    {
                        const short* in = static_cast<const short*>(data);
                        for (size_t j = 0; j < numSamples && s->pos < (int)s->buf->size(); j++)
                            (*s->buf)[s->pos++] = in[j];
                    }
                }, &recState);
                inDevice->setDescription("Options Audio Input Test");
                inDevice->start();
                std::this_thread::sleep_for(std::chrono::seconds(OPTIONS_AUDIO_RECORD_DURATION_SECS));
                inDevice->stop();

                CallAfter([btn]() { btn->SetLabel(_("Playing")); });

                // Play back the recording on the output device
                if (!outDev.IsEmpty() && outDev != "none")
                {
                    auto outDevList = engine->getAudioDeviceList(IAudioEngine::AUDIO_ENGINE_OUT);
                    for (auto& outDevInfo : outDevList)
                    {
                        if (!outDevInfo.name.IsSameAs(outDev))
                            continue;

                        int outSampleRate = outDevInfo.defaultSampleRate;

                        // Resample recorded buffer if input and output rates differ
                        std::vector<short> resampledBuf;
                        const std::vector<short>* playBuf = &recordBuf;

                        if (outSampleRate != inSampleRate)
                        {
                            std::vector<float> floatIn(recordBuf.size());
                            src_short_to_float_array(recordBuf.data(), floatIn.data(), (int)recordBuf.size());

                            int outSamples = (int)((double)inTotalSamples * outSampleRate / inSampleRate) + 1;
                            std::vector<float> floatOut(outSamples);

                            SRC_DATA srcData = {};
                            srcData.data_in      = floatIn.data();
                            srcData.data_out     = floatOut.data();
                            srcData.input_frames = (long)recordBuf.size();
                            srcData.output_frames = (long)outSamples;
                            srcData.end_of_input  = 1;
                            srcData.src_ratio     = (double)outSampleRate / (double)inSampleRate;

                            if (src_simple(&srcData, SRC_SINC_MEDIUM_QUALITY, 1) == 0)
                            {
                                resampledBuf.resize(srcData.output_frames_gen);
                                src_float_to_short_array(floatOut.data(), resampledBuf.data(), (int)srcData.output_frames_gen);
                                playBuf = &resampledBuf;
                            }
                        }

                        struct PlayState { const std::vector<short>* buf; int pos; };
                        PlayState playState = { playBuf, 0 };

                        auto outDevice = engine->getAudioDevice(outDevInfo.name, IAudioEngine::AUDIO_ENGINE_OUT, outSampleRate, 1);
                        if (outDevice)
                        {
                            outDevice->setOnAudioData([](IAudioDevice&, void* data, size_t numSamples, void* state) FREEDV_NONBLOCKING {
                                auto* s = static_cast<PlayState*>(state);
                                if (data != nullptr)
                                {
                                    short* out = static_cast<short*>(data);
                                    for (size_t j = 0; j < numSamples; j++)
                                        out[j] = (s->pos < (int)s->buf->size()) ? (*s->buf)[s->pos++] : 0;
                                }
                            }, &playState);
                            outDevice->setDescription("Options Audio Input Playback");
                            outDevice->start();
                            std::this_thread::sleep_for(std::chrono::seconds(OPTIONS_AUDIO_RECORD_DURATION_SECS));
                            outDevice->stop();
                        }
                        break;
                    }
                }
            }
            break;
        }
        engine->stop();

        CallAfter([&, btn]() {
            m_audioPlotThread->join();
            delete m_audioPlotThread;
            m_audioPlotThread = nullptr;
            btn->SetLabel(_("Test"));
            setAudioTestButtonsEnabled(true, m_btnSoundCard1InTest, m_btnSoundCard1OutTest, m_btnSoundCard2InTest, m_btnSoundCard2OutTest);
        });
    }, inDevName, outDevName, btn);
}

//-------------------------------------------------------------------------
// OnSoundCard1InTest()
//-------------------------------------------------------------------------
void OptionsDlg::OnSoundCard1InTest(wxCommandEvent&)
{
    // What's recorded is played back through the speaker/headphones (which,
    // in this window, is always the first output device) so that it can be heard.
    testAudioInput(getSelectedAudioDeviceName(m_tcSoundCard1InDevice), getSelectedAudioDeviceName(m_tcSoundCard1OutDevice), m_btnSoundCard1InTest);
}

//-------------------------------------------------------------------------
// OnSoundCard1OutTest()
//-------------------------------------------------------------------------
void OptionsDlg::OnSoundCard1OutTest(wxCommandEvent&)
{
    testAudioOutput(getSelectedAudioDeviceName(m_tcSoundCard1OutDevice), m_btnSoundCard1OutTest);
}

//-------------------------------------------------------------------------
// OnSoundCard2InTest()
//-------------------------------------------------------------------------
void OptionsDlg::OnSoundCard2InTest(wxCommandEvent&)
{
    // Played back through the speaker/headphones, not the radio.
    testAudioInput(getSelectedAudioDeviceName(m_tcSoundCard2InDevice), getSelectedAudioDeviceName(m_tcSoundCard1OutDevice), m_btnSoundCard2InTest);
}

//-------------------------------------------------------------------------
// OnSoundCard2OutTest()
//-------------------------------------------------------------------------
void OptionsDlg::OnSoundCard2OutTest(wxCommandEvent&)
{
    testAudioOutput(getSelectedAudioDeviceName(m_tcSoundCard2OutDevice), m_btnSoundCard2OutTest);
}
