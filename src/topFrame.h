//==========================================================================
// Name:            topFrame.h
//
// Purpose:         Implements simple wxWidgets application with GUI.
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
#ifndef __TOPFRAME_H__
#define __TOPFRAME_H__

#include "git_version.h"
#include <wx/version.h>
#include <wx/artprov.h>
#include <wx/intl.h>
#include <wx/string.h>
#include <wx/bitmap.h>
#include <wx/image.h>
#include <wx/icon.h>
#include <wx/menu.h>
#include <wx/gdicmn.h>
#include <wx/font.h>
#include <wx/colour.h>
#include <wx/settings.h>
#include <wx/gauge.h>
#include "gui/controls/LevelMeterLed.h"
#include <wx/textctrl.h>
#include <wx/sizer.h>
#include <wx/statbox.h>
#include <wx/aui/auibook.h>
#include <wx/tglbtn.h>
#include <wx/slider.h>
#include <wx/checkbox.h>
#include <wx/statusbr.h>
#include <wx/frame.h>
#include <wx/statbmp.h>
#include <wx/stattext.h>
#include <wx/button.h>
#include <wx/dialog.h>
#include <wx/radiobut.h>
#include <wx/combobox.h>
#include <wx/panel.h>
#include <wx/listbox.h>
#include <wx/notebook.h>
#include <wx/listctrl.h>
#include <wx/collpane.h>
#include <wx/combo.h>

#include "gui/util/wxListViewComboPopup.h"
#include "gui/controls/MsgListPopup.h"

///////////////////////////////////////////////////////////////////////////

#define ID_OPEN 1000
#define ID_SAVE 1001
#define ID_CLOSE 1002
#define ID_EXIT 1003
#define ID_COPY 1004
#define ID_CUT 1005
#define ID_PASTE 1006
#define ID_OPTIONS 1007
#define ID_ABOUT 1008

#define ID_MODE_COLLAPSE 1100

// Tools > RADE Version
#define ID_RADE_V1 1190
#define ID_RADE_V2 1191

class wxListViewComboPopup;

// Popup position for a right-click menu anchored to the left of btn (to
// avoid running off the right screen edge on X11). On GTK/Wayland, GDK's
// own popup placement already avoids screen edges correctly, and this
// manual offset doesn't translate to Wayland's surface-relative anchor
// model (it ends up placed at the toplevel's origin instead), so this
// returns wxDefaultPosition there and lets GTK position it automatically.
wxPoint LeftOffsetContextMenuPosition(wxWindow* btn);

///////////////////////////////////////////////////////////////////////////////
/// Class TopFrame
///////////////////////////////////////////////////////////////////////////////
class TopFrame : public wxFrame
{        
    protected:
        wxPanel* m_panel;
        wxMenuBar* m_menubarMain;
        wxMenu* file;
        wxMenu* edit;
        wxMenu* settings;
        wxMenu* tools;
        wxMenu* help;
        wxGauge* m_gaugeSNR;
        wxStaticText* m_textSNR;
        wxCheckBox* m_ckboxSNR;
        LevelMeterLed* m_gaugeLevel;

        wxButton*     m_BtnCallSignReset;
        wxTextCtrl*   m_txtCtrlCallSign;
        
        wxComboCtrl*   m_cboLastReportedCallsigns;
        wxListViewComboPopup* m_lastReportedCallsignListView;
        
        wxStaticText* m_txtModeStatus;

        wxStaticText* m_txtTxLevelNum;
        wxButton* m_btnTxLevelMM;
        wxButton* m_btnTxLevelM;
        wxButton* m_btnTxLevelP;
        wxButton* m_btnTxLevelPP;
        wxSlider* m_sliderMicSpkrLevel;
        wxStaticText* m_txtMicSpkrLevelNum;
        
        wxStatusBar* m_statusBar1;

        wxStaticBox* statsBox;
        wxButton*     m_BtnBerReset;
        wxStaticText  *m_textCurrentDecodeMode;
        wxStaticText  *m_textBits;
        wxStaticText  *m_textErrors;
        wxStaticText  *m_textBER;
        wxStaticText  *m_textResyncs;
        wxStaticText  *m_textClockOffset;
        wxStaticText  *m_textFreqOffset;
        wxStaticText  *m_textSyncMetric;
        wxStaticText  *m_textCodec2Var;

        wxStaticText  *m_textSync;
        wxButton      *m_btnCenterRx;
        
        wxToggleButton      *m_audioRecord;
        
        wxButton*     m_logQSO;

        wxSizer* rightSizer;

        wxStaticBox* modeBox;
        wxStaticBoxSizer* sbSizer_mode;
        
        wxMenuItem* m_menuItemPlayFileFromRadio;
        wxMenuItem* m_menuItemExportConfig;
        wxMenuItem* m_menuItemImportConfig;

        wxToggleButton *m_reporterHidden;
    
        // Virtual event handlers, override them in your derived class
        virtual void OnActivateWindow(wxActivateEvent& event) { event.Skip(); }
        virtual void topFrame_OnClose( wxCloseEvent& event ) { event.Skip(); }
        virtual void topFrame_OnPaint( wxPaintEvent& event ) { event.Skip(); }
        virtual void topFrame_OnSize( wxSizeEvent& event ) { event.Skip(); }
        virtual void topFrame_OnUpdateUI( wxUpdateUIEvent& event ) { event.Skip(); }

        virtual void OnExit( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnTop( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnToolsFreeDVReporter( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnToolsFreeDVReporterUI( wxUpdateUIEvent& event ) { event.Skip(); }
        virtual void OnToolsFilter( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnToolsFilterUI( wxUpdateUIEvent& event ) { event.Skip(); }
        virtual void OnToolsRadeVersion( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnToolsRadeVersionUI( wxUpdateUIEvent& event ) { event.Skip(); }
        virtual void OnToolsSetupWizard( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnToolsSetupWizardUI( wxUpdateUIEvent& event ) { event.Skip(); }
        virtual void OnToolsOptions( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnCenterRx( wxCommandEvent& event ) { event.Skip(); }

        virtual void OnToolsUDP( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnToolsOptionsUI( wxUpdateUIEvent& event ) { event.Skip(); }
        virtual void OnPlayFileFromRadio( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnToolsExportConfig( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnToolsExportConfigUI( wxUpdateUIEvent& event ) { event.Skip(); }
        virtual void OnToolsImportConfig( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnToolsImportConfigUI( wxUpdateUIEvent& event ) { event.Skip(); }
        virtual void OnToolsLoadDefaultConfig( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnToolsLoadDefaultConfigUI( wxUpdateUIEvent& event ) { event.Skip(); }

        virtual void OnHelpCheckUpdates( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnHelpCheckUpdatesUI( wxUpdateUIEvent& event ) { event.Skip(); }
        virtual void OnHelpAbout( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnHelpManual( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnCheckSNRClick( wxCommandEvent& event ) { event.Skip(); }

        virtual void OnTogBtnOnOff( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnTogBtnAnalogClick( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnTogBtnVoiceKeyerClick( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnTogBtnVoiceKeyerRightClick( wxContextMenuEvent& event ) { event.Skip(); }

        virtual void OnTogBtnPTT( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnTogBtnPTTRightClick( wxContextMenuEvent& event ) { event.Skip(); }

        virtual void OnHelp( wxCommandEvent& event ) { event.Skip(); }
        
        virtual void OnTogBtnRecord( wxCommandEvent& event ) { event.Skip(); }
        
        virtual void OnLogQSO(wxCommandEvent& event) { event.Skip(); }

        virtual void OnTogBtnAnalogClickUI(wxUpdateUIEvent& event) { event.Skip(); }
        virtual void OnTogBtnRxIDUI(wxUpdateUIEvent& event ) { event.Skip(); }
        virtual void OnTogBtnTxIDUI(wxUpdateUIEvent& event ) { event.Skip(); }
        virtual void OnTogBtnPTT_UI(wxUpdateUIEvent& event ) { event.Skip(); }
        virtual void OnTogBtnOnOffUI(wxUpdateUIEvent& event ) { event.Skip(); }

        virtual void OnCallSignReset( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnBerReset( wxCommandEvent& event ) { event.Skip(); }
        
        virtual void OnChangeTxMode( wxCommandEvent& event ) { event.Skip(); }
        
        virtual void OnTxLevelDecrBig( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnTxLevelDecr( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnTxLevelIncr( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnTxLevelIncrBig( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnTxLevelMouseWheel( wxMouseEvent& event ) { event.Skip(); }
        virtual void OnTxLevelContextMenu( wxContextMenuEvent& event ) { event.Skip(); }
        virtual void OnTuneAttenContextMenu( wxContextMenuEvent& event ) { event.Skip(); }

        virtual void OnChangeMicSpkrLevel( wxScrollEvent& event ) { event.Skip(); }
        
        virtual void OnChangeReportFrequency( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnChangeReportFrequencyVerify( wxCommandEvent& event ) { event.Skip(); }
                
        virtual void OnReportFrequencySetFocus(wxFocusEvent& event) { event.Skip(); }
        virtual void OnReportFrequencyKillFocus(wxFocusEvent& event) { event.Skip(); }
        virtual void OnReportFrequencyContextMenu(wxContextMenuEvent& event) { event.Skip(); }
        virtual void OnReportFrequencyItemMenu(int) { }
        virtual void OnReportFrequencyItemDelete(int) { }
        virtual wxString ReportFrequencyItemToolTip(int) { return wxEmptyString; }

        virtual void OnSystemColorChanged(wxSysColourChangedEvent& event) { event.Skip(); }
                
        virtual void OnResetMicSpkrLevel(wxMouseEvent& event) { event.Skip(); }
        
        virtual void OnRightClickCallsignList(wxMouseEvent& event) { event.Skip(); }

        virtual void OnOpenCallsignList( wxCommandEvent& event ) { event.Skip(); }
        virtual void OnCloseCallsignList( wxCommandEvent& event ) { event.Skip(); }

        virtual void OnToggleReporterVisibility (wxCommandEvent& event) { event.Skip(); }
        
        virtual void OnTogBtnTune(wxCommandEvent& event) { event.Skip(); }

        void setVoiceKeyerButtonLabel_(wxString filename);
        
    public:
        wxToggleButton* m_togBtnOnOff;
        wxToggleButton* m_togBtnAnalog;
        wxToggleButton* m_togBtnVoiceKeyer;
        wxToggleButton* m_btnTogPTT;
        wxToggleButton* m_btnTogTune;
        wxAuiNotebook* m_auiNbookCtrl;
        wxComboCtrl*  m_cboReportFrequency;
        MsgListPopup* m_reportFrequencyList;   // m_cboReportFrequency's drop-down list
        wxStaticBox*  m_freqBox;
        wxStaticBox*  m_txLevelBox;
        wxStaticBox* micSpeakerBox;

        TopFrame( wxWindow* parent, wxWindowID id = wxID_ANY, const wxString& title = _("FreeDV "), const wxPoint& pos = wxDefaultPosition, const wxSize& size = wxSize(561,300 ), long style = wxDEFAULT_FRAME_STYLE|wxRESIZE_BORDER );

        ~TopFrame();
};

// Override for wxAuiNotebook to prevent tabbing to it.
class TabFreeAuiNotebook : public wxAuiNotebook
{
public:
    TabFreeAuiNotebook(wxWindow *parent, wxWindowID id=wxID_ANY, const wxPoint &pos=wxDefaultPosition, const wxSize &size=wxDefaultSize, long style=wxAUI_NB_DEFAULT_STYLE);
    virtual ~TabFreeAuiNotebook() = default;

    bool AcceptsFocus() const;
    bool AcceptsFocusFromKeyboard() const;
    bool AcceptsFocusRecursively() const;

#if !wxCHECK_VERSION(3, 3, 0)
    // wxAuiNotebook::SaveLayout()/LoadLayout() are only available in
    // wxWidgets 3.3+. Older wxWidgets (e.g. as still packaged by some
    // Linux distributions) falls back to this hand-rolled implementation
    // so that tab layout persistence is still available.
    wxString SavePerspective();
    bool LoadPerspective(const wxString& layout);
#endif // !wxCHECK_VERSION(3, 3, 0)
};

#endif //__TOPFRAME_H__
