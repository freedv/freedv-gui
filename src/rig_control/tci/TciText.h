//=========================================================================
// Name:            TciText.h
// Purpose:         Helpers for reading and writing TCI commands, shared by
//                  the TCI classes.
//
// Authors:         SQ9FK
// License:
//
//  All rights reserved.
//
//  This program is free software; you can redistribute it and/or modify
//  it under the terms of the GNU General Public License version 2.1,
//  as published by the Free Software Foundation.  This program is
//  distributed in the hope that it will be useful, but WITHOUT ANY
//  WARRANTY; without even the implied warranty of MERCHANTABILITY or
//  FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public
//  License for more details.
//
//  You should have received a copy of the GNU General Public License
//  along with this program; if not, see <http://www.gnu.org/licenses/>.
//
//=========================================================================

#ifndef TCI_TEXT_H
#define TCI_TEXT_H

#include <cstdint>
#include <string>
#include <vector>

namespace TciText
{

// The string in lower case (ASCII only, as TCI is).
std::string ToLower(std::string str);

// The string without leading or trailing white space.
std::string Trim(std::string const& str);

// Parses a whole decimal number that fits in 64 bits. Returns false (leaving
// result alone) for anything else.
bool ParseUnsigned(std::string const& str, uint64_t& result);

// A command as sent over TCI: "name:arg1,arg2,...;", or "name;" without
// arguments.
std::string FormatCommand(std::string const& name, std::vector<std::string> const& args);

}

#endif // TCI_TEXT_H
