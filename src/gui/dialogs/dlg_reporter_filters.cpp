//=========================================================================
// Name:            dlg_reporter_filters.cpp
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

#include "dlg_reporter_filters.h"

#include <algorithm>

#include <wx/ffile.h>
#include <wx/filedlg.h>
#include <wx/settings.h>
#include <wx/textdlg.h>

#include "../util/PathDialogWrapper.h"
#include "../util/wxMessageBoxWrapper.h"

namespace
{

const char* const FILE_WILDCARD = wxTRANSLATE("FreeDV Reporter filters (*.fdvfilter)|*.fdvfilter|All files (*)|*");

wxColour invalidColour()
{
#if wxCHECK_VERSION(3,1,3)
    if (wxSystemSettings::GetAppearance().IsDark())
    {
        return wxTheColourDatabase->Find("SALMON");
    }
#endif // wxCHECK_VERSION(3,1,3)
    return wxTheColourDatabase->Find("FIREBRICK");
}

wxComboBox* newList(wxWindow* parent, wxSize size = wxDefaultSize)
{
    return new wxComboBox(parent, wxID_ANY, wxEmptyString, wxDefaultPosition, size, 0, nullptr,
                          static_cast<int>(wxCB_DROPDOWN) | static_cast<int>(wxCB_READONLY));
}

void selectInList(wxComboBox* list, int selection)
{
    list->SetSelection(selection);

    // On GTK, the text of what was chosen before stays shown otherwise.
    if (selection == wxNOT_FOUND && !list->GetValue().IsEmpty())
    {
        list->ChangeValue(wxEmptyString);
    }
}

// Callsigns are shown in upper case, as they are in the list.
void upperCaseCallsign(wxComboBox* value)
{
    wxString text = value->GetValue();
    wxString upper = text.Upper();
    if (upper != text)
    {
        long insertionPoint = value->GetInsertionPoint();
        value->ChangeValue(upper);
        value->SetInsertionPoint(insertionPoint);
    }
}

} // namespace

ReporterFiltersDialog::ReporterFiltersDialog(wxWindow* parent, std::vector<ReporterFilter::NamedSet> sets,
                                             wxString const& activeSet, ReporterFilter::Conditions const& conditions,
                                             bool metricDistances, bool frequencyInKhz, Callbacks callbacks)
    : wxDialog(parent, wxID_ANY, _("FreeDV Reporter Filters"), wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
    , sets_(std::move(sets))
    , metricDistances_(metricDistances)
    , frequencyInKhz_(frequencyInKhz)
    , callbacks_(std::move(callbacks))
{
    SetName("reporterFilters");
    auto mainSizer = new wxBoxSizer(wxVERTICAL);

    // The named sets.
    auto setSizer = new wxBoxSizer(wxHORIZONTAL);
    setSizer->Add(new wxStaticText(this, wxID_ANY, _("Saved filter:")), 0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);
    setChoice_ = newList(this, wxSize(200, -1));
    setChoice_->SetName("reporterFilters.cbSet");
    setChoice_->SetToolTip(_("Choosing a saved filter puts its conditions below."));
    setSizer->Add(setChoice_, 1, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 5);

    newButton_ = new wxButton(this, wxID_ANY, _("New"));
    newButton_->SetName("reporterFilters.btnNew");
    newButton_->SetToolTip(_("Starts a new filter: clears the conditions below. Add some, then Save to name it."));
    saveButton_ = new wxButton(this, wxID_ANY, _("Save"));
    saveButton_->SetName("reporterFilters.btnSave");
    saveButton_->SetToolTip(
        _("Saves the conditions below as the chosen saved filter, or asks for a name if none is chosen."));
    saveAsButton_ = new wxButton(this, wxID_ANY, _("Save As..."));
    saveAsButton_->SetName("reporterFilters.btnSaveAs");
    deleteButton_ = new wxButton(this, wxID_ANY, _("Delete"));
    deleteButton_->SetName("reporterFilters.btnDelete");
    importButton_ = new wxButton(this, wxID_ANY, _("Import..."));
    importButton_->SetName("reporterFilters.btnImport");
    importButton_->SetToolTip(_("Adds a saved filter from a file, e.g. one another station exported."));
    exportButton_ = new wxButton(this, wxID_ANY, _("Export..."));
    exportButton_->SetName("reporterFilters.btnExport");
    exportButton_->SetToolTip(_("Writes the chosen saved filter, with the conditions below, to a file to pass on."));
    for (auto button : {newButton_, saveButton_, saveAsButton_, deleteButton_, importButton_, exportButton_})
    {
        setSizer->Add(button, 0, static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL), 2);
    }
    mainSizer->Add(setSizer, 0, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), 5);

    // The conditions.
    mainSizer->Add(new wxStaticText(this, wxID_ANY, _("List only the stations that meet all of these conditions:")),
                   0, static_cast<int>(wxLEFT) | static_cast<int>(wxRIGHT) | static_cast<int>(wxTOP), 10);
    rowPanel_ = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxSize(-1, 220), wxVSCROLL);
    rowPanel_->SetScrollRate(0, 10);
    rowSizer_ = new wxFlexGridSizer(5, 2, 4);
    rowSizer_->AddGrowableCol(2, 1);
    rowPanel_->SetSizer(rowSizer_);
    mainSizer->Add(rowPanel_, 1, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), 10);

    addButton_ = new wxButton(this, wxID_ANY, _("Add Condition"));
    addButton_->SetName("reporterFilters.btnAdd");
    mainSizer->Add(addButton_, 0, static_cast<int>(wxLEFT) | static_cast<int>(wxRIGHT), 10);

    countText_ = new wxStaticText(this, wxID_ANY, wxEmptyString);
    countText_->SetName("reporterFilters.stCount");
    mainSizer->Add(countText_, 0, wxALL, 10);

    auto buttons = new wxStdDialogButtonSizer();
    okButton_ = new wxButton(this, wxID_OK);
    okButton_->SetName("reporterFilters.btnOK");
    auto cancelButton = new wxButton(this, wxID_CANCEL);
    cancelButton->SetName("reporterFilters.btnCancel");
    applyButton_ = new wxButton(this, wxID_APPLY);
    applyButton_->SetName("reporterFilters.btnApply");
    buttons->AddButton(okButton_);
    buttons->AddButton(cancelButton);
    buttons->AddButton(applyButton_);
    buttons->Realize();
    mainSizer->Add(buttons, 0, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), 5);

    SetSizer(mainSizer);

    rebuildSetChoice_(activeSet);
    loadConditions_(conditions);
    SetMinSize(wxSize(720, 420));
    Fit();
    Centre();

    setChoice_->Bind(wxEVT_COMBOBOX, &ReporterFiltersDialog::onSetChosen_, this);
    newButton_->Bind(wxEVT_BUTTON, &ReporterFiltersDialog::onNew_, this);
    saveButton_->Bind(wxEVT_BUTTON, &ReporterFiltersDialog::onSave_, this);
    saveAsButton_->Bind(wxEVT_BUTTON, &ReporterFiltersDialog::onSaveAs_, this);
    deleteButton_->Bind(wxEVT_BUTTON, &ReporterFiltersDialog::onDelete_, this);
    importButton_->Bind(wxEVT_BUTTON, &ReporterFiltersDialog::onImport_, this);
    exportButton_->Bind(wxEVT_BUTTON, &ReporterFiltersDialog::onExport_, this);
    addButton_->Bind(wxEVT_BUTTON, &ReporterFiltersDialog::onAdd_, this);
    okButton_->Bind(wxEVT_BUTTON, &ReporterFiltersDialog::onOK_, this);
    applyButton_->Bind(wxEVT_BUTTON, &ReporterFiltersDialog::onApply_, this);
}

wxString ReporterFiltersDialog::getActiveSet() const
{
    int selection = setChoice_->GetSelection();
    return selection == wxNOT_FOUND ? wxString() : sets_[selection].name;
}

ReporterFilter::Conditions ReporterFiltersDialog::getConditions() const
{
    ReporterFilter::Conditions conditions;
    for (auto& row : rows_)
    {
        ReporterFilter::Condition condition;
        if (rowCondition_(row, condition)) conditions.push_back(condition);
    }
    return conditions;
}

void ReporterFiltersDialog::rebuildSetChoice_(wxString const& select)
{
    setChoice_->Clear();
    for (auto& set : sets_)
    {
        setChoice_->Append(set.name);
    }
    selectInList(setChoice_, findSet_(select));
}

void ReporterFiltersDialog::loadConditions_(ReporterFilter::Conditions const& conditions)
{
    rows_.clear();
    for (auto& condition : conditions)
    {
        rows_.push_back({condition.field, condition.op,
                         ReporterFilter::ToDisplayValue(condition.field, condition.value, metricDistances_,
                                                        frequencyInKhz_)});
    }
    rebuildRows_();
}

void ReporterFiltersDialog::rebuildRows_()
{
    rowPanel_->Freeze();
    rowSizer_->Clear(true);
    rowControls_.clear();

    for (int index = 0; index < (int)rows_.size(); index++)
    {
        RowControls controls;
        controls.field = newList(rowPanel_);
        for (int field = 0; field < ReporterFilter::NUM_FIELDS; field++)
        {
            controls.field->Append(wxGetTranslation(ReporterFilter::FieldLabel((ReporterFilter::Field)field)));
        }
        controls.op = newList(rowPanel_);
        controls.value = new wxComboBox(rowPanel_, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(180, -1));
        controls.unit = new wxStaticText(rowPanel_, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(60, -1));
        controls.remove = new wxButton(rowPanel_, wxID_ANY, _("Remove"));

        controls.field->SetName(wxString::Format("reporterFilters.field%d", index));
        controls.op->SetName(wxString::Format("reporterFilters.op%d", index));
        controls.value->SetName(wxString::Format("reporterFilters.value%d", index));
        controls.unit->SetName(wxString::Format("reporterFilters.unit%d", index));
        controls.remove->SetName(wxString::Format("reporterFilters.remove%d", index));

        rowSizer_->Add(controls.field, 0, wxALIGN_CENTER_VERTICAL);
        rowSizer_->Add(controls.op, 0, wxALIGN_CENTER_VERTICAL);
        rowSizer_->Add(controls.value, 1, static_cast<int>(wxEXPAND) | static_cast<int>(wxALIGN_CENTER_VERTICAL));
        rowSizer_->Add(controls.unit, 0, wxALIGN_CENTER_VERTICAL);
        rowSizer_->Add(controls.remove, 0, wxALIGN_CENTER_VERTICAL);
        rowControls_.push_back(controls);

        controls.field->Bind(wxEVT_COMBOBOX, [this, index](wxCommandEvent&) {
            auto field = (ReporterFilter::Field)rowControls_[index].field->GetSelection();
            if (field != rows_[index].field)
            {
                // A different kind of column has different comparisons,
                // and its value means something else.
                if (ReporterFilter::KindOf(field) != ReporterFilter::KindOf(rows_[index].field))
                {
                    rows_[index].op = ReporterFilter::OpsFor(field).front();
                    rows_[index].shown.Clear();
                }
                rows_[index].field = field;
                refreshRow_(index);
            }
            updateState_();
        });
        controls.op->Bind(wxEVT_COMBOBOX, [this, index](wxCommandEvent&) {
            auto ops = opsFor_(rows_[index]);
            int selection = rowControls_[index].op->GetSelection();
            if (selection >= 0 && selection < (int)ops.size()) rows_[index].op = ops[selection];
            refreshRow_(index);
            updateState_();
        });
        auto valueChanged = [this, index](wxCommandEvent&) {
            if (ReporterFilter::IsCallsign(rows_[index].field)) upperCaseCallsign(rowControls_[index].value);
            rows_[index].shown = rowControls_[index].value->GetValue();
            updateState_();
        };
        controls.value->Bind(wxEVT_TEXT, valueChanged);
        controls.value->Bind(wxEVT_COMBOBOX, valueChanged);
        controls.remove->Bind(wxEVT_BUTTON, [this, index](wxCommandEvent&) {
            // After this handler: rebuilding destroys the button.
            CallAfter([this, index]() {
                if (index < (int)rows_.size())
                {
                    rows_.erase(rows_.begin() + index);
                    rebuildRows_();
                }
            });
        });

        refreshRow_(index);
    }

    rowPanel_->FitInside();
    rowPanel_->Layout();
    rowPanel_->Thaw();
    updateState_();
}

std::vector<ReporterFilter::Op> ReporterFiltersDialog::opsFor_(RowState const& row) const
{
    // An alphabetical comparison on text, say, from an earlier version
    // stays as it is (and listed) until another comparison is chosen.
    auto ops = ReporterFilter::OpsFor(row.field);
    if (std::find(ops.begin(), ops.end(), row.op) == ops.end() && ReporterFilter::Fits(row.field, row.op))
    {
        ops.push_back(row.op);
    }
    return ops;
}

void ReporterFiltersDialog::refreshRow_(int index)
{
    auto& row = rows_[index];
    auto& controls = rowControls_[index];

    selectInList(controls.field, (int)row.field);

    // The comparisons this column offers, plus one it doesn't that a filter
    // from an earlier version may have.
    auto ops = opsFor_(row);
    controls.op->Clear();
    int selected = wxNOT_FOUND;
    for (int opIndex = 0; opIndex < (int)ops.size(); opIndex++)
    {
        controls.op->Append(wxGetTranslation(ReporterFilter::OpLabel(ops[opIndex])));
        if (ops[opIndex] == row.op) selected = opIndex;
    }
    if (selected == wxNOT_FOUND)
    {
        row.op = ops.front();
        selected = 0;
    }
    selectInList(controls.op, selected);

    // What can be chosen, where there's a short list.
    wxString shown = ReporterFilter::IsCallsign(row.field) ? row.shown.Upper() : row.shown;
    controls.value->Clear();
    if (ReporterFilter::KindOf(row.field) == ReporterFilter::Kind::TEXT && callbacks_.currentValues &&
        (row.field == ReporterFilter::Field::STATUS || row.field == ReporterFilter::Field::TX_MODE ||
         row.field == ReporterFilter::Field::VERSION))
    {
        for (auto& value : callbacks_.currentValues(row.field))
        {
            controls.value->Append(value);
        }
    }
    controls.value->ChangeValue(shown);

    // (Clearing the list may have reported the text as changed, to nothing.)
    rows_[index].shown = shown;
    controls.value->Enable(ReporterFilter::NeedsValue(row.op));
    controls.unit->SetLabel(ReporterFilter::UnitLabel(row.field, metricDistances_, frequencyInKhz_));
}

bool ReporterFiltersDialog::rowCondition_(RowState const& row, ReporterFilter::Condition& condition) const
{
    condition.field = row.field;
    condition.op = row.op;
    if (!ReporterFilter::NeedsValue(row.op))
    {
        condition.value.Clear();
        return true;
    }
    return ReporterFilter::FromDisplayValue(row.field, row.shown, metricDistances_, frequencyInKhz_,
                                            condition.value) &&
           ReporterFilter::IsUsable(condition);
}

bool ReporterFiltersDialog::allRowsValid_() const
{
    for (auto& row : rows_)
    {
        ReporterFilter::Condition condition;
        if (!rowCondition_(row, condition)) return false;
    }
    return true;
}

void ReporterFiltersDialog::updateState_()
{
    bool valid = true;
    for (int index = 0; index < (int)rows_.size() && index < (int)rowControls_.size(); index++)
    {
        ReporterFilter::Condition condition;
        bool rowValid = rowCondition_(rows_[index], condition);
        valid &= rowValid;
        auto value = rowControls_[index].value;
        value->SetForegroundColour(rowValid ? wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT) : invalidColour());
        value->SetToolTip(rowValid ? wxString() : _("This needs to be a number (0 or more for minutes)."));
        value->Refresh();
    }

    if (!valid)
    {
        countText_->SetLabel(_("Correct the values shown in red."));
    }
    else if (callbacks_.countShown)
    {
        auto counts = callbacks_.countShown(getConditions());
        // TRANSLATORS: e.g. "12 of 40 stations listed".
        countText_->SetLabel(wxString::Format(_("%d of %d stations listed"), counts.first, counts.second));
    }

    // (A saved filter with no conditions wouldn't do anything.)
    bool chosen = setChoice_->GetSelection() != wxNOT_FOUND;
    bool savable = valid && !rows_.empty();
    okButton_->Enable(valid);
    applyButton_->Enable(valid);
    saveButton_->Enable(savable);
    saveAsButton_->Enable(savable);
    deleteButton_->Enable(chosen);
    exportButton_->Enable(savable && chosen);
}

int ReporterFiltersDialog::findSet_(wxString const& name) const
{
    for (int index = 0; index < (int)sets_.size(); index++)
    {
        if (sets_[index].name == name) return index;
    }
    return wxNOT_FOUND;
}

void ReporterFiltersDialog::storeSet_(wxString const& name)
{
    int index = findSet_(name);
    if (index == wxNOT_FOUND)
    {
        sets_.push_back({name, getConditions()});
    }
    else
    {
        sets_[index].conditions = getConditions();
    }
    rebuildSetChoice_(name);
    updateState_();
}

void ReporterFiltersDialog::onSetChosen_(wxCommandEvent&)
{
    int selection = setChoice_->GetSelection();
    if (selection != wxNOT_FOUND)
    {
        loadConditions_(sets_[selection].conditions);
    }
    updateState_();
}

void ReporterFiltersDialog::onNew_(wxCommandEvent&)
{
    // The saved filters are left as they are; these conditions become one
    // when saved.
    selectInList(setChoice_, wxNOT_FOUND);
    loadConditions_({});
    addButton_->SetFocus();
}

void ReporterFiltersDialog::onSave_(wxCommandEvent&)
{
    int selection = setChoice_->GetSelection();
    if (selection != wxNOT_FOUND)
    {
        storeSet_(sets_[selection].name);
    }
    else
    {
        saveAsNamed_();
    }
}

void ReporterFiltersDialog::onSaveAs_(wxCommandEvent&)
{
    saveAsNamed_();
}

void ReporterFiltersDialog::saveAsNamed_()
{
    wxTextEntryDialog dlg(this, _("Name for this filter:"), _("Save Filter"), getActiveSet());
    if (dlg.ShowModal() != wxID_OK) return;

    wxString name = dlg.GetValue();
    name.Trim(true).Trim(false);
    if (name.IsEmpty()) return;
    storeSet_(name);
}

void ReporterFiltersDialog::onDelete_(wxCommandEvent&)
{
    int selection = setChoice_->GetSelection();
    if (selection == wxNOT_FOUND) return;

    // The conditions stay below, to be saved again if that was a mistake.
    sets_.erase(sets_.begin() + selection);
    rebuildSetChoice_(wxEmptyString);
    updateState_();
}

void ReporterFiltersDialog::onImport_(wxCommandEvent&)
{
    wxFileDialog dialog(this, _("Import Filter"), wxEmptyString, wxEmptyString, wxGetTranslation(FILE_WILDCARD),
                        wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    wxString path;
    if (ShowPathDialog(dialog, path) != wxID_OK) return;

    wxString text;
    wxFFile file(path, "rb");
    ReporterFilter::NamedSet set;
    wxString unreadable;
    bool isFilter =
        file.IsOpened() && file.ReadAll(&text, wxConvUTF8) && ReporterFilter::Import(text, set, &unreadable);
    if (!unreadable.IsEmpty())
    {
        // From a later version, say: taking the rest would list more than
        // whoever passed it on meant.
        wxMessageBox(
            wxString::Format(
                // TRANSLATORS: e.g. "net.fdvfilter can't be imported: this version of FreeDV can't use its
                // condition "antenna|is|yagi"."
                _("%s can't be imported: this version of FreeDV can't use its condition \"%s\"."), path, unreadable),
            _("Import Filter"), wxOK | wxICON_ERROR, this);
        return;
    }
    if (!isFilter)
    {
        wxMessageBox(wxString::Format(_("%s isn't a FreeDV Reporter filter."), path), _("Import Filter"),
                     wxOK | wxICON_ERROR, this);
        return;
    }
    for (auto& condition : set.conditions)
    {
        // A distance of "far", say: it'd be shown, then dropped when saved.
        if (!ReporterFilter::IsUsable(condition))
        {
            wxMessageBox(
                wxString::Format(
                    // TRANSLATORS: e.g. "net.fdvfilter can't be imported: its Distance condition has "far",
                    // which isn't a number it can use."
                    _("%s can't be imported: its %s condition has \"%s\", which isn't a number it can use."), path,
                    wxGetTranslation(ReporterFilter::FieldLabel(condition.field)), condition.value),
                _("Import Filter"), wxOK | wxICON_ERROR, this);
            return;
        }
    }

    // Nor is one that wouldn't do anything, as with Save.
    if (set.conditions.empty())
    {
        wxMessageBox(wxString::Format(_("%s can't be imported: it has no conditions."), path), _("Import Filter"),
                     wxOK | wxICON_ERROR, this);
        return;
    }

    // One with the same name is replaced, as when saving.
    loadConditions_(set.conditions);
    storeSet_(set.name);
}

void ReporterFiltersDialog::onExport_(wxCommandEvent&)
{
    int selection = setChoice_->GetSelection();
    if (selection == wxNOT_FOUND) return;

    ReporterFilter::NamedSet set {sets_[selection].name, getConditions()};
    wxFileDialog dialog(this, _("Export Filter"), wxEmptyString, set.name + ".fdvfilter",
                        wxGetTranslation(FILE_WILDCARD), wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    wxString path;
    if (ShowPathDialog(dialog, path) != wxID_OK) return;

    wxFFile file(path, "wb");
    if (!file.IsOpened() || !file.Write(ReporterFilter::Export(set), wxConvUTF8) || !file.Close())
    {
        wxMessageBox(wxString::Format(_("Couldn't write %s."), path), _("Export Filter"), wxOK | wxICON_ERROR, this);
    }
}

void ReporterFiltersDialog::onAdd_(wxCommandEvent&)
{
    rows_.push_back({ReporterFilter::Field::CALLSIGN, ReporterFilter::Op::IS, wxEmptyString});
    rebuildRows_();
    rowPanel_->Scroll(0, rowPanel_->GetVirtualSize().GetHeight());
}

void ReporterFiltersDialog::onOK_(wxCommandEvent&)
{
    if (!allRowsValid_()) return;
    if (callbacks_.apply) callbacks_.apply(*this);
    EndModal(wxID_OK);
}

void ReporterFiltersDialog::onApply_(wxCommandEvent&)
{
    if (!allRowsValid_()) return;
    if (callbacks_.apply) callbacks_.apply(*this);
}
