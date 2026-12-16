#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PREP="$ROOT/scripts/prepare_archive_deps.sh"
MOCK_SERVER="$ROOT/scripts/mock_dep_http_server.py"
RUN_LIVE_FALLBACK="${ARCX_RUN_LIVE_FALLBACK_TEST:-0}"
GOOD_ZLIB=""
for arg in "$@"; do
    case "$arg" in
        --live-fallback) RUN_LIVE_FALLBACK=1 ;;
        *) [ -z "$GOOD_ZLIB" ] && GOOD_ZLIB="$arg" ;;
    esac
done
GOOD_ZLIB="${GOOD_ZLIB:-${ARCX_TEST_ZLIB_TARBALL:-$ROOT/third_party/cache/zlib-1.4.tar.xz}}"
ZLIB_EXP_SHA="4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c"

if [ ! -f "$GOOD_ZLIB" ]; then
    echo "ERROR: Verified zlib-1.4.tar.xz required for regression fixture at '$GOOD_ZLIB'" >&2
    exit 1
fi
got_good_sha="$(sha256sum "$GOOD_ZLIB" | awk '{print $1}')"
if [ "$got_good_sha" != "$ZLIB_EXP_SHA" ]; then
    echo "ERROR: Fixture '$GOOD_ZLIB' does not match expected zlib 1.4 SHA-256 ($got_good_sha)" >&2
    exit 1
fi

TMP="$(mktemp -d)"
SERVER_PID=""
cleanup() {
    if [ -n "$SERVER_PID" ]; then
        kill "$SERVER_PID" >/dev/null 2>&1 || true
        wait "$SERVER_PID" >/dev/null 2>&1 || true
    fi
    rm -rf "$TMP"
}
trap cleanup EXIT

# Build a valid .tar.xz fixture whose SHA-256 differs from zlib 1.4
mkdir -p "$TMP/dummy_src/zlib-1.4"
printf '/* dummy invalid tarball */\n' > "$TMP/dummy_src/zlib-1.4/zlib.h"
printf 'dummy license\n' > "$TMP/dummy_src/zlib-1.4/LICENSE"
tar -cJf "$TMP/wrong_hash.tar.xz" -C "$TMP/dummy_src" zlib-1.4

# Spy tar wrapper that aborts if bad payloads reach extraction
SPY_BIN="$TMP/spy_bin"
SPY_LOG="$TMP/tar_invocations.log"
mkdir -p "$SPY_BIN"
REAL_TAR="$(command -v tar)"
cat > "$SPY_BIN/tar" <<EOF
#!/usr/bin/env bash
printf '%s\n' "\$*" >> "$SPY_LOG"
exec "$REAL_TAR" "\$@"
EOF
chmod +x "$SPY_BIN/tar"

PY_BIN="$(command -v python3)"
echo "MOCK_SERVER_PYTHON=$PY_BIN ($("$PY_BIN" --version 2>&1))"

PORT_FILE="$TMP/server.port"
REQ_LOG="$TMP/http_requests.log"
SERVER_LOG="$TMP/mock_server.log"
: > "$REQ_LOG"
"$PY_BIN" "$MOCK_SERVER" \
    --port-file "$PORT_FILE" \
    --req-log "$REQ_LOG" \
    --good-zlib "$GOOD_ZLIB" \
    --wrong-hash-xz "$TMP/wrong_hash.tar.xz" >"$SERVER_LOG" 2>&1 &
SERVER_PID=$!

for _ in $(seq 1 50); do
    if ! kill -0 "$SERVER_PID" >/dev/null 2>&1; then
        echo "ERROR: Mock HTTP server exited prematurely. Server log:" >&2
        cat "$SERVER_LOG" >&2 || true
        exit 1
    fi
    [ -s "$PORT_FILE" ] && break
    sleep 0.1
done
if [ ! -s "$PORT_FILE" ]; then
    echo "ERROR: Mock HTTP server failed to write port file. Server log:" >&2
    cat "$SERVER_LOG" >&2 || true
    exit 1
fi
PORT="$(tr -d '\r\n' < "$PORT_FILE")"
if ! [[ "$PORT" =~ ^[0-9]+$ ]] || [ "$PORT" -lt 1 ] || [ "$PORT" -gt 65535 ]; then
    echo "ERROR: Invalid mock HTTP server port '$PORT'" >&2
    exit 1
fi
BASE_URL="http://127.0.0.1:$PORT"
health_body="$(env -u http_proxy -u https_proxy -u HTTP_PROXY -u HTTPS_PROXY -u all_proxy -u ALL_PROXY NO_PROXY=127.0.0.1,localhost no_proxy=127.0.0.1,localhost curl -fsS --noproxy '*' "$BASE_URL/__healthz" || true)"
if [ "$health_body" != "OK" ]; then
    echo "ERROR: Mock HTTP server healthz check failed at $BASE_URL/__healthz (got='$health_body')" >&2
    cat "$SERVER_LOG" >&2 || true
    exit 1
fi
echo "MOCK_SERVER_READY=$BASE_URL"

req_count() {
    wc -l < "$REQ_LOG" | tr -d ' '
}

assert_no_tmp_files() {
    local cdir="$1"
    local leftovers
    leftovers="$(find "$cdir" -maxdepth 1 \( -name '*.tmp.*' -o -name '*.hdr.*' \) 2>/dev/null || true)"
    if [ -n "$leftovers" ]; then
        echo "FAIL: Leftover temporary download files in $cdir: $leftovers" >&2
        exit 1
    fi
}

run_prep_isolated() {
    local case_dir="$1" urls="$2" mode="$3" spy="$4" extra_tarball="${5:-}"
    local path_env="$PATH"
    if [ "$spy" = "1" ]; then
        path_env="$SPY_BIN:$PATH"
    fi
    env -u http_proxy -u https_proxy -u HTTP_PROXY -u HTTPS_PROXY -u all_proxy -u ALL_PROXY \
        NO_PROXY="127.0.0.1,localhost" no_proxy="127.0.0.1,localhost" \
        PATH="$path_env" \
        ARCX_DEPS_CACHE_DIR="$case_dir/cache" \
        ARCX_DEPS_SRC_DIR="$case_dir/src" \
        ARCX_DEPS_BUILD_DIR="$case_dir/build" \
        ARCX_DOWNLOAD_RETRIES="2" \
        ARCX_DOWNLOAD_RETRY_DELAY_SEC="0" \
        ARCX_ZLIB_URLS="$urls" \
        ARCX_ZLIB_TARBALL="$extra_tarball" \
        "$PREP" "$mode" --skip-build --only zlib
}

# Case 1: Correct zlib 1.4 archive downloads and passes SHA-256
c1="$TMP/c1"
mkdir -p "$c1/cache" "$c1/src" "$c1/build"
out1="$(run_prep_isolated "$c1" "$BASE_URL/good/zlib-1.4.tar.xz" "--download" "0" 2>&1)"
printf '%s\n' "$out1" | grep -qE "DEP_VERIFIED name=zlib .*source_kind=primary .*hash=$ZLIB_EXP_SHA"
[ -f "$c1/src/zlib-1.4/zlib.h" ]
[ "$(sha256sum "$c1/cache/zlib-1.4.tar.xz" | awk '{print $1}')" = "$ZLIB_EXP_SHA" ]
assert_no_tmp_files "$c1/cache"
echo "DEP_REGRESSION_PASS [good_download_and_sha]"

# Case 2: HTTP 200 HTML error page (12189 bytes) must be rejected and never extracted
c2="$TMP/c2"
mkdir -p "$c2/cache" "$c2/src" "$c2/build"
: > "$SPY_LOG"
set +e
out2="$(run_prep_isolated "$c2" "$BASE_URL/html200/zlib-1.4.tar.xz" "--download" "1" 2>&1)"
rc2=$?
set -e
[ "$rc2" -ne 0 ]
printf '%s\n' "$out2" | grep -q "category=DOWNLOAD_CONTENT_INVALID"
[ ! -e "$c2/cache/zlib-1.4.tar.xz" ]
[ ! -d "$c2/src/zlib-1.4" ]
[ ! -s "$SPY_LOG" ]
assert_no_tmp_files "$c2/cache"
echo "DEP_REGRESSION_PASS [http200_html_error_page_rejected]"

# Case 3: 12 KB incomplete .tar.xz file must be rejected and never extracted
c3="$TMP/c3"
mkdir -p "$c3/cache" "$c3/src" "$c3/build"
: > "$SPY_LOG"
set +e
out3="$(run_prep_isolated "$c3" "$BASE_URL/partial12k/zlib-1.4.tar.xz" "--download" "1" 2>&1)"
rc3=$?
set -e
[ "$rc3" -ne 0 ]
printf '%s\n' "$out3" | grep -q "category=ARCHIVE_INTEGRITY_ERROR"
[ ! -e "$c3/cache/zlib-1.4.tar.xz" ]
[ ! -d "$c3/src/zlib-1.4" ]
[ ! -s "$SPY_LOG" ]
assert_no_tmp_files "$c3/cache"
echo "DEP_REGRESSION_PASS [incomplete_12kb_file_rejected]"

# Case 4: Valid .tar.xz with wrong SHA-256 must be rejected and never extracted
c4="$TMP/c4"
mkdir -p "$c4/cache" "$c4/src" "$c4/build"
: > "$SPY_LOG"
set +e
out4="$(run_prep_isolated "$c4" "$BASE_URL/wronghash/zlib-1.4.tar.xz" "--download" "1" 2>&1)"
rc4=$?
set -e
[ "$rc4" -ne 0 ]
printf '%s\n' "$out4" | grep -q "category=HASH_MISMATCH"
[ ! -e "$c4/cache/zlib-1.4.tar.xz" ]
[ ! -d "$c4/src/zlib-1.4" ]
[ ! -s "$SPY_LOG" ]
assert_no_tmp_files "$c4/cache"
echo "DEP_REGRESSION_PASS [wrong_hash_rejected_before_extract]"

# Case 5a: Retry recovery on same URL (attempt 1 HTTP 200 HTML -> attempt 2 good archive)
c5a="$TMP/c5a"
mkdir -p "$c5a/cache" "$c5a/src" "$c5a/build"
before_req5a="$(req_count)"
out5a="$(run_prep_isolated "$c5a" "$BASE_URL/flaky_html_then_good/zlib-1.4.tar.xz" "--download" "0" 2>&1)"
after_req5a="$(req_count)"
[ "$((after_req5a - before_req5a))" -eq 2 ]
printf '%s\n' "$out5a" | grep -q "category=DOWNLOAD_CONTENT_INVALID"
printf '%s\n' "$out5a" | grep -qE "DEP_VERIFIED name=zlib .*hash=$ZLIB_EXP_SHA"
[ -f "$c5a/src/zlib-1.4/zlib.h" ]
[ "$(sha256sum "$c5a/cache/zlib-1.4.tar.xz" | awk '{print $1}')" = "$ZLIB_EXP_SHA" ]
assert_no_tmp_files "$c5a/cache"
echo "DEP_REGRESSION_PASS [same_url_retry_recovery]"

# Case 5b: Fallback mirror recovery when primary serves bad payload
c5b="$TMP/c5b"
mkdir -p "$c5b/cache" "$c5b/src" "$c5b/build"
before_req5b="$(req_count)"
out5b="$(run_prep_isolated "$c5b" "$BASE_URL/html200/zlib-1.4.tar.xz $BASE_URL/good/zlib-1.4.tar.xz" "--download" "0" 2>&1)"
after_req5b="$(req_count)"
[ "$((after_req5b - before_req5b))" -eq 3 ]
printf '%s\n' "$out5b" | grep -q "DOWNLOAD_FALLBACK_VERIFIED name=zlib source_kind=fallback_mirror"
printf '%s\n' "$out5b" | grep -q "used_url=$BASE_URL/good/zlib-1.4.tar.xz"
printf '%s\n' "$out5b" | grep -q "bytes=1320316"
printf '%s\n' "$out5b" | grep -q "verification=PASS"
[ -f "$c5b/src/zlib-1.4/zlib.h" ]
[ "$(sha256sum "$c5b/cache/zlib-1.4.tar.xz" | awk '{print $1}')" = "$ZLIB_EXP_SHA" ]
assert_no_tmp_files "$c5b/cache"
echo "DEP_REGRESSION_PASS [fallback_mirror_recovery]"

# Case 6: All sources fail (covers HTTP_REQUEST_ERROR, DOWNLOAD_CONTENT_INVALID, ARCHIVE_INTEGRITY_ERROR, HASH_MISMATCH) -> fail closed
c6="$TMP/c6"
mkdir -p "$c6/cache" "$c6/src" "$c6/build"
: > "$SPY_LOG"
set +e
out6="$(run_prep_isolated "$c6" "$BASE_URL/http500/zlib-1.4.tar.xz $BASE_URL/html200/zlib-1.4.tar.xz $BASE_URL/partial12k/zlib-1.4.tar.xz $BASE_URL/wronghash/zlib-1.4.tar.xz" "--download" "1" 2>&1)"
rc6=$?
set -e
[ "$rc6" -ne 0 ]
printf '%s\n' "$out6" | grep -q "category=HTTP_REQUEST_ERROR"
printf '%s\n' "$out6" | grep -q "category=DOWNLOAD_CONTENT_INVALID"
printf '%s\n' "$out6" | grep -q "category=ARCHIVE_INTEGRITY_ERROR"
printf '%s\n' "$out6" | grep -q "category=HASH_MISMATCH"
[ ! -e "$c6/cache/zlib-1.4.tar.xz" ]
[ ! -s "$SPY_LOG" ]
assert_no_tmp_files "$c6/cache"
echo "DEP_REGRESSION_PASS [all_sources_fail_rejected]"

# Case 7: Offline mode must never trigger network access
c7="$TMP/c7"
mkdir -p "$c7/cache" "$c7/src" "$c7/build"
before_req7="$(req_count)"
set +e
out7="$(run_prep_isolated "$c7" "$BASE_URL/good/zlib-1.4.tar.xz" "--offline" "0" 2>&1)"
rc7=$?
set -e
after_req7="$(req_count)"
[ "$rc7" -ne 0 ]
[ "$before_req7" -eq "$after_req7" ]
printf '%s\n' "$out7" | grep -qF -- "--offline mode"
echo "DEP_REGRESSION_PASS [offline_mode_zero_network]"

# Case 8a: Existing valid cache preserved & zero network even in --download mode
c8="$TMP/c8"
mkdir -p "$c8/cache" "$c8/src" "$c8/build"
cp "$GOOD_ZLIB" "$c8/cache/zlib-1.4.tar.xz"
before_req8="$(req_count)"
out8a="$(run_prep_isolated "$c8" "$BASE_URL/http500/zlib-1.4.tar.xz" "--download" "0" 2>&1)"
after_req8="$(req_count)"
[ "$before_req8" -eq "$after_req8" ]
printf '%s\n' "$out8a" | grep -q "source_kind=cache"
[ "$(sha256sum "$c8/cache/zlib-1.4.tar.xz" | awk '{print $1}')" = "$ZLIB_EXP_SHA" ]

# Case 8b: Failed custom tarball must not overwrite existing valid cache
set +e
out8b="$(run_prep_isolated "$c8" "$BASE_URL/http500/zlib-1.4.tar.xz" "--offline" "0" "$TMP/wrong_hash.tar.xz" 2>&1)"
rc8b=$?
set -e
[ "$rc8b" -ne 0 ]
[ "$(sha256sum "$c8/cache/zlib-1.4.tar.xz" | awk '{print $1}')" = "$ZLIB_EXP_SHA" ]

# Case 8c: Existing corrupted cache must not be silently overwritten in --download mode
c8c="$TMP/c8c"
mkdir -p "$c8c/cache" "$c8c/src" "$c8c/build"
printf 'CORRUPTED_CACHE' > "$c8c/cache/zlib-1.4.tar.xz"
corrupt_sha="$(sha256sum "$c8c/cache/zlib-1.4.tar.xz" | awk '{print $1}')"
before_req8c="$(req_count)"
set +e
out8c="$(run_prep_isolated "$c8c" "$BASE_URL/good/zlib-1.4.tar.xz" "--download" "0" 2>&1)"
rc8c=$?
set -e
after_req8c="$(req_count)"
[ "$rc8c" -ne 0 ]
[ "$before_req8c" -eq "$after_req8c" ]
printf '%s\n' "$out8c" | grep -q "Refusing to overwrite corrupted file"
[ "$(sha256sum "$c8c/cache/zlib-1.4.tar.xz" | awk '{print $1}')" = "$corrupt_sha" ]
echo "DEP_REGRESSION_PASS [existing_cache_preserved]"

echo "DEP_REGRESSION_PASS=9/9"
echo "LINUX_DEP_REGRESSION_PASS=9/9"
echo "ARCHIVE_DEP_DOWNLOAD_REGRESSION_TESTS=PASS (9/9 cases)"

if [ "$RUN_LIVE_FALLBACK" = "1" ]; then
    c_live="$TMP/live_gh"
    mkdir -p "$c_live/cache" "$c_live/src" "$c_live/build"
    out_live="$(
        NO_PROXY="127.0.0.1,localhost${NO_PROXY:+,$NO_PROXY}" \
        no_proxy="127.0.0.1,localhost${no_proxy:+,$no_proxy}" \
        ARCX_DEPS_CACHE_DIR="$c_live/cache" \
        ARCX_DEPS_SRC_DIR="$c_live/src" \
        ARCX_DEPS_BUILD_DIR="$c_live/build" \
        ARCX_DOWNLOAD_RETRIES="2" \
        ARCX_DOWNLOAD_RETRY_DELAY_SEC="1" \
        ARCX_ZLIB_URLS="$BASE_URL/http500/zlib-1.4.tar.xz https://github.com/madler/zlib/releases/download/v1.4/zlib-1.4.tar.xz" \
        "$PREP" --download --skip-build --only zlib 2>&1
    )"
    printf '%s\n' "$out_live" | grep -q "DOWNLOAD_FALLBACK_VERIFIED name=zlib source_kind=fallback_mirror"
    printf '%s\n' "$out_live" | grep -q "bytes=1320316"
    printf '%s\n' "$out_live" | grep -q "hash=$ZLIB_EXP_SHA"
    [ -f "$c_live/src/zlib-1.4/zlib.h" ]
    [ "$(sha256sum "$c_live/cache/zlib-1.4.tar.xz" | awk '{print $1}')" = "$ZLIB_EXP_SHA" ]
    echo "LIVE_GITHUB_FALLBACK_TEST=PASS"
fi
