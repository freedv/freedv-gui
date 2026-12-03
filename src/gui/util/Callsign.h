//==========================================================================
// Name:            Callsign.h
// Purpose:         Which callsigns reporting accepts.
//
// License:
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
//==========================================================================

#ifndef CALLSIGN_H
#define CALLSIGN_H

#include <wx/string.h>

namespace Callsign
{
    // The callsign format FreeDV Reporter's server accepts (and the one
    // received callsigns are reported in): an optional prefix and "/", one to
    // three letters or digits, a digit, more letters or digits ending in a
    // letter, then an optional "/" and suffix (e.g. W1AW, 2E0ABC, VE3/K1ABC,
    // K1ABC/P). ASCII only; either case. Without the "^...$" around it, it
    // finds a callsign inside a longer string.
    extern const char* const FORMAT;

    // Returns true if the whole string is a callsign in that format.
    bool IsValid(wxString const& callsign);

    // Returns true if what's in a dialog's callsign box may be saved: a
    // callsign or nothing, ignoring whitespace around it.
    bool IsAcceptable(wxString entered);

    // What a dialog's callsign box leaves in the configuration: what was
    // typed, with whitespace around it removed, when it's a callsign or the
    // box is empty; otherwise the value that was there before.
    wxString AcceptedValue(wxString entered, wxString const& previous);

    // The characters a callsign can contain: ASCII letters, digits and "/".
    extern const char* const ALLOWED_CHARACTERS;

    // The characters a callsign box lets you type: the above without "/".
    // The on-air text of 1600 and 700C/D/E has no code for "/" - codec2's
    // reliable_text gives it the same six-bit value as "0" - so a portable
    // callsign arrives at other stations as, e.g., K1ABC0P and is reported to
    // FreeDV Reporter that way. One put in the configuration by hand still
    // works: the server accepts it and RADE carries it.
    extern const char* const TYPABLE_CHARACTERS;
}

#endif // CALLSIGN_H
