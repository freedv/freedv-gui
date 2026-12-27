//=========================================================================
// Name:            Cm108DeviceList.cpp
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

#include <algorithm>

#include <wx/intl.h>

#include "Cm108DeviceList.h"
#include "rig_control/cm108/Cm108PttController.h"

void Cm108DeviceList::populate(Choice const& chosen)
{
    choices_.clear();
    combo_->Clear();

    auto devices = Cm108PttController::FindDevices(*CreateSystemHidDeviceProvider());
    int selection = wxNOT_FOUND;
    int numWithSameIds = 0;
    int sameIdsIndex = wxNOT_FOUND;
    for (auto const& dev : devices)
    {
        wxString name = dev.product.empty() ? _("USB sound interface") : wxString::FromUTF8(dev.product.c_str());
        wxString label = wxString::Format(wxT("%s (%04x:%04x)"), name, dev.vendorId, dev.productId);

        // Two of the same kind can only be told apart by where they're
        // plugged in. (On Linux, that's a /dev/hidraw device, which is worth
        // showing anyway: it's what udev rules give access to.)
        bool showPath = true;
#if !defined(__linux__)
        showPath = std::count_if(devices.begin(), devices.end(), [&](HidDeviceInfo const& other) {
            return other.vendorId == dev.vendorId && other.productId == dev.productId;
        }) > 1;
#endif // !defined(__linux__)
        if (showPath)
        {
            label += wxT(" - ") + wxString::FromUTF8(dev.path.c_str());
        }

        int index = (int)choices_.size();
        choices_.push_back({ wxString::FromUTF8(dev.path.c_str()), dev.vendorId, dev.productId });
        combo_->Append(label);

        if (!chosen.path.IsEmpty() && choices_.back().path == chosen.path)
        {
            selection = index;
        }
        if (dev.vendorId == chosen.vendorId && dev.productId == chosen.productId)
        {
            numWithSameIds++;
            sameIdsIndex = index;
        }
    }

    if (selection == wxNOT_FOUND && numWithSameIds == 1)
    {
        // Plugged in somewhere else (FreeDV would find it there too).
        selection = sameIdsIndex;
    }
    else if (selection == wxNOT_FOUND && !chosen.path.IsEmpty())
    {
        // Not plugged in.
        selection = (int)choices_.size();
        choices_.push_back(chosen);
        // TRANSLATORS: %s is the operating system's name for a USB device that FreeDV was set up to use but can't find now.
        combo_->Append(wxString::Format(_("%s (not found)"), chosen.path));
    }
    else if (selection == wxNOT_FOUND && !choices_.empty())
    {
        selection = 0;
    }

    if (selection != wxNOT_FOUND)
    {
        combo_->SetSelection(selection);
    }
}

Cm108DeviceList::Choice Cm108DeviceList::chosen() const
{
    int selection = combo_->GetSelection();
    if (selection >= 0 && selection < (int)choices_.size())
    {
        return choices_[selection];
    }
    return Choice();
}
