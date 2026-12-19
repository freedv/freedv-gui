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
// changes in the FreeDV Reporter window until it's saved; Apply does that and
// leaves the editor open. It isn't modal, so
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

        // Saves the filter and puts it in use, in place of the one with the
        // given name if that isn't empty (it is for a new one, or Save as
        // new). Returns whether it was saved.
        std::function<bool(ReporterFilterEditor&, wxString const& replacing)> save;

        // Where it's saved.
        wxString folder;

        // The editor has closed (and is about to be destroyed).
        std::function<void()> closed;
    };

    // Edits a filter, or makes a new one if it has no name (it can have
    // conditions to start with). The idle time is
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
        wxButton* remove;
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
    wxStaticText* statusText_;
    wxButton* saveAsNewButton_;
    wxButton* saveButton_;
    wxButton* applyButton_;

    void rebuildRows_();
    void refreshRow_(int index);
    void selectRow_(int index);
    void addRow_();
    void removeRow_(int index);
    void updateState_();

    // The comparisons a row can choose from.
    std::vector<ReporterFilter::Op> opsFor_(RowState const& row) const;

    // Whether a row's value has still to be filled in, and the condition it
    // stands for; false if its value isn't usable (e.g. a distance that
    // isn't a number).
    static bool isIncomplete_(RowState const& row);
    bool rowCondition_(RowState const& row, ReporterFilter::Condition& condition) const;

    wxString enteredName_() const;

    // Save and Apply replace the filter being edited; Save as new doesn't.
    bool save_(bool replace);
    void apply_();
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

    // If there are choices, they're listed as well as being able to type a
    // value. Choosing one replaces what's there or, if there can be several,
    // is added to it. With removable, there's also a Remove button, which
    // ends it with wxID_DELETE.
    QuickFilterValueDialog(wxWindow* parent, wxString const& prompt, wxString const& value, bool upperCase,
                           std::vector<wxString> const& choices, bool severalValues, CountShown countShown,
                           bool removable = false);

    wxString getValue() const;

private:
    wxTextEntry* value_; // a text box or, with choices, a combo box
    wxStaticText* count_;
    CountShown countShown_;

    // What's in the box, and what was before the last change.
    wxString shown_;
    wxString before_;

    void valueChanged_();
    void addChoice_(wxComboBox* list);
    void updateCount_();
};

#endif // DLG_REPORTER_FILTERS_H
