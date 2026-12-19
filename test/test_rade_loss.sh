#!/bin/bash

# Determine sox driver to use for recording/playback
OPERATING_SYSTEM=`uname`
if [ "$OPERATING_SYSTEM" == "Darwin" ]; then
    SOX_DRIVER=coreaudio
    FREEDV_BINARY=${FREEDV_BINARY:-src/FreeDV.app/Contents/MacOS/FreeDV}
else
    SOX_DRIVER=alsa
    FREEDV_BINARY=${FREEDV_BINARY:-src/freedv}
fi
PYTHON_BINARY=${PYTHON_BINARY:-python3}

SCRIPTPATH="$( cd -- "$(dirname "$0")" >/dev/null 2>&1 ; pwd -P )"
source "$SCRIPTPATH/virtual_audio_common.sh"

FREEDV_RADIO_TO_COMPUTER_DEVICE="${FREEDV_RADIO_TO_COMPUTER_DEVICE:-FreeDV_Radio_To_Computer}"
FREEDV_COMPUTER_TO_SPEAKER_DEVICE="${FREEDV_COMPUTER_TO_SPEAKER_DEVICE:-FreeDV_Computer_To_Speaker}"
FREEDV_MICROPHONE_TO_COMPUTER_DEVICE="${FREEDV_MICROPHONE_TO_COMPUTER_DEVICE:-FreeDV_Microphone_To_Computer}"
FREEDV_COMPUTER_TO_RADIO_DEVICE="${FREEDV_COMPUTER_TO_RADIO_DEVICE:-FreeDV_Computer_To_Radio}"

# Automated script to help find audio dropouts.
# NOTE: this must be run from "build_*". Also assumes PulseAudio/pipewire or macOS Core Audio,
# does not work in Windows.
create_virtual_audio_cables

# Determine correct record device to retrieve TX data
FREEDV_CONF_FILE=freedv-ctest-loss.conf 

PLAY_DEVICE="$FREEDV_RADIO_TO_COMPUTER_DEVICE"
if [ "$OPERATING_SYSTEM" == "Linux" ]; then
    REC_DEVICE="$FREEDV_COMPUTER_TO_RADIO_DEVICE.monitor"
else
    REC_DEVICE="$FREEDV_COMPUTER_TO_RADIO_DEVICE"
fi

# Generate config file
if [ "$FREEDV_RADIO_TO_COMPUTER_DEVICE" == "FreeDV_Radio_To_Computer" ] && [ "$OPERATING_SYSTEM" == "Linux" ]; then
    sed "s/@FREEDV_RADIO_TO_COMPUTER_DEVICE@/$FREEDV_RADIO_TO_COMPUTER_DEVICE.monitor/g" $SCRIPTPATH/$FREEDV_CONF_FILE.tmpl > $(pwd)/$FREEDV_CONF_FILE
else
    sed "s/@FREEDV_RADIO_TO_COMPUTER_DEVICE@/$FREEDV_RADIO_TO_COMPUTER_DEVICE/g" $SCRIPTPATH/$FREEDV_CONF_FILE.tmpl > $(pwd)/$FREEDV_CONF_FILE
fi

sed "s/@FREEDV_COMPUTER_TO_RADIO_DEVICE@/$FREEDV_COMPUTER_TO_RADIO_DEVICE/g" $(pwd)/$FREEDV_CONF_FILE > $(pwd)/$FREEDV_CONF_FILE.tmp
mv $(pwd)/$FREEDV_CONF_FILE.tmp $(pwd)/$FREEDV_CONF_FILE
sed "s/@FREEDV_COMPUTER_TO_SPEAKER_DEVICE@/$FREEDV_COMPUTER_TO_SPEAKER_DEVICE/g" $(pwd)/$FREEDV_CONF_FILE > $(pwd)/$FREEDV_CONF_FILE.tmp
mv $(pwd)/$FREEDV_CONF_FILE.tmp $(pwd)/$FREEDV_CONF_FILE

if [ "$FREEDV_MICROPHONE_TO_COMPUTER_DEVICE" == "FreeDV_Microphone_To_Computer" ] && [ "$OPERATING_SYSTEM" == "Linux" ]; then
    sed "s/@FREEDV_MICROPHONE_TO_COMPUTER_DEVICE@/$FREEDV_MICROPHONE_TO_COMPUTER_DEVICE.monitor/g" $(pwd)/$FREEDV_CONF_FILE > $(pwd)/$FREEDV_CONF_FILE.tmp
else
    sed "s/@FREEDV_MICROPHONE_TO_COMPUTER_DEVICE@/$FREEDV_MICROPHONE_TO_COMPUTER_DEVICE/g" $(pwd)/$FREEDV_CONF_FILE > $(pwd)/$FREEDV_CONF_FILE.tmp
fi
mv $(pwd)/$FREEDV_CONF_FILE.tmp $(pwd)/$FREEDV_CONF_FILE

# Nothing from an earlier run in this folder may stand in for this one's: with
# an old rxfeatures.f32 left behind, an RX run that wrote nothing would still be
# measured (against the old file) and could print PASS.
rm -f tx_in.wav test.wav test_stripped.wav txfeatures.f32 rxfeatures.f32

# Resample test file to 48 kHz. Needed for CI environment to reduce CPU usage.
if [ ! -d "$(pwd)/rade_src" ]; then
    git clone -b main https://github.com/drowe67/radae.git rade_src
fi
# The radae commit the baseline was computed with (RADAE_COMMIT, from
# rade-loss-baseline.yml in CI), so loss.py and all.wav are the same ones.
if [ -n "${RADAE_COMMIT:-}" ]; then
    if ! git -C rade_src checkout -q "$RADAE_COMMIT" 2>/dev/null; then
        git -C rade_src fetch -q origin "$RADAE_COMMIT" && git -C rade_src checkout -q "$RADAE_COMMIT" || {
            echo "Could not check out radae $RADAE_COMMIT"; exit 1; }
    fi
fi
sox $(pwd)/rade_src/wav/all.wav -r 48000 $(pwd)/tx_in.wav

# The RADE feature loss we allow for the round trip through real audio hardware.
#
# Instead of hard-coding a magic number, derive it from a software-only baseline as
# described in the RADE integration verification procedure:
#   https://github.com/drowe67/radae/blob/dr-tx-bpf/doc/verification/verification_procedure.md
# We push the same test file (all.wav) through rade_tx_wav + rade_rx_wav from the
# rade_c build under test, measure the feature loss with loss.py, and require the
# hardware round trip to come within 10% of that baseline either way (much better
# than RADE on its own is as suspect as much worse; TxRxThreadTest uses the same
# bar). This keeps the test tracking the model/build actually being exercised
# rather than a stale constant. RADE_BASELINE_LOSS supplies the baseline instead
# (CI passes the one .github/workflows/rade-loss-baseline.yml computes, as the
# test jobs there have no rade_c build). With neither, the test fails: there's
# no fixed fallback to drift out of step with the model.
#
# The baseline and bounds are printed ("RADE loss baseline:" / "RADE loss
# bounds:"), so that rade_verification_report.sh can report the ones this run
# actually used.
LOSS_TOLERANCE=0.10

# Locate rade_tx_wav / rade_rx_wav from the rade_c build. Overridable via
# RADE_C_TOOLS_DIR for unusual layouts.
if [ -z "$RADE_C_TOOLS_DIR" ]; then
    for candidate in \
        "$(pwd)/_deps/freedv_backend-build/rade_build/src" \
        "$(pwd)"/build*/_deps/freedv_backend-build/rade_build/src; do
        if [ -x "$candidate/rade_tx_wav" ] && [ -x "$candidate/rade_rx_wav" ]; then
            RADE_C_TOOLS_DIR="$candidate"
            break
        fi
    done
fi
if [ -z "$RADE_C_TOOLS_DIR" ] || [ ! -x "$RADE_C_TOOLS_DIR/rade_tx_wav" ]; then
    RADE_TX_WAV_FOUND=$(find "$(pwd)" -name rade_tx_wav -type f 2>/dev/null | head -1)
    if [ -n "$RADE_TX_WAV_FOUND" ]; then
        RADE_C_TOOLS_DIR="$(dirname "$RADE_TX_WAV_FOUND")"
    fi
fi

# Run all.wav through the rade_c software-only TX/RX path and print its loss (the baseline).
# Runs in a subshell so the library-path exports don't leak into the FreeDV runs below.
compute_baseline_loss () (
    all_wav="$(pwd)/rade_src/wav/all.wav"
    tx_wav="$RADE_C_TOOLS_DIR/rade_tx_wav"
    rx_wav="$RADE_C_TOOLS_DIR/rade_rx_wav"

    [ -f "$all_wav" ] || { echo "baseline: $all_wav not found" >&2; return 1; }
    if [ ! -x "$tx_wav" ] || [ ! -x "$rx_wav" ]; then
        echo "baseline: rade_tx_wav/rade_rx_wav not found (set RADE_C_TOOLS_DIR)" >&2
        return 1
    fi

    # rade_tx_wav requires 16 kHz mono 16-bit PCM; all.wav already is, but
    # normalise defensively in case the test corpus changes.
    sox "$all_wav" -r 16000 -c 1 -b 16 -e signed-integer "$(pwd)/baseline_in.wav" || return 1

    # librade sits next to the tools; make sure the loader can find it.
    export LD_LIBRARY_PATH="$RADE_C_TOOLS_DIR${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
    export DYLD_LIBRARY_PATH="$RADE_C_TOOLS_DIR${DYLD_LIBRARY_PATH:+:$DYLD_LIBRARY_PATH}"

    # --v2 to match the mode FreeDV runs: src/freedv_interface.cpp opens RADE with
    # RADE_MODE_V2 unconditionally on this branch, regardless of the -utmode label.
    "$tx_wav" --v2 -f "$(pwd)/baseline_txfeatures.f32" "$(pwd)/baseline_in.wav" "$(pwd)/baseline_tx.wav" >baseline_tx.log 2>&1 \
        || { cat baseline_tx.log >&2; return 1; }
    "$rx_wav" --v2 -f "$(pwd)/baseline_rxfeatures.f32" "$(pwd)/baseline_tx.wav" "$(pwd)/baseline_decoded.wav" >baseline_rx.log 2>&1 \
        || { cat baseline_rx.log >&2; return 1; }

    baseline_output=$($PYTHON_BINARY "$(pwd)/rade_src/loss.py" \
        "$(pwd)/baseline_txfeatures.f32" "$(pwd)/baseline_rxfeatures.f32" \
        --clip_start 100 --clip_end 300 2>&1)
    echo "software-only baseline: $baseline_output" >&2

    baseline_loss=$(printf '%s\n' "$baseline_output" | sed -n 's/.*loss: *\([0-9][0-9.]*\).*/\1/p' | head -1)
    awk -v b="$baseline_loss" 'BEGIN { exit !(b + 0 > 0) }' || return 1
    echo "$baseline_loss"
)

if [ -n "$RADE_BASELINE_LOSS" ]; then
    BASELINE_LOSS=$RADE_BASELINE_LOSS
    BASELINE_SOURCE="supplied via RADE_BASELINE_LOSS"
else
    BASELINE_LOSS=$(compute_baseline_loss)
    BASELINE_SOURCE="rade_tx_wav/rade_rx_wav in $RADE_C_TOOLS_DIR"
    if [ -z "$BASELINE_LOSS" ]; then
        echo "FAIL"
        echo "Could not compute the RADE loss baseline with rade_tx_wav/rade_rx_wav; set RADE_C_TOOLS_DIR or RADE_BASELINE_LOSS" >&2
        exit 1
    fi
fi
LOSS_BOUNDS=$(awk -v b="$BASELINE_LOSS" -v t="$LOSS_TOLERANCE" \
    'BEGIN { if (b + 0 <= 0) exit 1; printf "%.4f %.4f\n", b * (1 - t), b * (1 + t) }') \
    || { echo "FAIL"; echo "RADE loss baseline '$BASELINE_LOSS' is not a positive number" >&2; exit 1; }
LOSS_MIN=${LOSS_BOUNDS% *}
LOSS_MAX=${LOSS_BOUNDS#* }
echo "RADE loss baseline: $BASELINE_LOSS ($BASELINE_SOURCE)"
echo "RADE loss bounds: $LOSS_MIN to $LOSS_MAX (baseline +/- $LOSS_TOLERANCE)"

# Start recording
if [ "$OPERATING_SYSTEM" == "Linux" ]; then
    # Small buffer, so audio still in flight isn't lost when parecord is stopped
    # (see test_rade_reporting.sh).
    parecord --latency-msec=20 --channels=1 --file-format=wav --device "$REC_DEVICE" --rate 48000 --format s16le test.wav &
else
    sox --buffer 128000 -t $SOX_DRIVER "$REC_DEVICE" -c 1 -t wav -r 48000 -b 16 -e signed-integer test.wav >/dev/null 2>&1 &
fi
RECORD_PID=$!

# Start FreeDV in test mode to record TX.
# Tee via process substitution (not a plain pipe) so the FreeDV log shows up in
# CI output while $! stays FreeDV's PID -> FREEDV_EXIT_CODE below is FreeDV's, not tee's.
# (Its own file: CI tees this script's whole output to tmp.log.)
TX_ARGS="-txfile $(pwd)/tx_in.wav -txfeaturefile $(pwd)/txfeatures.f32 "
$FREEDV_BINARY -f $(pwd)/$FREEDV_CONF_FILE -ut tx -utmode RADEV2 $TX_ARGS > >(tee freedv_tx.log) 2>&1 &

FDV_PID=$!

#if [ "$OPERATING_SYSTEM" != "Linux" ]; then
#    xctrace record --template "Audio System Trace" --instrument "Time Profiler" --window 3m --output "instruments_trace_tx_${FDV_PID}.trace" --attach $FDV_PID
#fi

#sleep 30 
#screencapture ../screenshot.png
#wpctl status
#pw-top -b -n 5
wait $FDV_PID
FREEDV_EXIT_CODE=$?

# Stop recording, play back in RX mode
kill $RECORD_PID
# The recorder writes the WAV header as it exits: wait for that
# before the file's read (or rewritten in place below).
wait $RECORD_PID 2>/dev/null
#cp $(pwd)/gmon.out $(pwd)/gmon.out.tx

# Workaround/performance improvement: strip silence at beginning and end of recording
# As well as reducing the amount of audio that needs to be played back, it also helps
# ensure we don't accidentally run into a potential RADEV2 bug (https://github.com/freedv/rade_c/issues/8)
# Note: commands adapted from https://digitalcardboard.com/blog/2009/08/25/the-sox-of-silence/
sox test.wav test_stripped.wav silence 1 0.1 1% reverse
sox test_stripped.wav test.wav silence 1 0.1 1% reverse

if [ $FREEDV_EXIT_CODE -eq 0 ]; then
    rm -f rxfeatures.f32

    # Tee via process substitution: FreeDV log visible in CI, $! still FreeDV's PID.
    $FREEDV_BINARY -f $(pwd)/$FREEDV_CONF_FILE -ut rx -utmode RADEV2 -txtime 70 -rxfeaturefile $(pwd)/rxfeatures.f32 > >(tee freedv_rx.log) 2>&1 &
    FDV_PID=$!

    #if [ "$OPERATING_SYSTEM" != "Linux" ]; then
    #    xctrace record --template "Audio System Trace" --instrument "Time Profiler" --window 3m --output "instruments_trace_rx_${FDV_PID}.trace" --attach $FDV_PID
    #fi

    sleep 5

    if [ "$OPERATING_SYSTEM" == "Linux" ]; then
        paplay --file-format=wav --device "$PLAY_DEVICE" test.wav &
    else
        sox --buffer 128000 -t wav test.wav -t $SOX_DRIVER "$PLAY_DEVICE" >/dev/null 2>&1 &
    fi
    # (So that the cleanup stops it however the test ends: see
    # virtual_audio_common.sh.)
    PLAY_PID=$!

    wait $FDV_PID
    FREEDV_EXIT_CODE=$?
fi

if [ $FREEDV_EXIT_CODE -eq 0 ]; then
    # Run feature files through the loss tool, then hold the loss to both bounds
    # (loss.py's own --loss_test only has an upper one).
    $PYTHON_BINARY $(pwd)/rade_src/loss.py txfeatures.f32 rxfeatures.f32 --clip_start 100 --clip_end 300 > loss.log 2>&1
    cat loss.log
    LOSS=$(sed -n 's/.*loss: *\([0-9][0-9.]*\).*/\1/p' loss.log | tail -1)
    if [ -z "$LOSS" ]; then
        echo "No loss figure from loss.py"
        echo "FAIL"
        FREEDV_EXIT_CODE=1
    elif awk -v l="$LOSS" -v lo="$LOSS_MIN" -v hi="$LOSS_MAX" 'BEGIN { exit !(l + 0 >= lo + 0 && l + 0 <= hi + 0) }'; then
        echo "Loss $LOSS is within $LOSS_MIN to $LOSS_MAX"
        echo "PASS"
    else
        echo "Loss $LOSS is outside $LOSS_MIN to $LOSS_MAX"
        echo "FAIL"
        FREEDV_EXIT_CODE=1
    fi
fi

exit $FREEDV_EXIT_CODE
