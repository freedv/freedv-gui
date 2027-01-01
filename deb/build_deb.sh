#!/usr/bin/env bash
# Builds FreeDV and packages it as a Debian package (.deb).
#
# Usage: deb/build_deb.sh
#
# The package runs on the distribution release it's built on and newer ones.
# For one that installs on as many as possible, use build_deb_container.sh,
# which runs this in a container of the oldest release supported.
#
# To not depend on which versions of them a distribution has:
#   * wxWidgets and libsndfile are linked statically.
#   * Hamlib (unless a system one is installed here) and librade are included,
#     in /usr/lib/freedv, where only FreeDV looks for them. FreeDV uses
#     Hamlib's structs, which change between releases with the same soname.
# The rest (GTK, PulseAudio, OpenSSL...) are dependencies, which apt installs.
#
# Environment overrides:
#   BUILD_DIR      CMake build directory (default: build_deb)
#   JOBS           Parallel compile jobs (default: number of CPUs)
#   DEB_REVISION   Debian revision appended to the version (default: 1)
#   DEBFULLNAME    Maintainer name  (default: git config user.name)
#   DEBEMAIL       Maintainer email (default: git config user.email)
#
# Output: dist/freedv_<version>-<revision>_<arch>.deb

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
BUILD_DIR="$(realpath -m "${BUILD_DIR:-${PROJECT_ROOT}/build_deb}")"
DIST_DIR="${PROJECT_ROOT}/dist"
# As Debian and Ubuntu name theirs, so that this one replaces it.
PKG_NAME="freedv"
PRIVATE_LIB="lib/freedv"

log() { printf '==> %s\n' "$1"; }
die() { printf 'error: %s\n' "$1" >&2; exit 1; }

for tool in cmake git patch autoconf automake libtoolize msgfmt pkg-config \
            dpkg-deb dpkg-shlibdeps readelf strip; do
    command -v "${tool}" >/dev/null 2>&1 \
        || die "${tool} not found (see deb/Containerfile for the packages needed)"
done

log "Configuring"
# WX_BUILT_FOR_GTK3: the check for this in src/CMakeLists.txt only finds the
# headers of a system wxWidgets, so with FreeDV's own (which does use GTK 3) it
# would leave out FreeDV's GTK workarounds, such as restoring window positions.
cmake -S "${PROJECT_ROOT}" -B "${BUILD_DIR}" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DCMAKE_INSTALL_LIBDIR="${PRIVATE_LIB}" \
    -DBOOTSTRAP_WXWIDGETS=ON \
    -DwxBUILD_TOOLKIT=gtk3 \
    -DWX_BUILT_FOR_GTK3=1 \
    -DUSE_STATIC_SNDFILE=ON \
    -DUSE_NATIVE_AUDIO=ON \
    -DCMAKE_VERBOSE_MAKEFILE=OFF

log "Building"
cmake --build "${BUILD_DIR}" -j"${JOBS:-$(nproc)}"

# E.g. "3.0.0", or "3.0.1-devel-abcd" for a development build, which becomes
# "3.0.1~devel.abcd" so that it sorts before the release.
VERSION="$(cat "${BUILD_DIR}/freedv-version.txt")"
[ -n "${VERSION}" ] || die "couldn't read the version from the build"
if [[ "${VERSION}" == *-* ]]; then
    TAG="${VERSION#*-}"
    VERSION="${VERSION%%-*}~${TAG//-/.}"
fi
DEB_VERSION="${VERSION}-${DEB_REVISION:-1}"
ARCH="$(dpkg --print-architecture)"

MAINT_NAME="${DEBFULLNAME:-$(git -C "${PROJECT_ROOT}" config user.name 2>/dev/null || true)}"
MAINT_EMAIL="${DEBEMAIL:-$(git -C "${PROJECT_ROOT}" config user.email 2>/dev/null || true)}"
MAINTAINER="${MAINT_NAME:-FreeDV packager} <${MAINT_EMAIL:-unknown@localhost}>"

STAGE="${BUILD_DIR}/debroot"
PKG_ROOT="${STAGE}/${PKG_NAME}"
LIB_DIR="${PKG_ROOT}/usr/${PRIVATE_LIB}"
DOC_DIR="${PKG_ROOT}/usr/share/doc/${PKG_NAME}"

log "Staging package tree"
rm -rf "${STAGE}"
DESTDIR="${PKG_ROOT}" cmake --install "${BUILD_DIR}" >/dev/null

# FreeDV's own Hamlib, which its install rules don't cover (librade's do).
if compgen -G "${BUILD_DIR}/external/dist/lib/libhamlib.so.*" >/dev/null; then
    cp -a "${BUILD_DIR}"/external/dist/lib/libhamlib.so.* "${LIB_DIR}/"
fi
# Not needed at run time: the links for compiling against the libraries.
find "${LIB_DIR}" -name '*.so' -type l -delete
# (librade's install rule also copies its build tree's directories, empty.)
find "${LIB_DIR}" -type d -empty -delete

mapfile -t BUNDLED < <(find "${LIB_DIR}" -name '*.so*' -type f)
strip "${PKG_ROOT}/usr/bin/freedv"
strip --strip-unneeded "${BUNDLED[@]}"

# Documentation Debian policy expects in every package.
install -d "${DOC_DIR}"
cat > "${DOC_DIR}/copyright" <<COPYRIGHT
Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/
Upstream-Name: FreeDV
Source: https://github.com/freedv/freedv-gui
Comment:
 This package also includes these, under their own licenses:
 librade and Opus (BSD), RNNoise (BSD), Hamlib (LGPL-2.1+), wxWidgets
 (wxWindows Library Licence), libsndfile (LGPL-2.1+), mpg123 (LGPL-2.1) and
 LAME (LGPL-2+). FreeDV's build downloads the source of each; the addresses
 and versions are in the cmake directory of its source and of
 https://github.com/freedv/freedv-backend.

Files: *
Copyright: The FreeDV project and contributors
License: LGPL-2.1
 On Debian systems, the full text of the GNU Lesser General Public License
 version 2.1 can be found in /usr/share/common-licenses/LGPL-2.1.
COPYRIGHT
gzip -9n > "${DOC_DIR}/changelog.Debian.gz" <<CHANGELOG
${PKG_NAME} (${DEB_VERSION}) unstable; urgency=medium

  * FreeDV ${VERSION}. See the release notes in the user manual, in
    /usr/share/doc/freedv-gui.

 -- ${MAINTAINER}  $(date -R)
CHANGELOG

# Don't let the umask here leak into the package.
find "${PKG_ROOT}" -type d -exec chmod 0755 {} +
find "${PKG_ROOT}" -type f -exec chmod 0644 {} +
chmod 0755 "${PKG_ROOT}/usr/bin/freedv"

log "Working out runtime dependencies"
# dpkg-shlibdeps wants a debian/control in the current directory. The included
# libraries are listed in shlibs.local as needing no package.
# It also finds the root of the package by its DEBIAN directory.
install -d -m 0755 "${PKG_ROOT}/DEBIAN"
SHLIB_WORK="${STAGE}/shlibdeps"
mkdir -p "${SHLIB_WORK}/debian"
printf 'Source: %s\n\nPackage: %s\nArchitecture: any\n' "${PKG_NAME}" "${PKG_NAME}" \
    > "${SHLIB_WORK}/debian/control"
for lib in "${BUNDLED[@]}"; do
    soname="$(readelf -d "${lib}" | sed -n 's/.*(SONAME).*\[\(.*\)\]/\1/p')"
    [ -n "${soname}" ] || die "${lib} has no soname"
    echo "${soname%.so.*} ${soname##*.so.}" >> "${SHLIB_WORK}/debian/shlibs.local"
done
DEPENDS="$(cd "${SHLIB_WORK}" \
    && dpkg-shlibdeps -O -l"${LIB_DIR}" "${PKG_ROOT}/usr/bin/freedv" "${BUNDLED[@]}" \
    | sed -n 's/^shlibs:Depends=//p')"
[ -n "${DEPENDS}" ] || die "dpkg-shlibdeps found no dependencies"
# For checking FreeDV Reporter's certificate: without it, it can't connect.
DEPENDS="${DEPENDS}, ca-certificates"

INSTALLED_SIZE="$(du -sk "${PKG_ROOT}/usr" | cut -f1)"

(cd "${PKG_ROOT}" && find usr -type f -print0 | sort -z | xargs -0 md5sum) \
    > "${PKG_ROOT}/DEBIAN/md5sums"
cat > "${PKG_ROOT}/DEBIAN/control" <<CONTROL
Package: ${PKG_NAME}
Version: ${DEB_VERSION}
Section: hamradio
Priority: optional
Architecture: ${ARCH}
Maintainer: ${MAINTAINER}
Installed-Size: ${INSTALLED_SIZE}
Depends: ${DEPENDS}
Recommends: pipewire-pulse | pulseaudio, rtkit
Homepage: https://freedv.org
Description: digital voice for HF radio
 FreeDV is a digital voice mode for amateur radio. Connected to an HF
 transceiver through a sound card, it encodes your voice into a signal that
 fits in an ordinary SSB channel, and decodes the signals of other FreeDV
 stations. It includes RADE, a machine learning based mode that works at low
 signal-to-noise ratios, and rig control through Hamlib.
CONTROL
chmod 0644 "${PKG_ROOT}/DEBIAN/control" "${PKG_ROOT}/DEBIAN/md5sums"

mkdir -p "${DIST_DIR}"
OUTPUT="${DIST_DIR}/${PKG_NAME}_${DEB_VERSION}_${ARCH}.deb"

log "Building ${OUTPUT##*/}"
dpkg-deb --root-owner-group -Zxz --build "${PKG_ROOT}" "${OUTPUT}" >/dev/null

log "Done: ${OUTPUT}"
log "Depends: ${DEPENDS}"
log "Install with: sudo apt install ./${OUTPUT#"${PROJECT_ROOT}"/}"
