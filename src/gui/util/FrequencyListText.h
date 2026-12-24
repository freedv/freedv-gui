//==========================================================================
// Name:            FrequencyListText.h
// Purpose:         The predefined frequency list's entries as text, as they're
//                  shown and as they're kept.
// License:         GNU LGPL v2.1
//==========================================================================

#ifndef FREQUENCY_LIST_TEXT_H
#define FREQUENCY_LIST_TEXT_H

#include "FrequencyOps.h"
#include "../../config/ReportingConfiguration.h"

// An entry as the GUI shows it. Empty if it isn't a frequency.
inline wxString ShownListFrequency(FrequencyDisplay const& display, wxString const& kept, bool asKhz)
{
    if (display.listAsKept()) return kept;
    uint64_t hz = display.shownForListed(ReportingConfiguration::DisplayedFrequencyToHz(kept, asKhz));
    return hz == 0 ? wxString() : ReportingConfiguration::HzToDisplayedFrequency(hz, asKhz);
}

// What's shown, as the list keeps it. Empty if it isn't a frequency.
inline wxString KeptListFrequency(FrequencyDisplay const& display, wxString const& shown, bool asKhz)
{
    if (display.listAsKept()) return shown;
    uint64_t hz = display.listedForShown(ReportingConfiguration::DisplayedFrequencyToHz(shown, asKhz));
    return hz == 0 ? wxString() : ReportingConfiguration::HzToDisplayedFrequency(hz, asKhz);
}

#endif // FREQUENCY_LIST_TEXT_H
