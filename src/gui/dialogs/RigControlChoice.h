//=========================================================================
// Name:            RigControlChoice.h
// Purpose:         The list of ways of controlling the radio (Hamlib,
//                  OmniRig, TCI, serial port PTT, CM108 GPIO PTT), one of
//                  which is chosen in Settings and the setup wizard.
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

#ifndef RIG_CONTROL_CHOICE_H
#define RIG_CONTROL_CHOICE_H

#include <wx/choice.h>

class RigControlConfiguration;

class RigControlChoice
{
public:
    // In the order listed. (OmniRig is only offered on Windows.)
    enum Type
    {
        NONE,
        HAMLIB,
        OMNIRIG,
        TCI,
        SERIAL_PTT,
        CM108_PTT,
    };

    // Fills in the given (empty) list. Each item has its type's name
    // ("none", "hamlib", "omnirig", "tci", "serial", "cm108") attached,
    // for the GUI tests.
    explicit RigControlChoice(wxChoice* choice);

    Type selected() const;
    void select(Type type);

    // The one the configuration uses. (Older versions could combine serial
    // port or CM108 PTT with OmniRig or TCI controlling the frequency; for
    // those, it's the PTT, which keys the radio.)
    static Type FromConfiguration(RigControlConfiguration& config);

    // Turns on the chosen one in the configuration, and the others off.
    static void ToConfiguration(Type type, RigControlConfiguration& config);

private:
    wxChoice* choice_;
};

#endif // RIG_CONTROL_CHOICE_H
