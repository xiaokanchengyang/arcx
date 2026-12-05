#!/usr/bin/env bash
set -euo pipefail

CC_BIN="${1:-gcc}"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPORT_DIR="$(cd "$SCRIPT_DIR/../reports" && pwd)"
BUILD_DIR="$SCRIPT_DIR/build/$CC_BIN"
CANARY_BIN="$SCRIPT_DIR/canary_bin"
CASE_DIR="$SCRIPT_DIR/case_logs/$CC_BIN"

if [ "$CC_BIN" = "gcc" ]; then
    LOG_FILE="$REPORT_DIR/p0_04_external_fallback.log"
else
    LOG_FILE="$REPORT_DIR/p0_04_external_fallback_${CC_BIN}.log"
fi

mkdir -p "$REPORT_DIR" "$BUILD_DIR" "$CANARY_BIN" "$CASE_DIR"
rm -rf "$CASE_DIR"/* "$CANARY_BIN"/*

# Create harmless canary scripts
for tool in gzip zstd xz bzip2 lz4 lzop lrzip grzip compress; do
    cat > "$CANARY_BIN/$tool" <<'EOF'
#!/bin/sh
if [ -n "${ARCX_CANARY_HIT_FILE:-}" ]; then
    echo "CANARY_EXECUTED tool=${0##*/} args=$*" >> "$ARCX_CANARY_HIT_FILE"
fi
exit 1
EOF
    chmod +x "$CANARY_BIN/$tool"
done

echo "=== Building P0-04 (CMake + Ninja + CC=$CC_BIN) ===" | tee "$LOG_FILE"
rm -rf "$BUILD_DIR"
CC="$CC_BIN" cmake -S "$SCRIPT_DIR" -B "$BUILD_DIR" -G Ninja 2>&1 | tee -a "$LOG_FILE"
cmake --build "$BUILD_DIR" 2>&1 | tee -a "$LOG_FILE"

BIN="$BUILD_DIR/p0_04_external_fallback"
HARD_FAILURES=0

run_isolated_case() {
    local suite="$1"
    local path_label="$2"
    local path_val="$3"
    local case_name="$4"
    local expect_zero_proc="$5"

    local tag="${suite}_${path_label}_${case_name}"
    local trace_file="$CASE_DIR/${tag}.strace"
    local out_file="$CASE_DIR/${tag}.out"
    local hit_file="$CASE_DIR/${tag}.canary"

    rm -f "$trace_file" "$out_file" "$hit_file"

    set +e
    strace -f -e trace=execve,clone,clone3,vfork,fork -e signal=SIGPIPE -o "$trace_file" \
        env -i PATH="$path_val" ARCX_CANARY_HIT_FILE="$hit_file" "$BIN" "$case_name" >"$out_file" 2>&1
    local rc=$?
    set -e

    local sig_info="none"
    if [ "$rc" -ge 128 ]; then
        sig_info="signal_$((rc - 128))"
    fi

    local sigpipe_cnt
    sigpipe_cnt=$(grep -c "SIGPIPE" "$trace_file" || true)
    # Count execve calls excluding the initial env and target test binary itself
    local ext_exec_cnt
    ext_exec_cnt=$(grep "execve(" "$trace_file" | grep -v "\"/usr/bin/env\"" | grep -v "\"$BIN\"" | wc -l || true)
    local fork_cnt
    fork_cnt=$(grep -cE "\b(clone|clone3|vfork|fork)\(" "$trace_file" || true)
    local canary_cnt=0
    if [ -f "$hit_file" ]; then
        canary_cnt=$(wc -l < "$hit_file")
    fi

    local verdict="OBSERVED"
    if [ "$expect_zero_proc" = "yes" ]; then
        if [ "$rc" -eq 0 ] && [ "$sigpipe_cnt" -eq 0 ] && [ "$ext_exec_cnt" -eq 0 ] && [ "$fork_cnt" -eq 0 ] && [ "$canary_cnt" -eq 0 ]; then
            verdict="PASS"
        else
            verdict="FAIL"
            HARD_FAILURES=$((HARD_FAILURES + 1))
        fi
    else
        # Control case demonstrating unguarded external fallback hazard
        if [ "$rc" -ge 128 ]; then
            verdict="HAZARD_CRASH(${sig_info})"
        elif [ "$ext_exec_cnt" -gt 0 ] || [ "$fork_cnt" -gt 0 ]; then
            verdict="HAZARD_SPAWN"
        else
            verdict="NO_SPAWN"
        fi
    fi

    printf "%-44s | rc=%-3d | sig=%-10s | sigpipe=%-2d | fork/clone=%-2d | ext_exec=%-2d | canary=%-2d | %s\n" \
        "$tag" "$rc" "$sig_info" "$sigpipe_cnt" "$fork_cnt" "$ext_exec_cnt" "$canary_cnt" "$verdict" \
        | tee -a "$LOG_FILE"
    sed 's/^/    out: /' "$out_file" | tee -a "$LOG_FILE"
    if [ "$canary_cnt" -gt 0 ]; then
        sed 's/^/    hit: /' "$hit_file" | tee -a "$LOG_FILE"
    fi
    if [ "$ext_exec_cnt" -gt 0 ] || [ "$sigpipe_cnt" -gt 0 ]; then
        grep -E "execve\(|vfork\(|clone|fork|SIGPIPE" "$trace_file" | grep -v "\"/usr/bin/env\"" | grep -v "\"$BIN\"" | sed 's/^/    strace: /' | tee -a "$LOG_FILE" || true
    fi
}

echo "" | tee -a "$LOG_FILE"
echo "=== Suite 1: Guarded Native Filters & Builtins (Normal / Empty / Canary PATH) ===" | tee -a "$LOG_FILE"
for plabel in normal empty canary; do
    if [ "$plabel" = "normal" ]; then pval="$PATH"
    elif [ "$plabel" = "empty" ]; then pval=""
    else pval="$CANARY_BIN"
    fi
    for cname in native_gzip native_zstd native_xz native_bzip2 native_lz4 builtin_compress builtin_b64; do
        run_isolated_case "guarded" "$plabel" "$pval" "$cname" "yes"
    done
done

echo "" | tee -a "$LOG_FILE"
echo "=== Suite 2: Double-Lock Abort on Unlinked Filters (Canary PATH) ===" | tee -a "$LOG_FILE"
for cname in double_lock_lzop double_lock_lrzip double_lock_grzip; do
    run_isolated_case "doublelock" "canary" "$CANARY_BIN" "$cname" "yes"
done

echo "" | tee -a "$LOG_FILE"
echo "=== Suite 3: Unguarded Control Cases (Proving External Fallback & SIGPIPE Hazard) ===" | tee -a "$LOG_FILE"
for plabel in empty canary; do
    if [ "$plabel" = "empty" ]; then pval=""
    else pval="$CANARY_BIN"
    fi
    for cname in unguarded_write_lzop unguarded_write_lrzip unguarded_write_grzip unguarded_read_lzop unguarded_read_lrzip unguarded_read_grzip; do
        run_isolated_case "control" "$plabel" "$pval" "$cname" "no"
    done
done

echo "" | tee -a "$LOG_FILE"
echo "=== Guarded Suite Hard Failures ($CC_BIN): $HARD_FAILURES ===" | tee -a "$LOG_FILE"
if [ "$HARD_FAILURES" -ne 0 ]; then
    exit 1
fi
