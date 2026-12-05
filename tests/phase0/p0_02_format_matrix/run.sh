#!/usr/bin/env bash
set -euo pipefail

CC_BIN="${1:-gcc}"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPORT_DIR="$(cd "$SCRIPT_DIR/../reports" && pwd)"
BUILD_DIR="$SCRIPT_DIR/build/$CC_BIN"
ART_DIR="$SCRIPT_DIR/artifacts/$CC_BIN"

if [ "$CC_BIN" = "gcc" ]; then
    LOG_FILE="$REPORT_DIR/p0_02_format_matrix.log"
else
    LOG_FILE="$REPORT_DIR/p0_02_format_matrix_${CC_BIN}.log"
fi

mkdir -p "$REPORT_DIR" "$BUILD_DIR" "$ART_DIR"
rm -rf "$ART_DIR"/*

echo "=== Building P0-02 (CMake + Ninja + CC=$CC_BIN) ===" | tee "$LOG_FILE"
rm -rf "$BUILD_DIR"
CC="$CC_BIN" cmake -S "$SCRIPT_DIR" -B "$BUILD_DIR" -G Ninja 2>&1 | tee -a "$LOG_FILE"
cmake --build "$BUILD_DIR" 2>&1 | tee -a "$LOG_FILE"

echo "" | tee -a "$LOG_FILE"
echo "=== Running P0-02 Format Matrix ($CC_BIN) ===" | tee -a "$LOG_FILE"
"$BUILD_DIR/p0_02_format_matrix" "$ART_DIR" 2>&1 | tee -a "$LOG_FILE"

echo "=== External CLI Cross-Check (tar / unzip / 7z) ===" | tee -a "$LOG_FILE"
for f in "$ART_DIR"/*.tar; do
    echo "-- tar -tf $(basename "$f") --" | tee -a "$LOG_FILE"
    tar -tf "$f" 2>&1 | tee -a "$LOG_FILE" || true
done
for f in "$ART_DIR"/*.zip; do
    echo "-- unzip -t $(basename "$f") --" | tee -a "$LOG_FILE"
    unzip -t "$f" 2>&1 | tee -a "$LOG_FILE" || true
done
for f in "$ART_DIR"/*.7z "$ART_DIR"/*.zip; do
    echo "-- 7z t $(basename "$f") --" | tee -a "$LOG_FILE"
    7z t "$f" 2>&1 | tee -a "$LOG_FILE" || true
done

echo "" | tee -a "$LOG_FILE"
echo "=== Reverse Cross-Check: External CLI created -> libarchive read ===" | tee -a "$LOG_FILE"
mkdir -p "$ART_DIR/ext_src"
printf "cross-check content\n" > "$ART_DIR/ext_src/sample.txt"
: > "$ART_DIR/ext_src/empty.txt"
(cd "$ART_DIR/ext_src" && zip -q "$ART_DIR/ext_infozip.zip" sample.txt empty.txt && 7z a -bd "$ART_DIR/ext_7z.7z" sample.txt empty.txt >/dev/null && tar -cf "$ART_DIR/ext_gnutar.tar" sample.txt empty.txt)
ls -lh "$ART_DIR"/ext_* | tee -a "$LOG_FILE"
"$BUILD_DIR/p0_02_format_matrix" --verify-file tar "$ART_DIR/ext_gnutar.tar" 2>&1 | tee -a "$LOG_FILE"
"$BUILD_DIR/p0_02_format_matrix" --verify-file zip "$ART_DIR/ext_infozip.zip" 2>&1 | tee -a "$LOG_FILE"
"$BUILD_DIR/p0_02_format_matrix" --verify-file 7zip "$ART_DIR/ext_7z.7z" 2>&1 | tee -a "$LOG_FILE"
