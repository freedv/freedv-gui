//==========================================================================
// Name:            CallsignEntry.h
// Purpose:         The dialogs' callsign boxes: what can be typed, and
//                  whether what's there will be saved.
//
// License:
//
//  This program is free software; you can redistribute it and/or modify
//  it under the terms of the GNU Lesser General Public License version 2.1,
//  as published by the Free Software Foundation.  This program is
//  distributed in the hope that it will be useful, but WITHOUT ANY
//  WARRANTY; without even the implied warranty of MERCHANTABILITY or
//  FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public License
//  for more details.
//
//  You should have received a copy of the GNU Lesser General Public License
//  along with this program; if not, see <http://www.gnu.org/licenses/>.
//
//==========================================================================

#ifndef CALLSIGN_ENTRY_H
#define CALLSIGN_ENTRY_H

#include <wx/colour.h>
#include <wx/intl.h>
#include <wx/string.h>
#include <wx/textctrl.h>
#include <wx/valtext.h>

#include "Callsign.h"

// The dialogs' callsign boxes.
class CallsignEntry
{
public:
    // Lets only ASCII letters and digits be typed or pasted into the box.
    // (wxFILTER_ALPHANUMERIC follows the locale, so it let in accented and
    // non-Latin letters and digits, which no callsign has; and "/" is left out
    // on purpose, see Callsign::TYPABLE_CHARACTERS.)
    static wxTextValidator Validator()
    {
        wxTextValidator validator(wxFILTER_INCLUDE_CHAR_LIST);
        validator.SetCharIncludes(Callsign::TYPABLE_CHARACTERS);
        return validator;
    }

    // Shows the box in red, with a tooltip saying why, while what's in it
    // won't be saved.
    static void ShowValidity(wxTextCtrl* callsignCtrl)
    {
        bool valid = Callsign::IsAcceptable(callsignCtrl->GetValue());
        callsignCtrl->SetForegroundColour(valid ? wxNullColour : *wxRED);
        if (valid)
        {
            callsignCtrl->UnsetToolTip();
        }
        else
        {
            callsignCtrl->SetToolTip(
                _("Not a callsign FreeDV Reporter accepts, so it will not be saved. An amateur radio callsign "
                  "has a digit after its first one to three characters and ends in a letter "
                  "(e.g. W1AW, 2E0ABC or 3DA0RU)."));
        }
        callsignCtrl->Refresh();
    }

private:
    CallsignEntry() = delete;
    CallsignEntry(const CallsignEntry&) = delete;
    ~CallsignEntry() = delete;
};

#endif // CALLSIGN_ENTRY_H
