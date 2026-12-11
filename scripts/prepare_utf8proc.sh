#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DEST_DIR="${ARCX_UTF8PROC_DEST:-$ROOT/third_party/utf8proc}"
LICENSE_ARCHIVE="$ROOT/third_party/licenses/utf8proc-2.12.0-LICENSE.md"

UTF8PROC_VERSION="2.12.0"
UTF8PROC_UNICODE_VERSION="18.0.0"
UTF8PROC_COMMIT="79cdd5ab40c79afa559f689ffc13b76812dee1ac"
UTF8PROC_URL="https://github.com/JuliaStrings/utf8proc/releases/download/v2.12.0/utf8proc-2.12.0.tar.gz"
UTF8PROC_SHA256="a393fbef160835fb315bc3e91ba8d86f7a73a7cec9e6198b6c60b848b498bfeb"

STAMP_FILE="$DEST_DIR/.arcx_utf8proc.stamp"
META_FILE="$DEST_DIR/.arcx_utf8proc_metadata.json"

compute_sha256() {
    local file="$1"
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum "$file" | awk '{print $1}'
    elif command -v shasum >/dev/null 2>&1; then
        shasum -a 256 "$file" | awk '{print $1}'
    elif command -v python3 >/dev/null 2>&1; then
        python3 -c 'import hashlib,sys; print(hashlib.sha256(open(sys.argv[1],"rb").read()).hexdigest())' "$file"
    else
        echo "ERROR: No SHA-256 tool found (need sha256sum, shasum, or python3)." >&2
        return 1
    fi
}

verify_extracted_dir() {
    local dir="$1"
    local req_pairs=(
        "utf8proc.h:08da85e820efaa3613500946c26b2dc427a07f76001ed7c16bc90f298b814c35"
        "utf8proc.c:f38438eb986ba7eedad0f2e820a70fae1aaf05197364ba0381a5e84775099ef8"
        "utf8proc_data.c:b4911d4162d216afa612317a9b981851e15d672f4d93b25f3a1eb986f8c0aedb"
        "LICENSE.md:3b510150d34f248a221bb88e1d811238d6c6c18b51231822c42974c39bb07256"
    )
    for pair in "${req_pairs[@]}"; do
        local req="${pair%%:*}"
        local exp_hash="${pair##*:}"
        if [ ! -f "$dir/$req" ]; then
            echo "ERROR: Missing expected utf8proc file: $dir/$req" >&2
            return 1
        fi
        local act_hash
        act_hash="$(compute_sha256 "$dir/$req")"
        if [ "$act_hash" != "$exp_hash" ]; then
            echo "ERROR: Per-file SHA-256 mismatch for $dir/$req (got $act_hash, expected $exp_hash)" >&2
            return 1
        fi
    done
    grep -qE '^[[:space:]]*#[[:space:]]*define[[:space:]]+UTF8PROC_VERSION_MAJOR[[:space:]]+2\b' "$dir/utf8proc.h" || {
        echo "ERROR: UTF8PROC_VERSION_MAJOR != 2 in $dir/utf8proc.h" >&2
        return 1
    }
    grep -qE '^[[:space:]]*#[[:space:]]*define[[:space:]]+UTF8PROC_VERSION_MINOR[[:space:]]+12\b' "$dir/utf8proc.h" || {
        echo "ERROR: UTF8PROC_VERSION_MINOR != 12 in $dir/utf8proc.h" >&2
        return 1
    }
    grep -qE '^[[:space:]]*#[[:space:]]*define[[:space:]]+UTF8PROC_VERSION_PATCH[[:space:]]+0\b' "$dir/utf8proc.h" || {
        echo "ERROR: UTF8PROC_VERSION_PATCH != 0 in $dir/utf8proc.h" >&2
        return 1
    }
    return 0
}

write_provenance_and_license() {
    local dir="$1"
    cat > "$STAMP_FILE" <<EOF
$UTF8PROC_SHA256
EOF
    cat > "$META_FILE" <<EOF
{
  "name": "utf8proc",
  "version": "$UTF8PROC_VERSION",
  "unicode_version": "$UTF8PROC_UNICODE_VERSION",
  "upstream_commit": "$UTF8PROC_COMMIT",
  "source_url": "$UTF8PROC_URL",
  "sha256": "$UTF8PROC_SHA256",
  "license": "MIT AND Unicode-DFS-2016"
}
EOF
    mkdir -p "$(dirname "$LICENSE_ARCHIVE")"
    cp "$dir/LICENSE.md" "$LICENSE_ARCHIVE"
}

if [ -f "$STAMP_FILE" ] && [ "$(cat "$STAMP_FILE" 2>/dev/null || true)" = "$UTF8PROC_SHA256" ] && \
   [ -f "$META_FILE" ] && verify_extracted_dir "$DEST_DIR" 2>/dev/null; then
    echo "UTF8PROC_VERSION=$UTF8PROC_VERSION (UNICODE $UTF8PROC_UNICODE_VERSION)"
    echo "UTF8PROC_SHA256=$UTF8PROC_SHA256 (ALREADY_VERIFIED)"
    echo "UTF8PROC_SOURCE_DIR=$DEST_DIR"
    exit 0
fi

TMP_WORK="$(mktemp -d "${TMPDIR:-/tmp}/arcx_utf8proc.XXXXXX")"
trap 'rm -rf "$TMP_WORK"' EXIT
TARBALL="$TMP_WORK/utf8proc-$UTF8PROC_VERSION.tar.gz"

if [ -n "${ARCX_UTF8PROC_TARBALL:-}" ]; then
    if [ ! -f "$ARCX_UTF8PROC_TARBALL" ]; then
        echo "ERROR: ARCX_UTF8PROC_TARBALL does not exist: $ARCX_UTF8PROC_TARBALL" >&2
        exit 1
    fi
    cp "$ARCX_UTF8PROC_TARBALL" "$TARBALL"
else
    echo "Downloading official utf8proc $UTF8PROC_VERSION from $UTF8PROC_URL ..."
    if command -v curl >/dev/null 2>&1; then
        if ! curl -fSL --retry 2 --connect-timeout 20 "$UTF8PROC_URL" -o "$TARBALL"; then
            echo "ERROR: Failed to download utf8proc $UTF8PROC_VERSION from $UTF8PROC_URL." >&2
            echo "Hint: Download $UTF8PROC_URL manually and pass ARCX_UTF8PROC_TARBALL=/path/to/utf8proc-2.12.0.tar.gz." >&2
            exit 1
        fi
    elif command -v wget >/dev/null 2>&1; then
        if ! wget -q "$UTF8PROC_URL" -O "$TARBALL"; then
            echo "ERROR: Failed to download utf8proc $UTF8PROC_VERSION from $UTF8PROC_URL." >&2
            echo "Hint: Download $UTF8PROC_URL manually and pass ARCX_UTF8PROC_TARBALL=/path/to/utf8proc-2.12.0.tar.gz." >&2
            exit 1
        fi
    else
        echo "ERROR: Neither curl nor wget found. Provide ARCX_UTF8PROC_TARBALL=/path/to/utf8proc-2.12.0.tar.gz." >&2
        exit 1
    fi
fi

GOT_SHA256="$(compute_sha256 "$TARBALL" | tr '[:upper:]' '[:lower:]')"
if [ "$GOT_SHA256" != "$UTF8PROC_SHA256" ]; then
    echo "ERROR: SHA-256 verification FAILED for utf8proc-$UTF8PROC_VERSION.tar.gz!" >&2
    echo "  Expected: $UTF8PROC_SHA256" >&2
    echo "  Actual:   $GOT_SHA256" >&2
    echo "Aborting before extraction." >&2
    exit 1
fi

EXTRACT_TMP="$TMP_WORK/extract"
mkdir -p "$EXTRACT_TMP"
tar -xzf "$TARBALL" -C "$EXTRACT_TMP"

SRC_SUBDIR="$EXTRACT_TMP/utf8proc-$UTF8PROC_VERSION"
if [ ! -d "$SRC_SUBDIR" ]; then
    echo "ERROR: Expected archive subdir utf8proc-$UTF8PROC_VERSION not found after extraction." >&2
    exit 1
fi

verify_extracted_dir "$SRC_SUBDIR"

rm -rf "$DEST_DIR"
mkdir -p "$(dirname "$DEST_DIR")"
mv "$SRC_SUBDIR" "$DEST_DIR"
write_provenance_and_license "$DEST_DIR"

echo "UTF8PROC_VERSION=$UTF8PROC_VERSION (UNICODE $UTF8PROC_UNICODE_VERSION)"
echo "UTF8PROC_COMMIT=$UTF8PROC_COMMIT"
echo "UTF8PROC_SHA256=$UTF8PROC_SHA256 (VERIFIED)"
echo "UTF8PROC_SOURCE_DIR=$DEST_DIR"
