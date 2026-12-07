//=========================================================================
// Name:            dlg_reporter_filters.h
// Purpose:         Edits the FreeDV Reporter window's filter, and named sets
//                  of filters (issue #1101).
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

#include "../util/ReporterFilter.h"

// A table of conditions -- column, comparison, value -- that a station has
// to meet to be listed, and the named sets they can be saved as, switched
// between, deleted, and exported to or imported from a file. Nothing
// changes in the FreeDV Reporter window until OK or Apply.
class ReporterFiltersDialog : public wxDialog
{
public:
    struct Callbacks
    {
        // How many stations the conditions would leave listed, of how many.
        std::function<std::pair<int, int>(ReporterFilter::Conditions const&)> countShown;

        // The values a column currently has, to choose from (e.g. modes).
        std::function<std::vector<wxString>(ReporterFilter::Field)> currentValues;

        // OK or Apply: use what's in the dialog now.
        std::function<void(ReporterFiltersDialog&)> apply;
    };

    ReporterFiltersDialog(wxWindow* parent, std::vector<ReporterFilter::NamedSet> sets, wxString const& activeSet,
                          ReporterFilter::Conditions const& conditions, bool metricDistances, bool frequencyInKhz,
                          Callbacks callbacks);

    std::vector<ReporterFilter::NamedSet> const& getSets() const { return sets_; }
    wxString getActiveSet() const;
    ReporterFilter::Conditions getConditions() const;

private:
    // A row as shown: the value is as typed, in the units shown.
    struct RowState
    {
        ReporterFilter::Field field;
        ReporterFilter::Op op;
        wxString shown;
    };

    // The lists are read-only combo boxes, as in the FreeDV Reporter window,
    // rather than wxChoice: on GTK a wxChoice opens over the current item and
    // releasing the mouse button picks whatever is under it.
    struct RowControls
    {
        wxComboBox* field;
        wxComboBox* op;
        wxComboBox* value;
        wxStaticText* unit;
        wxButton* remove;
    };

    std::vector<ReporterFilter::NamedSet> sets_;
    std::vector<RowState> rows_;
    std::vector<RowControls> rowControls_;
    bool metricDistances_;
    bool frequencyInKhz_;
    Callbacks callbacks_;

    wxComboBox* setChoice_;
    wxButton* newButton_;
    wxButton* saveButton_;
    wxButton* saveAsButton_;
    wxButton* deleteButton_;
    wxButton* importButton_;
    wxButton* exportButton_;
    wxScrolledWindow* rowPanel_;
    wxFlexGridSizer* rowSizer_;
    wxButton* addButton_;
    wxStaticText* countText_;
    wxButton* okButton_;
    wxButton* applyButton_;

    void rebuildSetChoice_(wxString const& select);
    void rebuildRows_();
    void loadConditions_(ReporterFilter::Conditions const& conditions);
    void refreshRow_(int index);

    // The comparisons a row can choose from.
    std::vector<ReporterFilter::Op> opsFor_(RowState const& row) const;
    void updateState_();

    // The condition a row stands for; false if its value isn't usable
    // (e.g. a distance that isn't a number).
    bool rowCondition_(RowState const& row, ReporterFilter::Condition& condition) const;
    bool allRowsValid_() const;

    int findSet_(wxString const& name) const;
    void storeSet_(wxString const& name);

    // Asks for a name and saves the conditions under it.
    void saveAsNamed_();

    void onSetChosen_(wxCommandEvent& event);
    void onNew_(wxCommandEvent& event);
    void onSave_(wxCommandEvent& event);
    void onSaveAs_(wxCommandEvent& event);
    void onDelete_(wxCommandEvent& event);
    void onImport_(wxCommandEvent& event);
    void onExport_(wxCommandEvent& event);
    void onAdd_(wxCommandEvent& event);
    void onOK_(wxCommandEvent& event);
    void onApply_(wxCommandEvent& event);
};

#endif // DLG_REPORTER_FILTERS_H
