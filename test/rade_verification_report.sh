#!/bin/bash
#
# Begins populating the RADE integration verification report for FreeDV:
#   https://github.com/drowe67/radae/blob/dr-tx-bpf/doc/verification/template.md
#
# Runs the Level 1 software loopback with test/test_rade_loss.sh (the same test
# CI runs - see .github/workflows/cmake-linux.yml and cmake-macos.yml), unless
# given the log of a run, then has test/rade_verification_report.py fill in the
# report from that log. The Python script does the same for
# test/RadeVerificationReport.ps1 on Windows; see it for what the report holds.
# The hardware sections (Level 2 - OTAC, Level 3 - OTC) are left as blank
# template fields for the tester to complete by hand.
#
# Run this from the FreeDV build directory (build_linux / build_osx), the same
# way CI runs test/test_rade_loss.sh:
#
#   cd build_osx
#   FREEDV_COMPUTER_TO_RADIO_DEVICE="VB-Cable" \
#   FREEDV_RADIO_TO_COMPUTER_DEVICE="VB-Cable" \
#   FREEDV_COMPUTER_TO_SPEAKER_DEVICE="BlackHole1 2ch" \
#   FREEDV_MICROPHONE_TO_COMPUTER_DEVICE="BlackHole2 2ch" \
#   ../test/rade_verification_report.sh -o rade_verification_report.md
#
# Options:
#   -o FILE   write the report to FILE (default: ./rade_verification_report.md)
#   -C DIR    run from DIR instead of the current directory
#   -h        show this help
#
# Environment (same contract as test/test_rade_loss.sh, plus a few extras):
#   FREEDV_BINARY                          FreeDV executable to test
#   FREEDV_RADIO_TO_COMPUTER_DEVICE        virtual audio devices for the
#   FREEDV_COMPUTER_TO_RADIO_DEVICE        Level 1 software loopback
#   FREEDV_MICROPHONE_TO_COMPUTER_DEVICE
#   FREEDV_COMPUTER_TO_SPEAKER_DEVICE
#   PYTHON_BINARY                          python with torch + matplotlib (default python3)
#   RADE_C_TOOLS_DIR                       dir containing rade_tx_wav / rade_rx_wav
#   RADE_BASELINE_LOSS                     use this baseline instead of computing one
#                                          (the baseline the Level 1 run printed is
#                                          reported, if there is one)
#   RADE_LEVEL1_LOG                        parse Level 1 from this existing test_rade_loss.sh
#                                          log instead of running the loopback again
#   RADE_REPO_ROOT                         FreeDV source tree (for the version / git hash);
#                                          defaults to the parent of this script's directory
#   RADE_C_COMMIT / RADE_RADAE_COMMIT      override the rade_c / radae commit hash fields
#   RADE_TESTER                            tester name / callsign for the report
#   RADE_SKIP_LEVEL1=1                     fill software info + baseline only

set -u

SCRIPTPATH="$( cd -- "$(dirname "$0")" >/dev/null 2>&1 ; pwd -P )"

OUTPUT="./rade_verification_report.md"
WORKDIR="$(pwd)"

while getopts ":o:C:h" opt; do
    case "$opt" in
        o) OUTPUT="$OPTARG" ;;
        C) WORKDIR="$OPTARG" ;;
        h) sed -n '2,46p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        \?) echo "unknown option: -$OPTARG" >&2; exit 2 ;;
        :) echo "option -$OPTARG requires an argument" >&2; exit 2 ;;
    esac
done

cd "$WORKDIR" || { echo "cannot cd to $WORKDIR" >&2; exit 1; }
WORKDIR="$(pwd)"

PYTHON_BINARY="${PYTHON_BINARY:-python3}"

ARGS=(-o "$OUTPUT" --style sh --python "$PYTHON_BINARY")
[ -n "${RADE_REPO_ROOT:-}" ]     && ARGS+=(--repo-root "$RADE_REPO_ROOT")
[ -n "${RADE_BASELINE_LOSS:-}" ] && ARGS+=(--baseline-loss "$RADE_BASELINE_LOSS")
[ -n "${RADE_C_TOOLS_DIR:-}" ]   && ARGS+=(--rade-c-tools-dir "$RADE_C_TOOLS_DIR")
[ -n "${RADE_TESTER:-}" ]        && ARGS+=(--tester "$RADE_TESTER")
[ -n "${RADE_C_COMMIT:-}" ]      && ARGS+=(--rade-c-commit "$RADE_C_COMMIT")
[ -n "${RADE_RADAE_COMMIT:-}" ]  && ARGS+=(--radae-commit "$RADE_RADAE_COMMIT")

if [ "${RADE_SKIP_LEVEL1:-0}" = "1" ]; then
    ARGS+=(--skip-level1)
elif [ -n "${RADE_LEVEL1_LOG:-}" ]; then
    ARGS+=(--level1-log "$RADE_LEVEL1_LOG")
else
    # test_rade_loss.sh takes RADE_BASELINE_LOSS, RADE_C_TOOLS_DIR and the
    # devices from the environment, and computes the baseline itself when it
    # isn't given one; the report then shows the baseline it printed.
    LEVEL1_LOG="$WORKDIR/rade_verification_level1.log"
    echo "Running Level 1 software loopback via test/test_rade_loss.sh ..."
    PYTHON_BINARY="$PYTHON_BINARY" bash "$SCRIPTPATH/test_rade_loss.sh" >"$LEVEL1_LOG" 2>&1
    echo "  test_rade_loss.sh exit: $?"
    ARGS+=(--level1-log "$LEVEL1_LOG" --level1-ran-here)
fi

exec "$PYTHON_BINARY" "$SCRIPTPATH/rade_verification_report.py" "${ARGS[@]}"
