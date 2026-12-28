#!/bin/bash -e

export APPNAME="FreeDV"
export APPEXEC=../build_linux/src/freedv

DESKTOP_FILE="$APPNAME.desktop"
APPDIR="$APPNAME.AppDir"
BUILDDIR="../"
MACH_ARCH=`uname -m`

export NO_STRIP=1

# Change to the directory where this script is located
cd "$(dirname "$(realpath "$0")")"

if [ -d "$APPDIR" ]; then
    echo "Deleting $APPDIR..."
    rm -rf "$APPDIR"
else
    echo "$APPDIR does not exist."
fi

echo "Bundle dependencies..."
if test -f linuxdeploy-${MACH_ARCH}.AppImage; then
  echo "linuxdeploy exists"
else
    wget -c "https://raw.githubusercontent.com/linuxdeploy/linuxdeploy-plugin-gtk/master/linuxdeploy-plugin-gtk.sh"
    wget https://github.com/linuxdeploy/linuxdeploy/releases/latest/download/linuxdeploy-${MACH_ARCH}.AppImage
    chmod +x linuxdeploy-${MACH_ARCH}.AppImage linuxdeploy-plugin-gtk.sh
fi
# The AppImage is made with appimagetool itself rather than linuxdeploy's
# --output appimage, as that would bundle again the libraries split-gtk.sh
# moves (see below).
if [ ! -f appimagetool-${MACH_ARCH}.AppImage ]; then
    wget https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-${MACH_ARCH}.AppImage
    chmod +x appimagetool-${MACH_ARCH}.AppImage
fi

# The GTK plugin's AppRun hook forces GDK_BACKEND=x11, overwriting whatever the user
# set. On Wayland desktops that runs the bundled (older) GTK under XWayland, where
# panels flicker and the Settings dialog redraws over itself. Leave the backend to
# GTK instead: Wayland when available, else X11 (and GDK_BACKEND is respected again).
sed -i '/^export GDK_BACKEND=x11/d' linuxdeploy-plugin-gtk.sh

# The icon, in each size that's installed outside an AppImage (see
# contrib/CMakeLists.txt). linuxdeploy names them for their files, which have
# to match Icon= in the desktop file.
ICON_ARGS=()
rm -rf icons
for size in 16 24 32 48 64 96 128 256 512; do
    if [ $size -le 48 ]; then ICON_SRC=../contrib/icon/Windows/$size.png; else ICON_SRC=../contrib/icon/Linux/$size.png; fi
    mkdir -p icons/$size
    cp $ICON_SRC icons/$size/freedv.png
    ICON_ARGS+=(--icon-file icons/$size/freedv.png)
done

./linuxdeploy-${MACH_ARCH}.AppImage \
  --executable "$APPEXEC" \
  --appdir "$APPDIR" \
  "${ICON_ARGS[@]}" \
  --custom-apprun "AppRun.sh" \
  --desktop-file $DESKTOP_FILE

# Fail rather than ship an AppImage without its icon in every size.
for size in 16 24 32 48 64 96 128 256 512; do
    cmp icons/$size/freedv.png "$APPDIR/usr/share/icons/hicolor/${size}x${size}/apps/freedv.png" || \
        { echo "The ${size}x${size} icon isn't in the AppImage"; exit 1; }
done

# Copy over translations, if any were built.
if [ -d "$BUILDDIR/build_linux/share/locale" ]; then
    mkdir -p "$APPDIR/usr/share/locale"
    cp -a "$BUILDDIR/build_linux/share/locale/." "$APPDIR/usr/share/locale/"
fi

# Manually copy over /etc/ssl to APPDIR. Needed for OpenSSL to behave properly on non-Ubuntu
# distros.
mkdir -p "$APPDIR/etc/ssl/certs"
cp -aL /etc/ssl/certs/* "$APPDIR/etc/ssl/certs"

# Bundle GTK
./linuxdeploy-${MACH_ARCH}.AppImage \
  --appdir "$APPDIR" \
  --plugin gtk

# Fail rather than ship an AppImage that still forces X11 (e.g. if the plugin changes).
if grep -q "GDK_BACKEND" "$APPDIR"/apprun-hooks/*.sh; then
    echo "AppRun hook still sets GDK_BACKEND"
    exit 1
fi

# Use the system's GTK where there's a usable one, the bundled one only
# where there isn't (see split-gtk.sh and AppRun.sh).
./split-gtk.sh "$APPDIR"

# This machine has GTK (it's just been built with it), so the check has to
# find it usable: if not, the check's gone wrong, and would never choose the
# system's GTK anywhere.
echo "Checking the build machine's GTK as the AppImage would:"
"$APPDIR/usr/bin/host-gtk-check" "$APPDIR/usr/share/freedv-appimage"

# The icon shown for the AppImage itself.
if [ ! -e "$APPDIR/.DirIcon" ]; then
    ln -s usr/share/icons/hicolor/256x256/apps/freedv.png "$APPDIR/.DirIcon"
fi
[ -e "$APPDIR/.DirIcon" ] || { echo "The AppImage has no .DirIcon"; exit 1; }

# (Readable by everyone who runs it, which appimagetool insists on.)
chmod -R a+rX "$APPDIR"

# Create the output. (LDAI_SIGN and LDAI_SIGN_KEY as for linuxdeploy's
# AppImage plugin, which made it before.)
SIGN_ARGS=()
if [ "${LDAI_SIGN:-0}" = 1 ]; then
    SIGN_ARGS=(--sign)
    if [ -n "${LDAI_SIGN_KEY:-}" ]; then
        SIGN_ARGS+=(--sign-key "$LDAI_SIGN_KEY")
    fi
fi
ARCH=${MACH_ARCH} ./appimagetool-${MACH_ARCH}.AppImage "${SIGN_ARGS[@]}" "$APPDIR" ${APPNAME}-${MACH_ARCH}.AppImage

# Include version number in AppImage filename
FREEDV_VERSION=`cat ../build_linux/freedv-version.txt`
mv ${APPNAME}-${MACH_ARCH}.AppImage ${APPNAME}-$FREEDV_VERSION-${MACH_ARCH}.AppImage

echo "Done"
