#include <cmath>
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

    // The editor has a shorter list, all of which fit.
    result &= ReporterFilter::EditorOpsFor(Field::DISTANCE) ==
              std::vector<Op>({Op::LESS_THAN, Op::MORE_THAN, Op::EQUAL});
    result &= ReporterFilter::EditorOpsFor(Field::STATUS) == std::vector<Op>({Op::IS, Op::IS_NOT});
    result &= ReporterFilter::EditorOpsFor(Field::IDLE) == std::vector<Op>({Op::LESS_THAN, Op::MORE_THAN});
    for (int field = 0; field < ReporterFilter::NUM_FIELDS; field++)
    {
        for (auto op : ReporterFilter::EditorOpsFor((Field)field))
        {
            result &= ReporterFilter::Fits((Field)field, op);
            result &= ReporterFilter::EditorOpLabel(op)[0] != 0;
        }
    }

    // Only a message can usefully be empty.
    result &= ReporterFilter::MayBeEmpty(Field::MESSAGE, Op::IS_NOT);
    result &= !ReporterFilter::MayBeEmpty(Field::MESSAGE, Op::CONTAINS);
    result &= !ReporterFilter::MayBeEmpty(Field::CALLSIGN, Op::IS);

    // Idle time is set from Last TX's heading, and each column from its own.
    result &= ReporterFilter::ColumnOf(Field::IDLE) == Field::LAST_TX;
    for (int field = 0; field < ReporterFilter::NUM_COLUMNS; field++)
    {
        result &= ReporterFilter::ColumnOf((Field)field) == (Field)field;
    }

    // Nothing can have what doesn't suit it.
    result &= !ReporterFilter::Fits(Field::CALLSIGN, Op::AT_LEAST);
    result &= !ReporterFilter::Fits(Field::IDLE, Op::WITHIN_MINUTES);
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

bool comparesIdleTime()
{
    auto idle = station();
    idle.number[(int)Field::IDLE] = 45.5;
    bool result = true;
    result &= matches({Field::IDLE, Op::LESS_THAN, "30"}, false, idle);
    result &= matches({Field::IDLE, Op::LESS_THAN, "60"}, true, idle);
    result &= matches({Field::IDLE, Op::MORE_THAN, "30"}, true, idle);
    result &= !ReporterFilter::IsUsable({Field::IDLE, Op::LESS_THAN, "-1"});
    wxString value;
    result &= !ReporterFilter::FromDisplayValue(Field::IDLE, "-1", true, true, value);
    result &= ReporterFilter::FromDisplayValue(Field::IDLE, "30", true, true, value) && value == "30";
    return result;
}

bool exportsAndImportsNamedSets()
{
    ReporterFilter::NamedSet set {"UK NET", "Evening net", {{Field::DISTANCE, Op::LESS_THAN, "1609.34"},
                                             {Field::MESSAGE, Op::STARTS_WITH, "net | 1"}}};
    ReporterFilter::NamedSet imported;
    bool result = ReporterFilter::Import(ReporterFilter::Export(set), imported);
    result &= imported.name == set.name && imported.conditions == set.conditions;
    result &= imported.description == "Evening net" && !imported.example;

    // An example says it's one.
    auto example = set;
    example.example = true;
    result &= ReporterFilter::Import(ReporterFilter::Export(example), imported) && imported.example;

    // The prototype's files aren't read.
    result &= !ReporterFilter::Import("FreeDV Reporter filter 1\nname=x\nstatus|is|TX\n", imported);

    // Windows line endings are fine; other files aren't filters.
    wxString exported = ReporterFilter::Export(set);
    exported.Replace("\n", "\r\n");
    result &= ReporterFilter::Import(exported, imported) && imported.conditions == set.conditions;
    result &= !ReporterFilter::Import("hello\nname=x\n", imported);
    result &= !ReporterFilter::Import("FreeDV Reporter Saved Filter 1\nstatus|is|TX\n", imported);

    // A condition that can't be read (from a later version, say) isn't
    // dropped: the filter isn't taken, and the condition is named.
    wxString unreadable;
    result &= !ReporterFilter::Import("FreeDV Reporter Saved Filter 1\nname=x\nstatus|is|TX\nantenna|is|yagi\n",
                                      imported, &unreadable);
    result &= unreadable == "antenna|is|yagi";
    result &= !ReporterFilter::Import("FreeDV Reporter Saved Filter 1\nname=x\ndistance|contains|1\n", imported);

    // One with no conditions is a filter (it isn't saved as one, though).
    unreadable.Clear();
    result &= ReporterFilter::Import("FreeDV Reporter Saved Filter 1\nname=x\n  \n", imported, &unreadable);
    result &= imported.conditions.empty() && unreadable.IsEmpty();
    return result;
}

bool hasUsableExamples()
{
    auto metric = ReporterFilter::Examples(true);
    auto imperial = ReporterFilter::Examples(false);
    bool result = metric.size() == 3 && imperial.size() == 3;
    result &= metric[1].name == "Near" && metric[1].conditions[0].value == "1000";
    result &= imperial[1].name == "Near" &&
              ReporterFilter::ToDisplayValue(Field::DISTANCE, imperial[1].conditions[0].value, false, true) == "600";
    for (auto& filter : metric)
    {
        result &= filter.example && !filter.description.IsEmpty();
        for (auto& condition : filter.conditions) result &= ReporterFilter::IsUsable(condition);
    }
    return result;
}

bool canMatch(ReporterFilter::Conditions const& conditions, bool expected)
{
    if (ReporterFilter::CanMatch(conditions) == expected) return true;
    std::cout << "[";
    for (auto& condition : conditions) std::cout << ReporterFilter::Serialize(condition).ToStdString() << " ";
    std::cout << (expected ? "can't match" : "can match") << "] ";
    return false;
}

bool findsConditionsThatCantBothMatch()
{
    bool result = true;

    // Numbers.
    result &= canMatch({{Field::DISTANCE, Op::LESS_THAN, "1000"}, {Field::DISTANCE, Op::MORE_THAN, "2000"}}, false);
    result &= canMatch({{Field::DISTANCE, Op::LESS_THAN, "2000"}, {Field::DISTANCE, Op::MORE_THAN, "1000"}}, true);
    result &= canMatch({{Field::DISTANCE, Op::LESS_THAN, "1000"}, {Field::DISTANCE, Op::AT_LEAST, "1000"}}, false);
    result &= canMatch({{Field::DISTANCE, Op::AT_MOST, "1000"}, {Field::DISTANCE, Op::AT_LEAST, "1000"}}, true);
    result &= canMatch({{Field::SNR, Op::EQUAL, "5"}, {Field::SNR, Op::NOT_EQUAL, "5"}}, false);
    result &= canMatch({{Field::SNR, Op::EQUAL, "5"}, {Field::SNR, Op::EQUAL, "6"}}, false);
    result &= canMatch({{Field::SNR, Op::NOT_EQUAL, "5"}, {Field::SNR, Op::NOT_EQUAL, "6"}}, true);
    result &= canMatch({{Field::IDLE, Op::LESS_THAN, "10"}, {Field::IDLE, Op::MORE_THAN, "30"}}, false);

    // Different columns never conflict.
    result &= canMatch({{Field::DISTANCE, Op::LESS_THAN, "1000"}, {Field::SNR, Op::MORE_THAN, "2000"}}, true);

    // Times: within the last 10 minutes, but more than 30 ago.
    result &= canMatch({{Field::LAST_TX, Op::WITHIN_MINUTES, "10"}, {Field::LAST_TX, Op::MORE_THAN_MINUTES_AGO, "30"}},
                       false);
    result &= canMatch({{Field::LAST_TX, Op::WITHIN_MINUTES, "30"}, {Field::LAST_TX, Op::MORE_THAN_MINUTES_AGO, "10"}},
                       true);
    result &= canMatch({{Field::LAST_TX, Op::WITHIN_MINUTES, "10"}, {Field::LAST_TX, Op::MORE_THAN_MINUTES_AGO, "10"}},
                       false);

    // Text, ignoring case.
    result &= canMatch({{Field::TX_MODE, Op::IS, "RADEV1"}, {Field::TX_MODE, Op::IS, "700D"}}, false);
    result &= canMatch({{Field::TX_MODE, Op::IS, "RADEV1"}, {Field::TX_MODE, Op::IS, "radev1"}}, true);
    result &= canMatch({{Field::TX_MODE, Op::IS, "RADEV1"}, {Field::TX_MODE, Op::IS_NOT, "radev1"}}, false);
    result &= canMatch({{Field::CALLSIGN, Op::IS, "G4MKT"}, {Field::CALLSIGN, Op::STARTS_WITH, "M0"}}, false);
    result &= canMatch({{Field::CALLSIGN, Op::IS, "G4MKT"}, {Field::CALLSIGN, Op::CONTAINS, "4mk"}}, true);
    result &= canMatch({{Field::CALLSIGN, Op::STARTS_WITH, "G"}, {Field::CALLSIGN, Op::STARTS_WITH, "M"}}, false);
    result &= canMatch({{Field::CALLSIGN, Op::STARTS_WITH, "G"}, {Field::CALLSIGN, Op::STARTS_WITH, "g4"}}, true);
    result &= canMatch({{Field::CALLSIGN, Op::STARTS_WITH, "G4"}, {Field::CALLSIGN, Op::DOES_NOT_START_WITH, "G"}}, false);
    result &= canMatch({{Field::CALLSIGN, Op::STARTS_WITH, "G"}, {Field::CALLSIGN, Op::DOES_NOT_START_WITH, "G4"}}, true);
    result &= canMatch({{Field::CALLSIGN, Op::STARTS_WITH, "G4M"}, {Field::CALLSIGN, Op::DOES_NOT_CONTAIN, "4"}}, false);
    result &= canMatch({{Field::CALLSIGN, Op::CONTAINS, "/P"}, {Field::CALLSIGN, Op::DOES_NOT_CONTAIN, "/"}}, false);
    result &= canMatch({{Field::CALLSIGN, Op::CONTAINS, "/"}, {Field::CALLSIGN, Op::DOES_NOT_CONTAIN, "/P"}}, true);
    result &= canMatch({{Field::MESSAGE, Op::STARTS_WITH_NUMBER, ""},
                        {Field::MESSAGE, Op::DOES_NOT_START_WITH_NUMBER, ""}}, false);
    result &= canMatch({{Field::MESSAGE, Op::STARTS_WITH_NUMBER, ""}, {Field::MESSAGE, Op::STARTS_WITH, "net"}}, false);
    result &= canMatch({{Field::MESSAGE, Op::STARTS_WITH_NUMBER, ""}, {Field::MESSAGE, Op::STARTS_WITH, " 3"}}, true);
    result &= canMatch({{Field::MESSAGE, Op::STARTS_WITH_NUMBER, ""}, {Field::MESSAGE, Op::STARTS_WITH, "  "}}, true);
    result &= canMatch({{Field::MESSAGE, Op::IS, ""}, {Field::MESSAGE, Op::IS_NOT, ""}}, false);
    result &= canMatch({{Field::MESSAGE, Op::IS, ""}, {Field::MESSAGE, Op::STARTS_WITH_NUMBER, ""}}, false);

    // A list that's empty now isn't a conflict: that callsign may come on.
    result &= canMatch({{Field::CALLSIGN, Op::IS, "VK5DGR"}, {Field::DISTANCE, Op::LESS_THAN, "1"}}, true);

    // What can't be used is ignored, as when matching.
    result &= canMatch({{Field::DISTANCE, Op::LESS_THAN, "far"}, {Field::DISTANCE, Op::MORE_THAN, "2000"}}, true);
    return result;
}

bool findsConflictsBetweenFilters()
{
    // (Not called near and far: Windows' headers define those as macros.)
    ReporterFilter::Conditions nearby {{Field::DISTANCE, Op::LESS_THAN, "1000"}, {Field::TX_MODE, Op::IS, "RADEV1"}};
    ReporterFilter::Conditions distant {{Field::DISTANCE, Op::MORE_THAN, "2000"}};
    ReporterFilter::Conditions impossible {{Field::SNR, Op::LESS_THAN, "0"}, {Field::SNR, Op::MORE_THAN, "10"}};
    ReporterFilter::Conditions callsign {{Field::CALLSIGN, Op::IS, "VK5DGR"}};

    bool result = true;
    result &= ReporterFilter::Conflict(nearby, distant);
    result &= ReporterFilter::Conflict(distant, nearby);
    result &= !ReporterFilter::Conflict(nearby, callsign);
    result &= !ReporterFilter::Conflict(nearby, {});
    result &= !ReporterFilter::Conflict({}, distant);

    // One that can't match on its own isn't made worse by the other.
    result &= !ReporterFilter::Conflict(nearby, impossible);
    return result;
}

bool showsExampleDescriptionsInUnitsUsed()
{
    bool result = true;
    auto metric = ReporterFilter::Examples(true);
    auto nearby = metric[1];
    result &= nearby.name == "Near";

    // Added in km, shown in miles, and back.
    result &= ReporterFilter::UpdateExampleDescription(nearby, false) && nearby.description == "Within 600 miles";
    result &= ReporterFilter::UpdateExampleDescription(nearby, true) && nearby.description == "Within 1000km";
    result &= !ReporterFilter::UpdateExampleDescription(nearby, true);

    // Changed by the user, or not an example: left alone.
    auto changed = metric[1];
    changed.description = "Close by";
    result &= !ReporterFilter::UpdateExampleDescription(changed, false) && changed.description == "Close by";
    auto own = metric[1];
    own.example = false;
    result &= !ReporterFilter::UpdateExampleDescription(own, false) && own.description == "Within 1000km";

    // Ones with no units don't change.
    auto noRx = metric[0];
    result &= !ReporterFilter::UpdateExampleDescription(noRx, false);
    return result;
}

bool matchesAnyOfSeveralValues()
{
    bool result = true;

    // Any of them, or none of them for a "not".
    result &= matches({Field::CALLSIGN, Op::STARTS_WITH, "M 2 G"}, true);
    result &= matches({Field::CALLSIGN, Op::STARTS_WITH, "M 2"}, false);
    result &= matches({Field::CALLSIGN, Op::IS, "K1ABC g4mkt"}, true);
    result &= matches({Field::CALLSIGN, Op::DOES_NOT_START_WITH, "M 2 G"}, false);
    result &= matches({Field::CALLSIGN, Op::DOES_NOT_START_WITH, "M 2"}, true);
    result &= matches({Field::CALLSIGN, Op::IS_NOT, "K1ABC G4MKT"}, false);
    result &= matches({Field::TX_MODE, Op::IS, "700D RADEV1"}, true);
    result &= matches({Field::GRID_SQUARE, Op::STARTS_WITH, "JO IO"}, true);

    // A '/' is part of a callsign.
    auto portable = station();
    portable.text[(int)Field::CALLSIGN] = "M0/G4MKT";
    result &= matches({Field::CALLSIGN, Op::CONTAINS, "/P /M"}, false, portable);
    result &= matches({Field::CALLSIGN, Op::STARTS_WITH, "M0/ 2"}, true, portable);

    // Not where values can have spaces in them.
    result &= matches({Field::STATUS, Op::IS, "RX Only"}, true);
    result &= matches({Field::MESSAGE, Op::CONTAINS, "next in"}, true);

    // However they're typed, they're kept one space apart.
    wxString value;
    result &= ReporterFilter::FromDisplayValue(Field::CALLSIGN, " G,M  2 ,", true, true, value) && value == "G M 2";
    result &= ReporterFilter::FromDisplayValue(Field::STATUS, "RX Only", true, true, value) && value == "RX Only";
    return result;
}

bool findsConflictsWithSeveralValues()
{
    bool result = true;
    result &= canMatch({{Field::CALLSIGN, Op::STARTS_WITH, "G M 2"}, {Field::CALLSIGN, Op::STARTS_WITH, "M0"}}, true);
    result &= canMatch({{Field::CALLSIGN, Op::STARTS_WITH, "G M"}, {Field::CALLSIGN, Op::STARTS_WITH, "2"}}, false);
    result &= canMatch({{Field::CALLSIGN, Op::STARTS_WITH, "G M"}, {Field::CALLSIGN, Op::DOES_NOT_START_WITH, "G M"}},
                       false);
    result &= canMatch({{Field::CALLSIGN, Op::STARTS_WITH, "G M"}, {Field::CALLSIGN, Op::DOES_NOT_START_WITH, "G"}},
                       true);
    result &= canMatch({{Field::TX_MODE, Op::IS, "700D RADEV1"}, {Field::TX_MODE, Op::IS_NOT, "RADEV1"}}, true);
    result &= canMatch({{Field::TX_MODE, Op::IS, "700D RADEV1"}, {Field::TX_MODE, Op::IS_NOT, "RADEV1 700D"}}, false);
    return result;
}

bool combinesFilters()
{
    using Conditions = ReporterFilter::Conditions;
    bool result = true;
    auto combined = [](Conditions const& first, Conditions const& second, Conditions const& expected) {
        return ReporterFilter::Combine(first, second) == expected;
    };
    Condition isRx {Field::STATUS, Op::IS, "RX"};
    Condition nearby {Field::DISTANCE, Op::LESS_THAN, "1000"};
    Condition nearer {Field::DISTANCE, Op::LESS_THAN, "500"};
    Condition distant {Field::DISTANCE, Op::MORE_THAN, "200"};

    // Nothing with something, the same thing twice, and things that differ.
    result &= combined({}, {isRx}, {isRx});
    result &= combined({isRx}, {}, {isRx});
    result &= combined({isRx}, {isRx}, {isRx});
    result &= combined({isRx}, {nearby, distant}, {isRx, nearby, distant});

    // The tighter of two limits, whichever comes first.
    result &= combined({nearby}, {nearer}, {nearer});
    result &= combined({nearer}, {nearby}, {nearer});
    result &= combined({{Field::SNR, Op::AT_LEAST, "3"}}, {{Field::SNR, Op::AT_LEAST, "-2"}},
                       {{Field::SNR, Op::AT_LEAST, "3"}});
    result &= combined({{Field::LAST_TX, Op::WITHIN_MINUTES, "30"}}, {{Field::LAST_TX, Op::WITHIN_MINUTES, "5"}},
                       {{Field::LAST_TX, Op::WITHIN_MINUTES, "5"}});
    result &= combined({{Field::IDLE, Op::MORE_THAN, "30"}}, {{Field::IDLE, Op::MORE_THAN, "60"}},
                       {{Field::IDLE, Op::MORE_THAN, "60"}});

    // None of several values; but any of them twice over can't be put as one.
    result &= combined({{Field::CALLSIGN, Op::IS_NOT, "G4MKT"}}, {{Field::CALLSIGN, Op::IS_NOT, "K1ABC g4mkt"}},
                       {{Field::CALLSIGN, Op::IS_NOT, "G4MKT K1ABC"}});
    Condition g {Field::CALLSIGN, Op::STARTS_WITH, "G M"};
    Condition g4 {Field::CALLSIGN, Op::STARTS_WITH, "G4"};
    result &= combined({g}, {g4}, {g, g4});

    // A message's value is all one, spaces included.
    Condition notNet {Field::MESSAGE, Op::DOES_NOT_CONTAIN, "net"};
    Condition notQrt {Field::MESSAGE, Op::DOES_NOT_CONTAIN, "qrt"};
    result &= combined({notNet}, {notQrt}, {notNet, notQrt});
    return result;
}

// Headings as compass points, as the Hdg column can show them.
bool matchesCompassPoints()
{
    bool result = true;

    // 45 degrees is NE; it's NE from 34 to 56 (whole degrees, as shown).
    result &= matches({Field::HEADING, Op::IS, "NE"}, true);
    result &= matches({Field::HEADING, Op::IS, "N E"}, false);
    result &= matches({Field::HEADING, Op::IS, "NNE NE ENE"}, true);
    result &= matches({Field::HEADING, Op::IS_NOT, "NE"}, false);
    result &= matches({Field::HEADING, Op::IS_NOT, "N S"}, true);
    auto at = [](double degrees) {
        auto row = station();
        row.number[(int)Field::HEADING] = degrees;
        return row;
    };
    result &= matches({Field::HEADING, Op::IS, "NE"}, false, at(33.9));
    result &= matches({Field::HEADING, Op::IS, "NE"}, true, at(34));
    result &= matches({Field::HEADING, Op::IS, "NE"}, true, at(56.9));
    result &= matches({Field::HEADING, Op::IS, "N"}, true, at(355));
    result &= matches({Field::HEADING, Op::IS, "N"}, true, at(5));

    // Points with a part of the compass in their names, or none of them.
    result &= matches({Field::HEADING, Op::CONTAINS, "E"}, true);
    result &= matches({Field::HEADING, Op::CONTAINS, "S W"}, false);
    result &= matches({Field::HEADING, Op::DOES_NOT_CONTAIN, "W"}, true);
    result &= matches({Field::HEADING, Op::DOES_NOT_CONTAIN, "N"}, false);
    result &= matches({Field::HEADING, Op::CONTAINS, "NE"}, true, at(22.5));     // NNE
    result &= matches({Field::HEADING, Op::CONTAINS, "NE"}, false, at(90));      // E
    result &= matches({Field::HEADING, Op::CONTAINS, "E"}, true, at(168));       // SSE
    result &= matches({Field::HEADING, Op::CONTAINS, "E"}, false, at(170));      // S
    result &= canMatch({{Field::HEADING, Op::CONTAINS, "E"}, {Field::HEADING, Op::CONTAINS, "W"}}, false);
    result &= canMatch({{Field::HEADING, Op::CONTAINS, "E"}, {Field::HEADING, Op::CONTAINS, "S"}}, true);
    result &= canMatch({{Field::HEADING, Op::CONTAINS, "E"}, {Field::HEADING, Op::IS, "SW"}}, false);
    result &= !ReporterFilter::IsUsable({Field::HEADING, Op::CONTAINS, "X"});

    // Without a heading, it's none of them.
    result &= matches({Field::HEADING, Op::IS, "N"}, false, at(NAN));
    result &= matches({Field::HEADING, Op::IS_NOT, "N"}, true, at(NAN));

    // Only compass points will do; any case is read, and saved as untranslated capitals.
    result &= ReporterFilter::IsUsable({Field::HEADING, Op::IS, "ne ssw"});
    result &= !ReporterFilter::IsUsable({Field::HEADING, Op::IS, "45"});
    result &= !ReporterFilter::IsUsable({Field::HEADING, Op::IS, "NE up"});
    wxString value;
    result &= ReporterFilter::FromDisplayValue(Field::HEADING, " ne,  ssw ", true, false, value, Op::IS) &&
              value == "NE SSW";
    result &= !ReporterFilter::FromDisplayValue(Field::HEADING, "45", true, false, value, Op::IS);
    result &= ReporterFilter::ToDisplayValue(Field::HEADING, "NE SSW", true, false, Op::IS) == "NE SSW";
    result &= ReporterFilter::AllowsSeveralValues(Field::HEADING, Op::IS);
    result &= !ReporterFilter::AllowsSeveralValues(Field::HEADING, Op::LESS_THAN);

    // Degrees are as they were.
    result &= ReporterFilter::FromDisplayValue(Field::HEADING, "45", true, false, value) && value == "45";

    // Saved and read back.
    Condition parsed;
    result &= ReporterFilter::Parse("heading|is|NE SSW", parsed) &&
              parsed == Condition({Field::HEADING, Op::IS, "NE SSW"});

    // What can't match: compass points that leave none, or none within the degrees.
    result &= canMatch({{Field::HEADING, Op::IS, "N NE"}, {Field::HEADING, Op::IS, "NE E"}}, true);
    result &= canMatch({{Field::HEADING, Op::IS, "N"}, {Field::HEADING, Op::IS, "S"}}, false);
    result &= canMatch({{Field::HEADING, Op::IS, "N"}, {Field::HEADING, Op::IS_NOT, "N"}}, false);
    result &= canMatch({{Field::HEADING, Op::IS, "NE"}, {Field::HEADING, Op::LESS_THAN, "40"}}, true);
    result &= canMatch({{Field::HEADING, Op::IS, "NE"}, {Field::HEADING, Op::MORE_THAN, "90"}}, false);
    result &= canMatch({{Field::HEADING, Op::IS, "N"}, {Field::HEADING, Op::MORE_THAN, "350"}}, true);
    result &= ReporterFilter::Conflict({{Field::HEADING, Op::IS, "S"}}, {{Field::HEADING, Op::LESS_THAN, "90"}});

    // None of these, and none of those.
    result &= ReporterFilter::Combine({{Field::HEADING, Op::IS_NOT, "N"}}, {{Field::HEADING, Op::IS_NOT, "S n"}}) ==
              ReporterFilter::Conditions({{Field::HEADING, Op::IS_NOT, "N S"}});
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
    executeTestCase("comparesIdleTime", comparesIdleTime);
    executeTestCase("exportsAndImportsNamedSets", exportsAndImportsNamedSets);
    executeTestCase("hasUsableExamples", hasUsableExamples);
    executeTestCase("matchesAnyOfSeveralValues", matchesAnyOfSeveralValues);
    executeTestCase("findsConflictsWithSeveralValues", findsConflictsWithSeveralValues);
    executeTestCase("showsExampleDescriptionsInUnitsUsed", showsExampleDescriptionsInUnitsUsed);
    executeTestCase("findsConditionsThatCantBothMatch", findsConditionsThatCantBothMatch);
    executeTestCase("findsConflictsBetweenFilters", findsConflictsBetweenFilters);
    executeTestCase("combinesFilters", combinesFilters);
    executeTestCase("matchesCompassPoints", matchesCompassPoints);

    return testResult();
}
