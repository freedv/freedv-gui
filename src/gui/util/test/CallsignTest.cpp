#include <string>

#include <wx/init.h>

#include "../Callsign.h"
#include "../CallsignEntry.h"
#include "../../../test/UnitTestCommon.h"

// Callsign::IsValid() is what FreeDV Reporter's server checks a reporting
// connection's callsign against (is_callsign() in freedv-reporter.py): a
// callsign it rejects leaves the FreeDV Reporter window empty.

namespace {

bool validityIs(const char* callsign, bool expected)
{
    if (Callsign::IsValid(wxString::FromUTF8(callsign)) == expected) return true;
    std::cout << "[\"" << callsign << "\" was " << (expected ? "rejected" : "accepted") << "] ";
    return false;
}

bool acceptedIs(const char* entered, const char* previous, const char* expected)
{
    auto actual = Callsign::AcceptedValue(wxString::FromUTF8(entered), wxString::FromUTF8(previous));
    if (actual == wxString::FromUTF8(expected)) return true;
    std::cout << "[\"" << entered << "\" over \"" << previous << "\" left \""
              << actual.ToStdString() << "\", expected \"" << expected << "\"] ";
    return false;
}

bool acceptsAmateurCallsigns()
{
    bool result = true;
    result &= validityIs("W1AW", true);
    result &= validityIs("w1aw", true);
    result &= validityIs("K1A", true);
    result &= validityIs("A1A", true);
    result &= validityIs("2E0ABC", true);
    result &= validityIs("3DA0RU", true);
    result &= validityIs("4X1AB", true);
    result &= validityIs("9A1A", true);

    // Portable and other prefixes/suffixes.
    result &= validityIs("K1ABC/P", true);
    result &= validityIs("K1ABC/7", true);
    result &= validityIs("VE3/K1ABC", true);
    result &= validityIs("EA8/G4ABC/P", true);
    return result;
}

bool rejectsWhatTheServerRejects()
{
    bool result = true;

    // 11 m (CB) DX callsigns: division, club, unit number. They end in a
    // digit, which an amateur callsign never does (issue #1662).
    result &= validityIs("109HA2376", false);
    result &= validityIs("14AT001", false);
    result &= validityIs("350AT101", false);

    // Not callsigns at all, or not just one.
    result &= validityIs("", false);
    result &= validityIs("AB1", false);
    result &= validityIs("AAAA1A", false);
    result &= validityIs("W1AW/P/MM", false);
    result &= validityIs("DL1ABC-1", false);
    result &= validityIs("W1AW ", false);
    result &= validityIs(" W1AW", false);
    result &= validityIs("W1AW\n", false);

    // Letters and digits outside ASCII: wxFILTER_ALPHANUMERIC let these in.
    result &= validityIs("W1AW\xc3\xa9", false);          // é
    result &= validityIs("\xd0\xa0" "1AB", false);        // Cyrillic Р
    result &= validityIs("W\xef\xbc\x91" "AW", false);    // fullwidth 1
    return result;
}

bool acceptsCallsignsAndNothingElseIgnoringSurroundingSpace()
{
    bool result = true;
    result &= Callsign::IsAcceptable("W1AW");
    result &= Callsign::IsAcceptable("  W1AW  ");
    result &= Callsign::IsAcceptable("");
    result &= Callsign::IsAcceptable("   ");
    result &= !Callsign::IsAcceptable("109HA2376");
    result &= !Callsign::IsAcceptable(" 109HA2376 ");
    return result;
}

bool keepsThePreviousCallsignWhenWhatWasTypedIsNotOne()
{
    bool result = true;

    // What was typed, when it is a callsign, with the space around it removed.
    result &= acceptedIs("W1AW", "K6AQ", "W1AW");
    result &= acceptedIs(" W1AW ", "K6AQ", "W1AW");

    // An empty box is allowed, as before: FreeDV Reporter then only shows
    // the other stations.
    result &= acceptedIs("", "K6AQ", "");
    result &= acceptedIs("   ", "K6AQ", "");

    // What isn't one leaves the callsign that was there before.
    result &= acceptedIs("109HA2376", "K6AQ", "K6AQ");
    result &= acceptedIs("W1AW/P/MM", "", "");
    return result;
}

bool theCharacterSetIsExactlyWhatItSays()
{
    // The alphabet the format accepts, which a box also lets be typed (see
    // Callsign.h). Pinned as a string: adding, dropping or duplicating a
    // character changes what a dialog accepts.
    return wxString(Callsign::ALLOWED_CHARACTERS) ==
               "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789/";
}

bool theValidatorTakesWhatACallsignHas()
{
    // What the box checks the characters typed or pasted into it against:
    // IsValid() answers with an error message when one isn't on its include
    // list. "/" is on the list because RADEV2 carries it.
    //
    // IsValid() is protected before wxWidgets 3.1.3 (Ubuntu 22.04 ships
    // 3.0), so reach it through a copy that re-exports it.
    struct ValidatorProbe : wxTextValidator
    {
        explicit ValidatorProbe(const wxTextValidator& v) : wxTextValidator(v) {}
        using wxTextValidator::IsValid;
    };
    ValidatorProbe validator(CallsignEntry::Validator());

    if (!validator.IsValid("VE3/K1ABC").IsEmpty())
    {
        std::cout << "[the callsign box refuses \"VE3/K1ABC\"] ";
        return false;
    }
    if (validator.IsValid("W1-AW!").IsEmpty())
    {
        std::cout << "[the callsign box accepts \"W1-AW!\"] ";
        return false;
    }
    return true;
}

} // namespace

int main()
{
    wxInitializer initializer;
    if (!initializer.IsOk())
    {
        std::cout << "Could not initialize wxWidgets" << std::endl;
        return -1;
    }

    executeTestCase("acceptsAmateurCallsigns", acceptsAmateurCallsigns);
    executeTestCase("rejectsWhatTheServerRejects", rejectsWhatTheServerRejects);
    executeTestCase("acceptsCallsignsAndNothingElseIgnoringSurroundingSpace", acceptsCallsignsAndNothingElseIgnoringSurroundingSpace);
    executeTestCase("keepsThePreviousCallsignWhenWhatWasTypedIsNotOne", keepsThePreviousCallsignWhenWhatWasTypedIsNotOne);
    executeTestCase("theCharacterSetIsExactlyWhatItSays", theCharacterSetIsExactlyWhatItSays);
    executeTestCase("theValidatorTakesWhatACallsignHas", theValidatorTakesWhatACallsignHas);

    return testResult();
}
