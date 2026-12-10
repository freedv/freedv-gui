//=========================================================================
// Name:            ReporterFilter.h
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

#ifndef REPORTER_FILTER_H
#define REPORTER_FILTER_H

#include <array>
#include <vector>

#include <wx/datetime.h>
#include <wx/string.h>

// Each condition compares one of a station's details (a column of the
// FreeDV Reporter window) with a value, and a station is listed only when it
// meets every condition. This has nothing to do with the window itself, so
// it can be tested on its own.
//
// Values are kept in fixed units -- distances in km, frequencies in Hz,
// times in minutes -- whatever units the window shows, so that a filter
// behaves the same for everyone it's passed to. ToDisplayValue() and
// FromDisplayValue() convert to and from what the window shows.
class ReporterFilter
{
public:
    // In the same order as the window's columns.
    enum class Field
    {
        CALLSIGN = 0,
        GRID_SQUARE,
        DISTANCE,
        HEADING,
        VERSION,
        FREQUENCY,
        TX_MODE,
        STATUS,
        MESSAGE,
        LAST_TX,
        LAST_RX_CALLSIGN,
        SNR,
        LAST_UPDATE,
    };
    static constexpr int NUM_FIELDS = 13;

    enum class Kind { TEXT, NUMBER, TIME };

    enum class Op
    {
        // Numbers (and, from filters made by earlier versions, text in
        // alphabetical order).
        AT_LEAST,
        MORE_THAN,
        EQUAL,
        NOT_EQUAL,
        LESS_THAN,
        AT_MOST,

        // Text, ignoring case.
        IS,
        IS_NOT,
        CONTAINS,
        DOES_NOT_CONTAIN,
        STARTS_WITH,
        DOES_NOT_START_WITH,
        STARTS_WITH_NUMBER,
        DOES_NOT_START_WITH_NUMBER,

        // Times.
        WITHIN_MINUTES,
        MORE_THAN_MINUTES_AGO,
    };

    struct Condition
    {
        Field field;
        Op op;
        wxString value; // in fixed units; see above

        bool operator==(const Condition& other) const
        {
            return field == other.field && op == other.op && value == other.value;
        }
        bool operator!=(const Condition& other) const { return !(*this == other); }
    };
    using Conditions = std::vector<Condition>;

    struct NamedSet
    {
        wxString name;
        Conditions conditions;
    };

    // A station's details, as a condition sees them: each column's text as
    // shown, its number (distance in km, frequency in Hz, heading in
    // degrees, SNR in dB) and its time (last TX, last update), whichever
    // apply.
    struct Row
    {
        std::array<wxString, NUM_FIELDS> text;
        std::array<double, NUM_FIELDS> number {};
        std::array<wxDateTime, NUM_FIELDS> time;
    };

    // What can be done with a field: the operators that make sense for it,
    // in the order they're offered. Ops a filter from an earlier version may
    // still have aren't included.
    static Kind KindOf(Field field);
    static std::vector<Op> OpsFor(Field field);
    static bool NeedsValue(Op op);

    // Whether a field holds callsigns (shown and typed in upper case;
    // matching ignores case either way).
    static bool IsCallsign(Field field);

    // Whether a field can have an op at all: one OpsFor() offers, or one
    // left by an earlier version (which compared text alphabetically).
    static bool Fits(Field field, Op op);

    // Labels, untranslated (pass through wxGetTranslation()).
    static const char* FieldLabel(Field field);
    static const char* OpLabel(Op op);

    // Whether a station meets one condition, or all of them, at the given
    // time. A condition whose value can't be understood (e.g. "abc" for a
    // distance) is ignored, as filters were by earlier versions.
    static bool Matches(const Condition& condition, const Row& row, const wxDateTime& now);
    static bool MatchesAll(const Conditions& conditions, const Row& row, const wxDateTime& now);
    static bool IsUsable(const Condition& condition);

    // What the window shows for a value in fixed units, and back: the
    // distance in km or miles, the frequency in kHz or MHz. Anything else is
    // unchanged. FromDisplayValue() returns false if a number was needed and
    // the text isn't one.
    static wxString ToDisplayValue(Field field, const wxString& value, bool metricDistances, bool frequencyInKhz);
    static bool FromDisplayValue(Field field, const wxString& shown, bool metricDistances, bool frequencyInKhz,
                                 wxString& value);
    static wxString UnitLabel(Field field, bool metricDistances, bool frequencyInKhz);

    // A filter made by an earlier version, which had at most one comparison
    // per column (0 to 5 being AT_LEAST to AT_MOST), with values in the
    // units the window showed then.
    static bool FromLegacy(int column, int legacyOp, const wxString& shownValue, bool metricDistances,
                           bool frequencyInKhz, Condition& condition);

    // Saving: one condition as "field|op|value", and a list of them as one
    // string. Parsing skips what it doesn't understand.
    static wxString Serialize(const Condition& condition);
    static bool Parse(const wxString& text, Condition& condition);
    static wxString SerializeList(const Conditions& conditions);
    static Conditions ParseList(const wxString& text);

    // A named set as a file that can be passed to someone else, and back.
    // Import() returns false if the text isn't one, or if it has a condition
    // this version can't read (one from a later version, say), which is put
    // in unreadable: a filter is taken whole or not at all.
    static wxString Export(const NamedSet& set);
    static bool Import(const wxString& text, NamedSet& set, wxString* unreadable = nullptr);

    // The sets a new installation starts with, named in the units used.
    static std::vector<NamedSet> StarterSets(bool metricDistances);

private:
    ReporterFilter() = delete;
    ReporterFilter(const ReporterFilter&) = delete;
    ~ReporterFilter() = delete;
};

#endif // REPORTER_FILTER_H
