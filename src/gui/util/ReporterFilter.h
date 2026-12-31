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
// FreeDV Reporter window, or how long it's been idle) with a value, and a station is listed only when it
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
    // The window's columns, in the same order, then what isn't a column (see
    // ColumnOf()).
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

        // Minutes since a station last transmitted or, if it hasn't, since
        // it connected.
        IDLE,
    };
    static constexpr int NUM_COLUMNS = 13;
    static constexpr int NUM_FIELDS = 14;

    enum class Kind { TEXT, NUMBER, TIME };

    enum class Op
    {
        // Numbers.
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

    // A Saved Filter.
    struct NamedSet
    {
        wxString name;
        wxString description;
        Conditions conditions;

        // One that FreeDV came with, rather than one of the user's own.
        bool example = false;
    };

    // A station's details, as a condition sees them: each column's text as
    // shown, its number (distance in km, frequency in Hz, heading in
    // degrees, SNR in dB, minutes idle) and its time (last TX, last update),
    // whichever apply.
    struct Row
    {
        std::array<wxString, NUM_FIELDS> text;
        std::array<double, NUM_FIELDS> number {};
        std::array<wxDateTime, NUM_FIELDS> time;
    };

    // The column whose heading a field's conditions are set from: its own, or
    // Last TX for how long a station's been idle.
    static Field ColumnOf(Field field) { return field == Field::IDLE ? Field::LAST_TX : field; }

    // What can be done with a field: the operators that make sense for it,
    // in the order they're offered by a column's heading, and the shorter
    // list offered by the Saved Filter editor.
    static Kind KindOf(Field field);
    static std::vector<Op> OpsFor(Field field);
    static std::vector<Op> EditorOpsFor(Field field);
    static bool NeedsValue(Op op);

    // Whether a field holds callsigns (shown and typed in upper case;
    // matching ignores case either way).
    static bool IsCallsign(Field field);

    // Whether a field's value can be several, separated by spaces (or
    // commas): callsigns, locators and modes, which never have spaces in
    // them. A condition with several matches if any of them does, or, for
    // "is not", "does not contain" and "does not start with", if none does.
    static bool AllowsSeveralValues(Field field);

    // The same for a particular op: as above, and compass points too.
    static bool AllowsSeveralValues(Field field, Op op);

    // Whether a condition is about compass points (e.g. heading "is" NE)
    // rather than degrees. Its value is one or more compass points, saved
    // untranslated (N, NNE ... NNW); a station matches "is" if its heading
    // is shown as any of them, as the Hdg column shows it in compass points,
    // and "contains" if the name it's shown as contains any of them (so
    // "contains E" is any point with east in it). "Is not" and "does not
    // contain" match if none does. A station without a heading meets only
    // those two.
    static bool IsCompass(Field field, Op op);

    // A condition's values: several, if its field allows them, else just
    // the one.
    static std::vector<wxString> ValuesOf(const Condition& condition);

    // Whether an op is one of the "not" ones, which a station meets only if
    // it meets it for every value.
    static bool IsNegative(Op op);

    // Whether a field can have an op at all: one OpsFor() offers.
    static bool Fits(Field field, Op op);

    // Labels, untranslated (pass through wxGetTranslation()).
    static const char* FieldLabel(Field field);
    static const char* OpLabel(Op op);

    // The same in plain words, for the editor (which shows units separately).
    static const char* EditorOpLabel(Op op);

    // Whether a condition can do without a value that its op normally needs:
    // only a message can usefully be, or not be, empty.
    static bool MayBeEmpty(Field field, Op op);

    // Whether a station meets one condition, or all of them, at the given
    // time. A condition whose value can't be understood (e.g. "abc" for a
    // distance) is ignored.
    static bool Matches(const Condition& condition, const Row& row, const wxDateTime& now);
    static bool MatchesAll(const Conditions& conditions, const Row& row, const wxDateTime& now);
    static bool IsUsable(const Condition& condition);

    // Whether any station at all could meet every condition: false only when
    // they contradict each other, e.g. a distance less than 1000 and more
    // than 2000. (A list that's merely empty now doesn't count: no station
    // may happen to have a callsign that's searched for.) Conditions that
    // can't be used are ignored, as by Matches().
    static bool CanMatch(const Conditions& conditions);

    // Whether two lots of conditions, each of which could match on its own,
    // can't both match: a Saved Filter and a Quick Filter, say.
    static bool Conflict(const Conditions& first, const Conditions& second);

    // Conditions that a station meets if it meets both lots. Two of a kind
    // become one where they can, e.g. "less than 1000" and "less than 500".
    static Conditions Combine(const Conditions& first, const Conditions& second);

    // What the window shows for a value in fixed units, and back: the
    // distance in km or miles, the frequency in kHz or MHz. Anything else is
    // unchanged. FromDisplayValue() returns false if a number was needed and
    // the text isn't one. With a compass op (see IsCompass()), the values are
    // compass points: shown translated, typed translated or not.
    static wxString ToDisplayValue(Field field, const wxString& value, bool metricDistances, bool frequencyInKhz,
                                   Op op = Op::EQUAL);
    static bool FromDisplayValue(Field field, const wxString& shown, bool metricDistances, bool frequencyInKhz,
                                 wxString& value, Op op = Op::EQUAL);
    static wxString UnitLabel(Field field, bool metricDistances, bool frequencyInKhz, Op op = Op::EQUAL);

    // The compass points, translated, to choose from.
    static std::vector<wxString> CompassPoints();

    // Saving: one condition as "field|op|value".
    static wxString Serialize(const Condition& condition);
    static bool Parse(const wxString& text, Condition& condition);

    // A Saved Filter as the text of its file, and back.
    // Import() returns false if the text isn't one, or if it has a condition
    // this version can't read (one from a later version, say), which is put
    // in unreadable: a filter is taken whole or not at all.
    static wxString Export(const NamedSet& set);
    static bool Import(const wxString& text, NamedSet& set, wxString* unreadable = nullptr);

    // The examples a new installation starts with, in the units used.
    static std::vector<NamedSet> Examples(bool metricDistances);

    // An example's description may give a distance, in the units used when
    // it was added. While it's still the one FreeDV wrote, this puts it in
    // the units used now; true if that changed it. One that's been changed,
    // or isn't an example, is left alone.
    static bool UpdateExampleDescription(NamedSet& set, bool metricDistances);

private:
    ReporterFilter() = delete;
    ReporterFilter(const ReporterFilter&) = delete;
    ~ReporterFilter() = delete;
};

#endif // REPORTER_FILTER_H
