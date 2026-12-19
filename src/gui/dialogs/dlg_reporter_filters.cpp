//=========================================================================
// Name:            dlg_reporter_filters.cpp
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

#include "dlg_reporter_filters.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <utility>

#include <wx/bmpbndl.h>
#include <wx/graphics.h>
#include <wx/settings.h>

#include <wx/tokenzr.h>

#include "../util/ReporterFilterStore.h"

namespace
{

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

wxComboBox* newList(wxWindow* parent)
{
    return new wxComboBox(parent, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, 0, nullptr,
                          static_cast<int>(wxCB_DROPDOWN) | static_cast<int>(wxCB_READONLY));
}

constexpr int BIN_ICON_SIZE = 14;

// A bin, drawn in the given colour, for each row's remove button.
wxBitmap drawBinIcon(int size, wxColour const& colour)
{
    wxImage image(size, size);
    image.InitAlpha();
    std::memset(image.GetAlpha(), 0, size * size);

    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(image));
    if (gc)
    {
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
        // On a 14x14 grid, with the lines along the middle of its squares,
        // like the Reporter's funnels, so they're sharp at 1x.
        double u = size / 14.0;
        wxGraphicsPath bin = gc->CreatePath();

        // Handle and lid.
        bin.MoveToPoint(5.5 * u, 3.5 * u);
        bin.AddLineToPoint(5.5 * u, 1.5 * u);
        bin.AddLineToPoint(8.5 * u, 1.5 * u);
        bin.AddLineToPoint(8.5 * u, 3.5 * u);
        bin.MoveToPoint(1.5 * u, 3.5 * u);
        bin.AddLineToPoint(12.5 * u, 3.5 * u);

        // Body. (Straight sides, as slanted ones blur at 1x.)
        bin.MoveToPoint(2.5 * u, 3.5 * u);
        bin.AddLineToPoint(2.5 * u, 12.5 * u);
        bin.AddLineToPoint(11.5 * u, 12.5 * u);
        bin.AddLineToPoint(11.5 * u, 3.5 * u);

        // Ribs.
        bin.MoveToPoint(5.5 * u, 5.5 * u);
        bin.AddLineToPoint(5.5 * u, 10.5 * u);
        bin.MoveToPoint(8.5 * u, 5.5 * u);
        bin.AddLineToPoint(8.5 * u, 10.5 * u);

        gc->SetPen(wxPen(colour, wxRound(u)));
        gc->StrokePath(bin);
    }
    gc.reset(); // (the image is only written to when it's done with)
    return wxBitmap(image);
}

// The bin in the buttons' text colour, so it suits light and dark themes.
wxBitmapBundle binIcon()
{
    static std::map<wxUint32, wxBitmapBundle> icons;
    wxColour colour = wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT);
    auto& icon = icons[colour.GetRGBA()];
    if (!icon.IsOk())
    {
        // (At 2x too, for high-DPI screens.)
        icon = wxBitmapBundle::FromBitmaps(drawBinIcon(BIN_ICON_SIZE, colour),
                                           drawBinIcon(2 * BIN_ICON_SIZE, colour));
    }
    return icon;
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

// Whether the focus is in a control or a part of it.
bool hasFocus(wxWindow* control)
{
    for (wxWindow* window = wxWindow::FindFocus(); window != nullptr; window = window->GetParent())
    {
        if (window == control) return true;
        if (window->IsTopLevel()) break;
    }
    return false;
}

} // namespace

ReporterFilterEditor::ReporterFilterEditor(wxWindow* parent, ReporterFilter::NamedSet const& filter,
                                           bool metricDistances, bool frequencyInKhz, int idleMinutes,
                                           Callbacks callbacks)
    : wxDialog(parent, wxID_ANY, filter.name.IsEmpty() ? _("New Saved Filter") : _("Edit Saved Filter"),
               wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
    , originalName_(filter.name)
    , selectedRow_(wxNOT_FOUND)
    , focusWhenPicked_(nullptr)
    , metricDistances_(metricDistances)
    , frequencyInKhz_(frequencyInKhz)
    , idleMinutes_(idleMinutes)
    , callbacks_(std::move(callbacks))
{
    SetName("filterEditor");
    const int ALL_CENTRED = static_cast<int>(wxALL) | static_cast<int>(wxALIGN_CENTER_VERTICAL);
    auto mainSizer = new wxBoxSizer(wxVERTICAL);

    auto nameSizer = new wxBoxSizer(wxHORIZONTAL);
    nameSizer->Add(new wxStaticText(this, wxID_ANY, _("Name:")), 0, ALL_CENTRED, 5);
    name_ = new wxTextCtrl(this, wxID_ANY, filter.name);
    name_->SetName("filterEditor.name");
    name_->SetMaxLength(ReporterFilterStore::MAX_NAME_LENGTH);
    nameSizer->Add(name_, 1, ALL_CENTRED, 5);
    nameSizer->Add(new wxStaticText(this, wxID_ANY, _("Description:")), 0, ALL_CENTRED, 5);
    description_ = new wxTextCtrl(this, wxID_ANY, filter.description);
    description_->SetName("filterEditor.description");
    description_->SetMaxLength(ReporterFilterStore::MAX_DESCRIPTION_LENGTH);
    description_->SetToolTip(_("Shown with the name in the SF button's menu (optional)."));
    nameSizer->Add(description_, 2, ALL_CENTRED, 5);
    mainSizer->Add(nameSizer, 0, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), 5);

    mainSizer->Add(new wxStaticText(this, wxID_ANY, _("Show only stations that match ALL of these:")), 0,
                   static_cast<int>(wxLEFT) | static_cast<int>(wxRIGHT) | static_cast<int>(wxTOP), 10);
    rowPanel_ = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxSize(-1, 220), wxVSCROLL);
    rowPanel_->SetScrollRate(0, 10);
    rowPanel_->SetToolTip(_("Select a row and press Delete to remove it."));
    rowSizer_ = new wxFlexGridSizer(6, 2, 4);
    rowSizer_->AddGrowableCol(3, 1);
    rowPanel_->SetSizer(rowSizer_);
    mainSizer->Add(rowPanel_, 1, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), 10);

    auto rowButtons = new wxBoxSizer(wxHORIZONTAL);
    addButton_ = new wxButton(this, wxID_ANY, _("Add condition"));
    addButton_->SetName("filterEditor.btnAdd");
    rowButtons->Add(addButton_, 0, ALL_CENTRED, 5);
    statusText_ = new wxStaticText(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                                   static_cast<int>(wxALIGN_RIGHT) | static_cast<int>(wxST_NO_AUTORESIZE));
    statusText_->SetName("filterEditor.stStatus");
    rowButtons->Add(statusText_, 1, ALL_CENTRED, 5);
    mainSizer->Add(rowButtons, 0, static_cast<int>(wxEXPAND) | static_cast<int>(wxLEFT) | static_cast<int>(wxRIGHT),
                   5);

    auto buttons = new wxBoxSizer(wxHORIZONTAL);
    buttons->AddStretchSpacer();
    saveAsNewButton_ = new wxButton(this, wxID_ANY, _("Save as new"));
    saveAsNewButton_->SetName("filterEditor.btnSaveAsNew");
    saveAsNewButton_->Show(!originalName_.IsEmpty());
    buttons->Add(saveAsNewButton_, 0, ALL_CENTRED, 5);
    saveButton_ = new wxButton(this, wxID_SAVE, _("Save"));
    saveButton_->SetName("filterEditor.btnSave");
    buttons->Add(saveButton_, 0, ALL_CENTRED, 5);
    auto cancelButton = new wxButton(this, wxID_CANCEL, _("Cancel"));
    cancelButton->SetName("filterEditor.btnCancel");
    buttons->Add(cancelButton, 0, ALL_CENTRED, 5);
    applyButton_ = new wxButton(this, wxID_APPLY, _("Apply"));
    applyButton_->SetName("filterEditor.btnApply");
    applyButton_->SetToolTip(_("Saves the filter and turns it on, leaving this window open."));
    buttons->Add(applyButton_, 0, ALL_CENTRED, 5);
    mainSizer->Add(buttons, 0, static_cast<int>(wxEXPAND) | static_cast<int>(wxALL), 5);
    SetSizer(mainSizer);

    for (auto& condition : filter.conditions)
    {
        rows_.push_back({condition.field, condition.op,
                         ReporterFilter::ToDisplayValue(condition.field, condition.value, metricDistances_,
                                                        frequencyInKhz_, condition.op), wxEmptyString});
    }
    if (rows_.empty())
    {
        rows_.push_back({ReporterFilter::Field::CALLSIGN, ReporterFilter::Op::IS, wxEmptyString, wxEmptyString});
    }
    rebuildRows_();

    SetMinSize(wxSize(720, 420));
    Fit();
    Centre();
    name_->SetFocus();

    name_->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { updateState_(); });
    addButton_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { addRow_(); });
    saveButton_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { if (save_(true)) Close(); });
    saveAsNewButton_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { if (save_(false)) Close(); });
    applyButton_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { apply_(); });
    Bind(wxEVT_CHAR_HOOK, &ReporterFilterEditor::onCharHook_, this);
    for (wxTextCtrl* box : {name_, description_})
    {
        box->Bind(wxEVT_SET_FOCUS, [this](wxFocusEvent& event) {
            focusWhenPicked_ = nullptr;
            event.Skip();
        });
        box->Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& event) {
            focusWhenPicked_ = nullptr;
            event.Skip();
        });
    }

    // Cancel and Escape close it, rather than only hiding it as they would
    // a dialog that isn't modal.
    cancelButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Close(); });
    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent&) {
        if (callbacks_.closed) callbacks_.closed();
        callbacks_ = Callbacks();
        Destroy();
    });
}

wxString ReporterFilterEditor::enteredName_() const
{
    return name_->GetValue().Strip(wxString::both);
}

ReporterFilter::NamedSet ReporterFilterEditor::getFilter() const
{
    ReporterFilter::NamedSet filter;
    filter.name = enteredName_();
    filter.description = description_->GetValue().Strip(wxString::both);
    for (auto& row : rows_)
    {
        ReporterFilter::Condition condition;
        if (rowCondition_(row, condition)) filter.conditions.push_back(condition);
    }
    return filter;
}

void ReporterFilterEditor::rebuildRows_()
{
    rowPanel_->Freeze();
    rowSizer_->Clear(true);
    rowControls_.clear();

    for (int index = 0; index < (int)rows_.size(); index++)
    {
        RowControls controls;
        controls.selector = new wxToggleButton(rowPanel_, wxID_ANY, wxString::Format("%d", index + 1),
                                               wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
        controls.field = newList(rowPanel_);
        for (int field = 0; field < ReporterFilter::NUM_FIELDS; field++)
        {
            controls.field->Append(wxGetTranslation(ReporterFilter::FieldLabel((ReporterFilter::Field)field)));
        }
        controls.op = newList(rowPanel_);
        controls.value = new wxComboBox(rowPanel_, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(180, -1));
        controls.unit = new wxStaticText(rowPanel_, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(60, -1));

        controls.remove = new wxButton(rowPanel_, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
        controls.remove->SetBitmap(binIcon());

        controls.selector->SetName(wxString::Format("filterEditor.row%d", index));
        controls.field->SetName(wxString::Format("filterEditor.option%d", index));
        controls.op->SetName(wxString::Format("filterEditor.condition%d", index));
        controls.value->SetName(wxString::Format("filterEditor.value%d", index));
        controls.unit->SetName(wxString::Format("filterEditor.unit%d", index));
        controls.remove->SetName(wxString::Format("filterEditor.remove%d", index));
        controls.remove->SetToolTip(_("Remove this condition"));
        controls.selector->SetToolTip(_("Select a row and press Delete to remove it."));

        rowSizer_->Add(controls.selector, 0, wxALIGN_CENTER_VERTICAL);
        rowSizer_->Add(controls.field, 0, wxEXPAND);
        rowSizer_->Add(controls.op, 0, wxEXPAND);
        rowSizer_->Add(controls.value, 1, wxEXPAND);
        rowSizer_->Add(controls.unit, 0, wxALIGN_CENTER_VERTICAL);
        rowSizer_->Add(controls.remove, 0, wxALIGN_CENTER_VERTICAL);
        rowControls_.push_back(controls);

        controls.selector->Bind(wxEVT_TOGGLEBUTTON, [this, index](wxCommandEvent&) {
            selectRow_(index);
            focusWhenPicked_ = wxWindow::FindFocus();
        });

        controls.remove->Bind(wxEVT_BUTTON, [this, index](wxCommandEvent&) { removeRow_(index); });

        // Using anything in a row selects it.
        auto focused = [this, index](wxFocusEvent& event) {
            selectRow_(index);
            focusWhenPicked_ = nullptr;
            event.Skip();
        };
        controls.field->Bind(wxEVT_SET_FOCUS, focused);
        controls.op->Bind(wxEVT_SET_FOCUS, focused);
        controls.value->Bind(wxEVT_SET_FOCUS, focused);
        controls.value->Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& event) {
            focusWhenPicked_ = nullptr;
            event.Skip();
        });

        controls.field->Bind(wxEVT_COMBOBOX, [this, index](wxCommandEvent&) {
            selectRow_(index);
            auto field = (ReporterFilter::Field)rowControls_[index].field->GetSelection();
            auto& row = rows_[index];
            if (field != row.field)
            {
                // A different kind of option has different conditions, and
                // its value means something else.
                auto ops = ReporterFilter::EditorOpsFor(field);
                bool sameKind = ReporterFilter::KindOf(field) == ReporterFilter::KindOf(row.field) &&
                                field != ReporterFilter::Field::IDLE && row.field != ReporterFilter::Field::IDLE;
                if (!sameKind) row.shown.Clear();
                if (!sameKind || std::find(ops.begin(), ops.end(), row.op) == ops.end()) row.op = ops.front();
                if (field == ReporterFilter::Field::IDLE) row.shown = wxString::Format("%d", idleMinutes_);
                row.field = field;
                refreshRow_(index);
            }
            updateState_();
        });
        controls.op->Bind(wxEVT_COMBOBOX, [this, index](wxCommandEvent&) {
            selectRow_(index);
            auto ops = opsFor_(rows_[index]);
            int selection = rowControls_[index].op->GetSelection();
            if (selection >= 0 && selection < (int)ops.size())
            {
                // Degrees and compass points mean different things.
                auto& row = rows_[index];
                if (ReporterFilter::IsCompass(row.field, ops[selection]) != ReporterFilter::IsCompass(row.field, row.op))
                {
                    row.shown.Clear();
                }
                row.op = ops[selection];
            }
            refreshRow_(index);
            updateState_();
        });
        auto valueChanged = [this, index](wxCommandEvent&) {
            if (ReporterFilter::IsCallsign(rows_[index].field)) upperCaseCallsign(rowControls_[index].value);
            wxString shown = rowControls_[index].value->GetValue();
            if (shown != rows_[index].shown) rows_[index].before = rows_[index].shown;
            rows_[index].shown = shown;
            updateState_();
        };
        controls.value->Bind(wxEVT_TEXT, valueChanged);
        controls.value->Bind(wxEVT_COMBOBOX, [this, index, valueChanged](wxCommandEvent& event) {
            valueChanged(event);

            // Where there can be several, what's chosen from the list is
            // added to them rather than replacing them. (The text may or may
            // not have been changed to it already.)
            auto& row = rows_[index];
            if (!ReporterFilter::AllowsSeveralValues(row.field, row.op)) return;
            wxString chosen = rowControls_[index].value->GetStringSelection();
            wxString before = row.shown == chosen ? row.before : row.shown;
            ReporterFilter::Condition existing {row.field, row.op, before};
            auto values = ReporterFilter::ValuesOf(existing);
            bool already = std::any_of(values.begin(), values.end(),
                                       [&chosen](wxString const& value) { return value.CmpNoCase(chosen) == 0; });
            wxString combined = before.Strip(wxString::both);
            if (!already) combined += (combined.IsEmpty() ? "" : " ") + chosen;
            rowControls_[index].value->ChangeValue(combined);
            rowControls_[index].value->SetInsertionPointEnd();
            row.before = before;
            row.shown = combined;
            updateState_();
        });

        refreshRow_(index);
    }

    selectRow_(std::min(selectedRow_, (int)rows_.size() - 1));
    rowPanel_->FitInside();
    rowPanel_->Layout();
    rowPanel_->Thaw();
    updateState_();
}

void ReporterFilterEditor::selectRow_(int index)
{
    selectedRow_ = index;
    for (int row = 0; row < (int)rowControls_.size(); row++)
    {
        rowControls_[row].selector->SetValue(row == index);
    }
}

void ReporterFilterEditor::addRow_()
{
    rows_.push_back({ReporterFilter::Field::CALLSIGN, ReporterFilter::Op::IS, wxEmptyString, wxEmptyString});
    selectedRow_ = (int)rows_.size() - 1;
    rebuildRows_();
    rowPanel_->Scroll(0, rowPanel_->GetVirtualSize().GetHeight());
}

void ReporterFilterEditor::removeRow_(int index)
{
    // After the event that asked for it: rebuilding destroys the controls.
    CallAfter([this, index]() {
        if (index < 0 || index >= (int)rows_.size()) return;
        rows_.erase(rows_.begin() + index);
        selectedRow_ = index;
        rebuildRows_();

        // So that Delete can be pressed again.
        if (selectedRow_ != wxNOT_FOUND) rowControls_[selectedRow_].selector->SetFocus();
        focusWhenPicked_ = wxWindow::FindFocus();
    });
}

void ReporterFilterEditor::onCharHook_(wxKeyEvent& event)
{
    int key = event.GetKeyCode();
    bool isDelete = key == WXK_DELETE || key == WXK_NUMPAD_DELETE;
#if defined(__APPLE__)
    // What Mac keyboards call Delete.
    isDelete |= key == WXK_BACK;
#endif // defined(__APPLE__)

    // Any other key means that the text box with the focus is being used.
    if (!isDelete) focusWhenPicked_ = nullptr;

    // While typing, it deletes text.
    bool isTyping = hasFocus(name_) || hasFocus(description_);
    for (auto& controls : rowControls_)
    {
        isTyping |= hasFocus(controls.value);
    }

    // Not if a row's button has been used since, though.
    isTyping &= focusWhenPicked_ == nullptr || wxWindow::FindFocus() != focusWhenPicked_;

    if (isDelete && !isTyping && selectedRow_ != wxNOT_FOUND)
    {
        removeRow_(selectedRow_);
        return;
    }
    event.Skip();
}

std::vector<ReporterFilter::Op> ReporterFilterEditor::opsFor_(RowState const& row) const
{
    // A condition the editor doesn't offer (e.g. "at least", in a file
    // that's been passed on) stays listed until another's chosen.
    auto ops = ReporterFilter::EditorOpsFor(row.field);
    if (std::find(ops.begin(), ops.end(), row.op) == ops.end() && ReporterFilter::Fits(row.field, row.op))
    {
        ops.push_back(row.op);
    }
    return ops;
}

void ReporterFilterEditor::refreshRow_(int index)
{
    auto& row = rows_[index];
    auto& controls = rowControls_[index];

    selectInList(controls.field, (int)row.field);
    controls.field->SetToolTip(row.field == ReporterFilter::Field::IDLE ?
        _("Time since the station last transmitted or, if it hasn't yet, since it connected. (Last TX treats a station "
          "that hasn't transmitted as longer ago than any time.)") : wxString());

    auto ops = opsFor_(row);
    controls.op->Clear();
    int selected = 0;
    for (int opIndex = 0; opIndex < (int)ops.size(); opIndex++)
    {
        controls.op->Append(wxGetTranslation(ReporterFilter::EditorOpLabel(ops[opIndex])));
        if (ops[opIndex] == row.op) selected = opIndex;
    }
    row.op = ops[selected];
    selectInList(controls.op, selected);

    // What can be chosen, where there's a short list.
    wxString shown = ReporterFilter::IsCallsign(row.field) ? row.shown.Upper() : row.shown;
    controls.value->Clear();
    if (callbacks_.currentValues &&
        (row.field == ReporterFilter::Field::STATUS || row.field == ReporterFilter::Field::TX_MODE ||
         row.field == ReporterFilter::Field::VERSION))
    {
        for (auto& value : callbacks_.currentValues(row.field))
        {
            controls.value->Append(value);
        }
    }
    else if (ReporterFilter::IsCompass(row.field, row.op))
    {
        for (auto& point : ReporterFilter::CompassPoints())
        {
            controls.value->Append(point);
        }
    }
    controls.value->ChangeValue(shown);

    // (Clearing the list may have reported the text as changed, to nothing.)
    rows_[index].shown = shown;
    controls.value->Enable(ReporterFilter::NeedsValue(row.op));
    controls.unit->SetLabel(ReporterFilter::UnitLabel(row.field, metricDistances_, frequencyInKhz_, row.op));
}

bool ReporterFilterEditor::isIncomplete_(RowState const& row)
{
    return ReporterFilter::NeedsValue(row.op) && !ReporterFilter::MayBeEmpty(row.field, row.op) &&
           row.shown.Strip(wxString::both).IsEmpty();
}

bool ReporterFilterEditor::rowCondition_(RowState const& row, ReporterFilter::Condition& condition) const
{
    condition.field = row.field;
    condition.op = row.op;
    if (!ReporterFilter::NeedsValue(row.op))
    {
        condition.value.Clear();
        return true;
    }
    return !isIncomplete_(row) &&
           ReporterFilter::FromDisplayValue(row.field, row.shown, metricDistances_, frequencyInKhz_,
                                            condition.value, row.op) &&
           ReporterFilter::IsUsable(condition);
}

void ReporterFilterEditor::updateState_()
{
    const wxColour normal = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT);

    bool incomplete = rows_.empty();
    bool invalid = false;
    for (int index = 0; index < (int)rows_.size() && index < (int)rowControls_.size(); index++)
    {
        ReporterFilter::Condition condition;
        bool rowIncomplete = isIncomplete_(rows_[index]);
        bool rowInvalid = !rowIncomplete && !rowCondition_(rows_[index], condition);
        incomplete |= rowIncomplete;
        invalid |= rowInvalid;
        auto value = rowControls_[index].value;
        value->SetForegroundColour(rowInvalid ? invalidColour() : normal);
        wxString tip;
        if (rowInvalid)
        {
            tip = ReporterFilter::IsCompass(rows_[index].field, rows_[index].op) ?
                _("This needs compass points, e.g. N, NE or SSW.") :
                _("This needs to be a number (0 or more for minutes).");
        }
        else if (ReporterFilter::AllowsSeveralValues(rows_[index].field, rows_[index].op) &&
                 ReporterFilter::NeedsValue(rows_[index].op))
        {
            tip = _("Separate several values with spaces.");
        }
        value->SetToolTip(tip);
        value->Refresh();
    }

    // The name. It's the original's own, whatever its case, or a free one.
    wxString name = enteredName_();
    bool isOriginal = !originalName_.IsEmpty() && name.CmpNoCase(originalName_) == 0;
    wxString nameProblem = ReporterFilterStore::NameProblem(name);
    if (nameProblem.IsEmpty() && !isOriginal && callbacks_.isNameTaken && callbacks_.isNameTaken(name))
    {
        nameProblem = _("There's already a filter with this name.");
    }
    name_->SetForegroundColour(nameProblem.IsEmpty() ? normal : invalidColour());
    name_->SetToolTip(nameProblem);
    name_->Refresh();

    wxString status;
    if (invalid)
    {
        status = _("Correct the values shown in red.");
    }
    else if (rows_.empty())
    {
        status = _("Add a condition.");
    }
    else if (incomplete)
    {
        status = _("Fill in the empty values.");
    }
    else if (!nameProblem.IsEmpty())
    {
        status = nameProblem;
    }
    else if (callbacks_.countShown)
    {
        auto counts = callbacks_.countShown(getFilter().conditions);
        // TRANSLATORS: e.g. "Matches 12 of 40 stations".
        status = wxString::Format(_("Matches %d of %d stations"), counts.first, counts.second);
    }
    statusText_->SetLabel(status);

    bool savable = !invalid && !incomplete && nameProblem.IsEmpty();
    saveButton_->Enable(savable);
    applyButton_->Enable(savable);
    saveAsNewButton_->Enable(savable && !isOriginal);
    saveAsNewButton_->SetToolTip(isOriginal ? _("Change the name to save as a new filter.") :
                                              _("Keeps the original, and saves this as another filter."));
    wxString saveTip = originalName_.IsEmpty() || name == originalName_ ?
        _("Saves the filter and turns it on.") : _("Saves the filter under its new name and turns it on.");
    // TRANSLATORS: %s is a folder.
    saveTip += "\n" + wxString::Format(_("Saved Filters are kept in %s"), callbacks_.folder);
    saveButton_->SetToolTip(saveTip);
}

bool ReporterFilterEditor::save_(bool replace)
{
    // (The state is kept up to date as things are typed.)
    return callbacks_.save && callbacks_.save(*this, replace ? originalName_ : wxString());
}

void ReporterFilterEditor::apply_()
{
    if (!save_(true)) return;

    // From here on it's an existing filter that's being edited.
    originalName_ = enteredName_();
    SetTitle(_("Edit Saved Filter"));
    saveAsNewButton_->Show();
    Layout();
    updateState_();
}

QuickFilterValueDialog::QuickFilterValueDialog(wxWindow* parent, wxString const& prompt, wxString const& value,
                                               bool upperCase, std::vector<wxString> const& choices,
                                               bool severalValues, CountShown countShown, bool removable)
    : wxDialog(parent, wxID_ANY, _("Quick Filter"), wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE)
    , countShown_(std::move(countShown))
{
    SetName("quickFilter");

    auto sizer = new wxBoxSizer(wxVERTICAL);
    auto promptText = new wxStaticText(this, wxID_ANY, prompt);
    sizer->Add(promptText, 0, wxALL, FromDIP(10));

    // (A callsign isn't put in upper case as it's typed: ForceUpper() on GTK
    // leaves the cursor before each character, so "GM" came out as "MG". It's
    // upper case when it's used, and in the count below.)
    wxString initial = upperCase ? value.Upper() : value;
    wxControl* box = nullptr;
    if (choices.empty())
    {
        auto text = new wxTextCtrl(this, wxID_ANY, initial);
        value_ = text;
        box = text;
    }
    else
    {
        auto list = new wxComboBox(this, wxID_ANY, initial, wxDefaultPosition, wxDefaultSize, 0, nullptr,
                                   static_cast<int>(wxCB_DROPDOWN));
        for (auto& choice : choices) list->Append(choice);
        list->ChangeValue(initial);
        if (severalValues) list->Bind(wxEVT_COMBOBOX, [this, list](wxCommandEvent&) { addChoice_(list); });
        else list->Bind(wxEVT_COMBOBOX, [this](wxCommandEvent&) { valueChanged_(); });
        value_ = list;
        box = list;
    }
    box->SetName("quickFilter.value");
    // (Wide enough for several callsigns.)
    box->SetMinSize(wxSize(FromDIP(300), -1));
    sizer->Add(box, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(10));

    // (Room for the count before it's worked out, so the dialog doesn't
    // change size.)
    count_ = new wxStaticText(this, wxID_ANY, " ");
    count_->SetName("quickFilter.count");
    sizer->Add(count_, 0, wxEXPAND | wxALL, FromDIP(10));

    auto buttons = new wxBoxSizer(wxHORIZONTAL);
    if (removable)
    {
        // (Away from OK, on the other side.)
        auto remove = new wxButton(this, wxID_DELETE, _("Remove"));
        remove->SetName("quickFilter.remove");
        remove->SetToolTip(_("Removes this condition from the Quick Filter."));
        remove->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_DELETE); });
        buttons->Add(remove, 0, wxALIGN_CENTER_VERTICAL);
    }
    buttons->AddStretchSpacer();
    buttons->Add(CreateStdDialogButtonSizer(wxOK | wxCANCEL), 0, wxALIGN_CENTER_VERTICAL);
    sizer->Add(buttons, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
    SetSizerAndFit(sizer);
    CentreOnParent();

    shown_ = before_ = initial;
    box->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { valueChanged_(); });
    updateCount_();
    box->SetFocus();
    value_->SelectAll();
}

wxString QuickFilterValueDialog::getValue() const
{
    return value_->GetValue();
}

void QuickFilterValueDialog::valueChanged_()
{
    wxString text = value_->GetValue();
    if (text != shown_) before_ = shown_;
    shown_ = text;
    updateCount_();
}

void QuickFilterValueDialog::addChoice_(wxComboBox* list)
{
    valueChanged_();

    // (The text may or may not have been changed to what's chosen already.)
    wxString chosen = list->GetStringSelection();
    wxString before = (shown_ == chosen ? before_ : shown_).Strip(wxString::both);
    bool already = false;
    wxStringTokenizer tokens(before, " ,\t", wxTOKEN_STRTOK);
    while (tokens.HasMoreTokens())
    {
        if (tokens.GetNextToken().CmpNoCase(chosen) == 0) already = true;
    }
    wxString combined = before;
    if (!already) combined += (combined.IsEmpty() ? "" : " ") + chosen;

    value_->ChangeValue(combined);
    value_->SetInsertionPointEnd();
    before_ = before;
    shown_ = combined;
    updateCount_();
}

void QuickFilterValueDialog::updateCount_()
{
    std::pair<int, int> counts;
    wxString text = " ";
    if (countShown_ && countShown_(getValue(), counts))
    {
        // TRANSLATORS: e.g. "Matches 12 of 40 stations".
        text = wxString::Format(_("Matches %d of %d stations"), counts.first, counts.second);
    }
    count_->SetLabel(text);
}
