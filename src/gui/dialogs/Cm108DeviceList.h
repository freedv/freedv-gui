//=========================================================================
// Name:            Cm108DeviceList.h
// Purpose:         The list of CM108 sound interfaces to choose from, as
//                  shown in Settings and the setup wizard.
//
// Authors:         Mooneer Salem
// License:
//
//  All rights reserved.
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
//=========================================================================

#ifndef CM108_DEVICE_LIST_H
#define CM108_DEVICE_LIST_H

#include <vector>
#include <wx/combobox.h>
#include <wx/string.h>

class Cm108DeviceList
{
public:
    // A device as it's saved in the settings.
    struct Choice
    {
        wxString path;
        unsigned int vendorId = 0;
        unsigned int productId = 0;
    };

    explicit Cm108DeviceList(wxComboBox* combo) : combo_(combo) {}

    // Fills the combo box with the CM108 devices plugged in, with the given
    // one chosen: where it was, or else the only one with the same IDs (as
    // FreeDV would find it), or else shown as not found (so that saving the
    // settings doesn't lose it). With none given, the first one's chosen.
    void populate(Choice const& chosen);

    // Looks for devices again, keeping the current choice.
    void refresh() { populate(chosen()); }

    // What's chosen (all empty if nothing is).
    Choice chosen() const;

private:
    wxComboBox* combo_;
    std::vector<Choice> choices_; // One for each of combo_'s entries
};

#endif // CM108_DEVICE_LIST_H
