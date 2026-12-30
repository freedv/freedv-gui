//=========================================================================
// Name:            TciText.cpp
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

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>

#include "TciText.h"

namespace TciText
{

std::string ToLower(std::string str)
{
    std::transform(str.begin(), str.end(), str.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return str;
}

std::string Trim(std::string const& str)
{
    auto begin = str.find_first_not_of(" \t\r\n");
    if (begin == std::string::npos)
    {
        return "";
    }
    auto end = str.find_last_not_of(" \t\r\n");
    return str.substr(begin, end - begin + 1);
}

bool ParseUnsigned(std::string const& str, uint64_t& result)
{
    if (str.empty() || !std::all_of(str.begin(), str.end(), [](unsigned char c) { return std::isdigit(c); }))
    {
        return false;
    }
    errno = 0;
    auto value = std::strtoull(str.c_str(), nullptr, 10);
    if (errno == ERANGE)
    {
        return false;
    }
    result = value;
    return true;
}

std::string FormatCommand(std::string const& name, std::vector<std::string> const& args)
{
    std::string cmd = name;
    for (size_t index = 0; index < args.size(); index++)
    {
        cmd += (index == 0) ? ':' : ',';
        cmd += args[index];
    }
    cmd += ';';
    return cmd;
}

}
