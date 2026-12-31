#!/usr/bin/env python3
"""Tests FreeDV's FreeDV Reporter window.

Each scenario below launches its own copy of FreeDV. With no arguments all
of them are run; otherwise, only those named:

    python3 test_reporter.py [scenario...]

All but "live_view" use a FreeDV Reporter server run on this machine (see
freedvtest/reporter.py for what that needs), so that what's in the window is
known and nothing is reported publicly. "live_view" only looks at the public
server, and is skipped (exit code 77) if that can't be reached.

Run from the build folder (or set FREEDV_BINARY) with a window manager
running, as the list in the window only reacts to the mouse when the window
is active. Linux or macOS: see freedvtest/audio.py for the audio devices it
needs.
"""

import os
import random
import shutil
import socket
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import freedvtest
import freedvtest.audio
from freedvtest.audio import VirtualAudioDevices, device
from freedvtest.reporter import ReporterError, ReporterServer
from freedvtest.rigctld import Rigctld, RigctldError

LIST = "reporter.listSpots"

# The list's columns, by ID.
(CALLSIGN, LOCATOR, DISTANCE, HEADING, VERSION, FREQUENCY, TX_MODE, STATUS, MESSAGE, LAST_TX, RX_CALLSIGN, SNR,
 LAST_UPDATE) = range(13)

# Who FreeDV reports as. (Not the callsign used by FreeDV's other tests, as
# the server keeps that one to itself.)
CALLSIGN_OF_FREEDV = "AA1ZZZ"
GRID_SQUARE_OF_FREEDV = "DM12"
FREQUENCY_OF_FREEDV = 14236000

# The comparisons a column's heading menu offers, by what the column holds.
TEXT_COMPARISONS = ["Is", "Is not", "Contains", "Does not contain", "Starts with", "Does not start with",
                    "Starts with a number", "Does not start with a number"]
NUMBER_COMPARISONS = [">= (Greater or equal to)", ">  (Greater than)", "=  (Equal to)", "!= (Not equal to)",
                      "<  (Less than)", "<= (Less or equal to)"]
REMOVE_COLUMN = "Remove this column from Quick Filter"
CLEAR_QUICK_FILTER = "Clear all columns from Quick Filter"
SAVE_FILTER = "Save filter as..."
IDLE_COMPARISONS = ["Idle less than (minutes)", "Idle more than (minutes)"]
TIME_COMPARISONS = ["Within the last (minutes)", "More than (minutes) ago"]

# Default colors of rows that have something going on.
TX_COLOR = "#FC4500"
RX_COLOR = "#379BAF"
MESSAGE_COLOR = "#E58BE5"

RADIO_RX = device("FreeDVGuiTest_Radio_To_Computer")
RADIO_TX = device("FreeDVGuiTest_Computer_To_Radio")
MICROPHONE = device("FreeDVGuiTest_Microphone_To_Computer")
SPEAKER = device("FreeDVGuiTest_Computer_To_Speaker")

SKIPPED = 77


def check(condition, message):
    if not condition:
        raise AssertionError(message)


def check_equal(actual, expected, what):
    check(actual == expected, "%s is %r, expected %r" % (what, actual, expected))


def label(app, name):
    """A control's label without its mnemonic ("&&" is a "&")."""
    return app.get(name)["label"].replace("&&", "\0").replace("&", "").replace("\0", "&")


def reporter_settings(hostname, **settings):
    """Returns the settings for FreeDV to report to the given server."""
    result = {
        "/Reporting/Enable": True,
        "/Reporting/Callsign": CALLSIGN_OF_FREEDV,
        "/Reporting/GridSquare": GRID_SQUARE_OF_FREEDV,
        "/Reporting/Frequency": FREQUENCY_OF_FREEDV,
        "/Reporting/ManualFrequencyReporting": True,
        "/Reporting/PSKReporter/Enable": False,
        "/Reporting/FreeDV/Enable": True,
        "/Reporting/FreeDV/Hostname": hostname,
        "/Reporting/FreeDV/UseTls": False,
    }
    if freedvtest.audio.MACOS or freedvtest.audio.WINDOWS:
        # Room for every column: lists there aren't scrolled sideways to
        # show a cell that's out of view, as they are on Linux. (On Windows,
        # the window's otherwise made only tall enough for a row or so.)
        result.update({"/Windows/FreeDVReporter/width": 1500, "/Windows/FreeDVReporter/height": 500})
    result.update(settings)
    return result


def audio_settings():
    """Returns the settings for FreeDV to use the devices created by
    audio_devices(), which it needs to be started."""
    settings = {}
    for card, device in [("soundCard1In", VirtualAudioDevices.input_name(RADIO_RX)), ("soundCard1Out", RADIO_TX),
                         ("soundCard2In", VirtualAudioDevices.input_name(MICROPHONE)), ("soundCard2Out", SPEAKER)]:
        settings["/Audio/%sDeviceName" % card] = device
        settings["/Audio/%sSampleRate" % card] = 48000
    return settings


def audio_devices():
    return VirtualAudioDevices(RADIO_RX, RADIO_TX, MICROPHONE, SPEAKER)


def open_reporter(app):
    """Opens the FreeDV Reporter window and makes it the active one."""
    app.wait_for_window("main")
    if not app.window_exists("reporter"):
        app.menu("Tools/FreeDV Reporter")
    app.wait_for_window("reporter")
    app.activate("reporter")


def start_modem(app):
    app.click("main.btnOnOff")
    app.wait_until(lambda: app.get("main.btnOnOff")["enabled"], description="FreeDV to start")
    check_equal(app.message_boxes(), [], "Errors displayed on start")
    check(app.state()["running"], "FreeDV is not running after pressing Start")
    app.activate("reporter")


def stop_modem(app):
    app.click("main.btnOnOff")
    app.wait_until(lambda: app.get("main.btnOnOff")["enabled"], description="FreeDV to stop")
    check_equal(app.state()["running"], False, "Running after pressing Stop")


def quit_and_check_log(app, with_hamlib=False):
    check_equal(app.message_boxes(), [], "Errors displayed")
    check_equal(app.quit(), 0, "FreeDV's exit code")
    # (With a radio, Hamlib has its own idea of what's worth calling an
    # error, as in test_rig_control.py.)
    errors = [line for line in app.log().splitlines()
              if (" ERROR " in line or " FATAL " in line) and
              not (with_hamlib and "HamlibRigController.cpp" in line)]
    check_equal(errors, [], "Errors logged by FreeDV")


def number(text):
    """Returns the number in a cell. Thousands are grouped as the user's
    region has them on macOS (where LC_ALL doesn't apply), e.g. "4,153" in
    the US."""
    return float(text.replace(",", ""))


def callsigns(app):
    """Returns the callsigns in the list, from top to bottom."""
    return [row[CALLSIGN] for row in app.rows(LIST)]


def wait_for_callsigns(app, expected, timeout=15):
    """Waits for the list to consist of exactly the given callsigns, in the
    given order."""
    try:
        app.wait_until(lambda: callsigns(app) == expected, timeout)
    except freedvtest.FreeDVError:
        check_equal(callsigns(app), expected, "Callsigns listed")


def row_of(app, callsign):
    """Returns the position of a callsign's row in the list."""
    listed = callsigns(app)
    check(callsign in listed, "%s is not listed (%s are)" % (callsign, ", ".join(listed) or "none"))
    return listed.index(callsign)


def row_for(app, callsign):
    """Returns a callsign's row in the list."""
    return app.rows(LIST)[row_of(app, callsign)]


def wait_for_cell(app, callsign, column, expected, timeout=15):
    """Waits for a callsign's row to have the given text in a column (or for
    expected(text) to be true, if it's a function)."""
    matches = expected if callable(expected) else (lambda text: text == expected)

    def cell():
        rows = [row for row in app.rows(LIST) if row[CALLSIGN] == callsign]
        return rows[0][column] if rows else None

    try:
        app.wait_until(lambda: cell() is not None and matches(cell()), timeout)
    except freedvtest.FreeDVError:
        check(False, "Column %d for %s is %r%s" % (
            column, callsign, cell(), "" if callable(expected) else ", expected %r" % expected))


def wait_for_color(app, callsign, expected, timeout=15):
    def color():
        return (row_for(app, callsign)["background"] or "").upper()

    try:
        app.wait_until(lambda: (color() == expected) if isinstance(expected, str) else expected(color()), timeout)
    except freedvtest.FreeDVError:
        check(False, "%s's row is colored %s" % (callsign, color()))


def column_titles(app, shown_only=True):
    return [column["title"] for column in app.columns(LIST)
            if column["id"] <= LAST_UPDATE and (column["shown"] or not shown_only)]


def filtered_columns(app):
    """The titles of the columns marked with an icon as in the Quick Filter or
    the Saved Filter that's on."""
    return [column["title"] for column in app.columns(LIST) if column["id"] <= LAST_UPDATE and column.get("icon")]


def check_heading_tooltips(app, expected, what="Heading tooltips"):
    """Checks the tooltips of the columns' headings that have one, by title.
    Only builds with the GTK3 development files have them; does nothing with
    any other."""
    columns = [column for column in app.columns(LIST) if column["id"] <= LAST_UPDATE]
    if not any("tooltip" in column for column in columns):
        print("(This build has no heading tooltips: not checked.)")
        return
    check_equal({column["title"]: column["tooltip"] for column in columns if column["tooltip"]}, expected, what)


def clear_quick_filter(app):
    """Clears the whole Quick Filter, from a heading's menu."""
    app.column_context_menu(LIST, CALLSIGN, choose=CLEAR_QUICK_FILTER)


def quick_filter_clearable(app):
    """Whether the headings' menus offer to clear the Quick Filter."""
    items = app.column_context_menu(LIST, CALLSIGN)
    return [entry["enabled"] for entry in items if entry["label"] == CLEAR_QUICK_FILTER] == [True]


def check_filter_button(app, text, on, enabled=True):
    """The footer's button: on or off for the Saved Filter."""
    button = app.get("reporter.btnFilter")
    check_equal((button["label"].replace("&", ""), button["value"], button["enabled"]), (text, on, enabled),
                "Filter button's label, whether it's on and whether it's enabled")


def check_quick_button(app, on, enabled=True):
    """The footer's funnel button: on or off for the Quick Filter. (It's
    enabled even with none, so that its tooltip shows on macOS.)"""
    button = app.get("reporter.btnQuickFilter")
    check_equal((button["value"], button["enabled"]), (on, enabled),
                "Quick Filter button: whether it's on and whether it's enabled")


def sort_order(app):
    """Returns the ID of the column that the list is sorted by and whether
    that's ascending."""
    for column in app.columns(LIST):
        if column["sort"] != "none":
            return (column["id"], column["sort"] == "ascending")
    return None


# ---------------------------------------------------------------------------
# Scenarios
# ---------------------------------------------------------------------------

def test_live_view():
    """The window can show what's on the public FreeDV Reporter server.
    Nothing is reported to it: FreeDV isn't given a callsign."""
    try:
        socket.create_connection(("qso.freedv.org", 443), timeout=10).close()
    except OSError as e:
        print("Skipping: the public FreeDV Reporter server can't be reached (%s)" % e)
        sys.exit(SKIPPED)

    public_server = {"/Reporting/FreeDV/Hostname": "qso.freedv.org", "/Reporting/FreeDV/UseTls": True}
    with freedvtest.start(settings=public_server) as app:
        open_reporter(app)
        check_equal(app.get("reporter")["label"], "FreeDV Reporter (freedv.conf)", "Window title")
        check_equal(column_titles(app), ["Callsign", "Locator", "km", "Hdg", "Version", "MHz", "Mode", "Status",
                                         "Msg", "Last TX", "RX Call", "SNR", "Last Update"], "Columns")
        check_equal(sort_order(app), (FREQUENCY, True), "Sort order")
        check_equal(app.get("reporter.cbBandFilter")["value"], "All", "Band filter")
        check_filter_button(app, "SF", on=False)

        # Who's on is anyone's guess, but there's rarely nobody at all. Give
        # the list a while to fill, then make sure what's there is sound.
        try:
            app.wait_until(lambda: app.get(LIST)["rowCount"] > 0, timeout=20)
        except freedvtest.FreeDVError:
            print("Note: nobody is on the public FreeDV Reporter server")
        time.sleep(2)
        rows = app.rows(LIST)
        print("%d station(s) listed" % len(rows))
        for row in rows:
            check(row[CALLSIGN] != "", "A row has no callsign: %r" % row)
            check(row[LAST_UPDATE] != "", "%s has no last update time" % row[CALLSIGN])
            # Without a grid square of our own, there are no distances.
            check_equal(row[DISTANCE], "", "%s's distance" % row[CALLSIGN])
        # Lowest frequency first. (Not everyone on there has said what frequency
        # they're on, and the list is changing all the time, so it gets a
        # few goes at being caught in order.)
        for attempt in range(5):
            frequencies = [number(row[FREQUENCY]) for row in app.rows(LIST)
                           if row[FREQUENCY].strip() != ""]
            if frequencies == sorted(frequencies):
                break
            time.sleep(1)
        check_equal(frequencies, sorted(frequencies), "Frequencies listed")

        # With nothing to report as, there's nothing to send.
        if rows:
            app.select_row(LIST, (CALLSIGN, rows[0][CALLSIGN]))
            check_equal(app.get("reporter.btnSendQSY")["enabled"], False, "Request QSY enabled")

        app.click("reporter.btnClose")
        app.wait_for_window_closed("reporter")
        quit_and_check_log(app)


def test_stations():
    """Stations appear in the list, are updated as they do things and
    disappear again."""
    with ReporterServer() as server:
        k1abc = server.station("K1ABC", "FN42")
        k1abc.set_frequency(14236000)
        vk5dgr = server.station("VK5DGR", "PF95", rx_only=True)
        vk5dgr.set_frequency(7177000)

        with freedvtest.start(settings=reporter_settings(server.hostname)) as app:
            open_reporter(app)

            # Those already on, lowest frequency first. (FreeDV itself isn't
            # listed until it's started.)
            wait_for_callsigns(app, ["VK5DGR", "K1ABC"])
            row = row_for(app, "K1ABC")
            check_equal(row[LOCATOR], "FN42", "K1ABC's locator")
            check(4000 < number(row[DISTANCE]) < 4300, "K1ABC is %s km from DM12" % row[DISTANCE])
            check(50 < number(row[HEADING]) < 75, "K1ABC is at %s degrees from DM12" % row[HEADING])
            check_equal(row[VERSION], "freedvtest", "K1ABC's version")
            check_equal(row[FREQUENCY], "14.2360", "K1ABC's frequency")
            check_equal(row[STATUS], "", "K1ABC's status")
            check_equal(row[MESSAGE], "", "K1ABC's message")
            check(row[LAST_UPDATE] != "", "K1ABC has no last update time")
            row = row_for(app, "VK5DGR")
            check_equal(row[STATUS], "RX Only", "VK5DGR's status")
            check(12000 < number(row[DISTANCE]) < 14000, "VK5DGR is %s km from DM12" % row[DISTANCE])

            # Transmitting...
            k1abc.transmit("RADEV2", True)
            wait_for_cell(app, "K1ABC", STATUS, "TX")
            wait_for_cell(app, "K1ABC", TX_MODE, "RADEV2")
            wait_for_color(app, "K1ABC", TX_COLOR)
            wait_for_cell(app, "K1ABC", LAST_TX, lambda text: text != "")

            # ...and being received by someone, which highlights the receiver.
            vk5dgr.receive("K1ABC", "RADEV2", 7)
            wait_for_cell(app, "VK5DGR", RX_CALLSIGN, "K1ABC")
            wait_for_cell(app, "VK5DGR", SNR, lambda text: text.strip() in ("7", "7.0"))
            wait_for_color(app, "VK5DGR", RX_COLOR)

            k1abc.transmit("RADEV2", False)
            wait_for_cell(app, "K1ABC", STATUS, "RX")
            wait_for_color(app, "K1ABC", lambda color: color != TX_COLOR)

            # A status message is highlighted for a few seconds.
            k1abc.set_message("CQ CQ de K1ABC")
            wait_for_cell(app, "K1ABC", MESSAGE, "CQ CQ de K1ABC")
            wait_for_color(app, "K1ABC", MESSAGE_COLOR)
            wait_for_color(app, "K1ABC", lambda color: color != MESSAGE_COLOR, timeout=20)

            # Changing frequency moves a station to where it now belongs.
            k1abc.set_frequency(3625000)
            wait_for_cell(app, "K1ABC", FREQUENCY, "3.6250")
            wait_for_callsigns(app, ["K1ABC", "VK5DGR"])

            # Someone new, with a longer locator than is displayed in full.
            g0abc = server.station("G0ABC", "IO91wm")
            g0abc.set_frequency(14236000)
            wait_for_callsigns(app, ["K1ABC", "VK5DGR", "G0ABC"])
            check_equal(row_for(app, "G0ABC")[LOCATOR], "IO91wm", "G0ABC's locator")

            # Stations can drop out of sight without disconnecting.
            k1abc.hide()
            wait_for_callsigns(app, ["VK5DGR", "G0ABC"])
            k1abc.show()
            wait_for_callsigns(app, ["K1ABC", "VK5DGR", "G0ABC"])
            check_equal(row_for(app, "K1ABC")[MESSAGE], "CQ CQ de K1ABC", "K1ABC's message after reappearing")

            vk5dgr.disconnect()
            wait_for_callsigns(app, ["K1ABC", "G0ABC"])
            g0abc.disconnect()
            k1abc.disconnect()
            wait_for_callsigns(app, [])

            quit_and_check_log(app)


def test_containing_mode():
    """A station's mode is shown along with the mode it's carried in when it
    reports one ("RADEV2 (NBeeTV)"), and as just the mode otherwise."""
    with ReporterServer() as server:
        k1abc = server.station("K1ABC", "FN42")
        k1abc.set_frequency(14236000)
        # Reporting one before FreeDV connects: it arrives with the list of
        # who's already on, not as an update.
        k1abc.transmit("RADEV2", True, containing_mode="NBeeTV")
        vk5dgr = server.station("VK5DGR", "PF95")
        vk5dgr.set_frequency(14236000)

        with freedvtest.start(settings=reporter_settings(server.hostname)) as app:
            open_reporter(app)
            wait_for_callsigns(app, ["K1ABC", "VK5DGR"])
            wait_for_cell(app, "K1ABC", TX_MODE, "RADEV2 (NBeeTV)")

            # Someone who doesn't report one is shown as before.
            vk5dgr.transmit("RADEV2", True)
            wait_for_cell(app, "VK5DGR", TX_MODE, "RADEV2")

            # A report without one clears it (the server takes its absence to
            # mean the mode isn't carried in another one any more).
            k1abc.transmit("RADEV2", False)
            wait_for_cell(app, "K1ABC", STATUS, "RX")
            wait_for_cell(app, "K1ABC", TX_MODE, "RADEV2")

            quit_and_check_log(app)


def test_sorting():
    """Clicking on a column's heading sorts the list by it."""
    with ReporterServer() as server:
        # Chosen so that no two columns put them in the same order, and so
        # that sorting numbers as text would get it wrong.
        for callsign, grid_square, frequency in [("K1ABC", "FN42", 14236000), ("VK5DGR", "PF95", 7177000),
                                                 ("W6XYZ", "DM13", 28330000)]:
            server.station(callsign, grid_square).set_frequency(frequency)

        with freedvtest.start(settings=reporter_settings(server.hostname)) as app:
            open_reporter(app)

            check_equal(sort_order(app), (FREQUENCY, True), "Initial sort order")
            wait_for_callsigns(app, ["VK5DGR", "K1ABC", "W6XYZ"])

            app.click_column(LIST, FREQUENCY)
            check_equal(sort_order(app), (FREQUENCY, False), "Sort order")
            wait_for_callsigns(app, ["W6XYZ", "K1ABC", "VK5DGR"])

            # Someone a long way up the dial (here, on a satellite's uplink)
            # still comes after everyone below them.
            with server.station("DL1ABC", "JO62") as satellite:
                satellite.set_frequency(2400050000)
                wait_for_callsigns(app, ["DL1ABC", "W6XYZ", "K1ABC", "VK5DGR"])
                app.click_column(LIST, FREQUENCY)
                wait_for_callsigns(app, ["VK5DGR", "K1ABC", "W6XYZ", "DL1ABC"])
                app.click_column(LIST, FREQUENCY)
            wait_for_callsigns(app, ["W6XYZ", "K1ABC", "VK5DGR"])

            app.click_column(LIST, CALLSIGN)
            check_equal(sort_order(app), (CALLSIGN, True), "Sort order")
            wait_for_callsigns(app, ["K1ABC", "VK5DGR", "W6XYZ"])
            app.click_column(LIST, CALLSIGN)
            check_equal(sort_order(app), (CALLSIGN, False), "Sort order")
            wait_for_callsigns(app, ["W6XYZ", "VK5DGR", "K1ABC"])

            # W6XYZ is about 100 km away, K1ABC 4,000 and VK5DGR 13,000.
            app.click_column(LIST, DISTANCE)
            check_equal(sort_order(app), (DISTANCE, True), "Sort order")
            wait_for_callsigns(app, ["W6XYZ", "K1ABC", "VK5DGR"])
            app.click_column(LIST, DISTANCE)
            wait_for_callsigns(app, ["VK5DGR", "K1ABC", "W6XYZ"])

            # The list stays sorted as stations come and go...
            server.station("JA1XYZ", "PM95").set_frequency(21313000)
            wait_for_callsigns(app, ["VK5DGR", "JA1XYZ", "K1ABC", "W6XYZ"])

            # ...and when the window's closed and opened again.
            app.click("reporter.btnClose")
            app.wait_for_window_closed("reporter")
            open_reporter(app)
            check_equal(sort_order(app), (DISTANCE, False), "Sort order after reopening")
            wait_for_callsigns(app, ["VK5DGR", "JA1XYZ", "K1ABC", "W6XYZ"])

            quit_and_check_log(app)


def test_band_filter():
    """The list can be limited to one band, or to wherever FreeDV is."""
    with ReporterServer() as server:
        for callsign, frequency in [("K1ABC", 14236000), ("W2DEF", 14240000), ("VK5DGR", 7177000),
                                    ("W6XYZ", 28330000), ("N7GHI", 50160000), ("G0ABC", 5403500)]:
            server.station(callsign, "FN42").set_frequency(frequency)
        everyone = ["G0ABC", "VK5DGR", "K1ABC", "W2DEF", "W6XYZ", "N7GHI"]

        with freedvtest.start(settings=reporter_settings(server.hostname)) as app:
            open_reporter(app)
            check_equal(app.get("reporter.cbBandFilter")["value"], "All", "Band filter")
            wait_for_callsigns(app, everyone)

            for band, expected in [("20 m", ["K1ABC", "W2DEF"]), ("40 m", ["VK5DGR"]), ("60 m", ["G0ABC"]),
                                   ("10 m", ["W6XYZ"]), (">= 6 m", ["N7GHI"]), ("80 m", []), ("All", everyone)]:
                app.set_value("reporter.cbBandFilter", band)
                wait_for_callsigns(app, expected)

            # A station that changes band moves in or out of view.
            app.set_value("reporter.cbBandFilter", "40 m")
            wait_for_callsigns(app, ["VK5DGR"])
            w6xyz = server.station("W6XYZ", "DM13")
            w6xyz.set_frequency(7200000)
            wait_for_callsigns(app, ["VK5DGR", "W6XYZ"])
            w6xyz.set_frequency(18118000)
            wait_for_callsigns(app, ["VK5DGR"])
            w6xyz.disconnect()

            # Tracking: follow the band that FreeDV is on (20 m here)...
            check_equal(app.get("reporter.ckTrackFrequency")["value"], False, "Tracking")
            for name in ["reporter.rbTrackFreqBand", "reporter.rbTrackExactFreq"]:
                check_equal(app.get(name)["enabled"], False, name + " enabled")
            app.set_value("reporter.ckTrackFrequency", True)
            check_equal(app.get("reporter.cbBandFilter")["enabled"], False, "Band filter enabled while tracking")
            check_equal(app.get("reporter.rbTrackFreqBand")["value"], True, "Tracking by band")
            for name in ["reporter.rbTrackFreqBand", "reporter.rbTrackExactFreq"]:
                check_equal(app.get(name)["enabled"], True, name + " enabled")
            wait_for_callsigns(app, ["K1ABC", "W2DEF"])

            # ...or only its exact frequency.
            app.click("reporter.rbTrackExactFreq")
            wait_for_callsigns(app, ["K1ABC"])
            app.click("reporter.rbTrackFreqBand")
            wait_for_callsigns(app, ["K1ABC", "W2DEF"])

            # Changing FreeDV's frequency changes what's being tracked.
            app.set_value("main.cboReportFrequency", "7.1770")
            wait_for_callsigns(app, ["VK5DGR"])
            app.set_value("main.cboReportFrequency", "14.2400")
            wait_for_callsigns(app, ["K1ABC", "W2DEF"])
            app.activate("reporter")
            app.click("reporter.rbTrackExactFreq")
            wait_for_callsigns(app, ["W2DEF"])

            # Without tracking, it's back to the band that was chosen.
            app.set_value("reporter.ckTrackFrequency", False)
            check_equal(app.get("reporter.cbBandFilter")["enabled"], True, "Band filter enabled")
            wait_for_callsigns(app, ["VK5DGR"])

            quit_and_check_log(app)


def test_column_filters():
    """Right-clicking a column's heading filters the list by that column."""
    config_dir = tempfile.mkdtemp(prefix="freedvtest-config-")
    try:
        config = os.path.join(config_dir, "freedv.conf")
        with ReporterServer() as server:
            for callsign, grid_square, frequency in [("K1ABC", "FN42", 14236000), ("VK5DGR", "PF95", 7177000),
                                                     ("W6XYZ", "DM13", 28330000)]:
                server.station(callsign, grid_square).set_frequency(frequency)
            everyone = ["VK5DGR", "K1ABC", "W6XYZ"]

            def set_filter(app, column, operator, value, existing=None):
                quick_filter(app, column, operator, value, existing)

            freedvtest.write_config(config, reporter_settings(server.hostname))
            with freedvtest.start(config=config) as app:
                open_reporter(app)
                wait_for_callsigns(app, everyone)

                def checked(column):
                    return [entry["label"] for entry in app.column_context_menu(LIST, column) if entry["checked"]]

                # The menu offers the comparisons that suit the column;
                # nothing is ticked, and there's no filter to clear, at first.
                items = app.column_context_menu(LIST, CALLSIGN)
                check_equal([entry["label"] for entry in items], TEXT_COMPARISONS + [REMOVE_COLUMN, CLEAR_QUICK_FILTER, SAVE_FILTER],
                            "Filter menu")
                check_equal(checked(CALLSIGN), [], "Filters in use")
                check_equal([entry["enabled"] for entry in items[-3:]], [False] * 3,
                            "Remove this column, Clear Quick Filter and Save enabled")
                check_filter_button(app, "SF", on=False)
                check_quick_button(app, on=False)
                # With none, clicking QF leaves it off, and its tooltip says how
                # to make one.
                app.click("reporter.btnQuickFilter")
                check_quick_button(app, on=False)
                check_equal(app.get("reporter.btnQuickFilter")["tooltip"],
                            "Quick Filter: none (right-click a column heading to set one)", "QF button's tooltip")

                # Filtering by callsign leaves only the matching ones.
                set_filter(app, CALLSIGN, "Is", "K1ABC")
                wait_for_callsigns(app, ["K1ABC"])
                check("Callsign" in filtered_columns(app), "The filtered column isn't marked: %r" % filtered_columns(app))
                items = app.column_context_menu(LIST, CALLSIGN)
                check_equal(checked(CALLSIGN), ["Is"], "Filters in use")
                check_equal([entry["enabled"] for entry in items[-3:]], [True] * 3,
                            "Remove this column, Clear Quick Filter and Save enabled")
                check_filter_button(app, "SF", on=False)
                check_quick_button(app, on=True)
                check(app.get("reporter.btnQuickFilter")["tooltip"].startswith("Quick Filter: Callsign\n\n"),
                      "Quick Filter button's tooltip: %r" % app.get("reporter.btnQuickFilter")["tooltip"])

                # Turned off, it's kept: every station shows, and the heading
                # still has its funnel, to turn back on.
                app.click("reporter.btnQuickFilter")
                wait_for_callsigns(app, everyone)
                check_quick_button(app, on=False)
                check_equal(app.menu_enabled("Manage Filters/" + SAVE_FILTER, window="reporter"), False,
                            "Save enabled with the Quick Filter off")
                check("Callsign" in filtered_columns(app), "The filtered column isn't marked: %r" % filtered_columns(app))
                check_heading_tooltips(app, {"Callsign": "Quick Filter (off): is K1ABC"},
                                       "Heading tooltips while off")
                app.click("reporter.btnQuickFilter")
                wait_for_callsigns(app, ["K1ABC"])
                check_quick_button(app, on=True)

                # Changing it while it's off turns it back on.
                app.click("reporter.btnQuickFilter")
                wait_for_callsigns(app, everyone)

                # The filter value can be changed from the menu.
                set_filter(app, CALLSIGN, "Is", "VK5DGR", existing="K1ABC")
                wait_for_callsigns(app, ["VK5DGR"])
                check_quick_button(app, on=True)
                app.column_context_menu(LIST, CALLSIGN, choose=REMOVE_COLUMN)
                wait_for_callsigns(app, everyone)

                # Text comparisons on the status and message columns. A
                # column can have several, all of which have to be met.
                set_filter(app, STATUS, "Is not", "TX")
                wait_for_callsigns(app, everyone)
                set_filter(app, STATUS, "Is", "TX")
                wait_for_callsigns(app, [])
                check_equal(checked(STATUS), ["Is", "Is not"], "Status filters in use")
                app.column_context_menu(LIST, STATUS, choose=REMOVE_COLUMN)
                wait_for_callsigns(app, everyone)

                set_filter(app, MESSAGE, "Is", "73")
                wait_for_callsigns(app, [])
                app.column_context_menu(LIST, MESSAGE, choose=REMOVE_COLUMN)
                wait_for_callsigns(app, everyone)

                # Numbers can be filtered too, and two comparisons make a
                # range.
                set_filter(app, DISTANCE, ">= (Greater or equal to)", "4000")
                wait_for_callsigns(app, ["VK5DGR", "K1ABC"])
                set_filter(app, DISTANCE, "<  (Less than)", "10000")
                wait_for_callsigns(app, ["K1ABC"])
                check_equal(checked(DISTANCE), [">= (Greater or equal to)", "<  (Less than)"],
                            "Distance filters in use")

                # Choosing one that's ticked opens it with its value, to
                # change or remove; Cancel leaves it. Removing it removes just
                # that one. Ticked again, it starts with the value it had.
                app.column_context_menu(LIST, DISTANCE, choose=">= (Greater or equal to)")
                app.wait_for_window("@Quick Filter")
                check_equal(app.get("quickFilter.value")["value"], "4000", "The value it has")
                app.click("@Quick Filter/Cancel")
                app.wait_for_window_closed("@Quick Filter")
                app.activate("reporter")
                check_equal(checked(DISTANCE), [">= (Greater or equal to)", "<  (Less than)"],
                            "Distance filters in use after cancelling")
                app.column_context_menu(LIST, DISTANCE, choose=">= (Greater or equal to)")
                app.wait_for_window("@Quick Filter")
                app.click("quickFilter.remove")
                app.wait_for_window_closed("@Quick Filter")
                app.activate("reporter")
                wait_for_callsigns(app, ["K1ABC", "W6XYZ"])
                check_equal(checked(DISTANCE), ["<  (Less than)"], "Distance filters in use after removing one")
                app.column_context_menu(LIST, DISTANCE, choose=">= (Greater or equal to)")
                app.wait_for_window("@Quick Filter")
                check_equal(app.get("quickFilter.value")["value"], "4000", "The value it had")
                app.click("@Quick Filter/OK")
                app.wait_for_window_closed("@Quick Filter")
                app.activate("reporter")
                wait_for_callsigns(app, ["K1ABC"])

                # One with no value is unticked by choosing it again.
                app.column_context_menu(LIST, MESSAGE, choose="Starts with a number")
                wait_for_callsigns(app, [])
                app.column_context_menu(LIST, MESSAGE, choose="Starts with a number")
                wait_for_callsigns(app, ["K1ABC"])
                check_equal((checked(MESSAGE), checked(DISTANCE)),
                            ([], [">= (Greater or equal to)", "<  (Less than)"]), "Filters in use after unticking")

                # A filter on another column at the same time narrows it
                # further.
                set_filter(app, DISTANCE, "<  (Less than)", "20000", existing="10000")
                wait_for_callsigns(app, ["VK5DGR", "K1ABC"])
                set_filter(app, CALLSIGN, "Is not", "VK5DGR")
                wait_for_callsigns(app, ["K1ABC"])
                check(sorted(filtered_columns(app)) == ["Callsign", "km"],
                      "The filtered columns aren't both marked: %r" % filtered_columns(app))
                check(app.get("reporter.btnQuickFilter")["tooltip"].startswith("Quick Filter: Callsign, Distance\n\n"),
                      "Quick Filter button's tooltip: %r" % app.get("reporter.btnQuickFilter")["tooltip"])

                # Each heading's tooltip says what it's filtered by.
                check_heading_tooltips(app, {"Callsign": "Quick Filter: is not VK5DGR",
                                             "km": "Quick Filter: less than 20000km, at least 4000km"})

                # Cancelling leaves things as they were.
                app.column_context_menu(LIST, CALLSIGN, choose="Is")
                app.wait_for_window("@Quick Filter")
                app.set_value("quickFilter.value", "VK5DGR")
                app.click("@Quick Filter/Cancel")
                app.wait_for_window_closed("@Quick Filter")
                app.activate("reporter")
                wait_for_callsigns(app, ["K1ABC"])
                check_equal(checked(CALLSIGN), ["Is not"], "Filters in use after cancelling")

                # A distance has to be a number.
                app.column_context_menu(LIST, DISTANCE, choose="=  (Equal to)")
                app.wait_for_window("@Quick Filter")
                app.set_value("quickFilter.value", "far")
                app.click("@Quick Filter/OK")
                app.wait_for_window_closed("@Quick Filter")
                app.activate("reporter")
                messages = [box["message"] for box in app.message_boxes(clear=True)]
                check(len(messages) == 1 and "needs a number" in messages[0], "Messages displayed: %r" % messages)
                wait_for_callsigns(app, ["K1ABC"])

                # Clearing one leaves the other.
                app.column_context_menu(LIST, DISTANCE, choose=REMOVE_COLUMN)
                wait_for_callsigns(app, ["K1ABC", "W6XYZ"])
                app.column_context_menu(LIST, CALLSIGN, choose=REMOVE_COLUMN)
                wait_for_callsigns(app, everyone)
                check(filtered_columns(app) == [],
                      "Columns are still marked as filtered: %r" % filtered_columns(app))
                check_filter_button(app, "SF", on=False)

                # Or the whole of it from the menu.
                set_filter(app, DISTANCE, "<  (Less than)", "10000")
                set_filter(app, CALLSIGN, "Is", "K1ABC")
                wait_for_callsigns(app, ["K1ABC"])
                clear_quick_filter(app)
                wait_for_callsigns(app, everyone)
                check(filtered_columns(app) == [],
                      "Columns are still marked as filtered: %r" % filtered_columns(app))
                check_filter_button(app, "SF", on=False)

                # The filter survives closing and reopening the window.
                set_filter(app, CALLSIGN, "Is", "K1ABC")
                app.click("reporter.btnClose")
                app.wait_for_window_closed("reporter")
                open_reporter(app)
                wait_for_callsigns(app, ["K1ABC"])

                # And it can be cleared.
                app.column_context_menu(LIST, CALLSIGN, choose=REMOVE_COLUMN)
                wait_for_callsigns(app, everyone)

                # Columns of numbers and of times offer their own comparisons,
                # then the Quick Filter's removal items and Save; Last TX has Idle's
                # too.
                for column in [DISTANCE, HEADING, FREQUENCY, SNR]:
                    check_equal([entry["label"] for entry in app.column_context_menu(LIST, column)][:-3],
                                NUMBER_COMPARISONS, "Comparisons for column %d" % column)
                for column in [LAST_TX, LAST_UPDATE]:
                    check_equal([entry["label"] for entry in app.column_context_menu(LIST, column)][:-3],
                                TIME_COMPARISONS + (IDLE_COMPARISONS if column == LAST_TX else []), "Comparisons for column %d" % column)

                # A hidden column is skipped when filter markers update.
                app.menu("Show/User Message", window="reporter")
                set_filter(app, CALLSIGN, "Is not", "W6XYZ")
                wait_for_callsigns(app, ["VK5DGR", "K1ABC"])
                check("Callsign" in filtered_columns(app), "The filtered column isn't marked: %r" % filtered_columns(app))
                check("Msg" not in column_titles(app), "The hidden column is still shown")
                app.column_context_menu(LIST, CALLSIGN, choose=REMOVE_COLUMN)
                wait_for_callsigns(app, everyone)
                app.menu("Show/User Message", window="reporter")

                # Hiding a column keeps it in the Quick Filter, which says so.
                set_filter(app, MESSAGE, "Is", "73")
                wait_for_callsigns(app, [])
                app.menu("Show/User Message", window="reporter")
                time.sleep(1)
                check_equal(callsigns(app), [], "Callsigns listed with the filtered column hidden")
                check_filter_button(app, "SF", on=False)
                clear_quick_filter(app)
                wait_for_callsigns(app, everyone)
                app.menu("Show/User Message", window="reporter")

                # Band filter with frequency tracking on but exact
                # frequency off: rows follow the tracked band, and a station
                # in that band stays listed even when the exact frequency
                # being tracked is different.
                app.set_value("reporter.ckTrackFrequency", True)
                app.set_value("main.cboReportFrequency", "7.1770")
                app.focus("main.cboReportFrequency", lost=True)
                app.wait_until(lambda: callsigns(app) == ["VK5DGR"], timeout=15,
                               description="only the 40 m station to be listed")
                app.set_value("main.cboReportFrequency", "14.2360")
                app.focus("main.cboReportFrequency", lost=True)
                app.wait_until(lambda: callsigns(app) == ["K1ABC"], timeout=15,
                               description="only the 20 m station to be listed")
                app.set_value("reporter.ckTrackFrequency", False)
                app.set_value("reporter.cbBandFilter", "All")
                wait_for_callsigns(app, everyone)

                # A Quick Filter left on when FreeDV quits is there the next time.
                set_filter(app, DISTANCE, ">= (Greater or equal to)", "4000")
                wait_for_callsigns(app, ["VK5DGR", "K1ABC"])
                app.click("reporter.btnClose")
                app.wait_for_window_closed("reporter")
                quit_and_check_log(app)

            with freedvtest.start(config=config) as app:
                open_reporter(app)
                wait_for_callsigns(app, ["VK5DGR", "K1ABC"])
                check_equal(filtered_columns(app), ["km"], "Columns in the Quick Filter after restarting")
                check_heading_tooltips(app, {"km": "Quick Filter: at least 4000km"})
                check_filter_button(app, "SF", on=False)
                check_quick_button(app, on=True)

                # So is one that's off, and then there being none.
                app.click("reporter.btnQuickFilter")
                wait_for_callsigns(app, everyone)
                quit_and_check_log(app)
            with freedvtest.start(config=config) as app:
                open_reporter(app)
                wait_for_callsigns(app, everyone)
                check_quick_button(app, on=False)
                check_equal(filtered_columns(app), ["km"], "Columns in the Quick Filter after restarting")
                app.click("reporter.btnQuickFilter")
                wait_for_callsigns(app, ["VK5DGR", "K1ABC"])
                clear_quick_filter(app)
                wait_for_callsigns(app, everyone)
                quit_and_check_log(app)
            with freedvtest.start(config=config) as app:
                open_reporter(app)
                wait_for_callsigns(app, everyone)
                check_equal(filtered_columns(app), [], "Columns in the Quick Filter after clearing it")
                check_heading_tooltips(app, {})
                check_quick_button(app, on=False)
                quit_and_check_log(app)
    finally:
        shutil.rmtree(config_dir, ignore_errors=True)


def test_idle_filter():
    """Idle time, in Last TX's heading's menu: the time since a station last
    transmitted or, if it hasn't, since it connected."""
    with ReporterServer() as server:
        k1abc = server.station("K1ABC", "FN42")
        k1abc.set_frequency(14236000)
        vk5dgr = server.station("VK5DGR", "PF95")
        vk5dgr.set_frequency(14236000)
        t0 = time.monotonic()  # from when K1ABC last said anything

        # An earlier version's idle time, which was on: it isn't any more, but
        # its minutes are what an Idle condition starts with.
        settings = reporter_settings(server.hostname, **{"/Reporting/FreeDV/EnableMaxIdleFilter": True,
                                                         "/Reporting/FreeDV/MaxIdleMinutes": 45})
        with freedvtest.start(settings=settings) as app:
            open_reporter(app)
            wait_for_callsigns(app, ["K1ABC", "VK5DGR"])
            check_filter_button(app, "SF", on=False)

            app.column_context_menu(LIST, LAST_TX, choose=IDLE_COMPARISONS[0])
            app.wait_for_window("@Quick Filter")
            check_equal(app.get("quickFilter.value")["value"], "45", "The idle time to start with")
            app.set_value("quickFilter.value", "-1")
            check_equal(label(app, "quickFilter.count").strip(), "", "Count for a time that can't be used")
            app.set_value("quickFilter.value", "1")

            # Nobody's been idle for a minute yet. VK5DGR then transmits, so
            # only K1ABC goes idle, hidden by the list's own periodic sweep;
            # and, being selected, it takes the selection with it.
            remaining = 50 - (time.monotonic() - t0)
            if remaining > 0:
                time.sleep(remaining)
            vk5dgr.transmit("RADEV2", True)
            wait_for_cell(app, "VK5DGR", STATUS, "TX")
            vk5dgr.transmit("RADEV2", False)
            wait_for_cell(app, "VK5DGR", STATUS, "RX")
            app.click("@Quick Filter/OK")
            app.wait_for_window_closed("@Quick Filter")
            app.activate("reporter")
            check_equal(filtered_columns(app), ["Last TX"], "Columns in the Quick Filter")
            check_heading_tooltips(app, {"Last TX": "Quick Filter: idle less than 1 minutes"})
            check(app.get("reporter.btnQuickFilter")["tooltip"].startswith("Quick Filter: Last TX\n\n"),
                  "Quick Filter button's tooltip: %r" % app.get("reporter.btnQuickFilter")["tooltip"])
            open_filter_editor(app, SAVE_FILTER)
            check_equal(editor_rows(app), [("Idle", "less than", "1", "minutes")], "Conditions")
            check_equal(item_labels(app, "filterEditor.condition0"), ["less than", "more than"], "Idle's conditions")
            app.set_value("filterEditor.name", "Busy")
            close_filter_editor(app)
            check_filter_button(app, "SF", on=True)
            if "K1ABC" in callsigns(app):
                app.select_row(LIST, (CALLSIGN, "K1ABC"))
            wait_for_callsigns(app, ["VK5DGR"], timeout=25)
            check_equal([row[CALLSIGN] for row in app.rows(LIST) if row["selected"]], [],
                        "Selected station after its row was hidden")

            # A station that left while hidden stays gone when the filter's
            # turned off.
            k1abc.disconnect()
            app.click("reporter.btnFilter")
            time.sleep(5)  # long enough for a refresh to have run
            check_equal(callsigns(app), ["VK5DGR"], "Stations listed after leaving while hidden")

            quit_and_check_log(app)

            # The old setting's still there for an earlier version.
            saved = freedvtest.read_config(app.config_path)
            check_equal((saved.get("/Reporting/FreeDV/EnableMaxIdleFilter"), saved.get("/Reporting/FreeDV/MaxIdleMinutes")),
                        ("1", "45"), "Earlier version's idle settings")


def test_columns():
    """The Show menu chooses which columns are displayed."""
    with ReporterServer() as server:
        server.station("K1ABC", "FN42").set_frequency(14236000)

        with freedvtest.start(settings=reporter_settings(server.hostname)) as app:
            open_reporter(app)
            wait_for_callsigns(app, ["K1ABC"])

            all_columns = ["Callsign", "Locator", "km", "Hdg", "Version", "MHz", "Mode", "Status", "Msg", "Last TX",
                           "RX Call", "SNR", "Last Update"]
            menu_items = {"Version": "Version", "Hdg": "Heading", "Msg": "User Message", "Last TX": "Last TX Date",
                          "Locator": "Locator"}
            check_equal(column_titles(app), all_columns, "Columns displayed")

            hidden = []
            for title, item in menu_items.items():
                check_equal(app.menu_checked("Show/" + item, window="reporter"), True, "Show/%s checked" % item)
                app.menu("Show/" + item, window="reporter")
                hidden.append(title)
                check_equal(app.menu_checked("Show/" + item, window="reporter"), False, "Show/%s checked" % item)
                check_equal(column_titles(app), [column for column in all_columns if column not in hidden],
                            "Columns displayed")

            # What's in the other columns is unaffected.
            row = row_for(app, "K1ABC")
            check_equal((row[CALLSIGN], row[FREQUENCY]), ("K1ABC", "14.2360"), "K1ABC's row")

            for title, item in menu_items.items():
                app.menu("Show/" + item, window="reporter")
                hidden.remove(title)
                check_equal(app.menu_checked("Show/" + item, window="reporter"), True, "Show/%s checked" % item)
                check_equal(column_titles(app), [column for column in all_columns if column not in hidden],
                            "Columns displayed")

            quit_and_check_log(app)


def test_status_message():
    """FreeDV's own status message, and the list of saved ones."""
    message_box = "reporter.cbStatusMessage"
    saved_list = "reporter.lbSavedMessages"

    def saved(app):
        return [item["label"] for item in app.get(saved_list)["items"]]

    def popup(app, button):
        return {item["label"]: item["enabled"] for item in app.context_menu(button)}

    with audio_devices(), ReporterServer() as server:
        viewer = server.viewer()

        def reported_message():
            updates = viewer.events("message_update", CALLSIGN_OF_FREEDV)
            return updates[-1]["message"] if updates else None

        def wait_for_reported_message(message):
            try:
                viewer.wait_for_event("message_update", CALLSIGN_OF_FREEDV, lambda data: data["message"] == message)
            except Exception:
                check_equal(reported_message(), message, "Message reported by FreeDV")

        settings = reporter_settings(server.hostname)
        settings.update(audio_settings())
        with freedvtest.start(settings=settings) as app:
            open_reporter(app)
            start_modem(app)
            wait_for_callsigns(app, [CALLSIGN_OF_FREEDV])
            check_equal(app.get(message_box)["value"], "", "Status message")
            check_equal(saved(app), [], "Saved messages")

            # Opening the saved list with text that hasn't been saved
            # highlights nothing; closing it without a pick leaves that text
            # alone.
            # Right-clicking or pressing Delete on an empty list does nothing.
            app.set_value(message_box, "Temporary note")
            app.combo_popup(message_box, True)
            check_equal(app.get(saved_list)["selection"], -1, "Highlight in the empty saved list")
            try:
                app.context_menu(saved_list, choose="Edit message")
                check(False, "Right-clicking the empty saved list opened a menu")
            except freedvtest.CommandError as e:
                check("no popup menu appeared" in str(e), "Right-clicking the empty saved list: %s" % e)
            app.key(saved_list, "Delete")
            check_equal(saved(app), [], "Saved messages after Delete on the empty list")
            app.combo_popup(message_box, False)
            check_equal(app.get(message_box)["value"], "Temporary note", "Status message after closing the list")
            app.set_value(message_box, "")

            # With nothing typed in, there's nothing to save.
            check_equal(popup(app, "reporter.btnSend"),
                        {"Send and save message": False, "Only save message": False}, "Send button's menu")

            # Send
            app.set_value(message_box, "Testing 1 2 3")
            app.click("reporter.btnSend")
            wait_for_reported_message("Testing 1 2 3")
            wait_for_cell(app, CALLSIGN_OF_FREEDV, MESSAGE, "Testing 1 2 3")
            check_equal(saved(app), [], "Saved messages after sending")

            # Send and save
            app.set_value(message_box, "QRV 20 m")
            check_equal(popup(app, "reporter.btnSend"),
                        {"Send and save message": True, "Only save message": True}, "Send button's menu")
            app.context_menu("reporter.btnSend", choose="Send and save message")
            wait_for_reported_message("QRV 20 m")
            check_equal(saved(app), ["QRV 20 m"], "Saved messages")

            # What's already saved can't be saved again.
            check_equal(popup(app, "reporter.btnSend"),
                        {"Send and save message": False, "Only save message": False}, "Send button's menu")

            # Only save
            app.set_value(message_box, "Back in 5 minutes")
            app.context_menu("reporter.btnSend", choose="Only save message")
            check_equal(saved(app), ["Back in 5 minutes", "QRV 20 m"], "Saved messages")
            time.sleep(1)
            check_equal(reported_message(), "QRV 20 m", "Message reported by FreeDV after only saving another")

            # Clear
            app.click("reporter.btnClear")
            wait_for_reported_message("")
            check_equal(app.get(message_box)["value"], "", "Status message after clearing")
            wait_for_cell(app, CALLSIGN_OF_FREEDV, MESSAGE, "")
            check_equal(saved(app), ["Back in 5 minutes", "QRV 20 m"], "Saved messages after clearing")

            # Picking a saved message from the list puts it in the box, ready
            # to be sent.
            app.combo_popup(message_box, True)
            app.wait_until(lambda: app.get(saved_list)["shown"], description="the saved messages to be listed")
            app.click(saved_list, item=1)
            app.wait_until(lambda: app.get(message_box)["value"] == "QRV 20 m", description="the message to be chosen")
            time.sleep(1)
            check_equal(reported_message(), "", "Message reported by FreeDV after choosing a saved one")
            app.activate("reporter")
            app.click("reporter.btnSend")
            wait_for_reported_message("QRV 20 m")
            check_equal(saved(app), ["Back in 5 minutes", "QRV 20 m"], "Saved messages after sending one of them")

            # Right-clicking a saved message offers to edit or delete it, or
            # to add another.
            def saved_message_menu(item, choose):
                app.combo_popup(message_box, True)
                app.wait_until(lambda: app.get(saved_list)["shown"], description="the saved messages to be listed")
                items = app.context_menu(saved_list, item=item, choose=choose)
                check_equal([entry["label"] for entry in items], ["Edit message", "Delete message", "Add new message"],
                            "Saved message's menu")

            saved_message_menu(0, "Add new message")
            app.wait_for_window("@Add Message")
            app.set_value("@Add Message/wxTextCtrl", "73")
            app.click("@Add Message/OK")
            app.wait_for_window_closed("@Add Message")
            app.activate("reporter")
            check_equal(saved(app), ["73", "Back in 5 minutes", "QRV 20 m"], "Saved messages after adding one")

            # The one added moved the others down; editing goes by where
            # they are now.
            saved_message_menu(1, "Edit message")
            app.wait_for_window("@Edit Message")
            check_equal(app.get("@Edit Message/wxTextCtrl")["value"], "Back in 5 minutes", "Message being edited")
            app.set_value("@Edit Message/wxTextCtrl", "Back in 10 minutes")
            app.click("@Edit Message/OK")
            app.wait_for_window_closed("@Edit Message")
            app.activate("reporter")
            check_equal(saved(app), ["73", "Back in 10 minutes", "QRV 20 m"], "Saved messages after editing one")

            # Editing the message that's in the box changes it there too.
            saved_message_menu(2, "Edit message")
            app.wait_for_window("@Edit Message")
            app.set_value("@Edit Message/wxTextCtrl", "QRV 40 m")
            app.click("@Edit Message/OK")
            app.wait_for_window_closed("@Edit Message")
            app.activate("reporter")
            check_equal(saved(app), ["73", "Back in 10 minutes", "QRV 40 m"], "Saved messages after editing one")
            check_equal(app.get(message_box)["value"], "QRV 40 m", "Status message after editing it")

            saved_message_menu(0, "Delete message")
            check_equal(saved(app), ["Back in 10 minutes", "QRV 40 m"], "Saved messages after deleting one")

            # Changing one's mind, changing nothing or leaving nothing leaves
            # the list as it was, as does adding what's already there.
            def answer(title, text, button):
                app.wait_for_window("@" + title)
                if text is not None:
                    app.set_value("@%s/wxTextCtrl" % title, text)
                app.click("@%s/%s" % (title, button))
                app.wait_for_window_closed("@" + title)
                app.activate("reporter")

            for text, button in [("Something else", "Cancel"), (None, "OK"), ("", "OK"), ("   ", "OK")]:
                saved_message_menu(0, "Edit message")
                answer("Edit Message", text, button)
                check_equal(saved(app), ["Back in 10 minutes", "QRV 40 m"],
                            "Saved messages after editing one to %r and pressing %s" % (text, button))
            for text, button in [("Something else", "Cancel"), ("", "OK"), ("QRV 40 m", "OK"), ("qrv 40 m ", "OK")]:
                saved_message_menu(0, "Add new message")
                answer("Add Message", text, button)
                expected = ["Back in 10 minutes", "QRV 40 m"] + (["qrv 40 m"] if text == "qrv 40 m " else [])
                check_equal(sorted(saved(app)), sorted(expected),
                            "Saved messages after adding %r and pressing %s" % (text, button))
            saved_message_menu(saved(app).index("qrv 40 m"), "Delete message")
            check_equal(saved(app), ["Back in 10 minutes", "QRV 40 m"], "Saved messages after deleting one")

            # The Clear button's menu removes saved messages: the one in the
            # box, or all of them.
            app.activate("reporter")
            app.combo_popup(message_box, True)
            app.wait_until(lambda: app.get(saved_list)["shown"], description="the saved messages to be listed")
            app.click(saved_list, item=1)
            app.wait_until(lambda: app.get(message_box)["value"] == "QRV 40 m", description="the message to be chosen")
            app.activate("reporter")
            check_equal(popup(app, "reporter.btnClear"),
                        {"Remove selected from list": True, "Clear all messages from list": True},
                        "Clear button's menu")
            app.context_menu("reporter.btnClear", choose="Remove selected from list")
            check_equal(saved(app), ["Back in 10 minutes"], "Saved messages after removing the current one")
            # Removing the box's message when it isn't in the list clears
            # nothing.
            app.context_menu("reporter.btnClear", choose="Remove selected from list")
            check_equal(saved(app), ["Back in 10 minutes"],
                        "Saved messages after removing a message that isn't there")
            app.set_value(message_box, "One more")
            app.context_menu("reporter.btnSend", choose="Only save message")
            check_equal(saved(app), ["Back in 10 minutes", "One more"], "Saved messages")
            app.context_menu("reporter.btnClear", choose="Clear all messages from list")
            check_equal(saved(app), [], "Saved messages after clearing them all")
            # And when there's nothing typed at all.
            app.set_value(message_box, "")
            app.context_menu("reporter.btnClear", choose="Remove selected from list")
            check_equal(saved(app), [], "Saved messages after removing an empty message")

            stop_modem(app)
            quit_and_check_log(app)


def test_qsy():
    """Asking another station to change frequency, and being asked to."""
    with audio_devices(), ReporterServer() as server:
        k1abc = server.station("K1ABC", "FN42")
        k1abc.set_frequency(14240000)
        w2def = server.station("W2DEF", "FN30")
        w2def.set_frequency(FREQUENCY_OF_FREEDV)

        settings = reporter_settings(server.hostname)
        settings.update(audio_settings())
        with freedvtest.start(settings=settings) as app:
            open_reporter(app)
            wait_for_callsigns(app, ["W2DEF", "K1ABC"])

            def selected():
                return [row[CALLSIGN] for row in app.rows(LIST) if row["selected"]]

            def select(callsign):
                app.select_row(LIST, (CALLSIGN, callsign))
                check_equal(selected(), [callsign], "Selected station")
                return app.get("reporter.btnSendQSY")["enabled"]

            # Until FreeDV is started, it isn't on any frequency to ask
            # anyone to change to.
            check_equal(app.get("reporter.btnSendQSY")["enabled"], False, "Request QSY enabled with nothing selected")
            check_equal(select("K1ABC"), False, "Request QSY enabled before starting")

            start_modem(app)
            app.wait_until(lambda: CALLSIGN_OF_FREEDV in callsigns(app), description="FreeDV to be listed")

            # Only stations on another frequency can be asked.
            check_equal(select("W2DEF"), False, "Request QSY enabled for a station on the same frequency")
            check_equal(select(CALLSIGN_OF_FREEDV), False, "Request QSY enabled for FreeDV itself")
            check_equal(select("K1ABC"), True, "Request QSY enabled for a station on another frequency")

            app.click("reporter.btnSendQSY")
            request = k1abc.wait_for_event("qsy_request")
            check_equal((request["callsign"], request["frequency"]), (CALLSIGN_OF_FREEDV, FREQUENCY_OF_FREEDV),
                        "QSY request received by K1ABC")
            check_equal(w2def.events("qsy_request"), [], "QSY requests received by W2DEF")
            check_equal([box["message"] for box in app.message_boxes(clear=True)], ["QSY request sent to K1ABC"],
                        "Messages displayed")
            check_equal(selected(), [], "Selected station after requesting QSY")
            check_equal(app.get("reporter.btnSendQSY")["enabled"], False, "Request QSY enabled with nothing selected")

            # Being asked. There's no radio for FreeDV to retune, so it can
            # only say so.
            k1abc.request_qsy(CALLSIGN_OF_FREEDV, 14240000)
            app.wait_until(lambda: app.message_boxes(), description="the QSY request to be displayed")
            check_equal([box["message"] for box in app.message_boxes(clear=True)],
                        ["K1ABC has requested that you QSY to 14.2400 MHz."], "Messages displayed")
            check_equal(app.get("main.cboReportFrequency")["value"], "14.2360", "FreeDV's frequency")

            stop_modem(app)
            quit_and_check_log(app)


def test_row_actions():
    """What can be done to a station in the list with the mouse, other than
    selecting it: looking it up, copying its message and tuning to it."""
    with audio_devices(), ReporterServer() as server:
        k1abc = server.station("K1ABC", "FN42")
        k1abc.set_frequency(7177000)
        k1abc.set_message("Calling CQ on 40m")
        vk5dgr = server.station("VK5DGR", "PF95", rx_only=True)
        vk5dgr.set_frequency(14240000)

        # With a radio that FreeDV can tune: Hamlib's "Dummy" rig.
        settings = reporter_settings(server.hostname)
        settings.update(audio_settings())
        settings.update({"/Reporting/ManualFrequencyReporting": False, "/Hamlib/UseForPTT": True,
                         "/Hamlib/RigNameStr": "Hamlib Dummy"})
        with freedvtest.start(settings=settings) as app:
            open_reporter(app)
            wait_for_callsigns(app, ["K1ABC", "VK5DGR"])
            wait_for_cell(app, "K1ABC", MESSAGE, "Calling CQ on 40m")
            vk5dgr.receive("K1ABC", "RADEV2", 5)
            wait_for_cell(app, "VK5DGR", RX_CALLSIGN, "K1ABC")

            lookups = ["Lookup via QRZ", "Lookup via HamQTH", "Lookup via HamCall"]

            def menu(callsign, column, choose=None):
                app.activate("reporter")
                return [item["label"] for item in app.row_context_menu(LIST, (CALLSIGN, callsign), column, choose)]

            # Right-clicking a callsign offers places to look it up...
            check_equal(menu("K1ABC", CALLSIGN), lookups, "Menu for K1ABC's callsign")
            check_equal(app.browser_urls(), [], "Web pages opened by just looking at the menu")
            for item, url in zip(lookups, ["https://www.qrz.com/db/K1ABC", "https://www.hamqth.com/K1ABC",
                                           "https://hamcall.net/call?callsign=K1ABC"]):
                menu("K1ABC", CALLSIGN, choose=item)
                check_equal(app.browser_urls(clear=True), [url], "Web pages opened by " + item)

            # ...including the callsign of whoever a station is hearing.
            check_equal(menu("VK5DGR", RX_CALLSIGN, choose="Lookup via QRZ"), lookups, "Menu for who VK5DGR hears")
            check_equal(app.browser_urls(clear=True), ["https://www.qrz.com/db/K1ABC"], "Web pages opened")
            menu("VK5DGR", CALLSIGN, choose="Lookup via HamQTH")
            check_equal(app.browser_urls(clear=True), ["https://www.hamqth.com/VK5DGR"], "Web pages opened")

            # Right-clicking a message offers to copy it.
            check_equal(menu("K1ABC", MESSAGE, choose="Copy message"), ["Copy message"], "Menu for K1ABC's message")
            check_equal(app.clipboard(), "Calling CQ on 40m", "What's on the clipboard")
            check_equal([row[CALLSIGN] for row in app.rows(LIST) if row["selected"]], [],
                        "Selected station after right-clicking")

            # Anywhere else, there's no menu.
            for callsign, column in [("K1ABC", FREQUENCY), ("VK5DGR", MESSAGE), ("K1ABC", RX_CALLSIGN)]:
                try:
                    items = menu(callsign, column)
                    check(False, "Right-clicking column %d for %s gave a menu: %r" % (column, callsign, items))
                except freedvtest.CommandError as e:
                    check("no popup menu appeared" in str(e), "Right-clicking column %d failed: %s" % (column, e))

            # Hovering the pointer over the Message column brings up a tip
            # window holding the whole message: over a station's message,
            # over the same row again (while a tip may still be open), and
            # over a station that has no message to show, including after
            # its message has been cleared.  The list itself never reacts
            # to the pointer on its own: nothing is selected or asked for.
            for callsign in ["K1ABC", "K1ABC", "VK5DGR"]:
                app.activate("reporter")
                app.hover_row(LIST, (CALLSIGN, callsign), MESSAGE)
                time.sleep(0.5)
            vk5dgr.set_message("")
            app.wait_until(lambda: any(row[MESSAGE] == "" for row in app.rows(LIST)
                                       if row[CALLSIGN] == "VK5DGR"),
                           description="VK5DGR's message to be cleared")
            app.activate("reporter")
            app.hover_row(LIST, (CALLSIGN, "VK5DGR"), MESSAGE)
            time.sleep(0.5)
            check_equal([row[CALLSIGN] for row in app.rows(LIST) if row["selected"]], [],
                        "Selected stations after hovering messages")
            check_equal(app.message_boxes(), [], "Messages displayed by hovering")

            # What the tip window does with the mouse (its wheel handler, and
            # the click on it that selects the row behind it) isn't tested: the
            # tip isn't a window the harness can name or find among the list's
            # controls, so its own handlers can't be reached.

            # Nor does the list gaining the focus while the pointer happens to
            # be over a row, as when the window is brought to the front or a
            # tip window closes, without anything being clicked.
            for column in [CALLSIGN, MESSAGE]:
                app.activate("reporter")
                app.hover_row(LIST, (CALLSIGN, "K1ABC"), column)
                app.focus(LIST)
                time.sleep(0.5)
                check_equal([row[CALLSIGN] for row in app.rows(LIST) if row["selected"]], [],
                            "Selected stations after the list gained the focus over column %d" % column)

            # The website button opens the server's own page.
            app.click("reporter.btnWebsite")
            check_equal(app.browser_urls(clear=True), ["https://%s/" % server.hostname], "Web pages opened")
            check_equal([row[CALLSIGN] for row in app.rows(LIST) if row["selected"]], [],
                        "Selected station after opening the website")

            # Double-clicking a station does nothing without a radio to tune...
            app.activate_row(LIST, (CALLSIGN, "K1ABC"))
            time.sleep(0.5)
            check_equal(app.message_boxes(), [], "Messages displayed")

            # ...and with one, takes it to where that station is.
            start_modem(app)
            app.wait_until(lambda: CALLSIGN_OF_FREEDV in callsigns(app), description="FreeDV to be listed")
            # Once FreeDV has the radio, that is: on connecting to it, FreeDV
            # tunes it to the frequency chosen in the main window, which would
            # undo a double-click from before then.
            app.wait_until(lambda: app.get("main.textModeStatus")["label"] != "unk",
                           description="FreeDV to connect to the radio")
            app.select_row(LIST, (CALLSIGN, "K1ABC"))
            app.activate_row(LIST, (CALLSIGN, "K1ABC"))
            app.wait_until(lambda: app.get("main.cboReportFrequency")["value"] == "7.1770", timeout=15,
                           description="FreeDV's radio to be tuned to K1ABC's frequency")
            wait_for_cell(app, CALLSIGN_OF_FREEDV, FREQUENCY, "7.1770", timeout=45)
            check_equal([row[CALLSIGN] for row in app.rows(LIST) if row["selected"]], [],
                        "Selected station after double-clicking")
            app.activate_row(LIST, (CALLSIGN, "VK5DGR"))
            app.wait_until(lambda: app.get("main.cboReportFrequency")["value"] == "14.2400", timeout=15,
                           description="FreeDV's radio to be tuned to VK5DGR's frequency")

            stop_modem(app)
            quit_and_check_log(app)

        # Following the radio settings: with mode changes turned off and
        # frequency-only changes on, a double-click still tunes.
        only_freq = dict(settings)
        only_freq.update({"/Hamlib/EnableFreqModeChanges": False, "/Hamlib/EnableFreqChangesOnly": True})
        with freedvtest.start(settings=only_freq) as app:
            open_reporter(app)
            wait_for_callsigns(app, ["K1ABC", "VK5DGR"])
            start_modem(app)
            app.wait_until(lambda: CALLSIGN_OF_FREEDV in callsigns(app), description="FreeDV to be listed")
            app.wait_until(lambda: app.get("main.textModeStatus")["label"] != "unk",
                           description="FreeDV to connect to the radio")
            app.select_row(LIST, (CALLSIGN, "K1ABC"))
            app.activate_row(LIST, (CALLSIGN, "K1ABC"))
            app.wait_until(lambda: app.get("main.cboReportFrequency")["value"] == "7.1770", timeout=15,
                           description="the radio to be tuned to K1ABC's frequency")
            stop_modem(app)
            quit_and_check_log(app)

        # And with neither allowed, a double-click leaves the radio alone.
        no_changes = dict(settings)
        no_changes.update({"/Hamlib/EnableFreqModeChanges": False, "/Hamlib/EnableFreqChangesOnly": False})
        with freedvtest.start(settings=no_changes) as app:
            open_reporter(app)
            wait_for_callsigns(app, ["K1ABC", "VK5DGR"])
            start_modem(app)
            app.wait_until(lambda: CALLSIGN_OF_FREEDV in callsigns(app), description="FreeDV to be listed")
            app.wait_until(lambda: app.get("main.textModeStatus")["label"] != "unk",
                           description="FreeDV to connect to the radio")
            # Neither mode nor frequency changes are allowed, so the rig is
            # never tuned from its own default. Take that in before and after
            # the double-click to show that it stayed.
            time.sleep(2)
            before = app.get("main.cboReportFrequency")["value"]
            check(before != "7.1770", "Radio not already on K1ABC's frequency")
            app.select_row(LIST, (CALLSIGN, "K1ABC"))
            app.activate_row(LIST, (CALLSIGN, "K1ABC"))
            time.sleep(1)
            check_equal(app.get("main.cboReportFrequency")["value"], before, "FreeDV's frequency")
            stop_modem(app)
            quit_and_check_log(app)


def test_selected_row_then_removed():
    """A station that goes away while it's still the selected one leaves
    nothing selected, and Request QSY off with it, rather than moving the
    selection on to another station."""
    with audio_devices(), ReporterServer() as server:
        k1abc = server.station("K1ABC", "FN42")
        k1abc.set_frequency(14240000)
        vk5dgr = server.station("VK5DGR", "PF95")
        vk5dgr.set_frequency(7177000)

        settings = reporter_settings(server.hostname)
        settings.update(audio_settings())
        with freedvtest.start(settings=settings) as app:
            open_reporter(app)
            wait_for_callsigns(app, ["VK5DGR", "K1ABC"])

            # Request QSY is only on while FreeDV is running.
            start_modem(app)
            app.wait_until(lambda: CALLSIGN_OF_FREEDV in callsigns(app), description="FreeDV to be listed")

            def selected():
                return [row[CALLSIGN] for row in app.rows(LIST) if row["selected"]]

            def qsy_enabled():
                return app.get("reporter.btnSendQSY")["enabled"]

            # On another frequency from FreeDV's, so that Request QSY is on
            # while it's selected.
            app.select_row(LIST, (CALLSIGN, "K1ABC"))
            check_equal(selected(), ["K1ABC"], "Selected station before leaving")
            check_equal(qsy_enabled(), True, "Request QSY enabled before K1ABC left")
            k1abc.disconnect()
            app.wait_until(lambda: "K1ABC" not in callsigns(app), timeout=15, description="K1ABC to go")
            app.wait_until(lambda: not qsy_enabled(), timeout=5,
                           description="Request QSY to turn off after K1ABC left")
            check_equal(selected(), [], "Selected stations after the selected one left")

            # The selected station moving out of the band being shown goes the
            # same way, without the server ever saying it left.
            app.set_value("reporter.cbBandFilter", "40 m")
            wait_for_callsigns(app, ["VK5DGR"])
            app.select_row(LIST, (CALLSIGN, "VK5DGR"))
            check_equal(selected(), ["VK5DGR"], "Selected station before moving bands")
            check_equal(qsy_enabled(), True, "Request QSY enabled before VK5DGR moved bands")
            vk5dgr.set_frequency(14236000)
            app.wait_until(lambda: "VK5DGR" not in callsigns(app), timeout=15, description="VK5DGR to go")
            app.wait_until(lambda: not qsy_enabled(), timeout=5,
                           description="Request QSY to turn off after VK5DGR moved bands")
            check_equal(selected(), [], "Selected stations after the selected one moved bands")

            stop_modem(app)
            quit_and_check_log(app)


def test_turn_off():
    """The main window's button for going off FreeDV Reporter for a while."""
    with audio_devices(), ReporterServer() as server:
        watcher = server.viewer()
        settings = reporter_settings(server.hostname)
        settings.update(audio_settings())
        with freedvtest.start(settings=settings) as app:
            app.wait_for_window("main")
            button = "main.btnReporterHidden"
            check_equal((label(app, button), app.get(button)["value"]), ("Turn Off", False), "Button to begin with")

            def listed():
                return CALLSIGN_OF_FREEDV in watcher.callsigns()

            # Pressed before starting, it's only a note of what's wanted.
            app.click(button)
            check_equal((label(app, button), app.get(button)["value"]), ("Turn On", True), "Button while stopped")
            app.click(button)
            check_equal((label(app, button), app.get(button)["value"]), ("Turn Off", False), "Button while stopped")

            start_modem_only(app)
            app.wait_until(listed, timeout=15, description="FreeDV to be listed on the server")
            check_equal(app.get(button)["enabled"], True, "Button enabled while reporting")

            app.click(button)
            check_equal((label(app, button), app.get(button)["value"]), ("Turn On", True), "Button once turned off")
            app.wait_until(lambda: not listed(), timeout=15, description="FreeDV to leave the server's list")
            check_equal(app.state()["config"]["reporting"]["freedvReporterForcedOff"], True, "Turned off")

            app.click(button)
            check_equal((label(app, button), app.get(button)["value"]), ("Turn Off", False), "Button once back on")
            app.wait_until(listed, timeout=15, description="FreeDV to be listed on the server again")

            # Left off, it stays off through a stop and start...
            app.click(button)
            app.wait_until(lambda: not listed(), timeout=15, description="FreeDV to leave the server's list")
            stop_modem(app)
            check_equal(label(app, button), "Turn On", "Button's label after stopping")
            start_modem_only(app)
            time.sleep(3)
            check_equal(listed(), False, "Listed on the server after starting while turned off")

            # ...until it's turned back on.
            app.click(button)
            app.wait_until(listed, timeout=15, description="FreeDV to be listed on the server once turned on")
            stop_modem(app)
            quit_and_check_log(app)


def change_settings(app, tab, **values):
    """Changes settings in the Settings window, and waits for FreeDV to have
    applied them."""
    app.menu("Settings/Edit Settings...")
    app.wait_for_window("settings")
    app.set_value("settings.notebook", tab)
    for name, value in values.items():
        app.set_value("settings." + name, value)
    app.click("settings.sdbSizer5OK")
    app.wait_for_window_closed("settings")
    app.wait_until(lambda: app.get("main.btnOnOff")["enabled"], description="the settings to be applied")


def test_settings_while_running():
    """Reporting settings changed while FreeDV is running take effect without
    stopping it: it reconnects to the server with them."""
    new_callsign = "AB2YYY"
    with audio_devices(), ReporterServer() as server:
        watcher = server.viewer()
        settings = reporter_settings(server.hostname)
        settings.update(audio_settings())
        with freedvtest.start(settings=settings) as app:
            app.wait_for_window("main")
            start_modem_only(app)
            app.wait_until(lambda: CALLSIGN_OF_FREEDV in watcher.callsigns(), timeout=15,
                           description="FreeDV to be listed on the server")

            # A new callsign: listed as that instead.
            change_settings(app, "Reporting", txt_callsign=new_callsign)
            check(app.state()["running"], "Changing the callsign stopped FreeDV")
            app.wait_until(lambda: new_callsign in watcher.callsigns() and
                           CALLSIGN_OF_FREEDV not in watcher.callsigns(),
                           timeout=15, description="FreeDV to be listed under its new callsign")

            # Off FreeDV Reporter...
            change_settings(app, "Reporting", ckboxFreeDVReporterEnable=False)
            app.wait_until(lambda: new_callsign not in watcher.callsigns(), timeout=15,
                           description="FreeDV to leave the server's list")

            # ...and back on.
            change_settings(app, "Reporting", ckboxFreeDVReporterEnable=True)
            app.wait_until(lambda: new_callsign in watcher.callsigns(), timeout=15,
                           description="FreeDV to be listed on the server again")
            check(app.state()["running"], "Changing reporting settings stopped FreeDV")

            stop_modem(app)
            quit_and_check_log(app)


def test_off_at_start():
    """Left off FreeDV Reporter the last time, FreeDV starts out that way."""
    with audio_devices(), ReporterServer() as server:
        watcher = server.viewer()
        settings = reporter_settings(server.hostname, **{"/Reporting/FreeDV/ForcedOff": True})
        settings.update(audio_settings())
        with freedvtest.start(settings=settings) as app:
            app.wait_for_window("main")
            button = "main.btnReporterHidden"
            check_equal((label(app, button), app.get(button)["value"]), ("Turn On", True), "Button to begin with")

            start_modem_only(app)
            time.sleep(3)
            check_equal(CALLSIGN_OF_FREEDV in watcher.callsigns(), False, "Listed on the server while turned off")

            app.click(button)
            check_equal((label(app, button), app.get(button)["value"]), ("Turn Off", False), "Button once turned on")
            app.wait_until(lambda: CALLSIGN_OF_FREEDV in watcher.callsigns(), timeout=15,
                           description="FreeDV to be listed on the server once turned on")
            stop_modem(app)
            quit_and_check_log(app)
            check_equal(freedvtest.read_config(app.config_path).get("/Reporting/FreeDV/ForcedOff"), "0",
                        "Saved as turned off")


def test_force_receive_only():
    """With "Force RX Only reporting", FreeDV can still transmit, but FreeDV
    Reporter isn't told: it lists the station as receive only and never sees
    it transmit. (Issue #1703.)"""
    def transmit(app):
        check(app.get("main.btnPTT")["enabled"], "XMIT enabled")
        app.click("main.btnPTT")
        app.wait_until(lambda: app.state()["transmitting"], timeout=15, description="FreeDV to transmit")
        time.sleep(1)
        app.click("main.btnPTT")
        app.wait_until(lambda: not app.state()["transmitting"] and app.get("main.btnOnOff")["enabled"],
                       timeout=15, description="FreeDV to go back to receive")

    def as_listed(server):
        """What a viewer connecting now is told about FreeDV: whether it's
        receive only, and when it last transmitted (None if never)."""
        with server.viewer() as viewer:
            connection = viewer.wait_for_event("new_connection", CALLSIGN_OF_FREEDV)
            tx = viewer.wait_for_event("tx_report", CALLSIGN_OF_FREEDV)
            return connection["rx_only"], tx["last_tx"]

    with audio_devices(), ReporterServer() as server:
        watcher = server.viewer()
        settings = reporter_settings(server.hostname, **{"/Reporting/FreeDV/ForceReceiveOnly": True})
        settings.update(audio_settings())
        with freedvtest.start(settings=settings) as app:
            app.wait_for_window("main")
            start_modem_only(app)
            app.wait_until(lambda: CALLSIGN_OF_FREEDV in watcher.callsigns(), timeout=15,
                           description="FreeDV to be listed on the server")
            check_equal(as_listed(server), (True, None), "FreeDV as listed (receive only, last TX)")

            # Transmitting: by the XMIT button and by the PTT key, as usual...
            transmit(app)
            app.activate("main")
            app.key("main.notebook", "Space")
            app.wait_until(lambda: app.state()["transmitting"], timeout=15,
                           description="FreeDV to transmit on the PTT key")
            app.key("main.notebook", "Space")
            app.wait_until(lambda: not app.state()["transmitting"] and app.get("main.btnOnOff")["enabled"],
                           timeout=15, description="FreeDV to go back to receive on the PTT key")

            # ...but the server never hears of it.
            time.sleep(3)
            check_equal(as_listed(server), (True, None), "FreeDV as listed after transmitting")
            check_equal([data for data in watcher.events("tx_report", CALLSIGN_OF_FREEDV) if data["transmitting"]],
                        [], "TX reports seen by a viewer")

            # Turned off while running, transmitting is reported again.
            change_settings(app, "Reporting", ckboxFreeDVReporterForceReceiveOnly=False)
            app.wait_until(lambda: CALLSIGN_OF_FREEDV in watcher.callsigns() and
                           as_listed(server)[0] is False, timeout=15,
                           description="FreeDV to be listed as transmitting too")
            transmit(app)
            app.wait_until(lambda: as_listed(server)[1] is not None, timeout=15,
                           description="the server to have FreeDV's transmission")

            stop_modem(app)
            quit_and_check_log(app)


def test_qsy_with_radio():
    """Being asked to change frequency with a radio that FreeDV can retune:
    it offers to."""
    for as_khz, asked, declined, accepted in [(False, "14.2400 MHz", "14.2360", "14.2400"),
                                              (True, "14240.0 kHz", "14236.0", "14240.0")]:
        with audio_devices(), ReporterServer() as server:
            k1abc = server.station("K1ABC", "FN42")
            k1abc.set_frequency(14240000)

            settings = reporter_settings(server.hostname)
            settings.update(audio_settings())
            settings.update({"/Reporting/ManualFrequencyReporting": False, "/Hamlib/UseForPTT": True,
                             "/Hamlib/RigNameStr": "Hamlib Dummy", "/Reporting/FrequencyAsKHz": as_khz})
            with freedvtest.start(settings=settings) as app:
                open_reporter(app)
                start_modem(app)
                app.wait_until(lambda: CALLSIGN_OF_FREEDV in callsigns(app), description="FreeDV to be listed")
                app.wait_until(lambda: app.get("main.textModeStatus")["label"] != "unk",
                               description="FreeDV to connect to the radio")

                def frequency():
                    return app.get("main.cboReportFrequency")["value"].replace(",", "")

                question = "K1ABC has requested that you QSY to %s. Would you like to change to that frequency now?" \
                    % asked

                # Declined
                app.answer_next_message_box("no")
                k1abc.request_qsy(CALLSIGN_OF_FREEDV, 14240000)
                app.wait_until(lambda: app.message_boxes(), description="the QSY request to be displayed")
                check_equal([box["message"].replace(",", "") for box in app.message_boxes(clear=True)], [question],
                            "Messages displayed")
                time.sleep(1)
                check_equal(frequency(), declined, "FreeDV's frequency after declining")

                # Accepted
                app.answer_next_message_box("yes")
                k1abc.request_qsy(CALLSIGN_OF_FREEDV, 14240000)
                app.wait_until(lambda: app.message_boxes(), description="the QSY request to be displayed")
                check_equal([box["message"].replace(",", "") for box in app.message_boxes(clear=True)], [question],
                            "Messages displayed")
                app.wait_until(lambda: frequency() == accepted, timeout=15,
                               description="FreeDV to change frequency (it's on %s)" % frequency())
                wait_for_cell(app, CALLSIGN_OF_FREEDV, FREQUENCY,
                              lambda text: text.replace(",", "").split(" ")[0] == accepted,
                              timeout=45)

                stop_modem(app)
                quit_and_check_log(app)


def test_new_callsign():
    """Changing who FreeDV reports as while it's stopped: it's listed under
    the new callsign from then on. (For changing it while running, see
    test_settings_while_running().)"""
    with audio_devices(), ReporterServer() as server:
        watcher = server.viewer()
        settings = reporter_settings(server.hostname)
        settings.update(audio_settings())
        with freedvtest.start(settings=settings) as app:
            open_reporter(app)
            start_modem(app)
            app.wait_until(lambda: watcher.callsigns() == [CALLSIGN_OF_FREEDV], timeout=15,
                           description="FreeDV to be listed on the server")

            def open_settings():
                app.menu("Settings/Edit Settings...")
                app.wait_for_window("settings")
                app.set_value("settings.notebook", "Reporting")

            def close_settings():
                app.click("settings.sdbSizer5OK")
                app.wait_for_window_closed("settings")
                check_equal(app.message_boxes(), [], "Messages displayed")

            # Settings saved without changing any of these doesn't reconnect.
            open_settings()
            for control in ["txt_callsign", "txt_grid_square", "freedvReporterHostname"]:
                check_equal(app.get("settings." + control)["enabled"], True, control + " enabled while running")
            connections = len(watcher.events("new_connection", CALLSIGN_OF_FREEDV))
            close_settings()
            time.sleep(3)
            check_equal(watcher.callsigns(), [CALLSIGN_OF_FREEDV], "Listed on the server after closing Settings")
            check_equal(len(watcher.events("new_connection", CALLSIGN_OF_FREEDV)), connections,
                        "Times FreeDV connected again after closing Settings")

            stop_modem(app)
            app.wait_until(lambda: watcher.callsigns() == [], timeout=20,
                           description="FreeDV to leave the server's list")
            open_settings()
            app.set_value("settings.txt_callsign", "ZZ9ZZZ")
            close_settings()

            start_modem(app)
            app.wait_until(lambda: watcher.callsigns() == ["ZZ9ZZZ"], timeout=20,
                           description="only ZZ9ZZZ to be listed on the server (%r is)" % watcher.callsigns())
            wait_for_callsigns(app, ["ZZ9ZZZ"])
            wait_for_cell(app, "ZZ9ZZZ", FREQUENCY, "14.2360")

            stop_modem(app)
            quit_and_check_log(app)


def test_refused_callsign():
    """A callsign FreeDV Reporter's server won't let report, saved before
    Settings checked it - here an 11 m CB callsign, as in #1662. FreeDV says
    so, once and with the reason the server gave, and the FreeDV Reporter window
    still shows the other stations instead of staying empty. Nothing of
    FreeDV's is reported. Corrected in Settings, even while running, FreeDV
    reports again. With reporting off, or with FreeDV Reporter off, nothing
    is said at all."""
    refused = "109HA2376"
    with audio_devices(), ReporterServer() as server:
        watcher = server.viewer()
        server.station("K1ABC", "FN42").set_frequency(14236000)

        # Reporting off: the server's refusal isn't anything to tell anyone.
        settings = reporter_settings(server.hostname, **{"/Reporting/Callsign": refused,
                                                         "/Reporting/Enable": False})
        with freedvtest.start(settings=settings) as app:
            open_reporter(app)
            wait_for_callsigns(app, ["K1ABC"])
            time.sleep(8)
            check_equal(app.message_boxes(), [], "Messages displayed with reporting off")
            quit_and_check_log(app)

        # Reporting on but FreeDV Reporter off: FreeDV still connects to it
        # (for the FreeDV Reporter window) with the callsign and is refused,
        # but isn't reporting there, so that's nothing to tell anyone either.
        settings = reporter_settings(server.hostname, **{"/Reporting/Callsign": refused,
                                                         "/Reporting/FreeDV/Enable": False})
        with freedvtest.start(settings=settings) as app:
            app.wait_until(lambda: "FreeDV Reporter refused to let %s report" % refused in app.log(),
                           timeout=20, description="the server to refuse the callsign")
            time.sleep(3)
            check_equal(app.message_boxes(), [], "Messages displayed with FreeDV Reporter off")
            quit_and_check_log(app)

        settings = reporter_settings(server.hostname, **{"/Reporting/Callsign": refused})
        settings.update(audio_settings())
        with freedvtest.start(settings=settings) as app:
            app.wait_until(lambda: app.message_boxes() != [], timeout=20,
                           description="FreeDV to say the server refused its callsign")
            messages = [box["message"] for box in app.message_boxes(clear=True)]
            check_equal(len(messages), 1, "Messages displayed (%r)" % messages)
            # (The server refuses by acknowledging the connection and then
            # disconnecting it, and the reason it gives is a generic one.)
            check(refused in messages[0] and "The server said: Connection refused by server" in messages[0],
                  "Message displayed is %r" % messages[0])

            # The other stations are shown regardless.
            open_reporter(app)
            wait_for_callsigns(app, ["K1ABC"])

            # Running (which is when FreeDV is listed) changes none of that,
            # and the refusal isn't repeated as FreeDV stays connected.
            start_modem(app)
            time.sleep(8)
            check_equal(app.message_boxes(), [], "Messages displayed after the refusal")
            check_equal(watcher.callsigns(), ["K1ABC"], "Stations listed on the server")

            # A callsign the server accepts, set while running, is reported.
            change_settings(app, "Reporting", txt_callsign=CALLSIGN_OF_FREEDV)
            app.wait_until(lambda: watcher.callsigns() == sorted(["K1ABC", CALLSIGN_OF_FREEDV]), timeout=30,
                           description="FreeDV to be listed on the server (%r are)" % watcher.callsigns())
            check_equal(app.message_boxes(), [], "Messages displayed after correcting the callsign")

            stop_modem(app)
            quit_and_check_log(app)


def start_modem_only(app):
    """start_modem() for when the FreeDV Reporter window isn't open."""
    app.click("main.btnOnOff")
    app.wait_until(lambda: app.get("main.btnOnOff")["enabled"], description="FreeDV to start")
    check_equal(app.message_boxes(), [], "Errors displayed on start")
    check(app.state()["running"], "FreeDV is not running after pressing Start")


def test_sort_every_column():
    """Each column can be sorted by, in both directions."""
    with ReporterServer() as server:
        # Three stations that differ in every column.
        k1abc = server.station("K1ABC", "FN42", version="alpha 3")
        k1abc.set_frequency(14236000)
        k1abc.set_message("Third")
        vk5dgr = server.station("VK5DGR", "PF95", version="alpha 1", rx_only=True)
        vk5dgr.set_frequency(7177000)
        vk5dgr.set_message("First")
        w6xyz = server.station("W6XYZ", "DM13", version="alpha 2")
        w6xyz.set_frequency(28330000)
        w6xyz.set_message("Second")

        with freedvtest.start(settings=reporter_settings(server.hostname)) as app:
            open_reporter(app)
            wait_for_callsigns(app, ["VK5DGR", "K1ABC", "W6XYZ"])
            k1abc.transmit("RADEV2", True)
            wait_for_cell(app, "K1ABC", STATUS, "TX")
            k1abc.transmit("RADEV2", False)
            wait_for_cell(app, "K1ABC", STATUS, "RX")
            # (W6XYZ a moment later, so that when each last transmitted differs.)
            time.sleep(1.1)
            w6xyz.transmit("RADEV2", True)
            wait_for_cell(app, "W6XYZ", STATUS, "TX")
            w6xyz.transmit("RADEV2", False)
            wait_for_cell(app, "W6XYZ", STATUS, "RX")
            vk5dgr.receive("K1ABC", "RADEV2", 12)
            wait_for_cell(app, "VK5DGR", RX_CALLSIGN, "K1ABC")
            w6xyz.receive("AB1CD", "RADEV2", 3)
            wait_for_cell(app, "W6XYZ", RX_CALLSIGN, "AB1CD")

            # Where sorting by a column is known to put them.
            expected = {
                CALLSIGN: ["K1ABC", "VK5DGR", "W6XYZ"],
                LOCATOR: ["W6XYZ", "K1ABC", "VK5DGR"],        # DM13, FN42, PF95
                DISTANCE: ["W6XYZ", "K1ABC", "VK5DGR"],
                VERSION: ["VK5DGR", "W6XYZ", "K1ABC"],
                FREQUENCY: ["VK5DGR", "K1ABC", "W6XYZ"],
                MESSAGE: ["VK5DGR", "W6XYZ", "K1ABC"],        # First, Second, Third
                LAST_TX: ["VK5DGR", "K1ABC", "W6XYZ"],        # never, then the order they did
                SNR: ["K1ABC", "W6XYZ", "VK5DGR"],             # not heard, 3, 12
                STATUS: ["K1ABC", "W6XYZ", "VK5DGR"],          # two RX, in the order
                                                               # they joined, then RX Only
                TX_MODE: ["VK5DGR", "K1ABC", "W6XYZ"],         # none, then two the same
                RX_CALLSIGN: ["K1ABC", "W6XYZ", "VK5DGR"],     # none, AB1CD, K1ABC
            }
            for column in app.columns(LIST):
                if column["title"].strip() == "":
                    continue  # what fills the space to the right of the last column
                column_id = column["id"]
                app.click_column(LIST, column_id)
                check_equal(sort_order(app), (column_id, True), "Sort order after clicking %r" % column["title"])
                ascending = callsigns(app)
                check_equal(sorted(ascending), ["K1ABC", "VK5DGR", "W6XYZ"], "Callsigns listed")
                if column_id in expected:
                    wait_for_callsigns(app, expected[column_id])

                # The numeric columns really are sorted by the number rather
                # than by the text shown.
                if column_id in (DISTANCE, HEADING):
                    shown = [number(row[column_id]) for row in app.rows(LIST)]
                    check_equal(shown, sorted(shown), "%s listed ascending" % column["title"])

                app.click_column(LIST, column_id)
                check_equal(sort_order(app), (column_id, False), "Sort order after clicking %r again"
                            % column["title"])
                descending = callsigns(app)
                check_equal(sorted(descending), ["K1ABC", "VK5DGR", "W6XYZ"], "Callsigns listed")
                if column_id in expected:
                    wait_for_callsigns(app, list(reversed(expected[column_id])))

            quit_and_check_log(app)


def test_tied_and_missing_times():
    """Sorting by the time columns when the server gives every station the
    same timestamp, and when one of them gets none at all. A station without
    a time sorts before those with one; those with the same time (and, here,
    the same connect time) are kept in an order by the rows themselves."""
    os.environ["FREEDVTEST_REPORTER_FIXED_TIME"] = "2026-01-01T00:00:00+00:00"
    os.environ["FREEDVTEST_REPORTER_BAD_TIME_CALLSIGN"] = "W6XYZ"
    try:
        with ReporterServer() as server:
            k1abc = server.station("K1ABC", "FN42")
            k1abc.set_frequency(14236000)
            vk5dgr = server.station("VK5DGR", "PF95")              # never transmits
            vk5dgr.set_frequency(7177000)
            w6xyz = server.station("W6XYZ", "DM13")                # no last update sent
            w6xyz.set_frequency(28330000)

            with freedvtest.start(settings=reporter_settings(server.hostname)) as app:
                open_reporter(app)
                app.wait_until(lambda: sorted(callsigns(app)) == ["K1ABC", "VK5DGR", "W6XYZ"],
                               timeout=15, description="the three stations to be listed")
                k1abc.transmit("RADEV2", True)
                wait_for_cell(app, "K1ABC", STATUS, "TX")
                k1abc.transmit("RADEV2", False)
                wait_for_cell(app, "K1ABC", STATUS, "RX")

                # Only K1ABC has transmitted, so it's the only one with a last
                # TX time; only W6XYZ has no last update. Each of them is at
                # the end it belongs at, and the two that tie are between in
                # either order.
                def check_at_end(column, ascending, callsign, at_top):
                    description = "%s %s when sorted %s by column %d" % (
                        callsign, "first" if at_top else "last",
                        "ascending" if ascending else "descending", column)
                    check_equal(sort_order(app), (column, ascending), "Sort order")
                    try:
                        app.wait_until(lambda: callsigns(app)[0 if at_top else -1] == callsign,
                                       timeout=5, description=description)
                    except freedvtest.FreeDVError:
                        check(False, "%s (listed: %s)" % (description, ", ".join(callsigns(app))))
                    check_equal(sorted(callsigns(app)), ["K1ABC", "VK5DGR", "W6XYZ"], "Rows listed")

                for column, callsign, first_ascending in ((LAST_TX, "K1ABC", False),
                                                          (LAST_UPDATE, "W6XYZ", True)):
                    app.click_column(LIST, column)
                    check_at_end(column, True, callsign, first_ascending)
                    app.click_column(LIST, column)
                    check_at_end(column, False, callsign, not first_ascending)

                check_equal(app.quit(), 0, "FreeDV's exit code")
    finally:
        del os.environ["FREEDVTEST_REPORTER_FIXED_TIME"]
        del os.environ["FREEDVTEST_REPORTER_BAD_TIME_CALLSIGN"]


def test_display_options():
    """Distances in miles, directions as compass points and times in UTC,
    and what's shown when where someone is can't be worked out."""
    with ReporterServer() as server:
        server.station("K1ABC", "FN42").set_frequency(14236000)
        server.station("W6XYZ", "DM12").set_frequency(14236000)    # the same square as FreeDV
        server.station("N0WHR", "!!").set_frequency(14236000)      # nowhere there is
        everyone = ["K1ABC", "N0WHR", "W6XYZ"]

        def listed(app):
            open_reporter(app)
            app.click_column(LIST, CALLSIGN)
            app.wait_until(lambda: callsigns(app) == everyone, timeout=15, description="everyone to be listed")
            return {row[CALLSIGN]: row for row in app.rows(LIST)}

        # As it comes: kilometres and degrees.
        with freedvtest.start(settings=reporter_settings(server.hostname)) as app:
            rows = listed(app)
            check(4000 < number(rows["K1ABC"][DISTANCE]) < 4300, "K1ABC is %s km away" % rows["K1ABC"][DISTANCE])
            check(50 < number(rows["K1ABC"][HEADING]) < 75, "K1ABC is at %s degrees" % rows["K1ABC"][HEADING])
            check_equal((rows["W6XYZ"][DISTANCE].strip(), rows["W6XYZ"][HEADING].strip()), ("0", ""),
                        "Distance and direction to the same square")
            check_equal((rows["N0WHR"][DISTANCE].strip(), rows["N0WHR"][HEADING].strip()), ("", ""),
                        "Distance and direction to nowhere")

            # Nor once the list has been redone (as changing the band filter
            # does), which used to give a direction of 0.
            app.set_value("reporter.cbBandFilter", "20 m")
            app.set_value("reporter.cbBandFilter", "All")
            rows = {row[CALLSIGN]: row for row in app.rows(LIST)}
            check_equal((rows["N0WHR"][DISTANCE].strip(), rows["N0WHR"][HEADING].strip()), ("", ""),
                        "Distance and direction to nowhere after the list was redone")
            local_time = rows["K1ABC"][LAST_UPDATE]
            quit_and_check_log(app)

        # Miles, compass points and UTC.
        options = {"/Reporting/FreeDV/UseMetricDistances": False, "/Reporting/DirectionAsCardinal": True,
                   "/CallsignList/UseUTCTime": True}
        with freedvtest.start(settings=reporter_settings(server.hostname, **options)) as app:
            rows = listed(app)
            check(2500 < number(rows["K1ABC"][DISTANCE]) < 2700, "K1ABC is %s miles away" % rows["K1ABC"][DISTANCE])
            check_equal(rows["K1ABC"][HEADING].strip(), "ENE", "Direction to K1ABC")
            check_equal((rows["W6XYZ"][DISTANCE].strip(), rows["W6XYZ"][HEADING].strip()), ("0", ""),
                        "Distance and direction to the same square")
            check(rows["K1ABC"][LAST_UPDATE] != "", "K1ABC has no last update time")
            check("UTC" in rows["K1ABC"][LAST_UPDATE] or rows["K1ABC"][LAST_UPDATE] != local_time or time.timezone == 0,
                  "K1ABC's last update is %r in UTC and %r in local time" % (rows["K1ABC"][LAST_UPDATE], local_time))
            quit_and_check_log(app)

        # Without knowing where FreeDV is, nobody's distance is known.
        with freedvtest.start(settings=reporter_settings(server.hostname, **{"/Reporting/GridSquare": "??"})) as app:
            rows = listed(app)
            for callsign in everyone:
                check_equal((rows[callsign][DISTANCE].strip(), rows[callsign][HEADING].strip()), ("", ""),
                            "Distance and direction to %s" % callsign)
            quit_and_check_log(app)


def test_sorted_updates():
    """The list re-sorts itself as what it's sorted by changes, for each of
    the columns that change while a station's connected."""
    with ReporterServer() as server:
        k1abc = server.station("K1ABC", "FN42")
        k1abc.set_frequency(14236000)
        vk5dgr = server.station("VK5DGR", "PF95")
        vk5dgr.set_frequency(14236000)

        with freedvtest.start(settings=reporter_settings(server.hostname)) as app:
            open_reporter(app)
            app.wait_until(lambda: sorted(callsigns(app)) == ["K1ABC", "VK5DGR"], timeout=15,
                           description="both stations to be listed")

            def sort_by(column):
                app.click_column(LIST, column)
                check_equal(sort_order(app), (column, True), "Sort order")

            def wait_for_order(first, second, what):
                try:
                    app.wait_until(lambda: callsigns(app) == [first, second], timeout=15)
                except freedvtest.FreeDVError:
                    check_equal(callsigns(app), [first, second], "Callsigns listed after %s" % what)

            def transmit(station, mode):
                station.transmit(mode, True)
                wait_for_cell(app, station.callsign, STATUS, "TX")
                station.transmit(mode, False)
                wait_for_cell(app, station.callsign, STATUS, "RX")

            # Who's transmitting
            sort_by(STATUS)
            k1abc.transmit("RADEV2", True)
            wait_for_cell(app, "K1ABC", STATUS, "TX")
            wait_for_order("VK5DGR", "K1ABC", "K1ABC began transmitting")       # RX, TX
            vk5dgr.transmit("RADEV2", True)
            wait_for_cell(app, "VK5DGR", STATUS, "TX")
            k1abc.transmit("RADEV2", False)
            wait_for_cell(app, "K1ABC", STATUS, "RX")
            wait_for_order("K1ABC", "VK5DGR", "they swapped over")
            vk5dgr.transmit("RADEV2", False)
            wait_for_cell(app, "VK5DGR", STATUS, "RX")

            # The mode last transmitted in
            sort_by(TX_MODE)
            transmit(k1abc, "RADEV2")
            transmit(vk5dgr, "700D")
            wait_for_order("VK5DGR", "K1ABC", "transmitting in 700D and RADEV2")
            transmit(vk5dgr, "RADEV2")
            wait_for_cell(app, "VK5DGR", TX_MODE, "RADEV2")
            wait_for_order("K1ABC", "VK5DGR", "VK5DGR changed to RADEV2")
            transmit(vk5dgr, "RADEV2")  # nothing that's sorted by changes
            check_equal(callsigns(app), ["K1ABC", "VK5DGR"], "Callsigns listed after transmitting again")

            # When they last transmitted
            sort_by(LAST_TX)
            wait_for_order("K1ABC", "VK5DGR", "sorting by last transmission")
            time.sleep(1.1)
            transmit(k1abc, "RADEV2")
            wait_for_order("VK5DGR", "K1ABC", "K1ABC transmitted again")

            # Who they last received, and how well
            sort_by(RX_CALLSIGN)
            k1abc.receive("ZL1ZZ", "RADEV2", 20)
            wait_for_cell(app, "K1ABC", RX_CALLSIGN, "ZL1ZZ")
            vk5dgr.receive("AA1AA", "RADEV2", -3)
            wait_for_cell(app, "VK5DGR", RX_CALLSIGN, "AA1AA")
            wait_for_order("VK5DGR", "K1ABC", "receiving AA1AA and ZL1ZZ")
            vk5dgr.receive("ZZ9ZZ", "RADEV2", -3)
            wait_for_cell(app, "VK5DGR", RX_CALLSIGN, "ZZ9ZZ")
            wait_for_order("K1ABC", "VK5DGR", "VK5DGR received ZZ9ZZ")
            vk5dgr.receive("ZZ9ZZ", "RADEV2", -3)  # the same again

            sort_by(SNR)
            wait_for_order("VK5DGR", "K1ABC", "sorting by SNR")                 # -3, 20
            vk5dgr.receive("ZZ9ZZ", "RADEV2", 25)
            wait_for_cell(app, "VK5DGR", SNR, lambda text: text.strip() in ("25", "25.0"))
            wait_for_order("K1ABC", "VK5DGR", "VK5DGR's SNR rose to 25")
            vk5dgr.receive("ZZ9ZZ", "RADEV2", 25)

            # Receiving nothing in particular (as after changing frequency)
            # clears who and how well, sorted by either.
            k1abc.receive("", "", 0)
            wait_for_cell(app, "K1ABC", RX_CALLSIGN, lambda text: text.strip() != "ZL1ZZ")
            check(row_for(app, "K1ABC")[SNR].strip() not in ("20", "20.0"),
                  "K1ABC's SNR is still %r" % row_for(app, "K1ABC")[SNR])
            k1abc.receive("", "", 0)  # with nothing left to clear
            sort_by(RX_CALLSIGN)
            vk5dgr.receive("", "", 0)
            wait_for_cell(app, "VK5DGR", RX_CALLSIGN, lambda text: text.strip() != "ZZ9ZZ")
            check_equal(sorted(callsigns(app)), ["K1ABC", "VK5DGR"], "Callsigns listed")

            # Their messages
            sort_by(MESSAGE)
            k1abc.set_message("zebra")
            wait_for_cell(app, "K1ABC", MESSAGE, "zebra")
            vk5dgr.set_message("aardvark")
            wait_for_cell(app, "VK5DGR", MESSAGE, "aardvark")
            wait_for_order("VK5DGR", "K1ABC", "messages of aardvark and zebra")
            k1abc.set_message("Aardvark 1")
            wait_for_cell(app, "K1ABC", MESSAGE, "Aardvark 1")
            vk5dgr.set_message("zulu")
            wait_for_cell(app, "VK5DGR", MESSAGE, "zulu")
            wait_for_order("K1ABC", "VK5DGR", "messages of Aardvark 1 and zulu")
            vk5dgr.set_message("zulu")
            vk5dgr.set_message("")
            wait_for_cell(app, "VK5DGR", MESSAGE, "")
            vk5dgr.set_message("")
            check_equal(sorted(callsigns(app)), ["K1ABC", "VK5DGR"], "Callsigns listed")

            quit_and_check_log(app)


def test_updates_while_sorted():
    """Stations updating while the list is sorted by a column: changes to
    what it's sorted by, changes to something else, changes that change
    nothing at all, updates to stations hidden by the band filter, and two
    stations identical apart from when they joined."""
    with ReporterServer() as server:
        k1abc = server.station("K1ABC", "FN42")
        k1abc.set_frequency(14250000)
        k1abc.set_message("Calling CQ on 20m")
        vk5dgr = server.station("VK5DGR", "PF95", rx_only=True)
        vk5dgr.set_frequency(7177000)
        w6xyz = server.station("W6XYZ", "DM12")     # FreeDV's own square
        w6xyz.set_frequency(28330000)
        badgrd = server.station("BAD1G", "AA1A")   # not a locator
        badgrd.set_frequency(21074000)
        tie1 = server.station("T1E", "FN42")        # the same in every
        tie1.set_frequency(14236000)                # sortable column as...
        tie2 = server.station("T2E", "FN42")        # ...T1E, apart from timing
        tie2.set_frequency(14236000)
        everyone = ["K1ABC", "VK5DGR", "W6XYZ", "BAD1G", "T1E", "T2E"]

        with freedvtest.start(settings=reporter_settings(server.hostname)) as app:
            open_reporter(app)
            app.wait_until(lambda: sorted(callsigns(app)) == sorted(everyone), timeout=20,
                           description="all the stations to be listed")

            def sort_by(column, ascending=True):
                app.click_column(LIST, column)
                check_equal(sort_order(app), (column, ascending), "Sort order")

            def frequencies():
                return [row[FREQUENCY] for row in app.rows(LIST)]

            def selected():
                return [row[CALLSIGN] for row in app.rows(LIST) if row["selected"]]

            # Every station reports the same version, so sorting by it ties
            # them all: the list orders the tied ones by when they joined,
            # and the whole order reverses when descending.
            sort_by(VERSION)
            ascending = callsigns(app)
            check_equal(sorted(ascending), sorted(everyone), "Stations listed by version")
            sort_by(VERSION, ascending=False)
            check_equal(callsigns(app), list(reversed(ascending)), "Tied stations descending")

            # Sorted by frequency: the tied pair sits together in the middle.
            sort_by(FREQUENCY)
            check_equal(frequencies(), ["7.1770", "14.2360", "14.2360", "14.2500", "21.0740", "28.3300"],
                        "Frequencies listed ascending")

            # Who's transmitting: saying the same thing again changes nothing.
            sort_by(STATUS)
            k1abc.transmit("RADEV2", True)
            wait_for_cell(app, "K1ABC", STATUS, "TX")
            k1abc.transmit("RADEV2", True)  # the same as before
            time.sleep(1)
            check_equal(row_for(app, "K1ABC")[STATUS], "TX", "K1ABC's status after saying TX again")
            k1abc.transmit("RADEV2", False)
            wait_for_cell(app, "K1ABC", STATUS, "RX")
            k1abc.transmit("700E", False)  # a new mode while still receiving
            wait_for_cell(app, "K1ABC", TX_MODE, "700E")

            # The mode last used: the same mode again changes nothing.
            sort_by(TX_MODE)
            k1abc.transmit("700E", False)  # 700E was already its last mode
            time.sleep(1)
            check_equal(row_for(app, "K1ABC")[TX_MODE], "700E", "K1ABC's mode after using it again")
            k1abc.transmit("700D", True)
            wait_for_cell(app, "K1ABC", TX_MODE, "700D")
            k1abc.transmit("700D", False)
            wait_for_cell(app, "K1ABC", STATUS, "RX")
            k1abc.transmit("RADEV2", False)  # a new mode, status unchanged again
            wait_for_cell(app, "K1ABC", TX_MODE, "RADEV2")

            # When they last transmitted: rows with a time and rows without,
            # sorted in both directions.
            sort_by(LAST_TX)
            k1abc.transmit("700D", True)
            wait_for_cell(app, "K1ABC", STATUS, "TX")
            w6xyz.transmit("RADEV2", True)
            wait_for_cell(app, "W6XYZ", STATUS, "TX")
            time.sleep(1.1)
            k1abc.transmit("700D", False)
            wait_for_cell(app, "K1ABC", STATUS, "RX")
            ascending_tx = callsigns(app)
            sort_by(LAST_TX, ascending=False)
            check_equal(callsigns(app), list(reversed(ascending_tx)), "Last transmission descending")

            # Who they last received, and how well: the same reception again
            # changes nothing; receiving nothing clears both.
            sort_by(RX_CALLSIGN)
            k1abc.receive("ZL1ZZ", "RADEV2", 20)
            wait_for_cell(app, "K1ABC", RX_CALLSIGN, "ZL1ZZ")
            k1abc.receive("ZL1ZZ", "RADEV2", 20)  # the same as before
            check_equal(row_for(app, "K1ABC")[RX_CALLSIGN], "ZL1ZZ", "K1ABC's RX callsign after hearing it again")
            vk5dgr.receive("K1ABC", "RADEV2", 5)
            wait_for_cell(app, "VK5DGR", RX_CALLSIGN, "K1ABC")
            k1abc.receive("ZL1ZZ", "700E", 20)  # same callsign and SNR, new mode
            time.sleep(1)
            check_equal(row_for(app, "K1ABC")[RX_CALLSIGN], "ZL1ZZ",
                        "K1ABC's RX callsign after a mode-only reception")
            tie2.receive("K1ABC", "RADEV2", -2)  # T2E hearing someone for the first time
            wait_for_cell(app, "T2E", RX_CALLSIGN, "K1ABC")

            sort_by(SNR)
            k1abc.receive("ZL1ZZ", "RADEV2", 20)  # the same SNR again
            time.sleep(1)
            check(row_for(app, "K1ABC")[SNR].strip() in ("20", "20.0"),
                  "K1ABC's SNR after hearing it again: %r" % row_for(app, "K1ABC")[SNR])
            k1abc.receive("ZL1ZZ", "RADEV2", 25)  # the same callsign, better SNR
            wait_for_cell(app, "K1ABC", SNR, lambda text: text.strip() in ("25", "25.0"))
            k1abc.receive("", "", 0)
            wait_for_cell(app, "K1ABC", RX_CALLSIGN, lambda text: text.strip() != "ZL1ZZ")
            k1abc.receive("", "", 0)  # with nothing left to clear

            # Their messages: to something new, to the same thing, and to nothing.
            sort_by(MESSAGE)
            k1abc.set_message("CQ 20 m")
            wait_for_cell(app, "K1ABC", MESSAGE, "CQ 20 m")
            k1abc.set_message("CQ 20 m")  # the same as before
            k1abc.set_message("")
            wait_for_cell(app, "K1ABC", MESSAGE, "")
            k1abc.set_message("")  # with nothing left to clear
            time.sleep(1)
            check_equal(sorted(callsigns(app)), sorted(everyone), "Stations listed after message changes")

            # Their frequencies: a change to the same frequency moves nothing;
            # a change to a different one moves the row.
            sort_by(FREQUENCY)
            before = frequencies()
            k1abc.set_frequency(14250000)  # the frequency it already had
            time.sleep(1)
            check_equal(frequencies(), before, "Frequencies after changing to the same one")
            k1abc.set_frequency(14074000)
            moved = ["7.1770", "14.0740", "14.2360", "14.2360", "21.0740", "28.3300"]
            try:
                app.wait_until(lambda: frequencies() == moved, timeout=15)
            except freedvtest.FreeDVError:
                check_equal(frequencies(), moved, "Frequencies after moving K1ABC")

            # When they last updated: even an update that changes nothing
            # else moves the row to the end when the list is sorted by recency.
            sort_by(LAST_UPDATE)
            vk5dgr.receive("K1ABC", "RADEV2", 5)  # the same reception, freshly reported
            app.wait_until(lambda: callsigns(app)[-1] == "VK5DGR", timeout=15,
                           description="VK5DGR to be the most recently updated")

            # Band filter changes redraw and re-sort the list, so a selection
            # never survives one - whether the selected row stays listed or is
            # filtered out itself.
            app.select_row(LIST, (CALLSIGN, "T1E"))
            check_equal(selected(), ["T1E"], "Selected station")
            app.set_value("reporter.cbBandFilter", "20 m")
            app.wait_until(lambda: sorted(callsigns(app)) == ["K1ABC", "T1E", "T2E"], timeout=15,
                           description="only the 20 m stations to be listed")
            check_equal(selected(), [], "Selection dropped by the filter redraw")
            app.select_row(LIST, (CALLSIGN, "T1E"))
            check_equal(selected(), ["T1E"], "Selection re-established")
            app.set_value("reporter.cbBandFilter", "40 m")
            wait_for_callsigns(app, ["VK5DGR"])
            check_equal(selected(), [], "Selection dropped with the filtered-out row")
            app.set_value("reporter.cbBandFilter", "All")
            app.wait_until(lambda: sorted(callsigns(app)) == sorted(everyone), timeout=15,
                           description="all the stations back after the filter")

            # A station moving out of the band being filtered for while it's
            # the selected row: the selection goes with the row, even though
            # the filter itself never changes.
            app.set_value("reporter.cbBandFilter", "20 m")
            app.wait_until(lambda: sorted(callsigns(app)) == ["K1ABC", "T1E", "T2E"], timeout=15,
                           description="only the 20 m stations to be listed")
            app.select_row(LIST, (CALLSIGN, "K1ABC"))
            check_equal(selected(), ["K1ABC"], "Selected station before it moved band")
            k1abc.set_frequency(3625000)
            app.wait_until(lambda: "K1ABC" not in callsigns(app), timeout=15,
                           description="K1ABC to leave the band being filtered for")
            check("K1ABC" not in selected(), "K1ABC still selected after its row went: %r" % selected())
            app.set_value("reporter.cbBandFilter", "All")
            app.wait_until(lambda: sorted(callsigns(app)) == sorted(everyone), timeout=15,
                           description="all the stations back after the filter")

            # Updates to a hidden station appear when the filter lets it back.
            k1abc.set_frequency(21074000)
            k1abc.set_message("While hidden")
            k1abc.transmit("RADEV2", True)
            vk5dgr.receive("ZL1ZZ", "RADEV2", 10)
            time.sleep(1)
            app.set_value("reporter.cbBandFilter", "All")
            app.wait_until(lambda: sorted(callsigns(app)) == sorted(everyone), timeout=15,
                           description="all the stations back after the filter")
            wait_for_cell(app, "K1ABC", FREQUENCY, "21.0740")
            wait_for_cell(app, "K1ABC", MESSAGE, "While hidden")
            wait_for_cell(app, "K1ABC", STATUS, "TX")
            k1abc.transmit("RADEV2", False)
            wait_for_cell(app, "K1ABC", STATUS, "RX")

            # Stations leaving and rejoining in quick succession.
            k1abc.hide()
            k1abc.show()
            tie1.hide()
            tie1.show()
            time.sleep(2)
            app.wait_until(lambda: sorted(callsigns(app)) == sorted(everyone), timeout=15,
                           description="the stations back after rejoining")

            # Hovering over a message, a callsign and an RX callsign brings
            # tooltips up; over an empty cell, nothing; and the list of an
            # inactive window knows it's inactive.
            app.activate("reporter")
            app.hover_row(LIST, (CALLSIGN, "K1ABC"), MESSAGE)
            time.sleep(0.5)
            app.hover_row(LIST, (CALLSIGN, "W6XYZ"), MESSAGE)
            time.sleep(0.5)
            app.hover_row(LIST, (CALLSIGN, "K1ABC"), CALLSIGN)
            time.sleep(0.5)
            app.hover_row(LIST, (CALLSIGN, "VK5DGR"), RX_CALLSIGN)
            time.sleep(0.5)
            app.activate("main")
            app.hover_row(LIST, (CALLSIGN, "K1ABC"), CALLSIGN)
            time.sleep(0.5)
            app.activate("reporter")

            quit_and_check_log(app)

        # With directions as compass points, a filter change that rebuilds
        # every row keeps them as points rather than degrees.
        with freedvtest.start(settings=reporter_settings(server.hostname, **{"/Reporting/DirectionAsCardinal": True})) as app:
            open_reporter(app)
            app.wait_until(lambda: sorted(callsigns(app)) == sorted(everyone), timeout=20,
                           description="all the stations to be listed")
            wait_for_cell(app, "T1E", HEADING, lambda text: text.strip() == "ENE")
            app.set_value("reporter.cbBandFilter", "20 m")
            app.wait_until(lambda: sorted(callsigns(app)) == ["T1E", "T2E"], timeout=15,
                           description="only the 20 m stations to be listed")
            app.set_value("reporter.cbBandFilter", "All")
            app.wait_until(lambda: sorted(callsigns(app)) == sorted(everyone), timeout=15,
                           description="all the stations back after the filter")
            wait_for_cell(app, "T1E", HEADING, lambda text: text.strip() == "ENE")
            check_equal(row_for(app, "W6XYZ")[HEADING].strip(), "", "Heading to a station in the same square")
            quit_and_check_log(app)

        # With FreeDV's own grid square unusable, no row gets a distance or
        # heading, however the list is rebuilt.
        with freedvtest.start(settings=reporter_settings(server.hostname, **{"/Reporting/GridSquare": "AA1A"})) as app:
            open_reporter(app)
            app.wait_until(lambda: sorted(callsigns(app)) == sorted(everyone), timeout=20,
                           description="all the stations to be listed")
            app.set_value("reporter.cbBandFilter", "20 m")
            app.wait_until(lambda: sorted(callsigns(app)) == ["T1E", "T2E"], timeout=15,
                           description="only the 20 m stations to be listed")
            app.set_value("reporter.cbBandFilter", "All")
            app.wait_until(lambda: sorted(callsigns(app)) == sorted(everyone), timeout=15,
                           description="all the stations back after the filter")
            check_equal(row_for(app, "K1ABC")[DISTANCE].strip(), "", "Distance with an unusable own square")
            check_equal(row_for(app, "K1ABC")[HEADING].strip(), "", "Heading with an unusable own square")
            quit_and_check_log(app)


EXAMPLE_FILTERS = {"Near": "Near  \u2013  Within 1000km", "NoRX": "NoRX  \u2013  Hide RX-only stations",
                   "TX30": "TX30  \u2013  Transmitted in the last 30 minutes"}


def item_labels(app, name):
    """The labels of a choice's or combo box's items."""
    return [item["label"] for item in app.get(name)["items"]]


def quick_filter(app, column, comparison, value, existing=None):
    """Sets a Quick Filter condition from a column's heading. If it's set
    already (to existing), choosing it opens it with that value."""
    app.column_context_menu(LIST, column, choose=comparison)
    app.wait_for_window("@Quick Filter")
    if existing is not None:
        check_equal(app.get("quickFilter.value")["value"], existing, "Existing filter value")
    app.set_value("quickFilter.value", value)
    app.click("@Quick Filter/OK")
    app.wait_for_window_closed("@Quick Filter")
    app.activate("reporter")


def open_filter_editor(app, item):
    app.menu("Manage Filters/" + item, window="reporter")
    app.wait_for_window("filterEditor")


def close_filter_editor(app, button="btnSave"):
    app.click("filterEditor." + button)
    app.wait_for_window_closed("filterEditor")
    app.activate("reporter")


def editor_rows(app):
    """The editor's conditions as (option, condition, value, unit)."""
    names = {widget["name"] for widget in app.widgets("filterEditor")}
    rows = []
    while "filterEditor.option%d" % len(rows) in names:
        index = len(rows)
        rows.append(tuple(app.get("filterEditor.%s%d" % (part, index))[key]
                          for part, key in [("option", "value"), ("condition", "value"), ("value", "value"),
                                            ("unit", "label")]))
    return rows


def wait_for_editor_rows(app, count):
    def rows_now():
        # (Its rows can be remade while they're being read: then try again.)
        try:
            return len(editor_rows(app))
        except freedvtest.CommandError:
            return None
    app.wait_until(lambda: rows_now() == count, timeout=10, description="%d conditions" % count)


def wait_for_editor_status(app, expected):
    app.wait_until(lambda: label(app, "filterEditor.stStatus") == expected, timeout=10,
                   description="the editor to say %r (it says %r)" % (expected, label(app, "filterEditor.stStatus")))


def editor_buttons(app):
    """Whether Save and Save as new are enabled. (Apply is when Save is.)"""
    save, save_as_new, apply = (app.get("filterEditor." + button)["enabled"]
                                for button in ["btnSave", "btnSaveAsNew", "btnApply"])
    check_equal(apply, save, "Apply enabled")
    return save, save_as_new


def saved_filters(app):
    """The Saved Filters in the Filter button's menu, each with whether it's
    ticked."""
    return {item["label"]: item["checked"] for item in app.context_menu("reporter.btnFilter")}


def is_chosen(app, text):
    return saved_filters(app)[text]


def choose_filter(app, text):
    """Chooses a Saved Filter from the Filter button's menu."""
    app.context_menu("reporter.btnFilter", choose=text)


def test_filter_sets():
    """Saved Filters (#1101): the examples a new installation has, chosen from
    the Filter button's menu one at a time; turned off and on by clicking it;
    and combined with a Quick Filter, which never changes them."""
    config_dir = tempfile.mkdtemp(prefix="freedvtest-config-")
    try:
        config = os.path.join(config_dir, "freedv.conf")
        folder = os.path.join(config_dir, "filters")
        with ReporterServer() as server:
            server.station("K1ABC", "FN42").set_frequency(14236000)
            server.station("VK5DGR", "PF95", rx_only=True).set_frequency(7177000)
            server.station("W6XYZ", "DM13").set_frequency(28330000)
            everyone = ["VK5DGR", "K1ABC", "W6XYZ"]

            freedvtest.write_config(config, reporter_settings(server.hostname, **{
                "/Reporting/FreeDV/SavedFilters/Folder": folder}))
            with freedvtest.start(config=config) as app:
                open_reporter(app)
                wait_for_callsigns(app, everyone)

                # The examples, none of them in use: Edit and Delete list them,
                # and they can be exported, all the same.
                for text in EXAMPLE_FILTERS.values():
                    check_equal(is_chosen(app, text), False, "%s chosen" % text)
                check_equal(sorted(os.listdir(folder)), ["Near.fdvfilter", "NoRX.fdvfilter", "TX30.fdvfilter"],
                            "Filter files")
                check_filter_button(app, "SF", on=False)
                for item in ["Edit", "Delete", "Export..."]:
                    check_equal(app.menu_enabled("Manage Filters/" + item, window="reporter"), True,
                                "%s enabled" % item)

                # With none to turn on, clicking the button offers them too.
                app.click("reporter.btnFilter")
                check_equal([item["label"] for item in app.command("get_popup_menu")["items"]],
                            list(saved_filters(app)), "Menu from clicking the Filter button")
                check_filter_button(app, "SF", on=False)

                # Choosing one turns it on, and marks its columns. The menu's
                # shown again, with it ticked, so that more can be ticked.
                choose_filter(app, EXAMPLE_FILTERS["NoRX"])
                again = app.command("get_popup_menu")
                check_equal((again["shown"], [item["label"] for item in again["items"] if item["checked"]]),
                            (True, [EXAMPLE_FILTERS["NoRX"]]), "The menu shown again")
                wait_for_callsigns(app, ["K1ABC", "W6XYZ"])
                check_filter_button(app, "SF", on=True)
                check_equal(is_chosen(app, EXAMPLE_FILTERS["NoRX"]), True, "NoRX chosen")
                check("Status" in column_titles(app), "Columns: %r" % column_titles(app))
                check_equal(filtered_columns(app), ["Status"], "Columns in NoRX")
                check_heading_tooltips(app, {"Status": "Saved Filter \"NoRX\": is not RX Only"})
                tooltip = app.get("reporter.btnFilter")["tooltip"]
                check_equal(tooltip, "Saved Filter: NoRX (Hide RX-only stations)\n\nRight-click: choose a Saved Filter\n"
                                     "Click: Saved Filter on/off (amber = on)", "SF button's tooltip")
                for item in ["Edit", "Delete", "Export..."]:
                    check_equal(app.menu_enabled("Manage Filters/" + item, window="reporter"), True,
                                "%s enabled" % item)

                # Choosing another adds it (see test_filter_stacking); unticking
                # the first leaves just the other.
                choose_filter(app, EXAMPLE_FILTERS["Near"])
                wait_for_callsigns(app, ["W6XYZ"])
                check_equal([is_chosen(app, EXAMPLE_FILTERS[name]) for name in ["Near", "NoRX"]], [True, True],
                            "Near and NoRX chosen")
                choose_filter(app, EXAMPLE_FILTERS["NoRX"])
                wait_for_callsigns(app, ["W6XYZ"])
                check_equal([is_chosen(app, EXAMPLE_FILTERS[name]) for name in ["Near", "NoRX"]], [True, False],
                            "Near and NoRX chosen")

                # The button turns it off, still chosen, and on again.
                app.click("reporter.btnFilter")
                wait_for_callsigns(app, everyone)
                check_filter_button(app, "SF", on=False)
                check_equal(is_chosen(app, EXAMPLE_FILTERS["Near"]), True, "Near chosen when off")
                check_equal(filtered_columns(app), [], "Filtered columns when off")
                app.click("reporter.btnFilter")
                wait_for_callsigns(app, ["W6XYZ"])

                # Choosing it again unticks it, on or off, leaving none; once
                # more, and it's back.
                for on in [True, False]:
                    if not on:
                        app.click("reporter.btnFilter")
                        wait_for_callsigns(app, everyone)
                    choose_filter(app, EXAMPLE_FILTERS["Near"])
                    wait_for_callsigns(app, everyone)
                    check_filter_button(app, "SF", on=False)
                    check_equal(is_chosen(app, EXAMPLE_FILTERS["Near"]), False, "Near chosen when unticked")
                    check_equal(app.menu_enabled("Manage Filters/Edit", window="reporter"), True, "Edit enabled")
                    choose_filter(app, EXAMPLE_FILTERS["Near"])
                    wait_for_callsigns(app, ["W6XYZ"])
                    check_filter_button(app, "SF", on=True)
                    check_equal(is_chosen(app, EXAMPLE_FILTERS["Near"]), True, "Near chosen")

                # A Quick Filter goes on top, saying so; the button doesn't
                # turn it off.
                choose_filter(app, EXAMPLE_FILTERS["Near"])
                choose_filter(app, EXAMPLE_FILTERS["NoRX"])
                wait_for_callsigns(app, ["K1ABC", "W6XYZ"])
                app.column_context_menu(LIST, CALLSIGN, choose="Is not")
                app.wait_for_window("@Quick Filter")
                app.set_value("quickFilter.value", "k1abc")
                app.click("@Quick Filter/OK")
                app.wait_for_window_closed("@Quick Filter")
                app.activate("reporter")
                wait_for_callsigns(app, ["W6XYZ"])
                check_filter_button(app, "SF", on=True)
                app.click("reporter.btnFilter")
                wait_for_callsigns(app, ["VK5DGR", "W6XYZ"])
                check_filter_button(app, "SF", on=False)
                app.click("reporter.btnFilter")
                wait_for_callsigns(app, ["W6XYZ"])

                # It isn't in the Saved Filter.
                open_filter_editor(app, "Edit/NoRX")
                check_equal(editor_rows(app), [("Status", "is not", "RX Only", "")], "Conditions in the editor")
                close_filter_editor(app, "btnCancel")
                clear_quick_filter(app)
                wait_for_callsigns(app, ["K1ABC", "W6XYZ"])
                check_filter_button(app, "SF", on=True)
                quit_and_check_log(app)

            # The next time, it's as it was left.
            with freedvtest.start(config=config) as app:
                open_reporter(app)
                wait_for_callsigns(app, ["K1ABC", "W6XYZ"])
                check_equal(filtered_columns(app), ["Status"], "Filtered columns")
                check_heading_tooltips(app, {"Status": "Saved Filter \"NoRX\": is not RX Only"})
                check_filter_button(app, "SF", on=True)
                check_equal(is_chosen(app, EXAMPLE_FILTERS["NoRX"]), True, "NoRX chosen")
                app.click("reporter.btnFilter")
                wait_for_callsigns(app, everyone)
                quit_and_check_log(app)

            # Off, too; and with the chosen one's file gone, there's none.
            with freedvtest.start(config=config) as app:
                open_reporter(app)
                wait_for_callsigns(app, everyone)
                check_filter_button(app, "SF", on=False)
                check_equal(is_chosen(app, EXAMPLE_FILTERS["NoRX"]), True, "NoRX chosen")
                quit_and_check_log(app)
            os.remove(os.path.join(folder, "NoRX.fdvfilter"))
            with freedvtest.start(config=config) as app:
                open_reporter(app)
                wait_for_callsigns(app, everyone)
                check_filter_button(app, "SF", on=False)
                quit_and_check_log(app)

            # The examples were added in km. In miles, Near's description says
            # so too, and back again when that's changed while running; its
            # file isn't changed.
            freedvtest.write_config(config, reporter_settings(server.hostname, **{
                "/Reporting/FreeDV/SavedFilters/Folder": folder, "/Reporting/FreeDV/UseMetricDistances": False}))
            with freedvtest.start(config=config) as app:
                open_reporter(app)
                wait_for_callsigns(app, everyone)
                choose_filter(app, "Near  \u2013  Within 600 miles")
                wait_for_callsigns(app, ["W6XYZ"])
                tooltip = app.get("reporter.btnFilter")["tooltip"]
                check(tooltip.startswith("Saved Filter: Near (Within 600 miles)\n"), "Filter button's tooltip: %r" % tooltip)
                change_settings(app, "Reporting", useMetricDistances=True)
                app.wait_until(lambda: app.get("reporter.btnFilter")["tooltip"].startswith("Saved Filter: Near (Within 1000km)\n"),
                               timeout=10, description="the tooltip in km")
                check_equal(is_chosen(app, EXAMPLE_FILTERS["Near"]), True, "Near chosen")
                quit_and_check_log(app)
            with open(os.path.join(folder, "Near.fdvfilter")) as file:
                check("description=Within 1000km\n" in file.read(), "Near's file changed")
    finally:
        shutil.rmtree(config_dir, ignore_errors=True)


def test_filter_stacking():
    """Several Saved Filters chosen at once: a station must match them all.
    Where two conflict, only that column's conditions are left out, of the
    one the user doesn't pick, and that's remembered; unticking the other
    puts them back. Edit and Delete list every filter, so that any
    can be changed while several are ticked, and they stay ticked; what
    several make together can be saved as a new one, which takes over from
    them."""
    config_dir = tempfile.mkdtemp(prefix="freedvtest-config-")
    try:
        config = os.path.join(config_dir, "freedv.conf")
        folder = os.path.join(config_dir, "filters")
        os.makedirs(folder)
        with open(os.path.join(folder, "Far.fdvfilter"), "w") as file:
            file.write("FreeDV Reporter Saved Filter 1\nname=Far\ndescription=Over 2000km\n"
                       "distance|more_than|2000\n")
        with open(os.path.join(folder, "Mid.fdvfilter"), "w") as file:
            file.write("FreeDV Reporter Saved Filter 1\nname=Mid\ndescription=Under 5000km\n"
                       "distance|less_than|5000\n")
        far = "Far  \u2013  Over 2000km"
        mid = "Mid  \u2013  Under 5000km"
        norx = EXAMPLE_FILTERS["NoRX"]
        near = EXAMPLE_FILTERS["Near"]

        with ReporterServer() as server:
            server.station("K1ABC", "FN42").set_frequency(14236000)
            server.station("VK5DGR", "PF95", rx_only=True).set_frequency(7177000)
            server.station("W6XYZ", "DM13").set_frequency(28330000)
            everyone = ["VK5DGR", "K1ABC", "W6XYZ"]

            freedvtest.write_config(config, reporter_settings(server.hostname, **{
                "/Reporting/FreeDV/SavedFilters/Folder": folder}))

            def ticked(app):
                filters = saved_filters(app)
                return [name for name in [norx, far, near, mid] if filters.get(name)]

            def manage_enabled(app):
                return [app.menu_enabled("Manage Filters/" + item, window="reporter")
                        for item in ["Edit", "Delete", "Export...", SAVE_FILTER]]

            def conflict_message(theirs, mine):
                return ("%s and \"Near\" can't both apply to Distance:\n%s\n\"Near\": less than 1000km"
                        % (theirs, mine))

            with freedvtest.start(config=config) as app:
                open_reporter(app)
                wait_for_callsigns(app, everyone)

                # Two together: only the station that matches both.
                choose_filter(app, norx)
                wait_for_callsigns(app, ["K1ABC", "W6XYZ"])
                check_equal(manage_enabled(app), [True, True, True, False], "Manage Filters with one")
                choose_filter(app, far)
                wait_for_callsigns(app, ["K1ABC"])
                check_equal(ticked(app), [norx, far], "Ticked")
                check_filter_button(app, "SF", on=True)
                check_equal(sorted(filtered_columns(app)), ["Status", "km"], "Filtered columns")
                check_heading_tooltips(app, {"Status": "Saved Filter \"NoRX\": is not RX Only",
                                             "km": "Saved Filter \"Far\": more than 2000km"})
                tooltip = app.get("reporter.btnFilter")["tooltip"]
                check_equal(tooltip.split("\n\n")[0],
                            "Saved Filters: \"NoRX\" + \"Far\" (a station must match all of them)\n"
                            "\u2022 NoRX: Hide RX-only stations\n\u2022 Far: Over 2000km", "SF button's tooltip")
                check_equal(manage_enabled(app), [True, True, True, True], "Manage Filters with two")

                # The button turns them all off and on.
                app.click("reporter.btnFilter")
                wait_for_callsigns(app, everyone)
                check_equal(ticked(app), [norx, far], "Ticked when off")
                app.click("reporter.btnFilter")
                wait_for_callsigns(app, ["K1ABC"])

                # Near conflicts with Far. Cancel doesn't add it.
                app.message_boxes(clear=True)
                app.answer_next_message_box("cancel")
                choose_filter(app, near)
                app.wait_until(lambda: app.message_boxes(), timeout=10, description="the conflict question")
                box = app.message_boxes(clear=True)[0]
                check_equal(box["message"], conflict_message("\"Far\"", "\"Far\": more than 2000km"),
                            "Conflict question")
                wait_for_callsigns(app, ["K1ABC"])
                check_equal(ticked(app), [norx, far], "Ticked after Cancel")

                # Using Near's distance leaves out only Far's.
                app.answer_next_message_box("no")
                choose_filter(app, near)
                wait_for_callsigns(app, ["W6XYZ"])
                app.message_boxes(clear=True)
                check_equal(ticked(app), [norx, far, near], "Ticked with Near's distance")
                check_heading_tooltips(app, {"Status": "Saved Filter \"NoRX\": is not RX Only",
                                             "km": "Saved Filter \"Near\": less than 1000km"})
                tooltip = app.get("reporter.btnFilter")["tooltip"]
                check("\u2022 Far: Over 2000km (not using its Distance: conflicts)\n" in tooltip,
                      "SF button's tooltip: %r" % tooltip)
                quit_and_check_log(app)

            # The next time, it's as it was left.
            with freedvtest.start(config=config) as app:
                open_reporter(app)
                wait_for_callsigns(app, ["W6XYZ"])
                check_equal(ticked(app), [norx, far, near], "Ticked after restarting")
                check_equal(app.message_boxes(), [], "Questions after restarting")

                # Unticking Near puts Far's distance back.
                choose_filter(app, near)
                wait_for_callsigns(app, ["K1ABC"])
                check_equal(ticked(app), [norx, far], "Ticked without Near")

                # Using theirs leaves out Near's distance instead.
                app.answer_next_message_box("yes")
                choose_filter(app, near)
                app.wait_until(lambda: ticked(app) == [norx, far, near], timeout=10, description="Near ticked")
                app.message_boxes(clear=True)
                wait_for_callsigns(app, ["K1ABC"])
                check_heading_tooltips(app, {"Status": "Saved Filter \"NoRX\": is not RX Only",
                                             "km": "Saved Filter \"Far\": more than 2000km"})

                # Edit and Delete list every filter, those ticked ticked.
                for menu in ["Edit", "Delete"]:
                    check_equal([app.menu_checked("Manage Filters/%s/%s" % (menu, name), window="reporter")
                                 for name in ["NoRX", "Far", "Near", "Mid"]], [True, True, True, False],
                                "Ticked in Manage Filters/%s" % menu)

                # Editing one that's ticked leaves them all ticked, in order,
                # renamed or not, without asking again about the conflict
                # that's been answered.
                app.message_boxes(clear=True)
                open_filter_editor(app, "Edit/Far")
                app.set_value("filterEditor.name", "Distant")
                close_filter_editor(app)
                wait_for_callsigns(app, ["K1ABC"])
                tooltip = app.get("reporter.btnFilter")["tooltip"]
                check(tooltip.startswith("Saved Filters: \"NoRX\" + \"Distant\" + \"Near\" "),
                      "SF button's tooltip after renaming Far: %r" % tooltip)
                check_heading_tooltips(app, {"Status": "Saved Filter \"NoRX\": is not RX Only",
                                             "km": "Saved Filter \"Distant\": more than 2000km"})
                open_filter_editor(app, "Edit/Distant")
                app.set_value("filterEditor.name", "Far")
                close_filter_editor(app)
                wait_for_callsigns(app, ["K1ABC"])
                check_equal(ticked(app), [norx, far, near], "Ticked after editing Far")
                check_equal(app.message_boxes(), [], "Questions after editing Far")

                # Editing one that isn't ticked leaves them as they are.
                open_filter_editor(app, "Edit/Mid")
                app.set_value("filterEditor.value0", "6000")
                close_filter_editor(app)
                wait_for_callsigns(app, ["K1ABC"])
                check_equal(ticked(app), [norx, far, near], "Ticked after editing Mid")

                # Deleting one that's ticked leaves the others, and puts back
                # what they'd left out for it.
                app.answer_next_message_box("yes")
                app.menu("Manage Filters/Delete/Near", window="reporter")
                app.wait_until(lambda: near not in saved_filters(app), timeout=10, description="Near deleted")
                app.message_boxes(clear=True)
                wait_for_callsigns(app, ["K1ABC"])
                check_equal(ticked(app), [norx, far], "Ticked after deleting Near")

                # An edit that makes a new conflict asks, as ticking does;
                # Cancel saves it, unticked.
                choose_filter(app, mid)
                app.wait_until(lambda: ticked(app) == [norx, far, mid], timeout=10, description="Mid ticked")
                check_equal(app.message_boxes(clear=True), [], "Questions ticking Mid")
                app.answer_next_message_box("cancel")
                open_filter_editor(app, "Edit/Mid")
                app.set_value("filterEditor.value0", "1500")
                close_filter_editor(app)
                app.wait_until(lambda: ticked(app) == [norx, far], timeout=10, description="Mid unticked")
                box = app.message_boxes(clear=True)[0]
                check(box["message"].startswith("\"Far\" and \"Mid\" can't both apply to Distance:"),
                      "Conflict question: %r" % box["message"])
                with open(os.path.join(folder, "Mid.fdvfilter")) as file:
                    check_equal(file.read().splitlines()[-1], "distance|less_than|1500", "Mid's file")

                # Untick all leaves none, off, and the menu's shown again, to
                # start another stack.
                items = app.context_menu("reporter.btnFilter", choose="Untick all")
                check_equal(("Untick all" in [item["label"] for item in items],
                             [item["label"] for item in items if item["checked"]]), (False, []),
                            "The menu shown again after Untick all: Untick all listed, and those ticked")
                wait_for_callsigns(app, everyone)
                check_equal(ticked(app), [], "Ticked after Untick all")
                check_filter_button(app, "SF", on=False)

                # Saving what's listed makes one filter of them, which takes
                # over: Far and NoRX are no longer ticked, and aren't changed.
                choose_filter(app, norx)
                choose_filter(app, far)
                wait_for_callsigns(app, ["K1ABC"])
                open_filter_editor(app, SAVE_FILTER)
                check_equal(sorted(editor_rows(app)), [("Distance", "more than", "2000", "km"),
                                                       ("Status", "is not", "RX Only", "")], "Conditions")
                app.set_value("filterEditor.name", "FarTX")
                close_filter_editor(app)
                wait_for_callsigns(app, ["K1ABC"])
                check_equal(ticked(app), [], "Far and NoRX ticked after saving")
                check_equal(is_chosen(app, "FarTX"), True, "FarTX chosen")
                check_equal(manage_enabled(app), [True, True, True, False], "Manage Filters with one again")
                quit_and_check_log(app)
            with open(os.path.join(folder, "Far.fdvfilter")) as file:
                check_equal(file.read().splitlines()[-1], "distance|more_than|2000", "Far's file")
    finally:
        shutil.rmtree(config_dir, ignore_errors=True)


def test_filter_conflicts():
    """Conflicts between a Saved Filter and a Quick Filter (#1101): no station
    could ever match both. A Quick Filter that conflicts isn't applied; a
    Saved Filter turned on clears it; one saved asks which to keep. The box
    for a Quick Filter's value says how many stations it would leave."""
    config_dir = tempfile.mkdtemp(prefix="freedvtest-config-")
    try:
        config = os.path.join(config_dir, "freedv.conf")
        folder = os.path.join(config_dir, "filters")
        os.makedirs(folder)
        with open(os.path.join(folder, "Talking.fdvfilter"), "w") as file:
            file.write("FreeDV Reporter Saved Filter 1\nname=Talking\ndescription=Not in a net\n"
                       "message|does_not_start_with_number|\n")
        talking = "Talking  –  Not in a net"

        with ReporterServer() as server:
            server.station("K1ABC", "FN42").set_frequency(14236000)
            server.station("VK5DGR", "PF95", rx_only=True).set_frequency(7177000)
            server.station("W6XYZ", "DM13").set_frequency(28330000)
            everyone = ["VK5DGR", "K1ABC", "W6XYZ"]
            far = ["VK5DGR", "K1ABC"]

            freedvtest.write_config(config, reporter_settings(server.hostname, **{
                "/Reporting/FreeDV/SavedFilters/Folder": folder}))
            with freedvtest.start(config=config) as app:
                open_reporter(app)
                wait_for_callsigns(app, everyone)

                def wait_for_message(expected):
                    """Waits for a message box saying this, and returns it."""
                    def find():
                        for box in app.message_boxes():
                            if box["message"] == expected:
                                return box
                        return None
                    box = app.wait_until(find, timeout=10, description="a message box saying %r" % expected)
                    app.message_boxes(clear=True)
                    return box

                def wait_for_count(expected):
                    app.wait_until(lambda: label(app, "quickFilter.count").strip() == expected, timeout=10,
                                   description="the value box to say %r (it says %r)" %
                                               (expected, label(app, "quickFilter.count")))

                # The value box counts the stations as the value's typed, with
                # the Saved Filter that's on.
                choose_filter(app, EXAMPLE_FILTERS["Near"])
                wait_for_callsigns(app, ["W6XYZ"])
                app.message_boxes(clear=True)
                app.column_context_menu(LIST, DISTANCE, choose=">  (Greater than)")
                app.wait_for_window("@Quick Filter")
                app.set_value("quickFilter.value", "50")
                wait_for_count("Matches 1 of 3 stations")
                app.set_value("quickFilter.value", "far")
                wait_for_count("")
                app.set_value("quickFilter.value", "2000")
                wait_for_count("Matches 0 of 3 stations")

                # It conflicts with Near: Back goes back to the value...
                app.answer_next_message_box("no")
                app.click("@Quick Filter/OK")
                box = wait_for_message("Your Quick Filter conflicts and can't be applied.")
                check(box["style"] & 0x0A == 0x0A, "Back and OK offered: style %#x" % box["style"])
                app.wait_for_window("@Quick Filter")
                app.wait_until(lambda: app.get("quickFilter.value")["value"] == "2000", timeout=10,
                               description="the value kept")

                # ... and OK leaves it out.
                app.click("@Quick Filter/OK")
                wait_for_message("Your Quick Filter conflicts and can't be applied.")
                app.wait_for_window_closed("@Quick Filter")
                app.activate("reporter")
                wait_for_callsigns(app, ["W6XYZ"])
                check_filter_button(app, "SF", on=True)

                # One that doesn't conflict is applied, even if nothing matches
                # now: no pop-up.
                quick_filter(app, CALLSIGN, "Is", "VK5DGR")
                wait_for_callsigns(app, [])
                check_filter_button(app, "SF", on=True)
                check_equal(app.message_boxes(clear=True), [], "Message boxes")
                clear_quick_filter(app)
                wait_for_callsigns(app, ["W6XYZ"])

                # A comparison with no value: only OK.
                choose_filter(app, EXAMPLE_FILTERS["Near"])  # (unticked: one chosen at a time here)
                choose_filter(app, talking)
                wait_for_callsigns(app, everyone)
                app.column_context_menu(LIST, MESSAGE, choose="Starts with a number")
                box = wait_for_message("Your Quick Filter conflicts and can't be applied.")
                check(box["style"] & 0x0A == 0, "Only OK offered: style %#x" % box["style"])
                check(not app.window_exists("@Quick Filter"), "A value was asked for")
                wait_for_callsigns(app, everyone)
                check_filter_button(app, "SF", on=True)

                # Turning a Saved Filter on, with the button or from the menu,
                # clears a Quick Filter that conflicts with it, whole.
                app.click("reporter.btnFilter")
                app.column_context_menu(LIST, MESSAGE, choose="Starts with a number")
                quick_filter(app, DISTANCE, ">  (Greater than)", "2000")
                wait_for_callsigns(app, [])
                check_filter_button(app, "SF", on=False)
                check_equal(app.message_boxes(clear=True), [], "Message boxes with the Saved Filter off")
                app.click("reporter.btnFilter")
                wait_for_message("Your Quick Filter conflicts and has been cleared.")
                wait_for_callsigns(app, everyone)
                check_filter_button(app, "SF", on=True)

                app.click("reporter.btnFilter")
                quick_filter(app, DISTANCE, ">  (Greater than)", "2000")
                wait_for_callsigns(app, far)
                choose_filter(app, talking)  # (unticked: one chosen at a time here)
                choose_filter(app, EXAMPLE_FILTERS["Near"])
                wait_for_message("Your Quick Filter conflicts and has been cleared.")
                wait_for_callsigns(app, ["W6XYZ"])
                check_filter_button(app, "SF", on=True)

                # One that doesn't conflict leaves it.
                app.click("reporter.btnFilter")
                quick_filter(app, DISTANCE, ">  (Greater than)", "2000")
                wait_for_callsigns(app, far)
                choose_filter(app, EXAMPLE_FILTERS["Near"])  # (unticked: one chosen at a time here)
                choose_filter(app, talking)
                check_filter_button(app, "SF", on=True)
                wait_for_callsigns(app, far)
                check_equal(app.message_boxes(clear=True), [], "Message boxes")

                # Saving one that conflicts asks. Keeping the Quick Filter
                # leaves what was edited chosen but off...
                clear_quick_filter(app)
                choose_filter(app, talking)  # (unticked: one chosen at a time here)
                choose_filter(app, EXAMPLE_FILTERS["Near"])
                quick_filter(app, DISTANCE, "<  (Less than)", "500")
                wait_for_callsigns(app, ["W6XYZ"])
                check_filter_button(app, "SF", on=True)
                check_equal(app.message_boxes(clear=True), [], "Message boxes")
                open_filter_editor(app, "Edit/Near")
                app.set_value("filterEditor.condition0", "more than")
                app.set_value("filterEditor.value0", "1000")
                close_filter_editor(app)
                box = wait_for_message("\"Near\" has been saved, but it conflicts with your Quick Filter.")
                check(box["style"] & 0x0A == 0x0A, "Two answers offered: style %#x" % box["style"])
                wait_for_callsigns(app, ["W6XYZ"])
                check_filter_button(app, "SF", on=False)
                check_equal(is_chosen(app, "Near  –  Within 1000km"), True, "Near chosen")

                # ... and a new one isn't turned on, nor what was in use.
                open_filter_editor(app, "Edit/Near")
                app.set_value("filterEditor.name", "Far")
                close_filter_editor(app, "btnSaveAsNew")
                wait_for_message("\"Far\" has been saved, but it conflicts with your Quick Filter.")
                wait_for_callsigns(app, ["W6XYZ"])
                check_filter_button(app, "SF", on=False)
                check_equal(is_chosen(app, "Far  –  Within 1000km"), False, "Far chosen")
                check_equal(is_chosen(app, "Near  –  Within 1000km"), True, "Near chosen")

                # Using the Saved Filter clears the Quick Filter.
                open_filter_editor(app, "Edit/Near")
                app.answer_next_message_box("no")
                close_filter_editor(app)
                wait_for_message("\"Near\" has been saved, but it conflicts with your Quick Filter.")
                wait_for_callsigns(app, far)
                check_filter_button(app, "SF", on=True)
                check_equal(quick_filter_clearable(app), False, "Clear Quick Filter enabled")
                quit_and_check_log(app)
    finally:
        shutil.rmtree(config_dir, ignore_errors=True)


def test_filter_several_values():
    """A value can be several, separated by spaces (or commas), for callsigns,
    locators and modes (#1101 item 15): any of them matches, or none of them
    for a "not". A mode chosen from a list is added, in the value box and the
    editor."""
    config_dir = tempfile.mkdtemp(prefix="freedvtest-config-")
    try:
        config = os.path.join(config_dir, "freedv.conf")
        with ReporterServer() as server:
            k1abc = server.station("K1ABC", "FN42")
            k1abc.set_frequency(14236000)
            w6xyz = server.station("W6XYZ", "DM13")
            w6xyz.set_frequency(28330000)
            for callsign, grid in [("G4MKT", "IO83"), ("M0/G4ABC", "IO91"), ("2E0XYZ", "IO92")]:
                server.station(callsign, grid).set_frequency(14236000)
            uk = ["G4MKT", "M0/G4ABC", "2E0XYZ"]
            everyone = uk + ["K1ABC", "W6XYZ"]
            k1abc.transmit("RADEV1", True)
            k1abc.transmit("RADEV1", False)
            w6xyz.transmit("700D", True)
            w6xyz.transmit("700D", False)

            freedvtest.write_config(config, reporter_settings(server.hostname, **{
                "/Reporting/FreeDV/SavedFilters/Folder": os.path.join(config_dir, "filters")}))
            with freedvtest.start(config=config) as app:
                open_reporter(app)

                def wait_for(expected):
                    app.wait_until(lambda: sorted(callsigns(app)) == sorted(expected), timeout=15,
                                   description="%r listed (it has %r)" % (expected, callsigns(app)))

                wait_for(everyone)

                # Any of them, however they're separated; a '/' is part of a
                # callsign.
                quick_filter(app, CALLSIGN, "Starts with", "g, m  2")
                wait_for(uk)
                check_heading_tooltips(app, {"Callsign": "Quick Filter: starts with G M 2"})
                clear_quick_filter(app)
                quick_filter(app, CALLSIGN, "Contains", "/")
                wait_for(["M0/G4ABC"])
                clear_quick_filter(app)

                # None of them, for a "not".
                quick_filter(app, CALLSIGN, "Does not start with", "G M 2")
                wait_for(["K1ABC", "W6XYZ"])
                clear_quick_filter(app)
                wait_for(everyone)

                # Modes chosen from the list are added to what's there, once each.
                app.column_context_menu(LIST, TX_MODE, choose="Is")
                app.wait_for_window("@Quick Filter")
                check_equal(item_labels(app, "quickFilter.value"), ["700D", "RADEV1"], "Modes listed")
                for mode, expected in [("RADEV1", "RADEV1"), ("700D", "RADEV1 700D"), ("RADEV1", "RADEV1 700D")]:
                    app.set_value("quickFilter.value", index=["700D", "RADEV1"].index(mode))
                    app.wait_until(lambda expected=expected: app.get("quickFilter.value")["value"] == expected,
                                   timeout=10, description="%s added (it says %r)" %
                                                           (mode, app.get("quickFilter.value")["value"]))
                app.wait_until(lambda: label(app, "quickFilter.count") == "Matches 2 of 5 stations", timeout=10,
                               description="the count (it says %r)" % label(app, "quickFilter.count"))
                app.click("@Quick Filter/OK")
                app.wait_for_window_closed("@Quick Filter")
                app.activate("reporter")
                wait_for(["K1ABC", "W6XYZ"])

                # Choosing it again opens it, to change or remove.
                app.column_context_menu(LIST, TX_MODE, choose="Is")
                app.wait_for_window("@Quick Filter")
                app.click("quickFilter.remove")
                app.wait_for_window_closed("@Quick Filter")
                app.activate("reporter")
                wait_for(everyone)
                check_equal(filtered_columns(app), [], "Columns in the Quick Filter after removing it")

                # Statuses too, but there's only one of those.
                app.column_context_menu(LIST, STATUS, choose="Is not")
                app.wait_for_window("@Quick Filter")
                check_equal(item_labels(app, "quickFilter.value"), ["RX"], "Statuses listed")
                app.click("@Quick Filter/Cancel")
                app.wait_for_window_closed("@Quick Filter")
                app.activate("reporter")

                # In the editor, modes chosen from the list are added to what's
                # there, once each.
                open_filter_editor(app, "New...")
                app.set_value("filterEditor.name", "Digital")
                app.set_value("filterEditor.option0", "Mode")
                wait_for_editor_rows(app, 1)
                check_equal(item_labels(app, "filterEditor.value0"), ["700D", "RADEV1"], "Modes listed")
                app.set_value("filterEditor.value0", "RADEV1")
                app.set_value("filterEditor.value0", "700D")
                app.set_value("filterEditor.value0", "RADEV1")
                app.wait_until(lambda: app.get("filterEditor.value0")["value"] == "RADEV1 700D", timeout=10,
                               description="both modes (it says %r)" % app.get("filterEditor.value0")["value"])
                wait_for_editor_status(app, "Matches 2 of 5 stations")
                close_filter_editor(app)
                wait_for(["K1ABC", "W6XYZ"])
                quit_and_check_log(app)
    finally:
        shutil.rmtree(config_dir, ignore_errors=True)

def test_filter_editor():
    """Making, changing, renaming, copying and deleting Saved Filters, and
    hiding and restoring the examples."""
    with ReporterServer() as server:
        server.station("K1ABC", "FN42").set_frequency(14236000)
        server.station("VK5DGR", "PF95", rx_only=True).set_frequency(7177000)
        server.station("W6XYZ", "DM13").set_frequency(28330000)
        everyone = ["VK5DGR", "K1ABC", "W6XYZ"]

        with freedvtest.start(settings=reporter_settings(server.hostname)) as app:
            open_reporter(app)
            wait_for_callsigns(app, everyone)

            # New starts with one empty condition, and can't be saved until
            # that's filled in and there's a name that can be used.
            open_filter_editor(app, "New...")
            check_equal(editor_rows(app), [("Callsign", "is", "", "")], "Conditions in a new filter")

            # It isn't modal, so the rest of FreeDV can still be used (on
            # air, the Time-Out Timer's warning must be answerable). Meanwhile
            # nothing else can change the filters' files, and there's only
            # ever one.
            check_equal(app.get("filterEditor")["modal"], False, "The editor modal")
            shown = app.menu_checked("Show/Version", window="reporter")
            app.menu("Show/Version", window="reporter")
            app.wait_until(lambda: app.menu_checked("Show/Version", window="reporter") != shown, timeout=10,
                           description="the Reporter to be usable with the editor open")
            app.menu("Show/Version", window="reporter")
            for item in ["New...", "Edit", "Delete", "Import...", "Restore example filters"]:
                check_equal(app.menu_enabled("Manage Filters/" + item, window="reporter"), False,
                            "%s enabled with the editor open" % item)
            check_equal(app.get("filterEditor.btnSaveAsNew")["shown"], False, "Save as new shown for a new filter")
            wait_for_editor_status(app, "Fill in the empty values.")
            check_equal(editor_buttons(app)[0], False, "Save enabled")
            app.set_value("filterEditor.value0", "k1")
            check_equal(app.get("filterEditor.value0")["value"], "K1", "Callsign typed in lower case")
            wait_for_editor_status(app, "The filter needs a name.")
            for name in ["norx", "a/b"]:
                app.set_value("filterEditor.name", name)
                check_equal(editor_buttons(app)[0], False, "Save enabled with the name %r" % name)
            app.set_value("filterEditor.name", "UK & DX")
            wait_for_editor_status(app, "Matches 0 of 3 stations")
            check_equal(editor_buttons(app)[0], True, "Save enabled")

            # Conditions suit the option; units and lists of values too.
            app.set_value("filterEditor.option0", "Distance")
            check_equal(item_labels(app, "filterEditor.condition0"), ["less than", "more than", "equal to"],
                        "Distance's conditions")
            check_equal(editor_rows(app), [("Distance", "less than", "", "km")], "Conditions")
            app.set_value("filterEditor.value0", "far")
            wait_for_editor_status(app, "Correct the values shown in red.")
            check_equal(editor_buttons(app)[0], False, "Save enabled with a distance that isn't a number")
            app.set_value("filterEditor.value0", "5000")
            wait_for_editor_status(app, "Matches 2 of 3 stations")
            app.click("filterEditor.btnAdd")
            wait_for_editor_rows(app, 2)
            app.set_value("filterEditor.option1", "Status")
            check_equal(item_labels(app, "filterEditor.condition1"), ["is", "is not"], "Status's conditions")
            check("RX Only" in item_labels(app, "filterEditor.value1"),
                  "Statuses offered: %r" % item_labels(app, "filterEditor.value1"))
            app.set_value("filterEditor.value1", "RX Only")
            wait_for_editor_status(app, "Matches 0 of 3 stations")
            app.set_value("filterEditor.option1", "Message")
            app.set_value("filterEditor.condition1", "starts with a number")
            check_equal(app.get("filterEditor.value1")["enabled"], False, "Value box enabled")

            # Delete is for the text while the focus is in a text box, as it has
            # been in the name since the editor was opened, but removes a row
            # once the row's button has been used. (On macOS the button doesn't
            # take the focus, as none of them do when clicked by a test.)
            app.click("filterEditor.btnAdd")
            wait_for_editor_rows(app, 3)
            app.click("filterEditor.btnAdd")
            wait_for_editor_rows(app, 4)
            app.key("filterEditor.name", "Delete")
            time.sleep(0.5)
            check_equal(len(editor_rows(app)), 4, "Rows after Delete in a text box")
            app.click("filterEditor.row3")
            app.key("filterEditor.row3", "Delete")
            wait_for_editor_rows(app, 3)

            # A row is selected, or removed with its "-" button, with the others
            # left alone.
            app.click("filterEditor.row1")
            check_equal([app.get("filterEditor.row%d" % row)["value"] for row in range(3)], [False, True, False],
                        "Selected row")
            app.click("filterEditor.remove1")
            wait_for_editor_rows(app, 2)
            app.click("filterEditor.row1")
            app.focus("filterEditor.row1")
            app.key("filterEditor.row1", "Delete")
            wait_for_editor_rows(app, 1)
            check_equal(editor_rows(app), [("Distance", "less than", "5000", "km")], "Conditions left")

            # Nothing's changed in the list until it's saved, which turns it on.
            check_equal(callsigns(app), everyone, "Callsigns listed while editing")
            app.set_value("filterEditor.description", "Not far")
            close_filter_editor(app)
            wait_for_callsigns(app, ["K1ABC", "W6XYZ"])
            check_filter_button(app, "SF", on=True)
            uk_dx = "UK & DX  \u2013  Not far"
            check_equal(is_chosen(app, uk_dx), True, "The new filter chosen")

            # Editing it: unchanged in name, there's only Save.
            open_filter_editor(app, "Edit/UK & DX")
            check_equal((app.get("filterEditor.name")["value"], app.get("filterEditor.description")["value"]),
                        ("UK & DX", "Not far"), "Name and description")
            check_equal(editor_buttons(app), (True, False), "Save and Save as new enabled")
            app.set_value("filterEditor.name", "uk & dx")
            check_equal(editor_buttons(app), (True, False), "Save and Save as new enabled with only the case changed")
            app.set_value("filterEditor.name", "TX30")
            check_equal(editor_buttons(app), (False, False), "Save and Save as new enabled with a name that's in use")
            wait_for_editor_status(app, "There's already a filter with this name.")

            # Save as new keeps the original.
            app.set_value("filterEditor.name", "NET")
            check_equal(editor_buttons(app), (True, True), "Save and Save as new enabled with a new name")
            app.set_value("filterEditor.value0", "1000")
            app.set_value("filterEditor.description", "")
            close_filter_editor(app, "btnSaveAsNew")
            wait_for_callsigns(app, ["W6XYZ"])
            check_equal((is_chosen(app, "NET"), is_chosen(app, uk_dx)), (True, False),
                        "NET and the original chosen")

            # Save, with the name changed, renames.
            app.click("reporter.btnFilter")
            wait_for_callsigns(app, everyone)
            open_filter_editor(app, "Edit/NET")
            app.set_value("filterEditor.name", "Local")
            close_filter_editor(app)
            wait_for_callsigns(app, ["W6XYZ"])
            check_equal(is_chosen(app, "Local"), True, "Local chosen")

            # Apply saves it and shows the result in the list, with the editor
            # left open.
            open_filter_editor(app, "Edit/Local")
            app.set_value("filterEditor.value0", "5000")
            app.click("filterEditor.btnApply")
            wait_for_callsigns(app, ["K1ABC", "W6XYZ"])
            check(app.window_exists("filterEditor"), "The editor closed after Apply")
            app.set_value("filterEditor.value0", "1000")
            app.click("filterEditor.btnApply")
            wait_for_callsigns(app, ["W6XYZ"])

            # It can rename too, and Save then changes that one.
            app.set_value("filterEditor.name", "Nearby")
            app.click("filterEditor.btnApply")
            check_equal([name in saved_filters(app) for name in ["Local", "Nearby"]], [False, True],
                        "Local and Nearby listed after renaming with Apply")
            check_equal(editor_buttons(app), (True, False), "Save and Save as new enabled after Apply")
            app.set_value("filterEditor.name", "Local")
            close_filter_editor(app)
            check_equal([name in saved_filters(app) for name in ["Local", "Nearby"]], [True, False],
                        "Local and Nearby listed after renaming back")

            # Cancel changes nothing.
            open_filter_editor(app, "Edit/Local")
            app.set_value("filterEditor.value0", "20000")
            close_filter_editor(app, "btnCancel")
            time.sleep(1)
            check_equal(callsigns(app), ["W6XYZ"], "Callsigns listed after cancelling")

            # Deleting asks first, and then there's none chosen.
            app.answer_next_message_box("no")
            app.menu("Manage Filters/Delete/Local", window="reporter")
            check_equal([box["message"] for box in app.message_boxes(clear=True)], ['Delete the filter "Local"?'],
                        "Messages displayed")
            check_equal(is_chosen(app, "Local"), True, "Local chosen after answering no")
            app.answer_next_message_box("yes")
            app.menu("Manage Filters/Delete/Local", window="reporter")
            wait_for_callsigns(app, everyone)
            app.message_boxes(clear=True)
            check_filter_button(app, "SF", on=False)

            def is_listed(text):
                return text in saved_filters(app)

            check_equal([is_listed("NET"), is_listed("Local")], [False, False], "NET and Local listed")

            # Hiding the examples leaves the user's own, the one chosen and
            # any example that's been edited.
            choose_filter(app, EXAMPLE_FILTERS["TX30"])
            open_filter_editor(app, "Edit/TX30")
            app.set_value("filterEditor.value0", "60")
            close_filter_editor(app)
            choose_filter(app, EXAMPLE_FILTERS["TX30"])  # (unticked: one chosen at a time here)
            choose_filter(app, EXAMPLE_FILTERS["NoRX"])
            app.menu("Manage Filters/Show example filters", window="reporter")
            check_equal([is_listed(EXAMPLE_FILTERS[name]) for name in ["Near", "NoRX", "TX30"]], [False, True, True],
                        "Examples listed while hidden")
            app.menu("Manage Filters/Show example filters", window="reporter")
            check_equal(is_listed(EXAMPLE_FILTERS["Near"]), True, "Near listed")

            # Restoring brings back one that's been deleted.
            app.answer_next_message_box("yes")
            app.menu("Manage Filters/Delete/NoRX", window="reporter")
            app.wait_until(lambda: not is_listed(EXAMPLE_FILTERS["NoRX"]), description="NoRX to be deleted")
            app.message_boxes(clear=True)
            app.menu("Manage Filters/Restore example filters", window="reporter")
            check_equal(is_listed(EXAMPLE_FILTERS["NoRX"]), True, "NoRX listed once restored")

            # With nothing left, the menu says so.
            for text in list(EXAMPLE_FILTERS.values()) + [uk_dx]:
                choose_filter(app, text)
                app.answer_next_message_box("yes")
                app.menu("Manage Filters/Delete/" + text.split("  \u2013  ")[0], window="reporter")
                app.wait_until(lambda text=text: not is_listed(text), description="%s to be deleted" % text)
            app.message_boxes(clear=True)
            items = app.context_menu("reporter.btnFilter")
            check_equal([(item["label"], item["enabled"]) for item in items], [("(no saved filters)", False)],
                        "Filter button's menu")
            # ... and the SF button's tooltip says how to make one.
            how = ("Saved Filter: none saved yet\n\nTo make one:\n\u2022 Manage Filters->New...\n"
                   "\u2022 or right-click a column heading to set a Quick Filter, then Manage Filters->Save filter as...")
            app.wait_until(lambda: app.get("reporter.btnFilter")["tooltip"] == how,
                           description="the SF button's tooltip to say how to make one")
            app.menu("Manage Filters/Restore example filters", window="reporter")
            check_equal(is_listed("(no saved filters)"), False, "(no saved filters) listed")
            app.wait_until(lambda: app.get("reporter.btnFilter")["tooltip"]
                           == "Saved Filter: none (click or right-click to choose one)",
                           description="the SF button's tooltip to offer the examples")

            # With the examples there but hidden, it says how to show them.
            app.menu("Manage Filters/Show example filters", window="reporter")
            app.wait_until(lambda: app.get("reporter.btnFilter")["tooltip"]
                           == how + "\n\u2022 or Manage Filters->Show example filters, to use the examples",
                           description="the SF button's tooltip to mention the examples")
            app.menu("Manage Filters/Show example filters", window="reporter")

            quit_and_check_log(app)


def test_filter_save_as():
    """Saving what the list is filtered by, i.e. the Quick Filter and any
    Saved Filter that's on, as a new Saved Filter."""
    with ReporterServer() as server:
        server.station("K1ABC", "FN42").set_frequency(14236000)
        server.station("VK5DGR", "PF95", rx_only=True).set_frequency(7177000)
        server.station("W6XYZ", "DM13").set_frequency(28330000)
        everyone = ["VK5DGR", "K1ABC", "W6XYZ"]

        with freedvtest.start(settings=reporter_settings(server.hostname)) as app:
            open_reporter(app)
            wait_for_callsigns(app, everyone)

            def saving_enabled():
                return app.menu_enabled("Manage Filters/" + SAVE_FILTER, window="reporter")

            # There's nothing to save without a Quick Filter.
            check_equal(saving_enabled(), False, "Save enabled with no filter")
            quick_filter(app, DISTANCE, "<  (Less than)", "5000")
            wait_for_callsigns(app, ["K1ABC", "W6XYZ"])

            # The editor has its conditions, and needs a name. Meanwhile
            # another can't be saved.
            app.column_context_menu(LIST, DISTANCE, choose=SAVE_FILTER)
            app.wait_for_window("filterEditor")
            check_equal(editor_rows(app), [("Distance", "less than", "5000", "km")], "Conditions")
            wait_for_editor_status(app, "The filter needs a name.")
            check_equal(saving_enabled(), False, "Save enabled with the editor open")

            # Cancel leaves the Quick Filter as it was.
            close_filter_editor(app, "btnCancel")
            check_equal((callsigns(app), filtered_columns(app)), (["K1ABC", "W6XYZ"], ["km"]), "After cancelling")
            check_filter_button(app, "SF", on=False)
            check_quick_button(app, on=True)

            # Saved, it takes over from the Quick Filter: the same stations are
            # listed.
            open_filter_editor(app, SAVE_FILTER)
            app.set_value("filterEditor.name", "UK & DX")
            app.set_value("filterEditor.description", "Not far")
            close_filter_editor(app)
            uk_dx = "UK & DX  \u2013  Not far"
            check_filter_button(app, "SF", on=True)
            check_quick_button(app, on=False)
            check_equal(is_chosen(app, uk_dx), True, "The new filter chosen")
            check_equal(callsigns(app), ["K1ABC", "W6XYZ"], "Callsigns listed once saved")
            check_heading_tooltips(app, {"km": "Saved Filter \"UK & DX\": less than 5000km"})
            check_equal(saving_enabled(), False, "Save enabled with only a Saved Filter")

            # With a Quick Filter on top of it, both are saved, as one; of two
            # limits, the tighter. The original's kept, and its name can't be
            # used again. What the heading offers but the editor otherwise
            # doesn't is there too.
            quick_filter(app, DISTANCE, "<  (Less than)", "4500")
            quick_filter(app, CALLSIGN, "Is not", "k1abc")
            quick_filter(app, DISTANCE, ">= (Greater or equal to)", "10")
            wait_for_callsigns(app, ["W6XYZ"])
            check_heading_tooltips(app, {
                "Callsign": "Quick Filter: is not K1ABC",
                "km": "Quick Filter: less than 4500km, at least 10km\nSaved Filter \"UK & DX\": less than 5000km"})
            open_filter_editor(app, SAVE_FILTER)
            check_equal(editor_rows(app), [("Distance", "less than", "4500", "km"), ("Callsign", "is not", "K1ABC", ""),
                                           ("Distance", "at least", "10", "km")], "Conditions")
            app.set_value("filterEditor.name", "uk & dx")
            wait_for_editor_status(app, "There's already a filter with this name.")
            app.set_value("filterEditor.name", "NET")

            # They can be changed before saving it. Apply takes over from the
            # Quick Filter too, and from then on it's an existing filter.
            app.click("filterEditor.remove2")
            wait_for_editor_rows(app, 2)
            check_equal(app.get("filterEditor.btnSaveAsNew")["shown"], False, "Save as new shown for a new filter")
            app.click("filterEditor.btnApply")
            check_filter_button(app, "SF", on=True)
            check_quick_button(app, on=False)
            check_equal((is_chosen(app, "NET"), is_chosen(app, uk_dx)), (True, False), "NET and the original chosen")
            check_equal(callsigns(app), ["W6XYZ"], "Callsigns listed once applied")
            check_equal(app.get("filterEditor.btnSaveAsNew")["shown"], True, "Save as new shown after Apply")
            app.click("filterEditor.remove1")
            wait_for_editor_rows(app, 1)
            close_filter_editor(app)
            wait_for_callsigns(app, ["K1ABC", "W6XYZ"])
            check_equal(is_chosen(app, "NET"), True, "NET chosen")

            # A Quick Filter that's been changed since stays.
            choose_filter(app, "NET")
            wait_for_callsigns(app, everyone)
            quick_filter(app, DISTANCE, "<  (Less than)", "5000")
            open_filter_editor(app, SAVE_FILTER)
            app.set_value("filterEditor.name", "Local")
            quick_filter(app, CALLSIGN, "Is", "W6XYZ")
            close_filter_editor(app)
            wait_for_callsigns(app, ["W6XYZ"])
            check_filter_button(app, "SF", on=True)
            check_quick_button(app, on=True)
            check_equal(app.message_boxes(clear=True), [], "Message boxes")
            quit_and_check_log(app)


def test_filter_files():
    """A Saved Filter written to a file, to pass to someone else, and read
    back in; files that can't be used; and changing the folder in Settings."""
    folder = tempfile.mkdtemp(prefix="freedvtest-filters-")
    try:
        path = os.path.join(folder, "UK NET.fdvfilter")
        with ReporterServer() as server:
            server.station("K1ABC", "FN42").set_frequency(14236000)
            server.station("W6XYZ", "DM13").set_frequency(28330000)

            # Distances in miles: the file has them in km all the same.
            settings = reporter_settings(server.hostname, **{"/Reporting/FreeDV/UseMetricDistances": False})
            with freedvtest.start(settings=settings) as app:
                open_reporter(app)
                wait_for_callsigns(app, ["K1ABC", "W6XYZ"])

                choose_filter(app, "Near  \u2013  Within 600 miles")
                wait_for_callsigns(app, ["W6XYZ"])
                open_filter_editor(app, "Edit/Near")
                check_equal(editor_rows(app), [("Distance", "less than", "600", "miles")], "Conditions")
                app.set_value("filterEditor.name", "UK NET")
                app.set_value("filterEditor.description", "Evening net")
                app.click("filterEditor.btnAdd")
                wait_for_editor_rows(app, 2)
                app.set_value("filterEditor.condition1", "starts with")
                app.set_value("filterEditor.value1", "W6")
                close_filter_editor(app, "btnSaveAsNew")

                # Export lists them all, the one in use ticked, to go into
                # FreeDV_Filters in Documents unless another folder's chosen.
                app.menu("Manage Filters/Export...", window="reporter")
                app.wait_for_window("exportFilters")
                start = app.get("exportFilters.folder")["value"]
                # (Windows finds Documents from the real user profile, not HOME.)
                check(os.path.basename(start) == "FreeDV_Filters"
                      and (freedvtest.audio.WINDOWS or start.startswith(app.home_dir)),
                      "Folder offered: %r" % start)
                boxes = [app.get("exportFilters.filter%d" % index) for index in range(3)]
                check_equal((boxes[0]["label"], [box["value"] for box in boxes]),
                            ("UK NET  \u2013  Evening net", [True, False, False]), "Listed, the one in use first")
                app.choose_next_path(folder)
                app.click("exportFilters.btnFolder")
                app.wait_until(lambda: app.get("exportFilters.folder")["value"] == folder,
                               description="the folder to change")
                check_equal(app.path_dialogs(clear=True), ["Filters folder"], "Folder choosers displayed")
                app.click("exportFilters.btnOK")
                app.wait_for_window_closed("exportFilters")
                app.wait_until(lambda: os.path.exists(path), timeout=10, description="the filter to be written")
                app.wait_until(lambda: [box["message"] for box in app.message_boxes(clear=True)]
                               == ["Exported 1 filter to %s." % folder], description="FreeDV to say it's exported")
                with open(path, "r") as f:
                    check_equal(f.read().splitlines(),
                                ["FreeDV Reporter Saved Filter 1", "name=UK NET", "description=Evening net",
                                 "distance|less_than|965.606699", "callsign|starts_with|W6"], "What was written")

                def filters_folder():
                    if freedvtest.audio.WINDOWS:
                        return os.path.join(app.home_dir, "reporter-filters")
                    if freedvtest.audio.MACOS:
                        return os.path.join(app.home_dir, "Documents", "freedv", "reporter-filters")
                    return os.path.join(app.home_dir, ".local", "share", "freedv", "reporter-filters")

                def read_in(name, text=None):
                    # (With Browse..., as several files are in the folder.)
                    if text is not None:
                        with open(os.path.join(folder, name), "w") as f:
                            f.write(text)
                    app.menu("Manage Filters/Import...", window="reporter")
                    app.wait_for_window("importFilters")
                    app.choose_next_path(os.path.join(folder, name))
                    app.click("importFilters.btnBrowse")
                    app.wait_for_window_closed("importFilters")

                def messages(until=None):
                    # Until any, or one containing until, has been shown.
                    shown = []
                    def done():
                        shown.extend(box["message"] for box in app.message_boxes(clear=True))
                        return shown != [] if until is None else any(until in message for message in shown)
                    app.wait_until(done, description="FreeDV to say something")
                    return shown

                # The name's in use. Overwriting the chosen one uses it.
                header = "FreeDV Reporter Saved Filter 1\n"
                app.answer_next_message_box("yes")
                read_in("new.fdvfilter", header + "name=uk net\ncallsign|starts_with|K1\n")
                shown = messages(until="Imported")
                check('already a filter called "uk net"' in shown[0], "Not asked about the name")
                check_equal(shown[1:], ['Imported "uk net" into your Saved Filters, in %s.' % filters_folder()],
                            "Said where it went")
                wait_for_callsigns(app, ["K1ABC"])
                check_equal(is_chosen(app, "uk net"), True, "The overwritten filter chosen")

                # Cancelling leaves it.
                app.answer_next_message_box("cancel")
                read_in("UK NET.fdvfilter")
                messages()
                check_equal(callsigns(app), ["K1ABC"], "Callsigns listed after cancelling")

                # Renaming adds another, which isn't chosen.
                app.answer_next_message_box("no")
                read_in("UK NET.fdvfilter")
                app.wait_for_window("@Import Filter")
                app.set_value("@Import Filter/wxTextCtrl", "NET 2")
                app.click("@Import Filter/OK")
                app.wait_for_window_closed("@Import Filter")
                messages(until='Imported "NET 2"')
                app.activate("reporter")
                check_equal((is_chosen(app, "NET 2  \u2013  Evening net"), is_chosen(app, "uk net")), (False, True),
                            "The new filter and the one in use chosen")

                # What can't be used isn't taken: something else, the
                # prototype's format, a value that's no use, a condition from a
                # later version, and no conditions.
                for text, problem in [
                        ("Net on 3.643 MHz at 1900\n", "isn't a FreeDV Reporter filter"),
                        ("FreeDV Reporter filter 1\nname=Old\nstatus|is|TX\n", "isn't a FreeDV Reporter filter"),
                        (header + "name=Far\ndistance|less_than|far\n",
                         "its Distance condition has \"far\", which isn't a number"),
                        (header + "name=Yagis\nstatus|is_not|RX Only\nantenna|is|yagi\n",
                         "this version of FreeDV can't use its condition \"antenna|is|yagi\""),
                        (header + "name=Nothing\n", "it has no conditions")]:
                    read_in("other.txt", text)
                    shown = messages()
                    check(len(shown) == 1 and problem in shown[0], "Messages displayed: %r" % shown)
                used = filters_folder()
                check_equal(sorted(os.listdir(used)), ["NET 2.fdvfilter", "Near.fdvfilter", "NoRX.fdvfilter",
                                                       "TX30.fdvfilter", "uk net.fdvfilter"], "Filter files")

                # Files put straight into the folder are seen when the list's
                # opened: one's listed under its file name, one that can't be
                # used is shown as such, and the chosen one's changes are used.
                with open(os.path.join(used, "Dropped.fdvfilter"), "w") as f:
                    f.write(header + "name=Something else\ncallsign|starts_with|W6\n")
                with open(os.path.join(used, "Bad.fdvfilter"), "w") as f:
                    f.write("Net on 3.643 MHz at 1900\n")
                with open(os.path.join(used, "uk net.fdvfilter"), "w") as f:
                    f.write(header + "name=uk net\ncallsign|starts_with|W6\n")
                items = {item["label"]: item for item in app.context_menu("reporter.btnFilter")}
                check_equal((items["Dropped"]["enabled"], items["Dropped"]["checked"]), (True, False),
                            "Dropped listed")
                check_equal(items["Can't use: Bad.fdvfilter"]["enabled"], False, "Bad listed, greyed")
                check("Something else" not in items, "Listed by its name inside: %r" % list(items))
                wait_for_callsigns(app, ["W6XYZ"])
                check_equal(is_chosen(app, "uk net"), True, "The changed filter still chosen")

                # The chosen one's file removed: none's chosen.
                os.remove(os.path.join(used, "uk net.fdvfilter"))
                check("uk net" not in saved_filters(app), "Removed filter listed")
                wait_for_callsigns(app, ["K1ABC", "W6XYZ"])
                check_filter_button(app, "SF", on=False)
                for name in ["Dropped.fdvfilter", "Bad.fdvfilter"]:
                    os.remove(os.path.join(used, name))

                # Another folder, chosen in Settings, is used straight away;
                # nothing's moved to it.
                other = os.path.join(folder, "elsewhere")
                os.mkdir(other)
                shutil.copy(path, os.path.join(other, "Copied.fdvfilter"))
                app.activate("main")
                app.menu("Settings/Edit Settings...")
                app.wait_for_window("settings")
                app.set_value("settings.notebook", "Reporting")
                check_equal(app.get("settings.txtCtrlSavedFiltersFolder")["value"], used, "Saved Filters folder")
                app.choose_next_path(other)
                app.click("settings.buttonChooseSavedFiltersFolder")
                check_equal(app.get("settings.txtCtrlSavedFiltersFolder")["value"], other, "Saved Filters folder")
                app.click("settings.sdbSizer5OK")
                app.wait_for_window_closed("settings")
                wait_for_callsigns(app, ["K1ABC", "W6XYZ"])
                check_equal(is_chosen(app, "Copied  \u2013  Evening net"), False, "Copied chosen")
                check_filter_button(app, "SF", on=False)
                check_equal(os.listdir(other), ["Copied.fdvfilter"], "Files in the new folder")
                quit_and_check_log(app)
                # Import and Export start next time where they were last used.
                check_equal(freedvtest.read_config(app.config_path).get("/Reporting/FreeDV/SavedFilters/ShareFolder"),
                            folder, "Folder last imported from")
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def test_filter_files_several():
    """Several Saved Filters exported at once, each to its own file in a
    folder, those ticked offered first; and several files imported at once,
    with what happened to them all said at the end."""
    folder = tempfile.mkdtemp(prefix="freedvtest-filters-")
    try:
        out = os.path.join(folder, "out")
        os.mkdir(out)
        with ReporterServer() as server:
            server.station("K1ABC", "FN42").set_frequency(14236000)
            server.station("VK5DGR", "PF95", rx_only=True).set_frequency(7177000)
            server.station("W6XYZ", "DM13").set_frequency(28330000)
            everyone = ["VK5DGR", "K1ABC", "W6XYZ"]

            with freedvtest.start(settings=reporter_settings(server.hostname)) as app:
                open_reporter(app)
                wait_for_callsigns(app, everyone)
                choose_filter(app, EXAMPLE_FILTERS["NoRX"])
                choose_filter(app, EXAMPLE_FILTERS["Near"])
                wait_for_callsigns(app, ["W6XYZ"])

                def messages(count=1):
                    shown = []
                    def done():
                        shown.extend(box["message"] for box in app.message_boxes(clear=True))
                        return len(shown) >= count
                    app.wait_until(done, description="FreeDV to say something")
                    return shown

                def export_several(tick, change_folder=False):
                    app.menu("Manage Filters/Export...", window="reporter")
                    app.wait_for_window("exportFilters")
                    for index, value in enumerate(tick):
                        app.set_value("exportFilters.filter%d" % index, value)
                    if change_folder:
                        app.choose_next_path(out)
                        app.click("exportFilters.btnFolder")
                    app.wait_until(lambda: app.get("exportFilters.folder")["value"] == out,
                                   description="the folder to be %s" % out)
                    app.click("exportFilters.btnOK")
                    app.wait_for_window_closed("exportFilters")

                # Those ticked are listed first, already ticked for export.
                app.menu("Manage Filters/Export...", window="reporter")
                app.wait_for_window("exportFilters")
                boxes = [app.get("exportFilters.filter%d" % index) for index in range(3)]
                check_equal([(box["label"], box["value"]) for box in boxes],
                            [(EXAMPLE_FILTERS["NoRX"], True), (EXAMPLE_FILTERS["Near"], True),
                             (EXAMPLE_FILTERS["TX30"], False)], "Filters offered")
                app.click("exportFilters.btnNone")
                check_equal(app.get("exportFilters.btnOK")["enabled"], False, "Export enabled with none ticked")
                app.click("exportFilters.btnAll")
                check_equal([app.get("exportFilters.filter%d" % index)["value"] for index in range(3)],
                            [True, True, True], "Ticked after All")
                app.click("exportFilters.btnCancel")
                app.wait_for_window_closed("exportFilters")
                check_equal(app.path_dialogs(clear=True), [], "Folder choosers after Cancel")

                # Each is written to its own file in the folder chosen, which
                # is offered next time.
                export_several([True, True, False], change_folder=True)
                check_equal(messages(), ["Exported 2 filters to %s." % out], "Messages after exporting")
                check_equal(app.path_dialogs(clear=True), ["Filters folder"], "Folder choosers")
                check_equal(sorted(os.listdir(out)), ["Near.fdvfilter", "NoRX.fdvfilter"], "Files written")

                # Those already there are asked about once: skipping them
                # writes only the others.
                with open(os.path.join(out, "Near.fdvfilter"), "w") as f:
                    f.write("FreeDV Reporter Saved Filter 1\nname=Near\ndistance|less_than|500\n")
                app.answer_next_message_box("no")
                export_several([True, True, True])
                shown = messages(2)
                check(shown[0].startswith("These are already in %s:" % out) and "Near.fdvfilter" in shown[0]
                      and "NoRX.fdvfilter" in shown[0], "Question: %r" % shown[0])
                check_equal(shown[1:], ["Exported 1 filter to %s." % out], "Messages after skipping")
                with open(os.path.join(out, "Near.fdvfilter")) as f:
                    check_equal(f.read().splitlines()[-1], "distance|less_than|500", "Near's file kept")
                check_equal(sorted(os.listdir(out)), ["Near.fdvfilter", "NoRX.fdvfilter", "TX30.fdvfilter"],
                            "Files written")
                check_equal(app.path_dialogs(clear=True), [], "Folder choosers the second time")

                # Import lists the filter files in the folder: those that
                # would add a filter ticked, those whose name is in use not,
                # and those that can't be used greyed, saying why.
                header = "FreeDV Reporter Saved Filter 1\n"
                with open(os.path.join(out, "Far.fdvfilter"), "w") as f:
                    f.write(header + "name=Far\ndescription=DX\ndistance|more_than|5000\n")
                with open(os.path.join(out, "bad.fdvfilter"), "w") as f:
                    f.write("Net on 3.643 MHz at 1900\n")
                app.menu("Manage Filters/Import...", window="reporter")
                app.wait_for_window("importFilters")
                check_equal(app.get("importFilters.folder")["value"], out, "Import's folder")
                listed = [app.get("importFilters.filter%d" % index) for index in range(5)]
                check_equal([(box["value"], box["enabled"]) for box in listed],
                            [(False, False), (True, True), (False, True), (False, True), (False, True)],
                            "Ticked and enabled: %r" % [box["label"] for box in listed])
                check(listed[0]["label"].startswith("bad.fdvfilter ") and
                      "isn't a FreeDV Reporter filter" in listed[0]["label"], "bad: %r" % listed[0]["label"])
                check_equal([box["label"] for box in listed[1:]],
                            ["Far  \u2013  DX"] + ["%s  (you have one by this name)" % name
                                                    for name in ["Near", EXAMPLE_FILTERS["NoRX"],
                                                                 EXAMPLE_FILTERS["TX30"]]],
                            "Labels")

                # A folder with none says so, and nothing can be imported.
                empty = os.path.join(folder, "empty")
                os.mkdir(empty)
                app.choose_next_path(empty)
                app.click("importFilters.btnFolder")
                app.wait_until(lambda: app.get("importFilters.folder")["value"] == empty,
                               description="the folder to change")
                check(app.get("importFilters.empty")["shown"], "Said there are none")
                check_equal(app.get("importFilters.btnOK")["enabled"], False, "Import enabled with none")
                app.choose_next_path(out)
                app.click("importFilters.btnFolder")
                app.wait_until(lambda: app.get("importFilters.folder")["value"] == out,
                               description="the folder to change back")
                check_equal(app.get("importFilters.filter1")["value"], True, "Far ticked again")
                check_equal(app.path_dialogs(clear=True), ["Filters folder", "Filters folder"], "Folder choosers")
                app.click("importFilters.btnOK")
                app.wait_for_window_closed("importFilters")
                shown = messages()
                check(len(shown) == 1 and shown[0].startswith('Imported "Far" into your Saved Filters, in '),
                      "Messages after importing Far: %r" % shown)
                check("Far  \u2013  DX" in saved_filters(app), "Far in the Saved Filters")
                os.remove(os.path.join(out, "Far.fdvfilter"))
                os.remove(os.path.join(out, "bad.fdvfilter"))

                # Several imported at once: Near overwritten (and, as it's
                # ticked, used), TX30 skipped, and one that isn't a filter.
                with open(os.path.join(out, "notes.txt"), "w") as f:
                    f.write("Net on 3.643 MHz at 1900\n")
                app.answer_next_message_box("yes")
                app.answer_next_message_box("cancel")
                app.menu("Manage Filters/Import...", window="reporter")
                app.wait_for_window("importFilters")
                app.choose_next_path("\n".join(os.path.join(out, name)
                                                for name in ["Near.fdvfilter", "TX30.fdvfilter", "notes.txt"]))
                app.click("importFilters.btnBrowse")
                app.wait_for_window_closed("importFilters")
                shown = messages(3)
                check('already a filter called "Near"' in shown[0], "First question: %r" % shown[0])
                check('already a filter called "TX30"' in shown[1], "Second question: %r" % shown[1])
                check(shown[2].startswith("Imported 1 filter into your Saved Filters, in ")
                      and "\n\nNot imported:\nTX30.fdvfilter: skipped\nnotes.txt: " in shown[2]
                      and "isn't a FreeDV Reporter filter" in shown[2], "Summary: %r" % shown[2])
                filters = saved_filters(app)
                check_equal((filters.get(EXAMPLE_FILTERS["NoRX"]), filters.get("Near"),
                             EXAMPLE_FILTERS["Near"] in filters), (True, True, False),
                            "NoRX and the imported Near ticked")
                quit_and_check_log(app)
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def test_filter_upgrade():
    """Column filters saved by an earlier version aren't used, but are left
    in the configuration; and the examples are added only once."""
    with ReporterServer() as server:
        server.station("K1ABC", "FN42").set_frequency(14236000)
        server.station("VK5DGR", "PF95", rx_only=True).set_frequency(7177000)
        everyone = ["VK5DGR", "K1ABC"]

        ops = ["-1"] * 13
        values = [""] * 13
        ops[DISTANCE], values[DISTANCE] = "0", "9000"
        ops[STATUS], values[STATUS] = "3", "RX Only"
        config_dir = tempfile.mkdtemp(prefix="freedvtest-config-")
        try:
            config = os.path.join(config_dir, "freedv.conf")
            folder = os.path.join(config_dir, "filters")
            old = {"/Reporting/FreeDV/ColumnFilterOperators": ",".join(ops),
                   "/Reporting/FreeDV/ColumnFilterValues": ",".join(values),
                   "/Reporting/FreeDV/EnableMaxIdleFilter": True, "/Reporting/FreeDV/MaxIdleMinutes": 30}
            freedvtest.write_config(config, reporter_settings(
                server.hostname, **dict(old, **{"/Reporting/FreeDV/SavedFilters/Folder": folder})))
            with freedvtest.start(config=config) as app:
                open_reporter(app)
                wait_for_callsigns(app, everyone)
                check_filter_button(app, "SF", on=False)
                choose_filter(app, EXAMPLE_FILTERS["NoRX"])
                wait_for_callsigns(app, ["K1ABC"])
                app.answer_next_message_box("yes")
                app.menu("Manage Filters/Delete/NoRX", window="reporter")
                wait_for_callsigns(app, everyone)
                app.message_boxes(clear=True)
                quit_and_check_log(app)

            saved = freedvtest.read_config(config)
            for key in ["ColumnFilterOperators", "ColumnFilterValues"]:
                check_equal(saved.get("/Reporting/FreeDV/" + key), old["/Reporting/FreeDV/" + key], key)

            # A deleted example stays deleted.
            with freedvtest.start(config=config) as app:
                open_reporter(app)
                wait_for_callsigns(app, everyone)
                check_equal(sorted(os.listdir(folder)), ["Near.fdvfilter", "TX30.fdvfilter"], "Filter files")
                quit_and_check_log(app)
        finally:
            shutil.rmtree(config_dir, ignore_errors=True)


def test_compass_filters():
    """Filtering the Hdg column by compass points while it shows them, rather
    than by degrees."""
    with ReporterServer() as server:
        server.station("K1ABC", "FN42").set_frequency(14236000)
        server.station("VK5DGR", "PF95").set_frequency(7177000)
        server.station("W6XYZ", "DM13").set_frequency(28330000)
        everyone = ["VK5DGR", "K1ABC", "W6XYZ"]

        def labels(app):
            return [item["label"] for item in app.column_context_menu(LIST, HEADING)]

        def set_filter(app, operator, value):
            app.column_context_menu(LIST, HEADING, choose=operator)
            app.wait_for_window("@Quick Filter")
            app.set_value("quickFilter.value", value)
            app.click("@Quick Filter/OK")
            app.wait_for_window_closed("@Quick Filter")
            app.activate("reporter")

        # In degrees, the column offers only comparisons of numbers.
        with freedvtest.start(settings=reporter_settings(server.hostname)) as app:
            open_reporter(app)
            wait_for_callsigns(app, everyone)
            check("<  (Less than)" in labels(app) and "Is" not in labels(app), "Menu in degrees: %r" % labels(app))
            quit_and_check_log(app)

        settings = reporter_settings(server.hostname, **{"/Reporting/DirectionAsCardinal": True})
        with freedvtest.start(settings=settings) as app:
            open_reporter(app)
            wait_for_callsigns(app, everyone)
            check(["Is", "Is not", "Contains", "Does not contain"] ==
                  [label for label in labels(app) if label.startswith("Is") or "ontain" in label] and
                  "<  (Less than)" not in labels(app), "Menu in compass points: %r" % labels(app))
            shown = {row[CALLSIGN]: row[HEADING] for row in app.rows(LIST)}
            check(len(set(shown.values())) == 3, "Headings: %r" % shown)

            # Each station by its compass point, in any case, then all but it.
            for callsign, point in shown.items():
                set_filter(app, "Is", point.lower())
                wait_for_callsigns(app, [callsign])
                app.column_context_menu(LIST, HEADING, choose="Is")
                app.wait_for_window("@Quick Filter")
                app.click("quickFilter.remove")
                app.wait_for_window_closed("@Quick Filter")
                app.activate("reporter")
                wait_for_callsigns(app, everyone)
                set_filter(app, "Is not", point)
                wait_for_callsigns(app, [other for other in everyone if other != callsign])
                app.column_context_menu(LIST, HEADING, choose=REMOVE_COLUMN)
                wait_for_callsigns(app, everyone)

            # Those with a part of the compass in their names.
            for part in ["N", "E", "S", "W"]:
                set_filter(app, "Contains", part)
                wait_for_callsigns(app, [callsign for callsign, point in shown.items() if part in point])
                app.column_context_menu(LIST, HEADING, choose=REMOVE_COLUMN)
                wait_for_callsigns(app, everyone)

            # Several at once.
            set_filter(app, "Is", shown["K1ABC"] + " " + shown["W6XYZ"])
            wait_for_callsigns(app, ["K1ABC", "W6XYZ"])
            app.column_context_menu(LIST, HEADING, choose=REMOVE_COLUMN)
            wait_for_callsigns(app, everyone)

            # Degrees aren't compass points.
            set_filter(app, "Is", "45")
            messages = [box["message"] for box in app.message_boxes(clear=True)]
            check(len(messages) == 1 and "compass points" in messages[0], "Messages displayed: %r" % messages)
            time.sleep(1)
            check_equal(callsigns(app), everyone, "Callsigns listed after degrees")
            quit_and_check_log(app)


def test_numeric_filters():
    """Filtering by the columns that hold numbers, with each comparison."""
    with ReporterServer() as server:
        k1abc = server.station("K1ABC", "FN42")
        k1abc.set_frequency(14236000)
        vk5dgr = server.station("VK5DGR", "PF95")
        vk5dgr.set_frequency(7177000)
        w6xyz = server.station("W6XYZ", "DM13")
        w6xyz.set_frequency(28330000)
        everyone = ["VK5DGR", "K1ABC", "W6XYZ"]

        def set_filter(app, column, operator, value):
            app.column_context_menu(LIST, column, choose=operator)
            app.wait_for_window("@Quick Filter")
            app.set_value("quickFilter.value", value)
            app.click("@Quick Filter/OK")
            app.wait_for_window_closed("@Quick Filter")
            app.activate("reporter")

        def clear_filter(app, column):
            app.column_context_menu(LIST, column, choose=REMOVE_COLUMN)
            wait_for_callsigns(app, everyone)

        def compare_all(app, column, threshold, values):
            """Every comparison against one threshold."""
            for operator, keeps in [(">= (Greater or equal to)", lambda value: value >= threshold),
                                    (">  (Greater than)", lambda value: value > threshold),
                                    ("=  (Equal to)", lambda value: value == threshold),
                                    ("!= (Not equal to)", lambda value: value != threshold),
                                    ("<  (Less than)", lambda value: value < threshold),
                                    ("<= (Less or equal to)", lambda value: value <= threshold)]:
                set_filter(app, column, operator, str(threshold))
                wait_for_callsigns(app, [callsign for callsign in everyone if keeps(values[callsign])])
                clear_filter(app, column)

        def between(app, column):
            """A threshold halfway between the two closest values shown, so
            that no row's rounded one is right on it."""
            shown = sorted(number(row[column]) for row in app.rows(LIST))
            gap, index = min((shown[i + 1] - shown[i], i) for i in range(len(shown) - 1))
            check(gap > 2, "Column %d values are %r" % (column, shown))
            return int(shown[index] + gap // 2)

        for as_khz in [False, True]:
            settings = reporter_settings(server.hostname, **{"/Reporting/FrequencyAsKHz": as_khz})
            with freedvtest.start(settings=settings) as app:
                open_reporter(app)
                wait_for_callsigns(app, everyone)
                k1abc.receive("W6XYZ", "RADEV2", 12)
                vk5dgr.receive("W6XYZ", "RADEV2", -2)
                w6xyz.receive("K1ABC", "RADEV2", 5)
                wait_for_cell(app, "W6XYZ", RX_CALLSIGN, "K1ABC")
                wait_for_cell(app, "VK5DGR", RX_CALLSIGN, "W6XYZ")

                # Frequency, in the units that it's displayed in.
                twenty = "14236" if as_khz else "14.236"
                for operator, listed in [(">= (Greater or equal to)", ["K1ABC", "W6XYZ"]),
                                         (">  (Greater than)", ["W6XYZ"]),
                                         ("=  (Equal to)", ["K1ABC"]),
                                         ("!= (Not equal to)", ["VK5DGR", "W6XYZ"]),
                                         ("<  (Less than)", ["VK5DGR"]),
                                         ("<= (Less or equal to)", ["VK5DGR", "K1ABC"])]:
                    set_filter(app, FREQUENCY, operator, twenty)
                    wait_for_callsigns(app, listed)
                    clear_filter(app, FREQUENCY)

                if not as_khz:
                    # The other numeric columns as well, with every
                    # comparison. SNRs are exact, so one threshold lands on a
                    # station; distances and headings are only shown rounded,
                    # so their thresholds sit clear of every row.
                    compare_all(app, SNR, 5, {row[CALLSIGN]: number(row[SNR]) for row in app.rows(LIST)})
                    compare_all(app, HEADING, between(app, HEADING),
                                {row[CALLSIGN]: number(row[HEADING]) for row in app.rows(LIST)})
                    compare_all(app, DISTANCE, between(app, DISTANCE),
                                {row[CALLSIGN]: number(row[DISTANCE]) for row in app.rows(LIST)})

                # A filter that isn't a number isn't taken.
                set_filter(app, DISTANCE, ">  (Greater than)", "far")
                messages = [box["message"] for box in app.message_boxes(clear=True)]
                check(len(messages) == 1 and "needs a number" in messages[0], "Messages displayed: %r" % messages)
                time.sleep(1)
                check_equal(callsigns(app), everyone, "Callsigns listed after a distance that isn't a number")
                check_filter_button(app, "SF", on=False)

                # A station that's selected and then filtered out isn't selected when it
                # comes back. (What's selected in the meantime depends on the version of
                # wxWidgets: nothing, or the row that took its place.)
                app.select_row(LIST, (CALLSIGN, "K1ABC"))
                check_equal([row[CALLSIGN] for row in app.rows(LIST) if row["selected"]], ["K1ABC"],
                            "Selected station")
                set_filter(app, CALLSIGN, "Is not", "K1ABC")
                wait_for_callsigns(app, ["VK5DGR", "W6XYZ"])
                clear_filter(app, CALLSIGN)
                check("K1ABC" not in [row[CALLSIGN] for row in app.rows(LIST) if row["selected"]],
                      "K1ABC is selected again on being listed again")

                quit_and_check_log(app)


def test_status_message_flags():
    """Regional flags in a status message are several characters that have
    to be removed together, or what's left of one isn't a flag any more."""
    black_flag = "\U0001F3F4"
    scotland = black_flag + "".join(chr(0xE0000 + ord(letter)) for letter in "gbsct") + "\U000E007F"

    with ReporterServer() as server:
        with freedvtest.start(settings=reporter_settings(server.hostname)) as app:
            open_reporter(app)

            # A whole flag is left alone, wherever it is.
            for message in [scotland, "Hello from " + scotland, scotland + " and " + scotland]:
                app.set_value("reporter.cbStatusMessage", message)
                check_equal(app.get("reporter.cbStatusMessage")["value"], message, "Status message with a flag")

            # One that's lost its end (as backspacing over it does) goes entirely.
            app.set_value("reporter.cbStatusMessage", "Hello from " + scotland[:-1] + "!")
            check_equal(app.get("reporter.cbStatusMessage")["value"], "Hello from !",
                        "Status message after part of a flag was removed")
            app.set_value("reporter.cbStatusMessage", scotland[:-2])
            check_equal(app.get("reporter.cbStatusMessage")["value"], "", "Status message that was only part of a flag")

            # As do parts of one that are left over.
            app.set_value("reporter.cbStatusMessage", "Hello" + scotland[2:4] + " there")
            check_equal(app.get("reporter.cbStatusMessage")["value"], "Hello there",
                        "Status message after the start of a flag was removed")

            # A plain black flag is a flag in its own right.
            app.set_value("reporter.cbStatusMessage", black_flag + " ahoy")
            check_equal(app.get("reporter.cbStatusMessage")["value"], black_flag + " ahoy", "Status message")
            # A flag's start character followed by characters a flag should
            # never have goes, along with any tags behind it.
            app.set_value("reporter.cbStatusMessage",
                          "Hi" + black_flag + "".join(chr(0xE0000 + ord(letter)) for letter in "gs") + chr(0xE007B) + "!")
            check_equal(app.get("reporter.cbStatusMessage")["value"], "Hi!",
                        "Status message after a start character with the wrong characters behind it")

            # Characters in the tag range that flags never use stay put.
            unusual = chr(0xE0080)
            app.set_value("reporter.cbStatusMessage", "Hello" + unusual + " there")
            check_equal(app.get("reporter.cbStatusMessage")["value"], "Hello" + unusual + " there",
                        "Status message with a character outside the tag range flags use")

            quit_and_check_log(app)


def test_text_filters():
    """Filtering by each of the columns that hold text."""
    with ReporterServer() as server:
        k1abc = server.station("K1ABC", "FN42", version="alpha 3")
        k1abc.set_frequency(14236000)
        k1abc.set_message("Calling CQ")
        vk5dgr = server.station("VK5DGR", "PF95", version="alpha 1", rx_only=True)
        vk5dgr.set_frequency(7177000)
        w6xyz = server.station("W6XYZ", "DM13", version="alpha 2")
        w6xyz.set_frequency(28330000)
        w6xyz.set_message("Listening")
        everyone = ["VK5DGR", "K1ABC", "W6XYZ"]

        def set_filter(app, column, operator, value):
            app.column_context_menu(LIST, column, choose=operator)
            app.wait_for_window("@Quick Filter")
            app.set_value("quickFilter.value", value)
            app.click("@Quick Filter/OK")
            app.wait_for_window_closed("@Quick Filter")
            app.activate("reporter")

        with freedvtest.start(settings=reporter_settings(server.hostname)) as app:
            open_reporter(app)
            wait_for_callsigns(app, everyone)
            k1abc.transmit("RADEV2", True)
            wait_for_cell(app, "K1ABC", STATUS, "TX")
            vk5dgr.receive("K1ABC", "RADEV2", 9)
            wait_for_cell(app, "VK5DGR", RX_CALLSIGN, "K1ABC")
            wait_for_cell(app, "W6XYZ", MESSAGE, "Listening")

            for column, operator, value, listed in [
                    (LOCATOR, "Is", "fn42", ["K1ABC"]),                 # whatever its case
                    (LOCATOR, "Is not", "FN42", ["VK5DGR", "W6XYZ"]),
                    (LOCATOR, "Starts with", "d", ["W6XYZ"]),
                    (LOCATOR, "Does not start with", "D", ["VK5DGR", "K1ABC"]),
                    (VERSION, "Is", "alpha 2", ["W6XYZ"]),
                    (VERSION, "Contains", "HA 1", ["VK5DGR"]),
                    (VERSION, "Does not contain", "1", ["K1ABC", "W6XYZ"]),
                    (TX_MODE, "Is", "RADEV2", ["K1ABC"]),
                    (STATUS, "Is", "RX Only", ["VK5DGR"]),
                    (STATUS, "Is", "TX", ["K1ABC"]),
                    (MESSAGE, "Is", "listening", ["W6XYZ"]),
                    (MESSAGE, "Is not", "", ["K1ABC", "W6XYZ"]),
                    (MESSAGE, "Contains", "cq", ["K1ABC"]),
                    (RX_CALLSIGN, "Is", "K1ABC", ["VK5DGR"]),
                    (RX_CALLSIGN, "Is", "", ["K1ABC", "W6XYZ"])]:
                set_filter(app, column, operator, value)
                wait_for_callsigns(app, listed)
                app.column_context_menu(LIST, column, choose=REMOVE_COLUMN)
                wait_for_callsigns(app, everyone)

            # A message starting with a number, as nets use for the order
            # stations are in; no value is asked for.
            w6xyz.set_message("2 - next, please")
            wait_for_cell(app, "W6XYZ", MESSAGE, "2 - next, please")
            app.column_context_menu(LIST, MESSAGE, choose="Starts with a number")
            wait_for_callsigns(app, ["W6XYZ"])
            check(not app.window_exists("@Quick Filter"), "A value was asked for")
            app.column_context_menu(LIST, MESSAGE, choose=REMOVE_COLUMN)
            app.column_context_menu(LIST, MESSAGE, choose="Does not start with a number")
            wait_for_callsigns(app, ["VK5DGR", "K1ABC"])
            app.column_context_menu(LIST, MESSAGE, choose=REMOVE_COLUMN)
            wait_for_callsigns(app, everyone)

            # Times are filtered by how many minutes ago they were. Only
            # K1ABC has transmitted; never is longer ago than anything.
            set_filter(app, LAST_TX, "Within the last (minutes)", "60")
            wait_for_callsigns(app, ["K1ABC"])
            app.column_context_menu(LIST, LAST_TX, choose=REMOVE_COLUMN)
            set_filter(app, LAST_TX, "More than (minutes) ago", "60")
            wait_for_callsigns(app, ["VK5DGR", "W6XYZ"])
            app.column_context_menu(LIST, LAST_TX, choose=REMOVE_COLUMN)
            wait_for_callsigns(app, everyone)
            set_filter(app, LAST_UPDATE, "More than (minutes) ago", "60")
            wait_for_callsigns(app, [])
            app.column_context_menu(LIST, LAST_UPDATE, choose=REMOVE_COLUMN)
            set_filter(app, LAST_UPDATE, "Within the last (minutes)", "60")
            wait_for_callsigns(app, everyone)
            app.column_context_menu(LIST, LAST_UPDATE, choose=REMOVE_COLUMN)
            wait_for_callsigns(app, everyone)

            quit_and_check_log(app)


def test_dark_appearance():
    """A dark desktop theme reaching the window: the rows go dark, and the
    filter button still works."""
    with ReporterServer() as server:
        server.station("K1ABC", "FN42").set_frequency(14236000)

        with freedvtest.start(settings=reporter_settings(server.hostname),
                              env={"GTK_THEME": "Adwaita:dark"}) as app:
            open_reporter(app)
            wait_for_callsigns(app, ["K1ABC"])

            # The rows are dark, which is how wxWidgets tells that this is a
            # dark appearance.
            colour = app.wait_until(lambda: (row_for(app, "K1ABC")["background"] or "").lstrip("#"),
                                    timeout=15, description="K1ABC's row colour")
            red, green, blue = (int(colour[i:i + 2], 16) for i in (0, 2, 4))
            if max(red, green, blue) >= 128:
                print("Skipping: this desktop didn't go dark (K1ABC's row is %s)" % colour,
                      flush=True)
                quit_and_check_log(app)
                sys.exit(SKIPPED)

            choose_filter(app, EXAMPLE_FILTERS["NoRX"])
            check_filter_button(app, "SF", on=True)
            wait_for_callsigns(app, ["K1ABC"])

            quit_and_check_log(app)


def test_saved_filters():
    """The window opening with filters that were left on the last time."""
    with ReporterServer() as server:
        server.station("K1ABC", "FN42").set_frequency(14236000)
        server.station("VK5DGR", "PF95").set_frequency(7177000)
        server.station("W6XYZ", "DM13").set_frequency(14240000)

        saved = {"/Reporting/FreeDV/BandFilterTracksFrequency": True,
                 "/Reporting/FreeDV/BandFilterTracking/TracksFreqBand": True,
                 "/Reporting/FreeDV/BandFilterTracking/TracksExactFreq": False,
                 "/Windows/FreeDVReporter/msgEditDialogWidth": 520,
                 "/Reporting/FreeDV/RecentStatusTexts": "73"}
        with freedvtest.start(settings=reporter_settings(server.hostname, **saved)) as app:
            open_reporter(app)

            # Following FreeDV's band (20m), so only who's on it.
            wait_for_callsigns(app, ["K1ABC", "W6XYZ"])
            check_equal(app.get("reporter.ckTrackFrequency")["value"], True, "Track checked")
            check_equal(app.get("reporter.cbBandFilter")["enabled"], False, "Band filter enabled while tracking")
            check_equal((app.get("reporter.rbTrackFreqBand")["value"], app.get("reporter.rbTrackExactFreq")["value"]),
                        (True, False), "Tracking by band and by exact frequency")

            # Following the exact frequency instead leaves just the one.
            app.set_value("reporter.rbTrackExactFreq", True)
            wait_for_callsigns(app, ["K1ABC"])
            app.set_value("reporter.rbTrackFreqBand", True)
            wait_for_callsigns(app, ["K1ABC", "W6XYZ"])

            # Not following it at all gives the band filter back.
            app.set_value("reporter.ckTrackFrequency", False)
            check_equal(app.get("reporter.cbBandFilter")["enabled"], True, "Band filter enabled without tracking")
            wait_for_callsigns(app, ["VK5DGR", "K1ABC", "W6XYZ"])

            # The window for a new saved message comes back as wide as it was left.
            app.combo_popup("reporter.cbStatusMessage", True)
            app.wait_until(lambda: app.get("reporter.lbSavedMessages")["shown"],
                           description="the saved messages to be listed")
            # Editing the saved message opens the editor as wide as it was
            # left last time; pressing OK without changing anything changes
            # nothing.
            app.context_menu("reporter.lbSavedMessages", item=0, choose="Edit message")
            dialog = app.wait_for_window("@Edit Message")
            check(dialog["clientSize"][0] > 400, "Editor width from last time: %r" % (dialog["clientSize"],))
            check_equal(app.get("@Edit Message/wxTextCtrl")["value"], "73", "Message being edited")
            app.click("@Edit Message/OK")
            app.wait_for_window_closed("@Edit Message")
            time.sleep(1)
            app.combo_popup("reporter.cbStatusMessage", True)
            app.wait_until(lambda: app.get("reporter.lbSavedMessages")["shown"],
                           description="the saved messages to be listed")

            # Mouse behaviour of the list itself: moving the pointer over
            # an item highlights it, but moving over the empty space below
            # the items doesn't; a press and release there isn't a pick,
            # and a press-and-release that moved a long way counts as
            # scrolling rather than a pick, leaving the list open with
            # nothing chosen either way.
            saved_list = "reporter.lbSavedMessages"
            before = app.get(saved_list)["selection"]
            app.mouse(saved_list, "motion", x=0.5, y=0.95)
            time.sleep(0.5)
            check_equal(app.get(saved_list)["selection"], before,
                        "Selection after moving over empty space")
            app.mouse(saved_list, "motion", x=0.5, y=0.05)
            time.sleep(0.5)
            check_equal(app.get(saved_list)["selection"], 0, "Item highlighted by the pointer")
            app.mouse(saved_list, "left_down", x=0.5, y=0.05)
            app.mouse(saved_list, "left_up", x=0.5, y=0.95)
            time.sleep(0.5)
            check_equal(app.get(saved_list)["shown"], True, "List still open after dragging down")
            check_equal(app.get(saved_list)["selection"], 0, "Selection after dragging down")
            app.mouse(saved_list, "left_down", x=0.05, y=0.5)
            app.mouse(saved_list, "left_up", x=0.95, y=0.5)
            time.sleep(0.5)
            check_equal(app.get(saved_list)["shown"], True, "List still open after dragging across")
            check_equal(app.get(saved_list)["selection"], 0, "Selection after dragging across")
            app.mouse(saved_list, "left_down", x=0.5, y=0.95)
            app.mouse(saved_list, "left_up", x=0.5, y=0.95)
            time.sleep(0.5)
            check_equal(app.get(saved_list)["shown"], True, "List still open after clicking below the items")
            check_equal(app.get(saved_list)["selection"], 0, "Selection after clicking below the items")

            app.context_menu("reporter.lbSavedMessages", item=0, choose="Add new message")
            dialog = app.wait_for_window("@Add Message")
            check_equal(dialog["label"], "Add Message", "Window title")
            app.click("@Add Message/Cancel")
            app.wait_for_window_closed("@Add Message")
            app.activate("reporter")

            quit_and_check_log(app)


def test_selection():
    """What unselects a station, other than selecting another."""
    from test_log_qso import WsjtxListener
    with audio_devices(), ReporterServer() as server, WsjtxListener() as logger:
        k1abc = server.station("K1ABC", "FN42")
        k1abc.set_frequency(14240000)
        server.station("VK5DGR", "PF95").set_frequency(7177000)

        settings = reporter_settings(server.hostname)
        settings.update(audio_settings())
        settings.update({"/Reporting/UDP/Enable": True, "/Reporting/UDP/Hostname": "127.0.0.1",
                         "/Reporting/UDP/Port": logger.port})
        with freedvtest.start(settings=settings) as app:
            open_reporter(app)
            wait_for_callsigns(app, ["VK5DGR", "K1ABC"])
            start_modem(app)
            app.wait_until(lambda: CALLSIGN_OF_FREEDV in callsigns(app), description="FreeDV to be listed")

            def selected():
                return [row[CALLSIGN] for row in app.rows(LIST) if row["selected"]]

            def select(callsign):
                app.select_row(LIST, (CALLSIGN, callsign))
                check_equal(selected(), [callsign], "Selected station")
                check_equal(app.get("reporter.btnSendQSY")["enabled"], True, "Request QSY enabled")

            # Clicking somewhere else in the window
            select("K1ABC")
            app.mouse("reporter", "left_down", x=0.5, y=0.02)
            app.wait_until(lambda: selected() == [], timeout=5, description="K1ABC to be unselected")
            check_equal(app.get("reporter.btnSendQSY")["enabled"], False, "Request QSY enabled with nobody selected")

            # Clicking on a column's heading
            select("VK5DGR")
            app.click_column(LIST, CALLSIGN)
            app.wait_until(lambda: selected() == [], timeout=5, description="VK5DGR to be unselected")
            check_equal(app.get("reporter.btnSendQSY")["enabled"], False, "Request QSY enabled after sorting")

            # FreeDV's own row isn't offered QSY to itself.
            app.select_row(LIST, (CALLSIGN, CALLSIGN_OF_FREEDV))
            check_equal(selected(), [CALLSIGN_OF_FREEDV], "Selected station")
            check_equal(app.get("reporter.btnSendQSY")["enabled"], False,
                        "Request QSY enabled for FreeDV's own row")

            # The window following FreeDV's own frequency rather than a
            # chosen band: the rows follow the frequency while the filter
            # combo's own selection stays put.
            app.activate("reporter")
            app.set_value("reporter.ckTrackFrequency", True)
            check_equal(app.get("reporter.cbBandFilter")["enabled"], False,
                        "Band filter disabled while following the frequency")
            check_equal(app.get("reporter.cbBandFilter")["value"], "All",
                        "Band filter combo untouched while tracking")
            app.wait_until(lambda: sorted(callsigns(app)) == ["AA1ZZZ", "K1ABC"], timeout=15,
                           description="only the 20 m stations to be listed")

            # A change of frequency within the same band changes nothing.
            app.set_value("main.cboReportFrequency", "14.2400")
            app.focus("main.cboReportFrequency", lost=True)
            app.wait_until(lambda: sorted(callsigns(app)) == ["AA1ZZZ", "K1ABC"], timeout=15,
                           description="still only the 20 m stations")
            check_equal(app.get("reporter.cbBandFilter")["value"], "All",
                        "Band filter combo after a change within the band")

            # Following the exact frequency instead re-applies the filter on
            # every change, even when the band stays the same.
            app.set_value("reporter.rbTrackExactFreq", True)
            time.sleep(1)
            app.set_value("main.cboReportFrequency", "14.2360")
            app.focus("main.cboReportFrequency", lost=True)
            app.wait_until(lambda: sorted(callsigns(app)) == ["AA1ZZZ"], timeout=15,
                           description="only the exact frequency to be listed")

            # A change to a different band follows it.
            app.set_value("main.cboReportFrequency", "7.1770")
            app.focus("main.cboReportFrequency", lost=True)
            app.wait_until(lambda: sorted(callsigns(app)) == ["AA1ZZZ", "VK5DGR"], timeout=15,
                           description="only the 40 m stations to be listed")

            # Not following it at all gives the band filter back.
            app.activate("reporter")
            app.set_value("reporter.ckTrackFrequency", False)
            check_equal(app.get("reporter.cbBandFilter")["enabled"], True,
                        "Band filter enabled without tracking")
            app.set_value("reporter.cbBandFilter", "All")
            app.wait_until(lambda: sorted(callsigns(app)) == ["AA1ZZZ", "K1ABC", "VK5DGR"], timeout=15,
                           description="all the stations to be listed")

            # The station leaving. (What's selected afterwards depends on
            # the version of wxWidgets, but it isn't them.)
            select("K1ABC")
            k1abc.disconnect()
            app.wait_until(lambda: "K1ABC" not in callsigns(app), timeout=15, description="K1ABC to go")
            check("K1ABC" not in selected(), "K1ABC is still selected after leaving")

            # Logging and recording now, after the chosen station left:
            # its details went with it, so the windows fall back to what
            # the main window says.
            app.click("main.btnLogQSO")
            app.wait_for_window("logEntry")
            app.click("logEntry.btnCancel")
            app.wait_for_window_closed("logEntry")
            app.click("main.btnRecord")
            app.wait_for_window("beginRecording")
            app.click("beginRecording.btnCancel")
            app.wait_for_window_closed("beginRecording")

            stop_modem(app)

            # With FreeDV off the air, nobody can be asked to QSY.
            app.activate("reporter")
            app.select_row(LIST, (CALLSIGN, "VK5DGR"))
            check("VK5DGR" in selected(), "VK5DGR selected after stopping")
            check_equal(app.get("reporter.btnSendQSY")["enabled"], False,
                        "Request QSY enabled with FreeDV off the air")

            quit_and_check_log(app)


def test_window_position():
    """The window goes back where it was left, wherever that is on the
    display, as the main window does (see test_main_window.py's
    test_window_position()), and is brought back onto the display when too
    little of its title bar would be on it. On a 3840x2160 display of its
    own with no window manager, so that the window goes exactly where
    FreeDV puts it."""
    with freedvtest.private_display(3840, 2160) as env:
        if env is None:
            print("SKIPPED: needs Xvfb", flush=True)
            sys.exit(SKIPPED)

        with ReporterServer() as server:
            def saved_geometry(left, top, width=1200, height=500):
                extra = {"/Windows/FreeDVReporter/left": left, "/Windows/FreeDVReporter/top": top,
                         "/Windows/FreeDVReporter/width": width, "/Windows/FreeDVReporter/height": height}
                with freedvtest.start(settings=reporter_settings(server.hostname, **extra), env=env) as app:
                    app.wait_for_window("main")
                    app.menu("Tools/FreeDV Reporter")
                    app.wait_for_window("reporter")
                    quit_and_check_log(app)
                    saved = freedvtest.read_config(app.config_path)
                return tuple(int(saved["/Windows/FreeDVReporter/" + name])
                             for name in ("left", "top", "width", "height"))

            check_equal(saved_geometry(2500, 1500), (2500, 1500, 1200, 500), "Window left beyond 2048 pixels")
            check_equal(saved_geometry(3791, 100), (20, 20, 1200, 500),
                        "Window with 49 pixels of its title bar on the display")
            check_equal(saved_geometry(100, -500), (20, 20, 1200, 500), "Window above the display")


def test_window():
    """Opening and closing the window, and it remembering how it was left."""
    config_dir = tempfile.mkdtemp(prefix="freedvtest-config-")
    try:
        config = os.path.join(config_dir, "freedv.conf")
        with ReporterServer() as server:
            for callsign, frequency in [("K1ABC", 14236000), ("W2DEF", 14240000), ("VK5DGR", 7177000)]:
                server.station(callsign, "FN42").set_frequency(frequency)

            freedvtest.write_config(config, reporter_settings(server.hostname))
            with freedvtest.start(config=config) as app:
                app.wait_for_window("main")
                time.sleep(1)
                check(not app.window_exists("reporter"), "The window opened by itself")

                open_reporter(app)
                check_equal(app.get("reporter")["label"], "FreeDV Reporter (freedv.conf)", "Window title")
                wait_for_callsigns(app, ["VK5DGR", "K1ABC", "W2DEF"])

                # The Close button and the title bar's close button both
                # just hide it.
                app.click("reporter.btnClose")
                app.wait_for_window_closed("reporter")
                open_reporter(app)
                wait_for_callsigns(app, ["VK5DGR", "K1ABC", "W2DEF"])
                app.close("reporter")
                app.wait_for_window_closed("reporter")
                open_reporter(app)

                # Leave it open, sorted and filtered, with a column hidden.
                app.click_column(LIST, CALLSIGN)
                app.click_column(LIST, CALLSIGN)
                app.set_value("reporter.cbBandFilter", "20 m")
                app.menu("Show/Version", window="reporter")
                wait_for_callsigns(app, ["W2DEF", "K1ABC"])
                quit_and_check_log(app)

            with freedvtest.start(config=config) as app:
                # It was open, so it opens again, just as it was.
                app.wait_for_window("reporter")
                app.activate("reporter")
                check_equal(sort_order(app), (CALLSIGN, False), "Sort order after restarting")
                check_equal(app.get("reporter.cbBandFilter")["value"], "20 m", "Band filter after restarting")
                check("Version" not in column_titles(app), "The hidden column is back after restarting")
                check_equal(app.menu_checked("Show/Version", window="reporter"), False, "Show/Version checked")
                wait_for_callsigns(app, ["W2DEF", "K1ABC"])

                # Closed this time, so it should stay closed.
                app.click("reporter.btnClose")
                app.wait_for_window_closed("reporter")
                quit_and_check_log(app)

            with freedvtest.start(config=config) as app:
                app.wait_for_window("main")
                time.sleep(1)
                check(not app.window_exists("reporter"), "The window opened by itself after being closed")
                quit_and_check_log(app)
    finally:
        shutil.rmtree(config_dir, ignore_errors=True)


def test_damaged_layout():
    """Saved column orders and window positions that make no sense (as from
    another version of FreeDV, or a screen that's no longer there)."""
    config_dir = tempfile.mkdtemp(prefix="freedvtest-config-")
    try:
        config = os.path.join(config_dir, "freedv.conf")
        with ReporterServer() as server:
            server.station("K1ABC", "FN42").set_frequency(14236000)

            freedvtest.write_config(config, reporter_settings(server.hostname))
            with freedvtest.start(config=config) as app:
                open_reporter(app)
                wait_for_callsigns(app, ["K1ABC"])
                titles = column_titles(app, shown_only=False)
                quit_and_check_log(app)
            saved = freedvtest.read_config(config)
            order = [entry for entry in str(saved["/Reporting/FreeDV/ColumnOrder"]).split(",") if entry != ""]
            check_equal(len(order), len(titles), "Columns in the saved order (%r)" % saved["/Reporting/FreeDV/ColumnOrder"])

            # Columns that don't exist, one that's there twice and so one
            # that's missing; and then only a few of them.
            for damaged, where in [(order[:3] + ["99", order[3]] + order[3:-1], (30000, 30000)),
                                   (order[5:8], (-30000, -500)),
                                   (list(reversed(order)), (40, 50))]:
                saved["/Reporting/FreeDV/ColumnOrder"] = ",".join(damaged)
                saved["/Windows/FreeDVReporter/left"], saved["/Windows/FreeDVReporter/top"] = where
                freedvtest.write_config(config, saved)
                with freedvtest.start(config=config) as app:
                    app.wait_for_window("reporter")
                    app.activate("reporter")
                    wait_for_callsigns(app, ["K1ABC"])
                    check_equal(sorted(column_titles(app, shown_only=False)), sorted(titles),
                                "Columns with a saved order of %s" % ",".join(damaged))
                    check_equal(row_for(app, "K1ABC")[LOCATOR], "FN42", "K1ABC's locator")
                    quit_and_check_log(app)
                saved = freedvtest.read_config(config)
                left, top = int(saved["/Windows/FreeDVReporter/left"]), int(saved["/Windows/FreeDVReporter/top"])
                check(-100 <= left <= 4096 and -100 <= top <= 4096,
                      "Asked to be at %r, the window was left at %d,%d" % (where, left, top))
    finally:
        shutil.rmtree(config_dir, ignore_errors=True)


def test_connection_burst():
    """Attempts to reproduce issue #1495: FreeDV crashing in this window
    while a lot of stations come and go (including going and coming straight
    back, which reuses their place in the list) and when it reconnects to a
    busy server.

    Does $FREEDV_BURST_ACTIONS (default 250) things per round. What's done
    is random but the same from run to run; set $FREEDV_BURST_SEED to try
    something else.
    """
    actions_per_round = int(os.environ.get("FREEDV_BURST_ACTIONS", "250"))
    rng = random.Random(int(os.environ.get("FREEDV_BURST_SEED", "1495")))
    grid_squares = ["FN42", "PF95", "DM13", "IO91", "JN58", "PM95", "QF22", "EM48", "KP20", "GG87"]
    frequencies = [1997000, 3625000, 3693000, 5403500, 7177000, 7197000, 14236000, 14240000, 18118000, 21313000,
                   24933000, 28330000, 28720000, 50160000]

    with ReporterServer() as server:
        with freedvtest.start(settings=reporter_settings(server.hostname)) as app:
            open_reporter(app)

            stations = {}  # by callsign
            hidden = {}  # when each station that's hiding for a moment shows itself again, by callsign

            def connect(callsign):
                station = server.station(callsign, rng.choice(grid_squares), rx_only=rng.random() < 0.2)
                station.set_frequency(rng.choice(frequencies))
                stations[callsign] = station

            def check_list():
                """FreeDV should still be there, listing exactly who's on."""
                expected = sorted(stations)
                try:
                    app.wait_until(lambda: sorted(callsigns(app)) == expected, timeout=60)
                except freedvtest.FreeDVError:
                    check_equal(sorted(callsigns(app)), expected, "Callsigns listed")

            def show_again(everyone=False):
                for callsign, when in sorted(hidden.items()):
                    if everyone or when <= time.monotonic():
                        stations[callsign].show()
                        del hidden[callsign]

            def churn(actions=None, seconds=None):
                """Does the given number of things, or keeps going for the
                given time."""
                done = 0
                deadline = time.monotonic() + seconds if seconds is not None else None
                while done < actions if actions is not None else time.monotonic() < deadline:
                    show_again()
                    showing = sorted(set(stations) - set(hidden))
                    callsign = rng.choice(showing) if showing else None
                    action = rng.random()
                    if callsign is None or (action < 0.15 and len(stations) < 60):
                        new_callsign = "W%d%s" % (rng.randrange(10), "".join(rng.choice("ABCDEFGH") for _ in range(3)))
                        if new_callsign not in stations:
                            connect(new_callsign)
                    elif action < 0.25:
                        stations.pop(callsign).disconnect()
                    elif action < 0.40:
                        # Gone and straight back (or back after a moment,
                        # while everything else carries on) as the same
                        # connection...
                        stations[callsign].hide()
                        if rng.random() < 0.5:
                            hidden[callsign] = time.monotonic() + rng.random() * 1.5
                        else:
                            stations[callsign].show()
                    elif action < 0.50:
                        # ...or as a new one.
                        stations.pop(callsign).disconnect()
                        connect(callsign)
                    elif action < 0.65:
                        stations[callsign].set_frequency(rng.choice(frequencies))
                    elif action < 0.75:
                        stations[callsign].transmit("RADEV2", rng.random() < 0.5)
                    elif action < 0.82:
                        stations[callsign].receive(rng.choice(sorted(stations)), "RADEV2", rng.randrange(-5, 30))
                    elif action < 0.88:
                        stations[callsign].set_message(rng.choice(["", "CQ", "QRV", "testing 1 2 3"]))
                    elif action < 0.94:
                        # Things that make the list sort or filter itself again.
                        app.click_column(LIST, rng.choice([CALLSIGN, DISTANCE, FREQUENCY, STATUS, LAST_UPDATE]))
                    elif action < 0.97:
                        app.set_value("reporter.cbBandFilter", rng.choice(["All", "20 m", "40 m", "All"]))
                    else:
                        app.rows(LIST)

                    done += 1
                    if done % 50 == 0:
                        app.command("ping")
                show_again(everyone=True)
                return done

            # A busy server to begin with...
            for number in range(40):
                connect("K%dAB%s" % (number % 10, "ABCDEFGHIJ"[number // 10]))
            check_list()

            for round_number in range(4):
                actions = churn(actions_per_round)
                print("Round %d: %d actions, %d stations on" % (round_number + 1, actions, len(stations)), flush=True)
                app.set_value("reporter.cbBandFilter", "All")
                check_list()

                if round_number in (0, 2):
                    # ...which FreeDV then loses its connection to. It
                    # reconnects after a few seconds to find mostly the same
                    # stations as before, still coming and going.
                    server.interrupt_freedv()
                    churn(seconds=8)
                    app.set_value("reporter.cbBandFilter", "All")
                    check_list()
                elif round_number == 1:
                    # Or the server itself goes away, so that everyone has to
                    # reconnect to it at once.
                    stations.clear()
                    server.restart()
                    for number in range(40):
                        connect("N%dXY%s" % (number % 10, "ABCDEFGHIJ"[number // 10]))
                    check_list()

            for callsign in sorted(stations):
                stations.pop(callsign).disconnect()
            check_list()

            quit_and_check_log(app)



def test_frequency_in_khz():
    """The list when frequencies are reported in kHz rather than MHz:
    cells and filter comparisons both use the chosen unit."""
    with ReporterServer() as server:
        k1abc = server.station("K1ABC", "FN42")
        k1abc.set_frequency(14236000)
        vk5dgr = server.station("VK5DGR", "PF95")
        vk5dgr.set_frequency(7177000)

        with freedvtest.start(settings=reporter_settings(server.hostname,
                                                         **{"/Reporting/FrequencyAsKHz": True})) as app:
            open_reporter(app)
            wait_for_callsigns(app, ["VK5DGR", "K1ABC"])
            # (Without the separators some regions put between thousands.)
            wait_for_cell(app, "K1ABC", FREQUENCY, lambda text: text.replace(",", "") == "14236.0")

            def set_filter(column, operator, value):
                app.column_context_menu(LIST, column, choose=operator)
                app.wait_for_window("@Quick Filter")
                app.set_value("quickFilter.value", value)
                app.click("@Quick Filter/OK")
                app.wait_for_window_closed("@Quick Filter")
                app.activate("reporter")

            # Filter values are given in the column's own units.
            set_filter(FREQUENCY, ">= (Greater or equal to)", "10000")
            wait_for_callsigns(app, ["K1ABC"])
            app.column_context_menu(LIST, FREQUENCY, choose=REMOVE_COLUMN)
            wait_for_callsigns(app, ["VK5DGR", "K1ABC"])
            set_filter(FREQUENCY, "<  (Less than)", "10000")
            wait_for_callsigns(app, ["VK5DGR"])
            app.column_context_menu(LIST, FREQUENCY, choose=REMOVE_COLUMN)
            wait_for_callsigns(app, ["VK5DGR", "K1ABC"])

            # Frequency changes come out in kHz too.
            k1abc.set_frequency(3500000)
            wait_for_cell(app, "K1ABC", FREQUENCY, lambda text: text.replace(",", "") == "3500.0")

            quit_and_check_log(app)

def test_centre_frequency_column():
    """With centre frequencies chosen (Settings, Rig Control, "Show
    frequencies as: Center"), the Frequency column shows each station's
    centre, dial + 1.5kHz, with no sideband, titled "Ctr MHz"; filters take
    centre frequencies and sorting is unchanged. With Dial it's as before.
    Hovering over a station's frequency brings up a tip over it: with
    Center, its dial frequency and sideband; with Dial, just the sideband.
    On Linux, where it's a tooltip, that's even while the FreeDV Reporter
    window isn't the active one."""
    def frequency_title(app):
        return [column for column in app.columns(LIST) if column["id"] == FREQUENCY][0]["title"].strip()

    def set_filter(app, column, operator, value):
        app.column_context_menu(LIST, column, choose=operator)
        app.wait_for_window("@Quick Filter")
        app.set_value("quickFilter.value", value)
        app.click("@Quick Filter/OK")
        app.wait_for_window_closed("@Quick Filter")
        app.activate("reporter")

    def list_tooltip():
        return frequency_tip_text(app)

    with ReporterServer() as server:
        k1abc = server.station("K1ABC", "FN42")
        k1abc.set_frequency(14236000, sideband="USB")
        server.station("W6XYZ", "DM13").set_frequency(7174000)

        with freedvtest.start(settings=reporter_settings(server.hostname,
                                                         **{"/Reporting/FrequencyAsCentre": True})) as app:
            open_reporter(app)
            wait_for_callsigns(app, ["W6XYZ", "K1ABC"])
            check_equal(frequency_title(app), "Ctr MHz", "Frequency column title")
            wait_for_cell(app, "K1ABC", FREQUENCY, "14.2375")
            wait_for_cell(app, "W6XYZ", FREQUENCY, "7.1755")

            # Hovering over a Frequency cell gives the station's dial
            # frequency, and its sideband where it's reported, in a tip over
            # the cell.
            app.activate("reporter")
            app.hover_row(LIST, (CALLSIGN, "K1ABC"), FREQUENCY)
            app.wait_until(lambda: list_tooltip() in ("14.2360MHz USB dial", "14.2360MHz dial"), 5,
                           "K1ABC's dial frequency in the frequency tip")
            app.hover_row(LIST, (CALLSIGN, "W6XYZ"), FREQUENCY)
            app.wait_until(lambda: list_tooltip() == "7.1740MHz dial", 5,
                           "W6XYZ's dial frequency in the frequency tip")
            app.hover_row(LIST, (CALLSIGN, "W6XYZ"), CALLSIGN)
            app.wait_until(lambda: list_tooltip() is None, 5, "no frequency tip off the Frequency column")
            check_equal([row[CALLSIGN] for row in app.rows(LIST) if row["selected"]], [],
                        "Selected stations after hovering frequencies")

            # Filters are given as centre frequencies: 14.2370 is above
            # K1ABC's dial but below its centre.
            set_filter(app, FREQUENCY, ">= (Greater or equal to)", "14.2370")
            wait_for_callsigns(app, ["K1ABC"])
            app.column_context_menu(LIST, FREQUENCY, choose=REMOVE_COLUMN)
            wait_for_callsigns(app, ["W6XYZ", "K1ABC"])

            # Sorted as by the dial frequency. (From another order first, so
            # that each click changes what's listed; and not so quickly after
            # one another that two clicks make a double-click.)
            app.click_column(LIST, CALLSIGN)
            wait_for_callsigns(app, ["K1ABC", "W6XYZ"])
            time.sleep(1)
            app.click_column(LIST, FREQUENCY)
            check_equal(sort_order(app), (FREQUENCY, True), "Sort order after clicking Ctr MHz")
            wait_for_callsigns(app, ["W6XYZ", "K1ABC"])

            # Frequency changes come out as centres too.
            k1abc.set_frequency(18118000, sideband="USB")
            wait_for_cell(app, "K1ABC", FREQUENCY, "18.1195")
            quit_and_check_log(app)

        # With Dial, the column is as it always was. The tip over a frequency
        # is just the sideband, where the server passes it on.
        try:
            require_sidebands(server.viewer(), "K1ABC")
            dial_tip = "USB"
        except freedvtest.audio.Unavailable:
            dial_tip = None
        with freedvtest.start(settings=reporter_settings(server.hostname,
                                                         **{"/Reporting/FrequencyAsCentre": False})) as app:
            open_reporter(app)
            app.wait_until(lambda: sorted(callsigns(app)) == ["K1ABC", "W6XYZ"], 15,
                           "K1ABC and W6XYZ to be listed")
            check_equal(frequency_title(app), "MHz", "Frequency column title")
            wait_for_cell(app, "K1ABC", FREQUENCY, lambda text: text.startswith("18.1180"))

            # The sideband tip.
            app.activate("reporter")
            app.hover_row(LIST, (CALLSIGN, "K1ABC"), FREQUENCY)
            app.wait_until(lambda: list_tooltip() == dial_tip, 5,
                           "K1ABC's sideband in the frequency tip")
            app.hover_row(LIST, (CALLSIGN, "K1ABC"), CALLSIGN)
            app.wait_until(lambda: list_tooltip() is None, 5, "no frequency tip off the Frequency column")

            # While the main window is the active one, there's the tooltip
            # on Linux; elsewhere no tip window (as with the message's: it
            # would take the click that brings FreeDV Reporter to the front).
            app.activate("main")
            app.hover_row(LIST, (CALLSIGN, "K1ABC"), FREQUENCY)
            if sys.platform.startswith("linux"):
                app.wait_until(lambda: list_tooltip() == dial_tip, 5,
                               "K1ABC's sideband as the list's tooltip with the main window active")
            else:
                time.sleep(1)
                check_equal(list_tooltip(), None, "Frequency tip with the main window active")
            quit_and_check_log(app)

def frequency_tip_text(app):
    """What the tip over a Frequency cell says, or None if there's none up:
    on Linux the list's tooltip, elsewhere a tip window over the cell (see
    showFrequencyTip_() in freedv_reporter.h)."""
    if sys.platform.startswith("linux"):
        return app.get(LIST).get("tooltip")
    # (Closed ones can stay around, hidden, for a while.)
    for widget in app.widgets("reporter", named_only=False):
        if widget.get("name") == "reporter.frequencyTip" and widget.get("shown"):
            return widget.get("label")
    return None

def require_sidebands(viewer, callsign):
    """Skips the scenario if the server doesn't pass on the sideband of a
    station that's just reported one (servers from before it was)."""
    try:
        viewer.wait_for_event("freq_change", callsign, where=lambda data: "sideband" in data, timeout=5)
    except ReporterError:
        raise freedvtest.audio.Unavailable("this FreeDV Reporter server doesn't pass on sidebands")


def start_radio():
    """Starts a radio for FreeDV to control (see freedvtest.rigctld), or skips
    the scenario if there's no rigctld to be one."""
    try:
        radio = Rigctld()
        radio.__enter__()
        return radio
    except RigctldError as e:
        raise freedvtest.audio.Unavailable(str(e))


def radio_settings(server, radio):
    settings = reporter_settings(server.hostname)
    settings.update(audio_settings())
    settings.update({"/Reporting/ManualFrequencyReporting": False, "/Hamlib/UseForPTT": True,
                     "/Hamlib/RigNameStr": Rigctld.RIG_NAME, "/Hamlib/SerialPort": radio.address})
    return settings


def test_sideband():
    """The sideband each station's radio is on (USB or LSB), where it says:
    shown in the tip over its frequency (not in the cell, which is just
    the frequency), and FreeDV's own reported from its radio's mode,
    following the radio."""
    def frequency_tip(app, callsign, expected, description):
        """Hovers over a station's frequency until the tip over it is as
        expected."""
        def check():
            # Hovering again: a tip that's gone (the pointer having moved
            # off and back, say) comes back.
            app.hover_row(LIST, (CALLSIGN, callsign), FREQUENCY)
            return frequency_tip_text(app) == expected
        app.wait_until(check, 30, description)

    with ReporterServer() as server:
        probe = server.station("K1ABC", "FN42")
        probe.set_frequency(14236000, "USB")
        viewer = server.viewer()
        require_sidebands(viewer, "K1ABC")

        server.station("VK5DGR", "QF02").set_frequency(7177000, "LSB")
        server.station("W6XYZ", "CM87").set_frequency(28330000)

        radio = start_radio()
        try:
            radio.set_frequency(14236000)
            with audio_devices(), freedvtest.start(settings=radio_settings(server, radio)) as app:
                open_reporter(app)

                # Just the frequency in the cell; the sideband, where the
                # station says, in the tooltip over it.
                wait_for_cell(app, "K1ABC", FREQUENCY, "14.2360")
                wait_for_cell(app, "VK5DGR", FREQUENCY, "7.1770")
                wait_for_cell(app, "W6XYZ", FREQUENCY, "28.3300")
                app.activate("reporter")
                frequency_tip(app, "K1ABC", "USB", "K1ABC's tooltip with USB")
                frequency_tip(app, "VK5DGR", "LSB", "VK5DGR's tooltip with LSB")
                frequency_tip(app, "W6XYZ", None, "W6XYZ's tooltip with no sideband")

                # A new sideband on the same frequency, then not saying (with
                # the pointer staying over it).
                frequency_tip(app, "K1ABC", "USB", "K1ABC's tooltip with USB")
                probe.set_frequency(14236000, "LSB")
                frequency_tip(app, "K1ABC", "LSB", "K1ABC's tooltip after it changed to LSB")
                probe.set_frequency(14236000, "")
                frequency_tip(app, "K1ABC", None, "K1ABC's tooltip after it stopped saying")
                probe.set_frequency(14236000, "USB")
                frequency_tip(app, "K1ABC", "USB", "K1ABC's tooltip after it changed to USB")
                wait_for_cell(app, "K1ABC", FREQUENCY, "14.2360")

                # Still sorted by the frequency itself.
                app.click_column(LIST, FREQUENCY)
                order = [row[CALLSIGN] for row in app.rows(LIST)]
                check_equal([c for c in order if c in ("VK5DGR", "K1ABC", "W6XYZ")] in
                            (["VK5DGR", "K1ABC", "W6XYZ"], ["W6XYZ", "K1ABC", "VK5DGR"]), True,
                            "Sorted by frequency (%s)" % ", ".join(order))

                # FreeDV's own: digital modes put the radio on USB.
                start_modem(app)
                app.wait_until(lambda: app.get("main.textModeStatus")["label"] != "unk",
                               description="FreeDV to connect to the radio")
                viewer.wait_for_event("freq_change", CALLSIGN_OF_FREEDV,
                                      where=lambda data: data.get("sideband") == "USB", timeout=20)
                wait_for_cell(app, CALLSIGN_OF_FREEDV, FREQUENCY, "14.2360", timeout=30)
                app.activate("reporter")
                frequency_tip(app, CALLSIGN_OF_FREEDV, "USB", "FreeDV's own tooltip with USB")

                # Following the radio: on LSB, then a mode that has neither.
                radio.command("M LSB 2400")
                viewer.wait_for_event("freq_change", CALLSIGN_OF_FREEDV,
                                      where=lambda data: data.get("sideband") == "LSB", timeout=20)
                frequency_tip(app, CALLSIGN_OF_FREEDV, "LSB", "FreeDV's own tooltip with LSB")
                # (Each sent with the frequency it's on.)
                frequencies = [data["freq"] for data in viewer.events("freq_change", CALLSIGN_OF_FREEDV)
                               if data.get("sideband") in ("USB", "LSB")]
                check_equal(set(frequencies), {14236000}, "Frequencies FreeDV reported with a sideband")

                radio.command("M AM 6000")
                viewer.wait_for_event("freq_change", CALLSIGN_OF_FREEDV,
                                      where=lambda data: data.get("sideband") == "", timeout=20)
                frequency_tip(app, CALLSIGN_OF_FREEDV, None, "FreeDV's own tooltip with no sideband")
                wait_for_cell(app, CALLSIGN_OF_FREEDV, FREQUENCY, "14.2360")

                stop_modem(app)
                quit_and_check_log(app, with_hamlib=True)
        finally:
            radio.__exit__(None, None, None)


def test_sideband_follow():
    """Going to a station that's said which sideband it's on, by
    double-clicking it or accepting its QSY request, puts the radio on that
    sideband as well as its frequency (in the radio's data mode, as for
    digital anywhere); asking a station to QSY tells it which sideband to
    come to."""
    with ReporterServer() as server:
        vk5dgr = server.station("VK5DGR", "QF02")
        vk5dgr.set_frequency(7177000, "LSB")
        viewer = server.viewer()
        require_sidebands(viewer, "VK5DGR")
        # USB, on a band where LSB is usual.
        k1abc = server.station("K1ABC", "FN42")
        k1abc.set_frequency(7200000, "USB")
        # Hasn't said.
        w6xyz = server.station("W6XYZ", "CM87")
        w6xyz.set_frequency(7210000)

        radio = start_radio()
        try:
            radio.set_frequency(14236000)
            radio_mode_before = radio.mode()
            with audio_devices(), freedvtest.start(settings=radio_settings(server, radio)) as app:
                open_reporter(app)
                start_modem(app)
                app.wait_until(lambda: app.get("main.textModeStatus")["label"] != "unk",
                               description="FreeDV to connect to the radio")
                # (Listed by frequency.)
                wait_for_callsigns(app, ["VK5DGR", "K1ABC", "W6XYZ", CALLSIGN_OF_FREEDV])

                def wait_for_radio(frequency, mode, what):
                    try:
                        app.wait_until(lambda: (radio.frequency(), radio.mode()) == (frequency, mode), timeout=15)
                    except freedvtest.FreeDVError:
                        check_equal((radio.frequency(), radio.mode()), (frequency, mode), what)

                def wait_for_reported(frequency, sideband):
                    viewer.wait_for_event("freq_change", CALLSIGN_OF_FREEDV, timeout=20,
                                          where=lambda data: (data["freq"], data.get("sideband")) == (frequency, sideband))

                # Double-clicking: the station's sideband, in data mode.
                app.activate_row(LIST, (CALLSIGN, "VK5DGR"))
                wait_for_radio(7177000, "PKTLSB", "Radio after double-clicking VK5DGR (LSB)")
                wait_for_reported(7177000, "LSB")
                app.wait_until(lambda: app.get("main.textModeStatus")["label"] == "LSB-D", timeout=15,
                               description="the mode shown to be LSB-D")
                # ...and it stays there: FreeDV doesn't put it back.
                time.sleep(3)
                check_equal((radio.frequency(), radio.mode()), (7177000, "PKTLSB"), "Radio a while later")

                # Asking K1ABC over: on our sideband.
                app.select_row(LIST, (CALLSIGN, "K1ABC"))
                app.click("reporter.btnSendQSY")
                request = k1abc.wait_for_event("qsy_request")
                check_equal((request["frequency"], request.get("sideband")), (7177000, "LSB"),
                            "QSY request received by K1ABC")
                app.message_boxes(clear=True)

                app.activate_row(LIST, (CALLSIGN, "K1ABC"))
                wait_for_radio(7200000, "PKTUSB", "Radio after double-clicking K1ABC (USB on 40 m)")
                wait_for_reported(7200000, "USB")

                # A station that hasn't said: the sideband usual for digital.
                app.activate_row(LIST, (CALLSIGN, "W6XYZ"))
                wait_for_radio(7210000, "PKTUSB", "Radio after double-clicking W6XYZ (sideband not said)")

                # Being asked over, on LSB on 20 m.
                app.answer_next_message_box("yes")
                vk5dgr.request_qsy(CALLSIGN_OF_FREEDV, 14250000, sideband="LSB")
                app.wait_until(lambda: app.message_boxes(), description="the QSY request to be displayed")
                check_equal([box["message"].replace(",", "") for box in app.message_boxes(clear=True)],
                            ["VK5DGR has requested that you QSY to 14.2500 MHz LSB. "
                             "Would you like to change to that frequency now?"], "Messages displayed")
                wait_for_radio(14250000, "PKTLSB", "Radio after accepting VK5DGR's QSY request")
                wait_for_reported(14250000, "LSB")

                def accept_qsy(station, frequency, sideband):
                    app.answer_next_message_box("yes")
                    station.request_qsy(CALLSIGN_OF_FREEDV, frequency, sideband=sideband)
                    app.wait_until(lambda: app.message_boxes(), description="the QSY request to be displayed")
                    app.message_boxes(clear=True)

                # Asked to stay on the same frequency, on the other sideband,
                # and back again.
                accept_qsy(k1abc, 14250000, "USB")
                wait_for_radio(14250000, "PKTUSB", "Radio after accepting K1ABC's QSY request (same frequency)")
                accept_qsy(vk5dgr, 14250000, "LSB")
                wait_for_radio(14250000, "PKTLSB", "Radio after accepting VK5DGR's QSY request (same frequency)")

                # Stop and Start: still there (Start puts the radio back on
                # FreeDV's frequency, and on the sideband it followed).
                stop_modem(app)
                wait_for_radio(14236000, radio_mode_before, "Radio after Stop (back where it was before Start)")
                start_modem(app)
                wait_for_radio(14250000, "PKTLSB", "Radio after Start again")
                # (Where it settles: on the way there, the radio can pass
                # through the mode it had before Stop.)
                time.sleep(3)
                check_equal((radio.frequency(), radio.mode()), (14250000, "PKTLSB"), "Radio a while after Start")

                # Typing a frequency in: back to the usual sideband. Coming
                # back to VK5DGR's frequency later is on the usual one too:
                # its sideband's forgotten once FreeDV's left.
                app.set_value("main.cboReportFrequency", "7.1500")
                wait_for_radio(7150000, "PKTUSB", "Radio after typing in a frequency")
                app.set_value("main.cboReportFrequency", "14.2500")
                wait_for_radio(14250000, "PKTUSB", "Radio after coming back to VK5DGR's frequency")

                # So is leaving by turning the radio's dial. (Asked there
                # while the same frequency's typed in shorter, with the box
                # still being typed in: FreeDV's still at 14.2500, so the
                # request changes only the sideband.)
                app.focus("main.cboReportFrequency")
                app.set_value("main.cboReportFrequency", "14.25")
                accept_qsy(vk5dgr, 14250000, "LSB")
                wait_for_radio(14250000, "PKTLSB", "Radio after accepting VK5DGR's QSY request again")
                app.focus("main.cboReportFrequency", lost=True)
                radio.set_frequency(14240000)
                app.wait_until(lambda: app.get("main.cboReportFrequency")["value"] == "14.2400", timeout=15,
                               description="FreeDV to follow the radio's dial")
                app.set_value("main.cboReportFrequency", "14.2500")
                wait_for_radio(14250000, "PKTUSB", "Radio after the dial left VK5DGR's frequency and came back")

                stop_modem(app)
                quit_and_check_log(app, with_hamlib=True)
        finally:
            radio.__exit__(None, None, None)


def test_sideband_manual():
    """With frequencies reported by hand (Manual Frequency Reporting), the
    sideband isn't reported: the frequency typed in may well not be where
    the radio is, so its sideband says nothing about it."""
    with ReporterServer() as server:
        probe = server.station("K1ABC", "FN42")
        probe.set_frequency(14236000, "USB")
        viewer = server.viewer()
        require_sidebands(viewer, "K1ABC")

        radio = start_radio()
        try:
            radio.set_frequency(14236000)
            settings = radio_settings(server, radio)
            settings["/Reporting/ManualFrequencyReporting"] = True
            with audio_devices(), freedvtest.start(settings=settings) as app:
                open_reporter(app)
                start_modem(app)
                # (The radio's on USB-D once FreeDV's set it up.)
                app.wait_until(lambda: app.get("main.textModeStatus")["label"] == "USB-D", timeout=20,
                               description="FreeDV to put the radio on USB-D")
                radio.command("M LSB 2400")
                app.wait_until(lambda: app.get("main.textModeStatus")["label"] == "LSB", timeout=20,
                               description="FreeDV to see the radio on LSB")
                viewer.wait_for_event("freq_change", CALLSIGN_OF_FREEDV,
                                      where=lambda data: data["freq"] == FREQUENCY_OF_FREEDV)
                # (A rig poll or two after the radio's mode is known.)
                time.sleep(3)
                sidebands = {data.get("sideband") for data in viewer.events("freq_change", CALLSIGN_OF_FREEDV)}
                check_equal(sidebands, {""}, "Sidebands FreeDV reported")
                wait_for_cell(app, CALLSIGN_OF_FREEDV, FREQUENCY, "14.2360")

                stop_modem(app)
                quit_and_check_log(app, with_hamlib=True)
        finally:
            radio.__exit__(None, None, None)


def test_centre_frequency_analog():
    """With centre frequencies chosen, the Frequency column shows dial
    frequencies while FreeDV is in analog, as everything else then does (the
    radio's SSB dial is what's tuned): the column changes over on switching
    to analog, and back on switching to digital."""
    def frequency_title(app):
        return [column for column in app.columns(LIST) if column["id"] == FREQUENCY][0]["title"].strip()

    with ReporterServer() as server:
        server.station("K1ABC", "FN42").set_frequency(14236000, sideband="USB")
        settings = reporter_settings(server.hostname, **{"/Reporting/FrequencyAsCentre": True})
        settings.update(audio_settings())
        with audio_devices(), freedvtest.start(settings=settings) as app:
            open_reporter(app)
            wait_for_callsigns(app, ["K1ABC"])
            start_modem(app)
            check_equal(frequency_title(app), "Ctr MHz", "Frequency column title in digital")
            wait_for_cell(app, "K1ABC", FREQUENCY, "14.2375")

            app.click("main.btnAnalog")
            app.wait_until(lambda: app.state()["analog"], timeout=10, description="analog mode")
            app.wait_until(lambda: frequency_title(app) == "MHz", timeout=5,
                           description="the Frequency column to be titled MHz in analog")
            wait_for_cell(app, "K1ABC", FREQUENCY, lambda text: text.startswith("14.2360"))

            app.click("main.btnAnalog")
            app.wait_until(lambda: not app.state()["analog"], timeout=10, description="digital mode")
            app.wait_until(lambda: frequency_title(app) == "Ctr MHz", timeout=5,
                           description="the Frequency column to be titled Ctr MHz back in digital")
            wait_for_cell(app, "K1ABC", FREQUENCY, "14.2375")

            stop_modem(app)
            quit_and_check_log(app)


def test_sideband_analog():
    """Switching to analog, and back, on a band where that means changing
    sideband, with a radio FreeDV can retune: FreeDV isn't listed while it's in
    analog, and coming back tells the server the frequency the radio's actually
    on once the 3 kHz shift is undone, rather than leaving it on where FreeDV
    was before going in."""
    with ReporterServer() as server:
        viewer = server.viewer()

        radio = start_radio()
        try:
            radio.set_frequency(7177000)
            settings = radio_settings(server, radio)
            settings["/Reporting/Frequency"] = 7177000
            with audio_devices(), freedvtest.start(settings=settings) as app:
                open_reporter(app)
                start_modem(app)
                app.wait_until(lambda: "USB" in radio.mode(), timeout=20,
                               description="FreeDV to put the radio on its digital mode")
                digital = radio.mode()
                viewer.wait_for_event("freq_change", CALLSIGN_OF_FREEDV,
                                      where=lambda data: data["freq"] == 7177000, timeout=20)

                # 40m: analog is on the lower sideband, so the radio goes 3 kHz
                # up to stay on the stretch of the band it was hearing. FreeDV
                # isn't listed while in analog, so what it does there (including
                # a QSY) isn't reported.
                app.click("main.btnAnalog")
                app.wait_until(lambda: radio.mode() == "LSB" and radio.frequency() == 7180000, timeout=20,
                               description="the radio to go to LSB on 7.1800")
                app.wait_until(lambda: CALLSIGN_OF_FREEDV not in viewer.callsigns(), timeout=20,
                               description="FreeDV to be hidden from the server")

                # QSY while there.
                app.set_value("main.cboReportFrequency", "7.1600")
                app.wait_until(lambda: radio.frequency() == 7160000, timeout=20,
                               description="the radio to follow to 7.1600")

                # Back to digital: the shift's undone, and coming back on view
                # tells the server where the radio actually is rather than
                # leaving it on where FreeDV was before going to analog.
                app.click("main.btnAnalog")
                app.wait_until(lambda: radio.mode() == digital and radio.frequency() == 7157000, timeout=20,
                               description="the radio back on %s at 7.1570" % digital)
                app.wait_until(lambda: CALLSIGN_OF_FREEDV in viewer.callsigns(), timeout=20,
                               description="FreeDV to be listed again")
                viewer.wait_for_event("freq_change", CALLSIGN_OF_FREEDV,
                                      where=lambda data: data["freq"] == 7157000, timeout=20)
                wait_for_cell(app, CALLSIGN_OF_FREEDV, FREQUENCY,
                              lambda text: text.replace(",", "").split(" ")[0] == "7.1570")

                stop_modem(app)
                quit_and_check_log(app, with_hamlib=True)
        finally:
            radio.__exit__(None, None, None)


def test_sideband_follow_analog():
    """Going to a station on the sideband it's on, then switching to analog on
    a band where analog is on the other one (a USB station on 40 m): the radio
    goes to the sideband usual for analog there, 3 kHz up to stay on the
    stretch of band it was hearing, and back to the station's sideband and
    frequency when digital comes back."""
    with ReporterServer() as server:
        # USB on 40 m, where analog is on LSB.
        k1abc = server.station("K1ABC", "FN42")
        k1abc.set_frequency(7177000, "USB")
        viewer = server.viewer()
        require_sidebands(viewer, "K1ABC")

        radio = start_radio()
        try:
            radio.set_frequency(14236000)
            settings = radio_settings(server, radio)
            settings["/Reporting/Frequency"] = 7177000
            with audio_devices(), freedvtest.start(settings=settings) as app:
                open_reporter(app)
                start_modem(app)
                app.wait_until(lambda: app.get("main.textModeStatus")["label"] != "unk",
                               description="FreeDV to connect to the radio")
                wait_for_callsigns(app, ["K1ABC", CALLSIGN_OF_FREEDV])

                def wait_for_radio(frequency, mode, what):
                    try:
                        app.wait_until(lambda: (radio.frequency(), radio.mode()) == (frequency, mode), timeout=15)
                    except freedvtest.FreeDVError:
                        check_equal((radio.frequency(), radio.mode()), (frequency, mode), what)

                # Their sideband, in the radio's data mode, and the tip over
                # their frequency says so.
                app.activate_row(LIST, (CALLSIGN, "K1ABC"))
                wait_for_radio(7177000, "PKTUSB", "Radio after double-clicking K1ABC (USB on 40 m)")
                app.wait_until(lambda: app.get("main.textModeStatus")["label"] == "USB-D", timeout=15,
                               description="the mode shown to be USB-D")

                # Analog: LSB, as everywhere on 40 m, 3 kHz up from where the
                # digital signal was. FreeDV isn't listed while in analog.
                app.click("main.btnAnalog")
                wait_for_radio(7180000, "LSB", "Radio after switching to analog on a USB station on 40 m")
                app.wait_until(lambda: CALLSIGN_OF_FREEDV not in viewer.callsigns(), timeout=20,
                               description="FreeDV to be hidden from the server")

                # Back to digital: the shift's undone and their sideband
                # comes back, which is what the server's told too.
                app.click("main.btnAnalog")
                wait_for_radio(7177000, "PKTUSB", "Radio after switching back to digital")
                app.wait_until(lambda: CALLSIGN_OF_FREEDV in viewer.callsigns(), timeout=20,
                               description="FreeDV to be listed again")
                viewer.wait_for_event("freq_change", CALLSIGN_OF_FREEDV, timeout=20,
                                      where=lambda data: (data["freq"], data.get("sideband")) == (7177000, "USB"))

                stop_modem(app)
                quit_and_check_log(app, with_hamlib=True)
        finally:
            radio.__exit__(None, None, None)


SCENARIOS = {
    "live_view": test_live_view,
    "stations": test_stations,
    "containing_mode": test_containing_mode,
    "sorting": test_sorting,
    "sorted_updates": test_sorted_updates,
    "updates_while_sorted": test_updates_while_sorted,
    "damaged_layout": test_damaged_layout,
    "display_options": test_display_options,
    "band_filter": test_band_filter,
    "column_filters": test_column_filters,
    "idle_filter": test_idle_filter,
    "columns": test_columns,
    "status_message": test_status_message,
    "qsy": test_qsy,
    "row_actions": test_row_actions,
    "selected_row_then_removed": test_selected_row_then_removed,
    "turn_off": test_turn_off,
    "off_at_start": test_off_at_start,
    "settings_while_running": test_settings_while_running,
    "force_receive_only": test_force_receive_only,
    "qsy_with_radio": test_qsy_with_radio,
    "new_callsign": test_new_callsign,
    "refused_callsign": test_refused_callsign,
    "sort_every_column": test_sort_every_column,
    "centre_frequency_column": test_centre_frequency_column,
    "tied_and_missing_times": test_tied_and_missing_times,
    "numeric_filters": test_numeric_filters,
    "compass_filters": test_compass_filters,
    "dark_appearance": test_dark_appearance,
    "status_message_flags": test_status_message_flags,
    "text_filters": test_text_filters,
    "filter_sets": test_filter_sets,
    "filter_editor": test_filter_editor,
    "filter_save_as": test_filter_save_as,
    "filter_conflicts": test_filter_conflicts,
    "filter_stacking": test_filter_stacking,
    "filter_several_values": test_filter_several_values,
    "filter_files": test_filter_files,
    "filter_files_several": test_filter_files_several,
    "filter_upgrade": test_filter_upgrade,
    "saved_filters": test_saved_filters,
    "selection": test_selection,
    "window": test_window,
    "window_position": test_window_position,
    "connection_burst": test_connection_burst,
    "frequency_in_khz": test_frequency_in_khz,
    "sideband": test_sideband,
    "sideband_follow": test_sideband_follow,
    "sideband_manual": test_sideband_manual,
    "sideband_analog": test_sideband_analog,
    "sideband_follow_analog": test_sideband_follow_analog,
    "centre_frequency_analog": test_centre_frequency_analog,
}


def main():
    names = sys.argv[1:] or list(SCENARIOS)
    for name in names:
        if name not in SCENARIOS:
            sys.exit("Unknown scenario '%s'. Scenarios: %s" % (name, ", ".join(SCENARIOS)))
    for name in names:
        print("Running %s..." % name, flush=True)
        try:
            SCENARIOS[name]()
        except freedvtest.audio.Unavailable as e:
            # What it needs of the audio devices can't be had here (see freedvtest.audio).
            print("SKIPPED: %s" % e, flush=True)
            sys.exit(77)
    print("PASS")


if __name__ == "__main__":
    main()
