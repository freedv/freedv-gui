//=========================================================================
// Name:            tci_server_test.cpp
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

#include <algorithm>
#include <chrono>
#include <utility>

#include <wx/intl.h>
#include <wx/msgdlg.h>

#include "tci_server_test.h"
#include "../util/wxMessageBoxWrapper.h"

using namespace std::chrono_literals;

// As many as the setting allows (see RigControlConfiguration).
static constexpr int MAX_TRANSCEIVERS = 8;

// Longer than a server that's there is given to answer (5 s for the
// handshake and 2 s to say it's ready: see TciSession), but not as long as
// the system may go on trying to reach a computer that isn't.
static constexpr auto TEST_TIMEOUT = 10s;

TciServerTest::TciServerTest(wxDialog* dialog, Controls const& controls, std::function<void()> onChange)
    : dialog_(dialog)
    , controls_(controls)
    , onChange_(std::move(onChange))
    , testNumber_(0)
{
    listTransceivers_(MAX_TRANSCEIVERS);

    // Room for its text, which it doesn't have yet.
    controls_.status->SetMinSize(wxSize(-1, controls_.status->GetCharHeight()));
    controls_.button->SetToolTip(_("Connect to the TCI server to check the host and port, without transmitting"));
    controls_.button->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { start_(); });
}

TciServerTest::~TciServerTest()
{
    // (The dialog's going away, so it isn't told.)
    if (probe_ != nullptr)
    {
        probe_->cancel();
    }
}

void TciServerTest::cancel()
{
    if (probe_ == nullptr)
    {
        return;
    }

    probe_->cancel();
    probe_ = nullptr;
    testNumber_++; // its result may be on its way to onDone_() already
    testedServer_.clear();
    setStatus_(wxEmptyString);
    onChange_();
}

void TciServerTest::reset()
{
    cancel();
    testedServer_.clear();
    setStatus_(wxEmptyString);
    listTransceivers_(MAX_TRANSCEIVERS);
}

void TciServerTest::serverChanged()
{
    if (!testedServer_.IsEmpty() && enteredServer_() != testedServer_)
    {
        reset();
    }
}

void TciServerTest::start_()
{
    if (probe_ != nullptr)
    {
        return;
    }
    reset();

    wxString host = controls_.host->GetValue();
    host.Trim(true).Trim(false);
    long long port = 0;
    if (host.IsEmpty() || !controls_.port->GetValue().Strip(wxString::both).ToLongLong(&port) || port < 1 || port > 65535)
    {
        wxMessageBox(_("Please enter the host name and port of the TCI server."),
            _("Error"), wxOK | wxICON_ERROR, dialog_);
        return;
    }

    testedServer_ = enteredServer_();
    setStatus_(_("Connecting..."));

    // The result's handed over to this thread, where it's dropped if the
    // test has been given up on meanwhile.
    auto number = ++testNumber_;
    probe_ = TciProbe::Start((const char*)host.ToUTF8(), (int)port, TEST_TIMEOUT, [this, number](TciProbe::Result const& result) {
        dialog_->CallAfter([this, number, result]() {
            if (number == testNumber_)
            {
                onDone_(result);
            }
        });
    });
    onChange_();
}

void TciServerTest::onDone_(TciProbe::Result const& result)
{
    probe_ = nullptr;

    if (!result.error.empty())
    {
        testedServer_.clear();
        setStatus_(wxEmptyString);
        onChange_();
        wxMessageBox(wxGetTranslation(wxString::FromUTF8(result.error.c_str())),
            _("Error"), wxOK | wxICON_ERROR, dialog_);
        return;
    }

    wxString name = wxString::FromUTF8(result.device.c_str());
    if (name.IsEmpty())
    {
        name = controls_.host->GetValue().Strip(wxString::both);
    }

    wxString status;
    if (result.numTransceivers > 0)
    {
        // The transceiver chosen goes back to the first if there's no such
        // one here.
        listTransceivers_(std::min(result.numTransceivers, MAX_TRANSCEIVERS));

        // TRANSLATORS: %s is the radio's name, as the TCI server gives it (or the server's host name), and %d how many transceivers (receivers) the server has.
        status = wxString::Format(wxPLURAL("Connected to %s (%d transceiver)", "Connected to %s (%d transceivers)", result.numTransceivers),
            name, result.numTransceivers);
    }
    else
    {
        // TRANSLATORS: %s is the radio's name, as the TCI server gives it, or the server's host name.
        status = wxString::Format(_("Connected to %s"), name);
    }
    setStatus_(status);
    onChange_();
}

void TciServerTest::setStatus_(wxString const& status)
{
    controls_.status->SetLabelText(status);

    // It may be cut short to fit.
    if (status.IsEmpty())
    {
        controls_.status->UnsetToolTip();
    }
    else
    {
        controls_.status->SetToolTip(status);
    }
}

void TciServerTest::listTransceivers_(int count)
{
    auto* list = controls_.transceiver;
    if ((int)list->GetCount() == count)
    {
        return;
    }

    int selection = list->GetSelection();
    list->Clear();
    for (int trx = 1; trx <= count; trx++)
    {
        list->Append(wxString::Format("%d", trx));
    }
    list->SetSelection(selection >= 0 && selection < count ? selection : 0);
}

wxString TciServerTest::enteredServer_() const
{
    return controls_.host->GetValue().Strip(wxString::both) + wxT("\n") + controls_.port->GetValue().Strip(wxString::both);
}
