#!/bin/bash -e
#
# split-gtk.sh <AppDir>
#
# Run by make-appimage.sh once linuxdeploy (and its GTK plugin) has bundled
# FreeDV's libraries, before the AppImage is made. Lets FreeDV use the
# system's GTK where there's a usable one, and the bundled one only where
# there isn't (see AppRun.sh): bundled GTK has problems of its own on some
# desktops (#1702).
#
# It has to be all of GTK's stack or none of it: the system's GTK with the
# bundled GLib, say, fails as soon as one of the system's libraries needs
# something newer than the bundled GLib has. So everything bundled except
# FreeDV's own libraries is moved out of the way, into usr/lib/fallback,
# which FreeDV only looks in when it's told to (LD_LIBRARY_PATH): when the
# bundled GTK is used. The GTK plugin's hook, which points GTK at its bundled
# modules and theme, is likewise only run then.
#
# Also writes what host-gtk-check needs to tell whether the system's
# libraries will do (the libraries and symbols FreeDV needs from them, and
# the GTK and GLib versions FreeDV was built with), and builds it.

APPDIR="$(realpath "$1")"
SCRIPTDIR="$(dirname "$(realpath "$0")")"
LIBDIR="$APPDIR/usr/lib"
FALLBACK="$LIBDIR/fallback"
SHAREDIR="$APPDIR/usr/share/freedv-appimage"
GTK_HOOK=linuxdeploy-plugin-gtk.sh

# FreeDV's own libraries, which no system has: always used from the AppImage.
is_freedv_lib() {
    case "$1" in
        librade.so*|libhamlib.so*|libebur128.so*) return 0;;
        *) return 1;;
    esac
}

# GTK's modules, which only the bundled GTK loads (by name: AppRun.sh puts
# usr/lib on its search path for them), and which nothing links to: left
# where the GTK plugin's caches expect them.
is_gtk_module() {
    case "$1" in
        libpixbufloader-*|libprintbackend-*) return 0;;
        *) return 1;;
    esac
}

[ -f "$LIBDIR/libgtk-3.so.0" ] || { echo "split-gtk.sh: GTK isn't bundled in $APPDIR"; exit 1; }
[ -f "$APPDIR/apprun-hooks/$GTK_HOOK" ] || { echo "split-gtk.sh: there's no GTK hook in $APPDIR"; exit 1; }

mkdir -p "$FALLBACK" "$SHAREDIR"

# The libraries.
for path in "$LIBDIR"/lib*.so*; do
    name="$(basename "$path")"
    [ -d "$path" ] && continue
    if is_freedv_lib "$name" || is_gtk_module "$name"; then
        continue
    fi
    mv "$path" "$FALLBACK/"
done

# The hook: run by AppRun.sh, when the bundled GTK is used, rather than by
# linuxdeploy's AppRun every time.
mv "$APPDIR/apprun-hooks/$GTK_HOOK" "$SHAREDIR/gtk-hook.sh"
sed -i "/$GTK_HOOK/d" "$APPDIR/AppRun"
rmdir --ignore-fail-on-non-empty "$APPDIR/apprun-hooks"
if grep -q "$GTK_HOOK" "$APPDIR/AppRun"; then
    echo "split-gtk.sh: AppRun still runs the GTK hook"
    exit 1
fi

# What FreeDV needs from the system's libraries, when it uses them: what it
# (and its own libraries) link to, of what's been moved to the fallback, and
# the symbols it uses from those.
ELFS=("$APPDIR/usr/bin/freedv")
for path in "$LIBDIR"/lib*.so*; do
    if is_freedv_lib "$(basename "$path")" && [ ! -L "$path" ]; then
        ELFS+=("$path")
    fi
done

: > "$SHAREDIR/host-libs.txt"
for elf in "${ELFS[@]}"; do
    readelf -d "$elf" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p'
done | sort -u | while read -r needed; do
    if [ -e "$FALLBACK/$needed" ]; then
        echo "$needed" >> "$SHAREDIR/host-libs.txt"
    fi
done

for elf in "${ELFS[@]}"; do
    nm -D --undefined-only "$elf" | awk '$1 == "U" { print $2 }'
done | sed 's/@.*//' | sort -u > "$SHAREDIR/undefined.tmp"
while read -r needed; do
    nm -D --defined-only "$FALLBACK/$needed" | awk 'NF == 3 { print $3 }'
done < "$SHAREDIR/host-libs.txt" | sed 's/@.*//' | sort -u > "$SHAREDIR/defined.tmp"
comm -12 "$SHAREDIR/undefined.tmp" "$SHAREDIR/defined.tmp" > "$SHAREDIR/host-symbols.txt"
rm "$SHAREDIR/undefined.tmp" "$SHAREDIR/defined.tmp"

grep -qx "libgtk-3.so.0" "$SHAREDIR/host-libs.txt" || { echo "split-gtk.sh: FreeDV doesn't link to GTK 3"; exit 1; }
# GTK first, so that where a system has none, that's what the check says.
{ echo libgtk-3.so.0; grep -vx libgtk-3.so.0 "$SHAREDIR/host-libs.txt"; } > "$SHAREDIR/host-libs.tmp"
mv "$SHAREDIR/host-libs.tmp" "$SHAREDIR/host-libs.txt"
grep -q "^gtk_" "$SHAREDIR/host-symbols.txt" || { echo "split-gtk.sh: no GTK symbols found that FreeDV uses"; exit 1; }

# The versions it was built with (the system's mustn't be older).
{
    echo "gtk $(pkg-config --modversion gtk+-3.0)"
    echo "glib $(pkg-config --modversion glib-2.0)"
} > "$SHAREDIR/min-versions.txt"

${CC:-cc} -O2 -Wall -o "$APPDIR/usr/bin/host-gtk-check" "$SCRIPTDIR/host-gtk-check.c" -ldl

echo "split-gtk.sh: moved $(ls "$FALLBACK" | wc -l) libraries to the fallback;" \
     "FreeDV needs $(wc -l < "$SHAREDIR/host-libs.txt") of them" \
     "($(wc -l < "$SHAREDIR/host-symbols.txt") symbols) from a system for its GTK to be used:"
cat "$SHAREDIR/host-libs.txt"
cat "$SHAREDIR/min-versions.txt"
