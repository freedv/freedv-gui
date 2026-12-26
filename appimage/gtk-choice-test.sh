#!/bin/bash
#
# gtk-choice-test.sh <AppImage> <system|bundled> [VAR=value...]
#
# Starts FreeDV from the AppImage (extracted, so FUSE isn't needed) on a
# virtual display, with the given environment, and checks that it chose
# the expected GTK (see AppRun.sh) and is still running 15 s later.

set -u
APPIMAGE="$(realpath "$1")"
WANT="$2"
shift 2

case "$WANT" in
    system) EXPECTED="Using the system's GTK";;
    bundled) EXPECTED="Using the bundled GTK";;
    *) echo "usage: $0 <AppImage> <system|bundled> [VAR=value...]"; exit 2;;
esac

WORK="$(mktemp -d)"
cd "$WORK"
"$APPIMAGE" --appimage-extract > /dev/null

env "$@" HOME="$WORK" XDG_CONFIG_HOME="$WORK/.config" NO_AT_BRIDGE=1 \
    xvfb-run -a -s "-screen 0 1280x900x24" bash -c '
        "$1/squashfs-root/AppRun" > "$1/log" 2>&1 &
        pid=$!
        sleep 15
        if kill -0 $pid 2> /dev/null; then
            echo running > "$1/status"
            kill $pid
        else
            echo stopped > "$1/status"
        fi
        wait $pid' _ "$WORK"

grep -v " INFO " "$WORK/log"
if ! grep -q "$EXPECTED" "$WORK/log"; then
    echo "FAIL: FreeDV didn't use the $WANT GTK"
    exit 1
fi
if [ "$(cat "$WORK/status")" != running ]; then
    echo "FAIL: FreeDV stopped (libraries it can't find:)"
    LD_LIBRARY_PATH="$WORK/squashfs-root/usr/lib/fallback:$WORK/squashfs-root/usr/lib" \
        ldd "$WORK/squashfs-root/usr/bin/freedv" | grep "not found"
    exit 1
fi
echo "PASS: FreeDV runs with the $WANT GTK"
rm -rf "$WORK"
