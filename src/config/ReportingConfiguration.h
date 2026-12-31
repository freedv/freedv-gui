//==========================================================================
// Name:            ReportingConfiguration.h
// Purpose:         Implements the reporting configuration for FreeDV
// Created:         July 2, 2023
// Authors:         Mooneer Salem
// 
// License:
//
//  This program is free software; you can redistribute it and/or modify
//  it under the terms of the GNU Lesser General Public License version 2.1,
//  as published by the Free Software Foundation.  This program is
//  distributed in the hope that it will be useful, but WITHOUT ANY
//  WARRANTY; without even the implied warranty of MERCHANTABILITY or
//  FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
//  License for more details.
//
//  You should have received a copy of the GNU Lesser General Public License
//  along with this program; if not, see <http://www.gnu.org/licenses/>.
//
//==========================================================================

#ifndef REPORTING_CONFIGURATION_H
#define REPORTING_CONFIGURATION_H

#include "WxWidgetsConfigStore.h"
#include "ConfigurationDataElement.h"

class ReportingConfiguration : public WxWidgetsConfigStore
{
public:
    ReportingConfiguration();
    virtual ~ReportingConfiguration() = default;
    
    ConfigurationDataElement<bool> reportingEnabled;
    ConfigurationDataElement<wxString> reportingCallsign;
    ConfigurationDataElement<wxString> reportingGridSquare;
    
    // NOTE: this needs special handling for load/save as it's a string on disk but
    // uint64_t inside the FreeDV application.
    ConfigurationDataElement<uint64_t> reportingFrequency; 
    
    ConfigurationDataElement<bool> manualFrequencyReporting;
    
    ConfigurationDataElement<bool> pskReporterEnabled;
    
    ConfigurationDataElement<bool> freedvReporterEnabled;
    ConfigurationDataElement<bool> freedvReporterForcedOff;
    ConfigurationDataElement<wxString> freedvReporterHostname;
    ConfigurationDataElement<bool> freedvReporterUseTls;
    ConfigurationDataElement<int> freedvReporterBandFilter;
    ConfigurationDataElement<bool> useMetricDistances;
    ConfigurationDataElement<bool> freedvReporterBandFilterTracksFrequency;
    ConfigurationDataElement<bool> freedvReporterForceReceiveOnly;
    ConfigurationDataElement<bool> freedvReporterBandFilterTracksFreqBand;
    ConfigurationDataElement<bool> freedvReporterBandFilterTracksExactFreq;
    ConfigurationDataElement<wxString> freedvReporterStatusText;
    ConfigurationDataElement<std::vector<wxString> > freedvReporterRecentStatusTexts;
    
    ConfigurationDataElement<std::vector<int> > freedvReporterColumnOrder;
    ConfigurationDataElement<std::vector<bool> > freedvReporterColumnVisibility;

    ConfigurationDataElement<bool> freedvReporterEnableMaxIdleFilter;
    ConfigurationDataElement<int> freedvReporterMaxIdleMinutes;

    // Column filters as earlier versions saved them (one per column). No
    // longer used, as is whether the idle filter's on (its minutes are what
    // an Idle condition starts with); kept in case an earlier version is
    // used again.
    ConfigurationDataElement<std::vector<int> > freedvReporterColumnFilterOperators;
    ConfigurationDataElement<std::vector<wxString> > freedvReporterColumnFilterValues;

    // The FreeDV Reporter window's Saved Filters (see ReporterFilterStore):
    // the folder they're in, the name of the one chosen, whether it's on,
    // whether the examples are offered, and whether they've been added.
    // Also the folder last imported from or exported to (empty: Documents).
    ConfigurationDataElement<wxString> freedvReporterSavedFiltersFolder;
    ConfigurationDataElement<wxString> freedvReporterFilterShareFolder;
    ConfigurationDataElement<wxString> freedvReporterSavedFilterName; // (older versions: only read, see load())
    ConfigurationDataElement<bool> freedvReporterSavedFilterEnabled;

    // The Saved Filters chosen, in the order they were, each as its name and,
    // after a "|" (which a name can't have), the fields whose conditions it
    // isn't using, as numbers separated by commas, e.g. "Near|2".
    ConfigurationDataElement<std::vector<wxString> > freedvReporterChosenFilters;
    ConfigurationDataElement<bool> freedvReporterShowExampleFilters;
    ConfigurationDataElement<bool> freedvReporterExampleFiltersAdded;

    // Its Quick Filter's conditions (see ReporterFilter::Serialize()), and
    // whether it's on.
    ConfigurationDataElement<std::vector<wxString> > freedvReporterQuickFilterConditions;
    ConfigurationDataElement<bool> freedvReporterQuickFilterEnabled;

    ConfigurationDataElement<bool> udpReportingEnabled;
    ConfigurationDataElement<wxString> udpReportingHostname;
    ConfigurationDataElement<int> udpReportingPort;

    ConfigurationDataElement<bool> udpBroadcastEnabled;
    ConfigurationDataElement<wxString> udpBroadcastAddress;
    ConfigurationDataElement<int> udpBroadcastPort;

    ConfigurationDataElement<bool> useUTCForReporting;
    
    // Older versions kept this as /Reporting/FrequencyList, whose frequencies
    // below 10 MHz (other than 60 m) were LSB dial readings and are now 3 kHz
    // lower; load() copies one of those over, moved, when nothing is saved
    // here yet.
    ConfigurationDataElement<std::vector<wxString> > reportingFrequencyList;

    ConfigurationDataElement<wxString> freedvReporterTxRowBackgroundColor;
    ConfigurationDataElement<wxString> freedvReporterTxRowForegroundColor;
    ConfigurationDataElement<wxString> freedvReporterRxRowBackgroundColor;
    ConfigurationDataElement<wxString> freedvReporterRxRowForegroundColor;
    ConfigurationDataElement<wxString> freedvReporterMsgRowBackgroundColor;
    ConfigurationDataElement<wxString> freedvReporterMsgRowForegroundColor;
    
    ConfigurationDataElement<bool> reportingFrequencyAsKhz;

    // Show RADE V2 centre frequencies (dial + 1.5kHz, V2 being USB only) in
    // the GUI instead of dial frequencies. Display only: what's stored, sent
    // to the radio, the reporters and the logs stays the dial frequency.
    ConfigurationDataElement<bool> reportingFrequencyAsCentre;
    ConfigurationDataElement<bool> reportingDirectionAsCardinal;

    ConfigurationDataElement<wxString> csvLogFilePath;

    // Where the FreeDV Reporter window's Saved Filters go unless somewhere
    // else has been chosen: next to the default log of stations heard.
    static wxString DefaultSavedFiltersFolder();

    virtual void load(wxConfigBase* config) override;
    virtual void save(wxConfigBase* config) override;

    // Where a frequency (in the list's units, MHz or kHz) belongs in a
    // list kept in ascending order: the index of the first entry above it.
    static size_t SortedFrequencyIndex(std::vector<wxString> const& list, double freq);

    // The highest frequency FreeDV takes, in Hz: well past any radio, but
    // short of where a uint64_t of Hz (or a double's precision) runs out.
    static constexpr double MAX_FREQUENCY_HZ = 1e12;

    // The frequency, in Hz, that text gives in the units frequencies are
    // shown in (kHz with asKhz, otherwise MHz), or 0 if it isn't one: not a
    // number, not above 0, or beyond MAX_FREQUENCY_HZ. Anything typed by a
    // user, or read back from a list of them, goes through this before it
    // becomes a frequency, rather than having a made-up one cast out of it.
    static uint64_t DisplayedFrequencyToHz(wxString const& text, bool asKhz);

    // The frequency, in Hz, that a frequency list entry gives as stored in
    // the configuration -- always MHz in US format ("7.177000"), whatever the
    // user's locale -- or false if it isn't one.
    static bool StoredFrequencyToHz(wxString const& text, uint64_t& hz);

    // Where an older version's frequency now is: below 10 MHz, other than
    // 60 m, it was read off an LSB dial and the same passband is 3 kHz lower
    // on USB. hz itself where it doesn't move.
    static uint64_t ShiftedFrequency(uint64_t hz);

    // Text typed as a frequency (as for DisplayedFrequencyToHz), written as
    // the predefined frequency list holds it: to the nearest 100 Hz, which is
    // what it shows (four decimals in MHz, one in kHz). Empty if it isn't a
    // frequency, or rounds to none (under 50 Hz), so that the list never has
    // an entry it shows as "0.0000" -- one nothing could select to remove.
    // Settings and the main window both add to the list through this.
    static wxString ListedFrequency(wxString const& text, bool asKhz);

    // A frequency in Hz written as the frequency list writes it (MHz to 4
    // places, or kHz to 1).
    static wxString HzToDisplayedFrequency(uint64_t hz, bool asKhz);

    // A frequency as the frequency list writes it, moved by offsetHz (e.g.
    // between dial and centre), written the same way; empty if it isn't a
    // frequency, or wouldn't be one after the move.
    static wxString OffsetDisplayedFrequency(wxString const& text, bool asKhz, int64_t offsetHz);
};

#endif // REPORTING_CONFIGURATION_H
