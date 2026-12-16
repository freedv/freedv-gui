//==========================================================================
// Name:            ColumnHeaderIcon.h
// Purpose:         An icon after a wxDataViewCtrl column heading's title, on
//                  macOS.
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

#ifndef COLUMN_HEADER_ICON_H
#define COLUMN_HEADER_ICON_H

#include <wx/bmpbndl.h>
#include <wx/dataview.h>

#if defined(__WXOSX__)
// Shows the column's title followed by the icon (or, with an empty bundle,
// just the title). wxDataViewColumn::SetBitmap() can't do this on macOS: there
// a heading has an image or a title, not both. The column's title (GetTitle())
// is left as it is; a later SetTitle() drops the icon, so call this again
// after one.
void SetColumnHeaderIcon(wxDataViewColumn* column, wxBitmapBundle const& icon);

// Whether the heading shows an icon now (read from the heading itself).
bool HasColumnHeaderIcon(wxDataViewColumn* column);
#endif // defined(__WXOSX__)

#endif // COLUMN_HEADER_ICON_H
