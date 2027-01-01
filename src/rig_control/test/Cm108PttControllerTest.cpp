//=========================================================================
// Name:            Cm108PttControllerTest.cpp
// Purpose:         Tests keying a radio through a CM108 sound interface.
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

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#if defined(__linux__)
#include <sys/stat.h>
#include <unistd.h>
#endif // defined(__linux__)

#include "../cm108/Cm108PttController.h"
#include "util/logging/ulog.h"
#include "../../test/UnitTestCommon.h"

using namespace std::chrono_literals;

// The controller's given a stand-in for the operating system's HID devices,
// which keeps the reports sent to each. (On Linux, the hidraw provider is
// also tried out against stand-ins for /sys/class/hidraw and /dev.)

namespace {

constexpr auto TIMEOUT = 5s;

// Long enough for anything queued on the controller's thread to have run.
constexpr auto SETTLE = 100ms;

using Report = std::vector<uint8_t>;

const Report RX_GPIO3 = { 0x00, 0x00, 0x00, 0x04, 0x00 };
const Report TX_GPIO3 = { 0x00, 0x00, 0x04, 0x04, 0x00 };

HidDeviceInfo Device(std::string path, uint16_t vendorId, uint16_t productId, std::string product = "USB Audio Device")
{
    HidDeviceInfo info;
    info.path = std::move(path);
    info.vendorId = vendorId;
    info.productId = productId;
    info.product = std::move(product);
    return info;
}

const HidDeviceInfo CM108AH = Device("hid:cm108ah", 0x0D8C, 0x013C, "USB PnP Sound Device");
const HidDeviceInfo KEYBOARD = Device("hid:keyboard", 0x046D, 0xC52B, "USB Receiver");

class FakeHidDevices : public IHidDeviceProvider
{
public:
    std::mutex mtx;
    std::vector<HidDeviceInfo> devices;
    std::map<std::string, std::vector<Report>> reports;
    std::set<std::string> refuseToOpen; // As without permission.
    std::set<std::string> failToOpen;   // For any other reason.
    bool failWrites = false;
    std::chrono::microseconds writeDelay{0};
    int numOpen = 0;
    int numOpened = 0;

    explicit FakeHidDevices(std::vector<HidDeviceInfo> devs) : devices(std::move(devs)) {}

    std::vector<HidDeviceInfo> enumerate() override
    {
        std::unique_lock<std::mutex> lk(mtx);
        return devices;
    }

    std::unique_ptr<IHidDevice> open(std::string const& path, HidOpenError& error) override
    {
        std::unique_lock<std::mutex> lk(mtx);
        if (refuseToOpen.count(path) > 0)
        {
            error.message = "Permission denied";
            error.accessDenied = true;
            return nullptr;
        }
        if (failToOpen.count(path) > 0)
        {
            error.message = "Input/output error";
            return nullptr;
        }
        numOpen++;
        numOpened++;
        return std::make_unique<Opened>(*this, path);
    }

    std::vector<Report> reportsTo(std::string const& path)
    {
        std::unique_lock<std::mutex> lk(mtx);
        return reports[path];
    }

    void setFailWrites(bool fail)
    {
        std::unique_lock<std::mutex> lk(mtx);
        failWrites = fail;
    }

private:
    class Opened : public IHidDevice
    {
    public:
        Opened(FakeHidDevices& owner, std::string path) : owner_(owner), path_(std::move(path)) {}
        ~Opened() override
        {
            std::unique_lock<std::mutex> lk(owner_.mtx);
            owner_.numOpen--;
        }

        bool writeReport(Report const& report, std::string& error) override
        {
            std::chrono::microseconds delay;
            {
                std::unique_lock<std::mutex> lk(owner_.mtx);
                delay = owner_.writeDelay;
            }
            std::this_thread::sleep_for(delay);

            std::unique_lock<std::mutex> lk(owner_.mtx);
            if (owner_.failWrites)
            {
                error = "No such device";
                return false;
            }
            owner_.reports[path_].push_back(report);
            return true;
        }

    private:
        FakeHidDevices& owner_;
        std::string path_;
    };
};

// Records the events raised by a controller. These are raised from the
// controller's own thread, so tests have to wait for them to show up.
struct Events
{
    std::mutex mtx;
    std::condition_variable cv;
    int numConnects = 0;
    int numDisconnects = 0;
    std::vector<std::string> errors;
    std::vector<bool> pttChanges;

    void listenTo(Cm108PttController& controller)
    {
        controller.onRigConnected += [this](IRigController*) {
            record_([this]() { numConnects++; });
        };
        controller.onRigDisconnected += [this](IRigController*) {
            record_([this]() { numDisconnects++; });
        };
        controller.onRigError += [this](IRigController*, std::string const& err) {
            record_([&]() { errors.push_back(err); });
        };
        controller.onPttChange += [this](IRigPttController*, bool state) {
            record_([&]() { pttChanges.push_back(state); });
        };
    }

    bool waitFor(std::function<bool()> const& condition)
    {
        std::unique_lock<std::mutex> lk(mtx);
        return cv.wait_for(lk, TIMEOUT, condition);
    }

    bool connected() { return waitFor([this]() { return numConnects > 0 || !errors.empty(); }) && numConnects == 1 && errorsAre(0); }
    bool errored() { return waitFor([this]() { return !errors.empty() || numConnects > 0; }) && numConnects == 0 && errorsAre(1); }

    bool pttChangesAre(std::vector<bool> const& expected)
    {
        bool result = waitFor([&]() { return pttChanges.size() >= expected.size(); });
        std::unique_lock<std::mutex> lk(mtx);
        if (!result || pttChanges != expected)
        {
            std::cout << "[PTT changes were";
            for (bool state : pttChanges) std::cout << " " << state;
            std::cout << "; expected";
            for (bool state : expected) std::cout << " " << state;
            std::cout << "] ";
            return false;
        }
        return true;
    }

    bool errorsAre(size_t expected)
    {
        if (errors.size() != expected)
        {
            std::cout << "[" << errors.size() << " errors; expected " << expected;
            for (auto const& err : errors) std::cout << "; \"" << err << "\"";
            std::cout << "] ";
            return false;
        }
        return true;
    }

private:
    void record_(std::function<void()> const& fn)
    {
        {
            std::unique_lock<std::mutex> lk(mtx);
            fn();
        }
        cv.notify_all();
    }
};

bool ReportsAre(FakeHidDevices& hid, std::string const& path, std::vector<Report> const& expected)
{
    auto got = hid.reportsTo(path);
    if (got != expected)
    {
        std::cout << "[reports to " << path << " were";
        for (auto const& report : got)
        {
            std::cout << " {";
            for (auto b : report) std::cout << " " << (int)b;
            std::cout << " }";
        }
        std::cout << "; expected " << expected.size() << " different] ";
        return false;
    }
    return true;
}

bool ProblemIs(Cm108PttController& controller, Cm108PttController::Problem expected)
{
    auto problem = controller.lastProblem();
    if (problem != expected)
    {
        std::cout << "[problem was " << (int)problem << "; expected " << (int)expected << "] ";
        return false;
    }
    return true;
}

// A controller with a fake set of devices, listened to.
struct Setup
{
    std::shared_ptr<FakeHidDevices> hid;
    Events events;
    std::unique_ptr<Cm108PttController> controller;

    Setup(std::vector<HidDeviceInfo> devices, std::string path, uint16_t vid, uint16_t pid, int gpio = Cm108PttController::DEFAULT_GPIO)
        : hid(std::make_shared<FakeHidDevices>(std::move(devices)))
        , controller(std::make_unique<Cm108PttController>(std::move(path), vid, pid, gpio, hid))
    {
        events.listenTo(*controller);
    }

    // Lets everything queued so far run.
    void settle() { std::this_thread::sleep_for(SETTLE); }
};

bool recognisesSupportedDevices()
{
    bool ok = true;
    for (auto [vid, pid] : std::vector<std::pair<uint16_t, uint16_t>>{
             {0x0D8C, 0x0008}, {0x0D8C, 0x000C}, {0x0D8C, 0x000F}, {0x0D8C, 0x0012}, {0x0D8C, 0x0013},
             {0x0D8C, 0x0139}, {0x0D8C, 0x013A}, {0x0D8C, 0x013C},
             {0x0C76, 0x1605}, {0x0C76, 0x1607}, {0x0C76, 0x160B}, {0x1209, 0x7388}})
    {
        if (!Cm108PttController::IsSupportedDevice(vid, pid))
        {
            std::cout << "[" << std::hex << vid << ":" << pid << std::dec << " not recognised] ";
            ok = false;
        }
    }
    for (auto [vid, pid] : std::vector<std::pair<uint16_t, uint16_t>>{
             {0x0D8C, 0x0007}, {0x0D8C, 0x0010}, {0x0D8C, 0x0014}, {0x0D8C, 0x013B},
             {0x0C76, 0x1606}, {0x1209, 0x7389}, {0x046D, 0xC52B}, {0, 0}})
    {
        if (Cm108PttController::IsSupportedDevice(vid, pid))
        {
            std::cout << "[" << std::hex << vid << ":" << pid << std::dec << " wrongly recognised] ";
            ok = false;
        }
    }
    return ok;
}

bool buildsReports()
{
    bool ok = true;
    auto check = [&](int gpio, bool tx, Report const& expected) {
        if (Cm108PttController::PttReport(gpio, tx) != expected)
        {
            std::cout << "[wrong report for GPIO" << gpio << (tx ? " TX" : " RX") << "] ";
            ok = false;
        }
    };
    check(3, false, RX_GPIO3);
    check(3, true, TX_GPIO3);
    check(1, true, { 0x00, 0x00, 0x01, 0x01, 0x00 });
    check(1, false, { 0x00, 0x00, 0x00, 0x01, 0x00 });
    check(4, true, { 0x00, 0x00, 0x08, 0x08, 0x00 });
    check(8, true, { 0x00, 0x00, 0x80, 0x80, 0x00 });

    // Out of range: the nearest pin there is, never a shift too far.
    check(0, true, { 0x00, 0x00, 0x01, 0x01, 0x00 });
    check(9, true, { 0x00, 0x00, 0x80, 0x80, 0x00 });
    return ok;
}

bool findsOnlySupportedDevices()
{
    // (Listed twice, as hidapi on macOS lists a device with two HID
    // collections: it's still one device.)
    FakeHidDevices hid({ KEYBOARD, CM108AH, Device("", 0x0D8C, 0x013C), Device("hid:aioc", 0x1209, 0x7388), CM108AH });
    auto found = Cm108PttController::FindDevices(hid);
    if (found.size() != 2 || found[0].path != CM108AH.path || found[1].path != "hid:aioc")
    {
        std::cout << "[found " << found.size() << " devices] ";
        return false;
    }
    return true;
}

bool connectsWithPttOff()
{
    Setup s({ KEYBOARD, CM108AH }, CM108AH.path, CM108AH.vendorId, CM108AH.productId);
    s.controller->connect();
    if (!s.events.connected()) return false;
    if (!s.events.pttChangesAre({ false })) return false;
    if (!s.controller->isConnected())
    {
        std::cout << "[not connected] ";
        return false;
    }
    return ReportsAre(*s.hid, CM108AH.path, { RX_GPIO3 });
}

bool keysAndUnkeys()
{
    Setup s({ CM108AH }, CM108AH.path, CM108AH.vendorId, CM108AH.productId);
    s.controller->connect();
    s.controller->ptt(true);
    s.controller->ptt(false);
    if (!s.events.pttChangesAre({ false, true, false })) return false;
    return ReportsAre(*s.hid, CM108AH.path, { RX_GPIO3, TX_GPIO3, RX_GPIO3 }) && s.events.errorsAre(0);
}

bool usesChosenGpio()
{
    Setup s({ CM108AH }, CM108AH.path, CM108AH.vendorId, CM108AH.productId, 1);
    s.controller->connect();
    s.controller->ptt(true);
    if (!s.events.pttChangesAre({ false, true })) return false;
    return ReportsAre(*s.hid, CM108AH.path, {
        { 0x00, 0x00, 0x00, 0x01, 0x00 },
        { 0x00, 0x00, 0x01, 0x01, 0x00 } });
}

bool findsDeviceThatHasMoved()
{
    // As when it's been plugged into another USB port.
    auto moved = CM108AH;
    moved.path = "hid:elsewhere";
    Setup s({ KEYBOARD, moved }, CM108AH.path, CM108AH.vendorId, CM108AH.productId);
    s.controller->connect();
    if (!s.events.connected()) return false;
    return ReportsAre(*s.hid, moved.path, { RX_GPIO3 });
}

bool doesNotGuessBetweenMovedDevices()
{
    auto one = CM108AH;
    one.path = "hid:one";
    auto two = CM108AH;
    two.path = "hid:two";
    Setup s({ one, two }, CM108AH.path, CM108AH.vendorId, CM108AH.productId);
    s.controller->connect();
    if (!s.events.errored()) return false;
    if (s.hid->numOpened != 0 || s.controller->isConnected())
    {
        std::cout << "[a device was opened] ";
        return false;
    }
    return true;
}

bool prefersChosenDeviceOverOthersLikeIt()
{
    auto other = CM108AH;
    other.path = "hid:other";
    Setup s({ other, CM108AH }, CM108AH.path, CM108AH.vendorId, CM108AH.productId);
    s.controller->connect();
    if (!s.events.connected()) return false;
    return ReportsAre(*s.hid, CM108AH.path, { RX_GPIO3 }) && ReportsAre(*s.hid, other.path, {});
}

bool usesOnlyDeviceWhenNoneChosen()
{
    Setup s({ KEYBOARD, CM108AH, CM108AH }, "", 0, 0);
    s.controller->connect();
    if (!s.events.connected()) return false;
    return ReportsAre(*s.hid, CM108AH.path, { RX_GPIO3 });
}

bool doesNotGuessWhenNoneChosen()
{
    Setup s({ CM108AH, Device("hid:aioc", 0x1209, 0x7388) }, "", 0, 0);
    s.controller->connect();
    return s.events.errored() && s.hid->numOpened == 0 && ProblemIs(*s.controller, Cm108PttController::Problem::Ambiguous);
}

bool doesNotUseOtherKindOfDevice()
{
    // Chosen, then unplugged; another kind is there.
    Setup s({ KEYBOARD, Device("hid:aioc", 0x1209, 0x7388) }, CM108AH.path, CM108AH.vendorId, CM108AH.productId);
    s.controller->connect();
    return s.events.errored() && s.hid->numOpened == 0 && ProblemIs(*s.controller, Cm108PttController::Problem::NotFound);
}

bool doesNotUseUnsupportedDeviceAtChosenPath()
{
    Setup s({ KEYBOARD }, KEYBOARD.path, KEYBOARD.vendorId, KEYBOARD.productId);
    s.controller->connect();
    return s.events.errored() && s.hid->numOpened == 0 && ProblemIs(*s.controller, Cm108PttController::Problem::NotFound);
}

bool reportsDeviceThatCannotBeOpened()
{
    Setup s({ CM108AH }, CM108AH.path, CM108AH.vendorId, CM108AH.productId);
    if (!ProblemIs(*s.controller, Cm108PttController::Problem::None)) return false;
    s.hid->refuseToOpen.insert(CM108AH.path);
    s.controller->connect();
    if (!s.events.errored()) return false;
    std::unique_lock<std::mutex> lk(s.events.mtx);
    if (s.events.errors[0].find("Permission denied") == std::string::npos)
    {
        std::cout << "[error was \"" << s.events.errors[0] << "\"] ";
        return false;
    }
    return !s.controller->isConnected() && ProblemIs(*s.controller, Cm108PttController::Problem::AccessDenied);
}

bool reportsDeviceThatFailsToOpen()
{
    // (Not for want of permission, so there's nothing to suggest about it.)
    Setup s({ CM108AH }, CM108AH.path, CM108AH.vendorId, CM108AH.productId);
    s.hid->failToOpen.insert(CM108AH.path);
    s.controller->connect();
    return s.events.errored() && !s.controller->isConnected() &&
           ProblemIs(*s.controller, Cm108PttController::Problem::CannotOpen);
}

bool reportsDeviceThatTakesNoReports()
{
    Setup s({ CM108AH }, CM108AH.path, CM108AH.vendorId, CM108AH.productId);
    s.hid->setFailWrites(true);
    s.controller->connect();
    if (!s.events.errored()) return false;
    s.settle();
    if (s.controller->isConnected() || s.hid->numOpen != 0)
    {
        std::cout << "[left open] ";
        return false;
    }
    return ProblemIs(*s.controller, Cm108PttController::Problem::CannotWrite);
}

bool reportsWriteErrorsOnce()
{
    Setup s({ CM108AH }, CM108AH.path, CM108AH.vendorId, CM108AH.productId);
    s.controller->connect();
    if (!s.events.connected()) return false;

    // As if unplugged.
    s.hid->setFailWrites(true);
    s.controller->ptt(true);
    s.controller->ptt(true);
    s.controller->ptt(false);
    s.settle();
    {
        std::unique_lock<std::mutex> lk(s.events.mtx);
        if (!s.events.errorsAre(1)) return false;
    }

    // Working again, so a later failure is reported again.
    s.hid->setFailWrites(false);
    s.controller->ptt(true);
    if (!s.events.pttChangesAre({ false, true })) return false;
    s.hid->setFailWrites(true);
    s.controller->ptt(false);
    return s.events.waitFor([&]() { return s.events.errors.size() == 2; });
}

bool ignoresPttWhenNotConnected()
{
    Setup s({ CM108AH }, CM108AH.path, CM108AH.vendorId, CM108AH.productId);
    s.controller->ptt(true);
    s.settle();
    std::unique_lock<std::mutex> lk(s.events.mtx);
    return s.events.pttChanges.empty() && s.hid->reportsTo(CM108AH.path).empty();
}

bool unkeysOnDisconnect()
{
    Setup s({ CM108AH }, CM108AH.path, CM108AH.vendorId, CM108AH.productId);
    s.controller->connect();
    s.controller->ptt(true);
    s.controller->disconnect();
    if (!s.events.waitFor([&]() { return s.events.numDisconnects == 1; })) return false;
    if (s.controller->isConnected() || s.hid->numOpen != 0)
    {
        std::cout << "[still open] ";
        return false;
    }
    return ReportsAre(*s.hid, CM108AH.path, { RX_GPIO3, TX_GPIO3, RX_GPIO3 });
}

bool disconnectWhileReceivingSendsNothing()
{
    Setup s({ CM108AH }, CM108AH.path, CM108AH.vendorId, CM108AH.productId);
    s.controller->connect();
    s.controller->disconnect();
    if (!s.events.waitFor([&]() { return s.events.numDisconnects == 1; })) return false;
    return ReportsAre(*s.hid, CM108AH.path, { RX_GPIO3 });
}

bool disconnectWithoutConnectingIsHarmless()
{
    Setup s({ CM108AH }, CM108AH.path, CM108AH.vendorId, CM108AH.productId);
    s.controller->disconnect();
    s.settle();
    std::unique_lock<std::mutex> lk(s.events.mtx);
    return s.events.numDisconnects == 0 && s.events.errorsAre(0);
}

bool reconnects()
{
    Setup s({ CM108AH }, CM108AH.path, CM108AH.vendorId, CM108AH.productId);
    s.controller->connect();
    s.controller->disconnect();
    s.controller->connect();
    s.controller->ptt(true);
    if (!s.events.pttChangesAre({ false, false, true })) return false;
    return s.hid->numOpened == 2 && s.hid->numOpen == 1 && s.events.numConnects == 2;
}

bool secondConnectLeavesFirstAlone()
{
    Setup s({ CM108AH }, CM108AH.path, CM108AH.vendorId, CM108AH.productId);
    s.controller->connect();
    s.controller->ptt(true);
    s.controller->connect();
    s.settle();
    std::unique_lock<std::mutex> lk(s.events.mtx);
    if (s.hid->numOpened != 1 || s.events.numConnects != 1)
    {
        std::cout << "[opened " << s.hid->numOpened << " times] ";
        return false;
    }
    return ReportsAre(*s.hid, CM108AH.path, { RX_GPIO3, TX_GPIO3 });
}

bool unkeysWhenDestroyed()
{
    Setup s({ CM108AH }, CM108AH.path, CM108AH.vendorId, CM108AH.productId);
    s.controller->connect();
    s.controller->ptt(true);
    if (!s.events.pttChangesAre({ false, true })) return false;
    s.controller.reset();

    if (s.hid->numOpen != 0)
    {
        std::cout << "[left open] ";
        return false;
    }
    // Nothing's reported to an application that's let go of it.
    std::unique_lock<std::mutex> lk(s.events.mtx);
    if (s.events.numDisconnects != 0 || s.events.pttChanges.size() != 2)
    {
        std::cout << "[events raised while being destroyed] ";
        return false;
    }
    return ReportsAre(*s.hid, CM108AH.path, { RX_GPIO3, TX_GPIO3, RX_GPIO3 });
}

bool recordsResponseTime()
{
    Setup s({ CM108AH }, CM108AH.path, CM108AH.vendorId, CM108AH.productId);
    if (s.controller->getRigResponseTimeMicroseconds() != 0) return false;
    {
        std::unique_lock<std::mutex> lk(s.hid->mtx);
        s.hid->writeDelay = 5ms;
    }
    s.controller->connect();
    s.controller->ptt(true);
    if (!s.events.pttChangesAre({ false, true })) return false;

    // The longest write, which took at least as long as the device did.
    int time = s.controller->getRigResponseTimeMicroseconds();
    if (time < 5000 || time > 5000000)
    {
        std::cout << "[response time was " << time << " us] ";
        return false;
    }
    return true;
}

#if defined(__linux__)

// Stand-ins for /sys/class/hidraw and /dev, with a regular file in place of
// each /dev/hidrawN (so what's written to it can be read back).
struct FakeHidraw
{
    std::filesystem::path root;
    std::filesystem::path sysfs;
    std::filesystem::path dev;

    FakeHidraw()
        : root(unitTestTempPath("cm108-hidraw", ""))
        , sysfs(root / "sys" / "class" / "hidraw")
        , dev(root / "dev")
    {
        std::filesystem::create_directories(sysfs);
        std::filesystem::create_directories(dev);
    }

    ~FakeHidraw()
    {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    }

    void add(std::string const& name, std::string const& uevent)
    {
        std::filesystem::create_directories(sysfs / name / "device");
        std::ofstream(sysfs / name / "device" / "uevent") << uevent;
        std::ofstream(dev / name).flush();
    }

    std::shared_ptr<IHidDeviceProvider> provider()
    {
        return CreateHidrawDeviceProvider(sysfs.string(), dev.string());
    }

    std::string written(std::string const& name)
    {
        std::ifstream file(dev / name, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    }
};

const char* CM108_UEVENT =
    "DRIVER=hid-generic\n"
    "HID_ID=0003:00000D8C:0000013C\n"
    "HID_NAME=C-Media Electronics Inc. USB PnP Sound Device\n"
    "HID_PHYS=usb-0000:00:14.0-1/input3\n"
    "HID_UNIQ=\n"
    "MODALIAS=hid:b0003g0001v00000D8Cp0000013C\n";

bool hidrawFindsDevices()
{
    FakeHidraw fake;
    fake.add("hidraw0", "HID_ID=0003:0000046D:0000C52B\nHID_NAME=Logitech USB Receiver\nHID_UNIQ=\n");
    fake.add("hidraw10", "HID_ID=0003:00001209:00007388\nHID_NAME=AIOC\nHID_UNIQ=1234\n");
    fake.add("hidraw2", CM108_UEVENT);
    fake.add("hidraw3", "DRIVER=hid-generic\n"); // Nothing to go by
    std::filesystem::create_directories(fake.sysfs / "unrelated");

    auto provider = fake.provider();
    auto all = provider->enumerate();
    if (all.size() != 3)
    {
        std::cout << "[" << all.size() << " devices] ";
        return false;
    }
    if (all[0].path != (fake.dev / "hidraw0").string() || all[1].path != (fake.dev / "hidraw2").string() ||
        all[2].path != (fake.dev / "hidraw10").string())
    {
        std::cout << "[wrong paths or order: " << all[0].path << ", " << all[1].path << ", " << all[2].path << "] ";
        return false;
    }
    if (all[1].vendorId != 0x0D8C || all[1].productId != 0x013C ||
        all[1].product != "C-Media Electronics Inc. USB PnP Sound Device" || all[2].serialNumber != "1234")
    {
        std::cout << "[wrong details] ";
        return false;
    }

    auto supported = Cm108PttController::FindDevices(*provider);
    return supported.size() == 2 && supported[0].path == all[1].path && supported[1].path == all[2].path;
}

bool hidrawFindsNothingWithoutDriver()
{
    auto provider = CreateHidrawDeviceProvider("/nonexistent/sys/class/hidraw", "/nonexistent/dev");
    return provider->enumerate().empty();
}

bool hidrawKeysRadio()
{
    FakeHidraw fake;
    fake.add("hidraw2", CM108_UEVENT);
    Events events;
    {
        Cm108PttController controller((fake.dev / "hidraw2").string(), 0x0D8C, 0x013C, 3, fake.provider());
        events.listenTo(controller);
        controller.connect();
        controller.ptt(true);
        if (!events.pttChangesAre({ false, true })) return false;
    }

    std::string expected;
    for (auto const& report : { RX_GPIO3, TX_GPIO3, RX_GPIO3 })
    {
        expected.append(report.begin(), report.end());
    }
    if (fake.written("hidraw2") != expected)
    {
        std::cout << "[" << fake.written("hidraw2").size() << " bytes written] ";
        return false;
    }
    return true;
}

bool hidrawReportsPermissionProblem()
{
    if (geteuid() == 0)
    {
        // Root can open it anyway.
        std::cout << "(skipped as root) ";
        return true;
    }

    FakeHidraw fake;
    fake.add("hidraw2", CM108_UEVENT);
    chmod((fake.dev / "hidraw2").c_str(), 0);

    Events events;
    Cm108PttController controller((fake.dev / "hidraw2").string(), 0x0D8C, 0x013C, 3, fake.provider());
    events.listenTo(controller);
    controller.connect();
    if (!events.errored()) return false;
    std::unique_lock<std::mutex> lk(events.mtx);
    if (events.errors[0].find("Permission denied") == std::string::npos)
    {
        std::cout << "[error was \"" << events.errors[0] << "\"] ";
        return false;
    }
    lk.unlock();
    return ProblemIs(controller, Cm108PttController::Problem::AccessDenied);
}

bool hidrawReportsOtherOpenProblem()
{
    // Listed in sysfs, but with no /dev node (as briefly while it's being
    // plugged in or out): not a permission problem.
    FakeHidraw fake;
    fake.add("hidraw2", CM108_UEVENT);
    std::filesystem::remove(fake.dev / "hidraw2");

    Events events;
    Cm108PttController controller((fake.dev / "hidraw2").string(), 0x0D8C, 0x013C, 3, fake.provider());
    events.listenTo(controller);
    controller.connect();
    return events.errored() && ProblemIs(controller, Cm108PttController::Problem::CannotOpen);
}

#endif // defined(__linux__)

}

int main()
{
    ulog_set_quiet(true);

    executeTestCase("recognisesSupportedDevices", recognisesSupportedDevices);
    executeTestCase("buildsReports", buildsReports);
    executeTestCase("findsOnlySupportedDevices", findsOnlySupportedDevices);
    executeTestCase("connectsWithPttOff", connectsWithPttOff);
    executeTestCase("keysAndUnkeys", keysAndUnkeys);
    executeTestCase("usesChosenGpio", usesChosenGpio);
    executeTestCase("findsDeviceThatHasMoved", findsDeviceThatHasMoved);
    executeTestCase("doesNotGuessBetweenMovedDevices", doesNotGuessBetweenMovedDevices);
    executeTestCase("prefersChosenDeviceOverOthersLikeIt", prefersChosenDeviceOverOthersLikeIt);
    executeTestCase("usesOnlyDeviceWhenNoneChosen", usesOnlyDeviceWhenNoneChosen);
    executeTestCase("doesNotGuessWhenNoneChosen", doesNotGuessWhenNoneChosen);
    executeTestCase("doesNotUseOtherKindOfDevice", doesNotUseOtherKindOfDevice);
    executeTestCase("doesNotUseUnsupportedDeviceAtChosenPath", doesNotUseUnsupportedDeviceAtChosenPath);
    executeTestCase("reportsDeviceThatCannotBeOpened", reportsDeviceThatCannotBeOpened);
    executeTestCase("reportsDeviceThatFailsToOpen", reportsDeviceThatFailsToOpen);
    executeTestCase("reportsDeviceThatTakesNoReports", reportsDeviceThatTakesNoReports);
    executeTestCase("reportsWriteErrorsOnce", reportsWriteErrorsOnce);
    executeTestCase("ignoresPttWhenNotConnected", ignoresPttWhenNotConnected);
    executeTestCase("unkeysOnDisconnect", unkeysOnDisconnect);
    executeTestCase("disconnectWhileReceivingSendsNothing", disconnectWhileReceivingSendsNothing);
    executeTestCase("disconnectWithoutConnectingIsHarmless", disconnectWithoutConnectingIsHarmless);
    executeTestCase("reconnects", reconnects);
    executeTestCase("secondConnectLeavesFirstAlone", secondConnectLeavesFirstAlone);
    executeTestCase("unkeysWhenDestroyed", unkeysWhenDestroyed);
    executeTestCase("recordsResponseTime", recordsResponseTime);
#if defined(__linux__)
    executeTestCase("hidrawFindsDevices", hidrawFindsDevices);
    executeTestCase("hidrawFindsNothingWithoutDriver", hidrawFindsNothingWithoutDriver);
    executeTestCase("hidrawKeysRadio", hidrawKeysRadio);
    executeTestCase("hidrawReportsPermissionProblem", hidrawReportsPermissionProblem);
    executeTestCase("hidrawReportsOtherOpenProblem", hidrawReportsOtherOpenProblem);
#endif // defined(__linux__)
    return testResult();
}
