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
LICENSE_DIR="${ARCX_DEPS_LICENSE_DIR:-$ROOT/third_party/licenses}"
BZIP2_CMAKE="$ROOT/scripts/cmake/bzip2_1.0.8_CMakeLists.txt"

MODE="offline"
TOOLCHAIN="linux-gcc"
BUILD_TYPE="Release"
ENABLE_BZIP2="ON"
SKIP_BUILD=0
FAIL_ON_SRC_MISMATCH=0
FORCE_REBUILD="${ARCX_FORCE_REBUILD:-0}"
ONLY_DEPS=""
DOWNLOAD_RETRIES="${ARCX_DOWNLOAD_RETRIES:-2}"
DOWNLOAD_RETRY_DELAY="${ARCX_DOWNLOAD_RETRY_DELAY_SEC:-1}"

usage() {
    cat <<'EOF'
Usage: prepare_archive_deps.sh [OPTIONS]
  --offline               Use pre-staged cache / tarball env vars only (default; zero network)
  --download              Explicitly fetch missing official tarballs, then verify before extract
  --toolchain NAME        linux-gcc (default) | linux-clang
  --build-type TYPE       Release (default) | Debug | RelWithDebInfo
  --enable-bzip2 ON|OFF   Include bzip2 1.0.8 static build (default: ON)
  --only LIST             Limit processing to comma/space-separated dep names (with --skip-build)
  --skip-build            Only verify and extract sources; do not configure/compile
  --force-rebuild         Always recompile staged prefix even when provenance/SHA-256 already match
  --fail-on-src-mismatch  Fail instead of cleanly re-extracting if extracted source tree mismatches manifest
EOF
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --offline) MODE="offline" ;;
        --download) MODE="download" ;;
        --toolchain) shift; TOOLCHAIN="${1:?missing value for --toolchain}" ;;
        --build-type) shift; BUILD_TYPE="${1:?missing value for --build-type}" ;;
        --enable-bzip2) shift; ENABLE_BZIP2="${1:?missing value for --enable-bzip2}" ;;
        --only) shift; ONLY_DEPS="${ONLY_DEPS:+$ONLY_DEPS,}${1:?missing value for --only}" ;;
        --skip-build) SKIP_BUILD=1 ;;
        --force-rebuild) FORCE_REBUILD=1 ;;
        --fail-on-src-mismatch) FAIL_ON_SRC_MISMATCH=1 ;;
        -h|--help) usage; exit 0 ;;
        *) echo "ERROR: Unknown argument '$1'" >&2; usage >&2; exit 2 ;;
    esac
    shift
done

if ! [[ "$DOWNLOAD_RETRIES" =~ ^[0-9]+$ ]] || [ "$DOWNLOAD_RETRIES" -lt 1 ] || [ "$DOWNLOAD_RETRIES" -gt 5 ]; then
    echo "ERROR: ARCX_DOWNLOAD_RETRIES must be an integer between 1 and 5 (got '$DOWNLOAD_RETRIES')" >&2
    exit 2
fi
if ! [[ "$DOWNLOAD_RETRY_DELAY" =~ ^[0-9]+$ ]] || [ "$DOWNLOAD_RETRY_DELAY" -lt 0 ] || [ "$DOWNLOAD_RETRY_DELAY" -gt 10 ]; then
    echo "ERROR: ARCX_DOWNLOAD_RETRY_DELAY_SEC must be an integer between 0 and 10 (got '$DOWNLOAD_RETRY_DELAY')" >&2
    exit 2
fi

if [ -n "$ONLY_DEPS" ] && [ "$SKIP_BUILD" -ne 1 ]; then
    echo "ERROR: --only requires --skip-build so partial staged builds cannot occur." >&2
    exit 2
fi

should_process_dep() {
    local name="$1"
    if [ -z "$ONLY_DEPS" ]; then
        return 0
    fi
    local normalized=",$(printf '%s' "$ONLY_DEPS" | tr ' ;' ',,'),"
    [[ "$normalized" == *",$name,"* ]]
}

ACTIVE_TMP_FILES=()
cleanup_active_tmp() {
    local f
    for f in "${ACTIVE_TMP_FILES[@]:-}"; do
        if [ -n "$f" ]; then
            rm -f "$f" || true
        fi
    done
    return 0
}
trap cleanup_active_tmp EXIT INT TERM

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

# Verify complete extracted source tree per-file SHA-256 manifest or generate it cleanly.
# Prints "<manifest_sha256> <file_count>" on stdout if clean/generated.
verify_or_generate_src_manifest() {
    local mode="$1"
    local dep_name="$2"
    local out_dir="$3"
    local wrapper_file="${4:-}"
    python3 - "$mode" "$dep_name" "$out_dir" "$wrapper_file" <<'PY'
import hashlib, pathlib, sys

mode, dep_name, out_dir_s, wrapper_s = sys.argv[1:5]
root = pathlib.Path(out_dir_s)
manifest_path = root / ".arcx_src_manifest.sha256"
meta_names = {".arcx_src_hash", ".arcx_src_manifest.sha256"}

def scan_files():
    items = {}
    wrapper_present = False
    for p in root.rglob("*"):
        if p.is_symlink() or not p.is_file():
            continue
        rel = p.relative_to(root).as_posix()
        if rel in meta_names:
            continue
        if dep_name == "bzip2" and rel == "CMakeLists.txt":
            wrapper_present = True
            continue
        h = hashlib.sha256(p.read_bytes()).hexdigest()
        items[rel] = h
    return items, wrapper_present

if mode == "generate":
    items, wrapper_present = scan_files()
    if wrapper_present:
        raise SystemExit(f"ERROR: [{dep_name}] Unexpected CMakeLists.txt inside fresh upstream extract")
    lines = [f"{items[k]}  {k}\n" for k in sorted(items.keys())]
    manifest_bytes = "".join(lines).encode("utf-8")
    manifest_path.write_bytes(manifest_bytes)
    m_hash = hashlib.sha256(manifest_bytes).hexdigest()
    print(f"{m_hash} {len(items)}")
elif mode == "verify":
    if not manifest_path.is_file():
        raise SystemExit("missing .arcx_src_manifest.sha256")
    raw_lines = manifest_path.read_text(encoding="utf-8").splitlines()
    expected = {}
    for line in raw_lines:
        if not line.strip():
            continue
        parts = line.split("  ", 1)
        if len(parts) != 2 or len(parts[0]) != 64:
            raise SystemExit(f"malformed manifest line: {line}")
        expected[parts[1]] = parts[0]
    actual, wrapper_present = scan_files()
    if wrapper_present and dep_name == "bzip2":
        if not wrapper_s or not pathlib.Path(wrapper_s).is_file():
            raise SystemExit("missing reference bzip2 wrapper CMakeLists.txt")
        got_w = hashlib.sha256((root / "CMakeLists.txt").read_bytes()).hexdigest()
        exp_w = hashlib.sha256(pathlib.Path(wrapper_s).read_bytes()).hexdigest()
        if got_w != exp_w:
            raise SystemExit(f"tampered bzip2/CMakeLists.txt (got={got_w}, exp={exp_w})")
    missing = sorted(set(expected.keys()) - set(actual.keys()))
    if missing:
        raise SystemExit(f"missing {len(missing)} upstream file(s), first={missing[0]}")
    extra = sorted(set(actual.keys()) - set(expected.keys()))
    if extra:
        raise SystemExit(f"unexpected {len(extra)} extra file(s), first={extra[0]}")
    modified = [k for k in sorted(expected.keys()) if actual[k] != expected[k]]
    if modified:
        raise SystemExit(f"modified file: {modified[0]} (total {len(modified)})")
    m_hash = hashlib.sha256(manifest_path.read_bytes()).hexdigest()
    print(f"{m_hash} {len(actual)}")
else:
    raise SystemExit(f"unknown mode {mode}")
PY
}

PROV_META_JSON="$TOOL_BUILD_DIR/.arcx_dep_inputs.json"
python3 - <<'PY' "$PROV_META_JSON"
import json, sys
open(sys.argv[1], "w", encoding="utf-8").write("{}\n")
PY

record_dep_input() {
    local name="$1" ver="$2" url="$3" fname="$4" algo="$5" exp_h="$6" act_h="$7" src_dir="$8" man_h="$9" man_cnt="${10}" lic_id="${11}" lic_file="${12}"
    local src_kind="${13:-cache}" used_url="${14:-$url}" eff_url="${15:-$used_url}" dl_bytes="${16:-0}" http_st="${17:-none}"
    python3 - <<'PY' "$PROV_META_JSON" "$ROOT" "$name" "$ver" "$url" "$fname" "$algo" "$exp_h" "$act_h" "$src_dir" "$man_h" "$man_cnt" "$lic_id" "$lic_file" "$src_kind" "$used_url" "$eff_url" "$dl_bytes" "$http_st"
import json, pathlib, sys
meta_p, root_s, name, ver, url, fname, algo, exp_h, act_h, src_s, man_h, man_cnt, lic_id, lic_s, src_kind, used_url, eff_url, dl_bytes, http_st = sys.argv[1:20]
root = pathlib.Path(root_s).resolve()
def rel_or_norm(p_s):
    p = pathlib.Path(p_s).resolve()
    try:
        return p.relative_to(root).as_posix()
    except ValueError:
        return p.as_posix()
data = json.loads(pathlib.Path(meta_p).read_text(encoding="utf-8"))
data[name] = {
    "name": name,
    "version": ver,
    "official_download_url": url,
    "verified_source_url": used_url,
    "effective_download_url": eff_url,
    "source_kind": src_kind,
    "tarball_bytes": int(dl_bytes),
    "http_status": http_st,
    "filename": fname,
    "hash_algorithm": algo.upper(),
    "expected_hash": exp_h,
    "actual_hash": act_h,
    "source_dir": rel_or_norm(src_s),
    "source_manifest_hash": man_h,
    "source_file_count": int(man_cnt),
    "license_identifier": lic_id,
    "license_file": rel_or_norm(lic_s),
}
pathlib.Path(meta_p).write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
PY
}

validate_http_and_payload() {
    local fname="$1" tmp_dl="$2" hdr_file="$3" http_status="$4" content_type="$5" bytes_dl="$6"
    python3 - "$fname" "$tmp_dl" "$hdr_file" "$http_status" "$content_type" "$bytes_dl" <<'PY'
import pathlib, re, sys

fname, tmp_s, hdr_s, status_s, ctype_s, bytes_s = sys.argv[1:7]

def fail(cat, msg):
    print(f"{cat}|{msg}")
    raise SystemExit(1)

try:
    status = int(status_s)
except ValueError:
    status = 0

if status < 200 or status >= 400:
    fail("HTTP_REQUEST_ERROR", f"unexpected HTTP status {status_s}")

p = pathlib.Path(tmp_s)
if not p.is_file():
    fail("DOWNLOAD_CONTENT_INVALID", "downloaded temp file missing")

actual_bytes = p.stat().st_size
if actual_bytes <= 0:
    fail("DOWNLOAD_CONTENT_INVALID", "empty downloaded payload (0 bytes)")

try:
    reported_bytes = int(bytes_s)
except ValueError:
    reported_bytes = actual_bytes
if reported_bytes != actual_bytes:
    fail("DOWNLOAD_CONTENT_INVALID", f"byte count mismatch (curl={reported_bytes}, file={actual_bytes})")

# Parse Content-Length from the final HTTP response header block across redirects
content_length = None
if hdr_s and pathlib.Path(hdr_s).is_file():
    raw_hdr = pathlib.Path(hdr_s).read_bytes().decode("latin-1", errors="replace")
    blocks = re.split(r"\r?\n\r?\n", raw_hdr.strip())
    if blocks:
        for line in blocks[-1].splitlines():
            m = re.match(r"^\s*Content-Length\s*:\s*([0-9]+)\s*$", line, re.IGNORECASE)
            if m:
                content_length = int(m.group(1))
            elif re.match(r"^\s*Content-Length\s*:", line, re.IGNORECASE):
                fail("DOWNLOAD_CONTENT_INVALID", f"malformed Content-Length header: {line.strip()}")

if content_length is not None and content_length != actual_bytes:
    fail("DOWNLOAD_CONTENT_INVALID", f"Content-Length mismatch (header={content_length}, downloaded={actual_bytes})")

ctype_norm = ctype_s.split(";", 1)[0].strip().lower()
bad_ctypes = (
    "text/html",
    "application/xhtml+xml",
    "text/plain",
    "application/json",
    "text/xml",
    "application/xml",
)
if ctype_norm in bad_ctypes or ctype_norm.startswith("text/"):
    fail("DOWNLOAD_CONTENT_INVALID", f"rejected non-archive Content-Type '{ctype_s}'")

with p.open("rb") as fh:
    head = fh.read(512)
    if actual_bytes >= 2:
        fh.seek(actual_bytes - 2)
        tail2 = fh.read(2)
    else:
        tail2 = b""

head_lower = head.lstrip().lower()
for prefix in (b"<!doctype", b"<html", b"<head", b"<body", b"<?xml", b"{"):
    if head_lower.startswith(prefix):
        fail("DOWNLOAD_CONTENT_INVALID", f"payload starts with text/markup signature {prefix!r}")

if fname.endswith(".tar.xz"):
    if actual_bytes < 32:
        fail("ARCHIVE_INTEGRITY_ERROR", f"truncated .tar.xz payload ({actual_bytes} bytes < 32)")
    if not head.startswith(b"\xfd7zXZ\x00"):
        fail("ARCHIVE_INTEGRITY_ERROR", f"invalid .tar.xz header magic (got {head[:6].hex()})")
    if tail2 != b"YZ":
        fail("ARCHIVE_INTEGRITY_ERROR", f"truncated or invalid .tar.xz footer magic (got {tail2.hex()})")
elif fname.endswith(".tar.gz"):
    if actual_bytes < 20:
        fail("ARCHIVE_INTEGRITY_ERROR", f"truncated .tar.gz payload ({actual_bytes} bytes < 20)")
    if len(head) < 3 or head[:2] != b"\x1f\x8b" or head[2] != 0x08:
        fail("ARCHIVE_INTEGRITY_ERROR", f"invalid .tar.gz header magic (got {head[:3].hex()})")

print(f"CONTENT_OK|cl={content_length if content_length is not None else 'none'}|bytes={actual_bytes}")
PY
}

download_single_attempt() {
    local name="$1" fname="$2" cand_url="$3" algo="$4" exp_hash="$5" tmp_dl="$6" hdr_file="$7"
    local curl_rc=0 curl_meta="" http_code="000" eff_url="$cand_url" ctype="unknown" dl_bytes="0"

    if command -v curl >/dev/null 2>&1; then
        set +e
        curl_meta="$(curl -sSL --connect-timeout 25 --max-time 300 -D "$hdr_file" -o "$tmp_dl" -w '%{http_code}|%{url_effective}|%{content_type}|%{size_download}' "$cand_url" 2>&1)"
        curl_rc=$?
        set -e
        if [ "$curl_rc" -ne 0 ]; then
            echo "DOWNLOAD_REJECTED name=$name category=HTTP_REQUEST_ERROR url=$cand_url effective_url=$eff_url http_status=000 content_type=none bytes=0 reason='curl_exit_${curl_rc}'"
            return 1
        fi
        IFS='|' read -r http_code eff_url ctype dl_bytes <<< "$curl_meta"
    elif command -v wget >/dev/null 2>&1; then
        set +e
        wget -q -S -O "$tmp_dl" "$cand_url" 2>"$hdr_file"
        curl_rc=$?
        set -e
        if [ "$curl_rc" -ne 0 ]; then
            echo "DOWNLOAD_REJECTED name=$name category=HTTP_REQUEST_ERROR url=$cand_url effective_url=$eff_url http_status=000 content_type=none bytes=0 reason='wget_exit_${curl_rc}'"
            return 1
        fi
        http_code="$(awk '/^  HTTP\//{c=$2} END{print (c==""?"200":c)}' "$hdr_file")"
        ctype="$(awk 'BEGIN{IGNORECASE=1} /^  Content-Type:/{sub(/^[^:]+:[ \t]*/,""); c=$0} END{gsub(/\r/,"",c); print (c==""?"unknown":c)}' "$hdr_file")"
        dl_bytes="$(wc -c < "$tmp_dl" | tr -d ' ')"
    else
        echo "ERROR: Need curl or wget for --download mode." >&2
        exit 1
    fi

    local val_out="" val_rc=0
    set +e
    val_out="$(validate_http_and_payload "$fname" "$tmp_dl" "$hdr_file" "$http_code" "$ctype" "$dl_bytes")"
    val_rc=$?
    set -e
    if [ "$val_rc" -ne 0 ]; then
        local rej_cat="${val_out%%|*}"
        local rej_msg="${val_out#*|}"
        echo "DOWNLOAD_REJECTED name=$name category=$rej_cat url=$cand_url effective_url=$eff_url http_status=$http_code content_type='$ctype' bytes=$dl_bytes reason='$rej_msg'"
        return 1
    fi

    if [[ "$fname" == *.tar.xz ]] && command -v xz >/dev/null 2>&1; then
        if ! xz -t "$tmp_dl" >/dev/null 2>&1; then
            echo "DOWNLOAD_REJECTED name=$name category=ARCHIVE_INTEGRITY_ERROR url=$cand_url effective_url=$eff_url http_status=$http_code content_type='$ctype' bytes=$dl_bytes reason='xz -t container integrity test failed'"
            return 1
        fi
    elif [[ "$fname" == *.tar.gz ]] && command -v gzip >/dev/null 2>&1; then
        if ! gzip -t "$tmp_dl" >/dev/null 2>&1; then
            echo "DOWNLOAD_REJECTED name=$name category=ARCHIVE_INTEGRITY_ERROR url=$cand_url effective_url=$eff_url http_status=$http_code content_type='$ctype' bytes=$dl_bytes reason='gzip -t container integrity test failed'"
            return 1
        fi
    fi

    local act_hash=""
    act_hash="$(compute_hash "$algo" "$tmp_dl")"
    if [ "$act_hash" != "$exp_hash" ]; then
        echo "DOWNLOAD_REJECTED name=$name category=HASH_MISMATCH url=$cand_url effective_url=$eff_url http_status=$http_code content_type='$ctype' bytes=$dl_bytes actual_${algo}=$act_hash expected_${algo}=$exp_hash reason='cryptographic digest mismatch'"
        return 1
    fi

    echo "DOWNLOAD_RESPONSE name=$name url=$cand_url effective_url=$eff_url http_status=$http_code content_type='$ctype' bytes=$dl_bytes ${algo}=$act_hash verification=PASS"
    LAST_DL_BYTES="$dl_bytes"
    LAST_DL_HTTP="$http_code"
    LAST_DL_EFF_URL="$eff_url"
    LAST_DL_USED_URL="$cand_url"
    LAST_DL_HASH="$act_hash"
    return 0
}

# Arguments: name ver fname url fallback_urls_csv algo exp_hash custom_path sub_dir check_rel lic_id lic_src_rel lic_dst_name
fetch_and_verify() {
    local name="$1"
    local ver="$2"
    local fname="$3"
    local url="$4"
    local fallback_urls="$5"
    local algo="$6"
    local exp_hash="$7"
    local custom_path="$8"
    local sub_dir="$9"
    local check_rel="${10}"
    local lic_id="${11}"
    local lic_src_rel="${12}"
    local lic_dst_name="${13}"

    if ! should_process_dep "$name"; then
        return 0
    fi

    local target_tar="$CACHE_DIR/$fname"
    local actual_tar_hash=""
    local src_kind="cache"
    local used_url="$url"
    local eff_url="$url"
    local dl_bytes="0"
    local http_status="none"

    if [ -n "$custom_path" ]; then
        if [ ! -f "$custom_path" ]; then
            echo "ERROR: [$name] Provided tarball path does not exist: $custom_path" >&2
            exit 1
        fi
        actual_tar_hash="$(compute_hash "$algo" "$custom_path")"
        if [ "$actual_tar_hash" != "$exp_hash" ]; then
            echo "ERROR: [$name] Hash mismatch for user-supplied tarball '$custom_path' ($algo=$actual_tar_hash, expected=$exp_hash). Refusing to overwrite or proceed." >&2
            exit 1
        fi
        cp "$custom_path" "$target_tar"
        src_kind="custom_tarball"
        used_url="$custom_path"
        eff_url="$custom_path"
        dl_bytes="$(wc -c < "$target_tar" | tr -d ' ')"
    elif [ -f "$target_tar" ]; then
        actual_tar_hash="$(compute_hash "$algo" "$target_tar")"
        if [ "$actual_tar_hash" != "$exp_hash" ]; then
            echo "ERROR: [$name] Hash mismatch for existing cached tarball '$target_tar' ($algo=$actual_tar_hash, expected=$exp_hash). Refusing to overwrite corrupted file." >&2
            exit 1
        fi
        src_kind="cache"
        used_url="$target_tar"
        eff_url="$target_tar"
        dl_bytes="$(wc -c < "$target_tar" | tr -d ' ')"
    else
        if [ "$MODE" != "download" ]; then
            echo "ERROR: [$name] Missing '$target_tar' in --offline mode. Re-run with --download or supply pre-verified archive." >&2
            exit 1
        fi

        local dep_upper="${name^^}"
        local override_var="ARCX_${dep_upper}_URLS"
        local override_urls="${!override_var:-}"
        local -a candidates=()
        if [ -n "$override_urls" ]; then
            local tok
            for tok in $(printf '%s' "$override_urls" | tr ',;' '  '); do
                [ -n "$tok" ] && candidates+=("$tok")
            done
        else
            candidates+=("$url")
            if [ -n "$fallback_urls" ]; then
                local ftok
                for ftok in $(printf '%s' "$fallback_urls" | tr ',;' '  '); do
                    [ -n "$ftok" ] && candidates+=("$ftok")
                done
            fi
        fi

        if [ "${#candidates[@]}" -eq 0 ]; then
            echo "ERROR: [$name] No candidate download URLs configured." >&2
            exit 1
        fi

        local tmp_dl="$target_tar.tmp.$$"
        local hdr_file="$target_tar.hdr.$$"
        ACTIVE_TMP_FILES+=("$tmp_dl" "$hdr_file")
        rm -f "$tmp_dl" "$hdr_file"

        local downloaded_ok=0
        local src_idx=0
        local cand=""
        for cand in "${candidates[@]}"; do
            local attempt=1
            while [ "$attempt" -le "$DOWNLOAD_RETRIES" ]; do
                rm -f "$tmp_dl" "$hdr_file"
                echo "DOWNLOAD_ATTEMPT name=$name version=$ver source_index=$src_idx url=$cand attempt=$attempt/$DOWNLOAD_RETRIES"
                LAST_DL_BYTES="0"
                LAST_DL_HTTP="000"
                LAST_DL_EFF_URL="$cand"
                LAST_DL_USED_URL="$cand"
                LAST_DL_HASH=""
                if download_single_attempt "$name" "$fname" "$cand" "$algo" "$exp_hash" "$tmp_dl" "$hdr_file"; then
                    actual_tar_hash="$LAST_DL_HASH"
                    dl_bytes="$LAST_DL_BYTES"
                    http_status="$LAST_DL_HTTP"
                    used_url="$LAST_DL_USED_URL"
                    eff_url="$LAST_DL_EFF_URL"
                    if [ "$src_idx" -eq 0 ]; then
                        src_kind="primary"
                    else
                        src_kind="fallback_mirror"
                        echo "DOWNLOAD_FALLBACK_VERIFIED name=$name source_kind=fallback_mirror primary_url=${candidates[0]} used_url=$used_url effective_url=$eff_url bytes=$dl_bytes ${algo}=$actual_tar_hash verification=PASS"
                    fi
                    downloaded_ok=1
                    break
                fi
                rm -f "$tmp_dl" "$hdr_file"
                if [ "$attempt" -lt "$DOWNLOAD_RETRIES" ] && [ "$DOWNLOAD_RETRY_DELAY" -gt 0 ]; then
                    sleep "$DOWNLOAD_RETRY_DELAY"
                fi
                attempt=$((attempt + 1))
            done
            if [ "$downloaded_ok" -eq 1 ]; then
                break
            fi
            src_idx=$((src_idx + 1))
        done

        if [ "$downloaded_ok" -ne 1 ]; then
            rm -f "$tmp_dl" "$hdr_file"
            echo "ERROR: [$name] All download attempts (${#candidates[@]} source(s) x $DOWNLOAD_RETRIES attempt(s)) FAILED validation against $algo=$exp_hash. Aborted before extraction." >&2
            exit 1
        fi

        rm -f "$hdr_file"
        mv "$tmp_dl" "$target_tar"
    fi

    echo "DEP_VERIFIED name=$name version=$ver source_kind=$src_kind url=$used_url effective_url=$eff_url bytes=$dl_bytes algo=${algo^^} hash=$actual_tar_hash cache=$target_tar"

    local out_dir="$SRC_BASE/$sub_dir"
    local stamp_file="$out_dir/.arcx_src_hash"
    local src_verified=0
    local man_info=""

    if [ -d "$out_dir" ]; then
        local err_reason=""
        if [ ! -f "$stamp_file" ] || [ "$(cat "$stamp_file" 2>/dev/null || true)" != "${algo}:${exp_hash}" ]; then
            err_reason="tarball stamp mismatch or missing"
        elif [ ! -f "$out_dir/$check_rel" ]; then
            err_reason="missing expected source marker '$check_rel'"
        else
            set +e
            man_info="$(verify_or_generate_src_manifest "verify" "$name" "$out_dir" "$BZIP2_CMAKE" 2>&1)"
            local vrc=$?
            set -e
            if [ "$vrc" -eq 0 ]; then
                src_verified=1
            else
                err_reason="$man_info"
            fi
        fi

        if [ "$src_verified" -eq 0 ]; then
            if [ "$FAIL_ON_SRC_MISMATCH" -eq 1 ]; then
                echo "ERROR: [$name] SOURCE_INTEGRITY_MISMATCH: $err_reason" >&2
                exit 1
            fi
            echo "SOURCE_INTEGRITY_MISMATCH [$name]: $err_reason -> wiping dirty tree and re-extracting cleanly from verified tarball"
            rm -rf "$out_dir"
        fi
    fi

    if [ "$src_verified" -eq 0 ]; then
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
        man_info="$(verify_or_generate_src_manifest "generate" "$name" "$out_dir" "$BZIP2_CMAKE")"
        echo "SOURCE_EXTRACTED_AND_HASHED name=$name files=${man_info#* } manifest_sha256=${man_info%% *}"
    fi

    local man_sha="${man_info%% *}"
    local man_cnt="${man_info#* }"
    echo "SRC_MANIFEST_VERIFIED name=$name files=$man_cnt sha256=$man_sha"

    cp "$out_dir/$lic_src_rel" "$LICENSE_DIR/${lic_dst_name}.tmp.$$" && mv -f "$LICENSE_DIR/${lic_dst_name}.tmp.$$" "$LICENSE_DIR/$lic_dst_name"
    record_dep_input "$name" "$ver" "$url" "$fname" "$algo" "$exp_hash" "$actual_tar_hash" "$out_dir" "$man_sha" "$man_cnt" "$lic_id" "$LICENSE_DIR/$lic_dst_name" "$src_kind" "$used_url" "$eff_url" "$dl_bytes" "$http_status"
}

ZLIB_VER="1.4"
ZLIB_URL="https://zlib.net/zlib-1.4.tar.xz"
ZLIB_FALLBACK_URLS="https://github.com/madler/zlib/releases/download/v1.4/zlib-1.4.tar.xz"
ZLIB_SHA256="4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c"

ZSTD_VER="1.5.7"
ZSTD_URL="https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz"
ZSTD_FALLBACK_URLS=""
ZSTD_SHA256="eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3"

XZ_VER="5.8.5"
XZ_URL="https://github.com/tukaani-project/xz/releases/download/v5.8.5/xz-5.8.5.tar.xz"
XZ_FALLBACK_URLS=""
XZ_SHA256="753b33d20371fc0765e202763ef7771000b255fcb0b73951cf8c2baa86be47d2"

LZ4_VER="1.10.0"
LZ4_URL="https://github.com/lz4/lz4/releases/download/v1.10.0/lz4-1.10.0.tar.gz"
LZ4_FALLBACK_URLS=""
LZ4_SHA256="537512904744b35e232912055ccf8ec66d768639ff3abe5788d90d792ec5f48b"

BZ2_VER="1.0.8"
BZ2_URL="https://sourceware.org/pub/bzip2/bzip2-1.0.8.tar.gz"
BZ2_FALLBACK_URLS=""
BZ2_SHA512="083f5e675d73f3233c7930ebe20425a533feedeaaa9d8cc86831312a6581cefbe6ed0d08d2fa89be81082f2a5abdabca8b3c080bf97218a1bd59dc118a30b9f3"

LA_VER="3.8.11"
LA_URL="https://github.com/libarchive/libarchive/releases/download/v3.8.11/libarchive-3.8.11.tar.xz"
LA_FALLBACK_URLS=""
LA_SHA256="a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2"

fetch_and_verify "zlib"       "$ZLIB_VER" "zlib-$ZLIB_VER.tar.xz"     "$ZLIB_URL" "$ZLIB_FALLBACK_URLS" "sha256" "$ZLIB_SHA256" "${ARCX_ZLIB_TARBALL:-}"       "zlib-$ZLIB_VER"       "zlib.h"                  "Zlib"         "LICENSE"     "zlib-$ZLIB_VER-LICENSE"
fetch_and_verify "zstd"       "$ZSTD_VER" "zstd-$ZSTD_VER.tar.gz"     "$ZSTD_URL" "$ZSTD_FALLBACK_URLS" "sha256" "$ZSTD_SHA256" "${ARCX_ZSTD_TARBALL:-}"       "zstd-$ZSTD_VER"       "lib/zstd.h"              "BSD-3-Clause" "LICENSE"     "zstd-$ZSTD_VER-LICENSE"
fetch_and_verify "xz"         "$XZ_VER"   "xz-$XZ_VER.tar.xz"         "$XZ_URL"   "$XZ_FALLBACK_URLS"   "sha256" "$XZ_SHA256"   "${ARCX_XZ_TARBALL:-}"         "xz-$XZ_VER"           "src/liblzma/api/lzma.h"  "0BSD"         "COPYING"     "xz-$XZ_VER-COPYING"
if should_process_dep "xz" && [ -f "$SRC_BASE/xz-$XZ_VER/COPYING.0BSD" ]; then
    cp "$SRC_BASE/xz-$XZ_VER/COPYING.0BSD" "$LICENSE_DIR/xz-$XZ_VER-COPYING.0BSD"
fi
fetch_and_verify "lz4"        "$LZ4_VER"  "lz4-$LZ4_VER.tar.gz"       "$LZ4_URL"  "$LZ4_FALLBACK_URLS"  "sha256" "$LZ4_SHA256"  "${ARCX_LZ4_TARBALL:-}"        "lz4-$LZ4_VER"         "lib/lz4.h"               "BSD-2-Clause" "lib/LICENSE" "lz4-$LZ4_VER-LICENSE"
if [ "$ENABLE_BZIP2" = "ON" ]; then
    fetch_and_verify "bzip2"  "$BZ2_VER"  "bzip2-$BZ2_VER.tar.gz"     "$BZ2_URL"  "$BZ2_FALLBACK_URLS"  "sha512" "$BZ2_SHA512"  "${ARCX_BZIP2_TARBALL:-}"      "bzip2-$BZ2_VER"       "bzlib.h"                 "bzip2-1.0.6"  "LICENSE"     "bzip2-$BZ2_VER-LICENSE"
fi
fetch_and_verify "libarchive" "$LA_VER"   "libarchive-$LA_VER.tar.xz" "$LA_URL"   "$LA_FALLBACK_URLS"   "sha256" "$LA_SHA256"   "${ARCX_LIBARCHIVE_TARBALL:-}" "libarchive-$LA_VER"   "libarchive/archive.h"    "BSD-2-Clause" "COPYING"     "libarchive-$LA_VER-COPYING"

if [ "$SKIP_BUILD" -eq 1 ]; then
    echo "SKIP_BUILD=1 requested; full source manifests & licenses verified."
    exit 0
fi

CC_RESOLVED="$(command -v "$CC_BIN")"
CXX_RESOLVED="$(command -v "$CXX_BIN")"
NINJA_RESOLVED="$(command -v ninja)"
CMAKE_VERSION_STR="$(cmake --version | head -n 1)"
NINJA_VERSION_STR="$("$NINJA_RESOLVED" --version)"
CC_VERSION_STR="$("$CC_RESOLVED" --version | head -n 1)"

if [ "$FORCE_REBUILD" != "1" ] && [ -f "$STAGED_PREFIX/.arcx_deps_provenance.json" ] && [ -f "$STAGED_PREFIX/.arcx_deps_manifest.sha256" ]; then
    if python3 - "$STAGED_PREFIX" "$TOOLCHAIN" "$CC_RESOLVED" "$CC_VERSION_STR" "$BUILD_TYPE" "$ENABLE_BZIP2" "$PROV_META_JSON" <<'PY'
import hashlib, json, pathlib, sys

prefix = pathlib.Path(sys.argv[1])
tc, cc_path, cc_ver, btype, en_bz2_s, meta_p = sys.argv[2:8]
en_bz2 = (en_bz2_s == "ON")

try:
    prov = json.loads((prefix / ".arcx_deps_provenance.json").read_text(encoding="utf-8"))
    dep_inputs = json.loads(pathlib.Path(meta_p).read_text(encoding="utf-8"))
except Exception:
    raise SystemExit(1)

if prov.get("toolchain") != tc:
    raise SystemExit(1)
if prov.get("compiler") != cc_path or prov.get("compiler_version") != cc_ver:
    raise SystemExit(1)
if prov.get("build_type") != btype or bool(prov.get("enable_bzip2")) != en_bz2:
    raise SystemExit(1)
if prov.get("libarchive_version_number") != 3008011:
    raise SystemExit(1)

p_deps = prov.get("dependencies", {})
if set(p_deps.keys()) != set(dep_inputs.keys()):
    raise SystemExit(1)
for k, cur in dep_inputs.items():
    prev = p_deps.get(k, {})
    for field in ("expected_hash", "actual_hash", "source_manifest_hash"):
        if prev.get(field) != cur.get(field):
            raise SystemExit(1)

manifest_lines = [l.strip() for l in (prefix / ".arcx_deps_manifest.sha256").read_text(encoding="utf-8").splitlines() if l.strip()]
if not manifest_lines:
    raise SystemExit(1)
for line in manifest_lines:
    parts = line.split("  ", 1)
    if len(parts) != 2 or len(parts[0]) != 64:
        raise SystemExit(1)
    f = prefix / parts[1]
    if not f.is_file():
        raise SystemExit(1)
    if hashlib.sha256(f.read_bytes()).hexdigest() != parts[0]:
        raise SystemExit(1)

print(f"STAGED_REUSE_VERIFIED prefix={prefix} files={len(manifest_lines)} (all input/manifest/artifact SHA-256 matched; pass --force-rebuild to recompile)")
PY
    then
        exit 0
    fi
fi

echo "BUILDING_TOOLCHAIN=$TOOLCHAIN CC=$CC_RESOLVED ($CC_VERSION_STR) CMAKE=$CMAKE_VERSION_STR NINJA=$NINJA_RESOLVED ($NINJA_VERSION_STR) BUILD_TYPE=$BUILD_TYPE STAGED_PREFIX=$STAGED_PREFIX"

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

build_cmake_dep_compile() {
    local dep="$1"
    local src="$2"
    shift 2
    local bdir="$TOOL_BUILD_DIR/$dep"
    local log="$LOG_DIR/${dep}.log"
    rm -rf "$bdir"
    echo "=== Configuring & Compiling $dep ($TOOLCHAIN) -> $TOOL_BUILD_DIR/$dep ==="
    {
        echo "# TOOLCHAIN=$TOOLCHAIN CC=$CC_RESOLVED ($CC_VERSION_STR)"
        echo "# SRC=$src"
        echo "# ARGS=$*"
        cmake -S "$src" -B "$bdir" "${COMMON_CMAKE_ARGS[@]}" "$@"
        cmake --build "$bdir"
    } >"$log" 2>&1 || {
        echo "ERROR: Build failed for $dep. Tail of $log:" >&2
        tail -n 60 "$log" >&2
        return 1
    }
}

build_cmake_dep_install() {
    local dep="$1"
    local bdir="$TOOL_BUILD_DIR/$dep"
    local log="$LOG_DIR/${dep}.log"
    echo "=== Installing $dep ($TOOLCHAIN) -> $STAGED_PREFIX ==="
    cmake --install "$bdir" >>"$log" 2>&1 || {
        echo "ERROR: Install failed for $dep. Tail of $log:" >&2
        tail -n 60 "$log" >&2
        exit 1
    }
}

build_cmake_dep() {
    local dep="$1"
    build_cmake_dep_compile "$@" || exit 1
    build_cmake_dep_install "$dep"
}

if [ "$ENABLE_BZIP2" = "ON" ]; then
    if grep -q "  CMakeLists.txt$" "$SRC_BASE/bzip2-$BZ2_VER/.arcx_src_manifest.sha256"; then
        echo "ERROR: bzip2 upstream manifest unexpectedly contains CMakeLists.txt" >&2
        exit 1
    fi
    cp "$BZIP2_CMAKE" "$SRC_BASE/bzip2-$BZ2_VER/CMakeLists.txt"
fi

declare -a CODEC_PIDS=()
declare -a CODEC_NAMES=()

build_cmake_dep_compile "zlib" "$SRC_BASE/zlib-$ZLIB_VER" \
    -DZLIB_BUILD_TESTING=OFF \
    -DZLIB_BUILD_SHARED=OFF \
    -DZLIB_BUILD_STATIC=ON \
    -DZLIB_INSTALL=ON &
CODEC_PIDS+=($!); CODEC_NAMES+=("zlib")

build_cmake_dep_compile "zstd" "$SRC_BASE/zstd-$ZSTD_VER/build/cmake" \
    -DZSTD_BUILD_PROGRAMS=OFF \
    -DZSTD_BUILD_TESTS=OFF \
    -DZSTD_BUILD_CONTRIB=OFF \
    -DZSTD_BUILD_SHARED=OFF \
    -DZSTD_BUILD_STATIC=ON \
    -DZSTD_LEGACY_SUPPORT=OFF \
    -DZSTD_MULTITHREAD_SUPPORT=ON \
    -DZSTD_USE_STATIC_RUNTIME=OFF &
CODEC_PIDS+=($!); CODEC_NAMES+=("zstd")

build_cmake_dep_compile "xz" "$SRC_BASE/xz-$XZ_VER" \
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
    -DXZ_TOOL_SYMLINKS_LZMA=OFF &
CODEC_PIDS+=($!); CODEC_NAMES+=("xz")

build_cmake_dep_compile "lz4" "$SRC_BASE/lz4-$LZ4_VER/build/cmake" \
    -DLZ4_BUILD_CLI=OFF \
    -DBUILD_SHARED_LIBS=OFF \
    -DBUILD_STATIC_LIBS=ON \
    -DLZ4_POSITION_INDEPENDENT_LIB=ON &
CODEC_PIDS+=($!); CODEC_NAMES+=("lz4")

if [ "$ENABLE_BZIP2" = "ON" ]; then
    build_cmake_dep_compile "bzip2" "$SRC_BASE/bzip2-$BZ2_VER" &
    CODEC_PIDS+=($!); CODEC_NAMES+=("bzip2")
fi

codec_fail=0
for idx in "${!CODEC_PIDS[@]}"; do
    if ! wait "${CODEC_PIDS[$idx]}"; then
        echo "ERROR: Parallel codec build failed for '${CODEC_NAMES[$idx]}'" >&2
        codec_fail=1
    fi
done
[ "$codec_fail" -eq 0 ] || exit 1

for dep in "${CODEC_NAMES[@]}"; do
    build_cmake_dep_install "$dep"
done

BZ2_LA_FLAGS=()
if [ "$ENABLE_BZIP2" = "ON" ]; then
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

python3 - <<'PY' "$STAGED_PREFIX" "$TOOLCHAIN" "$CC_RESOLVED" "$CC_VERSION_STR" "$CMAKE_VERSION_STR" "$NINJA_VERSION_STR" "$BUILD_TYPE" "$ENABLE_BZIP2" "$PROV_META_JSON"
import hashlib, json, pathlib, sys

prefix = pathlib.Path(sys.argv[1])
toolchain, cc_path, cc_ver, cmake_ver, ninja_ver, build_type, en_bz2, meta_p = sys.argv[2:10]
dep_inputs = json.loads(pathlib.Path(meta_p).read_text(encoding="utf-8"))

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

libs = {
    "libarchive": "lib/libarchive.a",
    "zlib": "lib/libz.a",
    "zstd": "lib/libzstd.a",
    "lzma": "lib/liblzma.a",
    "lz4": "lib/liblz4.a",
    "bzip2": "lib/libbz2.a" if en_bz2 == "ON" else None,
}
dep_key_map = {
    "zlib": "zlib",
    "zstd": "zstd",
    "xz": "lzma",
    "lz4": "lz4",
    "bzip2": "bzip2",
    "libarchive": "libarchive",
}
dependencies_out = {}
for dep_name, entry in dep_inputs.items():
    lib_key = dep_key_map[dep_name]
    rel_lib = libs[lib_key]
    merged = dict(entry)
    merged["static_lib_relpath"] = rel_lib
    merged["static_lib_sha256"] = artifact_hashes[rel_lib] if rel_lib else None
    dependencies_out[dep_name] = merged

prov = {
    "schema_version": "p1-03-01-v2",
    "toolchain": toolchain,
    "compiler": cc_path,
    "compiler_version": cc_ver,
    "cmake_version": cmake_ver,
    "ninja_version": ninja_ver,
    "build_type": build_type,
    "dependency_build_config": {
        "build_shared_libs": False,
        "position_independent_code": True,
        "enable_bzip2": en_bz2 == "ON",
        "msvc_use_static_crt": False,
        "posix_regex_lib": "LIBC",
    },
    "enable_bzip2": en_bz2 == "ON",
    "libarchive_version": "3.8.11",
    "archive_version_number": 3008011,
    "libarchive_version_number": 3008011,
    "libarchive_cmake_options": {
        "BUILD_SHARED_LIBS": "OFF",
        "CMAKE_FIND_USE_SYSTEM_ENVIRONMENT_PATH": "OFF",
        "POSIX_REGEX_LIB": "LIBC",
        "ENABLE_WERROR": "OFF",
        "ENABLE_ZLIB": "ON",
        "ENABLE_ZSTD": "ON",
        "ENABLE_LZMA": "ON",
        "ENABLE_LZ4": "ON",
        "ENABLE_BZip2": en_bz2,
        "USE_BZIP2_STATIC": "ON" if en_bz2 == "ON" else "OFF",
        "ENABLE_LZO": "OFF",
        "ENABLE_OPENSSL": "OFF",
        "ENABLE_CNG": "OFF",
        "ENABLE_MBEDTLS": "OFF",
        "ENABLE_NETTLE": "OFF",
        "ENABLE_MD": "OFF",
        "ENABLE_LIBB2": "OFF",
        "ENABLE_LIBXML2": "OFF",
        "ENABLE_BSDXML": "OFF",
        "ENABLE_EXPAT": "OFF",
        "ENABLE_WIN32_XMLLITE": "OFF",
        "ENABLE_PCREPOSIX": "OFF",
        "ENABLE_PCRE2POSIX": "OFF",
        "ENABLE_LIBGCC": "OFF",
        "ENABLE_ACL": "OFF",
        "ENABLE_XATTR": "OFF",
        "ENABLE_ICONV": "OFF",
        "ENABLE_TAR": "OFF",
        "ENABLE_CPIO": "OFF",
        "ENABLE_CAT": "OFF",
        "ENABLE_UNZIP": "OFF",
        "ENABLE_TEST": "OFF",
        "ENABLE_COVERAGE": "OFF",
        "ENABLE_CLANG_TIDY": "OFF",
        "ENABLE_INSTALL": "ON",
    },
    "dependencies": dependencies_out,
    "libs": libs,
    "artifact_sha256": artifact_hashes,
}
(prefix / ".arcx_deps_provenance.json").write_text(json.dumps(prov, indent=2) + "\n", encoding="utf-8")
print(f"STAGED_MANIFEST_OK prefix={prefix} files={len(req_files)}")
PY
