#!/bin/bash -e
echo "In AppImage AppRun"
# (Set by the AppImage's runtime; not when it's run extracted.)
export APPDIR="${APPDIR:-$(dirname "$(readlink -f "$0")")}"
cd "$APPDIR"
export SSL_CERT_FILE="$APPDIR/etc/ssl/certs/ca-certificates.crt"
export SSL_CERT_DIR="$APPDIR/etc/ssl/certs"

# The system's GTK (with the rest of its stack) where there's a usable one,
# else the bundled one (see split-gtk.sh). FREEDV_APPIMAGE_GTK=system or
# bundled chooses one regardless.
FREEDV_APPIMAGE_GTK="${FREEDV_APPIMAGE_GTK:-auto}"
GTK_INFO=""
case "$FREEDV_APPIMAGE_GTK" in
    auto)
        if GTK_INFO="$("$APPDIR/usr/bin/host-gtk-check" "$APPDIR/usr/share/freedv-appimage" 2>&1)"; then
            FREEDV_APPIMAGE_GTK=system
        else
            FREEDV_APPIMAGE_GTK=bundled
        fi
        ;;
    system|bundled)
        GTK_INFO="chosen with FREEDV_APPIMAGE_GTK"
        ;;
    *)
        echo "FREEDV_APPIMAGE_GTK should be auto, system or bundled, not \"$FREEDV_APPIMAGE_GTK\"" >&2
        exit 1
        ;;
esac

if [ "$FREEDV_APPIMAGE_GTK" = system ]; then
    echo "Using the system's GTK ($GTK_INFO)"
else
    echo "Using the bundled GTK ($GTK_INFO)"
    # (usr/lib too: GTK's modules there are loaded by name, e.g. the image
    # loaders listed in gdk-pixbuf's loaders.cache.)
    export LD_LIBRARY_PATH="$APPDIR/usr/lib/fallback:$APPDIR/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
    . "$APPDIR/usr/share/freedv-appimage/gtk-hook.sh"
fi

echo "#### after import"
exec "$APPDIR/usr/bin/freedv" "$@"
