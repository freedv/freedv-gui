"""CM108 sound interfaces for FreeDV to key the radio through during tests
(Linux only).

On Linux, FreeDV finds these through /sys/class/hidraw and writes to
/dev/hidrawN. With $FREEDV_TEST_HIDRAW_ROOT set, it looks in stand-ins for
those under that folder instead. Each stand-in /dev/hidrawN is a FIFO, which
this reads FreeDV's reports from as they're sent.

    with Cm108Devices() as devices:
        radio = devices.add()
        with freedvtest.start(settings={"/Rig/CM108PTTDevicePath": radio.path, ...}, env=devices.env) as app:
            ...
            assert radio.pin(3)
"""

import os
import shutil
import sys
import tempfile
import threading
import time

CMEDIA_VID = 0x0D8C
CM108AH_PID = 0x013C
REPORT_SIZE = 5


class Cm108Device:
    def __init__(self, root, name, vendor_id, product_id, product, uniq=""):
        self.name = name
        self.vendor_id = vendor_id
        self.product_id = product_id
        self.product = product
        self.path = os.path.join(root, "dev", name)
        self._sysfs = os.path.join(root, "sys", "class", "hidraw", name)
        os.makedirs(os.path.join(self._sysfs, "device"))
        with open(os.path.join(self._sysfs, "device", "uevent"), "w") as f:
            f.write("DRIVER=hid-generic\n")
            f.write("HID_ID=0003:%08X:%08X\n" % (vendor_id, product_id))
            f.write("HID_NAME=%s\n" % product)
            f.write("HID_PHYS=usb-0000:00:14.0-1/input3\n")
            f.write("HID_UNIQ=%s\n" % uniq)
        os.mkfifo(self.path)

        # Opened for writing as well as reading, so that there's always a
        # reader (FreeDV's open doesn't wait for one) and FreeDV closing it
        # isn't the end of it.
        self._fd = os.open(self.path, os.O_RDWR | os.O_NONBLOCK)
        self._lock = threading.Lock()
        self._reports = []
        self._closed = False
        self._thread = threading.Thread(target=self._read, daemon=True)
        self._thread.start()

    def _read(self):
        pending = b""
        while not self._closed:
            try:
                data = os.read(self._fd, 4096)
            except BlockingIOError:
                time.sleep(0.01)
                continue
            except OSError:
                return
            pending += data
            with self._lock:
                while len(pending) >= REPORT_SIZE:
                    self._reports.append(pending[:REPORT_SIZE])
                    pending = pending[REPORT_SIZE:]

    def close(self):
        self._closed = True
        self._thread.join()
        os.close(self._fd)

    def reports(self):
        """Every report FreeDV has sent, oldest first, as bytes."""
        with self._lock:
            return list(self._reports)

    def pin_history(self, gpio):
        """The levels FreeDV has set the given pin (1 to 8) to, oldest first,
        from the reports that set it."""
        mask = 1 << (gpio - 1)
        return [bool(report[2] & mask) for report in self.reports() if report[3] & mask]

    def pin(self, gpio):
        """The given pin's level as FreeDV last set it (low if it never has)."""
        history = self.pin_history(gpio)
        return history[-1] if history else False

    def deny_access(self):
        """As if a udev rule didn't give the user access. (Root has access
        anyway: see can_deny_access().)"""
        os.chmod(self.path, 0)


def can_deny_access():
    """Whether Cm108Device.deny_access() keeps FreeDV out, which it doesn't
    when the tests run as root."""
    return os.geteuid() != 0


class Cm108Devices:
    """A folder of stand-in hidraw devices. Use its env with freedvtest.start()."""

    def __init__(self):
        if not sys.platform.startswith("linux"):
            raise RuntimeError("CM108 stand-ins only work on Linux")
        self.root = tempfile.mkdtemp(prefix="freedvtest-hidraw-")
        os.makedirs(os.path.join(self.root, "sys", "class", "hidraw"))
        os.makedirs(os.path.join(self.root, "dev"))
        self.env = {"FREEDV_TEST_HIDRAW_ROOT": self.root}
        self._devices = []
        self._next = 0

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc_value, traceback):
        for device in self._devices:
            device.close()
        shutil.rmtree(self.root, ignore_errors=True)

    def add(self, vendor_id=CMEDIA_VID, product_id=CM108AH_PID, product="C-Media Electronics Inc. USB PnP Sound Device",
            name=None):
        """Plugs in another one (by default, a CM108AH) as /dev/hidrawN."""
        if name is None:
            name = "hidraw%d" % self._next
        self._next = max(self._next, int(name[len("hidraw"):]) + 1)
        device = Cm108Device(self.root, name, vendor_id, product_id, product)
        self._devices.append(device)
        return device

    def add_other(self, name=None):
        """Plugs in something that isn't a CM108 (a keyboard)."""
        return self.add(0x046D, 0xC52B, "Logitech USB Receiver", name)
