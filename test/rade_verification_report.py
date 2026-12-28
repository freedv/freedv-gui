#!/usr/bin/env python3
"""Begins populating the RADE integration verification report for FreeDV:
  https://github.com/drowe67/radae/blob/dr-tx-bpf/doc/verification/template.md

Run it through test/rade_verification_report.sh (Linux, macOS) or
test/RadeVerificationReport.ps1 (Windows). Those run the platform's Level 1
loss test (test/test_rade_loss.sh or test/TestFreeDVRadeLoss.ps1) when they
aren't given a log of one, then hand that log to this script, which fills in
the report from test/rade_verification_report.md.in. Everything after running
the loss test happens here, so the platforms can't disagree on, for example,
what counts as a pass.

The following sections are filled in:
  * Application Under Test   (software / git / platform information)
  * Signal Path Declaration  (asserted from the loss-test configuration)
  * Baseline Loss (Step 1)   (the baseline the Level 1 run used, the one
                              given, or rade_tx_wav + rade_rx_wav on all.wav,
                              per the verification procedure)
  * Level 1 - Software Loopback (from the loss test's log)

The hardware sections (Level 2 - OTAC, Level 3 - OTC) are left as blank
template fields for the tester to complete by hand.

Only the Python standard library is needed to run this. Computing a baseline
also runs rade_c's loss.py, with --python (torch and matplotlib).
"""

import argparse
import datetime
import os
import platform
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
TEMPLATE = os.path.join(HERE, "rade_verification_report.md.in")
IS_WINDOWS = os.name == "nt"
EXE = ".exe" if IS_WINDOWS else ""

# The two wrappers, and the loss test each runs. Wording in the report that
# names a script or an option comes from here.
STYLES = {
    "sh": {
        "report": "rade_verification_report.sh",
        "loss_test": "test_rade_loss.sh",
        "baseline_option": "RADE_BASELINE_LOSS",
        "skip_option": "RADE_SKIP_LEVEL1",
    },
    "ps1": {
        "report": "RadeVerificationReport.ps1",
        "loss_test": "TestFreeDVRadeLoss.ps1",
        "baseline_option": "-BaselineLoss",
        "skip_option": "-SkipLevel1",
    },
}

BASELINE_CMD = """\
rade_tx_wav --v2 -f baseline_txfeatures.f32 all.wav baseline_tx.wav
rade_rx_wav --v2 -f baseline_rxfeatures.f32 baseline_tx.wav baseline_decoded.wav
python3 loss.py baseline_txfeatures.f32 baseline_rxfeatures.f32 --clip_start 100 --clip_end 300"""

LOSS_RE = re.compile(r"loss:\s*([0-9][0-9.]*)")
BASELINE_LINE_RE = re.compile(r"^RADE loss baseline:\s*([0-9][0-9.]*)\s*(?:\((.*)\))?\s*$", re.M)

PASS_CHECK = "- [x] Pass (loss within ±10% of baseline)"
OPEN_CHECK = "- [ ] Pass (loss within ±10% of baseline)"


def log(msg):
    print(msg, flush=True)


def warn(msg):
    print(msg, file=sys.stderr, flush=True)


# ---------------------------------------------------------------------------
# The Level 1 log.
# ---------------------------------------------------------------------------
def read_log(path):
    """Returns the text of a loss-test log. Windows PowerShell 5.1's
    Tee-Object writes UTF-16 with a BOM; everything else writes UTF-8."""
    with open(path, "rb") as f:
        data = f.read()
    if data.startswith(b"\xff\xfe") or data.startswith(b"\xfe\xff"):
        text = data.decode("utf-16", errors="replace")
    else:
        text = data.decode("utf-8-sig", errors="replace")
    return text.replace("\r\n", "\n").replace("\r", "\n")


def parse_level1_log(text):
    """What a loss-test log says: (baseline, where the baseline came from,
    loss, result). result is PASS, FAIL or ERROR.

    Both loss tests print "RADE loss baseline: <loss> (<where from>)" once
    they have a baseline, the loss.py output for the loopback after it, and
    then a line that is just PASS or FAIL. The result is the last such line;
    a log with neither ended before the test reached a verdict. The loss is
    the last one printed after the baseline line, so a baseline that the test
    computed itself with loss.py isn't taken for the loopback's loss.
    """
    baseline = None
    baseline_from = None
    loss_text = text
    m = BASELINE_LINE_RE.search(text)
    if m:
        baseline = m.group(1)
        baseline_from = m.group(2) or "unknown"
        loss_text = text[m.end():]

    losses = LOSS_RE.findall(loss_text)
    loss = losses[-1] if losses else None

    result = "ERROR"
    for line in text.split("\n"):
        word = line.strip()
        if word in ("PASS", "FAIL"):
            result = word
    return baseline, baseline_from, loss, result


# ---------------------------------------------------------------------------
# Software / platform information.
# ---------------------------------------------------------------------------
def run_text(cmd, cwd=None):
    """First line of a command's output, or None if it can't be run or fails."""
    try:
        out = subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                             universal_newlines=True, check=True).stdout
    except (OSError, subprocess.CalledProcessError):
        return None
    out = out.strip().splitlines()
    return out[0].strip() if out else None


def git_text(repo, *args):
    return run_text(["git", "-C", repo] + list(args)) or "unknown"


def app_version(repo_root):
    version = None
    try:
        with open(os.path.join(repo_root, "CMakeLists.txt"), encoding="utf-8", errors="replace") as f:
            m = re.search(r"^set\(PROJECT_VERSION ([0-9.]+)\)", f.read(), re.M)
            version = m.group(1) if m else None
    except OSError:
        pass
    git = git_text(repo_root, "describe", "--tags", "--always", "--dirty")
    return "%s-dev (git %s)" % (version, git) if version else "git %s" % git


def platform_text():
    machine = platform.machine()
    if sys.platform == "darwin":
        version = run_text(["sw_vers", "-productVersion"]) or platform.mac_ver()[0]
        build = run_text(["sw_vers", "-buildVersion"]) or "?"
        return "macOS %s (%s) %s" % (version, build, machine)
    if sys.platform.startswith("linux"):
        try:
            with open("/etc/os-release", encoding="utf-8") as f:
                m = re.search(r'^PRETTY_NAME="?([^"\n]*)"?', f.read(), re.M)
            name = m.group(1) if m else "Linux"
            return "%s, kernel %s, %s" % (name, platform.release(), machine)
        except OSError:
            pass
    # Windows: RadeVerificationReport.ps1 passes the edition and build with
    # --platform; this is only the fallback for running the script directly.
    return "%s %s %s" % (platform.system(), platform.release() if not IS_WINDOWS else platform.version(), machine)


# ---------------------------------------------------------------------------
# Baseline Loss (Step 1): all.wav through the rade_c software-only TX/RX path.
# ---------------------------------------------------------------------------
def has_wav_tools(d):
    return all(os.path.isfile(os.path.join(d, t + EXE)) for t in ("rade_tx_wav", "rade_rx_wav"))


def find_wav_tools(tools_dir, workdir, repo_root):
    """Where rade_tx_wav / rade_rx_wav are: the same places
    test/test_rade_loss.sh looks, then anywhere under the build or source."""
    import glob
    rel = os.path.join("_deps", "freedv_backend-build", "rade_build", "src")
    candidates = [tools_dir] if tools_dir else []
    candidates += [workdir, os.path.join(workdir, rel)]
    candidates += sorted(glob.glob(os.path.join(workdir, "build*", rel)))
    candidates += sorted(glob.glob(os.path.join(repo_root, "build*", rel)))
    for c in candidates:
        if c and has_wav_tools(c):
            return c
    for top in (workdir, repo_root):
        for d, dirs, files in os.walk(top):
            dirs[:] = [x for x in dirs if x != ".git"]
            if "rade_tx_wav" + EXE in files and has_wav_tools(d):
                return d
    return None


def compute_baseline(workdir, tools_dir, python):
    """The software-only baseline loss, as a string, or None (with the reason
    on stderr) if it can't be computed here."""
    all_wav = os.path.join(workdir, "rade_src", "wav", "all.wav")
    if not os.path.isfile(all_wav):
        warn("baseline: %s not found" % all_wav)
        return None
    if not tools_dir:
        warn("baseline: rade_tx_wav / rade_rx_wav not found (set the rade_c tools directory)")
        return None

    def path(name):
        return os.path.join(workdir, name)

    env = dict(os.environ)
    for var in ("PATH", "LD_LIBRARY_PATH", "DYLD_LIBRARY_PATH"):
        env[var] = tools_dir + (os.pathsep + env[var] if env.get(var) else "")

    # rade_tx_wav requires 16 kHz mono 16-bit PCM (all.wav already is).
    # --v2: FreeDV opens RADE with RADE_MODE_V2 unconditionally on this branch
    # (src/freedv_interface.cpp), so the baseline must use V2 to be comparable.
    steps = [
        ["sox", all_wav, "-r", "16000", "-c", "1", "-b", "16", "-e", "signed-integer", path("baseline_in.wav")],
        [os.path.join(tools_dir, "rade_tx_wav" + EXE), "--v2", "-f", path("baseline_txfeatures.f32"),
         path("baseline_in.wav"), path("baseline_tx.wav")],
        [os.path.join(tools_dir, "rade_rx_wav" + EXE), "--v2", "-f", path("baseline_rxfeatures.f32"),
         path("baseline_tx.wav"), path("baseline_decoded.wav")],
        [python, os.path.join(workdir, "rade_src", "loss.py"), path("baseline_txfeatures.f32"),
         path("baseline_rxfeatures.f32"), "--clip_start", "100", "--clip_end", "300"],
    ]
    out = ""
    for cmd in steps:
        try:
            p = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               universal_newlines=True)
        except OSError as e:
            warn("baseline: could not run %s: %s" % (cmd[0], e))
            return None
        out = p.stdout
        if p.returncode != 0:
            warn("baseline: %s exited with %d" % (os.path.basename(cmd[0]), p.returncode))
            warn("    " + out.strip().replace("\n", "\n    "))
            return None
    m = LOSS_RE.search(out)
    if not m:
        warn("baseline: no loss figure from loss.py")
        warn("    " + out.strip().replace("\n", "\n    "))
        return None
    return m.group(1)


def rade_c_commit(workdir, tools_dir):
    rel = os.path.join("_deps", "freedv_backend-build", "rade_src")
    candidates = [os.path.join(workdir, rel)]
    if tools_dir:
        candidates.insert(0, os.path.join(tools_dir, "..", "..", "rade_src"))
    for d in candidates:
        if os.path.isdir(os.path.join(d, ".git")):
            return git_text(d, "rev-parse", "HEAD")
    return "unknown"


# ---------------------------------------------------------------------------
# Level 1 reproduction notes, in the shell the loss test runs in.
# ---------------------------------------------------------------------------
def level1_repro(style, baseline, parsed):
    prefix = "# Result parsed from an existing run of the command below.\n" if parsed else ""
    if style == "ps1":
        thr = " -BaselineLoss %s" % baseline if baseline else ""
        return prefix + """\
# From the FreeDV install / build directory (see
# .github/workflows/windows-audio-test.yml for the virtual audio setup):
.\\TestFreeDVRadeLoss.ps1 `
    -RadioToComputerDevice "<device>" -ComputerToRadioDevice "<device>" `
    -MicrophoneToComputerDevice "<device>" -ComputerToSpeakerDevice "<device>"%s

# loss.py invocation performed inside TestFreeDVRadeLoss.ps1. The script holds
# the loss it prints to the bounds above itself; loss.py's own --loss_test has
# only an upper bound, so it isn't used.
python loss.py txfeatures.f32 rxfeatures.f32 `
    --clip_start 100 --clip_end 300""" % thr
    thr = "RADE_BASELINE_LOSS=%s " % baseline if baseline else ""
    return prefix + """\
# From the FreeDV build directory (see .github/workflows/cmake-linux.yml /
# .github/workflows/cmake-macos.yml for the per-platform virtual audio setup):
FREEDV_BINARY=<freedv binary> \\
FREEDV_RADIO_TO_COMPUTER_DEVICE=<device> \\
FREEDV_COMPUTER_TO_RADIO_DEVICE=<device> \\
FREEDV_MICROPHONE_TO_COMPUTER_DEVICE=<device> \\
FREEDV_COMPUTER_TO_SPEAKER_DEVICE=<device> \\
%stest/test_rade_loss.sh

# loss.py invocation performed inside test_rade_loss.sh. The script holds the
# loss it prints to the bounds above itself; loss.py's own --loss_test has
# only an upper bound, so it isn't used.
python3 rade_src/loss.py txfeatures.f32 rxfeatures.f32 \\
    --clip_start 100 --clip_end 300""" % thr


# ---------------------------------------------------------------------------
# The report.
# ---------------------------------------------------------------------------
def render(fields, template_path=TEMPLATE):
    with open(template_path, encoding="utf-8") as f:
        template = f.read()

    # One pass, so a value that happens to contain "{{...}}" is left alone.
    def sub(m):
        return fields[m.group(1)]
    return re.sub(r"\{\{([A-Z0-9_]+)\}\}", sub, template)


def tolerance_text(baseline):
    if not baseline:
        return "_not determined_", "baseline ± 10%"
    b = float(baseline)
    return baseline, "baseline ± %.4f  (%.4f – %.4f)" % (b * 0.10, b * 0.90, b * 1.10)


def parse_args(argv):
    p = argparse.ArgumentParser(description="Fill in the RADE integration verification report.")
    p.add_argument("-o", "--output", default="rade_verification_report.md",
                   help="where to write the report (relative to --workdir)")
    p.add_argument("-C", "--workdir", default=".", help="FreeDV build / install directory to work in")
    p.add_argument("--repo-root", default=os.path.dirname(HERE),
                   help="FreeDV source tree, for the version / git hash")
    p.add_argument("--style", choices=sorted(STYLES), default="ps1" if IS_WINDOWS else "sh",
                   help="which wrapper and loss test the report refers to")
    p.add_argument("--level1-log", help="log of a Level 1 loss-test run to report")
    p.add_argument("--level1-ran-here", action="store_true",
                   help="the wrapper ran the loss test just now (otherwise the log is from an earlier run)")
    p.add_argument("--skip-level1", action="store_true", help="fill software info + baseline only")
    p.add_argument("--baseline-loss", help="baseline loss to report, instead of computing one")
    p.add_argument("--rade-c-tools-dir", help="directory containing rade_tx_wav / rade_rx_wav")
    p.add_argument("--python", default=sys.executable, help="python with torch, to run loss.py")
    p.add_argument("--tester", default="", help="tester name / callsign")
    p.add_argument("--rade-c-commit", help="rade_c commit hash to report")
    p.add_argument("--radae-commit", help="radae commit hash to report")
    p.add_argument("--platform", help="platform description to report")
    return p.parse_args(argv)


def main(argv=None):
    args = parse_args(argv)
    style = STYLES[args.style]
    workdir = os.path.abspath(args.workdir)
    repo_root = os.path.abspath(args.repo_root)
    output = os.path.normpath(os.path.join(workdir, args.output))
    os.chdir(workdir)

    log("RADE verification report -> %s" % output)
    log("Working directory: %s" % workdir)

    # -------------------------------------------------------------------
    # The Level 1 run, if there is one. It already chose its baseline and
    # passed or failed on coming within 10% of it, so that's the baseline
    # reported, so the report's bounds are the ones the test ran with.
    # -------------------------------------------------------------------
    level1 = None
    if not args.skip_level1 and args.level1_log:
        if os.path.isfile(args.level1_log):
            if not args.level1_ran_here:
                log("Reading Level 1 result from existing log: %s" % args.level1_log)
            level1 = parse_level1_log(read_log(args.level1_log))
        else:
            warn("WARNING: Level 1 log %s does not exist" % args.level1_log)
            level1 = (None, None, None, "ERROR")

    baseline = args.baseline_loss or None
    baseline_note = ""
    if level1 and level1[0]:
        if baseline and float(baseline) != float(level1[0]):
            warn("WARNING: %s %s, but the Level 1 run used %s; reporting %s"
                 % (style["baseline_option"], baseline, level1[0], level1[0]))
        baseline = level1[0]
        baseline_note = "The baseline the Level 1 run below used (%s: %s)." % (style["loss_test"], level1[1])
        log("  Baseline loss: %s (from the Level 1 log: %s)" % (baseline, level1[1]))
    elif baseline:
        baseline_note = "Supplied via %s." % style["baseline_option"]
        log("  Baseline loss: %s (supplied)" % baseline)

    # rade_c tools and the radae repo (all.wav + loss.py) are only needed to
    # compute the baseline here. The repo is cloned the way the loss tests do.
    tools_dir = None
    if not baseline:
        tools_dir = find_wav_tools(args.rade_c_tools_dir, workdir, repo_root)
        if not os.path.isdir(os.path.join(workdir, "rade_src")):
            log("Cloning radae repo into %s ..." % os.path.join(workdir, "rade_src"))
            if subprocess.run(["git", "clone", "-b", "main", "https://github.com/drowe67/radae.git",
                               os.path.join(workdir, "rade_src")]).returncode != 0:
                warn("failed to clone radae repo")
                return 1
    elif args.rade_c_tools_dir:
        tools_dir = args.rade_c_tools_dir

    # -------------------------------------------------------------------
    # Software / platform information.
    # -------------------------------------------------------------------
    fields = {
        "APP_NAME": "FreeDV",
        "APP_VERSION": app_version(repo_root),
        "PLATFORM": args.platform or platform_text(),
        "TESTER": args.tester,
        "DATE": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d"),
        "RADAE_COMMIT": args.radae_commit or (
            git_text(os.path.join(workdir, "rade_src"), "rev-parse", "HEAD")
            if os.path.isdir(os.path.join(workdir, "rade_src", ".git")) else "unknown"),
        "RADE_C_COMMIT": args.rade_c_commit or rade_c_commit(workdir, tools_dir),
    }
    log("  Application  : %s %s" % (fields["APP_NAME"], fields["APP_VERSION"]))
    log("  Platform     : %s" % fields["PLATFORM"])
    log("  radae commit : %s" % fields["RADAE_COMMIT"])
    log("  rade_c commit: %s" % fields["RADE_C_COMMIT"])

    # -------------------------------------------------------------------
    # Baseline Loss (Step 1).
    # -------------------------------------------------------------------
    if not baseline:
        log("Computing baseline loss with rade_tx_wav / rade_rx_wav ...")
        baseline = compute_baseline(workdir, tools_dir, args.python)
        if baseline:
            log("  Baseline loss: %s" % baseline)
            log("  (rade_c tools: %s)" % tools_dir)
        else:
            baseline_note = ("Could not run rade_tx_wav / rade_rx_wav automatically (they are not built "
                             "for Windows). Pass %s (for example the value from the rade-loss-baseline CI "
                             "job), run the rade_c wav tools from a Linux or macOS build, or fill this in "
                             "by hand." % style["baseline_option"])
            log("  Baseline loss: (unavailable)")

    fields["BASELINE"], fields["TOLERANCE"] = tolerance_text(baseline)
    fields["BASELINE_CMD"] = BASELINE_CMD
    fields["BASELINE_NOTE"] = "\n_%s_\n" % baseline_note if baseline_note else ""

    # -------------------------------------------------------------------
    # Level 1 - Software Loopback.
    # -------------------------------------------------------------------
    if level1 is None:
        why = ("%s was set" % style["skip_option"]) if args.skip_level1 else "no Level 1 log was given"
        fields["LEVEL1_CHECK"] = OPEN_CHECK
        fields["LEVEL1_LOSS"] = "_not run_"
        fields["LEVEL1_SUMMARY"] = "PASS / FAIL / N/A"
        fields["LEVEL1_REPRO"] = "Not run by %s (%s)." % (style["report"], why)
    else:
        _, _, loss, result = level1
        log("  Level 1 result: %s (loss %s)" % (result, loss or "unknown"))
        log("  Log: %s" % os.path.abspath(args.level1_log))
        fields["LEVEL1_LOSS"] = "%s  (%s)" % (loss, result) if loss else "%s (see log)" % result
        fields["LEVEL1_CHECK"] = {"PASS": PASS_CHECK, "FAIL": OPEN_CHECK + "  <!-- FAIL -->"}.get(result, OPEN_CHECK)
        fields["LEVEL1_SUMMARY"] = "PASS" if result == "PASS" else "FAIL"
        fields["LEVEL1_REPRO"] = level1_repro(args.style, baseline, not args.level1_ran_here)

    with open(output, "w", encoding="utf-8", newline="\n") as f:
        f.write(render(fields))
    log("Wrote %s" % output)
    return 0


if __name__ == "__main__":
    sys.exit(main())
