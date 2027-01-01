//=========================================================================
// Name:            Cm108PttController.cpp
// Purpose:         Keys a radio through a GPIO pin of a CM108-style USB
//                  sound interface (as used by many radio interfaces).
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

#include <algorithm>
#include <chrono>
#include <future>
#include <set>

#include "Cm108PttController.h"
#include "util/logging/ulog.h"

namespace
{

constexpr uint16_t CMEDIA_VID = 0x0D8C;
constexpr uint16_t SSS_VID = 0x0C76;
constexpr uint16_t AIOC_VID = 0x1209;

}

bool Cm108PttController::IsSupportedDevice(uint16_t vendorId, uint16_t productId)
{
    switch (vendorId)
    {
        case CMEDIA_VID:
            return
                (productId >= 0x0008 && productId <= 0x000F) || // CM108, CM109, CM119
                productId == 0x0012 ||                          // CM108B
                productId == 0x0013 ||                          // CM119B
                productId == 0x0139 ||                          // CM108AH
                productId == 0x013A ||                          // CM119A
                productId == 0x013C;                            // CM108AH (another one), HS100
        case SSS_VID:
            // SSS1621, SSS1623
            return productId == 0x1605 || productId == 0x1607 || productId == 0x160B;
        case AIOC_VID:
            // AIOC (All-In-One-Cable), which works like a CM108.
            return productId == 0x7388;
        default:
            return false;
    }
}

std::vector<HidDeviceInfo> Cm108PttController::FindDevices(IHidDeviceProvider& provider)
{
    std::vector<HidDeviceInfo> devices;
    std::set<std::string> paths;
    for (auto& dev : provider.enumerate())
    {
        // (On macOS, hidapi lists a device once for each of its HID
        // collections, all with the same path.)
        if (dev.path.empty() || !IsSupportedDevice(dev.vendorId, dev.productId) || !paths.insert(dev.path).second)
        {
            continue;
        }
        devices.push_back(std::move(dev));
    }
    return devices;
}

std::vector<uint8_t> Cm108PttController::PttReport(int gpio, bool transmit)
{
    gpio = std::clamp(gpio, MIN_GPIO, MAX_GPIO);
    uint8_t mask = (uint8_t)(1 << (gpio - 1));

    return {
        0x00,                          // Report number (they aren't numbered)
        0x00,                          // HID_OR0: unused here
        (uint8_t)(transmit ? mask : 0),// HID_OR1: the pins' levels
        mask,                          // HID_OR2: the pins that are outputs
        0x00,                          // HID_OR3: SPDIF (unused here)
    };
}

Cm108PttController::Cm108PttController(std::string devicePath, uint16_t vendorId, uint16_t productId, int gpio,
    std::shared_ptr<IHidDeviceProvider> provider)
    : ThreadedObject("cm108Ptt")
    , devicePath_(std::move(devicePath))
    , vendorId_(vendorId)
    , productId_(productId)
    , gpio_(std::clamp(gpio, MIN_GPIO, MAX_GPIO))
    , provider_(std::move(provider))
    , keyed_(false)
    , reportedWriteError_(false)
    , connected_(false)
    , rigResponseTime_(0)
    , lastProblem_(Problem::None)
{
}

Cm108PttController::~Cm108PttController()
{
    // The application has let go of this controller, so nothing that
    // happens from here on is for it.
    stopReporting();

    // Unkey and close in a synchronous fashion before killing our thread.
    auto prom = std::make_shared<std::promise<void>>();
    auto fut = prom->get_future();
    enqueue_([this, prom]() {
        disconnectImpl_();
        prom->set_value();
    });
    fut.wait();

    waitForAllTasksComplete_();
}

void Cm108PttController::stopReporting()
{
    // Queued on our own thread, ahead of any teardown that follows, so the
    // handlers can't be changed while they're being run.
    enqueue_([this]() {
        onRigError.clear();
        onRigConnected.clear();
        onRigDisconnected.clear();
        onPttChange.clear();
    });
}

void Cm108PttController::connect()
{
    enqueue_([this]() { connectImpl_(); });
}

void Cm108PttController::disconnect()
{
    enqueue_([this]() { disconnectImpl_(); });
}

bool Cm108PttController::isConnected()
{
    return connected_.load(std::memory_order_acquire);
}

void Cm108PttController::ptt(bool state)
{
    enqueue_([this, state]() { pttImpl_(state); });
}

int Cm108PttController::getRigResponseTimeMicroseconds()
{
    return rigResponseTime_.load(std::memory_order_relaxed);
}

Cm108PttController::Problem Cm108PttController::lastProblem() const
{
    return lastProblem_.load(std::memory_order_acquire);
}

void Cm108PttController::reportError_(Problem problem, std::string const& error)
{
    // (Before raising the event, for its handlers to see.)
    lastProblem_.store(problem, std::memory_order_release);
    onRigError(this, error);
}

bool Cm108PttController::findDevice_(std::string& path, std::string& error, Problem& problem)
{
    std::vector<HidDeviceInfo> devices = FindDevices(*provider_);

    if (!devicePath_.empty())
    {
        for (auto const& dev : devices)
        {
            if (dev.path == devicePath_)
            {
                path = dev.path;
                return true;
            }
        }
    }

    // Not where it was (or no device was chosen): the one with the same IDs,
    // or (with none chosen) the only one, if there's no doubt which.
    bool anyDevice = devicePath_.empty() && vendorId_ == 0 && productId_ == 0;
    std::vector<HidDeviceInfo> candidates;
    for (auto const& dev : devices)
    {
        if (anyDevice || (dev.vendorId == vendorId_ && dev.productId == productId_))
        {
            candidates.push_back(dev);
        }
    }

    if (candidates.size() == 1)
    {
        path = candidates[0].path;
        if (!devicePath_.empty())
        {
            log_info("CM108 device %s not found; using %s, which has the same vendor and product ID", devicePath_.c_str(), path.c_str());
        }
        return true;
    }

    // (Shown after "Couldn't key the radio through the CM108 sound
    // interface: ", hence "it".)
    if (candidates.empty())
    {
        problem = Problem::NotFound;
        error = "it wasn't found. Please check that it's plugged in.";
    }
    else
    {
        problem = Problem::Ambiguous;
        error = "more than one was found, and it's not clear which to use. Please choose one in Settings->Edit Settings.";
    }
    return false;
}

bool Cm108PttController::writePtt_(bool state, std::string& error)
{
    auto start = std::chrono::steady_clock::now();
    bool ok = device_->writeReport(PttReport(gpio_, state), error);
    auto elapsed = (int)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
    rigResponseTime_.store(std::max(rigResponseTime_.load(std::memory_order_relaxed), elapsed), std::memory_order_relaxed);
    return ok;
}

void Cm108PttController::connectImpl_()
{
    if (device_ != nullptr)
    {
        // Already connected.
        return;
    }

    std::string path;
    std::string error;
    Problem problem = Problem::None;
    if (!findDevice_(path, error, problem))
    {
        reportError_(problem, error);
        return;
    }

    HidOpenError openError;
    std::unique_ptr<IHidDevice> device = provider_->open(path, openError);
    if (device == nullptr)
    {
        reportError_(openError.accessDenied ? Problem::AccessDenied : Problem::CannotOpen,
                     "could not open " + path + ": " + openError.message);
        return;
    }
    device_ = std::move(device);

    // Start off receiving. (This also shows whether the device takes the
    // report at all.)
    if (!writePtt_(false, error))
    {
        device_.reset();
        reportError_(Problem::CannotWrite, "could not set PTT through " + path + ": " + error);
        return;
    }

    log_info("Using CM108 device %s (GPIO%d) for PTT", path.c_str(), gpio_);
    keyed_ = false;
    reportedWriteError_ = false;
    connected_.store(true, std::memory_order_release);
    onRigConnected(this);
    onPttChange(this, false);
}

void Cm108PttController::disconnectImpl_()
{
    if (device_ == nullptr)
    {
        return;
    }

    if (keyed_)
    {
        std::string error;
        if (!writePtt_(false, error))
        {
            log_warn("Could not unkey the radio through the CM108 device: %s", error.c_str());
        }
        keyed_ = false;
    }

    device_.reset();
    connected_.store(false, std::memory_order_release);
    onRigDisconnected(this);
}

void Cm108PttController::pttImpl_(bool state)
{
    if (device_ == nullptr)
    {
        return;
    }

    std::string error;
    if (!writePtt_(state, error))
    {
        // (Once, rather than for every try while it's unplugged.)
        if (!reportedWriteError_)
        {
            reportedWriteError_ = true;
            reportError_(Problem::CannotWrite, std::string("could not ") + (state ? "key" : "unkey") + " the radio: " + error);
        }
        return;
    }

    reportedWriteError_ = false;
    keyed_ = state;
    onPttChange(this, state);
}
