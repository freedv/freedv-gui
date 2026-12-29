//=========================================================================
// Name:            RigMessages.h
// Purpose:         Marks messages from rig control for translation.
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

#ifndef RIG_MESSAGES_H
#define RIG_MESSAGES_H

// Rig control doesn't use wxWidgets, so a message it passes on to be shown
// (e.g. through onRigError()) is passed on in English, and translated where
// it's shown, with wxGetTranslation(). This marks the message for xgettext
// (see po/CMakeLists.txt), as wxTRANSLATE() does in the GUI. A message
// marked this way is a fixed string: anything that varies (a host name, the
// server's own words) goes in the log, or is added where it's shown.
#define RIG_TRANSLATE(str) (str)

#endif // RIG_MESSAGES_H
