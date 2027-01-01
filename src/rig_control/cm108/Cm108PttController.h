//=========================================================================
// Name:            Cm108PttController.h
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

#ifndef CM108_PTT_CONTROLLER_H
#define CM108_PTT_CONTROLLER_H

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "ThreadedObject.h"
#include "../IRigPttController.h"
#include "HidDevices.h"

// The C-Media CM108 family of USB sound chips (and some others made to work
// the same way) have GPIO pins, set through the chip's HID interface, that
// radio interfaces wire to the radio's PTT line: the pin is set high to
// transmit. This works as Hamlib's and Direwolf's CM108 PTT do, so the same
// interfaces and settings (GPIO3 by default) apply.
class Cm108PttController : public ThreadedObject, virtual public IRigPttController
{
public:
    static constexpr int MIN_GPIO = 1;
    static constexpr int MAX_GPIO = 8;
    static constexpr int DEFAULT_GPIO = 3;

    // Whether a device with this USB vendor and product ID is one that can
    // key a radio this way (the same ones as for Direwolf).
    static bool IsSupportedDevice(uint16_t vendorId, uint16_t productId);

    // The provider's devices that can, for choosing from.
    static std::vector<HidDeviceInfo> FindDevices(IHidDeviceProvider& provider);

    // The output report that sets the given GPIO pin (MIN_GPIO to MAX_GPIO)
    // for transmitting or receiving. The other pins are left alone.
    static std::vector<uint8_t> PttReport(int gpio, bool transmit);

    // The device is the one at devicePath if there's one there; otherwise
    // the only one with the same vendor and product ID (as when it's been
    // plugged in somewhere else, and the operating system has given it a
    // different path); otherwise, if devicePath is empty, the only supported
    // device there is.
    Cm108PttController(std::string devicePath, uint16_t vendorId, uint16_t productId, int gpio,
        std::shared_ptr<IHidDeviceProvider> provider = CreateSystemHidDeviceProvider());
    ~Cm108PttController() override;

    Cm108PttController(Cm108PttController const&) = delete;
    Cm108PttController& operator=(Cm108PttController const&) = delete;

    void connect() override;
    void disconnect() override;
    bool isConnected() override;

    void ptt(bool state) override;
    int getRigResponseTimeMicroseconds() override;

    // Stops raising events, for an application that's letting go of this
    // controller (see SerialPortRigController::stopReporting()).
    void stopReporting();

    // What the last onRigError was about, for its handler to choose what to
    // suggest by. (Its message includes the operating system's, which is in
    // the user's language.)
    enum class Problem
    {
        None,
        NotFound,      // No device at its path or with its ID.
        Ambiguous,     // More than one with its ID, and none at its path.
        CannotOpen,    // Found, but couldn't be opened.
        AccessDenied,  // Found, but the operating system refused access.
        CannotWrite    // Opened, but the report couldn't be sent.
    };
    Problem lastProblem() const;

private:
    std::string devicePath_;
    uint16_t vendorId_;
    uint16_t productId_;
    int gpio_;
    std::shared_ptr<IHidDeviceProvider> provider_;

    // Only used on the controller's thread.
    std::unique_ptr<IHidDevice> device_;
    bool keyed_;
    bool reportedWriteError_;

    std::atomic<bool> connected_;
    std::atomic<int> rigResponseTime_;
    std::atomic<Problem> lastProblem_;

    void connectImpl_();
    void disconnectImpl_();
    void pttImpl_(bool state);

    bool writePtt_(bool state, std::string& error);
    bool findDevice_(std::string& path, std::string& error, Problem& problem);
    void reportError_(Problem problem, std::string const& error);
};

#endif // CM108_PTT_CONTROLLER_H
