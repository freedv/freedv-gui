//=========================================================================
// Name:            RigControlChoice.cpp
// Purpose:         The list of ways of controlling the radio, one of which
//                  is chosen in Settings and the setup wizard.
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

#include "RigControlChoice.h"

#include <wx/clntdata.h>
#include <wx/intl.h>

#include "../../config/RigControlConfiguration.h"

RigControlChoice::RigControlChoice(wxChoice* choice)
    : choice_(choice)
{
    // The item's type is its position, apart from OmniRig's absence
    // elsewhere than Windows (see selected()).
    choice_->Append(_("None"), new wxStringClientData("none"));
    choice_->Append(_("Hamlib"), new wxStringClientData("hamlib"));
#if defined(WIN32)
    choice_->Append(_("OmniRig"), new wxStringClientData("omnirig"));
#endif
    choice_->Append(_("TCI"), new wxStringClientData("tci"));
    choice_->Append(_("Serial port PTT"), new wxStringClientData("serial"));
    choice_->Append(_("CM108 GPIO PTT"), new wxStringClientData("cm108"));
    choice_->SetSelection(0);
}

RigControlChoice::Type RigControlChoice::selected() const
{
    int index = choice_->GetSelection();
    if (index < 0)
    {
        return NONE;
    }
#if !defined(WIN32)
    if (index >= OMNIRIG)
    {
        index++;
    }
#endif
    return (Type)index;
}

void RigControlChoice::select(Type type)
{
    int index = (int)type;
#if !defined(WIN32)
    if (type == OMNIRIG)
    {
        index = NONE;
    }
    else if (type > OMNIRIG)
    {
        index--;
    }
#endif
    choice_->SetSelection(index);
}

RigControlChoice::Type RigControlChoice::FromConfiguration(RigControlConfiguration& config)
{
    if (config.hamlibUseForPTT)
    {
        return HAMLIB;
    }
    if (config.useSerialPTT)
    {
        return SERIAL_PTT;
    }
    if (config.useCm108PTT)
    {
        return CM108_PTT;
    }
#if defined(WIN32)
    if (config.useOmniRig)
    {
        return OMNIRIG;
    }
#endif
    if (config.useTci)
    {
        return TCI;
    }
    return NONE;
}

void RigControlChoice::ToConfiguration(Type type, RigControlConfiguration& config)
{
    config.hamlibUseForPTT = (type == HAMLIB);
    config.useSerialPTT = (type == SERIAL_PTT);
    config.useCm108PTT = (type == CM108_PTT);
    config.useTci = (type == TCI);
#if defined(WIN32)
    // (Elsewhere, OmniRig's setting, only ever used on Windows, is left as
    // it is: e.g. in a configuration copied from there.)
    config.useOmniRig = (type == OMNIRIG);
#endif
}
