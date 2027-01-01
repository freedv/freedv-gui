//=========================================================================
// Name:            tci_server_test.h
// Purpose:         The "Test Connection" button for a TCI server, in
//                  Settings and the Setup Wizard.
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

#ifndef TCI_SERVER_TEST_H
#define TCI_SERVER_TEST_H

#include <functional>
#include <memory>

#include <wx/button.h>
#include <wx/combobox.h>
#include <wx/dialog.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include "rig_control/tci/TciProbe.h"

// Runs the "Test Connection" button beside a dialog's TCI settings: connects
// to the server entered, says which radio it's for, and has the list of
// transceivers offer those the server has. All of it is used on the GUI's
// thread only.
class TciServerTest
{
public:
    // The dialog's controls. The button and status are made by the dialog
    // for this, and left to it to enable, as the others are.
    struct Controls
    {
        wxTextCtrl* host;
        wxTextCtrl* port;
        wxComboBox* transceiver;
        wxButton* button;
        wxStaticText* status;
    };

    // Lists all the transceivers that can be chosen. onChange is called when
    // a test starts or ends (see running()); the transceiver chosen may have
    // changed by then.
    TciServerTest(wxDialog* dialog, Controls const& controls, std::function<void()> onChange);

    // Gives up on a test still running.
    ~TciServerTest();

    TciServerTest(TciServerTest const&) = delete;
    TciServerTest& operator=(TciServerTest const&) = delete;

    bool running() const { return probe_ != nullptr; }

    // Gives up on a test still running, without saying anything.
    void cancel();

    // Forgets the last test's result, and lists all transceivers again.
    void reset();

    // To be called when the host or port may have changed: the last test's
    // result only holds for the server it was for.
    void serverChanged();

private:
    wxDialog* dialog_;
    Controls controls_;
    std::function<void()> onChange_;

    std::shared_ptr<TciProbe> probe_; // while a test's running
    unsigned int testNumber_;         // the last one started or given up on
    wxString testedServer_;           // the one the status is about; empty if none

    void start_();
    void onDone_(TciProbe::Result const& result);
    void setStatus_(wxString const& status);
    void listTransceivers_(int count);

    // What's entered as the server's host and port, for telling whether it's
    // still the one tested.
    wxString enteredServer_() const;
};

#endif // TCI_SERVER_TEST_H
