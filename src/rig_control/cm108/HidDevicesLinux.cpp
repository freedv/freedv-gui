//=========================================================================
// Name:            HidDevicesLinux.cpp
// Purpose:         HID devices through Linux's hidraw driver.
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

// Each hidraw device is /dev/hidrawN, and what it is can be read from
// /sys/class/hidraw/hidrawN/device/uevent, e.g.:
//
//     HID_ID=0003:00000D8C:0000013C
//     HID_NAME=C-Media Electronics Inc. USB PnP Sound Device
//     HID_UNIQ=
//
// (HID_ID is bus:vendor:product, in hexadecimal.) This is what Hamlib and
// Direwolf use for CM108 PTT too, so the same udev rules give access.

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <system_error>

#include <fcntl.h>
#include <unistd.h>

#include "HidDevices.h"

namespace
{

class HidrawDevice : public IHidDevice
{
public:
    explicit HidrawDevice(int fd) : fd_(fd) {}
    ~HidrawDevice() override { close(fd_); }

    HidrawDevice(HidrawDevice const&) = delete;
    HidrawDevice& operator=(HidrawDevice const&) = delete;

    bool writeReport(std::vector<uint8_t> const& report, std::string& error) override
    {
        ssize_t written;
        do
        {
            written = write(fd_, report.data(), report.size());
        } while (written < 0 && errno == EINTR);

        if (written < 0)
        {
            error = std::system_category().message(errno);
            return false;
        }
        if ((size_t)written != report.size())
        {
            error = "only part of the report was sent";
            return false;
        }
        return true;
    }

private:
    int fd_;
};

class HidrawDeviceProvider : public IHidDeviceProvider
{
public:
    HidrawDeviceProvider(std::string sysfsRoot, std::string devRoot)
        : sysfsRoot_(std::move(sysfsRoot))
        , devRoot_(std::move(devRoot))
    {
    }

    std::vector<HidDeviceInfo> enumerate() override
    {
        std::vector<HidDeviceInfo> devices;

        std::error_code ec;
        std::filesystem::directory_iterator it(sysfsRoot_, ec);
        if (ec)
        {
            // No hidraw devices (or no hidraw driver) at all.
            return devices;
        }

        for (auto const& entry : it)
        {
            std::string name = entry.path().filename().string();
            if (name.rfind("hidraw", 0) != 0) continue;

            HidDeviceInfo info;
            if (!readUevent_(entry.path() / "device" / "uevent", info)) continue;
            info.path = (std::filesystem::path(devRoot_) / name).string();
            devices.push_back(std::move(info));
        }

        // In the order they were plugged in (hidraw0, hidraw1, ..., hidraw10).
        std::sort(devices.begin(), devices.end(), [](HidDeviceInfo const& a, HidDeviceInfo const& b) {
            return a.path.size() != b.path.size() ? a.path.size() < b.path.size() : a.path < b.path;
        });
        return devices;
    }

    std::unique_ptr<IHidDevice> open(std::string const& path, HidOpenError& error) override
    {
        int fd = ::open(path.c_str(), O_WRONLY | O_CLOEXEC);
        if (fd < 0)
        {
            int err = errno;
            error.message = std::system_category().message(err);
            error.accessDenied = (err == EACCES || err == EPERM);
            return nullptr;
        }
        return std::make_unique<HidrawDevice>(fd);
    }

private:
    std::string sysfsRoot_;
    std::string devRoot_;

    static bool readUevent_(std::filesystem::path const& path, HidDeviceInfo& info)
    {
        std::ifstream file(path);
        if (!file) return false;

        bool haveId = false;
        std::string line;
        while (std::getline(file, line))
        {
            if (line.rfind("HID_ID=", 0) == 0)
            {
                unsigned int bus, vendor, product;
                if (sscanf(line.c_str() + 7, "%x:%x:%x", &bus, &vendor, &product) == 3 &&
                    vendor <= 0xFFFF && product <= 0xFFFF)
                {
                    info.vendorId = (uint16_t)vendor;
                    info.productId = (uint16_t)product;
                    haveId = true;
                }
            }
            else if (line.rfind("HID_NAME=", 0) == 0)
            {
                info.product = line.substr(9);
            }
            else if (line.rfind("HID_UNIQ=", 0) == 0)
            {
                info.serialNumber = line.substr(9);
            }
        }
        return haveId;
    }
};

}

std::shared_ptr<IHidDeviceProvider> CreateHidrawDeviceProvider(std::string sysfsRoot, std::string devRoot)
{
    return std::make_shared<HidrawDeviceProvider>(std::move(sysfsRoot), std::move(devRoot));
}

std::shared_ptr<IHidDeviceProvider> CreateSystemHidDeviceProvider()
{
    // For the GUI tests (see test/gui/freedvtest/cm108.py): stand-ins for
    // <root>/sys/class/hidraw and <root>/dev.
    // (getenv() is only unsafe while another thread changes the environment,
    // which FreeDV doesn't do.)
    const char* testRoot = getenv("FREEDV_TEST_HIDRAW_ROOT"); // NOLINT(concurrency-mt-unsafe)
    if (testRoot != nullptr && *testRoot != 0)
    {
        std::filesystem::path root(testRoot);
        return CreateHidrawDeviceProvider((root / "sys" / "class" / "hidraw").string(), (root / "dev").string());
    }

    return CreateHidrawDeviceProvider("/sys/class/hidraw", "/dev");
}
