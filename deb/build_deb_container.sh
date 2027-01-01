#!/usr/bin/env bash
# Builds a FreeDV .deb in an Ubuntu 22.04 container (see Containerfile), so
# that the one package installs on Ubuntu 22.04+, Debian 12+ and distributions
# based on them (Linux Mint 21+, Raspberry Pi OS 12+, Pop!_OS, LMDE 6+...).
#
# Usage: deb/build_deb_container.sh
#
# Requires podman or docker, and network access. The package is for the
# architecture this runs on. Output: dist/freedv_<version>-<revision>_<arch>.deb
#
# DEB_REVISION, DEBFULLNAME, DEBEMAIL and JOBS are passed on to build_deb.sh.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
IMAGE="freedv-deb-builder:jammy"

if command -v podman >/dev/null 2>&1; then
    ENGINE=podman
    # So that files written to the mounted tree end up owned by you.
    USER_ARGS=(--userns=keep-id)
elif command -v docker >/dev/null 2>&1; then
    ENGINE=docker
    USER_ARGS=(--user "$(id -u):$(id -g)")
else
    echo "error: need podman or docker installed" >&2
    exit 1
fi

echo "==> Building container image (${ENGINE})"
"${ENGINE}" build -t "${IMAGE}" -f "${SCRIPT_DIR}/Containerfile" "${SCRIPT_DIR}"

echo "==> Building .deb inside the container"
# Its own build directory, so its CMake cache doesn't clash with a host build.
"${ENGINE}" run --rm "${USER_ARGS[@]}" \
    -v "${PROJECT_ROOT}:/src" -w /src \
    -e BUILD_DIR=/src/build_deb_container \
    -e JOBS="${JOBS:-}" \
    -e DEB_REVISION="${DEB_REVISION:-1}" \
    -e DEBFULLNAME="${DEBFULLNAME:-$(git -C "${PROJECT_ROOT}" config user.name || true)}" \
    -e DEBEMAIL="${DEBEMAIL:-$(git -C "${PROJECT_ROOT}" config user.email || true)}" \
    "${IMAGE}" \
    ./deb/build_deb.sh
