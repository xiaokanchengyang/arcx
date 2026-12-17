#!/usr/bin/env python3
"""
Independent strict RFC 8259 JSON parser verifier for ARCX P1-05.
Invokes built `test_json_writer --emit-fixtures <tmp>`, parses generated JSON
with Python's `json.loads()`, checks exact types, field counts, decoded control
bytes (0x00..0x1F), Unicode CJK/Emoji content, and raw_hex round-trip bytes,
and confirms failing invalid inputs do NOT yield a valid complete document.
"""

import json
import os
import subprocess
import sys
import tempfile


def reject_non_rfc8259_constant(val: str) -> None:
    raise ValueError(f"Non-RFC 8259 JSON constant rejected: {val}")


def strict_json_loads(text: str):
    return json.loads(text, parse_constant=reject_non_rfc8259_constant)


def fail(msg: str) -> None:
    print(f"JSON_VERIFY_FAIL: {msg}", file=sys.stderr)
    sys.exit(1)


def main() -> int:
    if len(sys.argv) != 2:
        print(f"Usage: {sys.argv[0]} <path-to-test_json_writer>", file=sys.stderr)
        return 2

    exe = sys.argv[1]
    if not os.path.isfile(exe):
        fail(f"Executable not found: {exe}")

    with tempfile.TemporaryDirectory(prefix="arcx_p1_05_json_") as tmp:
        res = subprocess.run([exe, "--emit-fixtures", tmp], capture_output=True, text=True)
        if res.returncode != 0:
            fail(f"test_json_writer --emit-fixtures failed rc={res.returncode}: {res.stderr}")

        # 1. Verify valid_scalars.json
        scalars_raw = open(os.path.join(tmp, "valid_scalars.json"), "r", encoding="utf-8").read()
        scalars = strict_json_loads(scalars_raw)
        if not isinstance(scalars, dict) or len(scalars) != 9:
            fail(f"Unexpected scalars object/len: {scalars!r}")
        if scalars["empty"] != "":
            fail("empty field mismatch")
        if scalars["qbs"] != 'a"b\\c':
            fail(f"qbs mismatch: {scalars['qbs']!r}")
        expected_ctrl = "".join(chr(i) for i in range(32))
        if scalars["ctrl"] != expected_ctrl:
            fail(f"ctrl bytes mismatch: {scalars['ctrl']!r}")
        if scalars["nul"] != "abc\x00def":
            fail(f"nul string mismatch: {scalars['nul']!r}")
        if scalars["cjk"] != "中文测试":
            fail(f"cjk mismatch: {scalars['cjk']!r}")
        if scalars["emoji"] != "📦🔒🚀":
            fail(f"emoji mismatch: {scalars['emoji']!r}")
        if scalars["i64_min"] != -(1 << 63) or type(scalars["i64_min"]) is not int:
            fail(f"i64_min mismatch: {scalars['i64_min']!r}")
        if scalars["u64_max"] != (1 << 64) - 1 or type(scalars["u64_max"]) is not int:
            fail(f"u64_max mismatch: {scalars['u64_max']!r}")
        if scalars["flags"] != [True, False, None]:
            fail(f"flags mismatch: {scalars['flags']!r}")

        # 2. Verify valid_envelope.json (JSON_OUTPUT_SPEC.md top-level & JsonPath)
        env_raw = open(os.path.join(tmp, "valid_envelope.json"), "r", encoding="utf-8").read()
        env = strict_json_loads(env_raw)
        expected_env_keys = {
            "schema_version",
            "arcx_version",
            "command",
            "status",
            "exit_code",
            "data",
            "warnings",
            "errors",
        }
        if not isinstance(env, dict) or set(env.keys()) != expected_env_keys:
            fail(f"Envelope keys mismatch: {set(env.keys())}")
        if env["schema_version"] != 1 or env["arcx_version"] != "0.1.0-dev":
            fail(f"Envelope version mismatch: {env}")
        if env["command"] != "extract" or env["status"] != "PARTIAL_SUCCESS" or env["exit_code"] != 12:
            fail(f"Envelope header mismatch: {env}")

        data = env["data"]
        if not isinstance(data, dict) or set(data.keys()) != {"raw_path", "utf8_path"}:
            fail(f"Envelope data mismatch: {data!r}")

        rp = data["raw_path"]
        if set(rp.keys()) != {"display_utf8", "encoding", "raw_hex"}:
            fail(f"JsonPath keys mismatch: {rp!r}")
        if rp["encoding"] != "RAW_POSIX" or rp["display_utf8"] != "dir/\\xFF\\x01name.txt":
            fail(f"RAW_POSIX JsonPath mismatch: {rp!r}")
        expected_raw_bytes = b"dir/\xff\x01name.txt"
        if bytes.fromhex(rp["raw_hex"]) != expected_raw_bytes:
            fail(f"raw_hex roundtrip mismatch: {rp['raw_hex']!r}")
        if rp["raw_hex"] != expected_raw_bytes.hex():
            fail(f"raw_hex must be lowercase hex: {rp['raw_hex']!r}")

        up = data["utf8_path"]
        if up["encoding"] != "UTF8" or up["display_utf8"] != "sub/中文.txt" or up["raw_hex"] is not None:
            fail(f"UTF8 JsonPath mismatch: {up!r}")

        if len(env["warnings"]) != 1 or len(env["errors"]) != 1:
            fail(f"warnings/errors count mismatch")
        w0 = env["warnings"][0]
        if set(w0.keys()) != {"code", "message", "path"} or w0["path"] != rp:
            fail(f"warning item mismatch: {w0!r}")
        e0 = env["errors"][0]
        expected_err_keys = {
            "category",
            "code",
            "message",
            "stage",
            "backend_id",
            "format_id",
            "os_code",
            "path",
        }
        if set(e0.keys()) != expected_err_keys:
            fail(f"error item keys mismatch: {e0!r}")
        if (
            e0["category"] != "SECURITY_REJECTED"
            or e0["code"] != "ERR_INVALID_UTF8"
            or e0["stage"] != "EXTRACTING_TO_STAGE"
            or e0["backend_id"] != "libarchive"
            or e0["format_id"] != "tar_pax"
            or e0["os_code"] != 0
            or e0["path"] != up
        ):
            fail(f"error item mismatch: {e0!r}")

        # 3. Verify invalid partial output fails strict RFC 8259 parser
        bad_raw = open(os.path.join(tmp, "invalid_partial.txt"), "rb").read()
        try:
            strict_json_loads(bad_raw.decode("utf-8"))
        except (UnicodeDecodeError, ValueError, json.JSONDecodeError):
            pass
        else:
            fail("invalid_partial.txt unexpectedly parsed as valid JSON!")

        # 4. Verify non-RFC 8259 Python extensions (NaN, Infinity, -Infinity) are explicitly rejected
        for bad_const_json in ('{"v":NaN}', '{"v":Infinity}', '{"v":-Infinity}'):
            try:
                strict_json_loads(bad_const_json)
            except ValueError:
                pass
            else:
                fail(f"Non-RFC 8259 constant unexpectedly accepted: {bad_const_json}")

    print("P1_05_PYTHON_STRICT_JSON_VERIFY=PASS (valid_scalars + valid_envelope + RAW_POSIX_hex + invalid_reject + rfc8259_constants_reject)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
