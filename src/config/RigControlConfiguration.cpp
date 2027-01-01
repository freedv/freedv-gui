//==========================================================================
// Name:            RigControlConfiguration.cpp
// Purpose:         Implements the rig control configuration for FreeDV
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

#include "RigControlConfiguration.h"

RigControlConfiguration::RigControlConfiguration()
    : hamlibUseForPTT("/Hamlib/UseForPTT", false, ConfigChange::RECONNECTS_RADIO)
    , hamlibEnableFreqModeChanges("/Hamlib/EnableFreqModeChanges", true, ConfigChange::RECONNECTS_RADIO)
    , hamlibEnableFreqChangesOnly("/Hamlib/EnableFreqChangesOnly", false, ConfigChange::RECONNECTS_RADIO)
    , hamlibUseAnalogModes("/Hamlib/UseAnalogModes", false)
    , hamlibSaveRestoreFrequency("/Hamlib/SaveRestoreFrequency", true, ConfigChange::RECONNECTS_RADIO)
    , hamlibIcomCIVAddress("/Hamlib/IcomCIVHex", 0, ConfigChange::RECONNECTS_RADIO)
    , hamlibRigName("/Hamlib/RigNameStr", "", ConfigChange::RECONNECTS_RADIO)
    , hamlibPTTType("/Hamlib/PttType", 0, ConfigChange::RECONNECTS_RADIO)
    , hamlibSerialRate("/Hamlib/SerialRate", 0, ConfigChange::RECONNECTS_RADIO)
    , hamlibSerialPort("/Hamlib/SerialPort", "", ConfigChange::RECONNECTS_RADIO)
    , hamlibPttSerialPort("/Hamlib/PttSerialPort", "", ConfigChange::RECONNECTS_RADIO)
    , hamlibSerialHandshake("/Hamlib/SerialHandshake", "Default", ConfigChange::RECONNECTS_RADIO)
    , hamlibForceRTSOn("/Hamlib/ForceRTSOn", false, ConfigChange::RECONNECTS_RADIO)
    , hamlibForceDTROn("/Hamlib/ForceDTROn", false, ConfigChange::RECONNECTS_RADIO)
        
    , useSerialPTT("/Rig/UseSerialPTT", false, ConfigChange::RECONNECTS_RADIO)
    , serialPTTPort("/Rig/Port", "", ConfigChange::RECONNECTS_RADIO)
    , serialPTTUseRTS("/Rig/UseRTS", true, ConfigChange::RECONNECTS_RADIO)
    , serialPTTPolarityRTS("/Rig/RTSPolarity", true, ConfigChange::RECONNECTS_RADIO)
    , serialPTTUseDTR("/Rig/UseDTR", false, ConfigChange::RECONNECTS_RADIO)
    , serialPTTPolarityDTR("/Rig/DTRPolarity", false, ConfigChange::RECONNECTS_RADIO)

#if defined(WIN32)
    , useOmniRig("/Rig/UseOmniRig", false, ConfigChange::RECONNECTS_RADIO)
    , omniRigRigId("/Rig/OmniRigRigId", 0, ConfigChange::RECONNECTS_RADIO)
#endif // defined(WIN32)

    , useTci("/Rig/UseTCI", false, ConfigChange::RECONNECTS_RADIO)
    , tciHost("/Rig/TCIHost", "localhost", ConfigChange::RECONNECTS_RADIO)
    , tciPort("/Rig/TCIPort", 40001, ConfigChange::RECONNECTS_RADIO)
    , tciTrx("/Rig/TCITrx", 0, ConfigChange::RECONNECTS_RADIO)
                
    , useCm108PTT("/Rig/UseCM108PTT", false, ConfigChange::RECONNECTS_RADIO)
    , cm108PTTDevicePath("/Rig/CM108PTTDevicePath", "", ConfigChange::RECONNECTS_RADIO)
    , cm108PTTVendorId("/Rig/CM108PTTVendorId", 0, ConfigChange::RECONNECTS_RADIO)
    , cm108PTTProductId("/Rig/CM108PTTProductId", 0, ConfigChange::RECONNECTS_RADIO)
    , cm108PTTGpio("/Rig/CM108PTTGpio", 3, ConfigChange::RECONNECTS_RADIO)

    , useSerialPTTInput("/Rig/UseSerialPTTInput", false, ConfigChange::REOPENS_PTT_INPUT)
    , serialPTTInputPort("/Rig/PttInPort", "", ConfigChange::REOPENS_PTT_INPUT)
    , serialPTTInputPolarityCTS("/Rig/CTSPolarity", false, ConfigChange::REOPENS_PTT_INPUT)
        
    , leftChannelVoxTone("/Rig/leftChannelVoxTone",  false, ConfigChange::UPDATES_RUNNING_AUDIO)
    , totTimerEnabled("/Rig/TotTimerEnabled", true, ConfigChange::UPDATES_RUNNING_TOT)
    , totTimerSecs("/Rig/TotTimerSecs", 180, ConfigChange::UPDATES_RUNNING_TOT)
{
    // Whatever's typed into Settings, or written into the config file, has
    // to stay within what these are used for: a CI-V address is a byte, the
    // serial rate goes to Hamlib as an int, and the time-out timer runs in
    // milliseconds in an int (0 is no time-out).
    hamlibIcomCIVAddress.setLimits(0, 0xFF);
    hamlibSerialRate.setLimits(0, 4000000);
    totTimerSecs.setLimits(0, 86400);

    // A TCP port, and one of the (at most a few) transceivers a TCI server
    // has.
    tciPort.setLimits(1, 65535);
    tciTrx.setLimits(0, 7);

    // USB IDs, and one of a CM108-style chip's GPIO pins (up to 8 on some).
    cm108PTTVendorId.setLimits(0, 0xFFFF);
    cm108PTTProductId.setLimits(0, 0xFFFF);
    cm108PTTGpio.setLimits(1, 8);
}

void RigControlConfiguration::load(wxConfigBase* config)
{
    load_(config, hamlibUseForPTT);
    load_(config, hamlibEnableFreqModeChanges);
    load_(config, hamlibEnableFreqChangesOnly);
    load_(config, hamlibUseAnalogModes);
    load_(config, hamlibSaveRestoreFrequency);
    load_(config, hamlibIcomCIVAddress);
    load_(config, hamlibRigName);

    load_(config, hamlibPTTType);
    load_(config, hamlibSerialRate);
    load_(config, hamlibSerialPort);
    
    // By default, the PTT serial port should be the same as the 
    // regular serial port.
    auto tmp = hamlibSerialPort.getWithoutProcessing();
    hamlibPttSerialPort.setDefaultVal(tmp);
    load_(config, hamlibPttSerialPort);
    load_(config, hamlibSerialHandshake);
    load_(config, hamlibForceRTSOn);
    load_(config, hamlibForceDTROn);

    load_(config, useSerialPTT);
    load_(config, serialPTTPort);
    load_(config, serialPTTUseRTS);
    load_(config, serialPTTPolarityRTS);
    load_(config, serialPTTUseDTR);
    load_(config, serialPTTPolarityDTR);
    
#if defined(WIN32)
    load_(config, useOmniRig);
    load_(config, omniRigRigId);
#endif // defined(WIN32)

    load_(config, useTci);
    load_(config, tciHost);
    load_(config, tciPort);
    load_(config, tciTrx);

    load_(config, useCm108PTT);
    load_(config, cm108PTTDevicePath);
    load_(config, cm108PTTVendorId);
    load_(config, cm108PTTProductId);
    load_(config, cm108PTTGpio);
    
    load_(config, useSerialPTTInput);
    load_(config, serialPTTInputPort);
    load_(config, serialPTTInputPolarityCTS);
    
    load_(config, leftChannelVoxTone);

    load_(config, totTimerEnabled);
    load_(config, totTimerSecs);
}

void RigControlConfiguration::save(wxConfigBase* config)
{
    save_(config, hamlibUseForPTT);
    save_(config, hamlibEnableFreqModeChanges);
    save_(config, hamlibEnableFreqChangesOnly);
    save_(config, hamlibUseAnalogModes);
    save_(config, hamlibSaveRestoreFrequency);
    save_(config, hamlibIcomCIVAddress);
    save_(config, hamlibRigName);
    save_(config, hamlibPTTType);
    save_(config, hamlibSerialRate);
    save_(config, hamlibSerialPort);
    save_(config, hamlibPttSerialPort);
    save_(config, hamlibSerialHandshake);
    save_(config, hamlibForceRTSOn);
    save_(config, hamlibForceDTROn);

    save_(config, useSerialPTT);
    save_(config, serialPTTPort);
    save_(config, serialPTTUseRTS);
    save_(config, serialPTTPolarityRTS);
    save_(config, serialPTTUseDTR);
    save_(config, serialPTTPolarityDTR);
    
#if defined(WIN32)
    save_(config, useOmniRig);
    save_(config, omniRigRigId);
#endif // defined(WIN32)

    save_(config, useTci);
    save_(config, tciHost);
    save_(config, tciPort);
    save_(config, tciTrx);

    save_(config, useCm108PTT);
    save_(config, cm108PTTDevicePath);
    save_(config, cm108PTTVendorId);
    save_(config, cm108PTTProductId);
    save_(config, cm108PTTGpio);
        
    save_(config, useSerialPTTInput);
    save_(config, serialPTTInputPort);
    save_(config, serialPTTInputPolarityCTS);
    
    save_(config, leftChannelVoxTone);

    save_(config, totTimerEnabled);
    save_(config, totTimerSecs);
}
