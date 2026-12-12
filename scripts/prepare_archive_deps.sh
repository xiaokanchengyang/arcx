#!/usr/bin/env bash
set -euo pipefail

# ARCX P1-03-01: Reproducible Offline Dependency Preparation & Static Build (Linux)
# Pinned versions:
#   zlib       1.4      (SHA-256 verified)
#   zstd       1.5.7    (SHA-256 verified)
#   xz         5.8.5    (SHA-256 verified)
#   lz4        1.10.0   (SHA-256 verified)
#   bzip2      1.0.8    (SHA-512 verified; official SHA-256 UNRESOLVED)
#   libarchive 3.8.11   (SHA-256 verified)

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CACHE_DIR="${ARCX_DEPS_CACHE_DIR:-$ROOT/third_party/cache}"
SRC_BASE="${ARCX_DEPS_SRC_DIR:-$ROOT/third_party/src}"
BUILD_BASE="${ARCX_DEPS_BUILD_DIR:-$ROOT/third_party/build}"
LICENSE_DIR="$ROOT/third_party/licenses"
BZIP2_CMAKE="$ROOT/scripts/cmake/bzip2_1.0.8_CMakeLists.txt"

MODE="offline"
TOOLCHAIN="linux-gcc"
BUILD_TYPE="Release"
ENABLE_BZIP2="ON"
SKIP_BUILD=0

usage() {
    cat <<'EOF'
Usage: prepare_archive_deps.sh [OPTIONS]
  --offline             Use pre-staged cache / tarball env vars only (default; zero network)
  --download            Explicitly fetch missing official tarballs, then verify before extract
  --toolchain NAME      linux-gcc (default) | linux-clang
  --build-type TYPE     Release (default) | Debug | RelWithDebInfo
  --enable-bzip2 ON|OFF Include bzip2 1.0.8 static build (default: ON)
  --skip-build          Only verify and extract sources; do not configure/compile
EOF
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --offline) MODE="offline" ;;
        --download) MODE="download" ;;
        --toolchain) shift; TOOLCHAIN="${1:?missing value for --toolchain}" ;;
        --build-type) shift; BUILD_TYPE="${1:?missing value for --build-type}" ;;
        --enable-bzip2) shift; ENABLE_BZIP2="${1:?missing value for --enable-bzip2}" ;;
        --skip-build) SKIP_BUILD=1 ;;
        -h|--help) usage; exit 0 ;;
        *) echo "ERROR: Unknown argument '$1'" >&2; usage >&2; exit 2 ;;
    esac
    shift
done

case "$TOOLCHAIN" in
    linux-gcc)
        CC_BIN="${CC:-gcc}"
        CXX_BIN="${CXX:-g++}"
        ;;
    linux-clang)
        CC_BIN="${CC:-clang}"
        CXX_BIN="${CXX:-clang++}"
        ;;
    *)
        echo "ERROR: Invalid Linux toolchain '$TOOLCHAIN' (expected linux-gcc or linux-clang)" >&2
        exit 2
        ;;
esac

case "$ENABLE_BZIP2" in
    ON|OFF) ;;
    *) echo "ERROR: --enable-bzip2 must be ON or OFF (got '$ENABLE_BZIP2')" >&2; exit 2 ;;
esac

STAGED_PREFIX="${ARCX_ARCHIVE_STAGED_PREFIX:-$ROOT/third_party/staged/$TOOLCHAIN}"
TOOL_BUILD_DIR="$BUILD_BASE/$TOOLCHAIN"
LOG_DIR="${ARCX_DEPS_LOG_DIR:-$TOOL_BUILD_DIR/logs}"

mkdir -p "$CACHE_DIR" "$SRC_BASE" "$TOOL_BUILD_DIR" "$STAGED_PREFIX" "$LICENSE_DIR" "$LOG_DIR"

compute_hash() {
    local algo="$1"
    local file="$2"
    if [ "$algo" = "sha256" ]; then
        if command -v sha256sum >/dev/null 2>&1; then
            sha256sum "$file" | awk '{print $1}'
        else
            python3 -c 'import hashlib,sys; print(hashlib.sha256(open(sys.argv[1],"rb").read()).hexdigest())' "$file"
        fi
    elif [ "$algo" = "sha512" ]; then
        if command -v sha512sum >/dev/null 2>&1; then
            sha512sum "$file" | awk '{print $1}'
        else
            python3 -c 'import hashlib,sys; print(hashlib.sha512(open(sys.argv[1],"rb").read()).hexdigest())' "$file"
        fi
    else
        echo "ERROR: Unsupported hash algorithm '$algo'" >&2
        exit 2
    fi
}

# Arguments: name version filename url hash_algo expected_hash custom_tarball_env extract_subdir stamp_check_rel
fetch_and_verify() {
    local name="$1"
    local ver="$2"
    local fname="$3"
    local url="$4"
    local algo="$5"
    local exp_hash="$6"
    local custom_path="$7"
    local sub_dir="$8"
    local check_rel="$9"

    local target_tar="$CACHE_DIR/$fname"

    if [ -n "$custom_path" ]; then
        if [ ! -f "$custom_path" ]; then
            echo "ERROR: [$name] Provided tarball path does not exist: $custom_path" >&2
            exit 1
        fi
        local got_custom
        got_custom="$(compute_hash "$algo" "$custom_path")"
        if [ "$got_custom" != "$exp_hash" ]; then
            echo "ERROR: [$name] Hash mismatch for user-supplied tarball '$custom_path' ($algo=$got_custom, expected=$exp_hash). Refusing to overwrite or proceed." >&2
            exit 1
        fi
        cp "$custom_path" "$target_tar"
    elif [ -f "$target_tar" ]; then
        local got_cached
        got_cached="$(compute_hash "$algo" "$target_tar")"
        if [ "$got_cached" != "$exp_hash" ]; then
            echo "ERROR: [$name] Hash mismatch for existing cached tarball '$target_tar' ($algo=$got_cached, expected=$exp_hash). Refusing to overwrite corrupted file." >&2
            exit 1
        fi
    else
        if [ "$MODE" != "download" ]; then
            echo "ERROR: [$name] Missing '$target_tar' in --offline mode. Re-run with --download or supply pre-verified archive." >&2
            exit 1
        fi
        local tmp_dl="$target_tar.tmp.$$"
        rm -f "$tmp_dl"
        echo "Downloading $name $ver from $url ..."
        if command -v curl >/dev/null 2>&1; then
            curl -fSL --retry 2 --connect-timeout 25 "$url" -o "$tmp_dl" || { rm -f "$tmp_dl"; exit 1; }
        elif command -v wget >/dev/null 2>&1; then
            wget -q "$url" -O "$tmp_dl" || { rm -f "$tmp_dl"; exit 1; }
        else
            echo "ERROR: Need curl or wget for --download mode." >&2
            exit 1
        fi
        local got_dl
        got_dl="$(compute_hash "$algo" "$tmp_dl")"
        if [ "$got_dl" != "$exp_hash" ]; then
            rm -f "$tmp_dl"
            echo "ERROR: [$name] Downloaded archive FAILED $algo verification (got=$got_dl, expected=$exp_hash). Aborted before extraction." >&2
            exit 1
        fi
        mv "$tmp_dl" "$target_tar"
    fi

    echo "DEP_VERIFIED name=$name version=$ver url=$url algo=${algo^^} hash=$exp_hash cache=$target_tar"

    local out_dir="$SRC_BASE/$sub_dir"
    local stamp_file="$out_dir/.arcx_src_hash"
    if [ -f "$stamp_file" ] && [ "$(cat "$stamp_file" 2>/dev/null || true)" = "${algo}:${exp_hash}" ] && [ -f "$out_dir/$check_rel" ]; then
        return 0
    fi

    rm -rf "$out_dir"
    case "$fname" in
        *.tar.xz) tar -xJf "$target_tar" -C "$SRC_BASE" ;;
        *.tar.gz) tar -xzf "$target_tar" -C "$SRC_BASE" ;;
        *) echo "ERROR: Unsupported archive suffix: $fname" >&2; exit 1 ;;
    esac
    [ -f "$out_dir/$check_rel" ] || {
        echo "ERROR: [$name] Missing expected source marker '$out_dir/$check_rel' after extraction." >&2
        exit 1
    }
    printf '%s:%s\n' "$algo" "$exp_hash" > "$stamp_file"
}

ZLIB_VER="1.4"
ZLIB_URL="https://zlib.net/zlib-1.4.tar.xz"
ZLIB_SHA256="4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c"

ZSTD_VER="1.5.7"
ZSTD_URL="https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz"
ZSTD_SHA256="eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3"

XZ_VER="5.8.5"
XZ_URL="https://github.com/tukaani-project/xz/releases/download/v5.8.5/xz-5.8.5.tar.xz"
XZ_SHA256="753b33d20371fc0765e202763ef7771000b255fcb0b73951cf8c2baa86be47d2"

LZ4_VER="1.10.0"
LZ4_URL="https://github.com/lz4/lz4/releases/download/v1.10.0/lz4-1.10.0.tar.gz"
LZ4_SHA256="537512904744b35e232912055ccf8ec66d768639ff3abe5788d90d792ec5f48b"

BZ2_VER="1.0.8"
BZ2_URL="https://sourceware.org/pub/bzip2/bzip2-1.0.8.tar.gz"
BZ2_SHA512="083f5e675d73f3233c7930ebe20425a533feedeaaa9d8cc86831312a6581cefbe6ed0d08d2fa89be81082f2a5abdabca8b3c080bf97218a1bd59dc118a30b9f3"

LA_VER="3.8.11"
LA_URL="https://github.com/libarchive/libarchive/releases/download/v3.8.11/libarchive-3.8.11.tar.xz"
LA_SHA256="a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2"

fetch_and_verify "zlib"       "$ZLIB_VER" "zlib-$ZLIB_VER.tar.xz"         "$ZLIB_URL" "sha256" "$ZLIB_SHA256" "${ARCX_ZLIB_TARBALL:-}"       "zlib-$ZLIB_VER"       "zlib.h"
fetch_and_verify "zstd"       "$ZSTD_VER" "zstd-$ZSTD_VER.tar.gz"         "$ZSTD_URL" "sha256" "$ZSTD_SHA256" "${ARCX_ZSTD_TARBALL:-}"       "zstd-$ZSTD_VER"       "lib/zstd.h"
fetch_and_verify "xz"         "$XZ_VER"   "xz-$XZ_VER.tar.xz"             "$XZ_URL"   "sha256" "$XZ_SHA256"   "${ARCX_XZ_TARBALL:-}"         "xz-$XZ_VER"           "src/liblzma/api/lzma.h"
fetch_and_verify "lz4"        "$LZ4_VER"  "lz4-$LZ4_VER.tar.gz"           "$LZ4_URL"  "sha256" "$LZ4_SHA256"  "${ARCX_LZ4_TARBALL:-}"        "lz4-$LZ4_VER"         "lib/lz4.h"
if [ "$ENABLE_BZIP2" = "ON" ]; then
    fetch_and_verify "bzip2"  "$BZ2_VER"  "bzip2-$BZ2_VER.tar.gz"         "$BZ2_URL"  "sha512" "$BZ2_SHA512"  "${ARCX_BZIP2_TARBALL:-}"      "bzip2-$BZ2_VER"       "bzlib.h"
fi
fetch_and_verify "libarchive" "$LA_VER"   "libarchive-$LA_VER.tar.xz"     "$LA_URL"   "sha256" "$LA_SHA256"   "${ARCX_LIBARCHIVE_TARBALL:-}" "libarchive-$LA_VER"   "libarchive/archive.h"

# Archive upstream licenses cleanly
cp "$SRC_BASE/zlib-$ZLIB_VER/LICENSE"                 "$LICENSE_DIR/zlib-$ZLIB_VER-LICENSE"
cp "$SRC_BASE/zstd-$ZSTD_VER/LICENSE"                 "$LICENSE_DIR/zstd-$ZSTD_VER-LICENSE"
cp "$SRC_BASE/xz-$XZ_VER/COPYING"                     "$LICENSE_DIR/xz-$XZ_VER-COPYING"
[ -f "$SRC_BASE/xz-$XZ_VER/COPYING.0BSD" ] && cp "$SRC_BASE/xz-$XZ_VER/COPYING.0BSD" "$LICENSE_DIR/xz-$XZ_VER-COPYING.0BSD"
cp "$SRC_BASE/lz4-$LZ4_VER/lib/LICENSE"               "$LICENSE_DIR/lz4-$LZ4_VER-LICENSE"
if [ "$ENABLE_BZIP2" = "ON" ]; then
    cp "$SRC_BASE/bzip2-$BZ2_VER/LICENSE"             "$LICENSE_DIR/bzip2-$BZ2_VER-LICENSE"
fi
cp "$SRC_BASE/libarchive-$LA_VER/COPYING"             "$LICENSE_DIR/libarchive-$LA_VER-COPYING"

if [ "$SKIP_BUILD" -eq 1 ]; then
    echo "SKIP_BUILD=1 requested; sources & licenses verified."
    exit 0
fi

CC_RESOLVED="$(command -v "$CC_BIN")"
CXX_RESOLVED="$(command -v "$CXX_BIN")"
NINJA_RESOLVED="$(command -v ninja)"
CC_VERSION_STR="$("$CC_RESOLVED" --version | head -n 1)"
echo "BUILDING_TOOLCHAIN=$TOOLCHAIN CC=$CC_RESOLVED ($CC_VERSION_STR) NINJA=$NINJA_RESOLVED BUILD_TYPE=$BUILD_TYPE STAGED_PREFIX=$STAGED_PREFIX"

COMMON_CMAKE_ARGS=(
    -G Ninja
    "-DCMAKE_MAKE_PROGRAM=$NINJA_RESOLVED"
    "-DCMAKE_BUILD_TYPE=$BUILD_TYPE"
    "-DCMAKE_C_COMPILER=$CC_RESOLVED"
    "-DCMAKE_CXX_COMPILER=$CXX_RESOLVED"
    "-DCMAKE_POSITION_INDEPENDENT_CODE=ON"
    "-DCMAKE_INSTALL_PREFIX=$STAGED_PREFIX"
    "-DCMAKE_INSTALL_LIBDIR=lib"
)

build_cmake_dep() {
    local dep="$1"
    local src="$2"
    shift 2
    local bdir="$TOOL_BUILD_DIR/$dep"
    local log="$LOG_DIR/${dep}.log"
    rm -rf "$bdir"
    echo "=== Building $dep ($TOOLCHAIN) -> $STAGED_PREFIX ==="
    {
        echo "# TOOLCHAIN=$TOOLCHAIN CC=$CC_RESOLVED ($CC_VERSION_STR)"
        echo "# SRC=$src"
        echo "# ARGS=$*"
        cmake -S "$src" -B "$bdir" "${COMMON_CMAKE_ARGS[@]}" "$@"
        cmake --build "$bdir"
        cmake --install "$bdir"
    } >"$log" 2>&1 || {
        echo "ERROR: Build failed for $dep. Tail of $log:" >&2
        tail -n 60 "$log" >&2
        exit 1
    }
}

# 1. zlib 1.4
build_cmake_dep "zlib" "$SRC_BASE/zlib-$ZLIB_VER" \
    -DZLIB_BUILD_TESTING=OFF \
    -DZLIB_BUILD_SHARED=OFF \
    -DZLIB_BUILD_STATIC=ON \
    -DZLIB_INSTALL=ON

# 2. zstd 1.5.7
build_cmake_dep "zstd" "$SRC_BASE/zstd-$ZSTD_VER/build/cmake" \
    -DZSTD_BUILD_PROGRAMS=OFF \
    -DZSTD_BUILD_TESTS=OFF \
    -DZSTD_BUILD_CONTRIB=OFF \
    -DZSTD_BUILD_SHARED=OFF \
    -DZSTD_BUILD_STATIC=ON \
    -DZSTD_LEGACY_SUPPORT=OFF \
    -DZSTD_MULTITHREAD_SUPPORT=ON \
    -DZSTD_USE_STATIC_RUNTIME=OFF

# 3. xz / liblzma 5.8.5
build_cmake_dep "xz" "$SRC_BASE/xz-$XZ_VER" \
    -DBUILD_SHARED_LIBS=OFF \
    -DBUILD_TESTING=OFF \
    -DXZ_NLS=OFF \
    -DXZ_TOOL_XZ=OFF \
    -DXZ_TOOL_XZDEC=OFF \
    -DXZ_TOOL_LZMADEC=OFF \
    -DXZ_TOOL_LZMAINFO=OFF \
    -DXZ_TOOL_SCRIPTS=OFF \
    -DXZ_DOC=OFF \
    -DXZ_TOOL_SYMLINKS=OFF \
    -DXZ_TOOL_SYMLINKS_LZMA=OFF

# 4. lz4 1.10.0
build_cmake_dep "lz4" "$SRC_BASE/lz4-$LZ4_VER/build/cmake" \
    -DLZ4_BUILD_CLI=OFF \
    -DBUILD_SHARED_LIBS=OFF \
    -DBUILD_STATIC_LIBS=ON \
    -DLZ4_POSITION_INDEPENDENT_LIB=ON

# 5. bzip2 1.0.8 (if enabled)
BZ2_LA_FLAGS=()
if [ "$ENABLE_BZIP2" = "ON" ]; then
    cp "$BZIP2_CMAKE" "$SRC_BASE/bzip2-$BZ2_VER/CMakeLists.txt"
    build_cmake_dep "bzip2" "$SRC_BASE/bzip2-$BZ2_VER"
    BZ2_LIB_PATH="$STAGED_PREFIX/lib/libbz2.a"
    [ -f "$BZ2_LIB_PATH" ] || { echo "ERROR: Missing $BZ2_LIB_PATH" >&2; exit 1; }
    BZ2_LA_FLAGS=(
        -DENABLE_BZip2=ON
        "-DBZIP2_INCLUDE_DIR=$STAGED_PREFIX/include"
        "-DBZIP2_LIBRARIES=$BZ2_LIB_PATH"
        "-DBZIP2_LIBRARY_RELEASE=$BZ2_LIB_PATH"
        -DUSE_BZIP2_STATIC=ON
    )
else
    BZ2_LA_FLAGS=(-DENABLE_BZip2=OFF)
fi

ZLIB_LIB_PATH="$STAGED_PREFIX/lib/libz.a"
ZSTD_LIB_PATH="$STAGED_PREFIX/lib/libzstd.a"
LZMA_LIB_PATH="$STAGED_PREFIX/lib/liblzma.a"
LZ4_LIB_PATH="$STAGED_PREFIX/lib/liblz4.a"
for req in "$ZLIB_LIB_PATH" "$ZSTD_LIB_PATH" "$LZMA_LIB_PATH" "$LZ4_LIB_PATH"; do
    [ -f "$req" ] || { echo "ERROR: Missing staged static dependency '$req'" >&2; exit 1; }
done

# 6. libarchive 3.8.11 (strictly pinned flags; forbid accidental host system library pickup)
build_cmake_dep "libarchive" "$SRC_BASE/libarchive-$LA_VER" \
    -DBUILD_SHARED_LIBS=OFF \
    "-DCMAKE_PREFIX_PATH=$STAGED_PREFIX" \
    -DCMAKE_FIND_USE_SYSTEM_ENVIRONMENT_PATH=OFF \
    -DPOSIX_REGEX_LIB=LIBC \
    -DENABLE_WERROR=OFF \
    -DENABLE_ZLIB=ON "-DZLIB_INCLUDE_DIR=$STAGED_PREFIX/include" "-DZLIB_LIBRARY=$ZLIB_LIB_PATH" \
    -DENABLE_ZSTD=ON "-DZSTD_INCLUDE_DIR=$STAGED_PREFIX/include" "-DZSTD_LIBRARY=$ZSTD_LIB_PATH" \
    -DENABLE_LZMA=ON "-DLIBLZMA_INCLUDE_DIR=$STAGED_PREFIX/include" "-DLIBLZMA_LIBRARY=$LZMA_LIB_PATH" \
    -DENABLE_LZ4=ON  "-DLZ4_INCLUDE_DIR=$STAGED_PREFIX/include" "-DLZ4_LIBRARY=$LZ4_LIB_PATH" \
    "${BZ2_LA_FLAGS[@]}" \
    -DENABLE_LZO=OFF \
    -DENABLE_OPENSSL=OFF \
    -DENABLE_CNG=OFF \
    -DENABLE_MBEDTLS=OFF \
    -DENABLE_NETTLE=OFF \
    -DENABLE_MD=OFF \
    -DENABLE_LIBB2=OFF \
    -DENABLE_LIBXML2=OFF \
    -DENABLE_BSDXML=OFF \
    -DENABLE_EXPAT=OFF \
    -DENABLE_WIN32_XMLLITE=OFF \
    -DENABLE_PCREPOSIX=OFF \
    -DENABLE_PCRE2POSIX=OFF \
    -DENABLE_LIBGCC=OFF \
    -DENABLE_ACL=OFF \
    -DENABLE_XATTR=OFF \
    -DENABLE_ICONV=OFF \
    -DENABLE_TAR=OFF -DENABLE_TAR_SHARED=OFF \
    -DENABLE_CPIO=OFF -DENABLE_CPIO_SHARED=OFF \
    -DENABLE_CAT=OFF -DENABLE_CAT_SHARED=OFF \
    -DENABLE_UNZIP=OFF -DENABLE_UNZIP_SHARED=OFF \
    -DENABLE_TEST=OFF \
    -DENABLE_COVERAGE=OFF \
    -DENABLE_CLANG_TIDY=OFF \
    -DENABLE_INSTALL=ON

LA_LIB_PATH="$STAGED_PREFIX/lib/libarchive.a"
[ -f "$LA_LIB_PATH" ] || { echo "ERROR: Missing expected libarchive static library '$LA_LIB_PATH'" >&2; exit 1; }

# Verify libarchive CMakeCache resolved enabled codecs strictly inside STAGED_PREFIX
python3 - <<'PY' "$TOOL_BUILD_DIR/libarchive/CMakeCache.txt" "$STAGED_PREFIX" "$ENABLE_BZIP2"
import pathlib, sys
cache_txt = pathlib.Path(sys.argv[1]).read_text(encoding="utf-8")
prefix = str(pathlib.Path(sys.argv[2]).resolve())
en_bz2 = sys.argv[3] == "ON"
vals = {}
for line in cache_txt.splitlines():
    if line.startswith("#") or line.startswith("//") or "=" not in line:
        continue
    k, v = line.split("=", 1)
    k = k.split(":", 1)[0]
    vals[k] = v
req_prefix_keys = [
    "ZLIB_INCLUDE_DIR", "ZLIB_LIBRARY",
    "ZSTD_INCLUDE_DIR", "ZSTD_LIBRARY",
    "LIBLZMA_INCLUDE_DIR", "LIBLZMA_LIBRARY",
    "LZ4_INCLUDE_DIR", "LZ4_LIBRARY",
]
if en_bz2:
    req_prefix_keys.extend(["BZIP2_INCLUDE_DIR", "BZIP2_LIBRARY_RELEASE"])
for k in req_prefix_keys:
    v = vals.get(k, "")
    if not v.startswith(prefix + "/"):
        raise SystemExit(f"ERROR: libarchive CMakeCache {k}='{v}' did not resolve inside staged prefix '{prefix}'!")
if not en_bz2 and vals.get("BZIP2_LIBRARIES", "") not in ("", "BZIP2_LIBRARIES-NOTFOUND"):
    raise SystemExit(f"ERROR: bzip2 disabled but found in CMakeCache: {vals.get('BZIP2_LIBRARIES')}")
print("LIBARCHIVE_CMAKECACHE_AUDIT=PASS (all enabled codecs strictly resolved in staged prefix)")
PY

# Generate per-file SHA-256 manifest + provenance JSON for ArcxDependencies.cmake
python3 - <<'PY' "$STAGED_PREFIX" "$TOOLCHAIN" "$CC_RESOLVED" "$CC_VERSION_STR" "$BUILD_TYPE" "$ENABLE_BZIP2"
import hashlib, json, pathlib, sys

prefix = pathlib.Path(sys.argv[1])
toolchain, cc_path, cc_ver, build_type, en_bz2 = sys.argv[2:7]

req_files = [
    "include/archive.h",
    "include/archive_entry.h",
    "include/zlib.h",
    "include/zconf.h",
    "include/zstd.h",
    "include/lzma.h",
    "include/lz4.h",
    "lib/libarchive.a",
    "lib/libz.a",
    "lib/libzstd.a",
    "lib/liblzma.a",
    "lib/liblz4.a",
]
if en_bz2 == "ON":
    req_files.extend(["include/bzlib.h", "lib/libbz2.a"])

manifest_lines = []
artifact_hashes = {}
for rel in sorted(req_files):
    p = prefix / rel
    if not p.is_file():
        raise SystemExit(f"ERROR: Missing expected staged artifact {p}")
    h = hashlib.sha256(p.read_bytes()).hexdigest()
    manifest_lines.append(f"{h}  {rel}\n")
    artifact_hashes[rel] = h

(prefix / ".arcx_deps_manifest.sha256").write_text("".join(manifest_lines), encoding="utf-8")

prov = {
    "toolchain": toolchain,
    "compiler": cc_path,
    "compiler_version": cc_ver,
    "build_type": build_type,
    "enable_bzip2": en_bz2 == "ON",
    "libarchive_version": "3.8.11",
    "libarchive_version_number": 3008011,
    "libs": {
        "libarchive": "lib/libarchive.a",
        "zlib": "lib/libz.a",
        "zstd": "lib/libzstd.a",
        "lzma": "lib/liblzma.a",
        "lz4": "lib/liblz4.a",
        "bzip2": "lib/libbz2.a" if en_bz2 == "ON" else None,
    },
    "artifact_sha256": artifact_hashes,
}
(prefix / ".arcx_deps_provenance.json").write_text(json.dumps(prov, indent=2) + "\n", encoding="utf-8")
print(f"STAGED_MANIFEST_OK prefix={prefix} files={len(req_files)}")
PY
