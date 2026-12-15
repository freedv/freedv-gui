//==========================================================================
// Name:            mistune_state.h
// Purpose:         Which way the received RADE signal is mistuned, if at all.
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

#ifndef MISTUNE_STATE_H
#define MISTUNE_STATE_H

// Shared by FreeDVInterface, which gets it from the RADE receive step (as
// -1/0/1), and the spectrum and waterfall plots, which draw it.
enum class MistuneState : int
{
    TOO_LOW = -1,
    UNKNOWN = 0,
    TOO_HIGH = 1
};

#endif // MISTUNE_STATE_H
