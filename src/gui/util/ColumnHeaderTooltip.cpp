//==========================================================================
// Name:            ColumnHeaderTooltip.cpp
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

#include "ColumnHeaderTooltip.h"

#if defined(__WXGTK__) && defined(HAS_GTK3)
#include <gtk/gtk.h>
#endif // defined(__WXGTK__) && defined(HAS_GTK3)

void SetColumnHeaderTooltip(wxDataViewColumn* column, wxString const& tooltip)
{
#if defined(__WXGTK__) && defined(HAS_GTK3)
    if (column == nullptr) return;
    GtkTreeViewColumn* gtkColumn = GTK_TREE_VIEW_COLUMN(column->GetGtkHandle());
    GtkWidget* button = gtkColumn != nullptr ? gtk_tree_view_column_get_button(gtkColumn) : nullptr;
    if (button == nullptr) return;
    gtk_widget_set_tooltip_text(button, tooltip.IsEmpty() ? nullptr : (const char*)tooltip.utf8_str());
#else
    (void)column;
    (void)tooltip;
#endif // defined(__WXGTK__) && defined(HAS_GTK3)
}

wxString GetColumnHeaderTooltip(wxDataViewColumn* column)
{
#if defined(__WXGTK__) && defined(HAS_GTK3)
    if (column == nullptr) return wxString();
    GtkTreeViewColumn* gtkColumn = GTK_TREE_VIEW_COLUMN(column->GetGtkHandle());
    GtkWidget* button = gtkColumn != nullptr ? gtk_tree_view_column_get_button(gtkColumn) : nullptr;
    if (button == nullptr) return wxString();
    gchar* text = gtk_widget_get_tooltip_text(button);
    wxString result = text != nullptr ? wxString::FromUTF8(text) : wxString();
    g_free(text);
    return result;
#else
    (void)column;
    return wxString();
#endif // defined(__WXGTK__) && defined(HAS_GTK3)
}

bool HasColumnHeaderTooltips()
{
#if defined(__WXGTK__) && defined(HAS_GTK3)
    return true;
#else
    return false;
#endif // defined(__WXGTK__) && defined(HAS_GTK3)
}
