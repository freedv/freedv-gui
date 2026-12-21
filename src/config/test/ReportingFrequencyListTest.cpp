#include <cinttypes>
#include <vector>

#include <wx/init.h>
#include <wx/numformatter.h>
#include <wx/string.h>

#include "../ReportingConfiguration.h"
#include "../../test/UnitTestCommon.h"

// The frequency list is stored on disk as MHz in US format with six decimal
// places (i.e. down to the Hz) but is presented to the user as either MHz
// (four decimal places) or kHz (one decimal place) in their own locale.

namespace {

using StringList = std::vector<wxString>;

bool listIs(StringList const& actual, StringList const& expected)
{
    if (actual != expected)
    {
        std::cout << "[got {";
        for (auto& val : actual) std::cout << " " << val.ToStdString();
        std::cout << " }, expected {";
        for (auto& val : expected) std::cout << " " << val.ToStdString();
        std::cout << " }] ";
        return false;
    }
    return true;
}

wxString storedFormat(uint64_t freqHz)
{
    return wxString::Format("%" PRIu64 ".%06" PRIu64, freqHz / 1000000, freqHz % 1000000);
}

bool loadConvertsToMHz()
{
    ReportingConfiguration config;
    config.reportingFrequencyAsKhz = false;
    config.reportingFrequencyList.setWithoutProcessing({ "14.236000", "7.177000", "3.625", "50", "1.997500" });
    return listIs(config.reportingFrequencyList.get(), { "1.9975", "3.6250", "7.1770", "14.2360", "50.0000" });
}

bool loadConvertsToKHz()
{
    ReportingConfiguration config;
    config.reportingFrequencyAsKhz = true;
    config.reportingFrequencyList.setWithoutProcessing({ "14.236000", "7.177000", "3.625", "50", "1.997500" });
    return listIs(config.reportingFrequencyList.get(), { "1997.5", "3625.0", "7177.0", "14236.0", "50000.0" });
}

bool saveConvertsFromMHz()
{
    ReportingConfiguration config;
    config.reportingFrequencyAsKhz = false;
    config.reportingFrequencyList = StringList { "14.2360", "7.1770", "3.625", "50", "1.9975" };
    return listIs(
        config.reportingFrequencyList.getWithoutProcessing(), 
        { "14.236000", "7.177000", "3.625000", "50.000000", "1.997500" });
}

bool saveConvertsFromKHz()
{
    ReportingConfiguration config;
    config.reportingFrequencyAsKhz = true;
    config.reportingFrequencyList = StringList { "14236.0", "7177.0", "3625", "50000", "1997.5" };
    return listIs(
        config.reportingFrequencyList.getWithoutProcessing(), 
        { "14.236000", "7.177000", "3.625000", "50.000000", "1.997500" });
}

// Saves every frequency between 1.8 and 54 MHz (in steps of the smallest unit
// that can be displayed) and verifies that what's stored is that exact frequency.
bool savedFrequencyIsExact(bool asKhz)
{
    const uint64_t MIN_FREQ_HZ = 1800000;
    const uint64_t MAX_FREQ_HZ = 54000000;
    const uint64_t STEP_HZ = 100; // both display formats have 100 Hz resolution

    ReportingConfiguration config;
    config.reportingFrequencyAsKhz = asKhz;

    StringList displayed;
    StringList expected;
    for (uint64_t freqHz = MIN_FREQ_HZ; freqHz <= MAX_FREQ_HZ; freqHz += STEP_HZ)
    {
        // Style_None as thousands separators aren't relevant to this test.
        displayed.push_back(
            asKhz ?
            wxNumberFormatter::ToString(freqHz / 1000.0, 1, wxNumberFormatter::Style_None) :
            wxNumberFormatter::ToString(freqHz / 1000000.0, 4, wxNumberFormatter::Style_None));
        expected.push_back(storedFormat(freqHz));
    }

    config.reportingFrequencyList = displayed;
    StringList stored = config.reportingFrequencyList.getWithoutProcessing();
    if (stored.size() != expected.size())
    {
        std::cout << "[got " << stored.size() << " entries, expected " << expected.size() << "] ";
        return false;
    }

    size_t numWrong = 0;
    for (size_t index = 0; index < expected.size(); index++)
    {
        if (stored[index] != expected[index])
        {
            if (numWrong == 0)
            {
                std::cout << "[e.g. " << displayed[index].ToStdString() << " stored as " 
                          << stored[index].ToStdString() << ", expected " << expected[index].ToStdString() << "] ";
            }
            numWrong++;
        }
    }

    if (numWrong > 0)
    {
        std::cout << "[" << numWrong << " of " << expected.size() << " frequencies stored incorrectly] ";
    }
    return numWrong == 0;
}

bool savedThenLoadedIsUnchanged(bool asKhz)
{
    ReportingConfiguration config;
    config.reportingFrequencyAsKhz = asKhz;

    StringList displayed = 
        asKhz ? 
        StringList { "2002.0", "7177.5", "14236.0", "50313.0" } :
        StringList { "2.0020", "7.1775", "14.2360", "50.3130" };
    config.reportingFrequencyList = displayed;
    return listIs(config.reportingFrequencyList.get(), displayed);
}

// A frequency added to the list goes before the first one above it.
bool sortedFrequencyIndex()
{
    StringList list { "3.6250", "7.1770", "14.2360" };
    return ReportingConfiguration::SortedFrequencyIndex(list, 1.9975) == 0 &&
           ReportingConfiguration::SortedFrequencyIndex(list, 10.136) == 2 &&
           ReportingConfiguration::SortedFrequencyIndex(list, 28.33) == 3 &&
           ReportingConfiguration::SortedFrequencyIndex(StringList {}, 7.0) == 0;
}

// What's typed as a frequency, in the units shown: only a frequency gives
// one, rather than one made up from something else.
bool displayedFrequencyToHz()
{
    auto hz = [](const char* text, bool asKhz) { return ReportingConfiguration::DisplayedFrequencyToHz(text, asKhz); };
    bool result = true;
    result &= hz("14.2360", false) == 14236000;
    result &= hz("14236.0", true) == 14236000;
    result &= hz(" 7.0700 ", false) == 7070000;
    result &= hz("0.0000004", false) == 0;     // rounds to under 1 Hz
    result &= hz("", false) == 0;
    result &= hz("abc", false) == 0;
    result &= hz("-14.2", false) == 0;
    result &= hz("0", false) == 0;
    result &= hz("1e400", false) == 0;
    result &= hz("999999999999999999999999", false) == 0;
    result &= hz("1000000", false) == 1000000000000ULL;   // the highest
    result &= hz("1000001", false) == 0;
    return result;
}

// Moving a listed frequency between dial and centre (the list's kept as
// dial frequencies, and may be shown as centre ones) gives one written the
// same way, and back again; nothing below 0 Hz, nor from what isn't one.
bool offsetDisplayedFrequency()
{
    auto off = [](const char* text, bool asKhz, int64_t offsetHz) { return ReportingConfiguration::OffsetDisplayedFrequency(text, asKhz, offsetHz); };
    bool result = true;
    result &= off("14.2360", false, 1500) == "14.2375";
    result &= off("14.2375", false, -1500) == "14.2360";
    result &= off("14236.0", true, 1500) == "14237.5";
    result &= off("14237.5", true, -1500) == "14236.0";
    result &= off("7.1770", false, 0) == "7.1770";
    result &= off("1.0", true, -1500).IsEmpty();
    result &= off("1.5", true, -1500).IsEmpty();
    result &= off("abc", false, 1500).IsEmpty();
    result &= off("", false, 1500).IsEmpty();
    return result;
}

bool hzToDisplayedFrequency()
{
    return ReportingConfiguration::HzToDisplayedFrequency(14237500, false) == "14.2375" &&
           ReportingConfiguration::HzToDisplayedFrequency(14237500, true) == "14237.5";
}

// Only what FreeDV writes loads from the file: anything else written there
// (a sign, a word, a number too big to be a frequency) is dropped, and digits
// below 1 Hz are ignored.
bool loadDropsWhatIsNotAFrequency()
{
    ReportingConfiguration config;
    config.reportingFrequencyAsKhz = false;
    config.reportingFrequencyList.setWithoutProcessing(
        { "14.236000", "-5.000000", "abc", "7.1x", "99999999999999999.0", "3.6250001", "1.-5" });
    return listIs(config.reportingFrequencyList.get(), { "3.6250", "14.2360" });
}

// Nor does a frequency too small for the list to show as one (under 50 Hz,
// shown as "0.0000" or "0.0"), which nothing could select to remove: the
// 0.000000 an entry that isn't a frequency is saved as, or one an older
// version let in. From 50 Hz it rounds to the 100 Hz the list can show.
bool loadDropsWhatTheListCannotShow(bool asKhz)
{
    ReportingConfiguration config;
    config.reportingFrequencyAsKhz = asKhz;
    config.reportingFrequencyList.setWithoutProcessing(
        { "0.000000", "0.000001", "0.000049", "0.000050", "14.236000" });
    return asKhz ?
        listIs(config.reportingFrequencyList.get(), { "0.1", "14236.0" }) :
        listIs(config.reportingFrequencyList.get(), { "0.0001", "14.2360" });
}

// Settings and the main window both add to the list through ListedFrequency:
// a frequency to the nearest 100 Hz, as the list shows it, and nothing for
// one that rounds to no frequency at all.
bool listedFrequency()
{
    auto listed = [](const char* text, bool asKhz) { return ReportingConfiguration::ListedFrequency(text, asKhz); };
    bool result = true;
    result &= listed("14.236", false) == "14.2360";
    result &= listed("14.23604", false) == "14.2360";
    result &= listed("14.23605", false) == "14.2361";   // 14236050 Hz, rounded up
    result &= listed("14236.04", true) == "14236.0";
    result &= listed("14236.05", true) == "14236.1";
    result &= listed("0.0001", false) == "0.0001";
    result &= listed("0.00005", false) == "0.0001";
    result &= listed("0.05", true) == "0.1";
    for (auto text : { "0.000049", "0.00004", "0.000001", "0", "-5", "abc", "" })
    {
        result &= listed(text, false).IsEmpty();
    }
    result &= listed("0.049", true).IsEmpty();
    return result;
}

// Entries that aren't a positive frequency (a cleared field, a stray zero,
// something negative or blank) store as zero rather than as a garbage
// frequency.
bool nonPositiveEntriesStoreAsZero()
{
    ReportingConfiguration config;
    config.reportingFrequencyAsKhz = false;
    config.reportingFrequencyList = StringList { "0", "-1.5", "", "0.0000" };
    return listIs(config.reportingFrequencyList.getWithoutProcessing(),
                  { "0.000000", "0.000000", "0.000000", "0.000000" });
}

}

int main()
{
    wxInitializer initializer;
    if (!initializer.IsOk())
    {
        std::cout << "Could not initialize wxWidgets" << std::endl;
        return -1;
    }

    executeTestCase("loadConvertsToMHz", loadConvertsToMHz);
    executeTestCase("loadConvertsToKHz", loadConvertsToKHz);
    executeTestCase("saveConvertsFromMHz", saveConvertsFromMHz);
    executeTestCase("saveConvertsFromKHz", saveConvertsFromKHz);
    executeTestCase("savedFrequencyIsExact (MHz)", []() { return savedFrequencyIsExact(false); });
    executeTestCase("savedFrequencyIsExact (kHz)", []() { return savedFrequencyIsExact(true); });
    executeTestCase("savedThenLoadedIsUnchanged (MHz)", []() { return savedThenLoadedIsUnchanged(false); });
    executeTestCase("savedThenLoadedIsUnchanged (kHz)", []() { return savedThenLoadedIsUnchanged(true); });
    executeTestCase("sortedFrequencyIndex", sortedFrequencyIndex);
    executeTestCase("nonPositiveEntriesStoreAsZero", nonPositiveEntriesStoreAsZero);
    executeTestCase("displayedFrequencyToHz", displayedFrequencyToHz);
    executeTestCase("loadDropsWhatIsNotAFrequency", loadDropsWhatIsNotAFrequency);
    executeTestCase("loadDropsWhatTheListCannotShow (MHz)", []() { return loadDropsWhatTheListCannotShow(false); });
    executeTestCase("loadDropsWhatTheListCannotShow (kHz)", []() { return loadDropsWhatTheListCannotShow(true); });
    executeTestCase("listedFrequency", listedFrequency);
    executeTestCase("offsetDisplayedFrequency", offsetDisplayedFrequency);
    executeTestCase("hzToDisplayedFrequency", hzToDisplayedFrequency);
    return testResult();
}
