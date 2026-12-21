//==========================================================================
// Name:            begin_recording.cpp
// Purpose:         Dialog for setting up recordings.
// Created:         January 4, 2026
// Authors:         Mooneer Salem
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

#include <wx/wx.h>
#include "begin_recording.h"

namespace
{
    // The recording suffix is used verbatim as part of a filename, and its value
    // may come from another user's callsign via FreeDV Reporter as well as from
    // manual entry. Restrict it to a safe whitelist rather than chasing individual
    // characters (e.g. '/' and '\' are path separators on various platforms, ':'
    // has special meaning to NTFS, etc.) so it can't affect where the file ends up.
    bool IsAllowedRecordingSuffixChar(int ch)
    {
        return (ch >= 'a' && ch <= 'z') ||
               (ch >= 'A' && ch <= 'Z') ||
               (ch >= '0' && ch <= '9') ||
               ch == '_';
    }

    wxString SanitizeRecordingSuffix(wxString const& input)
    {
        wxString result = input;
        for (auto ch : result)
        {
            if (!IsAllowedRecordingSuffixChar(ch))
            {
                ch = '_';
            }
        }
        return result;
    }
}

BeginRecordingDialog::BeginRecordingDialog(wxWindow* parent, wxString const& defaultRecordingSuffix) 
    : wxDialog(parent, wxID_ANY, _("Start Recording"), wxDefaultPosition, wxSize(250,-1), wxDEFAULT_DIALOG_STYLE|wxRESIZE_BORDER|wxTAB_TRAVERSAL)
{    
    WXWIDGETS_SET_LAYOUT_DIRECTION;
       
    // Create top-level of control hierarchy.
    wxPanel* panel = new wxPanel(this);
    wxBoxSizer* sectionSizer = new wxBoxSizer(wxVERTICAL);
    
    wxStaticBox* recordingSettingsBox = new wxStaticBox(panel, wxID_ANY, _("Recording Settings"));
    wxStaticBoxSizer* recordingSettingsBoxSizer = new wxStaticBoxSizer(recordingSettingsBox, wxVERTICAL);

    wxFlexGridSizer* gridSizerRecordingSettings = new wxFlexGridSizer(3, 2, 5, 5);
    gridSizerRecordingSettings->AddGrowableCol(1);

    // Recording suffix
    wxStaticText* labelRecordingSuffix = new wxStaticText(recordingSettingsBox, wxID_ANY, _("Recording suffix:"), wxDefaultPosition, wxSize(125,-1), 0);
    gridSizerRecordingSettings->Add(labelRecordingSuffix, 0, static_cast<int>(wxALIGN_CENTER_VERTICAL) | wxALIGN_RIGHT, 2);

    recordingSuffix_ = new wxTextCtrl(recordingSettingsBox, wxID_ANY, SanitizeRecordingSuffix(defaultRecordingSuffix), wxDefaultPosition, wxSize(125, -1), 0);
    gridSizerRecordingSettings->Add(recordingSuffix_, 0, static_cast<int>(wxALIGN_CENTER_VERTICAL) | wxEXPAND, 2);

    wxStaticText* labelRecordingType = new wxStaticText(recordingSettingsBox, wxID_ANY, _("Recording type:"), wxDefaultPosition, wxSize(125,-1), 0);
    gridSizerRecordingSettings->Add(labelRecordingType, 0, static_cast<int>(wxALIGN_CENTER_VERTICAL) | wxALIGN_RIGHT, 2);

    wxBoxSizer* typeSizer = new wxBoxSizer(wxHORIZONTAL);
    rawRecording_ = new wxRadioButton(recordingSettingsBox, wxID_ANY, _("Off Air"));
    rawRecording_->SetValue(true);
    typeSizer->Add(rawRecording_, 0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 2);
    decodedRecording_ = new wxRadioButton(recordingSettingsBox, wxID_ANY, _("Decoded"));
    typeSizer->Add(decodedRecording_, 0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 2);
    bothRecording_ = new wxRadioButton(recordingSettingsBox, wxID_ANY, _("Both"));
    typeSizer->Add(bothRecording_, 0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 2);
    gridSizerRecordingSettings->Add(typeSizer, 0, static_cast<int>(wxALIGN_CENTER_VERTICAL), 2);

    wxStaticText* labelRecordingFormat = new wxStaticText(recordingSettingsBox, wxID_ANY, _("Recording format:"), wxDefaultPosition, wxSize(125,-1), 0);
    gridSizerRecordingSettings->Add(labelRecordingFormat, 0, static_cast<int>(wxALIGN_CENTER_VERTICAL) | wxALIGN_RIGHT, 2);

    wxBoxSizer* formatSizer = new wxBoxSizer(wxHORIZONTAL);
    formatWav_ = new wxRadioButton(recordingSettingsBox, wxID_ANY, wxT("WAV"), wxDefaultPosition, wxDefaultSize, wxRB_GROUP);
    formatWav_->SetValue(true);
    formatSizer->Add(formatWav_, 0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 2);
    formatMp3_ = new wxRadioButton(recordingSettingsBox, wxID_ANY, wxT("MP3"));
    formatMp3_->Enable(false);
    formatSizer->Add(formatMp3_, 0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 2);
    gridSizerRecordingSettings->Add(formatSizer, 0, static_cast<int>(wxALIGN_CENTER_VERTICAL), 2);

    recordingSettingsBoxSizer->Add(gridSizerRecordingSettings, 0, static_cast<int>(wxEXPAND) | static_cast<int>(wxALIGN_LEFT), 2);
    sectionSizer->Add(recordingSettingsBoxSizer, 0, static_cast<int>(wxALL) | wxEXPAND, 2);

    // OK/Cancel buttons
    wxBoxSizer* buttonSizer = new wxBoxSizer(wxHORIZONTAL);

    m_buttonOK = new wxButton(panel, wxID_ANY, _("Start"));
    buttonSizer->Add(m_buttonOK, 0, static_cast<int>(wxALL), 2);

    m_buttonCancel = new wxButton(panel, wxID_CANCEL);
    buttonSizer->Add(m_buttonCancel, 0, static_cast<int>(wxALL), 2);

    sectionSizer->Add(buttonSizer, 0, static_cast<int>(wxALL) | wxALIGN_CENTER, 2);
    
    // Trigger auto-layout of window.
    // ==============================
    panel->SetSizer(sectionSizer);
    
    wxBoxSizer* panelSizer = new wxBoxSizer(wxVERTICAL);
    panelSizer->Add(panel, 0, wxEXPAND, 0);
    this->SetSizerAndFit(panelSizer);
    
    this->Layout();
    this->Centre(wxBOTH);
    this->SetMinSize(GetBestSize());
    
    // Window names, used by GUI test scripts to find controls (see test/gui).
    SetName("beginRecording");
    recordingSuffix_->SetName("beginRecording.recordingSuffix");
    rawRecording_->SetName("beginRecording.rawRecording");
    decodedRecording_->SetName("beginRecording.decodedRecording");
    bothRecording_->SetName("beginRecording.bothRecording");
    formatWav_->SetName("beginRecording.formatWav");
    formatMp3_->SetName("beginRecording.formatMp3");
    m_buttonOK->SetName("beginRecording.btnStart");
    m_buttonCancel->SetName("beginRecording.btnCancel");

    // Hook in events
    this->Connect(wxEVT_INIT_DIALOG, wxInitDialogEventHandler(BeginRecordingDialog::OnInitDialog));
    this->Connect(wxEVT_CLOSE_WINDOW, wxCloseEventHandler(BeginRecordingDialog::OnClose));
    
    rawRecording_->Connect(wxEVT_RADIOBUTTON, wxCommandEventHandler(BeginRecordingDialog::OnRecordingTypeChange), NULL, this);
    decodedRecording_->Connect(wxEVT_RADIOBUTTON, wxCommandEventHandler(BeginRecordingDialog::OnRecordingTypeChange), NULL, this);
    bothRecording_->Connect(wxEVT_RADIOBUTTON, wxCommandEventHandler(BeginRecordingDialog::OnRecordingTypeChange), NULL, this);

    recordingSuffix_->Connect(wxEVT_CHAR, wxKeyEventHandler(BeginRecordingDialog::OnRecordingSuffixChar), NULL, this);

    m_buttonOK->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(BeginRecordingDialog::OnOK), NULL, this);
    m_buttonCancel->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(BeginRecordingDialog::OnCancel), NULL, this);
}

BeginRecordingDialog::~BeginRecordingDialog()
{
    this->Disconnect(wxEVT_INIT_DIALOG, wxInitDialogEventHandler(BeginRecordingDialog::OnInitDialog));
    this->Disconnect(wxEVT_CLOSE_WINDOW, wxCloseEventHandler(BeginRecordingDialog::OnClose));
    
    rawRecording_->Disconnect(wxEVT_RADIOBUTTON, wxCommandEventHandler(BeginRecordingDialog::OnRecordingTypeChange), NULL, this);
    decodedRecording_->Disconnect(wxEVT_RADIOBUTTON, wxCommandEventHandler(BeginRecordingDialog::OnRecordingTypeChange), NULL, this);
    bothRecording_->Disconnect(wxEVT_RADIOBUTTON, wxCommandEventHandler(BeginRecordingDialog::OnRecordingTypeChange), NULL, this);

    recordingSuffix_->Disconnect(wxEVT_CHAR, wxKeyEventHandler(BeginRecordingDialog::OnRecordingSuffixChar), NULL, this);

    m_buttonOK->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(BeginRecordingDialog::OnOK), NULL, this);
    m_buttonCancel->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(BeginRecordingDialog::OnCancel), NULL, this);
}

wxString BeginRecordingDialog::getRecordingSuffix() const
{
    // Only typing is filtered as it happens; pasting isn't.
    return SanitizeRecordingSuffix(recordingSuffix_->GetValue());
}

void BeginRecordingDialog::OnInitDialog(wxInitDialogEvent&)
{
    // empty
}

void BeginRecordingDialog::OnCancel(wxCommandEvent&)
{
    this->EndModal(wxCANCEL);
}

void BeginRecordingDialog::OnClose(wxCloseEvent&)
{
    this->EndModal(wxCANCEL);
}

void BeginRecordingDialog::OnOK(wxCommandEvent&)
{
    this->EndModal(wxOK);
}

void BeginRecordingDialog::OnRecordingSuffixChar(wxKeyEvent& event)
{
    int keyCode = event.GetKeyCode();

    // Let control/navigation keys (backspace, delete, arrows, tab, enter,
    // Ctrl+<key> combos, etc.) pass through untouched.
    if (keyCode < WXK_SPACE || keyCode == WXK_DELETE || keyCode >= WXK_START)
    {
        event.Skip();
        return;
    }

    // Only alphanumerics and underscore are allowed through as-is; anything
    // else (including '/', '\' and other filesystem-significant characters)
    // is substituted with '_' on the fly rather than rejecting the keystroke.
    if (IsAllowedRecordingSuffixChar(keyCode))
    {
        event.Skip();
    }
    else
    {
        recordingSuffix_->WriteText(wxT("_"));
    }
}

void BeginRecordingDialog::OnRecordingTypeChange(wxCommandEvent&)
{
#if !defined(SNDFILE_NO_MP3_SUPPORT)
    if (decodedRecording_->GetValue())
    {
        formatMp3_->Enable(true);
    }
    else
    {
        // Off air and both recordings are WAV only.
        formatMp3_->Enable(false);
        formatWav_->SetValue(true);
    }
#endif // !defined(SNDFILE_NO_MP3_SUPPORT)
}
