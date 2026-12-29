//==========================================================================
// Name:            freedv_reporter.h
// Purpose:         Dialog that displays current FreeDV Reporter spots
// Created:         Jun 12, 2023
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

#ifndef __FREEDV_REPORTER_DIALOG__
#define __FREEDV_REPORTER_DIALOG__

#include <string>
#include <map>
#include <deque>
#include <mutex>
#include <vector>

#include <wx/tipwin.h>

// See showFrequencyTip_().
#if defined(__WXGTK__)
#define FREQUENCY_TIP_IS_TOOLTIP
#endif // defined(__WXGTK__)
#include <wx/combo.h>
#include <wx/dataview.h>
#include <wx/regex.h>
#include <wx/tglbtn.h>

class wxListBox;
class ReporterFilterEditor;

#include "../../main.h"
#include "defines.h"
#include "filter_frequency.h"
#include "../util/ReporterFilter.h"
#include "../util/ReporterFilterStore.h"
#include "reporting/FreeDVReporter.h"
#include "../controls/ReportMessageRenderer.h"

//-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=--=-=-=-=
// Class FreeDVReporterDialog
//-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=--=-=-=-=
class FreeDVReporterDialog : public wxFrame
{
    public:
        using FilterFrequency = ::FilterFrequency;

        FreeDVReporterDialog( wxWindow* parent,
                wxWindowID id = wxID_ANY, const wxString& title = _("FreeDV Reporter"), 
                const wxPoint& pos = wxDefaultPosition, 
                const wxSize& size = wxDefaultSize, 
                long style = wxCAPTION | wxCLOSE_BOX | wxSYSTEM_MENU | wxMINIMIZE_BOX | wxRESIZE_BORDER);
        ~FreeDVReporterDialog();
        
        void setReporter(std::shared_ptr<FreeDVReporter> const& reporter);
        void refreshQSYButtonState();
        void refreshLayout();

        // Stops the window from live-tracking/persisting its own position via
        // OnMove. Callers should invoke this after deliberately grabbing and
        // saving the final position but before Close()/Destroy() -- closing
        // can trigger one last stray wxEVT_MOVE (observed reporting a
        // position with the title bar's height already stripped off) that
        // would otherwise silently overwrite the correct saved position.
        void stopTrackingPosition();
        
        void setBandFilter(FilterFrequency freq);

        static FilterFrequency getFilterForFrequency_(uint64_t freq);

        bool isTextMessageFieldInFocus();
        void ShowMsgItemContextMenu(int itemIdx);
    
        void Unselect(wxDataViewItem& dvi) { m_listSpots->Unselect(dvi); }
        
        bool getSelectedCallsignInfo(wxString& callsign, wxString& gridSquare, uint64_t& freqHz)
        {
            auto selectedItem = m_listSpots->GetSelection();
            if (selectedItem.IsOk())
            {
                FreeDVReporterDataModel* model = (FreeDVReporterDataModel*)spotsDataModel_.get();
                return model->getSelectedCallsignInfo(selectedItem, callsign, gridSquare, freqHz);
            }
            return false;
        }
        
        bool getSelectedCallsignInfo(wxString& callsign)
        {
            auto selectedItem = m_listSpots->GetSelection();
            if (selectedItem.IsOk())
            {
                FreeDVReporterDataModel* model = (FreeDVReporterDataModel*)spotsDataModel_.get();
                return model->getSelectedCallsignInfo(selectedItem, callsign);
            }
            return false;
        }

        wxString getGridSquareForCallsign(wxString const& callsign)
        {
            FreeDVReporterDataModel* model = (FreeDVReporterDataModel*)spotsDataModel_.get();
            return model->getGridSquareForCallsign(callsign);
        }
        
        void closeTooltip()
        {
            if (tipWindow_ != nullptr)
            {
                tipWindow_->Close();
                tipWindow_ = nullptr;
            }

            // Closed here, not by a click (see OnListLeftDown()).
            tipClosedTime_ = 0;
        }
        
#if defined(WIN32)
        void autosizeColumns();
#endif // defined(WIN32)
            
    protected:

        // Handlers for events.
        void    OnOK(wxCommandEvent& event);
        void    OnSendQSY(wxCommandEvent& event);
        void    OnOpenWebsite(wxCommandEvent& event);
        void    OnClose(wxCloseEvent& event);
        void    OnSize(wxSizeEvent& event);
        void    OnMove(wxMoveEvent& event);
        void    OnShow(wxShowEvent& event);
        void    OnBandFilterChange(wxCommandEvent& event);
        void    OnStatusTextSend(wxCommandEvent& event);
        void    OnStatusTextSendAndSaveMessage(wxCommandEvent& event);
        void    OnStatusTextSaveMessage(wxCommandEvent& event);
        void    OnStatusTextSendContextMenu(wxContextMenuEvent& event);
        void    OnStatusTextClear(wxCommandEvent& event);
        void    OnStatusTextClearContextMenu(wxContextMenuEvent& event);
        void    OnStatusTextClearSelected(wxCommandEvent& event);
        void    OnStatusTextClearAll(wxCommandEvent& event);
        void    OnStatusTextChange(wxCommandEvent& event);
        void    OnStatusMessageContextMenuEdit(wxCommandEvent& event);
        void    OnStatusMessageContextMenuDelete(wxCommandEvent& event);
        void    OnStatusMessageContextMenuAdd(wxCommandEvent& event);
        wxListBox* getMsgPopup() const;
        void    syncRecentStatusTexts_();
        void    OnSystemColorChanged(wxSysColourChangedEvent& event);

        void OnItemSelectionChanged(wxDataViewEvent& event);
        void OnColumnClick(wxDataViewEvent& event);
        void OnItemDoubleClick(wxDataViewEvent& event);
        void OnItemRightClick(wxDataViewEvent& event);
        void OnColumnReordered(wxDataViewEvent& event);

        void OnTimer(wxTimerEvent& event);
        void DeselectItem();
        void DeselectItem(wxMouseEvent& event);
        void AdjustToolTip(wxMouseEvent& event);

        // Shows the tip window over a list cell (the full message, or what
        // getDialFrequencyTip() gives). False if it wasn't shown (this
        // window isn't active, or a tip's already up).
        bool showTipWindow_(wxString const& text, wxRect rect);

        // The tip window over a station's Frequency cell, if there's
        // anything to say. (Not a tooltip: on macOS a tooltip on the list
        // goes on a view hidden behind the rows, so never shows. But on
        // Linux it is: there the tip window has the mouse while it's up, so
        // the first click of a double-click would close it and the list
        // would never see the double-click, which QSYs.)
        void showFrequencyTip_(wxDataViewItem const& item, wxDataViewColumn* col);
#if defined(FREQUENCY_TIP_IS_TOOLTIP)
        // getDialFrequencyTip() as the list's tooltip, while the pointer's
        // over the station's Frequency cell (none, given no item).
        void setFrequencyTooltip_(wxDataViewItem const& item);
#endif // defined(FREQUENCY_TIP_IS_TOOLTIP)

        // No more frequency tip for that station, whose row is going.
        void forgetFrequencyTip_(wxDataViewItem const& item);

        // Whether the tip window's up over that station's Frequency cell
        // (any station's, given no item).
        bool isFrequencyTipShown_(wxDataViewItem const& item = wxDataViewItem());

        // Brings the frequency tip up to date if it's for the given
        // station, whose frequency or sideband has changed: the pointer may
        // not be moving.
        void refreshFrequencyTip_(wxDataViewItem const& item);

        // On macOS and Linux the tip window has the mouse while it's up, so
        // a click on the cell under it goes to the tip, which closes; and
        // wxWidgets passes it on to the list only as a wxEVT_LEFT_DOWN that
        // the native list never sees. So the list neither selects the row
        // nor takes the next click as the second of a double-click. These
        // do both: OnTipShow() notes when a tip closes, and OnListLeftDown()
        // takes a click just after as the one that closed it.
        void OnListLeftDown(wxMouseEvent& event);
        void OnTipShow(wxShowEvent& event);
        void OnTipMotion(wxMouseEvent& event);

        // Selects the row under the pointer once the click that closed a
        // tip has been dealt with.
        void selectRowUnderPointerLater_();
        bool isSecondFrequencyClick_(wxDataViewItem const& item);
        int doubleClickMs_();

        // What a double-click on a station does: QSY to it. (Once, should
        // the list see the double-click as well as isSecondFrequencyClick_().)
        void qsyToStation_(wxDataViewItem const& item);

        // The window the list's rows are drawn in, which gets their mouse
        // events.
        wxWindow* listRowsWindow_();
        void OnFilterTrackingEnable(wxCommandEvent& event);
        void OnCopyUserMessage(wxCommandEvent& event);
        void SkipMouseEvent(wxMouseEvent& event);
        void AdjustMsgColWidth(wxListEvent& event);
        void OnRightClickSpotsList(wxContextMenuEvent& event);

        void OnShowColumn(wxCommandEvent& event);
        void OnColumnHeaderRightClick(wxDataViewEvent& event);
        void OnFilterToggle(wxCommandEvent& event);
        void OnFilterContextMenu(wxContextMenuEvent& event);
        void OnQuickFilterToggle(wxCommandEvent& event);
        void OnNewFilter(wxCommandEvent& event);
        void OnSaveFilterAs(wxCommandEvent& event);
        void OnImportFilter(wxCommandEvent& event);
        void OnShowExampleFilters(wxCommandEvent& event);
        void OnRestoreExampleFilters(wxCommandEvent& event);
        
        void OnQRZLookup(wxCommandEvent& event);
        void OnHamQTHLookup(wxCommandEvent& event);
        void OnHamCallLookup(wxCommandEvent& event);
        
        void OnLeftClickTooltip(wxMouseEvent& event);
        void OnMouseWheelTooltip(wxMouseEvent& event);
        void OnSetFocus(wxFocusEvent& event);
                
        // Main list box that shows spots
        wxDataViewCtrl*   m_listSpots;
        wxObjectDataPtr<wxDataViewModel> spotsDataModel_;
        wxMenu* spotsPopupMenu_;
        wxMenu* callsignPopupMenu_;
        wxString tempUserMessage_; // to store the currently hovering message prior to going on the clipboard
        wxString tempCallsign_; // to store the currently hovering callsign prior to lookup
        // QSY text
        wxTextCtrl* m_qsyText;
        
        // Band filter

        // Turns the chosen Saved Filter off and on, and shows whether
        // there's a Quick Filter.
        wxToggleButton* m_filterToggle = nullptr;
        wxToggleButton* m_quickFilterToggle = nullptr; // a funnel
        bool quickFilterIconAmber_ = false; // its funnel's colour, as last set
        bool filterIconBlue_ = false; // whether SF's funnel is filled, as last set
        wxComboBox* m_bandFilter;
        wxCheckBox* m_trackFrequency;
        wxRadioButton* m_trackFreqBand;
        wxRadioButton* m_trackExactFreq;

        // Status message
        wxComboCtrl* m_statusMessage;
        wxButton* m_buttonSend;
        wxButton* m_buttonClear;
        wxMenu* setPopupMenu_;
        wxMenuItem* setSaveMenuItem_;
        wxMenuItem* saveMenuItem_;
        wxMenu* clearPopupMenu_;
        wxMenu* msgItemPopupMenu_;
        wxMenuItem* addMsgMenuItem_;
        int contextMenuSelectedIndex_;
        
        // Step 4: test/save/cancel setup
        wxButton* m_buttonOK;
        wxButton* m_buttonSendQSY;
        wxButton* m_buttonDisplayWebpage;
        
        // Timer to unhighlight RX rows after 10s (like with web-based Reporter)
        wxTimer* m_resortTimer;
        wxTimer* m_highlightClearTimer;
        wxTimer* m_deleteTimer;
        // The station whose Frequency cell the tip window's over, if it is
        // (only compared with, as its row may have gone), and where.
        wxDataViewItem freqTipItem_;
        wxDataViewColumn* freqTipColumn_ = nullptr;
        wxString freqTipText_;
        wxRect freqTipRect_; // in screen coordinates

        // A first click on a frequency tip, waiting for a second; and the
        // last QSY from a double-click.
        wxDataViewItem freqClickItem_;
        wxLongLong freqClickTime_ = 0;
        wxDataViewItem qsyItem_;
        wxLongLong qsyTime_ = 0;

        // When a tip window last closed: a click on the list just after is
        // the one that closed it (see OnListLeftDown()).
        wxLongLong tipClosedTime_ = 0;

        // The system's timestamp of the last click the tip itself took, to
        // tell that click from another should it reach the list as well.
        long tipClickTimestamp_ = 0;

        // The cell the tip window's over, in screen coordinates, and which
        // tip that is (counting them).
        wxRect tipBounds_;
        int tipGeneration_ = 0;
        static constexpr int TIP_CLOSING_CLICK_MS = 250;

#if wxCHECK_VERSION(3,3,2)
        wxTipWindow::Ref tipWindow_;
#else
        wxTipWindow* tipWindow_;
#endif // wxCHECK_VERSION(3,3,2)
        
        // Menu bar and menu options
        wxMenuBar* menuBar_;
        wxMenu* showMenu_;
        std::map<int, int> columnFilterIcon_; // model column -> which funnel its heading shows
        wxMenuItem* newFilterMenuItem_ = nullptr;
        wxMenuItem* saveFilterMenuItem_ = nullptr;
        wxMenuItem* importFilterMenuItem_ = nullptr;
        wxMenuItem* restoreExamplesMenuItem_ = nullptr;
        wxMenuItem* editFilterMenuItem_ = nullptr;
        wxMenuItem* deleteFilterMenuItem_ = nullptr;
        wxMenuItem* exportFilterMenuItem_ = nullptr;
        wxMenu* manageFiltersMenu_ = nullptr;
        wxMenu* editFilterMenu_ = nullptr;
        wxMenu* deleteFilterMenu_ = nullptr;
        wxMenu* exportFilterMenu_ = nullptr;
        std::map<int, wxString> filterSubmenuNames_; // item ID -> the Saved Filter it's for
        int exportSeveralId_ = wxID_NONE; // Export > Several...
        wxMenuItem* showExamplesMenuItem_ = nullptr;
        
     private:
        const wxString UNKNOWN_STR;
        const wxString MS_REMOVAL_RGX;
        const wxString TIMEZONE_RGX;
        const wxString TZ_OFFSET_STR;
        const wxString EMPTY_STR;
        const wxString TIME_FORMAT_STR;

         class FreeDVReporterDataModel : public wxDataViewModel
         {
         public:
             FreeDVReporterDataModel(FreeDVReporterDialog* parent);
             virtual ~FreeDVReporterDataModel();

             void setReporter(std::shared_ptr<FreeDVReporter> const& reporter);
             void setBandFilter(FilterFrequency freq);
             void refreshAllRows();
             void requestQSY(wxDataViewItem selectedItem, uint64_t frequency, wxString const& customText);
             void updateHighlights();
             void triggerResort();
             void requestColumnAutosize() { columnsNeedAutosize_ = true; }
             void deallocateRemovedItems();
             void updateMessage(wxString const& statusMsg)
             {
                 if (reporter_)
                 {
                     reporter_->updateMessage((const char*)statusMsg.utf8_str());
                 }
             }

             IReporter::Sideband getSideband(wxDataViewItem item)
             {
                return item.IsOk() ? ((ReporterData*)item.GetID())->sideband : IReporter::Sideband::UNKNOWN;
             }

             uint64_t getFrequency(wxDataViewItem item)
             {
                if (item.IsOk())
                {
                    auto data = (ReporterData*)item.GetID();
                    return data->frequency;
                }

                return 0;
             }

             FilterFrequency getCurrentBandFilter() const { return currentBandFilter_; }
             wxString getCallsign(wxDataViewItem& item)
             {
                 if (item.IsOk())
                 {
                     auto data = (ReporterData*)item.GetID();
                     return data->callsign;
                 }
                 return "";
             }
             
             wxString getRxCallsign(wxDataViewItem& item)
             {
                 if (item.IsOk())
                 {
                     auto data = (ReporterData*)item.GetID();
                     return data->lastRxCallsign;
                 }
                 return "";
             }
             
             // What's shown over a station's Frequency cell: with centre
             // frequencies, its dial frequency and the sideband it reports,
             // e.g. "14.2360MHz USB dial"; with dial frequencies, just the
             // sideband ("USB"), or nothing if it doesn't report one.
             wxString getDialFrequencyTip(wxDataViewItem& item);

             wxString getUserMessage(wxDataViewItem& item)
             {
                 if (item.IsOk())
                 {
                     auto data = (ReporterData*)item.GetID();
                     return data->userMessage;
                 }
                 return "";
             }
             
             wxString getGridSquareForCallsign(wxString const& callsign)
             {
                 for (auto& kvp : allReporterData_)
                 {
                     auto reportData = kvp.second;
                     if (reportData->callsign == callsign)
                     {
                         return reportData->gridSquare;
                     }
                 }
                 
                 return "";
             }
             
             bool isValidForReporting()
             {
                 return reporter_ && reporter_->isValidForReporting();
             }
             
             bool getSelectedCallsignInfo(wxDataViewItem& item, wxString& callsign, wxString& gridSquare, uint64_t& freqHz)
             {
                 if (item.IsOk())
                 {
                     auto data = (ReporterData*)item.GetID();
                     callsign = data->callsign;
                     gridSquare = data->gridSquare;
                     freqHz = data->frequency;
                     return true;
                 }
                 return false;
             }

             // The conditions a station has to meet to be listed, on top of
             // the band filter: the Saved Filter's (none if it's off) and
             // the Quick Filter's.
             void setSavedFilterConditions(ReporterFilter::Conditions const& conditions);
             void setQuickFilterConditions(ReporterFilter::Conditions const& conditions);
             ReporterFilter::Conditions const& getQuickFilterConditions() const { return quickFilterConditions_; }
             // Off keeps its conditions, so that it can be turned back on.
             void setQuickFilterOn(bool on);
             bool isQuickFilterOn() const { return quickFilterOn_; }

             // How many stations the given conditions would leave listed, of
             // how many there are, with the band filter as it is.
             std::pair<int, int> countShownWith(ReporterFilter::Conditions const& conditions);

             // The different values a column has, for choosing from.
             std::vector<wxString> currentValues(ReporterFilter::Field field);
             
             bool getSelectedCallsignInfo(wxDataViewItem& item, wxString& callsign)
             {
                 if (item.IsOk())
                 {
                     auto data = (ReporterData*)item.GetID();
                     callsign = data->callsign;
                     return true;
                 }
                 return false;
             }
             
             // Required overrides to implement functionality
             virtual bool HasDefaultCompare() const override;
             virtual int Compare (const wxDataViewItem &item1, const wxDataViewItem &item2, unsigned int column, bool ascending) const override;
             virtual bool GetAttr (const wxDataViewItem &item, unsigned int col, wxDataViewItemAttr &attr) const override;
             virtual unsigned int GetChildren (const wxDataViewItem &item, wxDataViewItemArray &children) const override;
             virtual wxDataViewItem GetParent (const wxDataViewItem &item) const override;
             virtual void GetValue (wxVariant &variant, const wxDataViewItem &item, unsigned int col) const override;
             virtual bool IsContainer (const wxDataViewItem &item) const override;
             virtual bool SetValue (const wxVariant &variant, const wxDataViewItem &item, unsigned int col) override;

#if !wxCHECK_VERSION(3,2,0)
             virtual unsigned int GetColumnCount () const override;
             virtual wxString GetColumnType (unsigned int col) const override;
#endif // !wxCHECK_VERSION(3,2,0)

             bool sortOnNextTimerInterval;

         private:
             struct ReporterData
             {
                std::string sid;
                wxString callsign;
                wxString gridSquare;
                double distanceVal;
                wxString distance;
                double headingVal;
                wxString heading;
                wxString version;
                uint64_t frequency = 0;
                IReporter::Sideband sideband = IReporter::Sideband::UNKNOWN;
                wxString freqString;
                wxString status;
                wxString txMode;
                bool transmitting;
                wxString lastTx;
                wxDateTime lastTxDate;
                wxDateTime lastRxDate;
                wxString lastRxCallsign;
                wxString lastRxMode;
                wxString snr;
                int snrVal;
                wxString lastUpdate;
                wxDateTime lastUpdateDate;
                wxString userMessage;
                wxDateTime lastUpdateUserMessage;
                wxDateTime connectTime;

                // Controls whether this row has been filtered
                bool isVisible;
                
                // Controls whether this row is pending deletion
                bool isPendingDelete;
                wxDateTime deleteTime;

                // Controls whether this row is pending update
                bool isPendingUpdate;

                // Controls the current highlight color
                wxColour foregroundColor;
                wxColour backgroundColor;

                // Each column's text and its measured width (macOS and Windows; -1 if
                // not measured yet), as of the last check. cellTextsStale asks for the
                // text to be checked again, and only cells whose text has changed are
                // measured again.
                std::vector<wxString> cellTexts;
                std::vector<int> cellTextWidths;
                bool cellTextsStale = true;

                ReporterData()
                    : lastTxDate(wxInvalidDateTime)
                    , lastRxDate(wxInvalidDateTime)
                    , lastUpdateDate(wxInvalidDateTime)
                    , lastUpdateUserMessage(wxInvalidDateTime)
                    , connectTime(wxInvalidDateTime)
                    , deleteTime(wxInvalidDateTime)
                { /* empty */ }
            };

            struct CallbackHandler
            {
                std::string sid;
                std::string lastUpdate;
                std::string callsign;
                std::string gridSquare;
                std::string version;
                bool rxOnly;
                uint64_t frequencyHz;
                IReporter::Sideband sideband;
                std::string txMode;
                std::string containingMode;
                bool transmitting;
                std::string lastTxDate;
                std::string receivedCallsign;
                float snr;
                std::string rxMode;
                std::string message;
                std::string connectTime;
                std::function<void(CallbackHandler&)> fn;
            };

            std::shared_ptr<FreeDVReporter> reporter_;
            std::map<std::string, ReporterData*> allReporterData_;
            std::deque<CallbackHandler> fnQueue_;
            std::mutex fnQueueMtx_;
            std::recursive_mutex dataMtx_;
            bool isConnected_;
            FreeDVReporterDialog* parent_;

            FilterFrequency currentBandFilter_;
            bool filterSelfMessageUpdates_;
            uint64_t filteredFrequency_;

            ReporterFilter::Conditions savedFilterConditions_;
            ReporterFilter::Conditions quickFilterConditions_;
            bool quickFilterOn_ = true;

            bool isFiltered_(ReporterData* data);
            bool isHiddenByBand_(ReporterData* data);
            ReporterFilter::Row filterRow_(ReporterData* data) const;
            wxString getColumnDisplayValue_(ReporterData* data, int col) const;

            void clearAllEntries_();

            void onReporterConnect_();
            void onReporterDisconnect_();
            void onUserConnectFn_(std::string sid, std::string lastUpdate, std::string callsign, std::string gridSquare, std::string version, bool rxOnly, std::string connectTime);
            void onUserDisconnectFn_(std::string sid, std::string const& lastUpdate, std::string const& callsign, std::string const& gridSquare, std::string const& version, bool rxOnly, std::string const& connectTime);
            void onFrequencyChangeFn_(std::string sid, std::string lastUpdate, std::string const& callsign, std::string const& gridSquare, uint64_t frequencyHz);
            void onSidebandChangeFn_(std::string sid, IReporter::Sideband sideband);
            void onTransmitUpdateFn_(std::string sid, std::string lastUpdate, std::string const& callsign, std::string const& gridSquare, std::string txMode, bool transmitting, std::string lastTxDate, std::string containingMode);
            void onReceiveUpdateFn_(std::string sid, std::string lastUpdate, std::string const& callsign, std::string const& gridSquare, std::string receivedCallsign, float snr, std::string rxMode);
            void onMessageUpdateFn_(std::string sid, std::string lastUpdate, std::string message);

            void onConnectionSuccessfulFn_();
            void onAboutToShowSelfFn_();
            
            void onRecvEndFn_();

            void execQueuedAction_();

            wxString makeValidTime_(std::string const& timeStr, wxDateTime& timeObj);

            void setColumnAutosize_(bool autosize);

            // Refitting columns to their contents measures every row, so on macOS and
            // Windows it's only done when the widest text in some column changes
            // (see maxTextWidths_). columnsNeedAutosize_ forces a refit regardless, e.g.
            // after header or unit changes; columnsNeedWidthCheck_ asks for a check after
            // rows are added/removed outside of updateHighlights().
#if defined(__APPLE__)
            bool columnsAutosized_;
#endif // defined(__APPLE__)
            bool columnsNeedAutosize_;
            bool columnsNeedWidthCheck_;

            // Widest text in each column at the last check. Most updates (e.g. a new
            // "last update" time) leave these unchanged and so need no refit.
            std::vector<int> maxTextWidths_;
            std::vector<bool> maxTextWidthChanged_; // per column, from the last check
            bool maxTextWidthsChanged_();
#if defined(__APPLE__)
            void refitChangedColumns_();
#endif // defined(__APPLE__)

            // Compiled once rather than for every timestamp; see makeValidTime_().
            wxRegEx millisecondsRgx_;
            wxRegEx timezoneRgx_;

            // Formats an SNR like wxNumberFormatter::ToString(snr, 1), without looking up
            // the locale's decimal separator every time.
            wxString formatSnr_(float snr) const;
            wxChar decimalSeparator_;
            
        };

        // Linux workaround to avoid inadvertent selections: set once the
        // pointer has been over a row.
        bool isSelectionPossible_ = false;

        void createColumn_(int col, bool visible);
        wxDataViewColumn* getColumnForModelColId_(unsigned int col);

        wxColour msgRowBackgroundColor;
        wxColour msgRowForegroundColor;
        wxColour txRowBackgroundColor;
        wxColour txRowForegroundColor;
        wxColour rxRowBackgroundColor;
        wxColour rxRowForegroundColor;

        void updateColumnFilterIndicators_();

        // One condition in words, as the window shows it, e.g. "less than 1000km".
        static wxString describeCondition_(ReporterFilter::Condition const& condition);

        // A Saved Filter that's chosen, and the fields whose conditions it
        // isn't using: where it conflicted with another chosen one, and that
        // one's were picked instead.
        struct ChosenFilter
        {
            wxString name;
            std::vector<ReporterFilter::Field> dropped;

            bool operator==(ChosenFilter const& other) const
            {
                return name == other.name && dropped == other.dropped;
            }
        };
        using ChosenFilters = std::vector<ChosenFilter>;

        // The Saved Filters, those chosen (none, one or several, in the order
        // they were chosen), and whether they're on. A station is listed only
        // if it matches all of them.
        std::unique_ptr<ReporterFilterStore> filterStore_;
        ChosenFilters chosenFilters_;
        bool chosenFilterOn_ = false;

        // Reads the Saved Filters, adding the examples the first time.
        void loadFilters_();

        // Chooses one Saved Filter (none if it's empty or isn't there) in
        // place of any chosen, turns it on or off, and updates everything
        // that shows it.
        void useFilter_(wxString const& name, bool on);

        // The same for several, and for those already chosen, after their
        // files may have changed.
        void useFilters_(ChosenFilters const& filters, bool on, bool store = true);
        void refreshChosenFilters_() { useFilters_(ChosenFilters(chosenFilters_), chosenFilterOn_); }

        // Leaves out those that aren't there now, and puts right conflicts
        // between those that are: as when one's file has been changed.
        // Conditions that were left out for a conflict that's gone (the
        // other filter's no longer chosen, say) are used again.
        ChosenFilters checkChosenFilters_(ChosenFilters filters);

        // A chosen filter's conditions, less those it isn't using, and all
        // of theirs together, whether they're on or not.
        ReporterFilter::Conditions conditionsOf_(ChosenFilter const& chosen);
        ReporterFilter::Conditions conditionsOf_(ChosenFilters const& filters);

        // Which chosen filter that is, if it's one (ignoring case).
        ChosenFilters::iterator findChosen_(wxString const& name);

        // The names of those chosen, e.g. "Near" + "NoRX", for messages.
        wxString chosenNames_();

        // Adds a Saved Filter to those chosen, from its menu, asking which to
        // use where it conflicts with them, and turns them on.
        void addFilter_(wxString const& name);

        // Puts a Saved Filter among others (at the given place, else last),
        // asking which to use where it conflicts with them. False if it was
        // cancelled.
        bool stackFilter_(wxString const& name, ChosenFilters others, ChosenFilters& result, wxWindow* parent,
                          size_t at = SIZE_MAX);
        void turnOnFilters_(ChosenFilters const& filters);
        void setQuickFilter_(ReporterFilter::Conditions const& conditions);
        void setQuickFilterOn_(bool on);

        // The Quick Filter as it was left the last time, and keeping it for
        // the next.
        void loadQuickFilter_();
        void storeQuickFilter_();

        // Turns a Saved Filter on from the Filter button or its menu,
        // clearing a Quick Filter that conflicts with it.
        void turnOnFilter_(wxString const& name);

        // The conditions of the Saved Filters that are on, if they are.
        ReporterFilter::Conditions activeSavedFilterConditions_();

        // Whether conditions conflict with the Quick Filter in use.
        bool conflictsWithQuickFilter_(ReporterFilter::Conditions const& conditions);
        // Import and Export's starting folder: the last one used, else Documents.
        wxString filterShareFolder_();
        void rememberFilterShareFolder_(wxString const& path);

        // After the Saved Filters, or which is chosen, have changed.
        void updateFilterMenus_();

        // Manage Filters' Edit, Delete and Export submenus: every Saved
        // Filter, those chosen first.
        void fillFilterSubmenus_();

        // Reads the Saved Filters' folder again, for files added, changed or
        // removed outside FreeDV.
        void reloadFilters_();

        void editSavedFilter_(wxString const& name);
        void deleteSavedFilter_(wxString const& name);
        void exportSavedFilter_(wxString const& name);

        // Exports those picked from a list, each to its own file in a folder.
        void exportSeveralFilters_();

        // Imports a filter file, asking about its name if it's taken (with
        // several, it can be skipped). Returns the name it's saved under, or
        // empty if it isn't: problem says why, unless it was skipped.
        // cancelled is set if importing is to stop.
        wxString importFilterFile_(wxString const& path, bool several, wxString& problem, bool& cancelled);
        void updateFilterToggle_();

        // The Filter button's menu: the Saved Filters to choose from.
        void showFilterMenu_();

        // Edits a Saved Filter, or makes a new one if it has no name. If a new
        // one's made from the Quick Filter, fromQuickFilter is what that was:
        // it's cleared once the new one's saved, unless it's been changed.
        // fromListed: it's what the list was filtered by, so it takes over
        // from that once it's saved (unless the Quick Filter's changed).
        // An existing one's edits are saved in place: if it was chosen, it
        // stays among those chosen.
        void editFilter_(ReporterFilter::NamedSet const& filter,
                         ReporterFilter::Conditions const& fromQuickFilter = {}, bool fromListed = false);

        // Whether what the list is filtered by can be saved as a new filter.
        bool canSaveFilter_();

        // The Saved Filter editor, while it's open (only one at a time).
        ReporterFilterEditor* filterEditor_ = nullptr;
        void closeFilterEditor_();

        // Adds a condition to the Quick Filter, asking for its value if it
        // needs one, and removes one. What a removed one's value was is
        // offered if it's added again. If replacing is one of its conditions,
        // that one's value is asked for, to change it (or remove it).
        void addQuickCondition_(ReporterFilter::Field field, ReporterFilter::Op op, int replacing = -1);
        void removeQuickCondition_(int index);
        std::map<std::pair<ReporterFilter::Field, ReporterFilter::Op>, wxString> removedQuickValues_;
};

#endif // __FREEDV_REPORTER_DIALOG__
