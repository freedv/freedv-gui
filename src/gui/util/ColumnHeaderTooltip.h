//==========================================================================
// Name:            ColumnHeaderTooltip.h
// Purpose:         A tooltip on a list column's heading.
// Created:         Dec 11, 2026
// Authors:         Barry Jackson
//
// License:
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
//==========================================================================

#ifndef COLUMN_HEADER_TOOLTIP_H
#define COLUMN_HEADER_TOOLTIP_H

#include <wx/dataview.h>
#include <wx/string.h>

// Sets (or, if empty, removes) the tooltip of a wxDataViewCtrl column's
// heading, and reads it back. wxWidgets has no way to do this, so for now it
// only works with GTK; elsewhere the tooltip is ignored and read back as empty.
void SetColumnHeaderTooltip(wxDataViewColumn* column, wxString const& tooltip);
wxString GetColumnHeaderTooltip(wxDataViewColumn* column);

// Whether this build has them: on Linux, only if it was built with the GTK3
// development files.
bool HasColumnHeaderTooltips();

#endif // COLUMN_HEADER_TOOLTIP_H
