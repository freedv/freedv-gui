//=========================================================================
// Name:            HidDevices.h
// Purpose:         Finds USB HID devices and sends them output reports, for
//                  keying a radio through a CM108-style sound interface.
//
// Authors:         Mooneer Salem
// License:
//
//  All rights reserved.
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
//=========================================================================

#ifndef HID_DEVICES_H
#define HID_DEVICES_H

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct HidDeviceInfo
{
    // What the operating system knows the device by (e.g. /dev/hidraw2 on
    // Linux). It may change when the device is plugged in again.
    std::string path;
    uint16_t vendorId = 0;
    uint16_t productId = 0;
    std::string product;      // As the device describes itself, if it does.
    std::string serialNumber; // Usually empty for sound interfaces.
};

// A device that's been opened.
class IHidDevice
{
public:
    virtual ~IHidDevice() = default;

    // Sends an output report. The first byte is the report number (0 for a
    // device that doesn't number them). Returns false, with error set, if it
    // couldn't be sent.
    virtual bool writeReport(std::vector<uint8_t> const& report, std::string& error) = 0;

protected:
    IHidDevice() = default;
};

// Why a device couldn't be opened.
struct HidOpenError
{
    // The operating system's description (in the user's language).
    std::string message;

    // Whether the operating system refused access to it (as without a udev
    // rule on Linux, or Input Monitoring permission on macOS), rather than
    // it not being there or not working. (For choosing what to suggest,
    // which the message, being translated, can't be relied on for.)
    bool accessDenied = false;
};

class IHidDeviceProvider
{
public:
    virtual ~IHidDeviceProvider() = default;

    // Every HID device found.
    virtual std::vector<HidDeviceInfo> enumerate() = 0;

    // Returns nullptr, with error set, if the device couldn't be opened.
    virtual std::unique_ptr<IHidDevice> open(std::string const& path, HidOpenError& error) = 0;

protected:
    IHidDeviceProvider() = default;
};

// The operating system's devices: /dev/hidraw on Linux (with sysfsRoot and
// devRoot for tests to point somewhere else, as $FREEDV_TEST_HIDRAW_ROOT does
// for the system's), hidapi elsewhere.
std::shared_ptr<IHidDeviceProvider> CreateSystemHidDeviceProvider();
#if defined(__linux__)
std::shared_ptr<IHidDeviceProvider> CreateHidrawDeviceProvider(std::string sysfsRoot, std::string devRoot);
#endif // defined(__linux__)

#endif // HID_DEVICES_H
