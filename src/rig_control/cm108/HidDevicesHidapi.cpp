//=========================================================================
// Name:            HidDevicesHidapi.cpp
// Purpose:         HID devices through hidapi (macOS and Windows).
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

#include <mutex>

#include <hidapi.h>
#if defined(__APPLE__)
#include <hidapi_darwin.h>
#endif // defined(__APPLE__)

#include "HidDevices.h"

namespace
{

// hidapi's strings are wchar_t: UTF-16 on Windows, UTF-32 elsewhere.
std::string ToUtf8(const wchar_t* str)
{
    std::string result;
    if (str == nullptr) return result;

    for (const wchar_t* p = str; *p != 0; p++)
    {
        uint32_t c = (uint32_t)*p;
        if (sizeof(wchar_t) == 2 && c >= 0xD800 && c <= 0xDBFF &&
            (uint32_t)p[1] >= 0xDC00 && (uint32_t)p[1] <= 0xDFFF)
        {
            c = 0x10000 + ((c - 0xD800) << 10) + ((uint32_t)p[1] - 0xDC00);
            p++;
        }

        if (c < 0x80)
        {
            result += (char)c;
        }
        else if (c < 0x800)
        {
            result += (char)(0xC0 | (c >> 6));
            result += (char)(0x80 | (c & 0x3F));
        }
        else if (c < 0x10000)
        {
            result += (char)(0xE0 | (c >> 12));
            result += (char)(0x80 | ((c >> 6) & 0x3F));
            result += (char)(0x80 | (c & 0x3F));
        }
        else if (c < 0x110000)
        {
            result += (char)(0xF0 | (c >> 18));
            result += (char)(0x80 | ((c >> 12) & 0x3F));
            result += (char)(0x80 | ((c >> 6) & 0x3F));
            result += (char)(0x80 | (c & 0x3F));
        }
    }
    return result;
}

std::string LastError(hid_device* dev)
{
    std::string error = ToUtf8(hid_error(dev));
    return error.empty() ? "unknown error" : error;
}

class HidapiDevice : public IHidDevice
{
public:
    explicit HidapiDevice(hid_device* dev) : dev_(dev) {}
    ~HidapiDevice() override { hid_close(dev_); }

    HidapiDevice(HidapiDevice const&) = delete;
    HidapiDevice& operator=(HidapiDevice const&) = delete;

    bool writeReport(std::vector<uint8_t> const& report, std::string& error) override
    {
        int written = hid_write(dev_, report.data(), report.size());
        if (written < 0)
        {
            error = LastError(dev_);
            return false;
        }
        return true;
    }

private:
    hid_device* dev_;
};

class HidapiDeviceProvider : public IHidDeviceProvider
{
public:
    HidapiDeviceProvider()
    {
        // hid_init() isn't safe to call from more than one thread at once,
        // and every other hidapi call would do it if it hadn't been done.
        static std::once_flag initialized;
        std::call_once(initialized, []() {
            hid_init();
#if defined(__APPLE__)
            // By default, hidapi takes macOS HID devices for itself, which
            // fails for one that the system's already using (a sound
            // interface's volume buttons, for instance).
            hid_darwin_set_open_exclusive(0);
#endif // defined(__APPLE__)
        });
    }

    std::vector<HidDeviceInfo> enumerate() override
    {
        std::vector<HidDeviceInfo> devices;
        hid_device_info* list = hid_enumerate(0, 0);
        for (hid_device_info* dev = list; dev != nullptr; dev = dev->next)
        {
            HidDeviceInfo info;
            info.path = dev->path != nullptr ? dev->path : "";
            info.vendorId = dev->vendor_id;
            info.productId = dev->product_id;
            info.product = ToUtf8(dev->product_string);
            info.serialNumber = ToUtf8(dev->serial_number);
            devices.push_back(std::move(info));
        }
        hid_free_enumeration(list);
        return devices;
    }

    std::unique_ptr<IHidDevice> open(std::string const& path, HidOpenError& error) override
    {
        hid_device* dev = hid_open_path(path.c_str());
        if (dev == nullptr)
        {
            error.message = LastError(nullptr);
#if defined(__APPLE__)
            // hidapi gives IOHIDDeviceOpen()'s result in hexadecimal, which,
            // unlike the rest of the message, isn't translated:
            // kIOReturnNotPermitted is what macOS returns without Input
            // Monitoring permission. (On Windows, there's only Windows' own
            // translated message to go by.)
            error.accessDenied = error.message.find("0xE00002E2") != std::string::npos;
#endif // defined(__APPLE__)
            return nullptr;
        }
        return std::make_unique<HidapiDevice>(dev);
    }
};

}

std::shared_ptr<IHidDeviceProvider> CreateSystemHidDeviceProvider()
{
    return std::make_shared<HidapiDeviceProvider>();
}
