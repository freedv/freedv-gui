#!/usr/bin/env python3
"""Tests FreeDV controlling a radio through TCI (Transceiver Control
Interface) while it's running: following and setting its frequency, keying
it, and what happens when the TCI server can't be reached or goes away.

Each scenario below launches its own copy of FreeDV. With no arguments all of
them are run; otherwise, only those named:

    python3 test_tci.py [scenario...]

Run from the build folder (or set FREEDV_BINARY) with a window manager
running, on Linux or macOS (see freedvtest/audio.py for the audio devices it
needs). freedvtest/tci.py's TciServer stands in for the SDR software.
"""

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import freedvtest
import freedvtest.audio
from freedvtest.tci import TciServer
from test_main_window import (CALLSIGN, audio_devices, check, check_equal, settings, start_modem, stop_modem,
                              wait_for_transmit)

SKIPPED = 77


def tci_settings(port, **extra):
    """Returns settings for FreeDV to control the radio through the TCI
    server on the given port."""
    result = dict(Rig__UseTCI=True, Rig__TCIHost="127.0.0.1", Rig__TCIPort=port, Rig__TCITrx=0,
                  Reporting__Enable=True, Reporting__Callsign=CALLSIGN, Reporting__GridSquare="DM12",
                  Reporting__ManualFrequencyReporting=False)
    result.update(extra)
    return settings(**result)


def errors(app):
    return [box["message"] for box in app.message_boxes()]


def errors_logged(app, expected=()):
    """What FreeDV logged as errors, other than those containing any of
    expected."""
    return [line for line in app.log().splitlines()
            if (" ERROR " in line or " FATAL " in line) and not any(text in line for text in expected)]


def quit_and_check_log(app, expected=()):
    check_equal(app.message_boxes(), [], "Errors displayed")
    check_equal(app.quit(), 0, "FreeDV's exit code")
    check_equal(errors_logged(app, expected), [], "Errors logged by FreeDV")


def displayed_frequency(app):
    return app.get("main.cboReportFrequency")["value"].replace(",", "")


def wait_for_frequency(app, expected, what):
    try:
        app.wait_until(lambda: displayed_frequency(app) == expected, timeout=15)
    except freedvtest.FreeDVError:
        check_equal(displayed_frequency(app), expected, what)


def wait_for(condition, what, timeout=10):
    """Waits for condition() to be true. what says what went wrong if it
    isn't: text, or a function returning it as things are by then."""
    deadline = time.time() + timeout
    while time.time() < deadline:
        if condition():
            return
        time.sleep(0.2)
    check(False, what() if callable(what) else what)


# ---------------------------------------------------------------------------
# Scenarios
# ---------------------------------------------------------------------------

def test_control():
    """Frequency, mode and PTT, in both directions."""
    with TciServer() as radio, audio_devices():
        with freedvtest.start(settings=tci_settings(radio.port, Reporting__Frequency=14236000)) as app:
            app.wait_for_window("main")
            start_modem(app)

            # FreeDV shows where the radio is, and follows it.
            wait_for_frequency(app, "14.2360", "Frequency displayed once connected")
            radio.set_frequency(7177000)
            wait_for_frequency(app, "7.1770", "Frequency displayed after turning the radio's dial")

            # Changing it in FreeDV changes the radio, mode included.
            app.set_value("main.cboReportFrequency", "14.2400")
            wait_for(lambda: radio.frequency() == 14240000,
                     lambda: "The radio is on %d Hz, not 14240000" % radio.frequency())
            wait_for(lambda: radio.mode() == "DIGU", lambda: "The radio's mode is %s, not DIGU" % radio.mode())
            check_equal(errors(app), [], "Errors displayed")

            # Transmitting keys it.
            check_equal(radio.transmitting(), False, "Radio transmitting while FreeDV receives")
            app.click("main.btnPTT")
            wait_for_transmit(app)
            wait_for(radio.transmitting, "The radio wasn't keyed")
            app.click("main.btnPTT")
            wait_for_transmit(app, False)
            wait_for(lambda: not radio.transmitting(), "The radio was left keyed")

            # Stopping lets go of the radio, putting it back where it was
            # before Start.
            stop_modem(app)
            wait_for(lambda: radio.connected() == 0, "FreeDV is still connected to the TCI server after stopping")
            check_equal(radio.transmitting(), False, "Radio transmitting after stopping")
            check_equal((radio.frequency(), radio.mode()), (14236000, "USB"), "Radio's frequency and mode after stopping")

            # On the next start, the radio's put back where FreeDV was.
            start_modem(app)
            wait_for(lambda: radio.frequency() == 14240000,
                     lambda: "The radio is on %d Hz after starting again, not 14240000" % radio.frequency())
            check_equal(displayed_frequency(app), "14.2400", "Frequency displayed after starting again")
            stop_modem(app)
            quit_and_check_log(app)


def test_frequency_only():
    """Told to leave the radio's mode alone, FreeDV does; told to leave both
    alone, it only keys the radio."""
    with TciServer() as radio, audio_devices():
        radio.set_mode("AM")
        extra = dict(Hamlib__EnableFreqModeChanges=False, Hamlib__EnableFreqChangesOnly=True)
        with freedvtest.start(settings=tci_settings(radio.port, **extra)) as app:
            app.wait_for_window("main")
            start_modem(app)
            wait_for_frequency(app, "14.2360", "Frequency displayed once connected")
            app.set_value("main.cboReportFrequency", "7.1770")
            wait_for(lambda: radio.frequency() == 7177000,
                     lambda: "The radio is on %d Hz, not 7177000" % radio.frequency())
            time.sleep(1)
            check_equal(radio.mode(), "AM", "Radio's mode")
            stop_modem(app)
            quit_and_check_log(app)

    with TciServer() as radio, audio_devices():
        radio.set_mode("AM")
        extra = dict(Hamlib__EnableFreqModeChanges=False, Hamlib__EnableFreqChangesOnly=False,
                     Reporting__ManualFrequencyReporting=True, Reporting__Frequency=7177000)
        with freedvtest.start(settings=tci_settings(radio.port, **extra)) as app:
            app.wait_for_window("main")
            start_modem(app)
            radio.wait_until_connected()
            time.sleep(3)
            check_equal((radio.frequency(), radio.mode()), (14236000, "AM"), "Radio's frequency and mode")
            app.click("main.btnPTT")
            wait_for_transmit(app)
            wait_for(radio.transmitting, "The radio wasn't keyed")
            app.click("main.btnPTT")
            wait_for_transmit(app, False)
            wait_for(lambda: not radio.transmitting(), "The radio was left keyed")
            stop_modem(app)
            quit_and_check_log(app)


def test_unreachable():
    """Starting without the TCI server there: FreeDV says so and carries on,
    and finds it on the next start."""
    with TciServer() as radio, audio_devices():
        radio.stop()
        with freedvtest.start(settings=tci_settings(radio.port)) as app:
            app.wait_for_window("main")
            app.click("main.btnOnOff")
            app.wait_until(lambda: app.get("main.btnOnOff")["enabled"], description="FreeDV to start")
            app.wait_until(lambda: errors(app), timeout=30, description="FreeDV to say that it can't reach the radio")
            messages = errors(app)
            expected = "Radio control via TCI (127.0.0.1 port %d): Could not connect to the TCI server." % radio.port
            check(all(message.startswith(expected) for message in messages), "Messages displayed are %r" % messages)
            app.message_boxes(clear=True)
            check_equal(app.state()["running"], True, "Running without the radio")
            stop_modem(app)

            radio.start()
            radio.set_frequency(7177000)
            start_modem(app)
            wait_for_frequency(app, "7.1770", "Frequency displayed once the radio's back")
            check_equal(errors(app), [], "Errors displayed with the radio back")
            stop_modem(app)
            quit_and_check_log(app, expected=["TCI: Could not connect"])


def test_lost():
    """The TCI server going away while FreeDV is running."""
    with TciServer() as radio, audio_devices():
        with freedvtest.start(settings=tci_settings(radio.port)) as app:
            app.wait_for_window("main")
            start_modem(app)
            wait_for_frequency(app, "14.2360", "Frequency displayed once connected")

            radio.stop()
            app.wait_until(lambda: errors(app), timeout=15, description="FreeDV to say that it lost the radio")
            check_equal(errors(app), ["Radio control via TCI (127.0.0.1 port %d): The connection to the TCI server was lost." % radio.port],
                        "Messages displayed")
            app.message_boxes(clear=True)

            # FreeDV keeps going, and stopping doesn't get stuck on it.
            check_equal(app.state()["running"], True, "Running after the radio went away")
            app.click("main.btnPTT")
            wait_for_transmit(app)
            app.click("main.btnPTT")
            wait_for_transmit(app, False)
            stop_modem(app)
            app.message_boxes(clear=True)

            # Once it's back, the next start finds it.
            radio.start()
            start_modem(app)
            radio.wait_until_connected()
            app.click("main.btnPTT")
            wait_for_transmit(app)
            wait_for(radio.transmitting, "The radio wasn't keyed")
            app.click("main.btnPTT")
            wait_for_transmit(app, False)
            stop_modem(app)
            quit_and_check_log(app, expected=["TCI: The connection to the TCI server was lost"])


def test_ptt_test():
    """The Settings window's Test PTT button with TCI: the radio is keyed for
    a second, and let go of afterwards."""
    with TciServer() as radio:
        with freedvtest.start(settings=tci_settings(radio.port)) as app:
            app.wait_for_window("main")
            app.menu("Settings/Edit Settings...")
            app.wait_for_window("settings")
            app.set_value("settings.notebook", "Radio")
            check_equal(app.get("settings.chRigControl").get("data"), "tci", "TCI chosen")

            for attempt in range(2):
                app.click("settings.buttonTestPTT")
                wait_for(radio.transmitting, "The radio wasn't keyed by Test PTT")
                app.wait_until(lambda: app.get("settings.buttonTestPTT")["enabled"], timeout=15,
                               description="Test PTT to be usable again")
                check_equal(radio.transmitting(), False, "The radio after Test PTT")
                wait_for(lambda: radio.connected() == 0, "Test PTT left FreeDV connected to the TCI server")
            check_equal(app.message_boxes(), [], "Messages displayed")

            # A server that says PTT is still off before saying it's on
            # (and still on before saying it's off) isn't refusing.
            radio.report_old_state_first = True
            app.click("settings.buttonTestPTT")
            wait_for(radio.transmitting, "The radio wasn't keyed by Test PTT")
            app.wait_until(lambda: app.get("settings.buttonTestPTT")["enabled"], timeout=15,
                           description="Test PTT to be usable again")
            check_equal(radio.transmitting(), False, "The radio after Test PTT")
            check_equal(app.message_boxes(), [], "Messages displayed")
            radio.report_old_state_first = False

            # A server that isn't there.
            radio.stop()
            app.click("settings.buttonTestPTT")
            app.wait_until(lambda: app.get("settings.buttonTestPTT")["enabled"], timeout=15,
                           description="Test PTT to be usable again")
            messages = [box["message"] for box in app.message_boxes(clear=True)]
            check_equal(len(messages), 1, "Number of messages displayed (%r)" % messages)
            check(messages[0].startswith("Couldn't control the radio via TCI (Could not connect to the TCI server"),
                  "Unexpected message: %r" % messages[0])

            # Nor one without a port.
            app.set_value("settings.tcTciPort", "")
            app.click("settings.buttonTestPTT")
            app.wait_until(lambda: app.get("settings.buttonTestPTT")["enabled"], timeout=15,
                           description="Test PTT to be usable again")
            check_equal([box["message"] for box in app.message_boxes(clear=True)],
                        ["Please enter the host name and port of the TCI server."], "Messages displayed")

            app.click("settings.sdbSizer5Cancel")
            app.wait_for_window_closed("settings")
            quit_and_check_log(app, expected=["TCI: Could not connect"])


def test_ptt_test_while_running():
    """Test PTT while FreeDV is running keys the radio through the connection
    FreeDV already has, rather than making another. That only tests the
    settings shown if they're the ones it was made with: with another server
    entered but not applied yet, it says so and keys neither radio."""
    with TciServer() as radio, TciServer() as other, audio_devices():
        with freedvtest.start(settings=tci_settings(radio.port)) as app:
            app.wait_for_window("main")
            start_modem(app)
            wait_for_frequency(app, "14.2360", "Frequency displayed once connected")
            app.menu("Settings/Edit Settings...")
            app.wait_for_window("settings")
            app.set_value("settings.notebook", "Radio")

            app.click("settings.buttonTestPTT")
            wait_for(radio.transmitting, "The radio wasn't keyed by Test PTT")
            check_equal(radio.connected(), 1, "Connections to the TCI server during Test PTT")
            check_equal(app.state()["transmitting"], False, "FreeDV transmitting during Test PTT")
            app.wait_until(lambda: app.get("settings.buttonTestPTT")["enabled"], timeout=15,
                           description="Test PTT to be usable again")
            wait_for(lambda: not radio.transmitting(), "The radio was left keyed after Test PTT")
            check_equal(app.message_boxes(), [], "Messages displayed")
            check(app.state()["running"], "Test PTT stopped FreeDV")

            app.set_value("settings.tcTciPort", str(other.port))
            app.click("settings.buttonTestPTT")
            messages = [box["message"] for box in app.message_boxes(clear=True)]
            check_equal(len(messages), 1, "Messages displayed for settings not yet applied (%r)" % messages)
            check("Apply the changes" in messages[0], "Unexpected message: %r" % messages[0])
            time.sleep(2)
            check_equal((radio.transmitting(), other.transmitting()), (False, False),
                        "The radios after Test PTT with settings not applied")
            check_equal(app.get("settings.buttonTestPTT")["enabled"], True, "Test PTT enabled afterwards")

            app.click("settings.sdbSizer5Cancel")
            app.wait_for_window_closed("settings")
            stop_modem(app)
            quit_and_check_log(app)


def test_ptt_test_refused():
    """Test PTT with a TCI server that won't key the radio: it answers PTT on
    by saying PTT is still off. The test soon gives up with a message instead
    of waiting for ever, and Settings, which is shown again rather than made
    anew, isn't left greyed out. Closing Settings ends a test still going."""
    with TciServer() as radio:
        radio.refuse_ptt = True
        with freedvtest.start(settings=tci_settings(radio.port)) as app:
            app.wait_for_window("main")
            app.menu("Settings/Edit Settings...")
            app.wait_for_window("settings")
            app.set_value("settings.notebook", "Radio")

            app.click("settings.buttonTestPTT")
            check_equal(app.get("settings.buttonTestPTT")["enabled"], False, "Test PTT enabled during the test")
            # Well before Test PTT's own time limit.
            app.wait_until(lambda: app.get("settings.buttonTestPTT")["enabled"], timeout=8,
                           description="Test PTT to give up and be usable again")
            check_equal([box["message"] for box in app.message_boxes(clear=True)],
                        ["Couldn't control the radio via TCI (The TCI server didn't key the radio.)"],
                        "Messages displayed")
            check_equal(radio.transmitting(), False, "The radio after Test PTT")
            wait_for(lambda: radio.connected() == 0, "Test PTT left FreeDV connected to the TCI server")

            # Settings closed while the test has the radio keyed.
            radio.refuse_ptt = False
            app.click("settings.buttonTestPTT")
            wait_for(radio.transmitting, "The radio wasn't keyed by Test PTT")
            app.close("settings")
            app.wait_for_window_closed("settings")
            wait_for(lambda: radio.connected() == 0, "Closing Settings left FreeDV connected to the TCI server")
            check_equal(radio.transmitting(), False, "The radio once Settings is closed")

            app.menu("Settings/Edit Settings...")
            app.wait_for_window("settings")
            app.wait_until(lambda: app.get("settings.buttonTestPTT")["enabled"], timeout=5,
                           description="Test PTT to be usable again once Settings is opened again")
            check_equal(app.get("settings.sdbSizer5OK")["enabled"], True, "OK enabled")
            # (Nor does the abandoned test say anything later.)
            time.sleep(16)
            check_equal(app.message_boxes(), [], "Messages displayed")

            app.click("settings.sdbSizer5Cancel")
            app.wait_for_window_closed("settings")
            quit_and_check_log(app)


def transceivers(app, control="settings.cbTciTrx"):
    """The transceivers that can be chosen."""
    return [item["label"] for item in app.get(control)["items"]]


ALL_TRANSCEIVERS = ["1", "2", "3", "4", "5", "6", "7", "8"]


def run_connection_test(app):
    """Presses Settings' Test Connection button, waits for the test to end
    and returns what's then said beside it."""
    app.click("settings.buttonTestTci")
    app.wait_until(lambda: app.get("settings.buttonTestTci")["enabled"], timeout=15,
                   description="Test Connection to be usable again")
    return app.get("settings.stTciStatus")["label"]


def test_connection_test():
    """The Settings window's Test Connection button: it says which radio the
    TCI server is for, and the transceivers it has are the ones that can be
    chosen."""
    with TciServer() as radio:
        with freedvtest.start(settings=tci_settings(radio.port, Rig__TCITrx=3)) as app:
            app.wait_for_window("main")
            app.menu("Settings/Edit Settings...")
            app.wait_for_window("settings")
            app.set_value("settings.notebook", "Radio")
            check_equal(app.get("settings.stTciStatus")["label"], "", "Status before any test")
            check_equal(transceivers(app), ALL_TRANSCEIVERS, "Transceivers before any test")
            check_equal(app.get("settings.cbTciTrx")["value"], "4", "Transceiver chosen")

            # The one chosen isn't there, so it's back to the first.
            check_equal(run_connection_test(app), "Connected to FreeDVTest (1 transceiver)", "Status")
            check_equal(transceivers(app), ["1"], "Transceivers of a server with one")
            check_equal(app.get("settings.cbTciTrx")["value"], "1", "Transceiver chosen")
            wait_for(lambda: radio.connected() == 0, "Test Connection left FreeDV connected to the TCI server")
            check_equal(radio.commands, [], "Commands sent by Test Connection")

            radio.device = "Radio & Co"
            radio.trx_count = 2
            check_equal(run_connection_test(app).replace("&&", "&"), "Connected to Radio & Co (2 transceivers)", "Status")
            check_equal(transceivers(app), ["1", "2"], "Transceivers of a server with two")

            # The result stands when the settings are applied...
            app.set_value("settings.cbTciTrx", "2")
            app.click("settings.sdbSizer5Apply")
            check_equal(app.state()["config"]["rigControl"]["tciTrx"], 1, "Transceiver saved")
            check_equal(app.get("settings.cbTciTrx")["value"], "2", "Transceiver after Apply")
            check_equal(transceivers(app), ["1", "2"], "Transceivers after Apply")
            check(app.get("settings.stTciStatus")["label"] != "", "Status gone after Apply")

            # ...but not for another server.
            app.set_value("settings.tcTciHost", "localhost")
            check_equal(app.get("settings.stTciStatus")["label"], "", "Status after changing the host")
            check_equal(transceivers(app), ALL_TRANSCEIVERS, "Transceivers after changing the host")
            check_equal(app.get("settings.cbTciTrx")["value"], "2", "Transceiver after changing the host")
            app.set_value("settings.tcTciHost", "127.0.0.1")

            # Nor once TCI isn't used.
            run_connection_test(app)
            app.set_value("settings.chRigControl", data="none")
            check_equal(app.get("settings.buttonTestTci")["enabled"], False, "Test Connection enabled without TCI")
            check_equal(app.get("settings.stTciStatus")["label"], "", "Status without TCI")
            app.set_value("settings.chRigControl", data="tci")
            check_equal(app.message_boxes(), [], "Messages displayed")

            # A server that isn't there.
            radio.stop()
            check_equal(run_connection_test(app), "", "Status without a server")
            messages = [box["message"] for box in app.message_boxes(clear=True)]
            check_equal(len(messages), 1, "Number of messages displayed (%r)" % messages)
            check(messages[0].startswith("Could not connect to the TCI server"), "Unexpected message: %r" % messages[0])
            check_equal(transceivers(app), ALL_TRANSCEIVERS, "Transceivers without a server")

            # Nor one without a port.
            app.set_value("settings.tcTciPort", "")
            check_equal(run_connection_test(app), "", "Status without a port")
            check_equal([box["message"] for box in app.message_boxes(clear=True)],
                        ["Please enter the host name and port of the TCI server."], "Messages displayed")

            app.click("settings.sdbSizer5Cancel")
            app.wait_for_window_closed("settings")
            quit_and_check_log(app, expected=["TCI: Could not connect"])


def test_connection_test_abandoned():
    """Closing Settings during a connection test ends it, and Settings, which
    is shown again rather than made anew, isn't left greyed out."""
    with TciServer() as radio:
        radio.silent = True
        with freedvtest.start(settings=tci_settings(radio.port)) as app:
            app.wait_for_window("main")
            app.menu("Settings/Edit Settings...")
            app.wait_for_window("settings")
            app.set_value("settings.notebook", "Radio")

            app.click("settings.buttonTestTci")
            for control in ["buttonTestTci", "buttonTestPTT", "tcTciHost", "sdbSizer5OK"]:
                check_equal(app.get("settings." + control)["enabled"], False, control + " enabled during the test")
            app.close("settings")
            app.wait_for_window_closed("settings")

            radio.silent = False
            app.menu("Settings/Edit Settings...")
            app.wait_for_window("settings")
            for control in ["buttonTestTci", "buttonTestPTT", "tcTciHost", "sdbSizer5OK"]:
                check_equal(app.get("settings." + control)["enabled"], True, control + " enabled afterwards")
            check_equal(app.get("settings.stTciStatus")["label"], "", "Status after opening Settings again")
            check_equal(run_connection_test(app), "Connected to FreeDVTest (1 transceiver)", "Status")

            # The abandoned test says nothing later.
            time.sleep(11)
            check_equal(app.message_boxes(), [], "Messages displayed")
            check_equal(app.get("settings.stTciStatus")["label"], "Connected to FreeDVTest (1 transceiver)", "Status")

            app.click("settings.sdbSizer5Cancel")
            app.wait_for_window_closed("settings")
            quit_and_check_log(app)


def test_connection_test_while_running():
    """Test Connection while FreeDV is running uses the connection FreeDV
    already has to that server, and leaves it as it was."""
    with TciServer() as radio, TciServer() as other, audio_devices():
        other.device = "Other"
        with freedvtest.start(settings=tci_settings(radio.port)) as app:
            app.wait_for_window("main")
            start_modem(app)
            wait_for_frequency(app, "14.2360", "Frequency displayed once connected")
            app.menu("Settings/Edit Settings...")
            app.wait_for_window("settings")
            app.set_value("settings.notebook", "Radio")

            check_equal(run_connection_test(app), "Connected to FreeDVTest (1 transceiver)", "Status")
            check_equal(radio.connections, 1, "Connections made to the TCI server")

            # A different one is connected to just for the test.
            app.set_value("settings.tcTciPort", str(other.port))
            check_equal(run_connection_test(app), "Connected to Other (1 transceiver)", "Status")
            wait_for(lambda: other.connected() == 0, "Test Connection left FreeDV connected to the other TCI server")
            check_equal(app.message_boxes(), [], "Messages displayed")

            app.click("settings.sdbSizer5Cancel")
            app.wait_for_window_closed("settings")
            check(app.state()["running"], "Test Connection stopped FreeDV")
            check_equal(radio.connected(), 1, "Connections to the TCI server after the tests")
            radio.set_frequency(7177000)
            wait_for_frequency(app, "7.1770", "Frequency displayed after turning the radio's dial")
            stop_modem(app)
            quit_and_check_log(app)


def test_settings_while_running():
    """Moving to another TCI server while FreeDV is running takes effect
    without stopping it."""
    with TciServer() as first, TciServer() as second, audio_devices():
        second.set_frequency(7177000)
        with freedvtest.start(settings=tci_settings(first.port)) as app:
            app.wait_for_window("main")
            start_modem(app)
            wait_for_frequency(app, "14.2360", "Frequency displayed once connected")

            app.menu("Settings/Edit Settings...")
            app.wait_for_window("settings")
            app.set_value("settings.notebook", "Radio")
            app.set_value("settings.tcTciPort", str(second.port))
            app.click("settings.sdbSizer5OK")
            app.wait_for_window_closed("settings")
            app.wait_until(lambda: app.get("main.btnOnOff")["enabled"], description="the settings to be applied")
            check(app.state()["running"], "Changing the radio's settings stopped FreeDV")

            # The new radio is put where FreeDV was, and the old one let go of.
            wait_for(lambda: second.frequency() == 14236000,
                     lambda: "The new radio is on %d Hz, not 14236000" % second.frequency())
            wait_for(lambda: first.connected() == 0, "FreeDV is still connected to the old TCI server")

            app.click("main.btnPTT")
            wait_for_transmit(app)
            wait_for(second.transmitting, "The new radio wasn't keyed")
            check_equal(first.transmitting(), False, "The old radio keyed")
            app.click("main.btnPTT")
            wait_for_transmit(app, False)
            wait_for(lambda: not second.transmitting(), "The new radio was left keyed")

            stop_modem(app)
            quit_and_check_log(app)


SCENARIOS = {
    "control": test_control,
    "frequency_only": test_frequency_only,
    "unreachable": test_unreachable,
    "lost": test_lost,
    "ptt_test": test_ptt_test,
    "ptt_test_while_running": test_ptt_test_while_running,
    "ptt_test_refused": test_ptt_test_refused,
    "connection_test": test_connection_test,
    "connection_test_abandoned": test_connection_test_abandoned,
    "connection_test_while_running": test_connection_test_while_running,
    "settings_while_running": test_settings_while_running,
}


def main():
    names = sys.argv[1:] or list(SCENARIOS)
    for scenario in names:
        if scenario not in SCENARIOS:
            sys.exit("Unknown scenario '%s' (available: %s)" % (scenario, ", ".join(SCENARIOS)))
    for scenario in names:
        print("=== %s ===" % scenario, flush=True)
        try:
            SCENARIOS[scenario]()
        except freedvtest.audio.Unavailable as e:
            # What it needs of the audio devices can't be had here (see freedvtest.audio).
            print("SKIPPED: %s" % e, flush=True)
            sys.exit(SKIPPED)
        print("PASS: %s" % scenario, flush=True)


if __name__ == "__main__":
    main()
