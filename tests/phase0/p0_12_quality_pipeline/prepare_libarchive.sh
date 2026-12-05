#!/usr/bin/env bash
set -euo pipefail

# Reproducible, SHA-256-verified libarchive 3.8.11 source preparation for TSan builds.
# Eliminates fragile reliance on pre-extracted /tmp/libarchive-3.8.11 directories.

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
LIBARCHIVE_VERSION="3.8.11"
LIBARCHIVE_VER_NUM="3008011"
LIBARCHIVE_SHA256="a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2"

WORK_ROOT="${1:-$SCRIPT_DIR/build/third_party}"
CACHE_DIR="${ARCX_LIBARCHIVE_CACHE_DIR:-$WORK_ROOT/cache}"
SRC_PARENT="$WORK_ROOT/src"
SRC_DIR="$SRC_PARENT/libarchive-${LIBARCHIVE_VERSION}"
TARBALL="$CACHE_DIR/libarchive-${LIBARCHIVE_VERSION}.tar.xz"
STAMP_FILE="$SRC_DIR/.arcx_verified_sha256"

mkdir -p "$CACHE_DIR" "$SRC_PARENT"

verify_tarball() {
    local f="$1"
    [ -f "$f" ] || return 1
    local got
    got="$(sha256sum "$f" | awk '{print $1}')"
    [ "$got" = "$LIBARCHIVE_SHA256" ]
}

if ! verify_tarball "$TARBALL"; then
    rm -f "$TARBALL"
    if [ -n "${ARCX_LIBARCHIVE_TARBALL:-}" ]; then
        if verify_tarball "$ARCX_LIBARCHIVE_TARBALL"; then
            cp "$ARCX_LIBARCHIVE_TARBALL" "$TARBALL"
        else
            echo "ERROR: ARCX_LIBARCHIVE_TARBALL failed SHA-256 verification (expected $LIBARCHIVE_SHA256)" >&2
            exit 1
        fi
    elif verify_tarball "/tmp/libarchive-${LIBARCHIVE_VERSION}.tar.xz"; then
        cp "/tmp/libarchive-${LIBARCHIVE_VERSION}.tar.xz" "$TARBALL"
    elif [ "${ARCX_OFFLINE:-0}" = "1" ]; then
        echo "ERROR: libarchive-${LIBARCHIVE_VERSION}.tar.xz not found in cache and ARCX_OFFLINE=1" >&2
        exit 1
    else
        URL1="https://libarchive.org/downloads/libarchive-${LIBARCHIVE_VERSION}.tar.xz"
        URL2="https://github.com/libarchive/libarchive/releases/download/v${LIBARCHIVE_VERSION}/libarchive-${LIBARCHIVE_VERSION}.tar.xz"
        if command -v curl >/dev/null 2>&1; then
            curl -fsSL "$URL1" -o "$TARBALL.tmp" || curl -fsSL "$URL2" -o "$TARBALL.tmp"
        elif command -v wget >/dev/null 2>&1; then
            wget -qO "$TARBALL.tmp" "$URL1" || wget -qO "$TARBALL.tmp" "$URL2"
        else
            echo "ERROR: Neither curl nor wget available to download libarchive-${LIBARCHIVE_VERSION}.tar.xz" >&2
            exit 1
        fi
        mv "$TARBALL.tmp" "$TARBALL"
    fi
fi

if ! verify_tarball "$TARBALL"; then
    echo "ERROR: libarchive tarball SHA-256 mismatch! Expected $LIBARCHIVE_SHA256" >&2
    rm -f "$TARBALL"
    exit 1
fi

NEED_EXTRACT=1
if [ -f "$STAMP_FILE" ] && [ "$(cat "$STAMP_FILE")" = "$LIBARCHIVE_SHA256" ] && [ -f "$SRC_DIR/libarchive/archive.h" ]; then
    NEED_EXTRACT=0
fi

if [ "$NEED_EXTRACT" -eq 1 ]; then
    rm -rf "$SRC_DIR"
    tar -xJf "$TARBALL" -C "$SRC_PARENT"
    printf '%s\n' "$LIBARCHIVE_SHA256" > "$STAMP_FILE"
fi

HDR_VER="$(grep -E '^#define[[:space:]]+ARCHIVE_VERSION_NUMBER' "$SRC_DIR/libarchive/archive.h" | awk '{print $3}')"
if [ "$HDR_VER" != "$LIBARCHIVE_VER_NUM" ]; then
    echo "ERROR: Extracted archive.h ARCHIVE_VERSION_NUMBER=$HDR_VER (expected $LIBARCHIVE_VER_NUM)" >&2
    exit 1
fi

echo "LIBARCHIVE_TARBALL=$TARBALL"
echo "LIBARCHIVE_VERSION=$LIBARCHIVE_VERSION (ARCHIVE_VERSION_NUMBER=$HDR_VER)"
echo "LIBARCHIVE_SHA256=$LIBARCHIVE_SHA256 (VERIFIED)"
echo "LIBARCHIVE_SRC_DIR=$SRC_DIR"
