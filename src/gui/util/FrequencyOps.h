//==========================================================================
// Name:            FrequencyOps.h
// Purpose:         Common code to handle frequency/mode related operations.
// Created:         May 13, 2026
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

#ifndef FREQUENCY_OPS_H
#define FREQUENCY_OPS_H

#include "../../rig_control/HamlibRigController.h"
#include "reporting/IReporter.h"

// Whether voice is by convention on the lower sideband there: below 10 MHz,
// other than on 60 meters.
inline bool IsLowerSidebandFrequency(uint64_t frequency)
{
    // Widest 60 meter allocation is 5.250-5.450 MHz per https://en.wikipedia.org/wiki/60-meter_band.
    bool is60MeterBand = 
        frequency >= 5250000 && 
        frequency <= 5450000;
    
    return frequency < 10000000 && !is60MeterBand;
}

// RADE V2 is always on USB. RADE V1 (radeV1) is on the band's usual sideband,
// as analog is.
inline HamlibRigController::Mode GetModeForFrequency(
    uint64_t frequency, bool useAnalogModes, bool inAnalog, bool radeV1 = false)
{
    bool lower = (inAnalog || radeV1) && IsLowerSidebandFrequency(frequency);
    if (inAnalog || useAnalogModes)
    {
        return lower ? HamlibRigController::LSB : HamlibRigController::USB;
    }
    return lower ? HamlibRigController::DIGL : HamlibRigController::DIGU;
}

// Whether a mode is on the lower sideband.
inline bool IsLowerSidebandMode(HamlibRigController::Mode mode)
{
    return mode == HamlibRigController::LSB || mode == HamlibRigController::DIGL;
}

// The mode to use on a frequency to be on the given sideband (e.g. another
// station's, when going to it): as GetModeForFrequency(), but on that
// sideband rather than the one usual there, in the radio's data mode for it
// when that's what GetModeForFrequency() would use. UNKNOWN, or analog (where
// what's heard is the band's usual sideband, not the sideband the station's
// digital signal's on), gives what GetModeForFrequency() does.
inline HamlibRigController::Mode GetModeForSideband(
    uint64_t frequency, IReporter::Sideband sideband, bool useAnalogModes, bool inAnalog, bool radeV1 = false)
{
    bool analogMode = useAnalogModes || inAnalog;
    if (inAnalog)
    {
        sideband = IReporter::Sideband::UNKNOWN;
    }
    switch (sideband)
    {
        case IReporter::Sideband::USB:
            return analogMode ? HamlibRigController::USB : HamlibRigController::DIGU;
        case IReporter::Sideband::LSB:
            return analogMode ? HamlibRigController::LSB : HamlibRigController::DIGL;
        default:
            return GetModeForFrequency(frequency, useAnalogModes, inAnalog, radeV1);
    }
}

// How the GUI shows frequencies at a moment: as the radio's dial, or as the
// centre of the RADE signal. FreeDV keeps, sends and logs dial frequencies. The
// centre is 1500 Hz above the dial on USB and 1500 Hz below it on LSB, which
// RADE V1 uses below 10 MHz.
//
// The predefined frequency list is kept as V2 (USB) dial frequencies, so with
// V1 on LSB the dial for an entry is 3 kHz higher: the same signal on the air.
struct FrequencyDisplay
{
    static constexpr int64_t CENTRE_OFFSET_HZ = 1500;

    bool centred = false; // showing centre frequencies (never in analog)
    bool radeV1 = false;  // in RADE V1 (never in analog)

    bool lowerSideband(uint64_t dialHz) const { return radeV1 && IsLowerSidebandFrequency(dialHz); }

    uint64_t centreForDial(uint64_t dialHz) const
    {
        return lowerSideband(dialHz) ? subtract_(dialHz, CENTRE_OFFSET_HZ) : dialHz + CENTRE_OFFSET_HZ;
    }

    uint64_t dialForCentre(uint64_t centreHz) const
    {
        uint64_t usbDial = subtract_(centreHz, CENTRE_OFFSET_HZ);
        if (usbDial == 0) return 0; // not a usable frequency
        return lowerSideband(usbDial) ? centreHz + CENTRE_OFFSET_HZ : usbDial;
    }

    // A dial frequency as it's shown, and back. 0 is no frequency.
    uint64_t shownForDial(uint64_t dialHz) const { return centred && dialHz != 0 ? centreForDial(dialHz) : dialHz; }
    uint64_t dialForShown(uint64_t shownHz) const { return centred ? dialForCentre(shownHz) : shownHz; }

    // An entry in the predefined list as it's shown, and back.
    uint64_t shownForListed(uint64_t listedHz) const
    {
        if (listedHz == 0) return 0;
        if (centred) return listedHz + CENTRE_OFFSET_HZ;
        return radeV1 ? dialForCentre(listedHz + CENTRE_OFFSET_HZ) : listedHz;
    }
    uint64_t listedForShown(uint64_t shownHz) const
    {
        if (centred) return subtract_(shownHz, CENTRE_OFFSET_HZ);
        return radeV1 && shownHz != 0 ? subtract_(centreForDial(shownHz), CENTRE_OFFSET_HZ) : shownHz;
    }

    // Whether the list is shown as it's kept.
    bool listAsKept() const { return !centred && !radeV1; }

private:
    static uint64_t subtract_(uint64_t hz, int64_t offsetHz) { return hz > (uint64_t)offsetHz ? hz - offsetHz : 0; }
};

#endif // FREQUENCY_OPS_H
