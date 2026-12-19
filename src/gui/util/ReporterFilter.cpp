//=========================================================================
// Name:            ReporterFilter.cpp
// Purpose:         The conditions that the FreeDV Reporter window filters
//                  its list of stations by, and named sets of them.
//
// Authors:         Mooneer Salem
// License:
//
//  All rights reserved.
//
//  This program is free software; you can redistribute it and/or modify
//  it under the terms of the GNU General Public License version 2.1,
//  as published by the Free Software Foundation.  This program is
//  distributed in the hope that it will be useful, but WITHOUT ANY
//  WARRANTY; without even the implied warranty of MERCHANTABILITY or
//  FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License
//  for more details.
//
//  You should have received a copy of the GNU General Public License
//  along with this program; if not, see <http://www.gnu.org/licenses/>.
//
//=========================================================================

#include "ReporterFilter.h"
#include "GridSquare.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>

#include <wx/intl.h>
#include <wx/numformatter.h>
#include <wx/tokenzr.h>

namespace
{

constexpr double MILES_PER_KM = 0.621371;

struct FieldInfo
{
    const char* key;   // in saved filters; never changes
    const char* label; // as the column's heading
    ReporterFilter::Kind kind;
};

// In Field order.
const FieldInfo FIELDS[ReporterFilter::NUM_FIELDS] = {
    {"callsign", wxTRANSLATE("Callsign"), ReporterFilter::Kind::TEXT},
    {"grid_square", wxTRANSLATE("Locator"), ReporterFilter::Kind::TEXT},
    {"distance", wxTRANSLATE("Distance"), ReporterFilter::Kind::NUMBER},
    {"heading", wxTRANSLATE("Heading"), ReporterFilter::Kind::NUMBER},
    {"version", wxTRANSLATE("Version"), ReporterFilter::Kind::TEXT},
    {"frequency", wxTRANSLATE("Frequency"), ReporterFilter::Kind::NUMBER},
    {"tx_mode", wxTRANSLATE("Mode"), ReporterFilter::Kind::TEXT},
    {"status", wxTRANSLATE("Status"), ReporterFilter::Kind::TEXT},
    {"message", wxTRANSLATE("Message"), ReporterFilter::Kind::TEXT},
    {"last_tx", wxTRANSLATE("Last TX"), ReporterFilter::Kind::TIME},
    {"last_rx_callsign", wxTRANSLATE("RX Call"), ReporterFilter::Kind::TEXT},
    {"snr", wxTRANSLATE("SNR"), ReporterFilter::Kind::NUMBER},
    {"last_update", wxTRANSLATE("Last Update"), ReporterFilter::Kind::TIME},
    {"idle", wxTRANSLATE("Idle"), ReporterFilter::Kind::NUMBER},
};

struct OpInfo
{
    ReporterFilter::Op op;
    const char* key;
    const char* label;
    const char* editorLabel;
};

// The numeric labels are the ones the column heading menu has always had.
const OpInfo OPS[] = {
    {ReporterFilter::Op::AT_LEAST, "at_least", wxTRANSLATE(">= (Greater or equal to)"),
     wxTRANSLATE("at least")},
    {ReporterFilter::Op::MORE_THAN, "more_than", wxTRANSLATE(">  (Greater than)"),
     wxTRANSLATE("more than")},
    {ReporterFilter::Op::EQUAL, "equal", wxTRANSLATE("=  (Equal to)"),
     wxTRANSLATE("equal to")},
    {ReporterFilter::Op::NOT_EQUAL, "not_equal", wxTRANSLATE("!= (Not equal to)"),
     wxTRANSLATE("not equal to")},
    {ReporterFilter::Op::LESS_THAN, "less_than", wxTRANSLATE("<  (Less than)"),
     wxTRANSLATE("less than")},
    {ReporterFilter::Op::AT_MOST, "at_most", wxTRANSLATE("<= (Less or equal to)"),
     wxTRANSLATE("at most")},
    {ReporterFilter::Op::IS, "is", wxTRANSLATE("Is"),
     wxTRANSLATE("is")},
    {ReporterFilter::Op::IS_NOT, "is_not", wxTRANSLATE("Is not"),
     wxTRANSLATE("is not")},
    {ReporterFilter::Op::CONTAINS, "contains", wxTRANSLATE("Contains"),
     wxTRANSLATE("contains")},
    {ReporterFilter::Op::DOES_NOT_CONTAIN, "does_not_contain", wxTRANSLATE("Does not contain"),
     wxTRANSLATE("does not contain")},
    {ReporterFilter::Op::STARTS_WITH, "starts_with", wxTRANSLATE("Starts with"),
     wxTRANSLATE("starts with")},
    {ReporterFilter::Op::DOES_NOT_START_WITH, "does_not_start_with", wxTRANSLATE("Does not start with"),
     wxTRANSLATE("does not start with")},
    {ReporterFilter::Op::STARTS_WITH_NUMBER, "starts_with_number", wxTRANSLATE("Starts with a number"),
     wxTRANSLATE("starts with a number")},
    {ReporterFilter::Op::DOES_NOT_START_WITH_NUMBER, "does_not_start_with_number",
     wxTRANSLATE("Does not start with a number"),
     wxTRANSLATE("does not start with a number")},
    {ReporterFilter::Op::WITHIN_MINUTES, "within_minutes", wxTRANSLATE("Within the last (minutes)"),
     wxTRANSLATE("within the last")},
    {ReporterFilter::Op::MORE_THAN_MINUTES_AGO, "more_than_minutes_ago", wxTRANSLATE("More than (minutes) ago"),
     wxTRANSLATE("longer ago than")},
};

const OpInfo* opInfo(ReporterFilter::Op op)
{
    for (auto& info : OPS)
    {
        if (info.op == op) return &info;
    }
    return nullptr;
}

bool fieldFromKey(const wxString& key, ReporterFilter::Field& field)
{
    for (int index = 0; index < ReporterFilter::NUM_FIELDS; index++)
    {
        if (key == FIELDS[index].key)
        {
            field = static_cast<ReporterFilter::Field>(index);
            return true;
        }
    }
    return false;
}

bool opFromKey(const wxString& key, ReporterFilter::Op& op)
{
    for (auto& info : OPS)
    {
        if (key == info.key)
        {
            op = info.op;
            return true;
        }
    }
    return false;
}

bool isNumericOp(ReporterFilter::Op op)
{
    return op == ReporterFilter::Op::AT_LEAST || op == ReporterFilter::Op::MORE_THAN ||
           op == ReporterFilter::Op::EQUAL || op == ReporterFilter::Op::NOT_EQUAL ||
           op == ReporterFilter::Op::LESS_THAN || op == ReporterFilter::Op::AT_MOST;
}

bool isTimeOp(ReporterFilter::Op op)
{
    return op == ReporterFilter::Op::WITHIN_MINUTES || op == ReporterFilter::Op::MORE_THAN_MINUTES_AGO;
}

// Whether an op can be used on a field at all.
bool opFitsField(ReporterFilter::Op op, ReporterFilter::Field field)
{
    if (ReporterFilter::IsCompass(field, op)) return true;
    if (field == ReporterFilter::Field::IDLE)
    {
        return op == ReporterFilter::Op::LESS_THAN || op == ReporterFilter::Op::MORE_THAN;
    }
    switch (ReporterFilter::KindOf(field))
    {
        case ReporterFilter::Kind::NUMBER:
            return isNumericOp(op);
        case ReporterFilter::Kind::TIME:
            return isTimeOp(op);
        case ReporterFilter::Kind::TEXT:
        default:
            return !isNumericOp(op) && !isTimeOp(op);
    }
}

// Whether a field's value is a number of minutes, so can't be negative.
bool isMinutes(ReporterFilter::Field field)
{
    return field == ReporterFilter::Field::IDLE || ReporterFilter::KindOf(field) == ReporterFilter::Kind::TIME;
}

// Values in fixed units are saved with a '.' whatever the locale.
bool parseFixed(const wxString& text, double& number)
{
    return text.Strip(wxString::both).ToCDouble(&number) && std::isfinite(number);
}

wxString formatFixed(double number)
{
    // Enough digits that converting back and forth doesn't drift, with a
    // '.' whatever the locale.
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::fixed << std::setprecision(6) << number;
    wxString text = wxString::FromUTF8(stream.str().c_str());
    if (text.Contains("."))
    {
        while (text.EndsWith("0")) text.RemoveLast();
        if (text.EndsWith(".")) text.RemoveLast();
    }
    return text;
}

bool parseShown(const wxString& text, double& number)
{
    wxString trimmed = text;
    trimmed.Trim(true).Trim(false);
    if (trimmed.IsEmpty()) return false;
    if (wxNumberFormatter::FromString(trimmed, &number) && std::isfinite(number)) return true;

    // Also accept a '.' where the locale uses something else.
    return parseFixed(trimmed, number);
}

// Units per fixed unit: km -> what's shown, Hz -> what's shown.
double displayScale(ReporterFilter::Field field, bool metricDistances, bool frequencyInKhz)
{
    if (field == ReporterFilter::Field::DISTANCE)
    {
        return metricDistances ? 1.0 : MILES_PER_KM;
    }
    if (field == ReporterFilter::Field::FREQUENCY)
    {
        return frequencyInKhz ? 1e-3 : 1e-6;
    }
    return 1.0;
}

bool startsWithNumber(const wxString& text)
{
    wxString trimmed = text;
    trimmed.Trim(false);
    return !trimmed.IsEmpty() && wxIsdigit(trimmed[0]);
}

const char* const EXPORT_HEADER = "FreeDV Reporter Saved Filter 1";

// A compass point's number (see GridSquare), from its name, translated or
// not, in any case; -1 if it isn't one.
int compassPointIndex(const wxString& name)
{
    for (int index = 0; index < GridSquare::NUM_COMPASS_POINTS; index++)
    {
        const char* key = GridSquare::CompassPointKey(index);
        if (name.CmpNoCase(key) == 0 || name.CmpNoCase(wxGetTranslation(key)) == 0) return index;
    }
    return -1;
}

// The compass points a station's heading could be shown as, given compass
// conditions and those in degrees: one bit each.
using CompassMask = unsigned int;
constexpr CompassMask ALL_COMPASS_POINTS = (1u << GridSquare::NUM_COMPASS_POINTS) - 1;

// The compass points a compass condition is about: those it names for "is"
// and "is not", or those whose names contain one it names for "contains" and
// "does not contain" (compared untranslated, so that e.g. "contains E" is
// every point with east in it, in any language).
CompassMask compassPointsOf(const ReporterFilter::Condition& condition)
{
    bool contains = condition.op == ReporterFilter::Op::CONTAINS ||
                    condition.op == ReporterFilter::Op::DOES_NOT_CONTAIN;
    CompassMask points = 0;
    for (auto& value : ReporterFilter::ValuesOf(condition))
    {
        int index = compassPointIndex(value);
        if (index < 0) continue;
        if (!contains)
        {
            points |= 1u << index;
            continue;
        }
        wxString part = GridSquare::CompassPointKey(index);
        for (int point = 0; point < GridSquare::NUM_COMPASS_POINTS; point++)
        {
            if (wxString(GridSquare::CompassPointKey(point)).Contains(part)) points |= 1u << point;
        }
    }
    return points;
}

} // namespace

ReporterFilter::Kind ReporterFilter::KindOf(Field field)
{
    int index = static_cast<int>(field);
    return (index >= 0 && index < NUM_FIELDS) ? FIELDS[index].kind : Kind::TEXT;
}

std::vector<ReporterFilter::Op> ReporterFilter::OpsFor(Field field)
{
    if (field == Field::IDLE) return {Op::LESS_THAN, Op::MORE_THAN};
    if (field == Field::HEADING)
    {
        // In degrees, then in compass points.
        return {Op::AT_LEAST, Op::MORE_THAN, Op::EQUAL, Op::NOT_EQUAL, Op::LESS_THAN, Op::AT_MOST,
                Op::IS, Op::IS_NOT, Op::CONTAINS, Op::DOES_NOT_CONTAIN};
    }
    switch (KindOf(field))
    {
        case Kind::NUMBER:
            return {Op::AT_LEAST, Op::MORE_THAN, Op::EQUAL, Op::NOT_EQUAL, Op::LESS_THAN, Op::AT_MOST};
        case Kind::TIME:
            return {Op::WITHIN_MINUTES, Op::MORE_THAN_MINUTES_AGO};
        case Kind::TEXT:
        default:
            return {Op::IS, Op::IS_NOT, Op::CONTAINS, Op::DOES_NOT_CONTAIN, Op::STARTS_WITH,
                    Op::DOES_NOT_START_WITH, Op::STARTS_WITH_NUMBER, Op::DOES_NOT_START_WITH_NUMBER};
    }
}

std::vector<ReporterFilter::Op> ReporterFilter::EditorOpsFor(Field field)
{
    if (field == Field::HEADING)
    {
        return {Op::LESS_THAN, Op::MORE_THAN, Op::EQUAL, Op::IS, Op::IS_NOT, Op::CONTAINS, Op::DOES_NOT_CONTAIN};
    }
    if (field != Field::IDLE && KindOf(field) == Kind::NUMBER) return {Op::LESS_THAN, Op::MORE_THAN, Op::EQUAL};
    if (field == Field::STATUS || field == Field::TX_MODE || field == Field::VERSION) return {Op::IS, Op::IS_NOT};
    return OpsFor(field);
}

bool ReporterFilter::MayBeEmpty(Field field, Op op)
{
    return field == Field::MESSAGE && (op == Op::IS || op == Op::IS_NOT);
}

bool ReporterFilter::Fits(Field field, Op op)
{
    return opFitsField(op, field);
}

bool ReporterFilter::NeedsValue(Op op)
{
    return op != Op::STARTS_WITH_NUMBER && op != Op::DOES_NOT_START_WITH_NUMBER;
}

bool ReporterFilter::IsCallsign(Field field)
{
    return field == Field::CALLSIGN || field == Field::LAST_RX_CALLSIGN;
}

const char* ReporterFilter::FieldLabel(Field field)
{
    int index = static_cast<int>(field);
    return (index >= 0 && index < NUM_FIELDS) ? FIELDS[index].label : "";
}

const char* ReporterFilter::OpLabel(Op op)
{
    auto info = opInfo(op);
    return info != nullptr ? info->label : "";
}

const char* ReporterFilter::EditorOpLabel(Op op)
{
    auto info = opInfo(op);
    return info != nullptr ? info->editorLabel : "";
}

bool ReporterFilter::IsUsable(const Condition& condition)
{
    if (!opFitsField(condition.op, condition.field)) return false;
    if (!NeedsValue(condition.op)) return true;

    if (IsCompass(condition.field, condition.op))
    {
        // Every value a compass point.
        auto values = ValuesOf(condition);
        return std::all_of(values.begin(), values.end(),
                           [](wxString const& value) { return compassPointIndex(value) >= 0; });
    }

    Kind kind = KindOf(condition.field);
    if (kind == Kind::NUMBER || kind == Kind::TIME)
    {
        double number = 0;
        if (!parseFixed(condition.value, number)) return false;
        return !isMinutes(condition.field) || number >= 0;
    }
    return true;
}

bool ReporterFilter::Matches(const Condition& condition, const Row& row, const wxDateTime& now)
{
    if (!IsUsable(condition)) return true;

    int index = static_cast<int>(condition.field);
    Kind kind = KindOf(condition.field);

    if (IsCompass(condition.field, condition.op))
    {
        // As the column shows it. (Without a heading, it's none of them.)
        double degrees = row.number[index];
        bool among = std::isfinite(degrees) &&
                     (compassPointsOf(condition) & (1u << GridSquare::CardinalDirectionIndex((int)degrees))) != 0;
        return IsNegative(condition.op) ? !among : among;
    }

    if (kind == Kind::TIME)
    {
        double minutes = 0;
        parseFixed(condition.value, minutes);
        const wxDateTime& when = row.time[index];

        // Never (e.g. never transmitted) is more than any number of minutes ago.
        bool within = when.IsValid() && (now - when).GetSeconds().ToDouble() <= minutes * 60.0;
        return condition.op == Op::WITHIN_MINUTES ? within : !within;
    }

    if (kind == Kind::NUMBER)
    {
        double wanted = 0;
        parseFixed(condition.value, wanted);
        double actual = row.number[index];
        switch (condition.op)
        {
            case Op::AT_LEAST: return actual >= wanted;
            case Op::MORE_THAN: return actual > wanted;
            case Op::EQUAL: return actual == wanted;
            case Op::NOT_EQUAL: return actual != wanted;
            case Op::LESS_THAN: return actual < wanted;
            case Op::AT_MOST: return actual <= wanted;
            default: return true;
        }
    }

    const wxString& text = row.text[index];
    wxString lowerText = text.Lower();
    auto matchesValue = [&](const wxString& value) {
        wxString lowerValue = value.Lower();
        switch (condition.op)
        {
            case Op::IS: return lowerText == lowerValue;
            case Op::IS_NOT: return lowerText != lowerValue;
            case Op::CONTAINS: return lowerText.Contains(lowerValue);
            case Op::DOES_NOT_CONTAIN: return !lowerText.Contains(lowerValue);
            case Op::STARTS_WITH: return lowerText.StartsWith(lowerValue);
            case Op::DOES_NOT_START_WITH: return !lowerText.StartsWith(lowerValue);
            case Op::STARTS_WITH_NUMBER: return startsWithNumber(text);
            case Op::DOES_NOT_START_WITH_NUMBER: return !startsWithNumber(text);
            default: return true;
        }
    };

    // Any of several values, or none of them for a "not".
    auto values = ValuesOf(condition);
    if (IsNegative(condition.op))
    {
        return std::all_of(values.begin(), values.end(), matchesValue);
    }
    return std::any_of(values.begin(), values.end(), matchesValue);
}

bool ReporterFilter::AllowsSeveralValues(Field field)
{
    return field == Field::CALLSIGN || field == Field::GRID_SQUARE || field == Field::LAST_RX_CALLSIGN ||
           field == Field::TX_MODE;
}

bool ReporterFilter::AllowsSeveralValues(Field field, Op op)
{
    return AllowsSeveralValues(field) || IsCompass(field, op);
}

bool ReporterFilter::IsCompass(Field field, Op op)
{
    return field == Field::HEADING &&
           (op == Op::IS || op == Op::IS_NOT || op == Op::CONTAINS || op == Op::DOES_NOT_CONTAIN);
}

std::vector<wxString> ReporterFilter::ValuesOf(const Condition& condition)
{
    if (!AllowsSeveralValues(condition.field, condition.op) || !NeedsValue(condition.op)) return {condition.value};

    std::vector<wxString> values;
    wxStringTokenizer tokens(condition.value, " ,\t", wxTOKEN_STRTOK);
    while (tokens.HasMoreTokens())
    {
        values.push_back(tokens.GetNextToken());
    }
    if (values.empty()) values.push_back(wxEmptyString);
    return values;
}

bool ReporterFilter::IsNegative(Op op)
{
    return op == Op::IS_NOT || op == Op::DOES_NOT_CONTAIN || op == Op::DOES_NOT_START_WITH;
}

bool ReporterFilter::MatchesAll(const Conditions& conditions, const Row& row, const wxDateTime& now)
{
    for (auto& condition : conditions)
    {
        if (!Matches(condition, row, now)) return false;
    }
    return true;
}

namespace
{

// The numbers a station's value could be, given some conditions: anything
// from low to high, each perhaps not itself, but none of the excluded ones.
// A time is how many minutes ago it was, with never as infinitely long ago.
struct Range
{
    double low = -INFINITY;
    bool lowIncluded = true;
    double high = INFINITY;
    bool highIncluded = true;
    std::vector<double> excluded;

    void raiseLow(double number, bool included)
    {
        if (number > low) { low = number; lowIncluded = included; }
        else if (number == low) lowIncluded &= included;
    }

    void lowerHigh(double number, bool included)
    {
        if (number < high) { high = number; highIncluded = included; }
        else if (number == high) highIncluded &= included;
    }

    bool isEmpty() const
    {
        if (low > high) return true;
        if (low < high) return false;
        if (!lowIncluded || !highIncluded) return true;
        return std::find(excluded.begin(), excluded.end(), low) != excluded.end();
    }
};

bool numbersCanMatch(const ReporterFilter::Conditions& conditions)
{
    Range range;
    for (auto& condition : conditions)
    {
        double number = 0;
        parseFixed(condition.value, number);
        switch (condition.op)
        {
            case ReporterFilter::Op::AT_LEAST: range.raiseLow(number, true); break;
            case ReporterFilter::Op::MORE_THAN: range.raiseLow(number, false); break;
            case ReporterFilter::Op::AT_MOST: range.lowerHigh(number, true); break;
            case ReporterFilter::Op::LESS_THAN: range.lowerHigh(number, false); break;
            case ReporterFilter::Op::EQUAL:
                range.raiseLow(number, true);
                range.lowerHigh(number, true);
                break;
            case ReporterFilter::Op::NOT_EQUAL: range.excluded.push_back(number); break;

            // Within the last N minutes, or more than N minutes ago (which
            // never is).
            case ReporterFilter::Op::WITHIN_MINUTES: range.lowerHigh(number, true); break;
            case ReporterFilter::Op::MORE_THAN_MINUTES_AGO: range.raiseLow(number, false); break;
            default: break;
        }
    }
    return !range.isEmpty();
}

bool textCanMatch(ReporterFilter::Field field, const ReporterFilter::Conditions& conditions)
{
    // Exactly what it is, if a condition says so: then it's just whether that
    // meets the rest.
    wxString exactly;
    bool isExact = false;
    for (auto& condition : conditions)
    {
        if (condition.op != ReporterFilter::Op::IS) continue;
        wxString value = condition.value.Lower();
        if (isExact && value != exactly) return false;
        exactly = value;
        isExact = true;
    }
    if (isExact)
    {
        ReporterFilter::Row row;
        row.text[static_cast<int>(field)] = exactly;
        for (auto& condition : conditions)
        {
            if (!ReporterFilter::Matches(condition, row, wxDateTime::Now())) return false;
        }
        return true;
    }

    // Otherwise, how it must start: every "starts with" must fit the longest.
    wxString start;
    for (auto& condition : conditions)
    {
        if (condition.op != ReporterFilter::Op::STARTS_WITH) continue;
        wxString value = condition.value.Lower();
        if (value.Length() > start.Length()) std::swap(value, start);
        if (!start.StartsWith(value)) return false;
    }

    // What it must contain, including how it starts.
    std::vector<wxString> contains {start};
    bool mustStartWithNumber = false;
    bool mustNotStartWithNumber = false;
    for (auto& condition : conditions)
    {
        if (condition.op == ReporterFilter::Op::CONTAINS) contains.push_back(condition.value.Lower());
        mustStartWithNumber |= condition.op == ReporterFilter::Op::STARTS_WITH_NUMBER;
        mustNotStartWithNumber |= condition.op == ReporterFilter::Op::DOES_NOT_START_WITH_NUMBER;
    }
    if (mustStartWithNumber && mustNotStartWithNumber) return false;

    // (Leading spaces don't count when it comes to numbers, so a start that's
    // only spaces could be followed by either.)
    if (!wxString(start).Trim(false).IsEmpty())
    {
        if (mustStartWithNumber && !startsWithNumber(start)) return false;
        if (mustNotStartWithNumber && startsWithNumber(start)) return false;
    }

    for (auto& condition : conditions)
    {
        wxString value = condition.value.Lower();
        if (condition.op == ReporterFilter::Op::DOES_NOT_START_WITH && start.StartsWith(value)) return false;
        if (condition.op == ReporterFilter::Op::DOES_NOT_CONTAIN)
        {
            for (auto& text : contains)
            {
                if (text.Contains(value)) return false;
            }
        }
    }

    // Anything else (such as "is not") leaves plenty that it could be.
    return true;
}

// A heading, which may have conditions both in degrees and in compass
// points: whether any heading meets those in degrees and is shown as a
// compass point the others allow. (Tried every tenth of a degree, as a
// heading is shown by its whole degrees.)
bool headingCanMatch(const ReporterFilter::Conditions& conditions)
{
    CompassMask allowed = ALL_COMPASS_POINTS;
    ReporterFilter::Conditions inDegrees;
    for (auto& condition : conditions)
    {
        if (!ReporterFilter::IsCompass(condition.field, condition.op))
        {
            inDegrees.push_back(condition);
            continue;
        }
        CompassMask points = compassPointsOf(condition);
        allowed &= ReporterFilter::IsNegative(condition.op) ? ~points : points;
    }
    if (allowed == 0) return false;
    if (allowed == ALL_COMPASS_POINTS) return numbersCanMatch(inDegrees);

    ReporterFilter::Row row;
    int index = static_cast<int>(ReporterFilter::Field::HEADING);
    for (int tenths = 0; tenths < 3600; tenths++)
    {
        double degrees = tenths / 10.0;
        if ((allowed & (1u << GridSquare::CardinalDirectionIndex((int)degrees))) == 0) continue;
        row.number[index] = degrees;
        if (ReporterFilter::MatchesAll(inDegrees, row, wxDateTime::Now())) return true;
    }
    return false;
}

// The most combinations of several values the conflict check tries: far
// more than anyone would type, and quick to try.
constexpr size_t MAX_COMBINATIONS_TRIED = 1000;

// The same, where conditions may have several values: a "not" with several
// is one for each, all of which must be met; any other is a choice of one,
// so each choice is tried.
bool textWithValuesCanMatch(ReporterFilter::Field field, const ReporterFilter::Conditions& conditions)
{
    ReporterFilter::Conditions fixed;
    std::vector<ReporterFilter::Conditions> choices;
    size_t combinations = 1;
    for (auto& condition : conditions)
    {
        auto values = ReporterFilter::ValuesOf(condition);
        if (values.size() == 1 || ReporterFilter::IsNegative(condition.op))
        {
            for (auto& value : values) fixed.push_back({condition.field, condition.op, value});
            continue;
        }
        ReporterFilter::Conditions choice;
        choice.reserve(values.size());
        for (auto& value : values) choice.push_back({condition.field, condition.op, value});
        choices.push_back(choice);
        combinations *= choice.size();

        // (Too many to try: say it could match, rather than wrongly that it
        // can't.)
        if (combinations > MAX_COMBINATIONS_TRIED) return true;
    }

    std::vector<size_t> chosen(choices.size(), 0);
    while (true)
    {
        ReporterFilter::Conditions tried = fixed;
        for (size_t index = 0; index < choices.size(); index++) tried.push_back(choices[index][chosen[index]]);
        if (textCanMatch(field, tried)) return true;

        // The next combination.
        size_t index = 0;
        while (index < choices.size() && ++chosen[index] == choices[index].size())
        {
            chosen[index++] = 0;
        }
        if (index == choices.size()) return false;
    }
}

} // namespace

bool ReporterFilter::CanMatch(const Conditions& conditions)
{
    for (int index = 0; index < NUM_FIELDS; index++)
    {
        auto field = static_cast<Field>(index);
        Conditions forField;
        for (auto& condition : conditions)
        {
            if (condition.field == field && IsUsable(condition)) forField.push_back(condition);
        }
        if (forField.empty()) continue;

        bool canMatch = field == Field::HEADING ? headingCanMatch(forField) :
                        KindOf(field) == Kind::TEXT ? textWithValuesCanMatch(field, forField) :
                                                       numbersCanMatch(forField);
        if (!canMatch) return false;
    }
    return true;
}

bool ReporterFilter::Conflict(const Conditions& first, const Conditions& second)
{
    if (first.empty() || second.empty()) return false;
    if (!CanMatch(first) || !CanMatch(second)) return false;

    Conditions both = first;
    both.insert(both.end(), second.begin(), second.end());
    return !CanMatch(both);
}

ReporterFilter::Conditions ReporterFilter::Combine(const Conditions& first, const Conditions& second)
{
    Conditions combined = first;
    for (auto& added : second)
    {
        auto merged = [&added](Condition& existing) {
            if (existing == added) return true;
            if (existing.field != added.field || existing.op != added.op) return false;

            if (IsNegative(added.op) && AllowsSeveralValues(added.field, added.op))
            {
                // None of these, and none of those.
                auto values = ValuesOf(existing);
                for (auto& value : ValuesOf(added))
                {
                    bool already = std::any_of(values.begin(), values.end(), [&value](wxString const& other) {
                        return other.CmpNoCase(value) == 0;
                    });
                    if (!already) existing.value += " " + value;
                }
                return true;
            }

            bool upperLimit = added.op == Op::LESS_THAN || added.op == Op::AT_MOST || added.op == Op::WITHIN_MINUTES;
            bool lowerLimit = added.op == Op::MORE_THAN || added.op == Op::AT_LEAST ||
                              added.op == Op::MORE_THAN_MINUTES_AGO;
            double existingLimit = 0;
            double addedLimit = 0;
            if ((!upperLimit && !lowerLimit) || !IsUsable(existing) || !IsUsable(added) ||
                !parseFixed(existing.value, existingLimit) || !parseFixed(added.value, addedLimit))
            {
                return false;
            }
            if (upperLimit ? addedLimit < existingLimit : addedLimit > existingLimit) existing.value = added.value;
            return true;
        };
        if (std::none_of(combined.begin(), combined.end(), merged)) combined.push_back(added);
    }
    return combined;
}

wxString ReporterFilter::ToDisplayValue(Field field, const wxString& value, bool metricDistances, bool frequencyInKhz,
                                        Op op)
{
    if (IsCompass(field, op))
    {
        wxString shown;
        for (auto& one : ValuesOf({field, op, value}))
        {
            int index = compassPointIndex(one);
            if (!shown.IsEmpty()) shown += " ";
            shown += index >= 0 ? wxGetTranslation(GridSquare::CompassPointKey(index)) : one;
        }
        return shown;
    }
    if (KindOf(field) != Kind::NUMBER) return value;

    double number = 0;
    if (!parseFixed(value, number)) return value;

    number *= displayScale(field, metricDistances, frequencyInKhz);
    int decimals = field == Field::FREQUENCY ? 6 : 3;
    return wxNumberFormatter::ToString(number, decimals, wxNumberFormatter::Style_NoTrailingZeroes);
}

bool ReporterFilter::FromDisplayValue(Field field, const wxString& shown, bool metricDistances, bool frequencyInKhz,
                                      wxString& value, Op op)
{
    if (IsCompass(field, op))
    {
        // Saved untranslated, one space apart.
        value.Clear();
        for (auto& one : ValuesOf({field, op, shown}))
        {
            int index = compassPointIndex(one);
            if (index < 0) return false;
            if (!value.IsEmpty()) value += " ";
            value += GridSquare::CompassPointKey(index);
        }
        return !value.IsEmpty();
    }

    Kind kind = KindOf(field);
    if (kind == Kind::TEXT)
    {
        value = shown;

        // Several values are kept one space apart, however they were typed.
        if (AllowsSeveralValues(field))
        {
            Condition condition {field, Op::IS, shown};
            value.Clear();
            for (auto& one : ValuesOf(condition))
            {
                if (!value.IsEmpty()) value += " ";
                value += one;
            }
        }
        return true;
    }

    double number = 0;
    if (!parseShown(shown, number)) return false;
    if (isMinutes(field) && number < 0) return false;

    value = formatFixed(number / displayScale(field, metricDistances, frequencyInKhz));
    return true;
}

wxString ReporterFilter::UnitLabel(Field field, bool metricDistances, bool frequencyInKhz, Op op)
{
    if (IsCompass(field, op)) return _("compass points");
    switch (field)
    {
        case Field::DISTANCE: return metricDistances ? _("km") : _("miles");
        case Field::FREQUENCY: return frequencyInKhz ? _("kHz") : _("MHz");
        case Field::HEADING: return _("degrees");
        case Field::SNR: return _("dB");
        case Field::LAST_TX:
        case Field::LAST_UPDATE:
        case Field::IDLE: return _("minutes");
        default: return wxEmptyString;
    }
}

std::vector<wxString> ReporterFilter::CompassPoints()
{
    std::vector<wxString> points;
    points.reserve(GridSquare::NUM_COMPASS_POINTS);
    for (int index = 0; index < GridSquare::NUM_COMPASS_POINTS; index++)
    {
        points.push_back(wxGetTranslation(GridSquare::CompassPointKey(index)));
    }
    return points;
}

wxString ReporterFilter::Serialize(const Condition& condition)
{
    auto info = opInfo(condition.op);
    return wxString(FIELDS[static_cast<int>(condition.field)].key) + "|" + (info ? info->key : "") + "|" +
           condition.value;
}

bool ReporterFilter::Parse(const wxString& text, Condition& condition)
{
    // The value is everything after the second '|', '|'s included.
    int first = text.Find('|');
    if (first == wxNOT_FOUND) return false;
    wxString rest = text.Mid(first + 1);
    int second = rest.Find('|');
    if (second == wxNOT_FOUND) return false;

    Condition parsed;
    if (!fieldFromKey(text.Left(first), parsed.field)) return false;
    if (!opFromKey(rest.Left(second), parsed.op)) return false;
    parsed.value = rest.Mid(second + 1);
    if (!opFitsField(parsed.op, parsed.field)) return false;

    condition = parsed;
    return true;
}

wxString ReporterFilter::Export(const NamedSet& set)
{
    auto oneLine = [](wxString text) {
        text.Replace("\n", " ");
        text.Replace("\r", " ");
        return text;
    };

    wxString text = wxString(EXPORT_HEADER) + "\n" + "name=" + oneLine(set.name) + "\n";
    text += "description=" + oneLine(set.description) + "\n";
    if (set.example) text += "example=1\n";
    for (auto& condition : set.conditions)
    {
        text += oneLine(Serialize(condition)) + "\n";
    }
    return text;
}

static bool isHeader(wxString line)
{
    // (Some editors put a byte order mark in front.)
    if (line.StartsWith(wxString(wxUniChar(0xFEFF)))) line = line.Mid(1);
    return line.Strip(wxString::both) == EXPORT_HEADER;
}

bool ReporterFilter::Import(const wxString& text, NamedSet& set, wxString* unreadable)
{
    wxStringTokenizer lines(text, "\r\n", wxTOKEN_STRTOK);
    if (!lines.HasMoreTokens() || !isHeader(lines.GetNextToken())) return false;

    NamedSet imported;
    while (lines.HasMoreTokens())
    {
        wxString line = lines.GetNextToken();
        if (line.StartsWith("name="))
        {
            imported.name = line.Mid(5).Strip(wxString::both);
            continue;
        }
        if (line.StartsWith("description="))
        {
            imported.description = line.Mid(12).Strip(wxString::both);
            continue;
        }
        if (line.StartsWith("example="))
        {
            imported.example = line.Mid(8).Strip(wxString::both) == "1";
            continue;
        }
        if (line.Strip(wxString::both).IsEmpty()) continue;

        Condition condition;
        if (!Parse(line, condition))
        {
            if (unreadable != nullptr) *unreadable = line.Strip(wxString::both);
            return false;
        }
        imported.conditions.push_back(condition);
    }

    if (imported.name.IsEmpty()) return false;
    set = imported;
    return true;
}

// The Near example's description in each unit.
static const char* const NEAR_IN_KM = wxTRANSLATE("Within 1000km");
static const char* const NEAR_IN_MILES = wxTRANSLATE("Within 600 miles");

std::vector<ReporterFilter::NamedSet> ReporterFilter::Examples(bool metricDistances)
{
    // (The names are also the files' names, so aren't translated.)
    NamedSet nearby {"Near", wxGetTranslation(NEAR_IN_KM), {{Field::DISTANCE, Op::LESS_THAN, "1000"}}, true};
    if (!metricDistances)
    {
        nearby.description = wxGetTranslation(NEAR_IN_MILES);
        nearby.conditions[0].value = formatFixed(600 / MILES_PER_KM);
    }
    return {
        {"NoRX", _("Hide RX-only stations"), {{Field::STATUS, Op::IS_NOT, "RX Only"}}, true},
        nearby,
        {"TX30", _("Transmitted in the last 30 minutes"), {{Field::LAST_TX, Op::WITHIN_MINUTES, "30"}}, true},
    };
}

bool ReporterFilter::UpdateExampleDescription(NamedSet& set, bool metricDistances)
{
    if (!set.example) return false;

    // What FreeDV may have written, in either unit: in English, or in the
    // language it's in now.
    for (bool metric : {true, false})
    {
        for (auto& example : Examples(metric))
        {
            if (example.name != set.name) continue;
            bool written = set.description == example.description;
            if (example.name == "Near")
            {
                written |= set.description == (metric ? NEAR_IN_KM : NEAR_IN_MILES);
            }
            if (!written) continue;

            for (auto& wanted : Examples(metricDistances))
            {
                if (wanted.name != set.name || wanted.description == set.description) continue;
                set.description = wanted.description;
                return true;
            }
            return false;
        }
    }
    return false;
}
