#!/usr/bin/env bash
set -euo pipefail

CC_BIN="${1:-gcc}"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPORT_DIR="$(cd "$SCRIPT_DIR/../reports" && pwd)"
BUILD_DIR="$SCRIPT_DIR/build/$CC_BIN"
ART_DIR="$SCRIPT_DIR/artifacts/$CC_BIN"
PASS="ArcxTestPass#2026"

if [ "$CC_BIN" = "gcc" ]; then
    LOG_FILE="$REPORT_DIR/p0_05_encryption.log"
else
    LOG_FILE="$REPORT_DIR/p0_05_encryption_${CC_BIN}.log"
fi

mkdir -p "$REPORT_DIR" "$BUILD_DIR" "$ART_DIR"
rm -rf "$ART_DIR"/*

echo "=== Building P0-05 (CMake + Ninja + CC=$CC_BIN) ===" | tee "$LOG_FILE"
rm -rf "$BUILD_DIR"
CC="$CC_BIN" cmake -S "$SCRIPT_DIR" -B "$BUILD_DIR" -G Ninja 2>&1 | tee -a "$LOG_FILE"
cmake --build "$BUILD_DIR" 2>&1 | tee -a "$LOG_FILE"

BIN="$BUILD_DIR/p0_05_encryption"

echo "" | tee -a "$LOG_FILE"
"$BIN" --write-matrix "$ART_DIR" 2>&1 | tee -a "$LOG_FILE"

echo "" | tee -a "$LOG_FILE"
echo "=== Third-Party Generated Encrypted ZIPs -> libarchive Read Probe ===" | tee -a "$LOG_FILE"
mkdir -p "$ART_DIR/src"
printf "ARCX-P0-05-SECRET-PAYLOAD-0123456789ABCDEF-REPEAT-REPEAT-REPEAT\n" > "$ART_DIR/src/secret.txt"

(
    cd "$ART_DIR/src"
    zip -q -P "$PASS" "$ART_DIR/ext_infozip_zipcrypt.zip" secret.txt
    7z a -bd -tzip -mem=ZipCrypto -p"$PASS" "$ART_DIR/ext_7z_zipcrypt.zip" secret.txt >/dev/null
    7z a -bd -tzip -mem=AES128 -p"$PASS" "$ART_DIR/ext_7z_aes128.zip" secret.txt >/dev/null
    7z a -bd -tzip -mem=AES256 -p"$PASS" "$ART_DIR/ext_7z_aes256.zip" secret.txt >/dev/null
    7z a -bd -tzip -mm=LZMA -mem=AES256 -p"$PASS" "$ART_DIR/ext_7z_lzma_aes256.zip" secret.txt >/dev/null
)

for zf in "$ART_DIR"/ext_*.zip; do
    "$BIN" --inspect "$zf" "$PASS" 2>&1 | tee -a "$LOG_FILE"
done

echo "" | tee -a "$LOG_FILE"
echo "=== Reverse Cross-Check: libarchive Encrypted ZIPs -> unzip / 7z ===" | tee -a "$LOG_FILE"
for zf in "$ART_DIR"/la_*_zipcrypt.zip "$ART_DIR"/la_*_aes128.zip "$ART_DIR"/la_*_aes256.zip; do
    [ -f "$zf" ] || continue
    echo "-- $(basename "$zf") --" | tee -a "$LOG_FILE"
    echo -n "  7z t (good pass): " | tee -a "$LOG_FILE"
    7z t -p"$PASS" "$zf" >/dev/null 2>&1 && echo "OK" | tee -a "$LOG_FILE" || echo "FAIL" | tee -a "$LOG_FILE"
    echo -n "  7z t (bad pass) : " | tee -a "$LOG_FILE"
    7z t -p"WrongPass" "$zf" >/dev/null 2>&1 && echo "UNEXPECTED_OK" | tee -a "$LOG_FILE" || echo "REJECTED_AS_EXPECTED" | tee -a "$LOG_FILE"
    echo -n "  unzip -t        : " | tee -a "$LOG_FILE"
    unzip -t -P "$PASS" "$zf" >/dev/null 2>&1 && echo "OK" | tee -a "$LOG_FILE" || echo "UNSUPPORTED_OR_FAIL" | tee -a "$LOG_FILE"
done
