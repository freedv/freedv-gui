#include <iostream>
#include <string>

#include <wx/init.h>

#include "../ReporterFilter.h"
#include "../../../test/UnitTestCommon.h"

// The conditions the FreeDV Reporter window filters its list of stations by
// (issue #1101).

namespace {

using Field = ReporterFilter::Field;
using Op = ReporterFilter::Op;
using Condition = ReporterFilter::Condition;

const wxDateTime NOW(1, wxDateTime::Jun, 2026, 12, 0, 0);

ReporterFilter::Row station()
{
    ReporterFilter::Row row;
    row.text[(int)Field::CALLSIGN] = "G4MKT";
    row.text[(int)Field::GRID_SQUARE] = "IO83";
    row.text[(int)Field::DISTANCE] = "312";
    row.number[(int)Field::DISTANCE] = 312.4;
    row.number[(int)Field::HEADING] = 45;
    row.number[(int)Field::FREQUENCY] = 3643000;
    row.number[(int)Field::SNR] = 7;
    row.text[(int)Field::STATUS] = "RX Only";
    row.text[(int)Field::TX_MODE] = "RADEV1";
    row.text[(int)Field::MESSAGE] = "  3 - next in the net";
    row.time[(int)Field::LAST_TX] = NOW - wxTimeSpan::Minutes(20);
    row.time[(int)Field::LAST_UPDATE] = NOW - wxTimeSpan::Minutes(2);
    return row;
}

bool matches(Condition const& condition, bool expected, ReporterFilter::Row const& row = station())
{
    if (ReporterFilter::Matches(condition, row, NOW) == expected) return true;
    std::cout << "[" << ReporterFilter::Serialize(condition).ToStdString() << " "
              << (expected ? "didn't match" : "matched") << "] ";
    return false;
}

bool comparesNumbersInFixedUnits()
{
    bool result = true;
    result &= matches({Field::DISTANCE, Op::LESS_THAN, "1000"}, true);
    result &= matches({Field::DISTANCE, Op::MORE_THAN, "312.4"}, false);
    result &= matches({Field::DISTANCE, Op::AT_LEAST, "312.4"}, true);
    result &= matches({Field::DISTANCE, Op::AT_MOST, "312"}, false);
    result &= matches({Field::DISTANCE, Op::EQUAL, "312.4"}, true);
    result &= matches({Field::DISTANCE, Op::NOT_EQUAL, "312.4"}, false);
    result &= matches({Field::FREQUENCY, Op::LESS_THAN, "4000000"}, true);
    result &= matches({Field::SNR, Op::AT_LEAST, "10"}, false);

    // A value that isn't a number is ignored, as before.
    result &= matches({Field::DISTANCE, Op::LESS_THAN, "far"}, true);
    return result;
}

bool comparesTextIgnoringCase()
{
    bool result = true;
    result &= matches({Field::STATUS, Op::IS, "rx only"}, true);
    result &= matches({Field::STATUS, Op::IS_NOT, "RX Only"}, false);
    result &= matches({Field::CALLSIGN, Op::CONTAINS, "mk"}, true);
    result &= matches({Field::CALLSIGN, Op::DOES_NOT_CONTAIN, "mk"}, false);
    result &= matches({Field::CALLSIGN, Op::STARTS_WITH, "g4"}, true);
    result &= matches({Field::CALLSIGN, Op::DOES_NOT_START_WITH, "G4"}, false);
    result &= matches({Field::GRID_SQUARE, Op::STARTS_WITH, "JO"}, false);

    // The UK net convention: a message starting with the station's place in
    // the queue. Leading spaces don't count.
    result &= matches({Field::MESSAGE, Op::STARTS_WITH_NUMBER, ""}, true);
    result &= matches({Field::MESSAGE, Op::DOES_NOT_START_WITH_NUMBER, ""}, false);
    result &= matches({Field::CALLSIGN, Op::STARTS_WITH_NUMBER, ""}, false);
    auto empty = station();
    empty.text[(int)Field::MESSAGE] = "";
    result &= matches({Field::MESSAGE, Op::STARTS_WITH_NUMBER, ""}, false, empty);

    // Earlier versions' alphabetical comparisons still work.
    result &= matches({Field::CALLSIGN, Op::LESS_THAN, "K"}, true);
    result &= matches({Field::CALLSIGN, Op::AT_LEAST, "K"}, false);
    return result;
}

bool comparesTimesInMinutesAgo()
{
    bool result = true;
    result &= matches({Field::LAST_TX, Op::WITHIN_MINUTES, "30"}, true);
    result &= matches({Field::LAST_TX, Op::WITHIN_MINUTES, "10"}, false);
    result &= matches({Field::LAST_TX, Op::MORE_THAN_MINUTES_AGO, "10"}, true);
    result &= matches({Field::LAST_UPDATE, Op::MORE_THAN_MINUTES_AGO, "5"}, false);

    // Never having transmitted is more than any number of minutes ago.
    auto quiet = station();
    quiet.time[(int)Field::LAST_TX] = wxInvalidDateTime;
    result &= matches({Field::LAST_TX, Op::WITHIN_MINUTES, "1440"}, false, quiet);
    result &= matches({Field::LAST_TX, Op::MORE_THAN_MINUTES_AGO, "1440"}, true, quiet);

    // Negative or missing minutes are ignored.
    result &= matches({Field::LAST_TX, Op::WITHIN_MINUTES, "-5"}, true);
    return result;
}

bool everyConditionMustMatch()
{
    // The issue's "UK NET" example.
    ReporterFilter::Conditions ukNet {
        {Field::DISTANCE, Op::LESS_THAN, "1609.34"},
        {Field::LAST_TX, Op::WITHIN_MINUTES, "60"},
        {Field::MESSAGE, Op::STARTS_WITH_NUMBER, ""},
    };
    bool result = ReporterFilter::MatchesAll(ukNet, station(), NOW);
    ukNet.push_back({Field::STATUS, Op::IS_NOT, "RX Only"});
    result &= !ReporterFilter::MatchesAll(ukNet, station(), NOW);
    result &= ReporterFilter::MatchesAll({}, station(), NOW);

    // Two conditions on one column make a range.
    ReporterFilter::Conditions range {{Field::DISTANCE, Op::AT_LEAST, "300"}, {Field::DISTANCE, Op::LESS_THAN, "400"}};
    result &= ReporterFilter::MatchesAll(range, station(), NOW);
    range[1].value = "310";
    result &= !ReporterFilter::MatchesAll(range, station(), NOW);
    return result;
}

bool offersWhatSuitsEachColumn()
{
    bool result = true;
    result &= ReporterFilter::OpsFor(Field::DISTANCE).size() == 6;
    result &= ReporterFilter::OpsFor(Field::LAST_TX) ==
              std::vector<Op>({Op::WITHIN_MINUTES, Op::MORE_THAN_MINUTES_AGO});
    result &= ReporterFilter::OpsFor(Field::MESSAGE).front() == Op::IS;
    result &= !ReporterFilter::NeedsValue(Op::STARTS_WITH_NUMBER);
    result &= ReporterFilter::NeedsValue(Op::CONTAINS);

    // Callsign columns are typed in upper case.
    result &= ReporterFilter::IsCallsign(Field::CALLSIGN);
    result &= ReporterFilter::IsCallsign(Field::LAST_RX_CALLSIGN);
    result &= !ReporterFilter::IsCallsign(Field::GRID_SQUARE);
    result &= !ReporterFilter::IsCallsign(Field::MESSAGE);

    // Text can still have an alphabetical comparison from an earlier
    // version; nothing else can have what it doesn't offer.
    result &= ReporterFilter::Fits(Field::CALLSIGN, Op::AT_LEAST);
    result &= ReporterFilter::Fits(Field::CALLSIGN, Op::IS);
    result &= !ReporterFilter::Fits(Field::CALLSIGN, Op::WITHIN_MINUTES);
    result &= !ReporterFilter::Fits(Field::DISTANCE, Op::CONTAINS);
    result &= !ReporterFilter::Fits(Field::LAST_TX, Op::AT_LEAST);

    // What doesn't fit a column isn't used, or read back.
    result &= !ReporterFilter::IsUsable({Field::LAST_TX, Op::CONTAINS, "x"});
    result &= !ReporterFilter::IsUsable({Field::DISTANCE, Op::STARTS_WITH, "1"});
    Condition parsed;
    result &= !ReporterFilter::Parse("distance|contains|1", parsed);
    return result;
}

bool convertsUnitsBothWays()
{
    bool result = true;
    wxString value;

    // 1000 miles is 1609.34 km; and back.
    result &= ReporterFilter::FromDisplayValue(Field::DISTANCE, "1000", false, true, value);
    result &= value.StartsWith("1609.34");
    result &= ReporterFilter::ToDisplayValue(Field::DISTANCE, value, false, true) == "1000";
    result &= ReporterFilter::ToDisplayValue(Field::DISTANCE, value, true, true).StartsWith("1609.34");

    // Frequencies in kHz or MHz, saved in Hz.
    result &= ReporterFilter::FromDisplayValue(Field::FREQUENCY, "14.236", false, false, value) && value == "14236000";
    result &= ReporterFilter::FromDisplayValue(Field::FREQUENCY, "14236", false, true, value) && value == "14236000";
    result &= ReporterFilter::ToDisplayValue(Field::FREQUENCY, "7177000", false, false) == "7.177";

    // Text is left alone; numbers must be numbers.
    result &= ReporterFilter::FromDisplayValue(Field::MESSAGE, " 73 ", true, true, value) && value == " 73 ";
    result &= !ReporterFilter::FromDisplayValue(Field::DISTANCE, "far", true, true, value);
    result &= !ReporterFilter::FromDisplayValue(Field::LAST_TX, "-1", true, true, value);
    result &= !ReporterFilter::FromDisplayValue(Field::SNR, "", true, true, value);
    return result;
}

bool readsFiltersFromEarlierVersions()
{
    bool result = true;
    Condition condition;

    // Distance >= 4000 (miles, as shown then) is kept, in km.
    result &= ReporterFilter::FromLegacy(2, 0, "4000", false, true, condition);
    result &= condition.field == Field::DISTANCE && condition.op == Op::AT_LEAST &&
              condition.value.StartsWith("6437.3");

    // Frequency < 14.3 MHz, in Hz.
    result &= ReporterFilter::FromLegacy(5, 4, "14.3", false, false, condition);
    result &= condition.op == Op::LESS_THAN && condition.value == "14300000";

    // Text equal/not equal become is/is not; other comparisons stay.
    result &= ReporterFilter::FromLegacy(7, 3, "RX Only", true, true, condition);
    result &= condition.field == Field::STATUS && condition.op == Op::IS_NOT && condition.value == "RX Only";
    result &= ReporterFilter::FromLegacy(0, 4, "K", true, true, condition);
    result &= condition.op == Op::LESS_THAN;

    // Times compared as text, values that weren't numbers, and things that
    // were never filters are dropped.
    result &= !ReporterFilter::FromLegacy(9, 0, "12:00", true, true, condition);
    result &= !ReporterFilter::FromLegacy(2, 0, "far", true, true, condition);
    result &= !ReporterFilter::FromLegacy(2, -1, "", true, true, condition);
    result &= !ReporterFilter::FromLegacy(13, 0, "1", true, true, condition);
    return result;
}

bool savesAndReadsBack()
{
    ReporterFilter::Conditions conditions {
        {Field::MESSAGE, Op::CONTAINS, "a;b|c\\d"},
        {Field::DISTANCE, Op::LESS_THAN, "1609.34"},
        {Field::MESSAGE, Op::STARTS_WITH_NUMBER, ""},
    };
    bool result = ReporterFilter::ParseList(ReporterFilter::SerializeList(conditions)) == conditions;
    result &= ReporterFilter::ParseList("").empty();

    // What isn't understood is skipped, not the whole list.
    auto parsed = ReporterFilter::ParseList("nonsense;bogus|is|x;status|is_not|RX Only;distance|sideways|1");
    result &= parsed.size() == 1 && parsed[0] == Condition({Field::STATUS, Op::IS_NOT, "RX Only"});
    return result;
}

bool exportsAndImportsNamedSets()
{
    ReporterFilter::NamedSet set {"UK NET", {{Field::DISTANCE, Op::LESS_THAN, "1609.34"},
                                             {Field::MESSAGE, Op::STARTS_WITH, "net | 1"}}};
    ReporterFilter::NamedSet imported;
    bool result = ReporterFilter::Import(ReporterFilter::Export(set), imported);
    result &= imported.name == set.name && imported.conditions == set.conditions;

    // Windows line endings are fine; other files aren't filters.
    wxString exported = ReporterFilter::Export(set);
    exported.Replace("\n", "\r\n");
    result &= ReporterFilter::Import(exported, imported) && imported.conditions == set.conditions;
    result &= !ReporterFilter::Import("hello\nname=x\n", imported);
    result &= !ReporterFilter::Import("FreeDV Reporter filter 1\nstatus|is|TX\n", imported);

    // A condition that can't be read (from a later version, say) isn't
    // dropped: the filter isn't taken, and the condition is named.
    wxString unreadable;
    result &= !ReporterFilter::Import("FreeDV Reporter filter 1\nname=x\nstatus|is|TX\nantenna|is|yagi\n",
                                      imported, &unreadable);
    result &= unreadable == "antenna|is|yagi";
    result &= !ReporterFilter::Import("FreeDV Reporter filter 1\nname=x\ndistance|contains|1\n", imported);

    // One with no conditions is a filter (it isn't saved as one, though).
    unreadable.Clear();
    result &= ReporterFilter::Import("FreeDV Reporter filter 1\nname=x\n  \n", imported, &unreadable);
    result &= imported.conditions.empty() && unreadable.IsEmpty();
    return result;
}

bool startsWithUsefulSets()
{
    auto metric = ReporterFilter::StarterSets(true);
    auto imperial = ReporterFilter::StarterSets(false);
    bool result = metric.size() == 3 && imperial.size() == 3;
    result &= metric[2].name == "Within 1000 km" && metric[2].conditions[0].value == "1000";
    result &= imperial[2].name == "Within 600 miles" &&
              ReporterFilter::ToDisplayValue(Field::DISTANCE, imperial[2].conditions[0].value, false, true) == "600";
    for (auto& set : metric)
    {
        for (auto& condition : set.conditions) result &= ReporterFilter::IsUsable(condition);
    }
    return result;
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

    executeTestCase("comparesNumbersInFixedUnits", comparesNumbersInFixedUnits);
    executeTestCase("comparesTextIgnoringCase", comparesTextIgnoringCase);
    executeTestCase("comparesTimesInMinutesAgo", comparesTimesInMinutesAgo);
    executeTestCase("everyConditionMustMatch", everyConditionMustMatch);
    executeTestCase("offersWhatSuitsEachColumn", offersWhatSuitsEachColumn);
    executeTestCase("convertsUnitsBothWays", convertsUnitsBothWays);
    executeTestCase("readsFiltersFromEarlierVersions", readsFiltersFromEarlierVersions);
    executeTestCase("savesAndReadsBack", savesAndReadsBack);
    executeTestCase("exportsAndImportsNamedSets", exportsAndImportsNamedSets);
    executeTestCase("startsWithUsefulSets", startsWithUsefulSets);

    return testResult();
}
