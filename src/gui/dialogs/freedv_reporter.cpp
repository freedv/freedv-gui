//==========================================================================
// Name:            freedv_reporter.cpp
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

#include <sstream>
#include <string>
#include <set>
#include <memory>
#include <algorithm>
#include <functional>
#include <utility>
#include <math.h>
#include <wx/datetime.h>
#include <wx/clipbrd.h>
#include <wx/wrapsizer.h>
#include <wx/menuitem.h>
#include <wx/filedlg.h>
#include <wx/stdpaths.h>
#include <wx/tokenzr.h>
#include <wx/filename.h>
#include <wx/textdlg.h>
#include <wx/dirdlg.h>
#include <wx/dir.h>
#include "../controls/MsgListPopup.h"
#include "../util/ActionQueue.h"
#include "../util/FrequencyOps.h"
#include "../util/AppIcon.h"
#include "../util/ColumnHeaderTooltip.h"
#include "../util/ColumnHeaderIcon.h"
#include "../util/GridSquare.h"
#include "../util/PathDialogWrapper.h"
#include "../util/WindowPlacement.h"
#include "../util/WindowPositionRestore.h"

#if wxCHECK_VERSION(3,2,0)
#include <wx/uilocale.h>
#endif // wxCHECK_VERSION(3,2,0)

#include <wx/settings.h>
#include <wx/time.h>

#if defined(WIN32)
#include <wx/headerctrl.h>
#include <wx/graphics.h>
#endif // defined(WIN32)

#include "freedv_reporter.h"
#include "dlg_reporter_filters.h"
#include "freedv_interface.h"

extern FreeDVInterface freedvInterface;
extern wxConfigBase* pConfig;
extern std::atomic<int> g_analog;

#define CALLSIGN_COL (0)
#define GRID_SQUARE_COL (1)
#define DISTANCE_COL (2)
#define HEADING_COL (3)
#define VERSION_COL (4)
#define FREQUENCY_COL (5)
#define TX_MODE_COL (6)
#define STATUS_COL (7)
#define USER_MESSAGE_COL (8)
#define LAST_TX_DATE_COL (9)
#define LAST_RX_CALLSIGN_COL (10)
#define SNR_COL (11)
#define LAST_UPDATE_DATE_COL (12)
#define RIGHTMOST_COL (LAST_UPDATE_DATE_COL + 1)

#define UNKNOWN_SNR_VAL (-99)

#define NUM_COLS (LAST_UPDATE_DATE_COL + 1)

// ReporterFilter's first fields are the columns, in the same order.
static_assert(NUM_COLS == ReporterFilter::NUM_COLUMNS, "ReporterFilter::Field must match the columns");
static_assert((int)ReporterFilter::Field::CALLSIGN == CALLSIGN_COL, "ReporterFilter::Field must match the columns");
static_assert((int)ReporterFilter::Field::GRID_SQUARE == GRID_SQUARE_COL, "ReporterFilter::Field must match the columns");
static_assert((int)ReporterFilter::Field::DISTANCE == DISTANCE_COL, "ReporterFilter::Field must match the columns");
static_assert((int)ReporterFilter::Field::HEADING == HEADING_COL, "ReporterFilter::Field must match the columns");
static_assert((int)ReporterFilter::Field::VERSION == VERSION_COL, "ReporterFilter::Field must match the columns");
static_assert((int)ReporterFilter::Field::FREQUENCY == FREQUENCY_COL, "ReporterFilter::Field must match the columns");
static_assert((int)ReporterFilter::Field::TX_MODE == TX_MODE_COL, "ReporterFilter::Field must match the columns");
static_assert((int)ReporterFilter::Field::STATUS == STATUS_COL, "ReporterFilter::Field must match the columns");
static_assert((int)ReporterFilter::Field::MESSAGE == USER_MESSAGE_COL, "ReporterFilter::Field must match the columns");
static_assert((int)ReporterFilter::Field::LAST_TX == LAST_TX_DATE_COL, "ReporterFilter::Field must match the columns");
static_assert((int)ReporterFilter::Field::LAST_RX_CALLSIGN == LAST_RX_CALLSIGN_COL, "ReporterFilter::Field must match the columns");
static_assert((int)ReporterFilter::Field::SNR == SNR_COL, "ReporterFilter::Field must match the columns");
static_assert((int)ReporterFilter::Field::LAST_UPDATE == LAST_UPDATE_DATE_COL, "ReporterFilter::Field must match the columns");
#define RX_ONLY_STATUS "RX Only"
#define RX_COLORING_LONG_TIMEOUT_SEC (20)
#define RX_COLORING_SHORT_TIMEOUT_SEC (5)
#define MSG_COLORING_TIMEOUT_SEC (5)
#define STATUS_MESSAGE_MRU_MAX_SIZE (15)
#define MESSAGE_COLUMN_ID (6)

using namespace std::placeholders;

// Whether the list is sorted by the given model column.
static bool isSortingColumn_(const wxDataViewColumn* sortingColumn, unsigned int modelCol)
{
    return sortingColumn != nullptr && sortingColumn->GetModelColumn() == modelCol;
}

// Whether the Frequency column shows centre frequencies (Settings, Rig
// Control, "Show frequencies as: Center") rather than dial frequencies.
// (Not in analog mode, as everywhere else: the radio's SSB dial is shown.)
static bool showingCentreFrequency_()
{
    return wxGetApp().showingCentreFrequency();
}

// A station's dial frequency as the Frequency column shows it: the dial, or
// with Center chosen, the RADE V2 centre (V2 is USB only, so always above the
// dial).
static uint64_t displayedFrequencyHz_(uint64_t dialHz)
{
    if (dialHz != 0 && showingCentreFrequency_())
    {
        return dialHz + MainApp::RADE_V2_CENTRE_OFFSET_HZ;
    }
    return dialHz;
}

// The Frequency column's title: its units, marked "Ctr" for centre
// frequencies.
static wxString frequencyColumnTitle_()
{
    bool asKhz = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz;
    if (showingCentreFrequency_())
    {
        // TRANSLATORS: Abbreviation of "Center" (centre frequency).
        return asKhz ? _("Ctr kHz") : _("Ctr MHz");
    }
    return asKhz ? wxT("kHz") : wxT("MHz");
}

// A station's frequency as the Frequency column shows it, in the units chosen
// in Settings. The sideband it reports isn't shown here but in the cell's
// tooltip (see getDialFrequencyTip()), so that USB, the sideband RADE uses,
// isn't presented as one choice of two. (The column's sorted and filtered by
// the frequency itself, not this.)
static wxString frequencyDisplayString_(uint64_t dialHz)
{
    uint64_t frequencyHz = displayedFrequencyHz_(dialHz);
    wxString frequencyString;
    if (wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz)
    {
        frequencyString = wxNumberFormatter::ToString(frequencyHz / 1000.0, 1);
    }
    else
    {
        frequencyString = wxNumberFormatter::ToString(frequencyHz / 1000.0 / 1000.0, 4);
    }
    return frequencyString;
}

void FreeDVReporterDialog::createColumn_(int col, bool visible)
{
    wxDataViewColumn* colObj = nullptr;
    int minWidth = 0;
    int alignment = wxALIGN_LEFT | wxALIGN_CENTRE_VERTICAL;
    wxString colName = "";
    bool ellipsize = false;

    switch (col)
    {
        case CALLSIGN_COL:
            colName = _("Callsign");
            minWidth = 70;
            break;
        case GRID_SQUARE_COL:
            colName = _("Locator");
            minWidth = 65;
            break;
        case DISTANCE_COL:
            colName = _("km");
            minWidth = 60;
            alignment = wxALIGN_RIGHT | wxALIGN_CENTRE_VERTICAL;
            break;
        case HEADING_COL:
            // TRANSLATORS: Abbreviation of "Heading".
            colName = _("Hdg");
            minWidth = 60;
            alignment = wxALIGN_RIGHT | wxALIGN_CENTRE_VERTICAL;
            break;
        case VERSION_COL:
            colName = _("Version");
            minWidth = 70;
            break;
        case FREQUENCY_COL:
            colName = frequencyColumnTitle_();
            minWidth = 60;
            alignment = wxALIGN_RIGHT | wxALIGN_CENTRE_VERTICAL;
            break;
        case TX_MODE_COL:
            colName = _("Mode");
            minWidth = 65;
            break;
        case STATUS_COL:
            colName = _("Status");
            minWidth = 60;
            break;
        case USER_MESSAGE_COL:
            // Note: there's Windows specific logic here, so we create the column
            // here rather than farther down.
#if defined(WIN32)
            // Use ReportMessageRenderer only on Windows so that we can render emojis in color.
            colObj = new wxDataViewColumn(_("Msg"), new ReportMessageRenderer(), col, wxCOL_WIDTH_DEFAULT, wxALIGN_CENTER, wxDATAVIEW_COL_RESIZABLE | wxDATAVIEW_COL_SORTABLE | wxDATAVIEW_COL_REORDERABLE);
            m_listSpots->AppendColumn(colObj);
#else
            colObj = m_listSpots->AppendTextColumn(_("Msg"), col, wxDATAVIEW_CELL_INERT, wxCOL_WIDTH_DEFAULT, wxALIGN_CENTER, wxDATAVIEW_COL_RESIZABLE | wxDATAVIEW_COL_SORTABLE | wxDATAVIEW_COL_REORDERABLE);
#endif // defined(WIN32)
            colObj->SetWidth(wxGetApp().appConfiguration.reportingUserMsgColWidth);
            minWidth = 130;
            ellipsize = true;
            break;
        case LAST_TX_DATE_COL:
            colName = _("Last TX");
            // Same minWidth as Last Update -- both show the same date/time
            // format, but Last TX is frequently still empty for every row
            // when the dialog first opens (many spotted stations haven't
            // transmitted yet this session), so autosizing against its own
            // content alone leaves it too narrow until real data arrives.
            minWidth = 100;
            break;
        case LAST_RX_CALLSIGN_COL:
            colName = _("RX Call");
            minWidth = 65;
            break;
        case SNR_COL:
            colName = _("SNR");
            minWidth = 60;
            alignment = wxALIGN_RIGHT | wxALIGN_CENTRE_VERTICAL;
            break;
        case LAST_UPDATE_DATE_COL:
            colName = _("Last Update");
            minWidth = 100;
            break;
        default:
            return;
    }

    if (colObj == nullptr)
    {
        colObj = m_listSpots->AppendTextColumn(colName, col, wxDATAVIEW_CELL_INERT, wxCOL_WIDTH_AUTOSIZE, wxALIGN_CENTER, wxDATAVIEW_COL_RESIZABLE | wxDATAVIEW_COL_SORTABLE | wxDATAVIEW_COL_REORDERABLE);
    }
    auto renderer = colObj->GetRenderer();
    renderer->SetAlignment(alignment);
    if (col == SNR_COL)
        colObj->SetAlignment(wxALIGN_RIGHT);
    if (ellipsize)
    {
        renderer->EnableEllipsize(wxELLIPSIZE_END);
    }
    else
    {
        renderer->DisableEllipsize();
    }
    colObj->SetMinWidth(minWidth);
    if (col == wxGetApp().appConfiguration.reporterWindowCurrentSort)
    {
        colObj->SetSortOrder(wxGetApp().appConfiguration.reporterWindowCurrentSortDirection);
    }

    if (!visible)
    {
        colObj->SetHidden(true);
    }
}

namespace
{
// A funnel for the headings of the columns that are filtered, and for the
// SF and QF buttons. In a heading, blue is for the Saved Filter that's on,
// and amber (grey while it's off) for the Quick Filter; a column in both is
// split, blue on the left. On the buttons, a filled funnel (blue for SF,
// amber for QF) says there's a filter to turn on; a blue outline on SF's
// says none is chosen.
enum class FunnelFill { NONE, AMBER, GREY, BLUE };
wxBitmapBundle filterIcon(FunnelFill fill, bool savedFilter = false); // (below)
}

FreeDVReporterDialog::FreeDVReporterDialog(wxWindow* parent, wxWindowID id, const wxString& title, const wxPoint& pos, const wxSize& size, long style) 
    : wxFrame(parent, id, title, pos, size, style)
#if !wxCHECK_VERSION(3,3,2)
    , tipWindow_(nullptr)
#endif // !wxCHECK_VERSION(3,3,2)
    , UNKNOWN_STR("")
    , MS_REMOVAL_RGX("\\.[^+-]+")
    , TIMEZONE_RGX("([+-])([0-9]+):([0-9]+)$")
    , TZ_OFFSET_STR("-")
    , EMPTY_STR("")
    , TIME_FORMAT_STR("%x %X")
{
    WXWIDGETS_SET_LAYOUT_DIRECTION;
    
    if (wxGetApp().customConfigFileName != "")
    {
        SetTitle(wxString::Format("%s (%s)", _("FreeDV Reporter"), wxGetApp().customConfigFileName));
    }

    // Create top-level of control hierarchy.
    wxFlexGridSizer* sectionSizer = new wxFlexGridSizer(2, 1, 0, 0);
    sectionSizer->AddGrowableRow(0);
    sectionSizer->AddGrowableCol(0);
        
    // Main list box
    // =============================
    m_listSpots = new wxDataViewCtrl(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxDV_SINGLE);

    // Associate data model.
    spotsDataModel_ = new FreeDVReporterDataModel(this);
    loadFilters_();
    loadQuickFilter_();
    m_listSpots->AssociateModel(spotsDataModel_.get());

    {
        // Validate and repair the persisted column ordering unconditionally
        // (not just when its length looks wrong) -- checking size() alone
        // isn't reliable, since a config value saved by a build with a
        // different NUM_COLS (e.g. master vs. v3.0-dev, which has one fewer
        // column) can happen to still have the right *length* for this
        // build's NUM_COLS while containing an out-of-range entry from the
        // old scheme and missing a valid index that entry crowded out --
        // size() == NUM_COLS looks fine, but the content is still wrong, so
        // that column can never be created and any lookup for it later
        // asserts/crashes.
        // The stored vector is shared with other threads: fix it up in one
        // locked step.
        wxGetApp().appConfiguration.reportingConfiguration.freedvReporterColumnOrder.update([&](std::vector<int>& order) {
            std::set<int> presentIndices;
            auto iter = order.begin();
            while (iter != order.end())
            {
                // Strip anything out of range for this build's NUM_COLS, and any
                // duplicate of an index already kept.
                if (*iter >= RIGHTMOST_COL || !presentIndices.insert(*iter).second)
                {
                    iter = order.erase(iter);
                }
                else
                {
                    iter++;
                }
            }

            if ((int)order.size() != NUM_COLS)
            {
                log_info("Generating missing column ordering");
                for (auto index = 0; index < NUM_COLS; index++)
                {
                    if (presentIndices.find(index) == presentIndices.end())
                    {
                        order.push_back(index);
                    }
                }
            }
        });
    }

    // Pad the stored visibility with defaults, keeping a copy for creating
    // the columns and the Show menu below.
    std::vector<bool> visibility;
    wxGetApp().appConfiguration.reportingConfiguration.freedvReporterColumnVisibility.update([&](std::vector<bool>& stored) {
        while ((int)stored.size() < NUM_COLS)
        {
            // Generate default column visibility
            stored.push_back(true);
        }
        visibility = stored;
    });

    // Windows seems to have the model column ID equal to the actual column ID regardless of the 
    // actual ordering, so we just use wxHeaderCtrl to save/restore the column ordering.
#if defined(WIN32)
    for (auto col = 0; col < NUM_COLS; col++)
#else    
    for (auto& col : wxGetApp().appConfiguration.reportingConfiguration.freedvReporterColumnOrder.get())
#endif // defined(WIN32)
    {
        if (col < NUM_COLS)
        {
            log_info("Creating col %d", col);
            auto visible = (bool)visibility.at(col);
            createColumn_(col, visible);
        }
    }
    m_listSpots->AppendTextColumn(wxT(" "), RIGHTMOST_COL, wxDATAVIEW_CELL_INERT, 1, wxALIGN_CENTER, wxDATAVIEW_COL_RESIZABLE);

    // Apply column filter indicators if filters were loaded from config
    // (called after all columns are created so getColumnForModelColId_ works)
    updateColumnFilterIndicators_();

#if defined(WIN32)
    auto headerCtrl = m_listSpots->GenericGetHeader();
    wxArrayInt wxColumnOrder;
    for (auto& col : wxGetApp().appConfiguration.reportingConfiguration.freedvReporterColumnOrder.get())
    {
        if (col < NUM_COLS)
        {
            wxColumnOrder.Add(col);
        }
    }
    wxColumnOrder.Add(RIGHTMOST_COL); // All columns need to be in the list to actually take effect.
    headerCtrl->SetColumnsOrder(wxColumnOrder);
#endif // defined(WIN32)
    
    sectionSizer->Add(m_listSpots, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 2);
    
    // Bottom buttons
    // =============================
    auto reportingSettingsSizer = new wxWrapSizer(wxHORIZONTAL);

    wxBoxSizer* leftButtonSizer = new wxBoxSizer(wxHORIZONTAL);

    m_buttonOK = new wxButton(this, wxID_OK, _("Close"));
    m_buttonOK->SetToolTip(_("Closes FreeDV Reporter window."));
    leftButtonSizer->Add(m_buttonOK, 0, static_cast<int>(wxALL), 5);

    m_buttonSendQSY = new wxButton(this, wxID_ANY, _("Request QSY"));
    m_buttonSendQSY->SetToolTip(_("Asks selected user to switch to your frequency."));
    m_buttonSendQSY->Enable(false); // disable by default unless we get a valid selection
    leftButtonSizer->Add(m_buttonSendQSY, 0, static_cast<int>(wxALL), 5);

    m_buttonDisplayWebpage = new wxButton(this, wxID_ANY, _("Website"));
    m_buttonDisplayWebpage->SetToolTip(_("Opens FreeDV Reporter in your Web browser."));
    leftButtonSizer->Add(m_buttonDisplayWebpage, 0, static_cast<int>(wxALL), 5);

    reportingSettingsSizer->Add(leftButtonSizer, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 0);

    // Band filter list
    wxBoxSizer* bandFilterSizer = new wxBoxSizer(wxHORIZONTAL);

    wxString bandList[] = {
        _("All"),
        _("160 m"),
        _("80 m"),
        _("60 m"),
        _("40 m"),
        _("30 m"),
        _("20 m"),
        _("17 m"),
        _("15 m"),
        _("12 m"),
        _("10 m"),
        _(">= 6 m"),
        _("Other"),
    };
    
    bandFilterSizer->Add(new wxStaticText(this, wxID_ANY, _("Band:"), wxDefaultPosition, wxDefaultSize, 0), 
                          0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);
    
    m_bandFilter = new wxComboBox(
        this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, 
        sizeof(bandList) / sizeof(wxString), bandList, wxCB_DROPDOWN | wxCB_READONLY);
    m_bandFilter->SetSelection(wxGetApp().appConfiguration.reportingConfiguration.freedvReporterBandFilter);    
    bandFilterSizer->Add(m_bandFilter, 0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 2);
    
    m_trackFrequency = new wxCheckBox(this, wxID_ANY, _("Track:"), wxDefaultPosition, wxDefaultSize, wxCHK_2STATE);
    m_trackFrequency->SetToolTip(_("Filters FreeDV Reporter list based on radio's current frequency or band."));
    bandFilterSizer->Add(m_trackFrequency, 0, static_cast<int>(wxALL) | wxALIGN_LEFT | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);
    
    m_trackFreqBand = new wxRadioButton(this, wxID_ANY, _("band"), wxDefaultPosition, wxDefaultSize, wxRB_GROUP);
    bandFilterSizer->Add(m_trackFreqBand, 0, static_cast<int>(wxALL) | wxALIGN_LEFT | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);
    m_trackFreqBand->Enable(false);
    
    m_trackExactFreq = new wxRadioButton(this, wxID_ANY, _("freq."), wxDefaultPosition, wxDefaultSize, 0);
    bandFilterSizer->Add(m_trackExactFreq, 0, static_cast<int>(wxALL) | wxALIGN_LEFT | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);
    m_trackExactFreq->Enable(false);
    
    // TRANSLATORS: short for Saved Filter.
    m_filterToggle = new wxToggleButton(this, wxID_ANY, _("SF"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    m_filterToggle->SetBitmap(filterIcon(FunnelFill::NONE, true));
    m_filterToggle->SetBitmapPosition(wxRIGHT);
    bandFilterSizer->Add(m_filterToggle, 0, static_cast<int>(wxALL) | wxALIGN_LEFT | static_cast<int>(wxALIGN_CENTER_VERTICAL), 2);
    m_filterToggle->Bind(wxEVT_TOGGLEBUTTON, &FreeDVReporterDialog::OnFilterToggle, this);

    // The Quick Filter's on/off: the same funnel as its columns' headings.
    // TRANSLATORS: short for Quick Filter.
    m_quickFilterToggle = new wxToggleButton(this, wxID_ANY, _("QF"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    m_quickFilterToggle->SetBitmap(filterIcon(FunnelFill::GREY));
    m_quickFilterToggle->SetBitmapPosition(wxRIGHT);
    bandFilterSizer->Add(m_quickFilterToggle, 0, static_cast<int>(wxALL) | wxALIGN_LEFT | static_cast<int>(wxALIGN_CENTER_VERTICAL), 2);
    m_quickFilterToggle->Bind(wxEVT_TOGGLEBUTTON, &FreeDVReporterDialog::OnQuickFilterToggle, this);
    
    m_trackFrequency->SetValue(wxGetApp().appConfiguration.reportingConfiguration.freedvReporterBandFilterTracksFrequency);
    reportingSettingsSizer->Add(bandFilterSizer, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 0);
    
    setBandFilter((FilterFrequency)wxGetApp().appConfiguration.reportingConfiguration.freedvReporterBandFilter.get());

    wxBoxSizer* statusMessageSizer = new wxBoxSizer(wxHORIZONTAL);

    auto statusMessageLabel = new wxStaticText(this, wxID_ANY, _("Message:"), wxDefaultPosition, wxDefaultSize);
    statusMessageSizer->Add(statusMessageLabel, 0, static_cast<int>(wxALL) | wxALIGN_LEFT | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);

    m_statusMessage = new wxComboCtrl(this, wxID_ANY, wxT(""), wxDefaultPosition, wxSize(180, -1), wxTE_PROCESS_ENTER);
    m_statusMessage->SetPopupControl(new MsgListPopup([this](int idx){ ShowMsgItemContextMenu(idx); }));
    statusMessageSizer->Add(m_statusMessage, 0, static_cast<int>(wxALL) | wxALIGN_LEFT | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);

    m_buttonSend = new wxButton(this, wxID_ANY, _("Send"));
    m_buttonSend->SetToolTip(_("Sends message to FreeDV Reporter. Right-click for additional options."));
    statusMessageSizer->Add(m_buttonSend, 0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);

    m_buttonClear = new wxButton(this, wxID_ANY, _("Clear"));
    m_buttonClear->SetToolTip(_("Clears message from FreeDV Reporter. Right-click for additional options."));
    statusMessageSizer->Add(m_buttonClear, 0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);

    reportingSettingsSizer->Add(statusMessageSizer, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 0);
    sectionSizer->Add(reportingSettingsSizer, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND) | wxFIXED_MINSIZE, 2);
    
    this->SetMinSize(GetBestSize());
    SetFreeDVIcons(this);

    // Menu bar
    menuBar_ = new wxMenuBar();
    this->SetMenuBar(menuBar_);

    showMenu_ = new wxMenu();
    menuBar_->Append(showMenu_, _("Show"));

    std::vector<std::pair<int, wxString> > menus {
        {CALLSIGN_COL, _("Callsign")},
        {GRID_SQUARE_COL, _("Locator")},
        {DISTANCE_COL, _("Distance")},
        {VERSION_COL, _("Version")},
        {HEADING_COL, _("Heading")},
        {FREQUENCY_COL, _("Frequency")},
        {TX_MODE_COL, _("TX Mode")},
        {STATUS_COL, _("Status")},
        {USER_MESSAGE_COL, _("User Message")},
        {LAST_TX_DATE_COL, _("Last TX Date")},
        {LAST_RX_CALLSIGN_COL, _("Last RX Callsign")},
        {SNR_COL, _("SNR")},
        {LAST_UPDATE_DATE_COL, _("Last Update")},
    };

    for (auto& item : menus)
    {
        auto menuItem = showMenu_->Append(wxID_HIGHEST + 100 + item.first, item.second, wxEmptyString, wxITEM_CHECK);
        menuItem->Check(visibility.at(item.first));
        this->Connect(wxID_HIGHEST + 100 + item.first, wxEVT_COMMAND_MENU_SELECTED, wxCommandEventHandler(FreeDVReporterDialog::OnShowColumn));
    }

    // (The Saved Filters to choose from are in the Filter button's menu: see
    // showFilterMenu_(). The Quick Filter is in the headings' menus.)
    auto manageFiltersMenu = manageFiltersMenu_ = new wxMenu();
    menuBar_->Append(manageFiltersMenu, _("Manage Filters"));
    newFilterMenuItem_ = manageFiltersMenu->Append(wxID_ANY, _("New..."));
    this->Bind(wxEVT_MENU, &FreeDVReporterDialog::OnNewFilter, this, newFilterMenuItem_->GetId());
    saveFilterMenuItem_ = manageFiltersMenu->Append(wxID_ANY, _("Save filter as..."),
                                                    _("Save the full current filter state as a new filter"));
    this->Bind(wxEVT_MENU, &FreeDVReporterDialog::OnSaveFilterAs, this, saveFilterMenuItem_->GetId());
    // Edit and Delete list every Saved Filter, so that any of them can be
    // picked without changing those chosen.
    auto filterSubmenu = [this](std::function<void(wxString const&)> const& action) {
        auto menu = new wxMenu();
        menu->Bind(wxEVT_MENU, [this, action](wxCommandEvent& event) {
            auto found = filterSubmenuNames_.find(event.GetId());
            if (found == filterSubmenuNames_.end())
            {
                event.Skip();
                return;
            }
            wxString name = found->second;
            // (Choosing one that's ticked, to show it's chosen, unticked it
            // in the menu.)
            CallAfter([this]() { fillFilterSubmenus_(); });
            action(name);
        });
        return menu;
    };
    editFilterMenu_ = filterSubmenu([this](wxString const& name) { editSavedFilter_(name); });
    deleteFilterMenu_ = filterSubmenu([this](wxString const& name) { deleteSavedFilter_(name); });
    editFilterMenuItem_ = manageFiltersMenu->AppendSubMenu(editFilterMenu_, _("Edit"));
    deleteFilterMenuItem_ = manageFiltersMenu->AppendSubMenu(deleteFilterMenu_, _("Delete"));
    manageFiltersMenu->AppendSeparator();
    importFilterMenuItem_ = manageFiltersMenu->Append(wxID_ANY, _("Import..."),
                                                      _("Add filters from files, e.g. from someone else"));
    this->Bind(wxEVT_MENU, &FreeDVReporterDialog::OnImportFilter, this, importFilterMenuItem_->GetId());
    exportFilterMenuItem_ = manageFiltersMenu->Append(wxID_ANY, _("Export..."),
                                                      _("Write filters to files, e.g. to pass to someone else"));
    this->Bind(wxEVT_MENU, &FreeDVReporterDialog::OnExportFilters, this, exportFilterMenuItem_->GetId());
    // As it opens, it's brought up to date with the folder.
    this->Bind(wxEVT_MENU_OPEN, [this](wxMenuEvent& event) {
        if (event.GetMenu() == manageFiltersMenu_ && filterEditor_ == nullptr) reloadFilters_();
        event.Skip();
    });
    manageFiltersMenu->AppendSeparator();
    showExamplesMenuItem_ = manageFiltersMenu->Append(wxID_ANY, _("Show example filters"), wxEmptyString, wxITEM_CHECK);
    showExamplesMenuItem_->Check(wxGetApp().appConfiguration.reportingConfiguration.freedvReporterShowExampleFilters);
    this->Bind(wxEVT_MENU, &FreeDVReporterDialog::OnShowExampleFilters, this, showExamplesMenuItem_->GetId());
    restoreExamplesMenuItem_ = manageFiltersMenu->Append(wxID_ANY, _("Restore example filters"));
    this->Bind(wxEVT_MENU, &FreeDVReporterDialog::OnRestoreExampleFilters, this, restoreExamplesMenuItem_->GetId());

    updateFilterMenus_();
    updateFilterToggle_();

    // Trigger auto-layout of window.
    // ==============================
    this->SetSizerAndFit(sectionSizer);
    this->Layout();
    
    // Move FreeDV Reporter window back into last saved position
    SetSize(wxSize(
        wxGetApp().appConfiguration.reporterWindowWidth,
        wxGetApp().appConfiguration.reporterWindowHeight));
    SetPosition(wxPoint(
        wxGetApp().appConfiguration.reporterWindowLeft,
        wxGetApp().appConfiguration.reporterWindowTop));

    // Keep the saved position if it's still on one of the displays (which
    // may be above or to the left of the primary one, where coordinates are
    // negative); otherwise, bring the window back onto the primary display.
    wxPoint placed = PlaceWindowOnScreen(this, wxRect(
        wxPoint(wxGetApp().appConfiguration.reporterWindowLeft, wxGetApp().appConfiguration.reporterWindowTop),
        GetSize())).GetPosition();
    wxGetApp().appConfiguration.reporterWindowLeft = placed.x;
    wxGetApp().appConfiguration.reporterWindowTop = placed.y;
    RestoreWindowPosition(this, placed.x, placed.y);

    // Set up timers. Highlight clear timer has a slightly longer interval
    // to reduce CPU usage.
    m_highlightClearTimer = new wxTimer(this);
    m_highlightClearTimer->Start(250);
    m_resortTimer = new wxTimer(this);
    m_resortTimer->Start(100);
    m_deleteTimer = new wxTimer(this);
    m_deleteTimer->Start(1000);
    
    // Create Set popup menu
    setPopupMenu_ = new wxMenu();
    assert(setPopupMenu_ != nullptr);
    
    setSaveMenuItem_ = setPopupMenu_->Append(wxID_ANY, _("Send and save message"));
    setPopupMenu_->Connect(
        setSaveMenuItem_->GetId(), wxEVT_COMMAND_MENU_SELECTED,
        wxCommandEventHandler(FreeDVReporterDialog::OnStatusTextSendAndSaveMessage),
        NULL,
        this);

    saveMenuItem_ = setPopupMenu_->Append(wxID_ANY, _("Only save message"));
    setPopupMenu_->Connect(
        saveMenuItem_->GetId(), wxEVT_COMMAND_MENU_SELECTED,
        wxCommandEventHandler(FreeDVReporterDialog::OnStatusTextSaveMessage),
        NULL,
        this);

    // Create Clear popup menu
    clearPopupMenu_ = new wxMenu();
    assert(clearPopupMenu_ != nullptr);

    auto clearSelectedMenuItem = clearPopupMenu_->Append(wxID_ANY, _("Remove selected from list"));
    clearPopupMenu_->Connect(
        clearSelectedMenuItem->GetId(), wxEVT_COMMAND_MENU_SELECTED,
        wxCommandEventHandler(FreeDVReporterDialog::OnStatusTextClearSelected),
        NULL,
        this
    );

    auto clearAllMenuItem = clearPopupMenu_->Append(wxID_ANY, _("Clear all messages from list"));
    clearPopupMenu_->Connect(
        clearAllMenuItem->GetId(), wxEVT_COMMAND_MENU_SELECTED,
        wxCommandEventHandler(FreeDVReporterDialog::OnStatusTextClearAll),
        NULL,
        this
    );
        
    // Create context menu for individual saved message items
    msgItemPopupMenu_ = new wxMenu();
    assert(msgItemPopupMenu_ != nullptr);
    contextMenuSelectedIndex_ = wxNOT_FOUND;

    auto editMsgMenuItem = msgItemPopupMenu_->Append(wxID_ANY, _("Edit message"));
    msgItemPopupMenu_->Connect(
        editMsgMenuItem->GetId(), wxEVT_COMMAND_MENU_SELECTED,
        wxCommandEventHandler(FreeDVReporterDialog::OnStatusMessageContextMenuEdit),
        NULL,
        this);

    auto deleteMsgMenuItem = msgItemPopupMenu_->Append(wxID_ANY, _("Delete message"));
    msgItemPopupMenu_->Connect(
        deleteMsgMenuItem->GetId(), wxEVT_COMMAND_MENU_SELECTED,
        wxCommandEventHandler(FreeDVReporterDialog::OnStatusMessageContextMenuDelete),
        NULL,
        this);

    msgItemPopupMenu_->AppendSeparator();

    addMsgMenuItem_ = msgItemPopupMenu_->Append(wxID_ANY, _("Add new message"));
    msgItemPopupMenu_->Connect(
        addMsgMenuItem_->GetId(), wxEVT_COMMAND_MENU_SELECTED,
        wxCommandEventHandler(FreeDVReporterDialog::OnStatusMessageContextMenuAdd),
        NULL,
        this);

    // Create popup menu for spots list
    spotsPopupMenu_ = new wxMenu();
    assert(spotsPopupMenu_ != nullptr);

    auto copyUserMessageMenuItem = spotsPopupMenu_->Append(wxID_ANY, _("Copy message"));
    spotsPopupMenu_->Connect(
        copyUserMessageMenuItem->GetId(), wxEVT_COMMAND_MENU_SELECTED, 
        wxCommandEventHandler(FreeDVReporterDialog::OnCopyUserMessage),
        NULL,
        this);
        
    // Create popup menu for callsign lookups
    callsignPopupMenu_ = new wxMenu();
    assert(callsignPopupMenu_ != nullptr);
    
    auto qrzMenuItem = callsignPopupMenu_->Append(wxID_ANY, _("Lookup via QRZ"));
    callsignPopupMenu_->Connect(
        qrzMenuItem->GetId(), wxEVT_COMMAND_MENU_SELECTED, 
        wxCommandEventHandler(FreeDVReporterDialog::OnQRZLookup),
        NULL,
        this);
        
    auto hamQthMenuItem = callsignPopupMenu_->Append(wxID_ANY, _("Lookup via HamQTH"));
    callsignPopupMenu_->Connect(
        hamQthMenuItem->GetId(), wxEVT_COMMAND_MENU_SELECTED, 
        wxCommandEventHandler(FreeDVReporterDialog::OnHamQTHLookup),
        NULL,
        this);
        
    auto hamCallMenuItem = callsignPopupMenu_->Append(wxID_ANY, _("Lookup via HamCall"));
    callsignPopupMenu_->Connect(
        hamCallMenuItem->GetId(), wxEVT_COMMAND_MENU_SELECTED, 
        wxCommandEventHandler(FreeDVReporterDialog::OnHamCallLookup),
        NULL,
        this);
    
    // Hook in events
    this->Connect(wxEVT_TIMER, wxTimerEventHandler(FreeDVReporterDialog::OnTimer), NULL, this);
    this->Connect(wxEVT_INIT_DIALOG, wxInitDialogEventHandler(FreeDVReporterDialog::OnInitDialog));
    this->Connect(wxEVT_CLOSE_WINDOW, wxCloseEventHandler(FreeDVReporterDialog::OnClose));
    this->Connect(wxEVT_SIZE, wxSizeEventHandler(FreeDVReporterDialog::OnSize));
    this->Connect(wxEVT_MOVE, wxMoveEventHandler(FreeDVReporterDialog::OnMove));
    this->Connect(wxEVT_SHOW, wxShowEventHandler(FreeDVReporterDialog::OnShow));
    this->Connect(wxEVT_SYS_COLOUR_CHANGED, wxSysColourChangedEventHandler(FreeDVReporterDialog::OnSystemColorChanged));
    this->Connect(wxEVT_LEFT_DOWN, wxMouseEventHandler(FreeDVReporterDialog::DeselectItem), NULL, this);
    
    m_listSpots->Connect(wxEVT_DATAVIEW_SELECTION_CHANGED, wxDataViewEventHandler(FreeDVReporterDialog::OnItemSelectionChanged), NULL, this);
    m_listSpots->Connect(wxEVT_DATAVIEW_ITEM_ACTIVATED, wxDataViewEventHandler(FreeDVReporterDialog::OnItemDoubleClick), NULL, this);
    // (On the rows' window: where the list is wxWidgets' generic one, as on
    // Windows, the rows are a child window that gets the pointer's motion,
    // which isn't passed on to the list itself.)
    listRowsWindow_()->Connect(wxEVT_MOTION, wxMouseEventHandler(FreeDVReporterDialog::AdjustToolTip), NULL, this);
    listRowsWindow_()->Connect(wxEVT_LEFT_DOWN, wxMouseEventHandler(FreeDVReporterDialog::OnListLeftDown), NULL, this);
    m_listSpots->Connect(wxEVT_DATAVIEW_ITEM_CONTEXT_MENU, wxDataViewEventHandler(FreeDVReporterDialog::OnItemRightClick), NULL, this);
    m_listSpots->Connect(wxEVT_DATAVIEW_COLUMN_HEADER_CLICK, wxDataViewEventHandler(FreeDVReporterDialog::OnColumnClick), NULL, this);
    m_listSpots->Connect(wxEVT_DATAVIEW_COLUMN_HEADER_RIGHT_CLICK, wxDataViewEventHandler(FreeDVReporterDialog::OnColumnHeaderRightClick), NULL, this);
    m_listSpots->Connect(wxEVT_DATAVIEW_COLUMN_REORDERED, wxDataViewEventHandler(FreeDVReporterDialog::OnColumnReordered), NULL, this);
    m_listSpots->Connect(wxEVT_SET_FOCUS, wxFocusEventHandler(FreeDVReporterDialog::OnSetFocus), NULL, this);

    m_statusMessage->Connect(wxEVT_TEXT, wxCommandEventHandler(FreeDVReporterDialog::OnStatusTextChange), NULL, this);
    m_buttonSend->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(FreeDVReporterDialog::OnStatusTextSend), NULL, this);
    m_buttonClear->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(FreeDVReporterDialog::OnStatusTextClear), NULL, this);
#if defined(__WXGTK__)
    // wxGTK fires wxEVT_CONTEXT_MENU on button-press, causing GTK to
    // dismiss PopupMenu on button release (see topFrame.cpp for the same
    // workaround on other widgets); use RIGHT_UP instead. MSW/OSX are
    // unaffected, so this is GTK-specific. Confirmed present on both
    // wxGTK 3.2 and 3.3+, so no version gate here.
    m_buttonSend->Bind(wxEVT_RIGHT_UP, [this](wxMouseEvent&) { wxContextMenuEvent ctx; OnStatusTextSendContextMenu(ctx); });
    m_buttonClear->Bind(wxEVT_RIGHT_UP, [this](wxMouseEvent&) { wxContextMenuEvent ctx; OnStatusTextClearContextMenu(ctx); });
    m_filterToggle->Bind(wxEVT_RIGHT_UP, [this](wxMouseEvent&) { wxContextMenuEvent ctx; OnFilterContextMenu(ctx); });
#else
    m_buttonSend->Connect(wxEVT_CONTEXT_MENU, wxContextMenuEventHandler(FreeDVReporterDialog::OnStatusTextSendContextMenu), NULL, this);
    m_buttonClear->Connect(wxEVT_CONTEXT_MENU, wxContextMenuEventHandler(FreeDVReporterDialog::OnStatusTextClearContextMenu), NULL, this);
    m_filterToggle->Bind(wxEVT_CONTEXT_MENU, &FreeDVReporterDialog::OnFilterContextMenu, this);
#endif

    m_buttonOK->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(FreeDVReporterDialog::OnOK), NULL, this);
    m_buttonSendQSY->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(FreeDVReporterDialog::OnSendQSY), NULL, this);
    m_buttonDisplayWebpage->Connect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(FreeDVReporterDialog::OnOpenWebsite), NULL, this);
    
    m_bandFilter->Connect(wxEVT_TEXT, wxCommandEventHandler(FreeDVReporterDialog::OnBandFilterChange), NULL, this);
    m_trackFrequency->Connect(wxEVT_COMMAND_CHECKBOX_CLICKED, wxCommandEventHandler(FreeDVReporterDialog::OnFilterTrackingEnable), NULL, this);
    m_trackFreqBand->Connect(wxEVT_RADIOBUTTON, wxCommandEventHandler(FreeDVReporterDialog::OnFilterTrackingEnable), NULL, this);
    m_trackExactFreq->Connect(wxEVT_RADIOBUTTON, wxCommandEventHandler(FreeDVReporterDialog::OnFilterTrackingEnable), NULL, this);
    
    // Window names, used by GUI test scripts to find controls (see test/gui).
    SetName("reporter");
    m_listSpots->SetName("reporter.listSpots");
    m_buttonOK->SetName("reporter.btnClose");
    m_buttonSendQSY->SetName("reporter.btnSendQSY");
    m_buttonDisplayWebpage->SetName("reporter.btnWebsite");
    m_bandFilter->SetName("reporter.cbBandFilter");
    m_trackFrequency->SetName("reporter.ckTrackFrequency");
    m_trackFreqBand->SetName("reporter.rbTrackFreqBand");
    m_trackExactFreq->SetName("reporter.rbTrackExactFreq");
    m_filterToggle->SetName("reporter.btnFilter");
    m_quickFilterToggle->SetName("reporter.btnQuickFilter");
    m_statusMessage->SetName("reporter.cbStatusMessage");
    getMsgPopup()->SetName("reporter.lbSavedMessages");
    m_buttonSend->SetName("reporter.btnSend");
    m_buttonClear->SetName("reporter.btnClear");

    // Update status message and MRU list
    m_statusMessage->SetValue(wxGetApp().appConfiguration.reportingConfiguration.freedvReporterStatusText);
    for (auto& msg : wxGetApp().appConfiguration.reportingConfiguration.freedvReporterRecentStatusTexts.get())
    {
        getMsgPopup()->Append(msg);
    }

    // Trigger filter update if we're starting with tracking enabled
    m_trackFreqBand->SetValue(wxGetApp().appConfiguration.reportingConfiguration.freedvReporterBandFilterTracksFreqBand);
    m_trackExactFreq->SetValue(wxGetApp().appConfiguration.reportingConfiguration.freedvReporterBandFilterTracksExactFreq);
    if (wxGetApp().appConfiguration.reportingConfiguration.freedvReporterBandFilterTracksFrequency)
    {
        m_bandFilter->Enable(false);
        m_trackFreqBand->Enable(true);
        m_trackExactFreq->Enable(true);
        
        FilterFrequency freq = 
            getFilterForFrequency_(wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency);
        setBandFilter(freq);
    }
}

void FreeDVReporterDialog::stopTrackingPosition()
{
    this->Disconnect(wxEVT_MOVE, wxMoveEventHandler(FreeDVReporterDialog::OnMove));
}

FreeDVReporterDialog::~FreeDVReporterDialog()
{
    if (filterEditor_ != nullptr)
    {
        filterEditor_->detach();
        filterEditor_->Destroy();
        filterEditor_ = nullptr;
    }

    m_highlightClearTimer->Stop();
    delete m_highlightClearTimer;
    
    m_resortTimer->Stop();
    delete m_resortTimer;
    
    m_deleteTimer->Stop();
    delete m_deleteTimer;

    m_trackFrequency->Disconnect(wxEVT_COMMAND_CHECKBOX_CLICKED, wxCommandEventHandler(FreeDVReporterDialog::OnFilterTrackingEnable), NULL, this);
    m_trackFreqBand->Disconnect(wxEVT_RADIOBUTTON, wxCommandEventHandler(FreeDVReporterDialog::OnFilterTrackingEnable), NULL, this);
    m_trackExactFreq->Disconnect(wxEVT_RADIOBUTTON, wxCommandEventHandler(FreeDVReporterDialog::OnFilterTrackingEnable), NULL, this);
    
    this->Disconnect(wxEVT_TIMER, wxTimerEventHandler(FreeDVReporterDialog::OnTimer), NULL, this);
    this->Disconnect(wxEVT_SIZE, wxSizeEventHandler(FreeDVReporterDialog::OnSize));
    this->Disconnect(wxEVT_INIT_DIALOG, wxInitDialogEventHandler(FreeDVReporterDialog::OnInitDialog));
    this->Disconnect(wxEVT_CLOSE_WINDOW, wxCloseEventHandler(FreeDVReporterDialog::OnClose));
    this->Disconnect(wxEVT_MOVE, wxMoveEventHandler(FreeDVReporterDialog::OnMove));
    this->Disconnect(wxEVT_SHOW, wxShowEventHandler(FreeDVReporterDialog::OnShow));
    this->Disconnect(wxEVT_LEFT_DOWN, wxMouseEventHandler(FreeDVReporterDialog::DeselectItem), NULL, this);
    
    m_listSpots->Disconnect(wxEVT_DATAVIEW_SELECTION_CHANGED, wxDataViewEventHandler(FreeDVReporterDialog::OnItemSelectionChanged), NULL, this);
    m_listSpots->Disconnect(wxEVT_DATAVIEW_ITEM_ACTIVATED, wxDataViewEventHandler(FreeDVReporterDialog::OnItemDoubleClick), NULL, this);
    listRowsWindow_()->Disconnect(wxEVT_MOTION, wxMouseEventHandler(FreeDVReporterDialog::AdjustToolTip), NULL, this);
    listRowsWindow_()->Disconnect(wxEVT_LEFT_DOWN, wxMouseEventHandler(FreeDVReporterDialog::OnListLeftDown), NULL, this);
    m_listSpots->Disconnect(wxEVT_DATAVIEW_ITEM_CONTEXT_MENU, wxDataViewEventHandler(FreeDVReporterDialog::OnItemRightClick), NULL, this);
    m_listSpots->Disconnect(wxEVT_DATAVIEW_COLUMN_HEADER_CLICK, wxDataViewEventHandler(FreeDVReporterDialog::OnColumnClick), NULL, this);
    m_listSpots->Disconnect(wxEVT_DATAVIEW_COLUMN_HEADER_RIGHT_CLICK, wxDataViewEventHandler(FreeDVReporterDialog::OnColumnHeaderRightClick), NULL, this);
    m_listSpots->Disconnect(wxEVT_DATAVIEW_COLUMN_REORDERED, wxDataViewEventHandler(FreeDVReporterDialog::OnColumnReordered), NULL, this);
    m_listSpots->Disconnect(wxEVT_SET_FOCUS, wxFocusEventHandler(FreeDVReporterDialog::OnSetFocus), NULL, this);

    m_statusMessage->Disconnect(wxEVT_TEXT, wxCommandEventHandler(FreeDVReporterDialog::OnStatusTextChange), NULL, this);
    m_buttonSend->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(FreeDVReporterDialog::OnStatusTextSend), NULL, this);
    m_buttonClear->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(FreeDVReporterDialog::OnStatusTextClear), NULL, this);
#if !defined(__WXGTK__)
    m_buttonSend->Disconnect(wxEVT_CONTEXT_MENU, wxContextMenuEventHandler(FreeDVReporterDialog::OnStatusTextSendContextMenu), NULL, this);
    m_buttonClear->Disconnect(wxEVT_CONTEXT_MENU, wxContextMenuEventHandler(FreeDVReporterDialog::OnStatusTextClearContextMenu), NULL, this);
#endif

    m_buttonOK->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(FreeDVReporterDialog::OnOK), NULL, this);
    m_buttonSendQSY->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(FreeDVReporterDialog::OnSendQSY), NULL, this);
    m_buttonDisplayWebpage->Disconnect(wxEVT_COMMAND_BUTTON_CLICKED, wxCommandEventHandler(FreeDVReporterDialog::OnOpenWebsite), NULL, this);
    
    m_bandFilter->Disconnect(wxEVT_TEXT, wxCommandEventHandler(FreeDVReporterDialog::OnBandFilterChange), NULL, this);
}

bool FreeDVReporterDialog::isTextMessageFieldInFocus()
{
    return m_statusMessage->HasFocus();
}

wxDataViewColumn* FreeDVReporterDialog::getColumnForModelColId_(unsigned int col)
{
    wxDataViewColumn* item = nullptr;

    for (unsigned int index = 0; index < m_listSpots->GetColumnCount(); index++)
    {
        item = m_listSpots->GetColumn(index);
        if (item->GetModelColumn() == col)
        {
            break;
        }
        item = nullptr;
    }
    assert(item != nullptr);
    return item;
}

void FreeDVReporterDialog::refreshLayout()
{
    // Update row colors
    msgRowBackgroundColor = wxColour(wxGetApp().appConfiguration.reportingConfiguration.freedvReporterMsgRowBackgroundColor);
    msgRowForegroundColor = wxColour(wxGetApp().appConfiguration.reportingConfiguration.freedvReporterMsgRowForegroundColor);
    txRowBackgroundColor = wxColour(wxGetApp().appConfiguration.reportingConfiguration.freedvReporterTxRowBackgroundColor);
    txRowForegroundColor = wxColour(wxGetApp().appConfiguration.reportingConfiguration.freedvReporterTxRowForegroundColor);
    rxRowBackgroundColor = wxColour(wxGetApp().appConfiguration.reportingConfiguration.freedvReporterRxRowBackgroundColor);
    rxRowForegroundColor = wxColour(wxGetApp().appConfiguration.reportingConfiguration.freedvReporterRxRowForegroundColor);
 
    wxDataViewColumn* item = getColumnForModelColId_(DISTANCE_COL);

    if (wxGetApp().appConfiguration.reportingConfiguration.useMetricDistances)
    {
        item->SetTitle(_("km"));
    }
    else
    {
        item->SetTitle(_("Miles"));
    }
    
    // Refresh frequency units as appropriate.
    item = getColumnForModelColId_(FREQUENCY_COL);
    item->SetTitle(frequencyColumnTitle_());

    // Change direction/heading column label based on preferences
    item = getColumnForModelColId_(HEADING_COL);
    auto renderer = item->GetRenderer();
    if (wxGetApp().appConfiguration.reportingConfiguration.reportingDirectionAsCardinal)
    {
        // TRANSLATORS: Abbreviation of "Direction".
        item->SetTitle(_("Dir"));
        item->SetAlignment(wxALIGN_LEFT);
        renderer->SetAlignment(wxALIGN_LEFT | wxALIGN_CENTRE_VERTICAL);
    }
    else
    {
        item->SetTitle(_("Hdg"));
        item->SetAlignment(wxALIGN_RIGHT);
        renderer->SetAlignment(wxALIGN_RIGHT | wxALIGN_CENTRE_VERTICAL);
    }

    // The Saved Filters may be in another folder now.
    loadFilters_();

    // Update column filter indicators (must happen after dynamic titles are set above)
    updateColumnFilterIndicators_();

    // Refresh all data based on current settings and filters.
    FreeDVReporterDataModel* model = (FreeDVReporterDataModel*)spotsDataModel_.get();
    model->requestColumnAutosize();
    model->refreshAllRows();

    // Update status controls.
    wxCommandEvent tmpEvent;
    OnStatusTextChange(tmpEvent);
}

void FreeDVReporterDialog::setReporter(std::shared_ptr<FreeDVReporter> const& reporter)
{
    FreeDVReporterDataModel* model = (FreeDVReporterDataModel*)spotsDataModel_.get();
    model->setReporter(reporter);
    
    if (reporter)
    {
        // Update status message
        auto statusMsg = m_statusMessage->GetValue();
        reporter->updateMessage((const char*)statusMsg.utf8_str());
    }
}

void FreeDVReporterDialog::OnShowColumn(wxCommandEvent& event)
{
    // Invert visibility value
    auto columnId = event.GetId() - wxID_HIGHEST - 100;
    bool newColValue = false;
    wxGetApp().appConfiguration.reportingConfiguration.freedvReporterColumnVisibility.update([&](std::vector<bool>& visibility) {
        visibility.at(columnId) = !visibility.at(columnId);
        newColValue = visibility.at(columnId);
    });

    // Note: the event's object is the menu, not the item that was chosen.
    wxMenuItem* menuItem = showMenu_->FindItem(event.GetId());
    if (menuItem != nullptr)
    {
        menuItem->Check(newColValue);
    }

    // Set column visibility in wxDataViewCtl.
    auto col = getColumnForModelColId_(columnId);
    col->SetHidden(!newColValue);

    // A newly shown column may have been hidden across content changes.
    FreeDVReporterDataModel* model = (FreeDVReporterDataModel*)spotsDataModel_.get();
    model->requestColumnAutosize();
}

void FreeDVReporterDialog::DeselectItem(wxMouseEvent& event)
{
    DeselectItem();
    event.Skip();
}


void FreeDVReporterDialog::DeselectItem()
{
    wxDataViewItem item = m_listSpots->GetSelection();
    if (item.IsOk())
    {
        wxGetApp().lastSelectedLoggingRow = MainApp::UNSELECTED;
        m_listSpots->Unselect(item);
    }

    // Deselecting from here isn't reported as a selection change, so the
    // button that depends on there being a selection has to be told.
    m_buttonSendQSY->Enable(false);
}

void FreeDVReporterDialog::OnSystemColorChanged(wxSysColourChangedEvent& event)
{
    // Works around issues on wxWidgets with certain controls not changing backgrounds
    // when the user switches between light and dark mode.

    // TBD - see if this workaround is still necessary
#if 0
    wxColour currentControlBackground = wxTransparentColour;
    m_listSpots->SetBackgroundColour(currentControlBackground);
#if !defined(WIN32)
    ((wxWindow*)m_listSpots->m_headerWin)->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT));
#endif //!defined(WIN32)
#endif

    updateFilterToggle_();
    event.Skip();
}

void FreeDVReporterDialog::OnShow(wxShowEvent&)
{
    wxGetApp().appConfiguration.reporterWindowVisible = true;

    auto selected = m_listSpots->GetSelection();
    if (selected.IsOk())
    {
        m_listSpots->Unselect(selected);
    }
}

void FreeDVReporterDialog::OnSize(wxSizeEvent& event)
{
    auto sz = event.GetSize();
    
    wxGetApp().appConfiguration.reporterWindowWidth = sz.GetWidth();
    wxGetApp().appConfiguration.reporterWindowHeight = sz.GetHeight();

    Layout();
    
#if defined(WIN32)
    // Only auto-resize columns on Windows due to known rendering bugs. Trying to do so on other
    // platforms causes excessive CPU usage for no benefit.
    autosizeColumns();
#endif // defined(WIN32)
}

void FreeDVReporterDialog::OnMove(wxMoveEvent& event)
{
    auto pos = event.GetPosition();

    wxGetApp().appConfiguration.reporterWindowLeft = pos.x;
    wxGetApp().appConfiguration.reporterWindowTop = pos.y;
    
    Layout();
    
#if defined(WIN32)
    // Only auto-resize columns on Windows due to known rendering bugs. Trying to do so on other
    // platforms causes excessive CPU usage for no benefit.
    autosizeColumns();
#endif // defined(WIN32)
}

void FreeDVReporterDialog::OnOK(wxCommandEvent&)
{
    // Preserve sort column/ordering
    for (unsigned int index = 0; index < m_listSpots->GetColumnCount(); index++)
    {
        auto colObj = getColumnForModelColId_(index);
        if (colObj != nullptr && colObj->IsSortKey())
        {
            wxGetApp().appConfiguration.reporterWindowCurrentSort = colObj->GetModelColumn();
            wxGetApp().appConfiguration.reporterWindowCurrentSortDirection = colObj->IsSortOrderAscending();
            break;
        }
    }
   
    // Preserve column ordering
#if !defined(WIN32)
    wxDataViewEvent tmp;
    OnColumnReordered(tmp);
#endif // !defined(WIN32)
 
    // Preserve Msg column width
    auto userMsgCol = getColumnForModelColId_(USER_MESSAGE_COL);
    wxGetApp().appConfiguration.reportingUserMsgColWidth = userMsgCol->GetWidth();

    wxGetApp().appConfiguration.reporterWindowVisible = false;
    closeFilterEditor_();
    Hide();
}

void FreeDVReporterDialog::OnSendQSY(wxCommandEvent&)
{
    auto selected = m_listSpots->GetSelection();
    if (selected.IsOk())
    {
        FreeDVReporterDataModel* model = (FreeDVReporterDataModel*)spotsDataModel_.get();
        model->requestQSY(selected, wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency, ""); // Custom message TBD
        
        wxString fullMessage = wxString::Format(_("QSY request sent to %s"), model->getCallsign(selected));
        wxMessageBox(fullMessage, _("FreeDV Reporter"), wxOK | wxICON_INFORMATION, this);

        DeselectItem();
    }
}

void FreeDVReporterDialog::OnOpenWebsite(wxCommandEvent&)
{
    auto hostname = wxGetApp().appConfiguration.reportingConfiguration.freedvReporterHostname.get();
    std::string url = std::string("https://") + (const char*)hostname.utf8_str() + "/";
    LaunchBrowser(url);
    DeselectItem();
}

void FreeDVReporterDialog::OnClose(wxCloseEvent&)
{
    // Preserve sort column/ordering
    bool found = false;
    for (unsigned int index = 0; index < m_listSpots->GetColumnCount(); index++)
    {
        auto colObj = getColumnForModelColId_(index);
        if (colObj != nullptr && colObj->IsSortKey())
        {
            found = true;
            wxGetApp().appConfiguration.reporterWindowCurrentSort = colObj->GetModelColumn();
            wxGetApp().appConfiguration.reporterWindowCurrentSortDirection = colObj->IsSortOrderAscending();
            break;
        }
    }
   
    if (!found)
    {
        wxGetApp().appConfiguration.reporterWindowCurrentSort = -1;
        wxGetApp().appConfiguration.reporterWindowCurrentSortDirection = true;
    }

    // Preserve column ordering
#if !defined(WIN32)
    wxDataViewEvent tmp;
    OnColumnReordered(tmp);
#endif // !defined(WIN32)
 
    // Preserve Msg column width
    auto userMsgCol = getColumnForModelColId_(USER_MESSAGE_COL);
    wxGetApp().appConfiguration.reportingUserMsgColWidth = userMsgCol->GetWidth();
    
    wxGetApp().appConfiguration.reporterWindowVisible = false;
    closeFilterEditor_();
    Hide();
}

void FreeDVReporterDialog::OnItemSelectionChanged(wxDataViewEvent& event)
{
    if (event.GetItem().IsOk() 
#if !(defined(WIN32) || defined(__APPLE__))
&& isSelectionPossible_
#endif // !(defined(WIN32) || defined(__APPLE__)
        )
    {
        refreshQSYButtonState();

        // Bring up tooltip for longer reporting messages if the user happened to click on that column.
        wxMouseEvent dummyEvent;
        AdjustToolTip(dummyEvent);

        // For logging: make sure FreeDV Reporter information is used
        wxGetApp().lastSelectedLoggingRow = MainApp::FREEDV_REPORTER;
    }
    else
    {
        m_buttonSendQSY->Enable(false);
        DeselectItem();
    }
}

void FreeDVReporterDialog::OnBandFilterChange(wxCommandEvent&)
{
    wxGetApp().appConfiguration.reportingConfiguration.freedvReporterBandFilter = 
        m_bandFilter->GetSelection();
    
    FilterFrequency freq = 
        (FilterFrequency)wxGetApp().appConfiguration.reportingConfiguration.freedvReporterBandFilter.get();
    setBandFilter(freq);

    // Defer deselection until after UI updates
    CallAfter([this]() { DeselectItem(); });
}

void FreeDVReporterDialog::FreeDVReporterDataModel::deallocateRemovedItems()
{
    std::unique_lock<std::mutex> lk(fnQueueMtx_);
    CallbackHandler handler;
    handler.fn = [this](CallbackHandler&) {
        std::unique_lock<std::recursive_mutex> lk(dataMtx_);
        
        std::vector<std::string> keysToRemove;
        auto curDate = wxDateTime::Now().ToUTC();
        
        for (auto& item : allReporterData_)
        {
            if (
                item.second->isPendingDelete &&
                !item.second->deleteTime.ToUTC().IsEqualUpTo(curDate, wxTimeSpan(0, 0, 1)))
            {
                keysToRemove.push_back(item.first);
                delete item.second;
            }
        }
        
        for (auto& key : keysToRemove)
        {
            allReporterData_.erase(key);
        }
    };

    fnQueue_.push_back(std::move(handler));
    parent_->CallAfter(std::bind(&FreeDVReporterDialog::FreeDVReporterDataModel::execQueuedAction_, this));
}

void FreeDVReporterDialog::FreeDVReporterDataModel::triggerResort()
{
    std::unique_lock<std::mutex> lk(fnQueueMtx_);
    CallbackHandler handler;
    handler.fn = [this](CallbackHandler&) {
        Resort();
    };
    fnQueue_.push_back(std::move(handler));
    parent_->CallAfter(std::bind(&FreeDVReporterDialog::FreeDVReporterDataModel::execQueuedAction_, this));
}

#if defined(__APPLE__)
void FreeDVReporterDialog::FreeDVReporterDataModel::setColumnAutosize_(bool autosize)
#else
void FreeDVReporterDialog::FreeDVReporterDataModel::setColumnAutosize_(bool)
#endif // defined(__APPLE__)
{
#if defined(__APPLE__)
    if (autosize == columnsAutosized_)
    {
        return;
    }
    columnsAutosized_ = autosize;

    if (autosize)
    {
        // Re-enable autosizing
        for (unsigned int index = 0; index < parent_->m_listSpots->GetColumnCount(); index++)
        {
            auto col = parent_->m_listSpots->GetColumn(index);
            if (col->GetModelColumn() != USER_MESSAGE_COL && index != RIGHTMOST_COL)
            {
                col->SetWidth(wxCOL_WIDTH_AUTOSIZE);
            }
        }
    }
    else
    {
        // Temporarily disable autosizing prior to item updates.
        // This is due to performance issues on macOS -- see https://github.com/wxWidgets/wxWidgets/issues/25972
        for (unsigned int index = 0; index < parent_->m_listSpots->GetColumnCount(); index++)
        {
            auto col = parent_->m_listSpots->GetColumn(index);
            col->SetWidth(col->GetWidth()); // GetWidth doesn't return AUTOSIZE
        }
    }
#endif // defined(__APPLE__)
}

#if defined(__APPLE__)
// Refits just the columns whose widest text changed at the last check (see
// maxTextWidthsChanged_()). Fitting a column measures every row, so this is several
// times cheaper than refitting all of them, and the result is the same: a column's
// fitted width only depends on its widest text and its header.
void FreeDVReporterDialog::FreeDVReporterDataModel::refitChangedColumns_()
{
    for (unsigned int index = 0; index < parent_->m_listSpots->GetColumnCount(); index++)
    {
        auto col = parent_->m_listSpots->GetColumn(index);
        auto modelCol = col->GetModelColumn();
        if (modelCol == USER_MESSAGE_COL || index == RIGHTMOST_COL ||
            modelCol >= maxTextWidthChanged_.size() || !maxTextWidthChanged_[modelCol])
        {
            continue;
        }

        // Fits the column right away (wxDataViewColumn::SetWidth() on macOS).
        col->SetWidth(wxCOL_WIDTH_AUTOSIZE);
        if (!columnsAutosized_)
        {
            // Keep it at a fixed width like the others until they're all refitted.
            col->SetWidth(col->GetWidth());
        }
    }
}
#endif // defined(__APPLE__)

#if defined(__APPLE__) || defined(WIN32)
bool FreeDVReporterDialog::FreeDVReporterDataModel::maxTextWidthsChanged_()
{
    std::vector<int> maxWidths(NUM_COLS, 0);
    std::unique_ptr<wxClientDC> dc; // only created if a row needs measuring

    for (auto& item : allReporterData_)
    {
        auto row = item.second;
        if (!row->isVisible || row->isPendingDelete)
        {
            continue;
        }

        if (row->cellTexts.size() != NUM_COLS)
        {
            row->cellTexts.assign(NUM_COLS, wxString());
            row->cellTextWidths.assign(NUM_COLS, -1); // not measured yet
            row->cellTextsStale = true;
        }

        if (row->cellTextsStale)
        {
            // An update usually changes just one or two of a row's cells, so only
            // measure the ones whose text actually changed.
            row->cellTextsStale = false;
            for (int col = 0; col < NUM_COLS; col++)
            {
                // USER_MESSAGE_COL isn't autosized.
                if (col == USER_MESSAGE_COL)
                {
                    continue;
                }

                wxString text = getColumnDisplayValue_(row, col);
                if (row->cellTextWidths[col] >= 0 && text == row->cellTexts[col])
                {
                    continue;
                }

                if (!dc)
                {
                    dc = std::make_unique<wxClientDC>(parent_->m_listSpots);
                    dc->SetFont(parent_->m_listSpots->GetFont());
                }
                row->cellTextWidths[col] = dc->GetTextExtent(text).GetWidth();
                row->cellTexts[col] = std::move(text);
            }
        }

        for (int col = 0; col < NUM_COLS; col++)
        {
            // (USER_MESSAGE_COL is never measured and stays at -1.)
            maxWidths[col] = std::max(maxWidths[col], row->cellTextWidths[col]);
        }
    }

    bool firstCheck = maxTextWidths_.size() != (size_t)NUM_COLS;
    maxTextWidthChanged_.assign(NUM_COLS, false);
    bool changed = false;
    for (int col = 0; col < NUM_COLS; col++)
    {
        if (firstCheck || maxWidths[col] != maxTextWidths_[col])
        {
            maxTextWidthChanged_[col] = true;
            changed = true;
        }
    }
    maxTextWidths_ = std::move(maxWidths);
    return changed;
}
#endif // defined(__APPLE__) || defined(WIN32)

void FreeDVReporterDialog::FreeDVReporterDataModel::updateHighlights()
{
    std::unique_lock<std::mutex> lk(fnQueueMtx_);
    CallbackHandler handler;
    
    handler.fn = [this](CallbackHandler&) {
        std::unique_lock<std::recursive_mutex> lk(dataMtx_);

        // Iterate across all visible rows. If a row is currently highlighted
        // green and it's been more than >20 seconds, clear coloring.
        auto curDate = wxDateTime::Now().ToUTC();

        wxDataViewItem currentSelection = parent_->m_listSpots->GetSelection();
        bool selectionRemoved = false;

        // Looked up once per pass rather than for every row.
        const wxColour windowColor = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW);
        const wxColour windowTextColor = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT);
        
        wxDataViewItemArray itemsAdded;
        wxDataViewItemArray itemsChanged;
        wxDataViewItemArray itemsDeleted;
        bool contentChanged = false;

        // A highlight changing doesn't change any text, so it doesn't need
        // columnsNeedAutosize_'s refit of every row (on Windows, a full
        // autosizeColumns()). macOS still gets the column relayout of
        // setColumnAutosize_(true) after one, which its rendering needs (see
        // setColumnAutosize_()).
        bool highlightChanged = false;
        for (auto& item : allReporterData_)
        {
            if (item.second->isPendingDelete)
            {
                // GCOVR_EXCL_START: every place that sets isPendingDelete
                // clears isVisible in the same handler, so no row is ever
                // both; the removal below has already happened by then.
                if (item.second->isVisible)
                {
                    setColumnAutosize_(false);
                    contentChanged = true;

                    wxDataViewItem dvi(item.second);
                    ItemDeleted(wxDataViewItem(nullptr), dvi);
                    item.second->isVisible = false;
                    parent_->Unselect(dvi);
                    itemsDeleted.Add(dvi);
                    
                    if (currentSelection.IsOk() && dvi.GetID() == currentSelection.GetID())
                    {
                        // Selection is no longer valid.
                        currentSelection = wxDataViewItem(nullptr);
                        selectionRemoved = true;
                    }
                }
                // GCOVR_EXCL_STOP
                continue;
            }
            auto reportData = item.second;

            bool isTransmitting = reportData->transmitting;
            bool isReceivingValidCallsign = 
                reportData->lastRxDate.IsValid() && 
                reportData->lastRxCallsign != "" &&
                reportData->lastRxDate.ToUTC().IsEqualUpTo(curDate, wxTimeSpan(0, 0, RX_COLORING_LONG_TIMEOUT_SEC));
            bool isReceivingNotValidCallsign = 
                reportData->lastRxDate.IsValid() && 
                reportData->lastRxCallsign == "" &&
                reportData->lastRxDate.ToUTC().IsEqualUpTo(curDate, wxTimeSpan(0, 0, RX_COLORING_SHORT_TIMEOUT_SEC));
            bool isMessaging = 
                reportData->lastUpdateUserMessage.IsValid() && 
                reportData->lastUpdateUserMessage.ToUTC().IsEqualUpTo(curDate, wxTimeSpan(0, 0, MSG_COLORING_TIMEOUT_SEC));

            // Messaging notifications take highest priority.
            wxColour backgroundColor = windowColor;
            wxColour foregroundColor = windowTextColor;

            if (isMessaging)
            {
                backgroundColor = parent_->msgRowBackgroundColor;
                foregroundColor = parent_->msgRowForegroundColor;
            }
            else if (isTransmitting)
            {
                backgroundColor = parent_->txRowBackgroundColor;
                foregroundColor = parent_->rxRowForegroundColor;
            }
            else if (isReceivingValidCallsign || isReceivingNotValidCallsign)
            {
                backgroundColor = parent_->rxRowBackgroundColor;
                foregroundColor = parent_->rxRowForegroundColor;
            }
    #if defined(__APPLE__)
            else
            {
                // To ensure that the columns don't have a different color than the rest of the control.
                // Needed mainly for macOS.
                backgroundColor = wxColour(wxTransparentColour);
            }
    #endif // defined(__APPLE__)

            bool isHighlightUpdated = 
                backgroundColor != reportData->backgroundColor ||
                foregroundColor != reportData->foregroundColor;
            if (isHighlightUpdated)
            {
                reportData->backgroundColor = backgroundColor;
                reportData->foregroundColor = foregroundColor;
            }

            bool newVisibility = !isFiltered_(reportData);
            if (newVisibility != reportData->isVisible)
            {
                setColumnAutosize_(false);
                contentChanged = true;
                
                reportData->isVisible = newVisibility;
                if (newVisibility)
                {
                    // Text may have changed while the row was hidden.
                    reportData->cellTextsStale = true;

                    wxDataViewItem dvi(reportData);
                    ItemAdded(wxDataViewItem(nullptr), dvi);
                    itemsAdded.Add(dvi);
                }
                else
                {
                    wxDataViewItem dvi(reportData);
                    ItemDeleted(wxDataViewItem(nullptr), dvi);
                    itemsDeleted.Add(dvi);
                    if (currentSelection.IsOk() && currentSelection.GetID() == dvi.GetID())
                    {
                        // Selection no longer valid
                        currentSelection = wxDataViewItem(nullptr);
                        selectionRemoved = true;
                    }
                }
                sortOnNextTimerInterval = true;
            }
            else
            {
                if (isHighlightUpdated || reportData->isPendingUpdate)
                {
                    if (reportData->isVisible)
                    {
                        if (reportData->isPendingUpdate)
                        {
                            contentChanged = true;
                            reportData->cellTextsStale = true;
                        }
                        reportData->isPendingUpdate = false;

                        wxDataViewItem dvi(reportData);
                        itemsChanged.Add(dvi);

                        if (isHighlightUpdated)
                        {
                            highlightChanged = true;
                        }
                    }
                }
            }
        }

        if (itemsChanged.size() > 0)
        {
            // Autosizing off while the rows change: with it on, macOS
            // measures every row for each one (see setColumnAutosize_()).
            setColumnAutosize_(false);
            ItemsChanged(itemsChanged);
        }

        if (selectionRemoved)
        {
            // The selected row has gone. macOS moves the list's selection
            // on to the row that took its place, which the user never
            // chose; leave nothing selected instead, as the other
            // platforms do.
            parent_->CallAfter([this]() { parent_->DeselectItem(); });
        }
        
        if (contentChanged || columnsNeedWidthCheck_ || columnsNeedAutosize_ || highlightChanged)
        {
#if defined(__APPLE__) || defined(WIN32)
            // Refitting measures every row of every column, so only do it when the
            // widest text in some column has actually changed.
            bool refitAll = columnsNeedAutosize_;
            bool refit = maxTextWidthsChanged_() || refitAll;
#else
            // GTK sizes autosized columns itself; there's nothing to refit.
            bool refit = false;
#endif // defined(__APPLE__) || defined(WIN32)

            columnsNeedAutosize_ = false;
            columnsNeedWidthCheck_ = false;
            if (refit)
            {
#if defined(WIN32)
                // Only auto-resize columns on Windows due to known rendering bugs. Trying to do so on other
                // platforms causes excessive CPU usage for no benefit.
                parent_->autosizeColumns();
#elif defined(__APPLE__)
                if (refitAll)
                {
                    setColumnAutosize_(true);
                }
                else
                {
                    refitChangedColumns_();
                }
#else
                setColumnAutosize_(true);
#endif // defined(WIN32)
            }
#if defined(__APPLE__)
            else if (highlightChanged)
            {
                setColumnAutosize_(true);
            }
#endif // defined(__APPLE__)
        }
    };
    fnQueue_.push_back(std::move(handler));
    parent_->CallAfter(std::bind(&FreeDVReporterDialog::FreeDVReporterDataModel::execQueuedAction_, this));
}

void FreeDVReporterDialog::OnTimer(wxTimerEvent& event)
{
    // Keep Last TX at least as wide as Last Update's actual current width --
    // both show the same date/time format, but Last TX is frequently still
    // empty for every row when the dialog first opens (many spotted
    // stations haven't transmitted yet this session), so its own autosize
    // alone leaves it too narrow until real content exists. Checked here
    // (a timer that's already running continuously) rather than once at
    // construction time, since neither column's real autosized width is
    // known reliably that early -- the dialog isn't shown yet and no real
    // spot data has arrived, so querying GetWidth() then only captures a
    // premature, header-only value for both columns instead of Last
    // Update's genuine one.
    auto lastUpdateWidth = getColumnForModelColId_(LAST_UPDATE_DATE_COL)->GetWidth();
    auto lastTxCol = getColumnForModelColId_(LAST_TX_DATE_COL);
    if (lastTxCol->GetWidth() < lastUpdateWidth)
    {
        lastTxCol->SetWidth(lastUpdateWidth);
    }

    FreeDVReporterDataModel* model = (FreeDVReporterDataModel*)spotsDataModel_.get();
    if (event.GetTimer().GetId() == m_highlightClearTimer->GetId())
    {
        model->updateHighlights();
    }
    else if (event.GetTimer().GetId() == m_deleteTimer->GetId())
    {
        model->deallocateRemovedItems();
    }
    else
    {
        if (model->sortOnNextTimerInterval)
        {
            model->triggerResort();
            model->sortOnNextTimerInterval = false;
        }
    }
}

void FreeDVReporterDialog::OnFilterTrackingEnable(wxCommandEvent&)
{
    wxGetApp().appConfiguration.reportingConfiguration.freedvReporterBandFilterTracksFrequency
        = m_trackFrequency->GetValue();
    m_bandFilter->Enable(
        !wxGetApp().appConfiguration.reportingConfiguration.freedvReporterBandFilterTracksFrequency);
    
    m_trackFreqBand->Enable(wxGetApp().appConfiguration.reportingConfiguration.freedvReporterBandFilterTracksFrequency);
    m_trackExactFreq->Enable(wxGetApp().appConfiguration.reportingConfiguration.freedvReporterBandFilterTracksFrequency);
    
    wxGetApp().appConfiguration.reportingConfiguration.freedvReporterBandFilterTracksFreqBand =
        m_trackFreqBand->GetValue();
    wxGetApp().appConfiguration.reportingConfiguration.freedvReporterBandFilterTracksExactFreq =
        m_trackExactFreq->GetValue();
    
    FilterFrequency freq;
    if (wxGetApp().appConfiguration.reportingConfiguration.freedvReporterBandFilterTracksFrequency)
    {
        freq = 
            getFilterForFrequency_(wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency);
    }
    else
    {
        freq = 
            (FilterFrequency)wxGetApp().appConfiguration.reportingConfiguration.freedvReporterBandFilter.get();
    }

    setBandFilter(freq);

    // Defer deselection until after UI updates
    CallAfter([this]() { DeselectItem(); });
}

void FreeDVReporterDialog::OnItemDoubleClick(wxDataViewEvent& event)
{
    qsyToStation_(event.GetItem());
}

void FreeDVReporterDialog::qsyToStation_(wxDataViewItem const& item)
{
    if (item.IsOk())
    {
        // Once per double-click, which may be seen both by the list and by
        // isSecondFrequencyClick_().
        int doubleClickMs = doubleClickMs_();
        wxLongLong now = wxGetLocalTimeMillis();
        if (item == qsyItem_ && (now - qsyTime_) <= doubleClickMs)
        {
            // (Still leaving nothing selected: on macOS the list's own
            // double-click selects the row again before it's seen.)
            DeselectItem();
            return;
        }
        qsyItem_ = item;
        qsyTime_ = now;
        freqClickItem_ = wxDataViewItem();

        FreeDVReporterDataModel* model = (FreeDVReporterDataModel*)spotsDataModel_.get();
        wxDataViewItem stationItem = item;
        auto frequency = model->getFrequency(stationItem);
        auto sideband = model->getSideband(stationItem);
        auto rigController = snapshotRigFrequencyController();
        if (rigController && 
            (wxGetApp().appConfiguration.rigControlConfiguration.hamlibEnableFreqModeChanges || 
            wxGetApp().appConfiguration.rigControlConfiguration.hamlibEnableFreqChangesOnly))
        {
            // On their sideband too, where they've said, while there (as the
            // main window then picks the mode: see MainFrame::getCurrentMode_()).
            wxGetApp().followSideband(frequency, sideband);

            rigController->setFrequency(frequency);

            if (wxGetApp().appConfiguration.rigControlConfiguration.hamlibEnableFreqModeChanges)
            {
                bool useAnalog = g_analog.load(std::memory_order_relaxed);
                rigController->setMode(
                    GetModeForSideband(
                        frequency, 
                        sideband,
                        wxGetApp().appConfiguration.rigControlConfiguration.hamlibUseAnalogModes, 
                        useAnalog));
            }
        }
        DeselectItem();
    }
}

bool FreeDVReporterDialog::showTipWindow_(wxString const& text, wxRect rect)
{
#if wxCHECK_VERSION(3,3,2)
    if (!IsActive() || tipWindow_)
#else
    if (!IsActive() || tipWindow_ != nullptr)
#endif  // wxCHECK_VERSION(3,3,2)
    {
        return false;
    }

#if defined(__WXOSX__)
    // On macOS a tip window that's closed (a click, or the pointer leaving
    // it) is only hidden, wxWidgets expecting it to lose the focus and be
    // destroyed then, which it doesn't; so earlier ones go now.
    std::vector<wxWindow*> closedTips;
    for (auto child : m_listSpots->GetChildren())
    {
        if (wxDynamicCast(child, wxPopupTransientWindow) != nullptr && !child->IsShown() && !child->IsBeingDeleted())
        {
            closedTips.push_back(child);
        }
    }
    for (auto tip : closedTips)
    {
        tip->Destroy();
    }
#endif // defined(__WXOSX__)

    // Use screen coordinates to determine bounds. (The cell's are the
    // list's, as with HitTest().)
    rect.Offset(m_listSpots->GetScreenPosition());

#if wxCHECK_VERSION(3,3,2)
    tipWindow_ = wxTipWindow::New(m_listSpots, text, 1000, &rect);
#else
    tipWindow_ = new wxTipWindow(m_listSpots, text, 1000, &tipWindow_, &rect);
#endif // wxCHECK_VERSION(3,3,2)
    
    tipWindow_->Connect(wxEVT_CONTEXT_MENU, wxContextMenuEventHandler(FreeDVReporterDialog::OnRightClickSpotsList), NULL, this);
    tipWindow_->Connect(wxEVT_RIGHT_DOWN, wxMouseEventHandler(FreeDVReporterDialog::SkipMouseEvent), NULL, this);
    tipWindow_->Connect(wxEVT_LEFT_DOWN, wxMouseEventHandler(FreeDVReporterDialog::OnLeftClickTooltip), NULL, this);
    tipWindow_->Connect(wxEVT_MOUSEWHEEL, wxMouseEventHandler(FreeDVReporterDialog::OnMouseWheelTooltip), NULL, this);
    tipWindow_->Bind(wxEVT_SHOW, &FreeDVReporterDialog::OnTipShow, this);
    
    // Make sure we actually override behavior of needed events inside the tooltip.
    for (auto& child : tipWindow_->GetChildren())
    {
        child->Connect(wxEVT_RIGHT_DOWN, wxMouseEventHandler(FreeDVReporterDialog::SkipMouseEvent), NULL, this);
        child->Connect(wxEVT_CONTEXT_MENU, wxContextMenuEventHandler(FreeDVReporterDialog::OnRightClickSpotsList), NULL, this);
        child->Connect(wxEVT_LEFT_DOWN, wxMouseEventHandler(FreeDVReporterDialog::OnLeftClickTooltip), NULL, this);
        child->Connect(wxEVT_MOUSEWHEEL, wxMouseEventHandler(FreeDVReporterDialog::OnMouseWheelTooltip), NULL, this);
        child->Bind(wxEVT_MOTION, &FreeDVReporterDialog::OnTipMotion, this);
    }
    tipBounds_ = rect;
    tipGeneration_++;
    return true;
}

void FreeDVReporterDialog::OnTipMotion(wxMouseEvent&)
{
    // The tip goes once the pointer's off the cell. Not left to wxTipWindow
    // (so the event isn't skipped): while it has the mouse on Linux, the
    // motion it's given is in the list's coordinates, not its own, which it
    // takes for the pointer having left, closing at the first movement.
    if (!tipBounds_.Contains(wxGetMousePosition()))
    {
        // (Not while it's handling its own event.)
        int generation = tipGeneration_;
        CallAfter([this, generation]() {
            if (generation == tipGeneration_)
            {
                closeTooltip();
                freqTipItem_ = wxDataViewItem();
            }
        });
    }
}

wxWindow* FreeDVReporterDialog::listRowsWindow_()
{
#if defined(wxHAS_GENERIC_DATAVIEWCTRL)
    // The rows are drawn in a child window, which gets their mouse events.
    return m_listSpots->GetMainWindow();
#else
    return m_listSpots;
#endif // defined(wxHAS_GENERIC_DATAVIEWCTRL)
}

bool FreeDVReporterDialog::isFrequencyTipShown_(wxDataViewItem const& item)
{
#if defined(FREQUENCY_TIP_IS_TOOLTIP)
    // (The tip window's only ever the message's.)
    wxUnusedVar(item);
    return false;
#else
    // (On macOS a closed tip window is only hidden until it's destroyed.)
    return tipWindow_ && tipWindow_->IsShown() && freqTipItem_.IsOk() &&
        (!item.IsOk() || item == freqTipItem_);
#endif // defined(FREQUENCY_TIP_IS_TOOLTIP)
}

#if defined(FREQUENCY_TIP_IS_TOOLTIP)
void FreeDVReporterDialog::setFrequencyTooltip_(wxDataViewItem const& item)
{
    freqTipItem_ = item;

    wxString text;
    if (item.IsOk())
    {
        FreeDVReporterDataModel* model = (FreeDVReporterDataModel*)spotsDataModel_.get();
        wxDataViewItem tipItem = item;
        text = model->getDialFrequencyTip(tipItem);
    }

    // By the text rather than the row, so that a station changing frequency
    // or sideband under the pointer updates it.
    if (text == freqTipText_)
    {
        return;
    }
    freqTipText_ = text;

    if (text != wxT(""))
    {
        m_listSpots->SetToolTip(text);
    }
    else
    {
        m_listSpots->UnsetToolTip();
    }
}
#endif // defined(FREQUENCY_TIP_IS_TOOLTIP)

void FreeDVReporterDialog::forgetFrequencyTip_(wxDataViewItem const& item)
{
#if defined(FREQUENCY_TIP_IS_TOOLTIP)
    if (item.IsOk() && item == freqTipItem_)
    {
        setFrequencyTooltip_(wxDataViewItem());
    }
#else
    if (isFrequencyTipShown_(item))
    {
        closeTooltip();
        freqTipItem_ = wxDataViewItem();
    }
#endif // defined(FREQUENCY_TIP_IS_TOOLTIP)
}

void FreeDVReporterDialog::showFrequencyTip_(wxDataViewItem const& item, wxDataViewColumn* col)
{
    // Not back straight after a click closed one (selecting the row brings
    // it back): the second click of a double-click would go to it.
    if (wxGetLocalTimeMillis() - tipClosedTime_ <= doubleClickMs_())
    {
        return;
    }

    FreeDVReporterDataModel* model = (FreeDVReporterDataModel*)spotsDataModel_.get();
    wxDataViewItem tipItem = item;
    wxString text = model->getDialFrequencyTip(tipItem);
    if (text == wxT(""))
    {
        return;
    }

    wxRect rect = m_listSpots->GetItemRect(item, col);
    if (!showTipWindow_(text, rect))
    {
        return;
    }
    freqTipItem_ = item;
    freqTipColumn_ = col;
    freqTipText_ = text;
    freqTipRect_ = rect;
    freqTipRect_.Offset(m_listSpots->GetScreenPosition());

    // For the GUI tests, which can't read what a tip window draws.
    tipWindow_->SetName(wxT("reporter.frequencyTip"));
    tipWindow_->SetLabel(text);
}

void FreeDVReporterDialog::refreshFrequencyTip_(wxDataViewItem const& item)
{
#if defined(FREQUENCY_TIP_IS_TOOLTIP)
    if (item.IsOk() && item == freqTipItem_)
    {
        setFrequencyTooltip_(item);
    }
#else
    if (!item.IsOk() || !isFrequencyTipShown_(item))
    {
        return;
    }

    FreeDVReporterDataModel* model = (FreeDVReporterDataModel*)spotsDataModel_.get();
    wxDataViewItem tipItem = item;
    if (model->getDialFrequencyTip(tipItem) == freqTipText_)
    {
        return;
    }

    // A new tip in its place (or none, if there's nothing to say now).
    wxDataViewColumn* col = freqTipColumn_;
    closeTooltip();
    freqTipItem_ = wxDataViewItem();
    showFrequencyTip_(item, col);
#endif // defined(FREQUENCY_TIP_IS_TOOLTIP)
}

int FreeDVReporterDialog::doubleClickMs_()
{
    int doubleClickMs = wxSystemSettings::GetMetric(wxSYS_DCLICK_MSEC, this);
    return (doubleClickMs > 0) ? doubleClickMs : 500;
}

bool FreeDVReporterDialog::isSecondFrequencyClick_(wxDataViewItem const& item)
{
    if (!item.IsOk() || item != freqClickItem_)
    {
        return false;
    }

    int doubleClickMs = doubleClickMs_();
    bool isSecond = (wxGetLocalTimeMillis() - freqClickTime_) <= doubleClickMs;
    freqClickItem_ = wxDataViewItem();
    return isSecond;
}

void FreeDVReporterDialog::OnListLeftDown(wxMouseEvent& event)
{
    event.Skip();

    const wxPoint pt = wxGetMousePosition();
    wxDataViewItem item;
    wxDataViewColumn* col = nullptr;
    m_listSpots->HitTest(pt - m_listSpots->GetScreenPosition(), item, col);
    bool onFrequency = item.IsOk() && col != nullptr && col->GetModelColumn() == FREQUENCY_COL;

    // The click the tip took already counted (see OnLeftClickTooltip()),
    // should wxWidgets pass that same one on here too: counted again, a
    // single click would be taken for a double-click and move the radio.
    // (Told apart by the system's timestamp, which a click passed on
    // keeps: a time window would also swallow the second click of a quick
    // double-click whose first closed the tip.)
    if (tipClickTimestamp_ != 0 && event.GetTimestamp() == tipClickTimestamp_)
    {
        return;
    }

    if (onFrequency && isSecondFrequencyClick_(item))
    {
        qsyToStation_(item);
        return;
    }

    // On macOS and Linux a click with a tip up goes to the tip, which
    // closes, and wxWidgets then passes it on to the list as this event,
    // which the list itself never sees: so the row's selected here, and
    // if it's a Frequency cell, a second click is looked out for.
    if (wxGetLocalTimeMillis() - tipClosedTime_ <= TIP_CLOSING_CLICK_MS)
    {
        selectRowUnderPointerLater_();
        if (onFrequency)
        {
            freqClickItem_ = item;
            freqClickTime_ = wxGetLocalTimeMillis();
        }
    }
}

void FreeDVReporterDialog::OnTipShow(wxShowEvent& event)
{
    // (A click, as it's the tip closing itself: when the pointer leaves the
    // cell, it's closed with closeTooltip(), which clears this again.)
    if (!event.IsShown())
    {
        tipClosedTime_ = wxGetLocalTimeMillis();
    }
    event.Skip();
}

void FreeDVReporterDialog::AdjustToolTip(wxMouseEvent&)
{
    const wxPoint pt = wxGetMousePosition();
    int mouseX = pt.x - m_listSpots->GetScreenPosition().x;
    int mouseY = pt.y - m_listSpots->GetScreenPosition().y;
    
    wxRect rect;
    wxDataViewItem item;
    wxDataViewColumn* col = nullptr;
    m_listSpots->HitTest(wxPoint(mouseX, mouseY), item, col);

#if defined(FREQUENCY_TIP_IS_TOOLTIP)
    // The Frequency cell's tip is an ordinary tooltip, so it's set even
    // while this window isn't active: hovering over the list from the main
    // window still shows it.
    bool onFrequency = item.IsOk() && col != nullptr && col->GetModelColumn() == FREQUENCY_COL;
    setFrequencyTooltip_(onFrequency ? item : wxDataViewItem());
#else
    // A frequency tip goes once the pointer's off its cell. (wxTipWindow
    // only sees the pointer leave while it has the mouse, which on Windows
    // it hasn't.)
    if (isFrequencyTipShown_() && !freqTipRect_.Contains(pt))
    {
        closeTooltip();
        freqTipItem_ = wxDataViewItem();
    }
#endif // defined(FREQUENCY_TIP_IS_TOOLTIP)

    if (item.IsOk() && IsActive())
    {
        // Linux workaround to avoid inadvertent selections.
        isSelectionPossible_ = true;

        // Show popup corresponding to the full message.
        FreeDVReporterDataModel* model = (FreeDVReporterDataModel*)spotsDataModel_.get();
        tempUserMessage_ = wxT("");
        tempCallsign_ = wxT("");
    
        // HitTest leaves col null when the point lands in a row but not on a
        // column (the space after the last one, say), so read the column
        // through a sentinel rather than dereferencing it three times.
        const int modelCol = (col != nullptr) ? col->GetModelColumn() : -1;
        if (modelCol == USER_MESSAGE_COL)
        {
            tempUserMessage_ = model->getUserMessage(item);
            rect = m_listSpots->GetItemRect(item, col);
            if (tempUserMessage_ != wxT("") && showTipWindow_(tempUserMessage_, rect))
            {
#if !defined(FREQUENCY_TIP_IS_TOOLTIP)
                freqTipItem_ = wxDataViewItem();
#endif // !defined(FREQUENCY_TIP_IS_TOOLTIP)
            }
        }
#if !defined(FREQUENCY_TIP_IS_TOOLTIP)
        else if (modelCol == FREQUENCY_COL)
        {
            showFrequencyTip_(item, col);
        }
#endif // !defined(FREQUENCY_TIP_IS_TOOLTIP)
        else if (modelCol == CALLSIGN_COL)
        {
            tempCallsign_ = model->getCallsign(item);
        }
        else if (modelCol == LAST_RX_CALLSIGN_COL)
        {
            tempCallsign_ = model->getRxCallsign(item);
        }
    }
    else
    {
        tempUserMessage_ = wxT("");
        tempCallsign_ = wxT("");
    }
}

wxString FreeDVReporterDialog::FreeDVReporterDataModel::getDialFrequencyTip(wxDataViewItem& item)
{
    if (!item.IsOk())
    {
        return wxT("");
    }
    auto data = (ReporterData*)item.GetID();
    if (data->frequency == 0)
    {
        return wxT("");
    }

    // With dial frequencies, the cell already shows the dial: just the
    // sideband, where the station reports one.
    if (!showingCentreFrequency_())
    {
        switch (data->sideband)
        {
            case IReporter::Sideband::USB:
                return wxT("USB");
            case IReporter::Sideband::LSB:
                return wxT("LSB");
            default:
                return wxT("");
        }
    }

    bool asKhz = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz;
    wxString dialFreqString = ReportingConfiguration::HzToDisplayedFrequency(data->frequency, asKhz);
    dialFreqString += asKhz ? _("kHz") : _("MHz");
    switch (data->sideband)
    {
        case IReporter::Sideband::USB:
            // TRANSLATORS: the first %s is a frequency with its units, e.g.
            // 14.2345MHz; the second the radio's mode, e.g. USB or LSB.
            return wxString::Format(_("%s %s dial"), dialFreqString, wxT("USB"));
        case IReporter::Sideband::LSB:
            return wxString::Format(_("%s %s dial"), dialFreqString, wxT("LSB"));
        default:
            // TRANSLATORS: %s is a frequency with its units, e.g. 14.2345MHz.
            return wxString::Format(_("%s dial"), dialFreqString);
    }
}

void FreeDVReporterDialog::OnRightClickSpotsList(wxContextMenuEvent&)
{
    wxDataViewEvent contextEvent;
    OnItemRightClick(contextEvent);
}

void FreeDVReporterDialog::SkipMouseEvent(wxMouseEvent&)
{
    wxDataViewEvent contextEvent;
    OnItemRightClick(contextEvent);
}

void FreeDVReporterDialog::OnMouseWheelTooltip(wxMouseEvent& event)
{
    if (tipWindow_)
    {
        tipWindow_->Close();
    }

    event.Skip();
}

void FreeDVReporterDialog::selectRowUnderPointerLater_()
{
    CallAfter([this]() {
        const wxPoint pt = wxGetMousePosition();
        int mouseX = pt.x - m_listSpots->GetScreenPosition().x;
        int mouseY = pt.y - m_listSpots->GetScreenPosition().y;
    
        wxDataViewItem item;
        wxDataViewColumn* col;
        m_listSpots->HitTest(wxPoint(mouseX, mouseY), item, col);
        if (item.IsOk() && IsActive())
        {
            m_listSpots->Select(item);
        }
    });
}

void FreeDVReporterDialog::OnLeftClickTooltip(wxMouseEvent& event)
{
    tipClickTimestamp_ = event.GetTimestamp();

    // A click while the pointer's over a station's Frequency cell, which
    // the tip has taken: the first of a double-click, perhaps, or the
    // second if the tip came back in between.
    if (isFrequencyTipShown_())
    {
        wxDataViewItem item = freqTipItem_;
        if (isSecondFrequencyClick_(item))
        {
            CallAfter([this, item]() { qsyToStation_(item); });
        }
        else
        {
            freqClickItem_ = item;
            freqClickTime_ = wxGetLocalTimeMillis();
        }
        freqTipItem_ = wxDataViewItem();
    }

    // Ensure that item is selected after tooltip closes
    selectRowUnderPointerLater_();
    
    // Allow tip window to handle event
    event.Skip();
}

void FreeDVReporterDialog::OnSetFocus(wxFocusEvent& event)
{
    // Only select the item under the mouse if the focus came from clicking
    // on it, not from e.g. the window being brought to the front or a
    // tooltip closing while the mouse happens to be over the list.
    if (!wxGetMouseState().ButtonIsDown(wxMOUSE_BTN_ANY))
    {
        event.Skip();
        return;
    }

    CallAfter([this]() {
        const wxPoint pt = wxGetMousePosition();
        int mouseX = pt.x - m_listSpots->GetScreenPosition().x;
        int mouseY = pt.y - m_listSpots->GetScreenPosition().y;

        wxDataViewItem item;
        wxDataViewColumn* col;
        m_listSpots->HitTest(wxPoint(mouseX, mouseY), item, col);
        if (item.IsOk())
        {
            m_listSpots->Select(item);
        }
    });
    
    event.Skip();
}

void FreeDVReporterDialog::OnColumnReordered(wxDataViewEvent&)
{
    // Preserve new column ordering
    // Note: Windows uses the same indices for model column and GetColumn()
    // so we need to use an alternate implementation for that platform.
#if defined(WIN32)
    CallAfter([this]() {
        std::vector<int> newColPositions;
        std::stringstream ss;
        auto headerCtrl = m_listSpots->GenericGetHeader();
        wxArrayInt wxColumnOrder = headerCtrl->GetColumnsOrder();
        for (unsigned int index = 0; index < wxColumnOrder.GetCount(); index++)
        {
            auto col = wxColumnOrder.Item(index);
            if (col < NUM_COLS)
            {
                newColPositions.push_back(col);
                ss << col << " ";
            }
        }

        wxGetApp().appConfiguration.reportingConfiguration.freedvReporterColumnOrder = newColPositions;
        log_info("New column ordering: %s", ss.str().c_str());
    });
#else
    // Walk every column actually present (not just the first NUM_COLS
    // positions) and keep only real model columns -- nothing pins the
    // trailing sentinel spacer column (model ID RIGHTMOST_COL, added purely
    // to soak up leftover header width) to the last visual position during a
    // drag reorder, so it can end up among the first NUM_COLS positions.
    // Assuming it never would silently dropped a real column off the end of
    // the saved order and persisted the sentinel's ID in its place instead --
    // the source of a "new empty column" appearing after reordering.
    std::stringstream ss;
    std::vector<int> newColPositions;
    for (unsigned int index = 0; index < m_listSpots->GetColumnCount(); index++)
    {
        auto dvc = m_listSpots->GetColumn(index);
        auto modelCol = dvc->GetModelColumn();
        if (modelCol < (unsigned int)NUM_COLS)
        {
            newColPositions.push_back(modelCol);
            ss << modelCol << " ";
        }
    }

    wxGetApp().appConfiguration.reportingConfiguration.freedvReporterColumnOrder = newColPositions;
    log_info("New column ordering: %s", ss.str().c_str());
#endif // defined(WIN32)
}

void FreeDVReporterDialog::loadFilters_()
{
    auto& config = wxGetApp().appConfiguration.reportingConfiguration;

    filterStore_ = std::make_unique<ReporterFilterStore>(config.freedvReporterSavedFiltersFolder);
    filterStore_->setMetricDistances(config.useMetricDistances);
    if (!config.freedvReporterExampleFiltersAdded)
    {
        // (If they can't be written, try again next time.)
        bool added = filterStore_->addExamples(config.useMetricDistances);
        config.freedvReporterExampleFiltersAdded = added;
        if (!added)
        {
            log_warn("Couldn't write the example filters to %s", (const char*)filterStore_->getFolder().ToUTF8());
        }
    }
    for (auto& path : filterStore_->getUnusableFiles())
    {
        log_warn("Not a FreeDV Reporter filter that this version can use: %s", (const char*)path.ToUTF8());
    }

    // (The configuration isn't changed if a chosen one isn't there now: it
    // may be back next time, if it's on a network drive, say.)
    ChosenFilters chosen;
    for (auto& entry : config.freedvReporterChosenFilters.get())
    {
        ChosenFilter filter;
        filter.name = entry.BeforeFirst('|');
        wxStringTokenizer fields(entry.AfterFirst('|'), ",");
        while (fields.HasMoreTokens())
        {
            long field = 0;
            if (fields.GetNextToken().ToLong(&field) && field >= 0 && field < ReporterFilter::NUM_FIELDS)
            {
                filter.dropped.push_back((ReporterFilter::Field)field);
            }
        }
        if (!filter.name.IsEmpty()) chosen.push_back(filter);
    }
    useFilters_(chosen, config.freedvReporterSavedFilterEnabled, false);
}

void FreeDVReporterDialog::useFilter_(wxString const& name, bool on)
{
    ChosenFilters filters;
    if (!name.IsEmpty()) filters.push_back({name, {}});
    useFilters_(filters, on);
}

void FreeDVReporterDialog::useFilters_(ChosenFilters const& filters, bool on, bool store)
{
    auto& config = wxGetApp().appConfiguration.reportingConfiguration;
    FreeDVReporterDataModel* model = static_cast<FreeDVReporterDataModel*>(spotsDataModel_.get());

    chosenFilters_ = checkChosenFilters_(filters);
    chosenFilterOn_ = !chosenFilters_.empty() && on;
    if (store)
    {
        std::vector<wxString> entries;
        for (auto& chosen : chosenFilters_)
        {
            wxString entry = chosen.name;
            for (size_t index = 0; index < chosen.dropped.size(); index++)
            {
                entry += wxString::Format(index == 0 ? "|%d" : ",%d", (int)chosen.dropped[index]);
            }
            entries.push_back(entry);
        }
        config.freedvReporterChosenFilters = entries;
        config.freedvReporterSavedFilterEnabled = chosenFilterOn_;
    }
    model->setSavedFilterConditions(activeSavedFilterConditions_());

    updateColumnFilterIndicators_();
    updateFilterMenus_();
    updateFilterToggle_();
    model->refreshAllRows();
}

FreeDVReporterDialog::ChosenFilters FreeDVReporterDialog::checkChosenFilters_(ChosenFilters filters)
{
    // Those that aren't there, or are twice, are left out; the others take
    // their names as they are now (the case may have changed).
    ChosenFilters checked;
    for (auto& chosen : filters)
    {
        auto filter = filterStore_->find(chosen.name);
        if (filter == nullptr) continue;
        bool twice = std::any_of(checked.begin(), checked.end(), [filter](ChosenFilter const& other) {
            return other.name.CmpNoCase(filter->name) == 0;
        });
        if (twice) continue;
        chosen.name = filter->name;
        checked.push_back(chosen);
    }

    auto forField = [](ReporterFilter::Conditions const& conditions, ReporterFilter::Field field) {
        ReporterFilter::Conditions result;
        for (auto& condition : conditions)
        {
            if (condition.field == field) result.push_back(condition);
        }
        return result;
    };

    // A field that was left out for a conflict that's gone is used again.
    for (size_t index = 0; index < checked.size(); index++)
    {
        auto& chosen = checked[index];
        auto filter = filterStore_->find(chosen.name);
        ReporterFilter::Conditions others;
        for (size_t other = 0; other < checked.size(); other++)
        {
            if (other == index) continue;
            auto conditions = conditionsOf_(checked[other]);
            others.insert(others.end(), conditions.begin(), conditions.end());
        }
        chosen.dropped.erase(std::remove_if(chosen.dropped.begin(), chosen.dropped.end(),
            [&](ReporterFilter::Field field) {
                auto both = forField(others, field);
                auto mine = forField(filter->conditions, field);
                both.insert(both.end(), mine.begin(), mine.end());
                return mine.empty() || ReporterFilter::CanMatch(both);
            }), chosen.dropped.end());
    }

    // One that conflicts with those before it (its file was changed, say)
    // leaves out the fields it conflicts in: never the whole filter.
    ReporterFilter::Conditions before;
    for (auto& chosen : checked)
    {
        auto mine = conditionsOf_(chosen);
        for (int index = 0; index < ReporterFilter::NUM_FIELDS; index++)
        {
            auto field = (ReporterFilter::Field)index;
            auto both = forField(before, field);
            auto own = forField(mine, field);
            if (own.empty()) continue;
            both.insert(both.end(), own.begin(), own.end());
            if (!ReporterFilter::CanMatch(both)) chosen.dropped.push_back(field);
        }
        mine = conditionsOf_(chosen);
        before.insert(before.end(), mine.begin(), mine.end());
    }
    return checked;
}

ReporterFilter::Conditions FreeDVReporterDialog::conditionsOf_(ChosenFilter const& chosen)
{
    ReporterFilter::Conditions conditions;
    auto filter = filterStore_->find(chosen.name);
    if (filter == nullptr) return conditions;
    for (auto& condition : filter->conditions)
    {
        if (std::find(chosen.dropped.begin(), chosen.dropped.end(), condition.field) == chosen.dropped.end())
        {
            conditions.push_back(condition);
        }
    }
    return conditions;
}

ReporterFilter::Conditions FreeDVReporterDialog::conditionsOf_(ChosenFilters const& filters)
{
    ReporterFilter::Conditions conditions;
    for (auto& chosen : filters)
    {
        conditions = ReporterFilter::Combine(conditions, conditionsOf_(chosen));
    }
    return conditions;
}

ReporterFilter::Conditions FreeDVReporterDialog::activeSavedFilterConditions_()
{
    return chosenFilterOn_ ? conditionsOf_(chosenFilters_) : ReporterFilter::Conditions();
}

FreeDVReporterDialog::ChosenFilters::iterator FreeDVReporterDialog::findChosen_(wxString const& name)
{
    return std::find_if(chosenFilters_.begin(), chosenFilters_.end(), [&name](ChosenFilter const& chosen) {
        return chosen.name.CmpNoCase(name) == 0;
    });
}

wxString FreeDVReporterDialog::chosenNames_()
{
    wxString names;
    for (auto& chosen : chosenFilters_)
    {
        if (!names.IsEmpty()) names += " + ";
        names += "\"" + chosen.name + "\"";
    }
    return names;
}

bool FreeDVReporterDialog::conflictsWithQuickFilter_(ReporterFilter::Conditions const& conditions)
{
    FreeDVReporterDataModel* model = static_cast<FreeDVReporterDataModel*>(spotsDataModel_.get());
    return ReporterFilter::Conflict(conditions, model->getQuickFilterConditions());
}

void FreeDVReporterDialog::turnOnFilter_(wxString const& name)
{
    ChosenFilters filters;
    if (!name.IsEmpty()) filters.push_back({name, {}});
    turnOnFilters_(filters);
}

void FreeDVReporterDialog::turnOnFilters_(ChosenFilters const& filters)
{
    // The Saved Filters win: what's left of a Quick Filter could make no
    // sense, so it's cleared whole.
    bool conflicts = conflictsWithQuickFilter_(conditionsOf_(checkChosenFilters_(filters)));
    useFilters_(filters, true);
    if (conflicts)
    {
        setQuickFilter_({});
        wxMessageBox(_("Your Quick Filter conflicts and has been cleared."), _("Saved Filter"),
                     wxOK | wxICON_INFORMATION, this);
    }
}

void FreeDVReporterDialog::addFilter_(wxString const& name)
{
    ChosenFilters filters;
    if (stackFilter_(name, chosenFilters_, filters, this)) turnOnFilters_(filters);
}

bool FreeDVReporterDialog::stackFilter_(wxString const& name, ChosenFilters others, ChosenFilters& result,
                                        wxWindow* parent, size_t at)
{
    auto filter = filterStore_->find(name);
    if (filter == nullptr) return false;

    // Where no station could match both it and the others, only the
    // conditions on that field are left out, of one side or the other, as
    // the user picks. The filters' files aren't changed.
    ChosenFilters filters = checkChosenFilters_(std::move(others));
    ChosenFilter added {filter->name, {}};
    for (int index = 0; index < ReporterFilter::NUM_FIELDS; index++)
    {
        auto field = (ReporterFilter::Field)index;
        auto describe = [field](ReporterFilter::Conditions const& conditions) {
            wxString text;
            for (auto& condition : conditions)
            {
                if (condition.field != field) continue;
                if (!text.IsEmpty()) text += ", ";
                text += describeCondition_(condition);
            }
            return text;
        };

        ReporterFilter::Conditions both;
        wxString theirNames;
        wxString theirs;
        for (auto& chosen : filters)
        {
            wxString described = describe(conditionsOf_(chosen));
            if (described.IsEmpty()) continue;
            for (auto& condition : conditionsOf_(chosen))
            {
                if (condition.field == field) both.push_back(condition);
            }
            if (!theirNames.IsEmpty()) theirNames += " + ";
            theirNames += "\"" + chosen.name + "\"";
            theirs += "\n\"" + chosen.name + "\": " + described;
        }
        wxString mine = describe(filter->conditions);
        if (theirs.IsEmpty() || mine.IsEmpty()) continue;
        for (auto& condition : filter->conditions)
        {
            if (condition.field == field) both.push_back(condition);
        }
        if (ReporterFilter::CanMatch(both)) continue;

        wxString fieldName = field == ReporterFilter::Field::IDLE ? wxString(_("Idle"))
                                                                   : wxGetTranslation(ReporterFilter::FieldLabel(field));
        // TRANSLATORS: the filters' names, then a column, e.g. "Near" and "DX" can't both apply to Distance:
        wxString message = wxString::Format(_("%s and \"%s\" can't both apply to %s:"), theirNames, filter->name,
                                            fieldName);
        message += theirs + "\n\"" + filter->name + "\": " + mine;
        wxMessageDialog question(parent, message, _("Saved Filter"), wxYES_NO | wxCANCEL | wxICON_QUESTION);
        // TRANSLATORS: %s is a filter's name, or several, e.g. "Near".
        question.SetYesNoCancelLabels(wxString::Format(_("Use %s"), theirNames),
                                      wxString::Format(_("Use \"%s\""), filter->name), _("Cancel"));
        int answer = ShowMessageDialog(question);
        if (answer == wxID_CANCEL) return false;
        if (answer == wxID_YES)
        {
            added.dropped.push_back(field);
        }
        else
        {
            for (auto& chosen : filters)
            {
                if (!describe(conditionsOf_(chosen)).IsEmpty()) chosen.dropped.push_back(field);
            }
        }
    }

    filters.insert(filters.begin() + std::min(at, filters.size()), added);
    result = filters;
    return true;
}

void FreeDVReporterDialog::setQuickFilter_(ReporterFilter::Conditions const& conditions)
{
    // Changing it turns it on, to show what the change does.
    FreeDVReporterDataModel* model = static_cast<FreeDVReporterDataModel*>(spotsDataModel_.get());
    model->setQuickFilterConditions(conditions);
    model->setQuickFilterOn(true);
    storeQuickFilter_();

    updateColumnFilterIndicators_();
    updateFilterMenus_();
    updateFilterToggle_();
    model->refreshAllRows();
}

void FreeDVReporterDialog::loadQuickFilter_()
{
    auto& config = wxGetApp().appConfiguration.reportingConfiguration;
    ReporterFilter::Conditions conditions;
    for (auto& text : config.freedvReporterQuickFilterConditions.get())
    {
        ReporterFilter::Condition condition;
        if (ReporterFilter::Parse(text, condition) && ReporterFilter::IsUsable(condition))
        {
            conditions.push_back(condition);
        }
        else
        {
            log_warn("Quick Filter condition that this version can't use: %s", (const char*)text.ToUTF8());
        }
    }

    // (The Saved Filter's file may have been changed since: that wins.)
    if (ReporterFilter::Conflict(activeSavedFilterConditions_(), conditions)) conditions.clear();

    FreeDVReporterDataModel* model = static_cast<FreeDVReporterDataModel*>(spotsDataModel_.get());
    model->setQuickFilterConditions(conditions);
    model->setQuickFilterOn(config.freedvReporterQuickFilterEnabled);
}

void FreeDVReporterDialog::storeQuickFilter_()
{
    FreeDVReporterDataModel* model = static_cast<FreeDVReporterDataModel*>(spotsDataModel_.get());
    auto& config = wxGetApp().appConfiguration.reportingConfiguration;
    std::vector<wxString> conditions;
    for (auto& condition : model->getQuickFilterConditions())
    {
        conditions.push_back(ReporterFilter::Serialize(condition));
    }
    config.freedvReporterQuickFilterConditions = conditions;
    config.freedvReporterQuickFilterEnabled = model->isQuickFilterOn();
}

void FreeDVReporterDialog::reloadFilters_()
{
    auto before = activeSavedFilterConditions_();
    filterStore_->reload();
    if (checkChosenFilters_(chosenFilters_) != chosenFilters_ || activeSavedFilterConditions_() != before)
    {
        refreshChosenFilters_();
    }
    else
    {
        // (Only a description may have changed.)
        updateFilterMenus_();
        updateFilterToggle_();
    }
}

void FreeDVReporterDialog::showFilterMenu_()
{
    // The folder's read again, for files added, changed or removed outside
    // FreeDV, e.g. a filter downloaded straight into it.
    reloadFilters_();

    // Each time one's ticked or unticked, the menu's shown again (as it
    // stands then), until it's closed without choosing one: a menu closes
    // when an item's chosen. (The choice is handled before ShowPopupMenu()
    // returns.)
    for (bool again = true; again;)
    {
        again = false;
        wxMenu menu;
        bool showExamples = wxGetApp().appConfiguration.reportingConfiguration.freedvReporterShowExampleFilters;
        for (auto& filter : filterStore_->getFilters())
        {
            // (Those chosen are listed whatever they are, so that it's always
            // clear which they are.)
            bool isChosen = findChosen_(filter.name) != chosenFilters_.end();
            if (filter.example && !showExamples && !isChosen) continue;

            wxString text = filter.name;
            if (!filter.description.IsEmpty()) text += wxString::FromUTF8("  \xe2\x80\x93  ") + filter.description;
            text.Replace("\t", " ");

            // Several can be ticked: a station's listed if it matches them all.
            auto item = menu.AppendCheckItem(wxID_ANY, wxControl::EscapeMnemonics(text));
            item->Check(isChosen);
            menu.Bind(wxEVT_MENU, [this, &again, name = filter.name](wxCommandEvent&) {
                // (Opened again afterwards, so that several can be ticked
                // in turn.)
                again = true;
                // A ticked one's unticked, and the rest stay as they were (with
                // none left, they're off). An unticked one's added, and turns
                // them all on.
                auto chosen = findChosen_(name);
                if (chosen == chosenFilters_.end())
                {
                    addFilter_(name);
                    return;
                }
                ChosenFilters rest = chosenFilters_;
                rest.erase(rest.begin() + (chosen - chosenFilters_.begin()));
                useFilters_(rest, chosenFilterOn_);
            }, item->GetId());
        }

        if (menu.GetMenuItemCount() == 0)
        {
            menu.Append(wxID_ANY, _("(no saved filters)"))->Enable(false);
        }
        else if (chosenFilters_.size() >= 2)
        {
            menu.AppendSeparator();
            auto clear = menu.Append(wxID_ANY, _("Untick all"));
            // (Opened again too: unticking them all is likely to be to
            // start another stack.)
            menu.Bind(wxEVT_MENU, [this, &again](wxCommandEvent&) {
                again = true;
                useFilter_(wxString(), false);
            }, clear->GetId());
        }

        // Files in the folder that can't be used, so that one that's been put
        // there doesn't just seem to be missing. (Why is in the log.)
        auto& unusable = filterStore_->getUnusableFiles();
        if (!unusable.empty()) menu.AppendSeparator();
        for (auto& path : unusable)
        {
            // TRANSLATORS: %s is a file's name, e.g. "Yagis.fdvfilter".
            wxString text = wxString::Format(_("Can't use: %s"), wxFileName(path).GetFullName());
            menu.Append(wxID_ANY, wxControl::EscapeMnemonics(text))->Enable(false);
        }

        // Below the button, not under the pointer: there, with a right-click on
        // X11, GTK closed the menu without choosing the item that was clicked.
        // The button's tooltip is off meanwhile: GTK still counts the pointer
        // as over the button, so showed it on top of the menu.
        m_filterToggle->UnsetToolTip();
        ShowPopupMenu(m_filterToggle, &menu, BelowButtonMenuPosition(m_filterToggle));
        updateFilterToggle_();
    }
}

void FreeDVReporterDialog::setQuickFilterOn_(bool on)
{
    FreeDVReporterDataModel* model = static_cast<FreeDVReporterDataModel*>(spotsDataModel_.get());

    // (Turning on a Saved Filter that conflicts clears the Quick Filter, so
    // this is only a safeguard.)
    if (on && ReporterFilter::Conflict(activeSavedFilterConditions_(), model->getQuickFilterConditions()))
    {
        wxMessageBox(_("Your Quick Filter conflicts and can't be applied."), _("Quick Filter"),
                     wxOK | wxICON_WARNING, this);
        on = false;
    }

    model->setQuickFilterOn(on);
    storeQuickFilter_();
    updateColumnFilterIndicators_();
    updateFilterMenus_();
    updateFilterToggle_();
    model->refreshAllRows();
}

void FreeDVReporterDialog::updateFilterMenus_()
{
    if (saveFilterMenuItem_ == nullptr) return;

    // While a filter's being edited, nothing else can change the filters'
    // files under it.
    fillFilterSubmenus_();
    bool any = !filterSubmenuNames_.empty();
    bool editing = filterEditor_ != nullptr;
    newFilterMenuItem_->Enable(!editing);
    saveFilterMenuItem_->Enable(canSaveFilter_());
    importFilterMenuItem_->Enable(!editing);
    restoreExamplesMenuItem_->Enable(!editing);
    editFilterMenuItem_->Enable(any && !editing);
    deleteFilterMenuItem_->Enable(any && !editing);
    exportFilterMenuItem_->Enable(any);

    // (The SF button's tooltip says how to make one when there are none.)
    updateFilterToggle_();
}

void FreeDVReporterDialog::fillFilterSubmenus_()
{
    if (editFilterMenu_ == nullptr) return;

    // Those chosen first, ticked, in their order; then the rest, as the
    // Filter button's menu lists them.
    bool showExamples = wxGetApp().appConfiguration.reportingConfiguration.freedvReporterShowExampleFilters;
    std::vector<wxString> rest;
    for (auto& filter : filterStore_->getFilters())
    {
        if (findChosen_(filter.name) != chosenFilters_.end()) continue;
        if (filter.example && !showExamples) continue;
        rest.push_back(filter.name);
    }

    filterSubmenuNames_.clear();
    for (auto menu : {editFilterMenu_, deleteFilterMenu_})
    {
        while (menu->GetMenuItemCount() > 0) menu->Destroy(menu->FindItemByPosition(0));
        for (auto& chosen : chosenFilters_)
        {
            auto item = menu->AppendCheckItem(wxID_ANY, wxControl::EscapeMnemonics(chosen.name));
            item->Check(true);
            filterSubmenuNames_[item->GetId()] = chosen.name;
        }
        if (!chosenFilters_.empty() && !rest.empty()) menu->AppendSeparator();
        for (auto& name : rest)
        {
            auto item = menu->Append(wxID_ANY, wxControl::EscapeMnemonics(name));
            filterSubmenuNames_[item->GetId()] = name;
        }
    }
}

void FreeDVReporterDialog::updateFilterToggle_()
{
    if (m_filterToggle == nullptr) return;

    const wxColour AMBER(255, 191, 0);
    FreeDVReporterDataModel* model = static_cast<FreeDVReporterDataModel*>(spotsDataModel_.get());
    auto& quickFilter = model->getQuickFilterConditions();

    // (It's never disabled: with none chosen, it's where to choose one.)
    m_filterToggle->SetValue(chosenFilterOn_);
    m_filterToggle->SetBackgroundColour(chosenFilterOn_ ? AMBER : wxNullColour);
    m_filterToggle->SetForegroundColour(chosenFilterOn_ ? *wxBLACK : wxNullColour);

    bool isChosen = !chosenFilters_.empty();
    if (filterIconBlue_ != isChosen)
    {
        // (Set only when it changes: on GTK, setting it redraws the button.)
        filterIconBlue_ = isChosen;
        m_filterToggle->SetBitmap(filterIcon(filterIconBlue_ ? FunnelFill::BLUE : FunnelFill::NONE, true));
    }

    wxString tip;
    if (isChosen)
    {
        auto only = chosenFilters_.size() == 1 ? filterStore_->find(chosenFilters_[0].name) : nullptr;
        if (only != nullptr)
        {
            // TRANSLATORS: %s is the filter's name, e.g. "DX".
            tip = wxString::Format(_("Saved Filter: %s"), only->name);
            if (!only->description.IsEmpty()) tip += " (" + only->description + ")";
        }
        else
        {
            // TRANSLATORS: %s is the filters' names, e.g. "Near" + "NoRX".
            tip = wxString::Format(_("Saved Filters: %s (a station must match all of them)"), chosenNames_());
        }
        for (auto& chosen : chosenFilters_)
        {
            if (only != nullptr) break;
            auto filter = filterStore_->find(chosen.name);
            wxString line = chosen.name;
            if (filter != nullptr && !filter->description.IsEmpty())
            {
                line += (line.IsEmpty() ? "" : ": ") + filter->description;
            }
            if (!chosen.dropped.empty())
            {
                wxString fields;
                for (auto field : chosen.dropped)
                {
                    if (!fields.IsEmpty()) fields += ", ";
                    fields += field == ReporterFilter::Field::IDLE ? wxString(_("Idle"))
                                                                    : wxGetTranslation(ReporterFilter::FieldLabel(field));
                }
                // TRANSLATORS: %s is one or more columns, e.g. "Distance".
                line += (line.IsEmpty() ? "" : " ") + wxString::Format(_("(not using its %s: conflicts)"), fields);
            }
            tip += "\n" + wxString::FromUTF8("\xe2\x80\xa2 ") + line;
        }
        tip += "\n\n";
        tip += _("Right-click: choose a Saved Filter");
        tip += "\n";
        tip += _("Click: Saved Filter on/off (amber = on)");
    }
    else
    {
        // With none to choose from (as when the examples are hidden or
        // deleted), how to make one.
        bool showExamples = wxGetApp().appConfiguration.reportingConfiguration.freedvReporterShowExampleFilters;
        bool anyListed = false;
        bool anyHidden = false;
        for (auto& filter : filterStore_->getFilters())
        {
            if (filter.example && !showExamples) anyHidden = true;
            else anyListed = true;
        }
        if (anyListed)
        {
            tip = _("Saved Filter: none (click or right-click to choose one)");
        }
        else
        {
            wxString bullet = "\n" + wxString::FromUTF8("\xe2\x80\xa2 ");
            tip = _("Saved Filter: none saved yet");
            tip += "\n\n";
            tip += _("To make one:");
            tip += bullet + _("Manage Filters->New...");
            tip += bullet + _("or right-click a column heading to set a Quick Filter, then Manage Filters->Save filter as...");
            if (anyHidden) tip += bullet + _("or Manage Filters->Show example filters, to use the examples");
        }
    }
    // (Set only when it changes: on GTK, setting it can show it again.)
    if (m_filterToggle->GetToolTipText() != tip) m_filterToggle->SetToolTip(tip);
    m_filterToggle->Refresh();

    if (m_quickFilterToggle == nullptr) return;

    // Amber when on, as SF is. Off, its funnel stays amber while there's a
    // Quick Filter to turn back on; with none, it's grey.
    bool quickOn = !quickFilter.empty() && model->isQuickFilterOn();
    // (Never disabled: on macOS, a disabled button shows no tooltip, and
    // with none its tooltip says how to make one.)
    if (quickFilterIconAmber_ != !quickFilter.empty())
    {
        // (Set only when it changes: on GTK, setting it redraws the button.)
        quickFilterIconAmber_ = !quickFilter.empty();
        m_quickFilterToggle->SetBitmap(filterIcon(quickFilterIconAmber_ ? FunnelFill::AMBER : FunnelFill::GREY));
    }
    m_quickFilterToggle->SetValue(quickOn);
    m_quickFilterToggle->SetBackgroundColour(quickOn ? AMBER : wxNullColour);
    m_quickFilterToggle->SetForegroundColour(quickOn ? *wxBLACK : wxNullColour);

    wxString quickTip;
    if (quickFilter.empty())
    {
        quickTip = _("Quick Filter: none (right-click a column heading to set one)");
    }
    else
    {
        wxString columns;
        for (int col = 0; col < NUM_COLS; col++)
        {
            auto field = (ReporterFilter::Field)col;
            if (std::none_of(quickFilter.begin(), quickFilter.end(),
                             [field](ReporterFilter::Condition const& c) {
                                 return ReporterFilter::ColumnOf(c.field) == field;
                             })) continue;
            if (!columns.IsEmpty()) columns += ", ";
            columns += wxGetTranslation(ReporterFilter::FieldLabel(field));
        }
        // TRANSLATORS: %s is the columns it's made from, e.g. "Distance, Message".
        quickTip = wxString::Format(_("Quick Filter: %s"), columns);
        quickTip += "\n\n";
        quickTip += _("Right-click a column heading: change the Quick Filter");
        quickTip += "\n";
        quickTip += _("Click: Quick Filter on/off (amber = on)");
    }
    if (m_quickFilterToggle->GetToolTipText() != quickTip) m_quickFilterToggle->SetToolTip(quickTip);
    m_quickFilterToggle->Refresh();
}

void FreeDVReporterDialog::OnFilterContextMenu(wxContextMenuEvent&)
{
    showFilterMenu_();
}

void FreeDVReporterDialog::OnFilterToggle(wxCommandEvent&)
{
    if (chosenFilters_.empty())
    {
        // There's none to turn on, so offer them instead.
        updateFilterToggle_();
        showFilterMenu_();
    }
    else if (m_filterToggle->GetValue())
    {
        turnOnFilters_(ChosenFilters(chosenFilters_));
    }
    else
    {
        useFilters_(ChosenFilters(chosenFilters_), false);
    }
}

void FreeDVReporterDialog::OnQuickFilterToggle(wxCommandEvent&)
{
    // With no Quick Filter, there's nothing to turn on: it stays off.
    FreeDVReporterDataModel* model = static_cast<FreeDVReporterDataModel*>(spotsDataModel_.get());
    if (model->getQuickFilterConditions().empty())
    {
        m_quickFilterToggle->SetValue(false);
        return;
    }
    setQuickFilterOn_(m_quickFilterToggle->GetValue());
}

void FreeDVReporterDialog::OnNewFilter(wxCommandEvent&)
{
    editFilter_({});
}

bool FreeDVReporterDialog::canSaveFilter_()
{
    // What's saved is what the list shows, so not a Quick Filter that's off:
    // a Quick Filter on top of any Saved Filters, or several Saved Filters.
    FreeDVReporterDataModel* model = static_cast<FreeDVReporterDataModel*>(spotsDataModel_.get());
    bool quick = model->isQuickFilterOn() && !model->getQuickFilterConditions().empty();
    bool several = chosenFilterOn_ && chosenFilters_.size() >= 2;
    return filterEditor_ == nullptr && (quick || several);
}

void FreeDVReporterDialog::OnSaveFilterAs(wxCommandEvent&)
{
    if (!canSaveFilter_()) return;

    FreeDVReporterDataModel* model = static_cast<FreeDVReporterDataModel*>(spotsDataModel_.get());
    ReporterFilter::Conditions quickFilter;
    if (model->isQuickFilterOn()) quickFilter = model->getQuickFilterConditions();
    ReporterFilter::NamedSet filter;
    filter.conditions = ReporterFilter::Combine(activeSavedFilterConditions_(), quickFilter);
    editFilter_(filter, quickFilter, true);
}

void FreeDVReporterDialog::editSavedFilter_(wxString const& name)
{
    auto filter = filterStore_->find(name);
    if (filter != nullptr) editFilter_(ReporterFilter::NamedSet(*filter));
}

void FreeDVReporterDialog::editFilter_(ReporterFilter::NamedSet const& filter,
                                       ReporterFilter::Conditions const& fromQuickFilter, bool fromListed)
{
    if (filterEditor_ != nullptr)
    {
        filterEditor_->Raise();
        return;
    }

    FreeDVReporterDataModel* model = static_cast<FreeDVReporterDataModel*>(spotsDataModel_.get());
    auto& config = wxGetApp().appConfiguration.reportingConfiguration;

    ReporterFilterEditor::Callbacks callbacks;
    callbacks.folder = filterStore_->getFolder();
    callbacks.countShown = [model](ReporterFilter::Conditions const& conditions) {
        return model->countShownWith(conditions);
    };
    callbacks.currentValues = [model](ReporterFilter::Field field) {
        return model->currentValues(field);
    };
    callbacks.isNameTaken = [this](wxString const& name) {
        return filterStore_->isNameTaken(name);
    };
    // (One opened from Manage Filters > Edit, rather than made new; and the
    // name it was last saved under.)
    bool fromEdit = !filter.name.IsEmpty() && !fromListed;
    auto current = std::make_shared<wxString>(fromEdit ? filter.name : wxString());
    callbacks.save = [this, model, fromQuickFilter, fromListed, fromEdit, current](ReporterFilterEditor& editor,
                                                                                    wxString const& replacing) {
        auto edited = editor.getFilter();
        if (!filterStore_->save(edited, replacing))
        {
            wxMessageBox(wxString::Format(_("Couldn't save the filter in %s."), filterStore_->getFolder()),
                         _("Save Filter"), wxOK | wxICON_ERROR, &editor);
            return false;
        }
        bool asNew = replacing.IsEmpty();
        wxString was = asNew ? *current : replacing;
        *current = edited.name;

        if (fromListed && (fromQuickFilter.empty() || model->getQuickFilterConditions() == fromQuickFilter))
        {
            // It was made from what the list was filtered by, so takes over
            // from that: it's the only Saved Filter chosen, and the Quick
            // Filter it was made from is cleared.
            useFilter_(edited.name, true);
            if (!fromQuickFilter.empty()) setQuickFilter_({});
            return true;
        }

        auto stacked = was.IsEmpty() ? chosenFilters_.end() : findChosen_(was);
        if (stacked != chosenFilters_.end())
        {
            // One of those chosen was edited: it stays chosen, in its place
            // among the others (a copy saved as new takes the original's
            // place). What was left out for conflicts stays left out; only
            // a conflict that's new is asked about, and if that's cancelled
            // it's no longer chosen.
            size_t at = stacked - chosenFilters_.begin();
            ChosenFilters filters = chosenFilters_;
            filters[at].name = edited.name;
            ReporterFilter::Conditions all;
            for (auto& chosen : filters)
            {
                auto conditions = conditionsOf_(chosen);
                all.insert(all.end(), conditions.begin(), conditions.end());
            }
            if (!ReporterFilter::CanMatch(all))
            {
                ChosenFilters others = chosenFilters_;
                others.erase(others.begin() + at);
                if (!stackFilter_(edited.name, others, filters, &editor, at))
                {
                    if (asNew) refreshChosenFilters_();
                    else useFilters_(others, chosenFilterOn_);
                    return true;
                }
            }

            // They're turned on, unless they conflict with the Quick Filter
            // in use and that's to be kept: then an edit's chosen but off,
            // and a copy isn't used.
            bool on = true;
            bool clearQuickFilter = false;
            if (conflictsWithQuickFilter_(conditionsOf_(checkChosenFilters_(filters))))
            {
                wxMessageDialog question(&editor,
                    wxString::Format(_("\"%s\" has been saved, but it conflicts with your Quick Filter."), edited.name),
                    _("Save Filter"), wxYES_NO | wxICON_QUESTION);
                question.SetYesNoLabels(_("Keep Quick Filter"), _("Use Saved Filter"));
                on = clearQuickFilter = ShowMessageDialog(question) == wxID_NO;
            }
            if (on || !asNew) useFilters_(filters, on);
            else refreshChosenFilters_();
            if (clearQuickFilter) setQuickFilter_({});
            return true;
        }
        if (fromEdit || !asNew)
        {
            // One that isn't chosen was edited (or saved as new): what's
            // chosen stays as it was.
            refreshChosenFilters_();
            return true;
        }

        // A new one's turned on in place of those chosen, unless it conflicts
        // with the Quick Filter in use and that's to be kept.
        bool turnOn = true;
        bool clearQuickFilter = false;
        if (conflictsWithQuickFilter_(edited.conditions))
        {
            wxMessageDialog question(&editor,
                wxString::Format(_("\"%s\" has been saved, but it conflicts with your Quick Filter."), edited.name),
                _("Save Filter"), wxYES_NO | wxICON_QUESTION);
            question.SetYesNoLabels(_("Keep Quick Filter"), _("Use Saved Filter"));
            turnOn = clearQuickFilter = ShowMessageDialog(question) == wxID_NO;
        }

        if (turnOn) useFilter_(edited.name, true);
        else refreshChosenFilters_();
        if (clearQuickFilter) setQuickFilter_({});
        return true;
    };

    callbacks.closed = [this]() {
        filterEditor_ = nullptr;
        updateFilterMenus_();
    };

    // Not modal, so that the rest of FreeDV can be used meanwhile: on air,
    // the Time-Out Timer's warning has to be answerable.
    filterEditor_ = new ReporterFilterEditor(this, filter, config.useMetricDistances, config.reportingFrequencyAsKhz,
                                             config.freedvReporterMaxIdleMinutes, callbacks);
    updateFilterMenus_();
    filterEditor_->Show();
}

void FreeDVReporterDialog::closeFilterEditor_()
{
    if (filterEditor_ != nullptr) filterEditor_->Close();
}

void FreeDVReporterDialog::deleteSavedFilter_(wxString const& name)
{
    if (filterEditor_ != nullptr) return;
    if (wxMessageBox(wxString::Format(_("Delete the filter \"%s\"?"), name), _("Delete Filter"),
                     wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION, this) != wxYES) return;

    if (!filterStore_->remove(name))
    {
        wxMessageBox(wxString::Format(_("Couldn't delete the filter from %s."), filterStore_->getFolder()),
                     _("Delete Filter"), wxOK | wxICON_ERROR, this);
    }
    // (If it was chosen, it's no longer, and what the others left out for
    // it is used again.)
    refreshChosenFilters_();
}

wxString FreeDVReporterDialog::filterShareFolder_()
{
    // Where filters were last imported from or exported to, else
    // FreeDV_Filters in Documents (made when first exported to). (Without a
    // folder of its own, the AppImage offered one that can't be written to.)
    wxString folder = wxGetApp().appConfiguration.reportingConfiguration.freedvReporterFilterShareFolder;
    if (folder.IsEmpty() || !wxDirExists(folder))
    {
        folder = wxFileName(wxStandardPaths::Get().GetDocumentsDir(), "FreeDV_Filters").GetFullPath();
    }
    return folder;
}

namespace
{

wxString filterFilesWildcard()
{
    return _("FreeDV Reporter filters (*.fdvfilter)|*.fdvfilter|All files (*)|*");
}

// Export and Import: the filters folder, with a button to change it, and a
// checkbox for each filter to go into it or that's in it. (Checkboxes, so
// that a test script can tick them.) A file chooser is needed only to change
// the folder, or (Import) for files somewhere else: on some systems those
// are hard to follow.
class FilterFilesDialog : public wxDialog
{
public:
    struct Entry
    {
        wxString key;   // the filter's name (Export) or the file's path (Import)
        wxString label;
        bool ticked = false;
        bool enabled = true;
    };
    using Lister = std::function<std::vector<Entry>(wxString const& folder)>;

    // name: the dialog's, and the start of its controls' names. lister
    // gives what's listed; if listFollowsFolder, again when the folder's
    // changed. With browse, files elsewhere can be chosen instead.
    FilterFilesDialog(wxWindow* parent, wxString const& title, wxString const& name, wxString const& intro,
                      wxString const& okLabel, wxString const& emptyText, wxString const& folder, Lister lister,
                      bool listFollowsFolder, bool browse)
        : wxDialog(parent, wxID_ANY, title, wxDefaultPosition, wxDefaultSize,
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER, name)
        , name_(name)
        , emptyText_(emptyText)
        , folder_(folder)
        , lister_(std::move(lister))
        , listFollowsFolder_(listFollowsFolder)
    {
        auto sizer = new wxBoxSizer(wxVERTICAL);
        int gap = FromDIP(10);

        auto folderRow = new wxBoxSizer(wxHORIZONTAL);
        folderRow->Add(new wxStaticText(this, wxID_ANY, _("Folder:")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT,
                       FromDIP(5));
        folderText_ = new wxTextCtrl(this, wxID_ANY, folder_, wxDefaultPosition, wxDefaultSize, wxTE_READONLY,
                                     wxDefaultValidator, name_ + ".folder");
        folderRow->Add(folderText_, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
        auto change = new wxButton(this, wxID_ANY, _("Change folder..."), wxDefaultPosition, wxDefaultSize, 0,
                                   wxDefaultValidator, name_ + ".btnFolder");
        change->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { changeFolder_(); });
        folderRow->Add(change, 0, wxALIGN_CENTER_VERTICAL);
        sizer->Add(folderRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, gap);

        sizer->Add(new wxStaticText(this, wxID_ANY, intro), 0, wxLEFT | wxRIGHT | wxTOP, gap);
        list_ = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxBORDER_THEME);
        list_->SetSizer(new wxBoxSizer(wxVERTICAL));
        list_->SetScrollRate(0, FromDIP(10));
        sizer->Add(list_, 1, wxEXPAND | wxALL, gap);

        auto buttons = new wxBoxSizer(wxHORIZONTAL);
        auto all = new wxButton(this, wxID_ANY, _("All"), wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator,
                                name_ + ".btnAll");
        auto none = new wxButton(this, wxID_ANY, _("None"), wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator,
                                 name_ + ".btnNone");
        all->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { setAll_(true); });
        none->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { setAll_(false); });
        buttons->Add(all, 0, wxRIGHT, FromDIP(5));
        buttons->Add(none, 0);
        buttons->AddStretchSpacer();
        if (browse)
        {
            auto other = new wxButton(this, wxID_ANY, _("Browse..."), wxDefaultPosition, wxDefaultSize, 0,
                                      wxDefaultValidator, name_ + ".btnBrowse");
            other->SetToolTip(_("Choose files in another folder"));
            other->Bind(wxEVT_BUTTON, [this, title](wxCommandEvent&) { browse_(title); });
            buttons->Add(other, 0, wxRIGHT, gap);
        }
        ok_ = new wxButton(this, wxID_OK, okLabel, wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator,
                           name_ + ".btnOK");
        buttons->Add(ok_, 0, wxRIGHT, FromDIP(5));
        buttons->Add(new wxButton(this, wxID_CANCEL, _("Cancel"), wxDefaultPosition, wxDefaultSize, 0,
                                  wxDefaultValidator, name_ + ".btnCancel"), 0);
        sizer->Add(buttons, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, gap);

        fillList_(lister_(folder_));
        SetSizerAndFit(sizer);
        SetMinSize(GetSize());
        ok_->SetDefault();
        CentreOnParent();
    }

    wxString getFolder() const { return folder_; }

    // Those ticked, or the files chosen with Browse... .
    wxArrayString getChosen() const
    {
        if (!browsed_.IsEmpty()) return browsed_;
        wxArrayString chosen;
        for (size_t index = 0; index < boxes_.size(); index++)
        {
            if (boxes_[index]->IsEnabled() && boxes_[index]->GetValue()) chosen.Add(entries_[index].key);
        }
        return chosen;
    }

private:
    wxString name_;
    wxString emptyText_;
    wxString folder_;
    Lister lister_;
    bool listFollowsFolder_;
    std::vector<Entry> entries_;
    std::vector<wxCheckBox*> boxes_;
    wxTextCtrl* folderText_ = nullptr;
    wxScrolledWindow* list_ = nullptr;
    wxButton* ok_ = nullptr;
    wxArrayString browsed_;

    void fillList_(std::vector<Entry> const& entries)
    {
        entries_ = entries;
        boxes_.clear();
        list_->DestroyChildren();
        auto listSizer = list_->GetSizer();
        listSizer->Clear();
        for (size_t index = 0; index < entries_.size(); index++)
        {
            auto box = new wxCheckBox(list_, wxID_ANY, wxControl::EscapeMnemonics(entries_[index].label),
                                      wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator,
                                      wxString::Format("%s.filter%d", name_, (int)index));
            box->SetValue(entries_[index].ticked && entries_[index].enabled);
            box->Enable(entries_[index].enabled);
            box->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) { update_(); });
            listSizer->Add(box, 0, wxALL, FromDIP(4));
            boxes_.push_back(box);
        }
        if (entries_.empty())
        {
            listSizer->Add(new wxStaticText(list_, wxID_ANY, emptyText_, wxDefaultPosition, wxDefaultSize, 0,
                                            name_ + ".empty"), 0, wxALL, FromDIP(8));
        }
        wxSize wanted = listSizer->GetMinSize();
        list_->SetMinSize(wxSize(std::max(wanted.x + FromDIP(30), FromDIP(420)),
                                 std::max(std::min(wanted.y + FromDIP(4), FromDIP(320)), FromDIP(100))));
        list_->FitInside();
        Layout();
        update_();
    }

    void setAll_(bool value)
    {
        for (auto box : boxes_)
        {
            if (box->IsEnabled()) box->SetValue(value);
        }
        update_();
    }

    void update_() { ok_->Enable(!getChosen().IsEmpty()); }

    void changeFolder_()
    {
        // (A folder that's not been made yet can't be started in.)
        wxString start = wxDirExists(folder_) ? folder_ : wxFileName(folder_).GetPath();
        wxDirDialog dialog(this, _("Filters folder"), start, wxDD_DEFAULT_STYLE);
        wxString folder;
        if (ShowPathDialog(dialog, folder) == wxID_CANCEL || folder.IsEmpty()) return;
        folder_ = folder;
        folderText_->SetValue(folder_);
        if (listFollowsFolder_) fillList_(lister_(folder_));
    }

    void browse_(wxString const& title)
    {
        wxFileDialog dialog(this, title, wxDirExists(folder_) ? folder_ : wxString(), wxEmptyString,
                            filterFilesWildcard(), wxFD_OPEN | wxFD_FILE_MUST_EXIST | wxFD_MULTIPLE);
        wxArrayString paths;
        if (ShowPathsDialog(dialog, paths) == wxID_CANCEL || paths.IsEmpty()) return;
        browsed_ = paths;
        EndModal(wxID_OK);
    }
};

} // namespace

void FreeDVReporterDialog::OnImportFilter(wxCommandEvent&)
{
    // The files in the folder, those that would add a filter ticked; those
    // that can't be used say why.
    auto lister = [this](wxString const& folder) {
        std::vector<FilterFilesDialog::Entry> entries;
        wxArrayString files;
        if (wxDirExists(folder))
        {
            wxDir::GetAllFiles(folder, &files, wxString("*.") + ReporterFilterStore::FILE_EXTENSION, wxDIR_FILES);
        }
        files.Sort([](wxString const& a, wxString const& b) { return a.CmpNoCase(b); });
        for (auto& path : files)
        {
            FilterFilesDialog::Entry entry;
            entry.key = path;
            ReporterFilter::NamedSet filter;
            wxString problem;
            if (ReporterFilterStore::Read(path, filter, problem))
            {
                entry.label = filter.name;
                if (!filter.description.IsEmpty())
                {
                    entry.label += wxString::FromUTF8("  \xe2\x80\x93  ") + filter.description;
                }
                entry.label.Replace("\t", " ");
                bool taken = filterStore_->isNameTaken(filter.name);
                if (taken) entry.label += "  " + wxString(_("(you have one by this name)"));
                entry.ticked = !taken;
            }
            else
            {
                // (The folder's shown already.)
                wxString file = wxFileName(path).GetFullName();
                problem.Replace(path, file);
                entry.label = problem.StartsWith(file) ? problem : file + ": " + problem;
                entry.enabled = false;
            }
            entries.push_back(entry);
        }
        return entries;
    };

    FilterFilesDialog dialog(this, _("Import Filters"), "importFilters", _("Filter files to import:"),
                             _("Import"),
                             _("There are no filter files (.fdvfilter) in this folder.\n"
                               "Change the folder, or use Browse... for files elsewhere."),
                             filterShareFolder_(), lister, true, true);
    if (dialog.ShowModal() != wxID_OK) return;
    wxArrayString paths = dialog.getChosen();
    if (paths.IsEmpty()) return;
    wxGetApp().appConfiguration.reportingConfiguration.freedvReporterFilterShareFolder = dialog.getFolder();
    importFilterFiles_(paths);
}

void FreeDVReporterDialog::importFilterFiles_(wxArrayString const& paths)
{
    const wxString TITLE = _("Import Filter");
    if (paths.size() == 1)
    {
        wxString problem;
        bool cancelled = false;
        wxString name = importFilterFile_(paths[0], false, problem, cancelled);
        if (!problem.IsEmpty())
        {
            wxMessageBox(problem, TITLE, wxOK | wxICON_ERROR, this);
        }
        else if (!name.IsEmpty())
        {
            // (Said, as the file chosen was somewhere else.)
            // TRANSLATORS: the filter's name, then the Saved Filters folder.
            wxMessageBox(wxString::Format(_("Imported \"%s\" into your Saved Filters, in %s."), name,
                                          filterStore_->getFolder()),
                         TITLE, wxOK | wxICON_INFORMATION, this);
        }
        return;
    }

    // Several: what happened to them all is said once, at the end.
    int imported = 0;
    wxString notImported;
    for (auto& path : paths)
    {
        wxString problem;
        bool cancelled = false;
        wxString name = importFilterFile_(path, true, problem, cancelled);
        if (!name.IsEmpty())
        {
            imported++;
            continue;
        }
        notImported += "\n" + wxFileName(path).GetFullName() + ": " + (problem.IsEmpty() ? _("skipped") : problem);
        if (cancelled) break;
    }
    // TRANSLATORS: how many filters, then the Saved Filters folder.
    wxString message = wxString::Format(wxPLURAL("Imported %d filter into your Saved Filters, in %s.",
                                                 "Imported %d filters into your Saved Filters, in %s.", imported),
                                        imported, filterStore_->getFolder());
    if (!notImported.IsEmpty()) message += "\n\n" + wxString(_("Not imported:")) + notImported;
    wxMessageBox(message, TITLE, wxOK | (notImported.IsEmpty() ? wxICON_INFORMATION : wxICON_WARNING), this);
}

wxString FreeDVReporterDialog::importFilterFile_(wxString const& path, bool several, wxString& problem,
                                                 bool& cancelled)
{
    const wxString TITLE = _("Import Filter");
    ReporterFilter::NamedSet filter;
    if (!ReporterFilterStore::Read(path, filter, problem)) return wxString();
    problem.Clear();
    filter.example = false;

    // A name that's in use can be overwritten, or another given; one that
    // can't be used here has to be changed. With several, one can be
    // skipped instead.
    wxString replacing;
    while (true)
    {
        wxString nameProblem = ReporterFilterStore::NameProblem(filter.name);
        if (nameProblem.IsEmpty())
        {
            if (!filterStore_->isNameTaken(filter.name)) break;

            wxMessageDialog question(this,
                wxString::Format(_("There's already a filter called \"%s\". Overwrite it, or give this one another name?"),
                                 filter.name),
                TITLE, wxYES_NO | wxCANCEL | wxNO_DEFAULT | wxICON_QUESTION);
            if (several) question.SetYesNoCancelLabels(_("Overwrite"), _("Rename..."), _("Skip"));
            else question.SetYesNoLabels(_("Overwrite"), _("Rename..."));
            int answer = ShowMessageDialog(question);
            if (answer == wxID_CANCEL) return wxString();
            if (answer == wxID_YES)
            {
                replacing = filter.name;
                break;
            }
            nameProblem = _("Another name for this filter:");
        }

        wxTextEntryDialog entry(this, nameProblem, TITLE, filter.name);
        if (entry.ShowModal() != wxID_OK) return wxString();
        filter.name = entry.GetValue().Strip(wxString::both);
    }

    // (What's overwritten may differ in the case of its name.)
    auto chosen = replacing.IsEmpty() ? chosenFilters_.end() : findChosen_(replacing);
    bool isChosen = chosen != chosenFilters_.end();
    if (!filterStore_->save(filter, isChosen ? chosen->name : replacing))
    {
        problem = wxString::Format(_("Couldn't save the filter in %s."), filterStore_->getFolder());
        cancelled = true;
        return wxString();
    }

    // One of those chosen was replaced: they're checked again, as it may
    // conflict with the others now.
    if (isChosen)
    {
        chosen->name = filter.name;
        if (chosenFilterOn_) turnOnFilters_(ChosenFilters(chosenFilters_));
        else refreshChosenFilters_();
    }
    else
    {
        updateFilterMenus_();
    }
    return filter.name;
}

void FreeDVReporterDialog::OnExportFilters(wxCommandEvent&)
{
    const wxString TITLE = _("Export Filters");

    // Those listed are as in the menus: those chosen, ticked, then the rest.
    // (Ticking them here is only to export them: it doesn't matter whether
    // they conflict.)
    bool showExamples = wxGetApp().appConfiguration.reportingConfiguration.freedvReporterShowExampleFilters;
    std::vector<FilterFilesDialog::Entry> entries;
    auto add = [&](ReporterFilter::NamedSet const& filter, bool isChosen) {
        FilterFilesDialog::Entry entry;
        entry.key = filter.name;
        entry.label = filter.name;
        if (!filter.description.IsEmpty()) entry.label += wxString::FromUTF8("  \xe2\x80\x93  ") + filter.description;
        entry.label.Replace("\t", " ");
        entry.ticked = isChosen;
        entries.push_back(entry);
    };
    for (auto& chosen : chosenFilters_)
    {
        auto filter = filterStore_->find(chosen.name);
        if (filter != nullptr) add(*filter, true);
    }
    for (auto& filter : filterStore_->getFilters())
    {
        if (findChosen_(filter.name) != chosenFilters_.end()) continue;
        if (filter.example && !showExamples) continue;
        add(filter, false);
    }
    if (entries.empty()) return;

    FilterFilesDialog dialog(this, TITLE, "exportFilters", _("Filters to export, each to its own file:"),
                             _("Export"), wxEmptyString, filterShareFolder_(),
                             [entries](wxString const&) { return entries; }, false, false);
    if (dialog.ShowModal() != wxID_OK) return;
    wxArrayString names = dialog.getChosen();
    if (names.IsEmpty()) return;
    wxString folder = dialog.getFolder();
    wxGetApp().appConfiguration.reportingConfiguration.freedvReporterFilterShareFolder = folder;

    // (The first time, FreeDV_Filters is made.)
    if (!wxDirExists(folder) && !wxFileName::Mkdir(folder, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL))
    {
        wxMessageBox(wxString::Format(_("Couldn't make the folder %s."), folder), TITLE, wxOK | wxICON_ERROR, this);
        return;
    }

    // Files that are there already are replaced only if that's wanted.
    auto pathFor = [&folder](wxString const& name) {
        return wxFileName(folder, name + "." + ReporterFilterStore::FILE_EXTENSION).GetFullPath();
    };
    wxString existing;
    for (auto& name : names)
    {
        if (wxFileExists(pathFor(name))) existing += "\n" + wxFileName(pathFor(name)).GetFullName();
    }
    bool replace = true;
    if (!existing.IsEmpty())
    {
        wxMessageDialog question(this,
            wxString::Format(_("These are already in %s:"), folder) + existing,
            TITLE, wxYES_NO | wxCANCEL | wxICON_QUESTION);
        question.SetYesNoCancelLabels(_("Replace them"), _("Skip them"), _("Cancel"));
        int answer = ShowMessageDialog(question);
        if (answer == wxID_CANCEL) return;
        replace = answer == wxID_YES;
    }

    int written = 0;
    wxString failed;
    for (auto& name : names)
    {
        wxString path = pathFor(name);
        if (!replace && wxFileExists(path)) continue;
        auto filter = filterStore_->find(name);
        if (filter == nullptr) continue;
        ReporterFilter::NamedSet copy = *filter;
        copy.example = false;
        if (ReporterFilterStore::Write(path, copy)) written++;
        else failed += "\n" + wxFileName(path).GetFullName();
    }

    // TRANSLATORS: how many filters, then a folder.
    wxString message = wxString::Format(wxPLURAL("Exported %d filter to %s.", "Exported %d filters to %s.", written),
                                        written, folder);
    if (!failed.IsEmpty()) message += "\n\n" + wxString(_("Couldn't write:")) + failed;
    wxMessageBox(message, TITLE, wxOK | (failed.IsEmpty() ? wxICON_INFORMATION : wxICON_WARNING), this);
}

void FreeDVReporterDialog::OnShowExampleFilters(wxCommandEvent& event)
{
    wxGetApp().appConfiguration.reportingConfiguration.freedvReporterShowExampleFilters = event.IsChecked();
    updateFilterMenus_();
}

void FreeDVReporterDialog::OnRestoreExampleFilters(wxCommandEvent&)
{
    auto& config = wxGetApp().appConfiguration.reportingConfiguration;
    if (!filterStore_->addExamples(config.useMetricDistances))
    {
        wxMessageBox(wxString::Format(_("Couldn't save the filter in %s."), filterStore_->getFolder()),
                     _("Restore example filters"), wxOK | wxICON_ERROR, this);
    }

    // Having asked for them, they're wanted in the menu.
    config.freedvReporterShowExampleFilters = true;
    showExamplesMenuItem_->Check(true);
    updateFilterMenus_();
}

namespace
{

// It's drawn rather than loaded so that it's sharp at any scale. Without the
// blue, a thin dark outline keeps it clear on a light background.
wxBitmap drawFilterIcon(int size, FunnelFill fill, bool savedFilter)
{
    wxImage image(size, size);
    image.InitAlpha();
    memset(image.GetAlpha(), 0, size * size);

    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(image));
    if (gc)
    {
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
        // On a 14x14 grid, with the lines along the middle of its squares:
        // then they fill whole pixels at 1x, so are sharp.
        double u = size / 14.0;
        wxGraphicsPath funnel = gc->CreatePath();
        funnel.MoveToPoint(0.5 * u, 1.5 * u);
        funnel.AddLineToPoint(13.5 * u, 1.5 * u);
        funnel.AddLineToPoint(8.5 * u, 7.0 * u);
        funnel.AddLineToPoint(8.5 * u, 12.0 * u);
        funnel.AddLineToPoint(5.5 * u, 13.5 * u);
        funnel.AddLineToPoint(5.5 * u, 7.0 * u);
        funnel.CloseSubpath();

        const wxColour BLUE(60, 145, 240); // as the level meter's blue
        bool amber = fill == FunnelFill::AMBER;
        wxColour inside = amber ? wxColour(255, 191, 0) : wxColour(176, 176, 176);
        wxColour outline = amber ? wxColour(122, 90, 0) : wxColour(96, 96, 96);
        if (fill == FunnelFill::BLUE)
        {
            inside = BLUE;
            outline = wxColour(15, 60, 140);
        }
        else if (savedFilter && fill == FunnelFill::NONE)
        {
            outline = BLUE;
        }

        if (savedFilter && (fill == FunnelFill::AMBER || fill == FunnelFill::GREY))
        {
            // In both: blue on the left, the Quick Filter's colour on the
            // right. (The middle is on a pixel's edge at 1x, so it's sharp.)
            gc->Clip(0, 0, size / 2.0, size);
            gc->SetBrush(wxBrush(BLUE));
            gc->FillPath(funnel);
            gc->ResetClip();
            gc->Clip(size / 2.0, 0, size / 2.0, size);
            gc->SetBrush(wxBrush(inside));
            gc->FillPath(funnel);
            gc->ResetClip();
            outline = wxColour(64, 64, 64);
        }
        else if (fill != FunnelFill::NONE)
        {
            gc->SetBrush(wxBrush(inside));
            gc->FillPath(funnel);
        }
        gc->SetPen(wxPen(outline, wxRound(u)));
        gc->StrokePath(funnel);
    }
    gc.reset(); // (the image is only written to when it's done with)
    return wxBitmap(image);
}

// About the height of a heading's text, at 1x.
constexpr int FILTER_ICON_SIZE = 14;

wxBitmapBundle filterIcon(FunnelFill fill, bool savedFilter)
{
    static std::map<std::pair<FunnelFill, bool>, wxBitmapBundle> icons;
    auto& icon = icons[{fill, savedFilter}];
    if (!icon.IsOk())
    {
        // (At 2x too, for high-DPI screens.)
        icon = wxBitmapBundle::FromBitmaps(drawFilterIcon(FILTER_ICON_SIZE, fill, savedFilter),
                                           drawFilterIcon(2 * FILTER_ICON_SIZE, fill, savedFilter));
    }
    return icon;
}

} // namespace

void FreeDVReporterDialog::updateColumnFilterIndicators_()
{
    FreeDVReporterDataModel* model = static_cast<FreeDVReporterDataModel*>(spotsDataModel_.get());
    if (!model) return;

    // What a column's part of a filter is, in words, e.g. "less than 1000km,
    // more than 500km".
    auto describe = [](ReporterFilter::Conditions const& filter, int col) {
        wxString conditions;
        for (auto& condition : filter)
        {
            if ((int)ReporterFilter::ColumnOf(condition.field) != col) continue;
            if (!conditions.IsEmpty()) conditions += ", ";
            // TRANSLATORS: %s is e.g. "less than 30 minutes".
            conditions += condition.field == ReporterFilter::Field::IDLE ?
                wxString::Format(_("idle %s"), describeCondition_(condition)) : describeCondition_(condition);
        }
        return conditions;
    };
    auto savedFilter = activeSavedFilterConditions_(); // (none while it's off)
    bool on = model->isQuickFilterOn();

    for (unsigned int index = 0; index < m_listSpots->GetColumnCount(); index++)
    {
        auto column = m_listSpots->GetColumn(index);
        if (column == nullptr) continue;
        int col = (int)column->GetModelColumn();
        if (col >= NUM_COLS) continue;

        wxString quickConditions = describe(model->getQuickFilterConditions(), col);
        wxString savedConditions = describe(savedFilter, col);
        bool isSaved = !savedConditions.IsEmpty();
        bool hasFilter = isSaved || !quickConditions.IsEmpty();
        FunnelFill fill = quickConditions.IsEmpty() ? (isSaved ? FunnelFill::BLUE : FunnelFill::NONE)
                                                    : (on ? FunnelFill::AMBER : FunnelFill::GREY);

        // (Set only when it changes: on GTK, setting it redraws the heading.)
        // (Which funnel is remembered: the heading only says if there's one.)
        int icon = 2 * (int)fill + (isSaved ? 1 : 0);
#if defined(__WXOSX__)
        // wxDataViewColumn::SetBitmap() would replace the title here, so
        // the icon goes after it natively. Every time: a SetTitle() (the
        // units ones before this is called) drops it.
        SetColumnHeaderIcon(column, hasFilter ? filterIcon(fill, isSaved) : wxBitmapBundle());
        auto shownBefore = columnFilterIcon_.find(col);
        bool widthChanges = (shownBefore == columnFilterIcon_.end() ? 0 : shownBefore->second) == 0 ? icon != 0 : icon == 0;
        columnFilterIcon_[col] = icon;
        if (widthChanges && col != USER_MESSAGE_COL && index != RIGHTMOST_COL)
        {
            // The heading's wider or narrower now; refit to it.
            column->SetWidth(wxCOL_WIDTH_AUTOSIZE);
        }
#else
        auto shown = columnFilterIcon_.find(col);
        bool change = hasFilter
            ? (!column->GetBitmapBundle().IsOk() || shown == columnFilterIcon_.end() || shown->second != icon)
            : column->GetBitmapBundle().IsOk();
        if (change)
        {
            column->SetBitmap(hasFilter ? filterIcon(fill, isSaved) : wxBitmapBundle());
            columnFilterIcon_[col] = icon;
        }
#endif // defined(__WXOSX__)

        wxString tip;
        if (!quickConditions.IsEmpty())
        {
            // TRANSLATORS: %s is what a column's filtered by, e.g. "less than 1000km".
            tip = on ? wxString::Format(_("Quick Filter: %s"), quickConditions)
                     : wxString::Format(_("Quick Filter (off): %s"), quickConditions);
        }
        if (isSaved)
        {
            // A line for each Saved Filter that filters it.
            for (auto& chosen : chosenFilters_)
            {
                wxString its = describe(conditionsOf_(chosen), col);
                if (its.IsEmpty()) continue;
                if (!tip.IsEmpty()) tip += "\n";
                // TRANSLATORS: the filter's name, then what it filters a column by, e.g. "less than 1000km".
                tip += wxString::Format(_("Saved Filter \"%s\": %s"), chosen.name, its);
            }
        }
        SetColumnHeaderTooltip(column, tip);
    }
}

wxString FreeDVReporterDialog::describeCondition_(ReporterFilter::Condition const& condition)
{
    auto& config = wxGetApp().appConfiguration.reportingConfiguration;
    wxString text = wxGetTranslation(ReporterFilter::EditorOpLabel(condition.op));
    if (!ReporterFilter::NeedsValue(condition.op)) return text;

    wxString value = ReporterFilter::ToDisplayValue(condition.field, condition.value, config.useMetricDistances,
                                                    config.reportingFrequencyAsKhz, condition.op);
    if (ReporterFilter::IsCallsign(condition.field)) value.MakeUpper();
    if (value.IsEmpty()) value = "\"\"";
    if (ReporterFilter::IsCompass(condition.field, condition.op)) return text + " " + value;

    // Abbreviated units go straight after the number (1000km); words don't
    // (10 minutes).
    wxString unit = ReporterFilter::UnitLabel(condition.field, config.useMetricDistances,
                                              config.reportingFrequencyAsKhz);
    bool abbreviated = (condition.field == ReporterFilter::Field::DISTANCE && config.useMetricDistances) ||
                       condition.field == ReporterFilter::Field::FREQUENCY ||
                       condition.field == ReporterFilter::Field::SNR;
    if (!unit.IsEmpty()) value += (abbreviated ? "" : " ") + unit;
    return text + " " + value;
}

void FreeDVReporterDialog::addQuickCondition_(ReporterFilter::Field field, ReporterFilter::Op op, int replacing)
{
    bool metric = wxGetApp().appConfiguration.reportingConfiguration.useMetricDistances;
    bool khz = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequencyAsKhz;
    FreeDVReporterDataModel* m = static_cast<FreeDVReporterDataModel*>(m_listSpots->GetModel());
    auto existing = m->getQuickFilterConditions();
    ReporterFilter::Condition condition {field, op, wxEmptyString};

    if (replacing >= (int)existing.size()) replacing = -1;
    auto withCondition = [existing, replacing](ReporterFilter::Condition const& added) {
        auto result = existing;
        if (replacing >= 0) result[replacing] = added;
        else result.push_back(added);
        return result;
    };

    // What it is now, if it's being changed, or what it was when last
    // removed, to put back or change.
    wxString value;
    auto removed = removedQuickValues_.find({field, op});
    if (replacing >= 0)
    {
        value = ReporterFilter::ToDisplayValue(field, existing[replacing].value, metric, khz, op);
    }
    else if (removed != removedQuickValues_.end())
    {
        value = ReporterFilter::ToDisplayValue(field, removed->second, metric, khz, op);
    }
    else if (field == ReporterFilter::Field::IDLE)
    {
        value = wxString::Format("%d",
            wxGetApp().appConfiguration.reportingConfiguration.freedvReporterMaxIdleMinutes.get());
    }

    // What can be chosen, where there's a short list.
    std::vector<wxString> choices;
    if (field == ReporterFilter::Field::STATUS || field == ReporterFilter::Field::TX_MODE ||
        field == ReporterFilter::Field::VERSION)
    {
        choices = m->currentValues(field);
    }
    else if (ReporterFilter::IsCompass(field, op))
    {
        choices = ReporterFilter::CompassPoints();
    }
    bool several = ReporterFilter::AllowsSeveralValues(field, op);
    while (true)
    {
        if (ReporterFilter::NeedsValue(op))
        {
            wxString prompt = _("Enter value for Quick Filter:");
            wxString unit = ReporterFilter::UnitLabel(field, metric, khz, op);
            if (!unit.IsEmpty())
            {
                // TRANSLATORS: %s is a unit, e.g. "km" or "minutes".
                prompt = wxString::Format(_("Enter value for Quick Filter (%s):"), unit);
            }
            if (several)
            {
                prompt += "\n" + wxString(_("Separate several values with spaces."));
            }
            if (field == ReporterFilter::Field::IDLE)
            {
                prompt += "\n" + wxString(_("Time since the station last transmitted or, if it hasn't yet, since it connected."));
            }
            if (chosenFilterOn_)
            {
                prompt += "\n" + (chosenFilters_.size() == 1
                    ? wxString::Format(_("Temporarily combined with Saved Filter \"%s\""), chosenFilters_[0].name)
                    // TRANSLATORS: %s is the filters' names, e.g. "Near" + "NoRX".
                    : wxString::Format(_("Temporarily combined with Saved Filters %s"), chosenNames_()));
            }

            // How many stations would be listed with the value typed.
            auto countShown = [this, field, op, metric, khz, withCondition](wxString const& shown,
                                                                            std::pair<int, int>& counts) {
                ReporterFilter::Condition typed {field, op, wxEmptyString};
                wxString entered = ReporterFilter::IsCallsign(field) ? shown.Upper() : shown;
                if (!ReporterFilter::FromDisplayValue(field, entered, metric, khz, typed.value, op) ||
                    !ReporterFilter::IsUsable(typed))
                {
                    return false;
                }
                auto all = withCondition(typed);
                auto saved = activeSavedFilterConditions_();
                all.insert(all.end(), saved.begin(), saved.end());
                FreeDVReporterDataModel* m = static_cast<FreeDVReporterDataModel*>(m_listSpots->GetModel());
                counts = m->countShownWith(all);
                return true;
            };

            QuickFilterValueDialog dlg(this, prompt, value, ReporterFilter::IsCallsign(field), choices,
                                       several, countShown, replacing >= 0);
            int answer = dlg.ShowModal();
            if (answer == wxID_DELETE)
            {
                removeQuickCondition_(replacing);
                return;
            }
            if (answer != wxID_OK) return;
            value = dlg.getValue();
            if (ReporterFilter::IsCallsign(field)) value.MakeUpper();
            if (!ReporterFilter::FromDisplayValue(field, value, metric, khz, condition.value, op) ||
                !ReporterFilter::IsUsable(condition))
            {
                wxMessageBox(ReporterFilter::IsCompass(field, op) ?
                                 _("This filter needs compass points, e.g. N, NE or SSW.") :
                                 _("This column's filter needs a number (0 or more for minutes)."),
                             _("Quick Filter"), wxOK | wxICON_WARNING, this);
                return;
            }
        }

        // No station could ever match both this and the Saved Filter
        // that's on: rather than an empty list, say so. Back goes
        // back to the value, if there is one.
        auto result = withCondition(condition);
        if (ReporterFilter::Conflict(activeSavedFilterConditions_(), result))
        {
            wxString message = _("Your Quick Filter conflicts and can't be applied.");
            if (!ReporterFilter::NeedsValue(op))
            {
                wxMessageBox(message, _("Quick Filter"), wxOK | wxICON_WARNING, this);
                return;
            }
            // (OK is the usual Yes, so the buttons are where they're
            // expected to be.)
            wxMessageDialog conflict(this, message, _("Quick Filter"), wxYES_NO | wxICON_WARNING);
            conflict.SetYesNoLabels(_("OK"), _("Back"));
            if (ShowMessageDialog(conflict) == wxID_NO) continue;
            return;
        }

        setQuickFilter_(result);
        return;
    }
}

void FreeDVReporterDialog::removeQuickCondition_(int index)
{
    FreeDVReporterDataModel* m = static_cast<FreeDVReporterDataModel*>(m_listSpots->GetModel());
    auto conditions = m->getQuickFilterConditions();
    if (index < 0 || index >= (int)conditions.size()) return;

    auto& removed = conditions[index];
    removedQuickValues_[{removed.field, removed.op}] = removed.value;
    conditions.erase(conditions.begin() + index);
    setQuickFilter_(conditions);
}

void FreeDVReporterDialog::OnColumnHeaderRightClick(wxDataViewEvent& event)
{
    auto col = event.GetDataViewColumn();
    if (col == nullptr) { event.Skip(); return; }

    int modelCol = (int)col->GetModelColumn();
    if (modelCol >= NUM_COLS) { event.Skip(); return; }

    FreeDVReporterDataModel* model = static_cast<FreeDVReporterDataModel*>(m_listSpots->GetModel());
    auto field = (ReporterFilter::Field)modelCol;
    auto conditions = model->getQuickFilterConditions();

    // Each comparison this column offers, ticked if the Quick Filter has it.
    // Choosing one sets it or, if it's ticked, removes it. A column can have
    // several, e.g. a range of distances.
    wxMenu menu;
    auto addComparison = [&](ReporterFilter::Field conditionField, ReporterFilter::Op op, wxString const& label) {
        auto existing = std::find_if(conditions.begin(), conditions.end(),
                                     [&](ReporterFilter::Condition const& c) {
                                         return c.field == conditionField && c.op == op;
                                     });
        int index = existing == conditions.end() ? wxNOT_FOUND : (int)(existing - conditions.begin());
        auto menuItem = menu.Append(wxID_ANY, label, wxEmptyString, wxITEM_CHECK);
        menuItem->Check(index != wxNOT_FOUND);
        menu.Bind(wxEVT_MENU, [this, conditionField, op, index](wxCommandEvent&) {
            // A ticked one opens with its value, to change or remove; one
            // without a value has nothing to change, so is removed.
            if (index == wxNOT_FOUND) addQuickCondition_(conditionField, op);
            else if (ReporterFilter::NeedsValue(op)) addQuickCondition_(conditionField, op, index);
            else removeQuickCondition_(index);
        }, menuItem->GetId());
    };
    bool compassShown = wxGetApp().appConfiguration.reportingConfiguration.reportingDirectionAsCardinal;
    for (auto op : ReporterFilter::OpsFor(field))
    {
        // Headings in what the column shows: degrees or compass points (and
        // the other kind only if one's set, so that it can be removed).
        bool isSet = std::any_of(conditions.begin(), conditions.end(),
                                 [&](ReporterFilter::Condition const& c) { return c.field == field && c.op == op; });
        if (field == ReporterFilter::Field::HEADING && ReporterFilter::IsCompass(field, op) != compassShown && !isSet)
        {
            continue;
        }
        addComparison(field, op, wxGetTranslation(ReporterFilter::OpLabel(op)));
    }
    if (field == ReporterFilter::ColumnOf(ReporterFilter::Field::IDLE))
    {
        // Idle time isn't a column, but this is the nearest to it.
        menu.AppendSeparator();
        addComparison(ReporterFilter::Field::IDLE, ReporterFilter::Op::LESS_THAN, _("Idle less than (minutes)"));
        addComparison(ReporterFilter::Field::IDLE, ReporterFilter::Op::MORE_THAN, _("Idle more than (minutes)"));
    }

    menu.AppendSeparator();
    auto clearItem = menu.Append(wxID_ANY, _("Remove this column from Quick Filter"));
    clearItem->Enable(std::any_of(conditions.begin(), conditions.end(),
                                  [field](ReporterFilter::Condition const& c) {
                                      return ReporterFilter::ColumnOf(c.field) == field;
                                  }));
    menu.Bind(wxEVT_MENU, [this, field](wxCommandEvent&) {
        FreeDVReporterDataModel* m = static_cast<FreeDVReporterDataModel*>(m_listSpots->GetModel());
        auto newConditions = m->getQuickFilterConditions();
        newConditions.erase(std::remove_if(newConditions.begin(), newConditions.end(),
                                           [field](ReporterFilter::Condition const& c) {
                                               return ReporterFilter::ColumnOf(c.field) == field;
                                           }),
                            newConditions.end());
        setQuickFilter_(newConditions);
    }, clearItem->GetId());

    auto clearAllItem = menu.Append(wxID_ANY, _("Clear all columns from Quick Filter"));
    clearAllItem->Enable(!conditions.empty());
    menu.Bind(wxEVT_MENU, [this](wxCommandEvent&) { setQuickFilter_({}); }, clearAllItem->GetId());

    menu.AppendSeparator();
    auto saveItem = menu.Append(wxID_ANY, _("Save filter as..."), _("Save the full current filter state as a new filter"));
    saveItem->Enable(canSaveFilter_());
    menu.Bind(wxEVT_MENU, &FreeDVReporterDialog::OnSaveFilterAs, this, saveItem->GetId());

    ShowPopupMenu(m_listSpots, &menu);
    event.Skip();
}

void FreeDVReporterDialog::OnColumnClick(wxDataViewEvent& event)
{
    DeselectItem();
    event.Skip();

#if 0
    auto col = event.GetDataViewColumn();
    if (col != nullptr)
    {
        if (col->IsSortKey() && !col->IsSortOrderAscending())
        {
            col->UnsetAsSortKey();
        }
        else if (!col->IsSortKey())
        {
            col->SetSortOrder(true);
        }
        else
        {
            col->SetSortOrder(false);
        }
        event.StopPropagation();
    }
#endif // 0
}

void FreeDVReporterDialog::OnItemRightClick(wxDataViewEvent&)
{
    // Make sure item's deselected as it should only be selected on
    // left-click.
    DeselectItem();

    if (tipWindow_ != nullptr)
    {
        tipWindow_->Close();
        tipWindow_ = nullptr;
    }

    // Only show the popup if we're already hovering over a message or callsign.
    const wxPoint pt = wxGetMousePosition();
    int mouseX = pt.x - m_listSpots->GetScreenPosition().x;
    int mouseY = pt.y - m_listSpots->GetScreenPosition().y;
    
    if (tempUserMessage_ != wxT(""))
    {
        // 170 here has been determined via experimentation to avoid an issue 
        // on some KDE installations where the popup menu immediately closes after
        // right-clicking. This in effect causes the popup to open to the left of
        // the mouse pointer.
        ShowPopupMenu(m_listSpots, spotsPopupMenu_, wxPoint(mouseX - 170, mouseY));
    }
    else if (tempCallsign_ != wxT(""))
    {
        ShowPopupMenu(m_listSpots, callsignPopupMenu_, wxPoint(mouseX, mouseY));
    }
}

void FreeDVReporterDialog::OnCopyUserMessage(wxCommandEvent&)
{
    if (wxTheClipboard->Open())
    {
        // This data objects are held by the clipboard,
        // so do not delete them in the app.
        wxTheClipboard->SetData( new wxTextDataObject(tempUserMessage_) );
        wxTheClipboard->Close();
    }
    DeselectItem();
}

void FreeDVReporterDialog::OnQRZLookup(wxCommandEvent&)
{
    if (tempCallsign_ != wxT(""))
    {
        LaunchBrowser(wxString::Format("https://www.qrz.com/db/%s", tempCallsign_));
    }
}

void FreeDVReporterDialog::OnHamQTHLookup(wxCommandEvent&)
{
    if (tempCallsign_ != wxT(""))
    {
        LaunchBrowser(wxString::Format("https://www.hamqth.com/%s", tempCallsign_));
    }
}

void FreeDVReporterDialog::OnHamCallLookup(wxCommandEvent&)
{
    if (tempCallsign_ != wxT(""))
    {
        LaunchBrowser(wxString::Format("https://hamcall.net/call?callsign=%s", tempCallsign_));
    }
}

// The characters in a string, whole: on Windows, wxString holds UTF-16, in
// which those beyond U+FFFF (such as the ones flags are made of) each take
// two places.
static std::u32string ToCodePoints_(const wxString& str)
{
    const std::wstring& wide = str.ToStdWstring();
    std::u32string result;
    for (size_t i = 0; i < wide.size(); i++)
    {
        char32_t chr = (char32_t)wide[i];
        if (sizeof(wchar_t) == 2 && chr >= 0xD800 && chr <= 0xDBFF && i + 1 < wide.size() &&
            wide[i + 1] >= 0xDC00 && wide[i + 1] <= 0xDFFF)
        {
            chr = 0x10000 + ((chr - 0xD800) << 10) + ((char32_t)wide[i + 1] - 0xDC00);
            i++;
        }
        result += chr;
    }
    return result;
}

static wxString FromCodePoints_(const std::u32string& text)
{
    std::wstring wide;
    for (char32_t chr : text)
    {
        if (sizeof(wchar_t) == 2 && chr >= 0x10000)
        {
            chr -= 0x10000;
            wide += (wchar_t)(0xD800 + (chr >> 10));
            wide += (wchar_t)(0xDC00 + (chr & 0x3FF));
        }
        else
        {
            wide += (wchar_t)chr;
        }
    }
    return wxString(wide);
}

void FreeDVReporterDialog::OnStatusTextChange(wxCommandEvent&)
{
    auto statusMsg = m_statusMessage->GetValue();
    long insertPoint = m_statusMessage->GetInsertionPoint();

    log_debug("Status message currently %s", (const char*)statusMsg.ToUTF8());

    // Linux workaround: it's possible for some emoji flags to backspace
    // and not fully remove the flag. This logic scans the current value
    // of statusMsg for the appropriate Unicode sequence 
    // (U+1F3F4 + ... + U+E007F). If the beginning character is there
    // but not the end character, the intermediate tag characters are
    // removed along with the beginng.
    //
    // Note: it still takes a couple of backspaces before the delete process
    // begins so this is not a full workaround. Still, this significantly
    // reduces the number of times one must backspace in order to completely
    // remove the flag.
    std::u32string text = ToCodePoints_(statusMsg);
    bool changed = false;
    size_t index = 0;
    while (index < text.size())
    {
        char32_t chr = text[index];
        if (chr == 0x1F3F4)
        {
            log_debug("Found start char at index %d", (int)index);
            auto endIndex = index + 1;
            bool foundEnd = false;
            while (endIndex < text.size())
            {
                auto endChar = text[endIndex];
                if (endChar == 0xE007F)
                {
                    foundEnd = true;
                    break;
                }
                else if (!(endChar >= 0xE0061 && endChar <= 0xE007A))
                {
                    // Not lowercase tag characters; missing end character.
                    endIndex--;
                    break;
                }
                endIndex++;
            }
            log_debug("Found end at %d", (int)endIndex);

            if (!foundEnd && endIndex != index)
            {
                // Strip tag characters and beginning
                text.erase(index, endIndex + 1 - index);
                changed = true;
                // (Where the control counts positions in the same units as
                // wxString does.)
                insertPoint = FromCodePoints_(text.substr(0, index)).length();
                log_debug("status msg is now %s", (const char*)FromCodePoints_(text).ToUTF8());
                continue;
            }
            else
            {
                index = endIndex;
            }
        }
        else if (chr >= 0xE0000 && chr <= 0xE007F)
        {
            // Remove any stray tag characters that might still remain.
            text.erase(index, 1);
            changed = true;
            continue;
        }

        index++;
    }

    if (changed)
    {
        m_statusMessage->SetValue(FromCodePoints_(text));

        // Reset cursor position to end of new character
        m_statusMessage->SetInsertionPoint(insertPoint);
    }
}

void FreeDVReporterDialog::OnStatusTextSend(wxCommandEvent&)
{
    auto statusMsg = m_statusMessage->GetValue(); 

    FreeDVReporterDataModel* model = (FreeDVReporterDataModel*)spotsDataModel_.get();
    model->updateMessage(statusMsg);

    wxGetApp().appConfiguration.reportingConfiguration.freedvReporterStatusText = statusMsg;

    // If already on the list, re-insert so wxLB_SORT keeps it in place.
    auto popup = getMsgPopup();
    auto location = popup->FindString(statusMsg, true);
    if (location >= 0)
    {
        popup->Delete(location);
        popup->Append(statusMsg);
        popup->SetSelection(popup->FindString(statusMsg, true));

        // Preserve current state of the MRU list.
        syncRecentStatusTexts_();
    }

    DeselectItem();
}

void FreeDVReporterDialog::OnStatusTextSendContextMenu(wxContextMenuEvent&)
{
    DeselectItem();
    auto popup = getMsgPopup();
    auto statusMsg = m_statusMessage->GetValue();
    bool canSave = !statusMsg.IsEmpty()
                   && popup->FindString(statusMsg, true) == wxNOT_FOUND
                   && (int)popup->GetCount() < STATUS_MESSAGE_MRU_MAX_SIZE;
    setPopupMenu_->Enable(setSaveMenuItem_->GetId(), canSave);
    setPopupMenu_->Enable(saveMenuItem_->GetId(), canSave);
    ShowPopupMenu(m_buttonSend, setPopupMenu_);
}

void FreeDVReporterDialog::OnStatusTextSendAndSaveMessage(wxCommandEvent& event)
{
    OnStatusTextSend(event);
    OnStatusTextSaveMessage(event);
}

void FreeDVReporterDialog::OnStatusTextSaveMessage(wxCommandEvent&)
{
    auto statusMsg = m_statusMessage->GetValue();
    if (statusMsg.size() > 0)
    {
        auto popup = getMsgPopup();
        auto location = popup->FindString(statusMsg, true);
        if (location >= 0)
        {
            // Don't save if already in the list.
            return;
        }
        popup->Append(statusMsg);
        popup->SetSelection(popup->FindString(statusMsg, true));

        // Preserve current state of the MRU list.
        syncRecentStatusTexts_();
    }
}

void FreeDVReporterDialog::OnStatusTextClear(wxCommandEvent&)
{
    FreeDVReporterDataModel* model = (FreeDVReporterDataModel*)spotsDataModel_.get();
    model->updateMessage("");

    wxGetApp().appConfiguration.reportingConfiguration.freedvReporterStatusText = "";
    m_statusMessage->SetValue("");

    DeselectItem();
}

void FreeDVReporterDialog::OnStatusTextClearContextMenu(wxContextMenuEvent&)
{
    ShowPopupMenu(m_buttonClear, clearPopupMenu_);
}

void FreeDVReporterDialog::OnStatusTextClearSelected(wxCommandEvent&)
{
    auto statusMsg = m_statusMessage->GetValue();
    if (statusMsg.size() > 0)
    {
        auto popup = getMsgPopup();
        auto location = popup->FindString(statusMsg, true);
        if (location >= 0)
        {
            popup->Delete(location);
        }

        syncRecentStatusTexts_();
    }
}

void FreeDVReporterDialog::OnStatusTextClearAll(wxCommandEvent&)
{
    getMsgPopup()->Clear();
    wxGetApp().appConfiguration.reportingConfiguration.freedvReporterRecentStatusTexts.setWithoutProcessing({});
}

wxListBox* FreeDVReporterDialog::getMsgPopup() const
{
    auto ctrl = m_statusMessage->GetPopupControl();
    return ctrl ? static_cast<wxListBox*>(ctrl->GetControl()) : nullptr;
}

void FreeDVReporterDialog::syncRecentStatusTexts_()
{
    // Copies the popup list and hands it to the config element in one swap:
    // the element is shared with other threads, so the stored vector must
    // never be mutated in place.
    auto popup = getMsgPopup();
    std::vector<wxString> recent;
    recent.reserve(popup->GetCount());
    for (unsigned int index = 0; index < popup->GetCount(); index++)
    {
        recent.push_back(popup->GetString(index));
    }
    wxGetApp().appConfiguration.reportingConfiguration.freedvReporterRecentStatusTexts.setWithoutProcessing(recent);
}

void FreeDVReporterDialog::ShowMsgItemContextMenu(int itemIdx)
{
    contextMenuSelectedIndex_ = itemIdx;
    msgItemPopupMenu_->Enable(addMsgMenuItem_->GetId(),
        getMsgPopup()->GetCount() < STATUS_MESSAGE_MRU_MAX_SIZE);
    ShowPopupMenu(m_statusMessage, msgItemPopupMenu_);
}

void FreeDVReporterDialog::OnStatusMessageContextMenuEdit(wxCommandEvent&)
{
    auto popup = getMsgPopup();
    if (contextMenuSelectedIndex_ == wxNOT_FOUND ||
        contextMenuSelectedIndex_ >= (int)popup->GetCount())
    {
        return;
    }

    auto oldText = popup->GetString(contextMenuSelectedIndex_);
    wxTextEntryDialog dlg(this, _("Edit the saved message:"), _("Edit Message"), oldText);
    long savedW = wxGetApp().appConfiguration.msgEditDialogWidth;
    if (savedW > 0)
        dlg.SetSize(wxSize(savedW, dlg.GetSize().GetHeight()));
    if (dlg.ShowModal() != wxID_OK)
        return;
    wxGetApp().appConfiguration.msgEditDialogWidth = dlg.GetSize().GetWidth();

    auto newText = dlg.GetValue().Trim();
    if (newText.IsEmpty() || newText == oldText)
        return;

    // If the edited item is currently shown in the text field, update it.
    if (m_statusMessage->GetValue() == oldText)
        m_statusMessage->SetValue(newText);

    popup->Delete(contextMenuSelectedIndex_);
    popup->Append(newText);
    contextMenuSelectedIndex_ = wxNOT_FOUND;

    syncRecentStatusTexts_();
    wxGetApp().appConfiguration.save(pConfig);
}

void FreeDVReporterDialog::OnStatusMessageContextMenuDelete(wxCommandEvent&)
{
    auto popup = getMsgPopup();
    if (contextMenuSelectedIndex_ == wxNOT_FOUND ||
        contextMenuSelectedIndex_ >= (int)popup->GetCount())
    {
        return;
    }

    popup->Delete(contextMenuSelectedIndex_);
    contextMenuSelectedIndex_ = wxNOT_FOUND;

    syncRecentStatusTexts_();
    wxGetApp().appConfiguration.save(pConfig);
}

void FreeDVReporterDialog::OnStatusMessageContextMenuAdd(wxCommandEvent&)
{
    wxTextEntryDialog dlg(this, _("Enter new message:"), _("Add Message"), wxEmptyString);
    long savedW = wxGetApp().appConfiguration.msgEditDialogWidth;
    if (savedW > 0)
        dlg.SetSize(wxSize(savedW, dlg.GetSize().GetHeight()));
    if (dlg.ShowModal() != wxID_OK)
        return;
    wxGetApp().appConfiguration.msgEditDialogWidth = dlg.GetSize().GetWidth();

    auto newText = dlg.GetValue().Trim();
    if (newText.IsEmpty())
        return;

    auto popup = getMsgPopup();
    if (popup->FindString(newText, true) != wxNOT_FOUND)
        return; // already in the list

    popup->Append(newText);

    syncRecentStatusTexts_();
    wxGetApp().appConfiguration.save(pConfig);
}

void FreeDVReporterDialog::refreshQSYButtonState()
{
    FreeDVReporterDataModel* model = (FreeDVReporterDataModel*)spotsDataModel_.get();

    // Update filter if the frequency's changed.
    if (wxGetApp().appConfiguration.reportingConfiguration.freedvReporterBandFilterTracksFrequency)
    {
        FilterFrequency freq = 
            getFilterForFrequency_(wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency);
        
        if (model->getCurrentBandFilter() != freq || wxGetApp().appConfiguration.reportingConfiguration.freedvReporterBandFilterTracksExactFreq)
        {
            setBandFilter(freq);
        }
    }
    
    bool enabled = false;
    auto selected = m_listSpots->GetSelection();
    if (selected.IsOk())
    {
        auto selectedCallsign = model->getCallsign(selected);
    
        if (model->isValidForReporting() &&
            selectedCallsign != wxGetApp().appConfiguration.reportingConfiguration.reportingCallsign && 
            wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency > 0 &&
            freedvInterface.isRunning())
        {
            uint64_t theirFreq = model->getFrequency(selected);
            enabled = theirFreq != wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency;
        }
    }
    
    m_buttonSendQSY->Enable(enabled);
}

void FreeDVReporterDialog::setBandFilter(FilterFrequency freq)
{
    FreeDVReporterDataModel* model = (FreeDVReporterDataModel*)spotsDataModel_.get();
    model->setBandFilter(freq);
}

#if defined(WIN32)
void FreeDVReporterDialog::autosizeColumns()
{
    for (unsigned int index = 0; index < m_listSpots->GetColumnCount(); index++)
    {
        if (index != USER_MESSAGE_COL)
        {
            // USER_MESSAGE_COL width is preserved and should not be messed with.
            auto col = getColumnForModelColId_(index);
            col->SetWidth(wxCOL_WIDTH_DEFAULT);
            col->SetWidth(wxCOL_WIDTH_AUTOSIZE);
        }
    }

    // Then pin each column at the width it was just fitted to. After any item change,
    // wxDataViewCtrl re-measures every row of wxCOL_WIDTH_AUTOSIZE columns at idle
    // time, which with the Reporter's frequent updates cost as much as refitting here
    // did; fixed-width columns skip that. FreeDVReporterDataModel calls this again
    // when the widest text in a column changes.
    for (unsigned int index = 0; index < m_listSpots->GetColumnCount(); index++)
    {
        if (index != USER_MESSAGE_COL)
        {
            auto col = getColumnForModelColId_(index);
            col->SetWidth(col->GetWidth());
        }
    }
}
#endif // defined(WIN32)

void FreeDVReporterDialog::FreeDVReporterDataModel::setBandFilter(FilterFrequency freq)
{
    filteredFrequency_ = wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency;
    currentBandFilter_ = freq;

    refreshAllRows();
}

wxString FreeDVReporterDialog::FreeDVReporterDataModel::formatSnr_(float snr) const
{
    // SNRs are well under 1000, so there's no thousands separator to worry about.
    wxString result = wxString::Format(wxT("%.1f"), snr);
    if (decimalSeparator_ != wxT('.'))
    {
        result.Replace(wxT("."), wxString(decimalSeparator_));
    }
    return result;
}

wxString FreeDVReporterDialog::FreeDVReporterDataModel::makeValidTime_(std::string const& timeStr, wxDateTime& timeObj)
{
    wxRegEx& millisecondsRemoval = millisecondsRgx_;
    wxString tmp = timeStr;

    // ParseISOCombined() can't take the fraction of a second (the server
    // sends microseconds, and none at all when there are exactly zero), so
    // it's taken off here and its milliseconds added back once parsed.
    // Otherwise, e.g. stations that connected within the same second
    // can't be told apart when sorting.
    int milliseconds = 0;
    if (millisecondsRemoval.Matches(tmp))
    {
        wxString fraction = millisecondsRemoval.GetMatch(tmp); // e.g. ".123456"
        int digits = 0;
        for (size_t i = 1; i < fraction.length() && digits < 3 && wxIsdigit(fraction[i]); i++, digits++)
        {
            milliseconds = milliseconds * 10 + (int)(fraction[i].GetValue() - '0');
        }
        for (; digits < 3; digits++)
        {
            milliseconds *= 10;
        }
    }
    millisecondsRemoval.Replace(&tmp, parent_->EMPTY_STR);
    
    wxRegEx& timezoneRgx = timezoneRgx_;
    wxDateTime::TimeZone timeZone(0); // assume UTC by default
    if (timezoneRgx.Matches(tmp))
    {
        auto tzOffset = timezoneRgx.GetMatch(tmp, 1);
        auto hours = timezoneRgx.GetMatch(tmp, 2);
        auto minutes = timezoneRgx.GetMatch(tmp, 3);
        
        int tzMinutes = wxAtoi(hours) * 60;
        tzMinutes += wxAtoi(minutes);
        
        if (tzOffset == parent_->TZ_OFFSET_STR)
        {
            tzMinutes = -tzMinutes;
        }
        
        timezoneRgx.Replace(&tmp, parent_->EMPTY_STR);
        
        timeZone = wxDateTime::TimeZone(tzMinutes);
    }
    
    wxDateTime tmpDate(wxInvalidDateTime);
    if (tmpDate.ParseISOCombined(tmp))
    {
        tmpDate.MakeFromTimezone(timeZone);
        tmpDate += wxTimeSpan::Milliseconds(milliseconds);
        timeObj = tmpDate;
        if (wxGetApp().appConfiguration.reportingConfiguration.useUTCForReporting)
        {
            timeZone = wxDateTime::TimeZone(wxDateTime::TZ::UTC);
        }
        else
        {
            timeZone = wxDateTime::TimeZone(wxDateTime::TZ::Local);
        }

#if __APPLE__
        // Workaround for weird macOS bug preventing .Format from working properly when double-clicking
        // on the .app in Finder. Running the app from Terminal seems to work fine with .Format for 
        // some reason. O_o
        struct tm tmpTm;
        auto tmpDateTm = tmpDate.GetTm(timeZone);
        
        tmpTm.tm_sec = tmpDateTm.sec;
        tmpTm.tm_min = tmpDateTm.min;
        tmpTm.tm_hour = tmpDateTm.hour;
        tmpTm.tm_mday = tmpDateTm.mday;
        tmpTm.tm_mon = tmpDateTm.mon;
        tmpTm.tm_year = tmpDateTm.year - 1900;
        tmpTm.tm_wday = tmpDateTm.GetWeekDay();
        tmpTm.tm_yday = tmpDateTm.yday;
        tmpTm.tm_isdst = -1;
        
        char buf[4096];
#if wxCHECK_VERSION(3,2,0)
        wxString sysLocale = wxUILocale::GetCurrent().GetName();
        auto sysLocaleT = newlocale(LC_TIME_MASK, (const char*)sysLocale.ToUTF8(), NULL);
        if (sysLocaleT != nullptr)
        {
            strftime_l(buf, sizeof(buf), (const char*)parent_->TIME_FORMAT_STR.ToUTF8(), &tmpTm, sysLocaleT);
            freelocale(sysLocaleT);
        }
        else
#endif // wxCHECK_VERSION(3,2,0)
        {
            strftime(buf, sizeof(buf), (const char*)parent_->TIME_FORMAT_STR.ToUTF8(), &tmpTm);
        }
        return buf;
#else
        return tmpDate.Format(parent_->TIME_FORMAT_STR, timeZone);
#endif // __APPLE__
    }
    else
    {
        timeObj = wxDateTime(wxInvalidDateTime);
        return parent_->UNKNOWN_STR;
    }
}

void FreeDVReporterDialog::FreeDVReporterDataModel::execQueuedAction_()
{
    // This ensures that we handle server events in the order they're received
    // (and copes with a handler that pumps the event loop: see ActionQueue.h).
    RunQueuedActions(fnQueue_, fnQueueMtx_);
}

FreeDVReporterDialog::FilterFrequency FreeDVReporterDialog::getFilterForFrequency_(uint64_t freq)
{
    return GetFilterForFrequency(freq);
}

void FreeDVReporterDialog::FreeDVReporterDataModel::setSavedFilterConditions(ReporterFilter::Conditions const& conditions)
{
    std::unique_lock<std::recursive_mutex> lk(dataMtx_);
    savedFilterConditions_ = conditions;
}

void FreeDVReporterDialog::FreeDVReporterDataModel::setQuickFilterConditions(ReporterFilter::Conditions const& conditions)
{
    std::unique_lock<std::recursive_mutex> lk(dataMtx_);
    quickFilterConditions_ = conditions;
}

void FreeDVReporterDialog::FreeDVReporterDataModel::setQuickFilterOn(bool on)
{
    std::unique_lock<std::recursive_mutex> lk(dataMtx_);
    quickFilterOn_ = on;
}

std::pair<int, int> FreeDVReporterDialog::FreeDVReporterDataModel::countShownWith(ReporterFilter::Conditions const& conditions)
{
    std::unique_lock<std::recursive_mutex> lk(dataMtx_);
    auto now = wxDateTime::Now();
    int shown = 0;
    int total = 0;
    for (auto& kvp : allReporterData_)
    {
        if (kvp.second->isPendingDelete) continue;
        total++;
        if (!isHiddenByBand_(kvp.second) &&
            ReporterFilter::MatchesAll(conditions, filterRow_(kvp.second), now))
        {
            shown++;
        }
    }
    return {shown, total};
}

std::vector<wxString> FreeDVReporterDialog::FreeDVReporterDataModel::currentValues(ReporterFilter::Field field)
{
    std::unique_lock<std::recursive_mutex> lk(dataMtx_);
    std::set<wxString> values;
    for (auto& kvp : allReporterData_)
    {
        if (kvp.second->isPendingDelete) continue;
        wxString value = getColumnDisplayValue_(kvp.second, (int)field);
        if (!value.IsEmpty() && value != parent_->UNKNOWN_STR) values.insert(value);
    }
    return std::vector<wxString>(values.begin(), values.end());
}

ReporterFilter::Row FreeDVReporterDialog::FreeDVReporterDataModel::filterRow_(ReporterData* data) const
{
    ReporterFilter::Row row;
    for (int col = 0; col < NUM_COLS; col++)
    {
        row.text[col] = getColumnDisplayValue_(data, col);
    }

    // Conditions are in fixed units: km, Hz. The frequency's the one the
    // column shows: the dial, or with Center chosen, the centre.
    double distanceKm = data->distanceVal;
    if (!wxGetApp().appConfiguration.reportingConfiguration.useMetricDistances)
    {
        distanceKm /= 0.621371;
    }
    row.number[DISTANCE_COL] = distanceKm;
    // (Without a heading, it's no number at all, so no compass point either.)
    row.number[HEADING_COL] = data->heading == parent_->UNKNOWN_STR ? NAN : data->headingVal;
    row.number[FREQUENCY_COL] = (double)displayedFrequencyHz_(data->frequency);
    row.number[SNR_COL] = data->snrVal;
    row.time[LAST_TX_DATE_COL] = data->lastTxDate;
    row.time[LAST_UPDATE_DATE_COL] = data->lastUpdateDate;

    // Idle since it last transmitted or, if it hasn't, since it connected.
    const wxDateTime& activeAt = data->lastTxDate.IsValid() ? data->lastTxDate : data->connectTime;
    row.number[(int)ReporterFilter::Field::IDLE] =
        activeAt.IsValid() ? (wxDateTime::Now() - activeAt).GetSeconds().ToDouble() / 60.0 : 0;
    return row;
}

wxString FreeDVReporterDialog::FreeDVReporterDataModel::getColumnDisplayValue_(ReporterData* data, int col) const
{
    switch (col)
    {
        case CALLSIGN_COL:       return data->callsign;
        case GRID_SQUARE_COL:    return data->gridSquare;
        case DISTANCE_COL:       return data->distance;
        case HEADING_COL:        return data->heading;
        case VERSION_COL:        return data->version;
        case FREQUENCY_COL:      return data->freqString;
        case TX_MODE_COL:        return data->txMode;
        case STATUS_COL:         return data->status;
        case USER_MESSAGE_COL:   return data->userMessage;
        case LAST_TX_DATE_COL:   return data->lastTx;
        case LAST_RX_CALLSIGN_COL: return data->lastRxCallsign;
        case SNR_COL:            return data->snr;
        case LAST_UPDATE_DATE_COL: return data->lastUpdate;
        default:                 return "";
    }
}

bool FreeDVReporterDialog::FreeDVReporterDataModel::isHiddenByBand_(ReporterData* data)
{
    bool isHidden = false;

    if (currentBandFilter_ != FilterFrequency::BAND_ALL)
    {
        auto freq = data->frequency;
        auto bandForFreq = parent_->getFilterForFrequency_(freq);

        isHidden =  
            (bandForFreq != currentBandFilter_) ||
            (wxGetApp().appConfiguration.reportingConfiguration.freedvReporterBandFilterTracksFrequency &&
                wxGetApp().appConfiguration.reportingConfiguration.freedvReporterBandFilterTracksExactFreq &&
                freq != filteredFrequency_);
    }

    return isHidden;
}

bool FreeDVReporterDialog::FreeDVReporterDataModel::isFiltered_(ReporterData* data)
{
    if (isHiddenByBand_(data)) return true;
    bool quickFilter = quickFilterOn_ && !quickFilterConditions_.empty();
    if (savedFilterConditions_.empty() && !quickFilter) return false;

    auto row = filterRow_(data);
    auto now = wxDateTime::Now();
    return !ReporterFilter::MatchesAll(savedFilterConditions_, row, now) ||
           (quickFilter && !ReporterFilter::MatchesAll(quickFilterConditions_, row, now));
}

FreeDVReporterDialog::FreeDVReporterDataModel::FreeDVReporterDataModel(FreeDVReporterDialog* parent)
    : sortOnNextTimerInterval(false)
    , isConnected_(false)
    , parent_(parent)
    , currentBandFilter_(BAND_ALL)
    , filterSelfMessageUpdates_(false)
    , filteredFrequency_(0)
#if defined(__APPLE__)
    , columnsAutosized_(true)
#endif // defined(__APPLE__)
    , columnsNeedAutosize_(false)
    , columnsNeedWidthCheck_(false)
    , millisecondsRgx_(parent->MS_REMOVAL_RGX)
    , timezoneRgx_(parent->TIMEZONE_RGX)
    , decimalSeparator_(wxNumberFormatter::GetDecimalSeparator())
{
    // The filter itself is set by the window (see loadFilters_()).
}

FreeDVReporterDialog::FreeDVReporterDataModel::~FreeDVReporterDataModel()
{
    setReporter(nullptr);
    
    for (auto& kvp : allReporterData_)
    {
        delete kvp.second;
    }
    allReporterData_.clear();
}

void FreeDVReporterDialog::FreeDVReporterDataModel::setReporter(std::shared_ptr<FreeDVReporter> const& reporter)
{
    if (reporter_)
    {
        reporter_->setOnReporterConnectFn(FreeDVReporter::ReporterConnectionFn());
        reporter_->setOnReporterDisconnectFn(FreeDVReporter::ReporterConnectionFn());
        
        reporter_->setOnUserConnectFn(FreeDVReporter::ConnectionDataFn());
        reporter_->setOnUserDisconnectFn(FreeDVReporter::ConnectionDataFn());
        reporter_->setOnFrequencyChangeFn(FreeDVReporter::FrequencyChangeFn());
        reporter_->setOnSidebandChangeFn(FreeDVReporter::SidebandChangeFn());
        reporter_->setOnTransmitUpdateWithContainingModeFn(FreeDVReporter::TxUpdateWithContainingModeFn());
        reporter_->setOnReceiveUpdateFn(FreeDVReporter::RxUpdateFn());

        reporter_->setMessageUpdateFn(FreeDVReporter::MessageUpdateFn());
        reporter_->setConnectionSuccessfulFn(FreeDVReporter::ConnectionSuccessfulFn());
        reporter_->setAboutToShowSelfFn(FreeDVReporter::AboutToShowSelfFn());
        
        reporter_->setRecvEndFn(FreeDVReporter::RecvEndFn());
    }
    
    auto isChanged = reporter_ != reporter;
    reporter_ = reporter;
    
    if (isChanged)
    {
        if (reporter_)
        {
            reporter_->setOnReporterConnectFn(std::bind(&FreeDVReporterDialog::FreeDVReporterDataModel::onReporterConnect_, this));
            reporter_->setOnReporterDisconnectFn(std::bind(&FreeDVReporterDialog::FreeDVReporterDataModel::onReporterDisconnect_, this));
    
            reporter_->setOnUserConnectFn(std::bind(&FreeDVReporterDialog::FreeDVReporterDataModel::onUserConnectFn_, this, _1, _2, _3, _4, _5, _6, _7));
            reporter_->setOnUserDisconnectFn(std::bind(&FreeDVReporterDialog::FreeDVReporterDataModel::onUserDisconnectFn_, this, _1, _2, _3, _4, _5, _6, _7));
            reporter_->setOnFrequencyChangeFn(std::bind(&FreeDVReporterDialog::FreeDVReporterDataModel::onFrequencyChangeFn_, this, _1, _2, _3, _4, _5));
            reporter_->setOnSidebandChangeFn(std::bind(&FreeDVReporterDialog::FreeDVReporterDataModel::onSidebandChangeFn_, this, _1, _2));
            reporter_->setOnTransmitUpdateWithContainingModeFn(std::bind(&FreeDVReporterDialog::FreeDVReporterDataModel::onTransmitUpdateFn_, this, _1, _2, _3, _4, _5, _6, _7, _8));
            reporter_->setOnReceiveUpdateFn(std::bind(&FreeDVReporterDialog::FreeDVReporterDataModel::onReceiveUpdateFn_, this, _1, _2, _3, _4, _5, _6, _7));

            reporter_->setMessageUpdateFn(std::bind(&FreeDVReporterDialog::FreeDVReporterDataModel::onMessageUpdateFn_, this, _1, _2, _3));
            reporter_->setConnectionSuccessfulFn(std::bind(&FreeDVReporterDialog::FreeDVReporterDataModel::onConnectionSuccessfulFn_, this));
            reporter_->setAboutToShowSelfFn(std::bind(&FreeDVReporterDialog::FreeDVReporterDataModel::onAboutToShowSelfFn_, this));
            reporter_->setRecvEndFn(std::bind(&FreeDVReporterDialog::FreeDVReporterDataModel::onRecvEndFn_, this));
        }
        else
        {
            // Spot list no longer valid, delete the items currently on there.
            // In case there's anything else on the queue prior to this, let those
            // actions fully execute before clearing entries.
            log_debug("Reporter object set to null");
            std::unique_lock<std::mutex> lk(fnQueueMtx_);
            CallbackHandler handler;
            handler.fn = [this](CallbackHandler&) {
                clearAllEntries_();
            };

            fnQueue_.push_back(std::move(handler));
            parent_->CallAfter(std::bind(&FreeDVReporterDialog::FreeDVReporterDataModel::execQueuedAction_, this));
        }
    }
}

void FreeDVReporterDialog::FreeDVReporterDataModel::clearAllEntries_()
{
    std::unique_lock<std::recursive_mutex> lk(dataMtx_);
    assert(wxThread::IsMain());

    columnsNeedWidthCheck_ = true;

    // Every row is about to go, so a selection can't survive this either.
    if (parent_->m_listSpots->GetSelection().IsOk())
    {
        parent_->CallAfter([this]() { parent_->DeselectItem(); });
    }

    for (auto& row : allReporterData_)
    {
        if (row.second->isVisible)
        {
#if !defined(__linux__)
            // For non-Linux/GTK, isVisible must be set to false prior to removal
            // to avoid referencing deallocated memory during table updates (i.e.
            // by macOS when adjusting column widths).
            row.second->isVisible = false;
#endif // !defined(__linux__)
                
            wxDataViewItem dvi(row.second);
            ItemDeleted(wxDataViewItem(nullptr), dvi);
                
#if defined(__linux__)
            // For Linux/GTK, isVisible must still remain true during
            // actual removal from the GUI or else assertion failures
            // are thrown. We can set it to false once the item's removed.
            row.second->isVisible = false;
#endif // defined(__linux__)
        }

        // As in the user-disconnect handler: a tip still up for the row
        // would otherwise outlive it (and keep a pointer to it once it's
        // freed).
        parent_->forgetFrequencyTip_(wxDataViewItem(row.second));
        row.second->isPendingDelete = true;
        row.second->deleteTime = wxDateTime::Now();
    }
}

bool FreeDVReporterDialog::FreeDVReporterDataModel::HasDefaultCompare() const
{
    // Will compare by connect time if nothing is selected for sorting
    return true;
}

int FreeDVReporterDialog::FreeDVReporterDataModel::Compare (const wxDataViewItem &item1, const wxDataViewItem &item2, unsigned int column, bool ascending) const
{
    std::unique_lock<std::recursive_mutex> lk(const_cast<std::recursive_mutex&>(dataMtx_));
    assert(wxThread::IsMain());

    if (!item1.IsOk() || !item2.IsOk())
    {
        int result = 0;
        if (!item1.IsOk())
        {
            result = 1;
        }
        else
        {
            result = -1;
        }

        result *= ascending ? 1 : -1;
        return result;

    }
    auto leftData = (ReporterData*)item1.GetID();
    auto rightData = (ReporterData*)item2.GetID();

    // Numbers are compared rather than subtracted: the difference between
    // two of them needn't fit in (or survive being rounded to) an int.
    // Frequencies more than 2^31 Hz apart came out in the wrong order.
    auto compareNumbers = [](auto left, auto right) {
        return (left < right) ? -1 : ((left > right) ? 1 : 0);
    };

    int result = 0;
    switch(column)
    {
        case CALLSIGN_COL:
            result = leftData->callsign.CmpNoCase(rightData->callsign);
            break;
        case GRID_SQUARE_COL:
            result = leftData->gridSquare.CmpNoCase(rightData->gridSquare);
            break;
        case DISTANCE_COL:
            result = compareNumbers(leftData->distanceVal, rightData->distanceVal);
            break;
        case HEADING_COL:
            result = compareNumbers(leftData->headingVal, rightData->headingVal);
            break;
        case VERSION_COL:
            result = leftData->version.CmpNoCase(rightData->version);
            break;
        case FREQUENCY_COL:
            result = compareNumbers(leftData->frequency, rightData->frequency);
            break;
        case TX_MODE_COL:
            result = leftData->txMode.CmpNoCase(rightData->txMode);
            break;
        case STATUS_COL:
            result = leftData->status.CmpNoCase(rightData->status);
            break;
        case USER_MESSAGE_COL:
        {
            // Blank entries should drop to the bottom when sorting in ascending order.
            wxString leftCopy(leftData->userMessage);
            wxString rightCopy(rightData->userMessage);
            leftCopy.Trim(false);
            leftCopy.Trim(true);
            rightCopy.Trim(false);
            rightCopy.Trim(true);

            if (leftCopy == "" && rightCopy == "")
            {
                // Two blanks are equal; the tie-break below orders them.
                // (Answering 1 both ways breaks the sort's ordering rules,
                // which can crash it.)
                result = 0;
            }
            else if (leftCopy == "")
            {
                result = 1;
            }
            else if (rightCopy == "")
            {
                result = -1;
            }
            else
            {
                result = leftCopy.CmpNoCase(rightCopy);
            }
            break;
        }
        case LAST_TX_DATE_COL:
            if (leftData->lastTxDate.IsValid() && rightData->lastTxDate.IsValid())
            {
                if (leftData->lastTxDate.IsEarlierThan(rightData->lastTxDate))
                {
                    result = -1;
                }
                else if (leftData->lastTxDate.IsLaterThan(rightData->lastTxDate))
                {
                    result = 1;
                }
                else
                {
                    result = 0;
                }
            }
            else if (!leftData->lastTxDate.IsValid() && rightData->lastTxDate.IsValid())
            {
                result = -1;
            }
            else if (leftData->lastTxDate.IsValid() && !rightData->lastTxDate.IsValid())
            {
                result = 1;
            }
            else
            {
                result = 0;
            }
            break;
        case LAST_RX_CALLSIGN_COL:
            result = leftData->lastRxCallsign.CmpNoCase(rightData->lastRxCallsign);
            break;
        case SNR_COL:
            result = compareNumbers(leftData->snrVal, rightData->snrVal);
            break;
        case LAST_UPDATE_DATE_COL:
            if (leftData->lastUpdateDate.IsValid() && rightData->lastUpdateDate.IsValid())
            {
                if (leftData->lastUpdateDate.IsEarlierThan(rightData->lastUpdateDate))
                {
                    result = -1;
                }
                else if (leftData->lastUpdateDate.IsLaterThan(rightData->lastUpdateDate))
                {
                    result = 1;
                }
                else
                {
                    result = 0;
                }
            }
            else if (!leftData->lastUpdateDate.IsValid() && rightData->lastUpdateDate.IsValid())
            {
                result = -1;
            }
            else if (leftData->lastUpdateDate.IsValid() && !rightData->lastUpdateDate.IsValid())
            {
                result = 1;
            }
            else
            {
                result = 0;
            }
            break;
        case (unsigned)-1:
            if (leftData->connectTime.IsEarlierThan(rightData->connectTime))
            {
                result = -1;
            }
            else if (leftData->connectTime.IsLaterThan(rightData->connectTime))
            {
                result = 1;
            }
            else
            {
                result = 0;
            }
            break;
        default:
            assert(false);
            break;
    }

    if (result == 0 && column != (unsigned)-1)
    {
        // Also compare by connect time to ensure that we have a sort that
        // appears stable.
        if (leftData->connectTime.IsEarlierThan(rightData->connectTime))
        {
            result = -1;
        }
        else if (leftData->connectTime.IsLaterThan(rightData->connectTime))
        {
            result = 1;
        }
        else
        {
            result = 0;
        }
    }

    if (result == 0)
    {
        // As a last-ditch effort to prevent returning 0, use the pointer
        // values. Recommended by wxWidgets documentation.
        wxUIntPtr id1 = wxPtrToUInt(item1.GetID());
        wxUIntPtr id2 = wxPtrToUInt(item2.GetID());
        result = (ascending == (id1 > id2)) ? 1 : -1;
    }

    if (!ascending)
    {
        result = -result;
    }
    
    return result;
}

bool FreeDVReporterDialog::FreeDVReporterDataModel::GetAttr (const wxDataViewItem &item, unsigned int col, wxDataViewItemAttr &attr) const
{
    std::unique_lock<std::recursive_mutex> lk(const_cast<std::recursive_mutex&>(dataMtx_));
    bool result = false;
    assert(wxThread::IsMain());
    
    if (item.IsOk())
    {
        auto row = (ReporterData*)item.GetID();
        
        if (col < RIGHTMOST_COL)
        {
            if (row->backgroundColor.IsOk())
            {
                attr.SetBackgroundColour(row->backgroundColor);
                result = true;
            }
            if (row->foregroundColor.IsOk())
            {
                attr.SetColour(row->foregroundColor);
                result = true;
            }
        }
    }

    return result;
}

unsigned int FreeDVReporterDialog::FreeDVReporterDataModel::GetChildren (const wxDataViewItem &item, wxDataViewItemArray &children) const
{
    assert(wxThread::IsMain());
    if (item.IsOk())
    {
        // No children.
        return 0;
    }
    else
    {
        std::unique_lock<std::recursive_mutex> lk(const_cast<std::recursive_mutex&>(dataMtx_));
        int count = 0;
        for (auto& row : allReporterData_)
        {
            if (row.second->isVisible && !row.second->isPendingDelete)
            {
                count++;
                
                wxDataViewItem newItem(row.second);
                children.Add(newItem);
            }
        }

        return count;
    }
}

wxDataViewItem FreeDVReporterDialog::FreeDVReporterDataModel::GetParent (const wxDataViewItem &) const
{
    // Return root item
    return wxDataViewItem(nullptr);
}

#if !wxCHECK_VERSION(3,2,0)
unsigned int FreeDVReporterDialog::FreeDVReporterDataModel::GetColumnCount () const
{
    return RIGHTMOST_COL + 1;
}

wxString FreeDVReporterDialog::FreeDVReporterDataModel::GetColumnType (unsigned int) const
{
    wxVariant tmp("");
    return tmp.GetType();   
}
#endif // !wxCHECK_VERSION(3,2,0)


void FreeDVReporterDialog::FreeDVReporterDataModel::GetValue (wxVariant &variant, const wxDataViewItem &item, unsigned int col) const
{
    std::unique_lock<std::recursive_mutex> lk(const_cast<std::recursive_mutex&>(dataMtx_));
    assert(wxThread::IsMain());
    if (item.IsOk())
    {
        auto row = (ReporterData*)item.GetID();
        switch (col)
        {
            case CALLSIGN_COL:
                variant = wxVariant(row->callsign);
                break;
            case GRID_SQUARE_COL:
                variant = wxVariant(row->gridSquare);
                break;
            case DISTANCE_COL:
                variant = wxVariant(row->distance);
                break;
            case HEADING_COL:
                variant = wxVariant(row->heading);
                break;
            case VERSION_COL:
                variant = wxVariant(row->version);
                break;
            case FREQUENCY_COL:
                variant = wxVariant(row->freqString);
                break;
            case STATUS_COL:
                variant = wxVariant(row->status);
                break;
            case USER_MESSAGE_COL:
                variant = wxVariant(row->userMessage);
                break;
            case LAST_TX_DATE_COL:
                variant = wxVariant(row->lastTx);
                break;
            case LAST_RX_CALLSIGN_COL:
                variant = wxVariant(row->lastRxCallsign);
                break;
            case SNR_COL:
                variant = wxVariant(row->snr);
                break;
            case LAST_UPDATE_DATE_COL:
                variant = wxVariant(row->lastUpdate);
                break;
            case TX_MODE_COL:
                variant = wxVariant(row->txMode);
                break;
            case RIGHTMOST_COL:
                variant = wxVariant("");
                break;
            default:
                variant = wxVariant("NOT VALID");
                break;
        }
    }
}

bool FreeDVReporterDialog::FreeDVReporterDataModel::IsContainer (const wxDataViewItem &item) const
{
    // Single-level (i.e. no children)
    return !item.IsOk();
}

bool FreeDVReporterDialog::FreeDVReporterDataModel::SetValue (const wxVariant &, const wxDataViewItem &, unsigned int)
{
    // I think this can just return false without changing anything as this is read-only (other than what comes from the server).
    return false;
}

void FreeDVReporterDialog::FreeDVReporterDataModel::refreshAllRows()
{
    std::unique_lock<std::recursive_mutex> lk(dataMtx_);

#if defined(WIN32)
    bool doAutoSizeColumns = false;
#endif // defined(WIN32)
    
    wxDataViewItemArray itemsAdded;
    wxDataViewItemArray itemsDeleted;
    wxDataViewItem currentSelection = parent_->m_listSpots->GetSelection();
    bool selectionRemoved = false;
    
    for (auto& kvp : allReporterData_)
    {
    	if (kvp.second->isPendingDelete)
    	{
    	    continue;
    	}

        bool updated = false;
        wxString frequencyString = frequencyDisplayString_(kvp.second->frequency);
        
        updated |= kvp.second->freqString != frequencyString;
        kvp.second->freqString = frequencyString;

        // Refresh cardinal vs. degree directions. (There's no direction to
        // or from somewhere that isn't a usable grid square.)
        if (wxGetApp().appConfiguration.reportingConfiguration.reportingGridSquare != kvp.second->gridSquare &&
            GridSquare::IsValid(kvp.second->gridSquare) &&
            GridSquare::IsValid(wxGetApp().appConfiguration.reportingConfiguration.reportingGridSquare))
        {
            wxString newHeading;
            if (wxGetApp().appConfiguration.reportingConfiguration.reportingDirectionAsCardinal)
            {
                newHeading = GridSquare::CardinalDirection(kvp.second->headingVal);
            }
            else
            {
                newHeading = wxNumberFormatter::ToString(kvp.second->headingVal, 0);
            }

            updated |= kvp.second->heading != newHeading;
            kvp.second->heading = newHeading;
        }

        // Refresh filter state
        bool newVisibility = !isFiltered_(kvp.second);
        if (newVisibility != kvp.second->isVisible)
        {
            kvp.second->isVisible = newVisibility;
            if (newVisibility)
            {
                // Text may have changed while the row was hidden.
                kvp.second->cellTextsStale = true;

                itemsAdded.Add(wxDataViewItem(kvp.second));
#if defined(WIN32)
                doAutoSizeColumns = true;
#endif // defined(WIN32)
            }
            else
            {
                wxDataViewItem dvi(kvp.second);
                itemsDeleted.Add(dvi);
                
                if (currentSelection.IsOk() && currentSelection.GetID() == dvi.GetID())
                {
                    // Selection no longer valid
                    currentSelection = wxDataViewItem(nullptr);
                    selectionRemoved = true;
                }
            }
            sortOnNextTimerInterval = true;
        }
        else if (updated && kvp.second->isVisible)
        {
            kvp.second->isPendingUpdate = true;
        }
    }
    
    if (itemsDeleted.size() > 0 || itemsAdded.size() > 0)
    {
        Cleared(); // avoids spurious errors on macOS
        columnsNeedWidthCheck_ = true;
        if (currentSelection.IsOk())
        {
            // Reselect after redraw
            parent_->CallAfter([&, currentSelection]() {
                parent_->m_listSpots->Select(currentSelection);
            });
        }
        else if (selectionRemoved)
        {
            // As in updateHighlights(): don't let macOS move the selection
            // on to a row the user never chose.
            parent_->CallAfter([this]() { parent_->DeselectItem(); });
        }
    }
    
#if defined(WIN32)
    if (doAutoSizeColumns && maxTextWidthsChanged_())
    {
        // Only auto-resize columns on Windows due to known rendering bugs. Trying to do so on other
        // platforms causes excessive CPU usage for no benefit.
        parent_->autosizeColumns();
    }
#endif // defined(WIN32)
}

void FreeDVReporterDialog::FreeDVReporterDataModel::requestQSY(wxDataViewItem selectedItem, uint64_t, wxString const& customText)
{
    if (reporter_ && selectedItem.IsOk())
    {
        auto row = (ReporterData*)selectedItem.GetID();
        reporter_->requestQSY(row->sid, wxGetApp().appConfiguration.reportingConfiguration.reportingFrequency, (const char*)customText.ToUTF8());
    }
}

// =================================================================================
// Note: these methods below do not run under the UI thread, so we need to make sure
// UI actions happen there.
// =================================================================================

void FreeDVReporterDialog::FreeDVReporterDataModel::onReporterConnect_()
{
    std::unique_lock<std::mutex> lk(fnQueueMtx_);
    CallbackHandler handler;
    handler.fn = [this](CallbackHandler&) {
        log_debug("Connected to server");
        filterSelfMessageUpdates_ = false;
        clearAllEntries_();
    };

    fnQueue_.push_back(std::move(handler));
    parent_->CallAfter(std::bind(&FreeDVReporterDialog::FreeDVReporterDataModel::execQueuedAction_, this));
}

void FreeDVReporterDialog::FreeDVReporterDataModel::onReporterDisconnect_()
{
    std::unique_lock<std::mutex> lk(fnQueueMtx_);
    CallbackHandler handler;
    handler.fn = [this](CallbackHandler&) {
        log_debug("Disconnected from server");
        isConnected_ = false;
        filterSelfMessageUpdates_ = false;
        clearAllEntries_();
    };

    fnQueue_.push_back(std::move(handler));
    parent_->CallAfter(std::bind(&FreeDVReporterDialog::FreeDVReporterDataModel::execQueuedAction_, this));
}

void FreeDVReporterDialog::FreeDVReporterDataModel::onUserConnectFn_(std::string sid, std::string lastUpdate, std::string callsign, std::string gridSquare, std::string version, bool rxOnly, std::string connectTime)
{
    std::unique_lock<std::mutex> lk(fnQueueMtx_);
    CallbackHandler handler;
    handler.sid = std::move(sid);
    handler.lastUpdate = std::move(lastUpdate);
    handler.callsign = std::move(callsign);
    handler.gridSquare = std::move(gridSquare);
    handler.version = std::move(version);
    handler.rxOnly = rxOnly;
    handler.connectTime = std::move(connectTime);

    handler.fn = [this](CallbackHandler& handler) {
        std::unique_lock<std::recursive_mutex> lk(const_cast<std::recursive_mutex&>(dataMtx_));
        assert(wxThread::IsMain());

        std::string sid = std::move(handler.sid);
        std::string lastUpdate = std::move(handler.lastUpdate);
        std::string callsign = std::move(handler.callsign);
        std::string gridSquare = std::move(handler.gridSquare);
        std::string version = std::move(handler.version);
        std::string connectTime = std::move(handler.connectTime);
        bool rxOnly = handler.rxOnly;

        log_debug("User connected: %s (%s) with SID %s", callsign.c_str(), gridSquare.c_str(), sid.c_str());

        // Initially populate stored report data, but don't add to the viewable list just yet. 
        // We only add on frequency update and only if the filters check out.
        ReporterData* temp = new ReporterData;
        assert(temp != nullptr);
        
        // Limit grid square display to six characters.
        wxString gridSquareWxString = wxString(gridSquare).Left(6);
        
        temp->sid = sid;
        temp->callsign = wxString(callsign).Upper();
        temp->gridSquare = gridSquareWxString.Left(2).Upper() + gridSquareWxString.Mid(2, 2);

        // Lowercase final letters of grid square per standard.
        if (gridSquareWxString.Length() >= 6)
        {
            temp->gridSquare += gridSquareWxString.Mid(4, 2).Lower();
        }

        // Both ends need a usable grid square. (The user's own is whatever
        // was typed into the options and so may be incomplete.)
        bool validCharactersInGridSquare = GridSquare::IsValid(temp->gridSquare);
        bool validOwnGridSquare = GridSquare::IsValid(wxGetApp().appConfiguration.reportingConfiguration.reportingGridSquare);

        if (!validOwnGridSquare || !validCharactersInGridSquare)
        {
            // Invalid grid square means we can't calculate a distance.
            temp->distance = parent_->UNKNOWN_STR;
            temp->distanceVal = 0;
            temp->heading = parent_->UNKNOWN_STR;
            temp->headingVal = 0;
        }
        else
        {
            temp->distanceVal = GridSquare::DistanceInKm(wxGetApp().appConfiguration.reportingConfiguration.reportingGridSquare, gridSquareWxString);

            if (!wxGetApp().appConfiguration.reportingConfiguration.useMetricDistances)
            {
                // Convert to miles for those who prefer it
                // (GridSquare::DistanceInKm() returns distance in km).
                temp->distanceVal *= 0.621371;
            }

            temp->distance = wxNumberFormatter::ToString(temp->distanceVal, 0);

            if (wxGetApp().appConfiguration.reportingConfiguration.reportingGridSquare == gridSquareWxString)
            {
                temp->headingVal = 0;
                temp->heading = parent_->UNKNOWN_STR;
            }
            else
            {
                temp->headingVal = GridSquare::BearingInDegrees(wxGetApp().appConfiguration.reportingConfiguration.reportingGridSquare, gridSquareWxString);
                if (wxGetApp().appConfiguration.reportingConfiguration.reportingDirectionAsCardinal)
                {
                    temp->heading = GridSquare::CardinalDirection(temp->headingVal);
                }
                else
                {
                    temp->heading = wxNumberFormatter::ToString(temp->headingVal, 0);
                }
            }
        }

        temp->version = version;
        temp->freqString = parent_->UNKNOWN_STR;
        temp->userMessage = parent_->UNKNOWN_STR;
        temp->transmitting = false;
        
        if (rxOnly)
        {
            temp->status = RX_ONLY_STATUS;
            temp->txMode = parent_->UNKNOWN_STR;
            temp->lastTx = parent_->UNKNOWN_STR;
        }
        else
        {
            temp->status = parent_->UNKNOWN_STR;
            temp->txMode = parent_->UNKNOWN_STR;
            temp->lastTx = parent_->UNKNOWN_STR;
        }
        
        temp->lastRxCallsign = parent_->UNKNOWN_STR;
        temp->lastRxMode = parent_->UNKNOWN_STR;
        temp->snrVal = UNKNOWN_SNR_VAL;
        temp->snr = parent_->UNKNOWN_STR + wxT("  ");
        
        // Default to sane colors for rows. If we need to highlight, the timer will change
        // these later. 
        //
#if defined(__APPLE__)
        // To ensure that the columns don't have a different color than the rest of the control.
        // Needed mainly for macOS.
        temp->backgroundColor = wxColour(wxTransparentColour);
#else
        temp->backgroundColor = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW);
#endif // defined(__APPLE__)
        temp->foregroundColor = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT);

        auto lastUpdateTime = makeValidTime_(lastUpdate, temp->lastUpdateDate);
        temp->lastUpdate = lastUpdateTime;
        makeValidTime_(connectTime, temp->connectTime);
        // defer visibility until timer update
        temp->isVisible = false;
        temp->isPendingUpdate = false;

        temp->isPendingDelete = false;
        
        auto existsIter = allReporterData_.find(sid);
        if (existsIter != allReporterData_.end())
        {
            if (!existsIter->second->isPendingDelete)
            {
                // Duplicate of a user we already have (and may be showing).
                // Keep the existing entry: freeing it here would leave the
                // list control holding a dangling item.
                if (!isConnected_)
                {
                    log_warn("Received duplicate user during connection process");
                }
                else
                {
                    log_warn("Received duplicate user %s with SID %s", callsign.c_str(), sid.c_str());
                }
                delete temp;
                return;
            }
            
            // Pending deletion prior to reconnect, so go ahead and delete now.
            // (Pending-delete entries have already been removed from the list.)
            delete existsIter->second;
        }
        allReporterData_[sid] = temp;
    };

    fnQueue_.push_back(std::move(handler));
}

void FreeDVReporterDialog::FreeDVReporterDataModel::onConnectionSuccessfulFn_()
{
    std::unique_lock<std::mutex> lk(fnQueueMtx_);

    CallbackHandler handler;
    handler.fn = [this](CallbackHandler&) {
        std::unique_lock<std::recursive_mutex> lk(const_cast<std::recursive_mutex&>(dataMtx_));

        log_debug("Fully connected to server");

        // Enable highlighting now that we're fully connected.
        isConnected_ = true;
    };

    fnQueue_.push_back(std::move(handler));
}

void FreeDVReporterDialog::FreeDVReporterDataModel::onUserDisconnectFn_(std::string sid, std::string const&, std::string const&, std::string const&, std::string const&, bool, std::string const&)
{
    std::unique_lock<std::mutex> lk(fnQueueMtx_);

    CallbackHandler handler;
    handler.sid = std::move(sid);
    handler.fn = [this](CallbackHandler& handler) {
        std::unique_lock<std::recursive_mutex> lk(const_cast<std::recursive_mutex&>(dataMtx_));
        assert(wxThread::IsMain());

        std::string sid = std::move(handler.sid);
        log_debug("User with SID %s disconnected", sid.c_str());

        auto iter = allReporterData_.find(sid);
        if (iter != allReporterData_.end())
        {
            auto item = iter->second;
            if (item->isVisible)
            {
                wxDataViewItem dvi(item);
                bool wasSelected = parent_->m_listSpots->GetSelection().GetID() == dvi.GetID();

#if !defined(__linux__)
                // For non-Linux/GTK, isVisible must be set to false prior to removal
                // to avoid referencing deallocated memory during table updates (i.e.
                // by macOS when adjusting column widths).
                item->isVisible = false;
#endif // !defined(__linux__)
                
                ItemDeleted(wxDataViewItem(nullptr), dvi);
                
#if defined(__linux__)
                // For Linux/GTK, isVisible must still remain true during
                // actual removal from the GUI or else assertion failures
                // are thrown. We can set it to false once the item's removed.
                item->isVisible = false;
#endif // defined(__linux__)

                columnsNeedWidthCheck_ = true;

                if (wasSelected)
                {
                    // As in updateHighlights(): leave nothing selected rather
                    // than whatever row macOS moves the selection on to, and
                    // turn off Request QSY with it.
                    parent_->CallAfter([this]() { parent_->DeselectItem(); });
                }
            }
            // Its row's no longer under the pointer.
            parent_->forgetFrequencyTip_(wxDataViewItem(item));
            item->isPendingDelete = true;
            item->deleteTime = wxDateTime::Now();
        }
    };

    fnQueue_.push_back(std::move(handler));
}

void FreeDVReporterDialog::FreeDVReporterDataModel::onFrequencyChangeFn_(std::string sid, std::string lastUpdate, std::string const&, std::string const&, uint64_t frequencyHz)
{
    std::unique_lock<std::mutex> lk(fnQueueMtx_);
    CallbackHandler handler;
    handler.sid = std::move(sid);
    handler.frequencyHz = frequencyHz;
    handler.lastUpdate = std::move(lastUpdate);
    handler.fn = [this](CallbackHandler& handler) {
        std::unique_lock<std::recursive_mutex> lk(const_cast<std::recursive_mutex&>(dataMtx_));
       
        std::string sid = std::move(handler.sid);
        uint64_t frequencyHz = handler.frequencyHz;
        std::string lastUpdate = std::move(handler.lastUpdate);
 
        auto iter = allReporterData_.find(sid);
        if (iter != allReporterData_.end())
        {
            if (iter->second->isPendingDelete)
            {
                log_warn("Got frequency change for user pending deletion (%s/%s, SID %s)", (const char*)iter->second->callsign.ToUTF8(), (const char*)iter->second->gridSquare.ToUTF8(), iter->second->sid.c_str());
                return;
            }

            wxString frequencyString = frequencyDisplayString_(frequencyHz);
            auto lastUpdateTime = makeValidTime_(lastUpdate, iter->second->lastUpdateDate);

            auto sortingColumn = parent_->m_listSpots->GetSortingColumn();
            bool isChanged = 
                (isSortingColumn_(sortingColumn, FREQUENCY_COL) && iter->second->frequency != frequencyHz) ||
                (isSortingColumn_(sortingColumn, LAST_UPDATE_DATE_COL) && iter->second->lastUpdate != lastUpdateTime);
            bool isDataChanged = 
                (iter->second->frequency != frequencyHz ||
                 iter->second->lastUpdate != lastUpdateTime);
            
            iter->second->frequency = frequencyHz;
            iter->second->freqString = frequencyString;
            iter->second->lastUpdate = lastUpdateTime;

            if (iter->second->isVisible)
            {            
                iter->second->isPendingUpdate = isDataChanged;
                sortOnNextTimerInterval |= isChanged;
            }
            parent_->refreshFrequencyTip_(wxDataViewItem(iter->second));
        }
    };

    fnQueue_.push_back(std::move(handler));
}

void FreeDVReporterDialog::FreeDVReporterDataModel::onSidebandChangeFn_(std::string sid, IReporter::Sideband sideband)
{
    std::unique_lock<std::mutex> lk(fnQueueMtx_);
    CallbackHandler handler;
    handler.sid = std::move(sid);
    handler.sideband = sideband;
    handler.fn = [this](CallbackHandler& handler) {
        std::unique_lock<std::recursive_mutex> lk(const_cast<std::recursive_mutex&>(dataMtx_));

        auto iter = allReporterData_.find(handler.sid);
        if (iter == allReporterData_.end() || iter->second->isPendingDelete ||
            iter->second->sideband == handler.sideband)
        {
            return;
        }

        // Only kept for the Frequency cell's tooltip (and for following the
        // station's sideband on double-click): the row itself doesn't change.
        iter->second->sideband = handler.sideband;
        parent_->refreshFrequencyTip_(wxDataViewItem(iter->second));
    };

    fnQueue_.push_back(std::move(handler));
}

void FreeDVReporterDialog::FreeDVReporterDataModel::onTransmitUpdateFn_(std::string sid, std::string lastUpdate, std::string const&, std::string const&, std::string txMode, bool transmitting, std::string lastTxDate, std::string containingMode)
{
    std::unique_lock<std::mutex> lk(fnQueueMtx_);
    CallbackHandler handler;
    handler.sid = std::move(sid);
    handler.txMode = std::move(txMode);
    handler.containingMode = std::move(containingMode);
    handler.transmitting = transmitting;
    handler.lastTxDate = std::move(lastTxDate);
    handler.lastUpdate = std::move(lastUpdate);
    handler.fn = [this](CallbackHandler& handler) {
        std::unique_lock<std::recursive_mutex> lk(const_cast<std::recursive_mutex&>(dataMtx_));
   
        std::string sid = std::move(handler.sid);
        std::string txMode = std::move(handler.txMode);
        bool transmitting = handler.transmitting;
        std::string lastTxDate = std::move(handler.lastTxDate);
        std::string lastUpdate = std::move(handler.lastUpdate); 

        // The mode this station's FreeDV mode is carried in, if it reports
        // one: shown along with the mode itself, e.g. "RADEV2 (NBeeTV)".
        if (!handler.containingMode.empty())
        {
            txMode += " (" + handler.containingMode + ")";
        }

        auto iter = allReporterData_.find(sid);
        if (iter != allReporterData_.end())
        {
            if (iter->second->isPendingDelete)
            {
                log_warn("Got TX change for user pending deletion (%s/%s, SID %s)", (const char*)iter->second->callsign.ToUTF8(), (const char*)iter->second->gridSquare.ToUTF8(), iter->second->sid.c_str());
                return;
            }

            bool isChanged = iter->second->transmitting != transmitting;
            bool isDataChanged = isChanged;
            
            iter->second->transmitting = transmitting;
        
            auto sortingColumn = parent_->m_listSpots->GetSortingColumn();
            std::string txStatus = "RX";
            if (transmitting)
            {
                txStatus = "TX";
            }
        
            if (iter->second->status != RX_ONLY_STATUS)
            {
                isChanged |=
                    (isSortingColumn_(sortingColumn, STATUS_COL) && iter->second->status != txStatus) ||
                    (isSortingColumn_(sortingColumn, TX_MODE_COL) && iter->second->txMode != txMode);
                isDataChanged |=
                    iter->second->status != txStatus ||
                    iter->second->txMode != txMode;
                
                iter->second->status = txStatus;
                iter->second->txMode = txMode;
            
                auto lastTxTime = makeValidTime_(lastTxDate, iter->second->lastTxDate);
                isChanged |= (isSortingColumn_(sortingColumn, LAST_TX_DATE_COL) && iter->second->lastTx != lastTxTime);
                isDataChanged |= iter->second->lastTx != lastTxTime;
                iter->second->lastTx = lastTxTime;
            }
        
            auto lastUpdateTime = makeValidTime_(lastUpdate, iter->second->lastUpdateDate);
            iter->second->lastUpdate = lastUpdateTime;

            if (iter->second->isVisible)
            { 
                iter->second->isPendingUpdate = isDataChanged;
                sortOnNextTimerInterval |= isChanged;
            }
        }
    };

    fnQueue_.push_back(std::move(handler));
}

void FreeDVReporterDialog::FreeDVReporterDataModel::onReceiveUpdateFn_(std::string sid, std::string lastUpdate, std::string const&, std::string const&, std::string receivedCallsign, float snr, std::string rxMode)
{
    std::unique_lock<std::mutex> lk(fnQueueMtx_);
    CallbackHandler handler;
    handler.sid = std::move(sid);
    handler.lastUpdate = std::move(lastUpdate);
    handler.receivedCallsign = std::move(receivedCallsign);
    handler.snr = snr;
    handler.rxMode = std::move(rxMode);
    handler.fn = [this](CallbackHandler& handler) {
        std::unique_lock<std::recursive_mutex> lk(const_cast<std::recursive_mutex&>(dataMtx_));
   
        std::string sid = std::move(handler.sid);
        std::string lastUpdate = std::move(handler.lastUpdate);
        std::string receivedCallsign = std::move(handler.receivedCallsign);
        float snr = handler.snr;
        std::string rxMode = std::move(handler.rxMode);
 
        auto iter = allReporterData_.find(sid);
        if (iter != allReporterData_.end())
        {            
            if (iter->second->isPendingDelete)
            {
                log_warn("Got RX change for user pending deletion (%s/%s, SID %s)", (const char*)iter->second->callsign.ToUTF8(), (const char*)iter->second->gridSquare.ToUTF8(), iter->second->sid.c_str());
                return;
            }

            wxString receivedCallsignWx(receivedCallsign);
            wxString rxModeWx(rxMode);

            auto sortingColumn = parent_->m_listSpots->GetSortingColumn();
            bool isChanged = 
                (isSortingColumn_(sortingColumn, LAST_RX_CALLSIGN_COL) && iter->second->lastRxCallsign != receivedCallsignWx);
            bool isDataChanged =
                iter->second->lastRxCallsign != receivedCallsignWx ||
                iter->second->lastRxMode != rxModeWx;
            
            iter->second->lastRxCallsign = receivedCallsignWx;
            iter->second->lastRxMode = rxModeWx;

            wxString snrString = formatSnr_(snr) + wxT("  ");
            if (receivedCallsign == "" && rxMode == "")
            {
                // Frequency change--blank out SNR too.
                isChanged |=
                    (isSortingColumn_(sortingColumn, LAST_RX_CALLSIGN_COL) && iter->second->lastRxCallsign != parent_->UNKNOWN_STR) ||
                    (isSortingColumn_(sortingColumn, SNR_COL) && iter->second->snr != parent_->UNKNOWN_STR) ||
                    iter->second->lastRxDate.IsValid();
                isDataChanged |=
                    iter->second->lastRxCallsign != parent_->UNKNOWN_STR ||
                    iter->second->lastRxMode != parent_->UNKNOWN_STR ||
                    iter->second->snr != parent_->UNKNOWN_STR ||
                    iter->second->lastRxDate.IsValid();
                
                iter->second->lastRxCallsign = parent_->UNKNOWN_STR;
                iter->second->lastRxMode = parent_->UNKNOWN_STR;
                iter->second->snrVal = UNKNOWN_SNR_VAL;
                iter->second->snr = parent_->UNKNOWN_STR;
                iter->second->lastRxDate = wxDateTime(wxInvalidDateTime);
            }
            else
            {
                isChanged |=
                    (isSortingColumn_(sortingColumn, SNR_COL) && iter->second->snr != snrString);
                isDataChanged |=
                    iter->second->snr != snrString;
                
                iter->second->snrVal = snr;
                iter->second->snr = snrString;
                iter->second->lastRxDate = wxDateTime::Now();
            }
       
            auto lastUpdateTime = makeValidTime_(lastUpdate, iter->second->lastUpdateDate);
            iter->second->lastUpdate = lastUpdateTime;
        
            if (iter->second->isVisible)
            { 
                iter->second->isPendingUpdate = isDataChanged;
                sortOnNextTimerInterval |= isChanged;
            }
        }
    };

    fnQueue_.push_back(std::move(handler));
}

void FreeDVReporterDialog::FreeDVReporterDataModel::onMessageUpdateFn_(std::string sid, std::string lastUpdate, std::string message)
{
    std::unique_lock<std::mutex> lk(fnQueueMtx_);
    CallbackHandler handler;
    handler.sid = std::move(sid);
    handler.lastUpdate = std::move(lastUpdate);
    handler.message = std::move(message);
    handler.fn = [this](CallbackHandler& handler) {
        std::unique_lock<std::recursive_mutex> lk(const_cast<std::recursive_mutex&>(dataMtx_));
   
        std::string sid = std::move(handler.sid);
        std::string lastUpdate = std::move(handler.lastUpdate); 
        std::string message = std::move(handler.message);

        auto iter = allReporterData_.find(sid);
        if (iter != allReporterData_.end())
        {        
            if (iter->second->isPendingDelete)
            {
                log_warn("Got message change for user pending deletion (%s/%s, SID %s)", (const char*)iter->second->callsign.ToUTF8(), (const char*)iter->second->gridSquare.ToUTF8(), iter->second->sid.c_str());
                return;
            }

            auto sortingColumn = parent_->m_listSpots->GetSortingColumn();
            bool isChanged = false;
            if (message.size() == 0)
            {
                isChanged |= (isSortingColumn_(sortingColumn, USER_MESSAGE_COL) && iter->second->userMessage != parent_->UNKNOWN_STR);
                iter->second->userMessage = parent_->UNKNOWN_STR;
            }
            else
            {
                auto msgAsWxString = wxString::FromUTF8(message.c_str());
                isChanged |= (isSortingColumn_(sortingColumn, USER_MESSAGE_COL) && iter->second->userMessage != msgAsWxString);
                iter->second->userMessage = msgAsWxString;
            }
        
            auto lastUpdateTime = makeValidTime_(lastUpdate, iter->second->lastUpdateDate);
            iter->second->lastUpdate = lastUpdateTime;

            // Only highlight on non-empty messages.
            bool ourCallsign = iter->second->callsign == wxGetApp().appConfiguration.reportingConfiguration.reportingCallsign;
            bool filteringSelf = ourCallsign && filterSelfMessageUpdates_;
        
            if (message.size() > 0 && !filteringSelf)
            {
                iter->second->lastUpdateUserMessage = iter->second->lastUpdateDate;
            }
            else if (ourCallsign && filteringSelf)
            {
                // Filter only until we show up again, then return to normal behavior.
                filterSelfMessageUpdates_ = false;
            }
       
            if (iter->second->isVisible)
            {
                iter->second->isPendingUpdate = true;
                sortOnNextTimerInterval |= isChanged;
            }
        }
    };

    fnQueue_.push_back(std::move(handler));
}

void FreeDVReporterDialog::FreeDVReporterDataModel::onAboutToShowSelfFn_()
{
    std::unique_lock<std::mutex> lk(fnQueueMtx_);

    CallbackHandler handler;
    handler.fn = [this](CallbackHandler&) {
        filterSelfMessageUpdates_ = true;
    };

    fnQueue_.push_back(std::move(handler));
    parent_->CallAfter(std::bind(&FreeDVReporterDialog::FreeDVReporterDataModel::execQueuedAction_, this));
}

void FreeDVReporterDialog::FreeDVReporterDataModel::onRecvEndFn_()
{
    std::unique_lock<std::mutex> lk(fnQueueMtx_);
    if (fnQueue_.size() > 0)
    {
        parent_->CallAfter(std::bind(&FreeDVReporterDialog::FreeDVReporterDataModel::execQueuedAction_, this));
    }
}
