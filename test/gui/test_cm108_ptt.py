#!/usr/bin/env python3
"""Tests FreeDV keying a radio through a GPIO pin of a CM108 sound interface.

Each scenario below launches its own copy (or copies) of FreeDV. With no
arguments all of them are run; otherwise, only those named:

    python3 test_cm108_ptt.py [scenario...]

Run from the build folder (or set FREEDV_BINARY) with a window manager
running, on Linux: see freedvtest/cm108.py for how the sound interfaces are
stood in for. (Elsewhere, the scenarios are skipped.)
"""

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import freedvtest
import freedvtest.audio
from test_main_window import (audio_devices, check, check_equal, quit_and_check_log, settings, start_modem,
                              stop_modem, transmitting, wait_for_transmit)

if sys.platform.startswith("linux"):
    from freedvtest.cm108 import Cm108Devices, can_deny_access

CM108_NAME = "C-Media Electronics Inc. USB PnP Sound Device"

RX_GPIO3 = bytes([0, 0, 0, 4, 0])
TX_GPIO3 = bytes([0, 0, 4, 4, 0])


def cm108_ptt(device, gpio=3, path=None, **extra):
    """Returns settings for FreeDV to key the radio through the given device
    (with any of them overridden by extra)."""
    chosen = dict(Rig__UseCM108PTT=True, Rig__CM108PTTDevicePath=device.path if path is None else path,
                  Rig__CM108PTTVendorId=device.vendor_id, Rig__CM108PTTProductId=device.product_id,
                  Rig__CM108PTTGpio=gpio)
    chosen.update(extra)
    return settings(**chosen)


def wait_for_pin(app, device, level, what, gpio=3, timeout=5):
    try:
        app.wait_until(lambda: device.pin_history(gpio) and device.pin(gpio) == level, timeout)
    except freedvtest.FreeDVError:
        check_equal(device.pin_history(gpio), "ending in %r" % level, what)


def key(app):
    app.click("main.btnPTT")
    wait_for_transmit(app)


def unkey(app):
    app.click("main.btnPTT")
    wait_for_transmit(app, False)


def start_with_error(app):
    """Starts FreeDV, which displays one error message; returns it."""
    app.click("main.btnOnOff")
    app.wait_until(lambda: app.get("main.btnOnOff")["enabled"], description="FreeDV to start")
    app.wait_until(lambda: app.message_boxes(), timeout=10, description="a message to be displayed")
    boxes = app.message_boxes(clear=True)
    check_equal([box["caption"] for box in boxes], ["Error"], "Messages displayed")
    check_equal(app.state()["running"], True, "Running without the sound interface")
    return boxes[0]["message"]


def open_radio_settings(app):
    app.menu("Settings/Edit Settings...")
    app.wait_for_window("settings")
    app.set_value("settings.notebook", "Radio")


def device_labels(app):
    return [item["label"] for item in app.get("settings.cbCm108Device")["items"]]


# ---------------------------------------------------------------------------
# Scenarios
# ---------------------------------------------------------------------------

def test_keying():
    """Keying with GPIO3, the pin most interfaces use."""
    with Cm108Devices() as devices, audio_devices():
        devices.add_other()
        radio = devices.add()
        with freedvtest.start(settings=cm108_ptt(radio), env=devices.env) as app:
            app.wait_for_window("main")
            check_equal(radio.reports(), [], "Reports sent before starting")

            start_modem(app)
            wait_for_pin(app, radio, False, "GPIO3 once started")
            check_equal(radio.reports(), [RX_GPIO3], "Reports sent on starting")

            key(app)
            wait_for_pin(app, radio, True, "GPIO3 while transmitting")
            unkey(app)
            wait_for_pin(app, radio, False, "GPIO3 back on receive")

            # Tune keys the radio like PTT does.
            app.click("main.btnTune")
            wait_for_pin(app, radio, True, "GPIO3 while tuning")
            app.click("main.btnTune")
            wait_for_pin(app, radio, False, "GPIO3 after tuning")

            # Only GPIO3 was touched.
            check(all(report[3] == 4 for report in radio.reports()), "Other pins set: %r" % radio.reports())

            # Stopping and starting again.
            stop_modem(app)
            wait_for_pin(app, radio, False, "GPIO3 after stopping")
            start_modem(app)
            key(app)
            wait_for_pin(app, radio, True, "GPIO3 while transmitting the second time")

            # Closing FreeDV while it's transmitting lets go of the radio.
            check_equal(app.quit(), 0, "FreeDV's exit code")
            # (Its last report may not have been read yet.)
            deadline = time.time() + 2
            while radio.pin(3) and time.time() < deadline:
                time.sleep(0.05)
            check_equal(radio.pin(3), False, "GPIO3 after closing FreeDV while transmitting")


def test_gpio():
    """The other pins."""
    with Cm108Devices() as devices, audio_devices():
        for gpio in (1, 4, 8):
            radio = devices.add()
            with freedvtest.start(settings=cm108_ptt(radio, gpio=gpio), env=devices.env) as app:
                app.wait_for_window("main")
                start_modem(app)
                wait_for_pin(app, radio, False, "GPIO%d once started" % gpio, gpio)
                key(app)
                wait_for_pin(app, radio, True, "GPIO%d while transmitting" % gpio, gpio)
                unkey(app)
                wait_for_pin(app, radio, False, "GPIO%d back on receive" % gpio, gpio)
                stop_modem(app)
                mask = 1 << (gpio - 1)
                check(all(report[3] == mask for report in radio.reports()),
                      "Pins other than GPIO%d set: %r" % (gpio, radio.reports()))
                quit_and_check_log(app)


def test_moved():
    """A sound interface that's been plugged in somewhere else since it was
    chosen: the operating system gives it another name, and FreeDV finds it
    by its kind."""
    with Cm108Devices() as devices, audio_devices():
        radio = devices.add(name="hidraw3")
        config = cm108_ptt(radio, path=os.path.join(devices.root, "dev", "hidraw1"))
        with freedvtest.start(settings=config, env=devices.env) as app:
            app.wait_for_window("main")
            start_modem(app)
            key(app)
            wait_for_pin(app, radio, True, "GPIO3 while transmitting")
            unkey(app)
            wait_for_pin(app, radio, False, "GPIO3 back on receive")
            stop_modem(app)
            quit_and_check_log(app)


def test_errors():
    """Sound interfaces that can't be used. FreeDV says why, and carries on
    without keying the radio."""
    with Cm108Devices() as devices, audio_devices():
        # Not plugged in.
        absent = devices.add()
        config = cm108_ptt(absent, path=os.path.join(devices.root, "dev", "hidraw9"), Rig__CM108PTTProductId=0x0012)
        with freedvtest.start(settings=config, env=devices.env) as app:
            app.wait_for_window("main")
            message = start_with_error(app)
            check(message.startswith("Couldn't key the radio through the CM108 sound interface: it wasn't found."),
                  "Message displayed is %r" % message)
            check("udev rule" not in message, "Message displayed is %r" % message)
            key(app)
            unkey(app)
            stop_modem(app)
            check_equal(absent.reports(), [], "Reports sent to another kind of interface")
            check_equal(app.quit(), 0, "FreeDV's exit code")

        # Not one FreeDV may use (no udev rule giving access).
        denied = devices.add()
        denied.deny_access()
        if not can_deny_access():
            print("Skipping the device FreeDV may not use, as root may use any.")
        else:
            with freedvtest.start(settings=cm108_ptt(denied), env=devices.env) as app:
                app.wait_for_window("main")
                message = start_with_error(app)
                check(message.startswith("Couldn't key the radio through the CM108 sound interface: could not open %s: "
                                         "Permission denied" % denied.path), "Message displayed is %r" % message)
                check("udev rule" in message, "Message displayed is %r" % message)
                key(app)
                unkey(app)
                stop_modem(app)
                check_equal(app.quit(), 0, "FreeDV's exit code")

    with Cm108Devices() as devices, audio_devices():
        # Moved, but there are two like it, and no telling which it was.
        first = devices.add(name="hidraw4")
        second = devices.add(name="hidraw5")
        config = cm108_ptt(first, path=os.path.join(devices.root, "dev", "hidraw1"))
        with freedvtest.start(settings=config, env=devices.env) as app:
            app.wait_for_window("main")
            message = start_with_error(app)
            check(message.startswith("Couldn't key the radio through the CM108 sound interface: more than one was found")
                  and "Settings->Edit Settings" in message, "Message displayed is %r" % message)
            key(app)
            unkey(app)
            stop_modem(app)
            check_equal((first.reports(), second.reports()), ([], []), "Reports sent")
            check_equal(app.quit(), 0, "FreeDV's exit code")


def test_settings():
    """The Radio tab's CM108 settings."""
    controls = ["cbCm108Device", "btnCm108Refresh", "cbCm108Gpio"]
    with Cm108Devices() as devices:
        devices.add_other()
        first = devices.add()
        with freedvtest.start(settings={}, env=devices.env) as app:
            app.wait_for_window("main")
            open_radio_settings(app)

            # The defaults: the only interface there is, and GPIO3.
            first_label = "%s (0d8c:013c) - %s" % (CM108_NAME, first.path)
            check_equal(app.get("settings.ckUseCm108PTT")["value"], False, "CM108 PTT chosen")
            check_equal(device_labels(app), [first_label], "Devices listed")
            check_equal(app.get("settings.cbCm108Device")["value"], first_label, "Device chosen")
            check_equal(app.get("settings.cbCm108Gpio")["value"], "GPIO3", "Pin chosen")
            for control in controls + ["buttonTestPTT"]:
                check_equal(app.get("settings." + control)["enabled"], False, control + " enabled")
            app.set_value("settings.ckUseCm108PTT", True)
            for control in controls + ["buttonTestPTT"]:
                check_equal(app.get("settings." + control)["enabled"], True, control + " enabled")

            # Hamlib and serial port PTT key the radio too, so only one of
            # them can be used...
            for other in ("ckUseHamlibPTT", "ckUseSerialPTT"):
                app.set_value("settings." + other, True)
                check_equal(app.get("settings.ckUseCm108PTT")["value"], False, "CM108 PTT chosen with " + other)
                app.set_value("settings.ckUseCm108PTT", True)
                check_equal(app.get("settings." + other)["value"], False, other + " chosen with CM108 PTT")
            # ...but TCI can be used alongside, for the frequency.
            app.set_value("settings.ckUseTci", True)
            check_equal(app.get("settings.ckUseCm108PTT")["value"], True, "CM108 PTT chosen with TCI")
            app.set_value("settings.ckUseTci", False)

            # One plugged in while Settings is open is there once looked for.
            second = devices.add(product_id=0x0012, product="USB Audio Device")
            second_label = "USB Audio Device (0d8c:0012) - %s" % second.path
            check_equal(device_labels(app), [first_label], "Devices listed before looking again")
            app.click("settings.btnCm108Refresh")
            check_equal(device_labels(app), [first_label, second_label], "Devices listed")
            check_equal(app.get("settings.cbCm108Device")["value"], first_label, "Device chosen after looking again")

            app.set_value("settings.cbCm108Device", second_label)
            app.set_value("settings.cbCm108Gpio", "GPIO4")
            app.click("settings.sdbSizer5OK")
            app.wait_for_window_closed("settings")
            config = freedvtest.read_config(app.config_path)
            check_equal({key: config.get(key) for key in ("/Rig/UseCM108PTT", "/Rig/CM108PTTDevicePath",
                                                          "/Rig/CM108PTTVendorId", "/Rig/CM108PTTProductId",
                                                          "/Rig/CM108PTTGpio")},
                        {"/Rig/UseCM108PTT": "1", "/Rig/CM108PTTDevicePath": second.path,
                         "/Rig/CM108PTTVendorId": str(0x0D8C), "/Rig/CM108PTTProductId": str(0x0012),
                         "/Rig/CM108PTTGpio": "4"}, "Saved settings")
            check_equal(config.get("/Hamlib/UseForPTT"), "0", "Hamlib PTT saved")
            check_equal(config.get("/Rig/UseSerialPTT"), "0", "Serial port PTT saved")

            # Shown as chosen next time; and once it's gone, it's still the
            # one chosen, so that saving the settings again doesn't lose it.
            open_radio_settings(app)
            check_equal(app.get("settings.cbCm108Device")["value"], second_label, "Device chosen")
            check_equal(app.get("settings.cbCm108Gpio")["value"], "GPIO4", "Pin chosen")
            app.click("settings.sdbSizer5Cancel")
            app.wait_for_window_closed("settings")

        config = cm108_ptt(second, path=os.path.join(devices.root, "dev", "hidraw7"), gpio=4)
        with freedvtest.start(settings=config, env=devices.env) as app:
            app.wait_for_window("main")
            open_radio_settings(app)
            missing_label = "%s (not found)" % os.path.join(devices.root, "dev", "hidraw7")
            # (It's found by its kind instead, as FreeDV would find it.)
            check_equal(app.get("settings.cbCm108Device")["value"], second_label, "Device chosen when moved")
            app.click("settings.sdbSizer5Cancel")
            app.wait_for_window_closed("settings")

        config = cm108_ptt(second, path=os.path.join(devices.root, "dev", "hidraw7"), gpio=4,
                           Rig__CM108PTTProductId=0x000C)
        with freedvtest.start(settings=config, env=devices.env) as app:
            app.wait_for_window("main")
            open_radio_settings(app)
            check_equal(device_labels(app), [first_label, second_label, missing_label], "Devices listed")
            check_equal(app.get("settings.cbCm108Device")["value"], missing_label, "Device chosen when not found")
            app.click("settings.sdbSizer5OK")
            app.wait_for_window_closed("settings")
            config = freedvtest.read_config(app.config_path)
            check_equal((config.get("/Rig/CM108PTTDevicePath"), config.get("/Rig/CM108PTTProductId")),
                        (os.path.join(devices.root, "dev", "hidraw7"), str(0x000C)), "Saved device")
            quit_and_check_log(app)


def test_settings_ptt_test():
    """The Settings window's Test PTT button with a CM108 sound interface."""
    with Cm108Devices() as devices:
        radio = devices.add()
        with freedvtest.start(settings=cm108_ptt(radio), env=devices.env) as app:
            app.wait_for_window("main")
            open_radio_settings(app)
            check_equal(app.get("settings.ckUseCm108PTT")["value"], True, "CM108 PTT chosen")

            # The radio's keyed for a second.
            for attempt in range(3):
                before = len(radio.pin_history(3))
                app.click("settings.buttonTestPTT")
                app.wait_until(lambda: radio.pin(3), timeout=5, description="the radio to be keyed")
                keyed = time.time()
                check_equal(app.get("settings.buttonTestPTT")["enabled"], False, "Test PTT enabled during the test")
                app.wait_until(lambda: not radio.pin(3), timeout=5, description="the radio to be unkeyed")
                check(0.7 < time.time() - keyed < 2.5, "The radio was keyed for %.1f s" % (time.time() - keyed))
                app.wait_until(lambda: app.get("settings.buttonTestPTT")["enabled"], timeout=10,
                               description="the PTT test to finish")
                check_equal(radio.pin_history(3)[before:], [False, True, False], "GPIO3 during the test")
                check_equal(app.message_boxes(), [], "Messages displayed")

            # With another pin, as chosen (not yet saved).
            app.set_value("settings.cbCm108Gpio", "GPIO1")
            app.click("settings.buttonTestPTT")
            app.wait_until(lambda: radio.pin(1), timeout=5, description="the radio to be keyed by GPIO1")
            app.wait_until(lambda: app.get("settings.buttonTestPTT")["enabled"], timeout=10,
                           description="the PTT test to finish")
            # (The reports are read by another thread, so the last one may
            # not have been seen yet.)
            app.wait_until(lambda: not radio.pin(1), timeout=5, description="the radio to be unkeyed by GPIO1")

            # One that can't be used.
            if can_deny_access():
                radio.deny_access()
                app.click("settings.buttonTestPTT")
                app.wait_until(lambda: app.message_boxes(), timeout=10, description="a message to be displayed")
                boxes = app.message_boxes(clear=True)
                check(len(boxes) == 1 and "Permission denied" in boxes[0]["message"]
                      and "udev rule" in boxes[0]["message"], "Messages displayed are %r" % boxes)
                app.wait_until(lambda: app.get("settings.buttonTestPTT")["enabled"], timeout=10,
                               description="Test PTT to be usable again")

            app.click("settings.sdbSizer5Cancel")
            app.wait_for_window_closed("settings")
            check_equal(app.quit(), 0, "FreeDV's exit code")


def test_settings_ptt_test_while_running():
    """Test PTT while FreeDV is running: the radio's keyed through FreeDV's
    own hold of the sound interface."""
    with Cm108Devices() as devices, audio_devices():
        radio = devices.add()
        with freedvtest.start(settings=cm108_ptt(radio), env=devices.env) as app:
            app.wait_for_window("main")
            start_modem(app)
            open_radio_settings(app)

            before = len(radio.pin_history(3))
            app.click("settings.buttonTestPTT")
            app.wait_until(lambda: radio.pin(3), timeout=5, description="the radio to be keyed")
            check_equal(transmitting(app), False, "FreeDV transmitting during Test PTT")
            app.wait_until(lambda: not radio.pin(3), timeout=5, description="the radio to be unkeyed")
            app.wait_until(lambda: app.get("settings.buttonTestPTT")["enabled"], timeout=10,
                           description="the PTT test to finish")
            check_equal(radio.pin_history(3)[before:], [True, False], "GPIO3 during the test")
            check_equal(app.message_boxes(), [], "Messages displayed")
            check(app.state()["running"], "Test PTT stopped FreeDV")

            app.click("settings.sdbSizer5Cancel")
            app.wait_for_window_closed("settings")
            stop_modem(app)
            quit_and_check_log(app)


SCENARIOS = {
    "keying": test_keying,
    "gpio": test_gpio,
    "moved": test_moved,
    "errors": test_errors,
    "settings": test_settings,
    "settings_ptt_test": test_settings_ptt_test,
    "settings_ptt_test_while_running": test_settings_ptt_test_while_running,
}


def main():
    names = sys.argv[1:] or list(SCENARIOS)
    for scenario in names:
        if scenario not in SCENARIOS:
            sys.exit("Unknown scenario '%s' (available: %s)" % (scenario, ", ".join(SCENARIOS)))
    if not sys.platform.startswith("linux"):
        print("SKIPPED: CM108 sound interfaces are only stood in for on Linux", flush=True)
        sys.exit(77)
    for scenario in names:
        print("=== %s ===" % scenario, flush=True)
        try:
            SCENARIOS[scenario]()
        except freedvtest.audio.Unavailable as e:
            # What it needs of the audio devices can't be had here (see freedvtest.audio).
            print("SKIPPED: %s" % e, flush=True)
            sys.exit(77)
        print("PASS: %s" % scenario, flush=True)


if __name__ == "__main__":
    main()
