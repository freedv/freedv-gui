//=========================================================================
// Name:            dlg_reporter_filters.h
// Purpose:         Edits one of the FreeDV Reporter window's Saved Filters
//                  (issue #1101).
//
// Authors:         Mooneer Salem
// License:
//
//  All rights reserved.
//
//  This program is free software; you can redistribute it and/or modify
//  it under the terms of the GNU General Public License version 2.1,
//  as published by the Free Software Foundation.  This program is
//  distributed in the hope that it will be useful, but WITHOUT ANY
//  WARRANTY; without even the implied warranty of MERCHANTABILITY or
//  FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License
//  for more details.
//
//  You should have received a copy of the GNU General Public License
//  along with this program; if not, see <http://www.gnu.org/licenses/>.
//
//=========================================================================

#ifndef DLG_REPORTER_FILTERS_H
#define DLG_REPORTER_FILTERS_H

#include <functional>
#include <utility>
#include <vector>

#include <wx/wx.h>
#include <wx/scrolwin.h>
#include <wx/tglbtn.h>

#include "../util/ReporterFilter.h"

// A Saved Filter's name, description and table of conditions -- option,
// condition, value -- that a station has to meet to be listed. Nothing
// changes in the FreeDV Reporter window until it's saved. It isn't modal, so
// the rest of FreeDV (e.g. the Time-Out Timer's warning) can still be used
// while it's open; it destroys itself when closed.
class ReporterFilterEditor : public wxDialog
{
public:
    struct Callbacks
    {
        // How many stations the conditions would leave listed, of how many.
        std::function<std::pair<int, int>(ReporterFilter::Conditions const&)> countShown;

        // The values a column currently has, to choose from (e.g. modes).
        std::function<std::vector<wxString>(ReporterFilter::Field)> currentValues;

        // Whether there's already a filter with a name, whatever its case.
        std::function<bool(wxString const&)> isNameTaken;

        // Saves the filter, in place of the one being edited if replace is
        // set (i.e. not for a new one, or Save as new). The editor stays
        // open if this returns false.
        std::function<bool(ReporterFilterEditor&, bool replace)> save;

        // The editor has closed (and is about to be destroyed).
        std::function<void()> closed;
    };

    // Edits a filter, or makes a new one if it has no name. The idle time is
    // what an Idle condition starts with.
    ReporterFilterEditor(wxWindow* parent, ReporterFilter::NamedSet const& filter, bool metricDistances,
                         bool frequencyInKhz, int idleMinutes, Callbacks callbacks);

    // What's in the editor now.
    ReporterFilter::NamedSet getFilter() const;

    // Stops it calling back, for when what it calls back is going away.
    void detach() { callbacks_ = Callbacks(); }

private:
    // A row as shown: the value is as typed, in the units shown.
    struct RowState
    {
        ReporterFilter::Field field;
        ReporterFilter::Op op;
        wxString shown;
        wxString before; // what was shown before the last change
    };

    // The lists are read-only combo boxes, as in the FreeDV Reporter window,
    // rather than wxChoice: on GTK a wxChoice opens over the current item and
    // releasing the mouse button picks whatever is under it.
    struct RowControls
    {
        wxToggleButton* selector; // the row's number; pressed if it's selected
        wxComboBox* field;
        wxComboBox* op;
        wxComboBox* value;
        wxStaticText* unit;
    };

    wxString originalName_; // empty for a new filter
    std::vector<RowState> rows_;
    std::vector<RowControls> rowControls_;
    int selectedRow_;

    // What had the keyboard focus when a row's button was last used. On macOS
    // buttons don't take it, so it can still be a text box.
    wxWindow* focusWhenPicked_;
    bool metricDistances_;
    bool frequencyInKhz_;
    int idleMinutes_;
    Callbacks callbacks_;

    wxTextCtrl* name_;
    wxTextCtrl* description_;
    wxScrolledWindow* rowPanel_;
    wxFlexGridSizer* rowSizer_;
    wxButton* addButton_;
    wxButton* removeButton_;
    wxStaticText* statusText_;
    wxButton* saveAsNewButton_;
    wxButton* saveButton_;

    void rebuildRows_();
    void refreshRow_(int index);
    void selectRow_(int index);
    void addRow_();
    void removeSelectedRow_();
    void updateState_();

    // The comparisons a row can choose from.
    std::vector<ReporterFilter::Op> opsFor_(RowState const& row) const;

    // Whether a row's value has still to be filled in, and the condition it
    // stands for; false if its value isn't usable (e.g. a distance that
    // isn't a number).
    static bool isIncomplete_(RowState const& row);
    bool rowCondition_(RowState const& row, ReporterFilter::Condition& condition) const;

    wxString enteredName_() const;

    void save_(bool replace);
    void onCharHook_(wxKeyEvent& event);
};

// Asks for the value of a Quick Filter condition, set from a column's
// heading, saying how many stations it would leave listed as it's typed.
class QuickFilterValueDialog : public wxDialog
{
public:
    // How many stations a value would leave listed, of how many; false if
    // the value can't be used (e.g. a distance that isn't a number).
    using CountShown = std::function<bool(wxString const& value, std::pair<int, int>& counts)>;

    QuickFilterValueDialog(wxWindow* parent, wxString const& prompt, wxString const& value, bool upperCase,
                           CountShown countShown);

    wxString getValue() const;

private:
    wxTextCtrl* value_;
    wxStaticText* count_;
    CountShown countShown_;

    void updateCount_();
};

#endif // DLG_REPORTER_FILTERS_H
