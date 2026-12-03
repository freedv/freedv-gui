#include <wx/regex.h>

#include "Callsign.h"

const char* const Callsign::FORMAT =
    "(([A-Za-z0-9]+/)?[A-Za-z0-9]{1,3}[0-9][A-Za-z0-9]*[A-Za-z](/[A-Za-z0-9]+)?)";

const char* const Callsign::ALLOWED_CHARACTERS =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789/";

const char* const Callsign::TYPABLE_CHARACTERS =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";

bool Callsign::IsValid(wxString const& callsign)
{
    // "$" also matches before a newline at the end, so anything a callsign
    // can't contain is ruled out first.
    if (callsign.find_first_not_of(ALLOWED_CHARACTERS) != wxString::npos)
    {
        return false;
    }

    const wxRegEx callsignRegex(wxString("^") + FORMAT + "$");
    return callsignRegex.Matches(callsign);
}

bool Callsign::IsAcceptable(wxString entered)
{
    entered.Trim(true).Trim(false);
    return entered.IsEmpty() || IsValid(entered);
}

wxString Callsign::AcceptedValue(wxString entered, wxString const& previous)
{
    entered.Trim(true).Trim(false);
    return IsAcceptable(entered) ? entered : previous;
}
