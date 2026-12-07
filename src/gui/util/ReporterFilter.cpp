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
};

struct OpInfo
{
    ReporterFilter::Op op;
    const char* key;
    const char* label;
};

// The numeric labels are the ones the column heading menu has always had.
const OpInfo OPS[] = {
    {ReporterFilter::Op::AT_LEAST, "at_least", wxTRANSLATE(">= (Greater or equal to)")},
    {ReporterFilter::Op::MORE_THAN, "more_than", wxTRANSLATE(">  (Greater than)")},
    {ReporterFilter::Op::EQUAL, "equal", wxTRANSLATE("=  (Equal to)")},
    {ReporterFilter::Op::NOT_EQUAL, "not_equal", wxTRANSLATE("!= (Not equal to)")},
    {ReporterFilter::Op::LESS_THAN, "less_than", wxTRANSLATE("<  (Less than)")},
    {ReporterFilter::Op::AT_MOST, "at_most", wxTRANSLATE("<= (Less or equal to)")},
    {ReporterFilter::Op::IS, "is", wxTRANSLATE("Is")},
    {ReporterFilter::Op::IS_NOT, "is_not", wxTRANSLATE("Is not")},
    {ReporterFilter::Op::CONTAINS, "contains", wxTRANSLATE("Contains")},
    {ReporterFilter::Op::DOES_NOT_CONTAIN, "does_not_contain", wxTRANSLATE("Does not contain")},
    {ReporterFilter::Op::STARTS_WITH, "starts_with", wxTRANSLATE("Starts with")},
    {ReporterFilter::Op::DOES_NOT_START_WITH, "does_not_start_with", wxTRANSLATE("Does not start with")},
    {ReporterFilter::Op::STARTS_WITH_NUMBER, "starts_with_number", wxTRANSLATE("Starts with a number")},
    {ReporterFilter::Op::DOES_NOT_START_WITH_NUMBER, "does_not_start_with_number",
     wxTRANSLATE("Does not start with a number")},
    {ReporterFilter::Op::WITHIN_MINUTES, "within_minutes", wxTRANSLATE("Within the last (minutes)")},
    {ReporterFilter::Op::MORE_THAN_MINUTES_AGO, "more_than_minutes_ago", wxTRANSLATE("More than (minutes) ago")},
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

// Whether an op can be used on a field at all: offered for it, or a
// comparison left by an earlier version (which compared text in
// alphabetical order).
bool opFitsField(ReporterFilter::Op op, ReporterFilter::Field field)
{
    switch (ReporterFilter::KindOf(field))
    {
        case ReporterFilter::Kind::NUMBER:
            return isNumericOp(op);
        case ReporterFilter::Kind::TIME:
            return isTimeOp(op);
        case ReporterFilter::Kind::TEXT:
        default:
            return !isTimeOp(op);
    }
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

// Escaping for SerializeList(): conditions are separated by ';'.
wxString escapeItem(const wxString& text)
{
    wxString escaped = text;
    escaped.Replace("\\", "\\\\");
    escaped.Replace(";", "\\;");
    escaped.Replace("\n", "\\n");
    return escaped;
}

const char* EXPORT_HEADER = "FreeDV Reporter filter 1";

} // namespace

ReporterFilter::Kind ReporterFilter::KindOf(Field field)
{
    int index = static_cast<int>(field);
    return (index >= 0 && index < NUM_FIELDS) ? FIELDS[index].kind : Kind::TEXT;
}

std::vector<ReporterFilter::Op> ReporterFilter::OpsFor(Field field)
{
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

bool ReporterFilter::IsUsable(const Condition& condition)
{
    if (!opFitsField(condition.op, condition.field)) return false;
    if (!NeedsValue(condition.op)) return true;

    Kind kind = KindOf(condition.field);
    if (kind == Kind::NUMBER || kind == Kind::TIME)
    {
        double number = 0;
        if (!parseFixed(condition.value, number)) return false;
        return kind != Kind::TIME || number >= 0;
    }
    return true;
}

bool ReporterFilter::Matches(const Condition& condition, const Row& row, const wxDateTime& now)
{
    if (!IsUsable(condition)) return true;

    int index = static_cast<int>(condition.field);
    Kind kind = KindOf(condition.field);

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
    wxString lowerValue = condition.value.Lower();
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

        // Left by earlier versions: alphabetical order, ignoring case.
        case Op::AT_LEAST: return text.CmpNoCase(condition.value) >= 0;
        case Op::MORE_THAN: return text.CmpNoCase(condition.value) > 0;
        case Op::EQUAL: return text.CmpNoCase(condition.value) == 0;
        case Op::NOT_EQUAL: return text.CmpNoCase(condition.value) != 0;
        case Op::LESS_THAN: return text.CmpNoCase(condition.value) < 0;
        case Op::AT_MOST: return text.CmpNoCase(condition.value) <= 0;
        default: return true;
    }
}

bool ReporterFilter::MatchesAll(const Conditions& conditions, const Row& row, const wxDateTime& now)
{
    for (auto& condition : conditions)
    {
        if (!Matches(condition, row, now)) return false;
    }
    return true;
}

wxString ReporterFilter::ToDisplayValue(Field field, const wxString& value, bool metricDistances, bool frequencyInKhz)
{
    if (KindOf(field) != Kind::NUMBER) return value;

    double number = 0;
    if (!parseFixed(value, number)) return value;

    number *= displayScale(field, metricDistances, frequencyInKhz);
    int decimals = field == Field::FREQUENCY ? 6 : 3;
    return wxNumberFormatter::ToString(number, decimals, wxNumberFormatter::Style_NoTrailingZeroes);
}

bool ReporterFilter::FromDisplayValue(Field field, const wxString& shown, bool metricDistances, bool frequencyInKhz,
                                      wxString& value)
{
    Kind kind = KindOf(field);
    if (kind == Kind::TEXT)
    {
        value = shown;
        return true;
    }

    double number = 0;
    if (!parseShown(shown, number)) return false;
    if (kind == Kind::TIME && number < 0) return false;

    value = formatFixed(number / displayScale(field, metricDistances, frequencyInKhz));
    return true;
}

wxString ReporterFilter::UnitLabel(Field field, bool metricDistances, bool frequencyInKhz)
{
    switch (field)
    {
        case Field::DISTANCE: return metricDistances ? _("km") : _("miles");
        case Field::FREQUENCY: return frequencyInKhz ? _("kHz") : _("MHz");
        case Field::HEADING: return _("degrees");
        case Field::SNR: return _("dB");
        case Field::LAST_TX:
        case Field::LAST_UPDATE: return _("minutes");
        default: return wxEmptyString;
    }
}

bool ReporterFilter::FromLegacy(int column, int legacyOp, const wxString& shownValue, bool metricDistances,
                                bool frequencyInKhz, Condition& condition)
{
    static const Op LEGACY_OPS[] = {Op::AT_LEAST, Op::MORE_THAN, Op::EQUAL, Op::NOT_EQUAL, Op::LESS_THAN, Op::AT_MOST};
    if (column < 0 || column >= NUM_FIELDS || legacyOp < 0 || legacyOp >= 6) return false;

    condition.field = static_cast<Field>(column);
    condition.op = LEGACY_OPS[legacyOp];
    Kind kind = KindOf(condition.field);

    if (kind == Kind::TIME)
    {
        // Earlier versions compared the time as text, which nobody could
        // have used on purpose; drop it.
        return false;
    }
    if (kind == Kind::TEXT)
    {
        // "Equal to" and "not equal to" are what "is" and "is not" mean;
        // keep the others as the alphabetical comparisons they were.
        if (condition.op == Op::EQUAL) condition.op = Op::IS;
        else if (condition.op == Op::NOT_EQUAL) condition.op = Op::IS_NOT;
        condition.value = shownValue;
        return true;
    }

    // A value that wasn't a number was ignored then, so drop it now.
    return FromDisplayValue(condition.field, shownValue, metricDistances, frequencyInKhz, condition.value);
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

wxString ReporterFilter::SerializeList(const Conditions& conditions)
{
    wxString text;
    for (auto& condition : conditions)
    {
        if (!text.IsEmpty()) text += ";";
        text += escapeItem(Serialize(condition));
    }
    return text;
}

ReporterFilter::Conditions ReporterFilter::ParseList(const wxString& text)
{
    Conditions conditions;
    wxString item;
    bool escaped = false;
    auto finish = [&]() {
        Condition condition;
        if (!item.IsEmpty() && Parse(item, condition)) conditions.push_back(condition);
        item.Clear();
    };

    for (auto ch : text)
    {
        if (escaped)
        {
            item += (ch == 'n') ? wxUniChar('\n') : wxUniChar(ch);
            escaped = false;
        }
        else if (ch == '\\')
        {
            escaped = true;
        }
        else if (ch == ';')
        {
            finish();
        }
        else
        {
            item += ch;
        }
    }
    finish();
    return conditions;
}

wxString ReporterFilter::Export(const NamedSet& set)
{
    wxString name = set.name;
    name.Replace("\n", " ");
    name.Replace("\r", " ");

    wxString text = wxString(EXPORT_HEADER) + "\n" + "name=" + name + "\n";
    for (auto& condition : set.conditions)
    {
        wxString line = Serialize(condition);
        line.Replace("\n", " ");
        line.Replace("\r", " ");
        text += line + "\n";
    }
    return text;
}

bool ReporterFilter::Import(const wxString& text, NamedSet& set, wxString* unreadable)
{
    wxStringTokenizer lines(text, "\r\n", wxTOKEN_STRTOK);
    if (!lines.HasMoreTokens() || lines.GetNextToken().Strip(wxString::both) != EXPORT_HEADER) return false;

    NamedSet imported;
    while (lines.HasMoreTokens())
    {
        wxString line = lines.GetNextToken();
        if (line.StartsWith("name="))
        {
            imported.name = line.Mid(5).Strip(wxString::both);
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

std::vector<ReporterFilter::NamedSet> ReporterFilter::StarterSets(bool metricDistances)
{
    std::vector<NamedSet> sets;
    sets.push_back({_("Hide RX only"), {{Field::STATUS, Op::IS_NOT, "RX Only"}}});
    sets.push_back({_("Active in the last 30 minutes"), {{Field::LAST_TX, Op::WITHIN_MINUTES, "30"}}});
    if (metricDistances)
    {
        sets.push_back({_("Within 1000 km"), {{Field::DISTANCE, Op::AT_MOST, "1000"}}});
    }
    else
    {
        // 600 miles, in km.
        sets.push_back({_("Within 600 miles"), {{Field::DISTANCE, Op::AT_MOST, formatFixed(600 / MILES_PER_KM)}}});
    }
    return sets;
}
