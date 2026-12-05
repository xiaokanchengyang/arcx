#!/usr/bin/env bash
set -u

echo "=== ARCX Phase 0 (P0-01) Read-Only Environment Check ==="
date -Is
uname -a
echo ""

echo "=== Toolchain Commands ==="
for cmd in gcc clang cmake ninja pkg-config strace gdb; do
    if command -v "$cmd" >/dev/null 2>&1; then
        echo "[OK] $cmd -> $(command -v "$cmd")"
        "$cmd" --version 2>&1 | head -n 2 | sed 's/^/     /'
    else
        echo "[MISSING] $cmd"
    fi
done
echo ""

echo "=== pkg-config Checks ==="
for pkg in libarchive zlib libzstd liblzma bzip2 liblz4; do
    if pkg-config --exists "$pkg" 2>/dev/null; then
        echo "[OK] $pkg: $(pkg-config --modversion "$pkg") | $(pkg-config --cflags --libs "$pkg")"
    else
        echo "[MISSING] pkg-config: $pkg"
    fi
done
echo ""

echo "=== Development Headers ==="
for hdr in archive.h archive_entry.h zlib.h zstd.h lzma.h bzlib.h lz4.h; do
    if [ -f "/usr/include/$hdr" ]; then
        echo "[OK] /usr/include/$hdr"
    else
        echo "[MISSING] /usr/include/$hdr"
    fi
done
echo ""

echo "=== Arch Linux Packages (pacman -Q) ==="
for p in gcc clang cmake ninja pkgconf libarchive zlib zstd xz bzip2 lz4 strace time; do
    if pacman -Q "$p" >/dev/null 2>&1; then
        echo "[OK] $(pacman -Q "$p")"
    else
        echo "[MISSING] $p"
    fi
done
echo ""

echo "=== libarchive Shared Library Linkage (ldd) ==="
if [ -e /usr/lib/libarchive.so ]; then
    ldd /usr/lib/libarchive.so 2>&1 | sed 's/^/  /'
else
    echo "[MISSING] /usr/lib/libarchive.so"
fi
