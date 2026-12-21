#!/usr/bin/env python3
"""Verify ARCX MANIFEST.md and SHA256SUMS.txt integrity against git tree."""

from __future__ import annotations

import hashlib
import pathlib
import re
import subprocess
import sys


def main() -> int:
    root = pathlib.Path(__file__).resolve().parent.parent
    manifest_path = root / "MANIFEST.md"
    sha_path = root / "SHA256SUMS.txt"

    if not manifest_path.is_file() or not sha_path.is_file():
        print("FAIL: missing MANIFEST.md or SHA256SUMS.txt", file=sys.stderr)
        return 1

    git_files = sorted(
        subprocess.check_output(["git", "-C", str(root), "ls-files"], text=True).splitlines()
    )
    expected_controlled = sorted(
        f for f in git_files if f not in ("MANIFEST.md", "SHA256SUMS.txt")
    )
    expected_sha_files = sorted(f for f in git_files if f != "SHA256SUMS.txt")

    manifest_text = manifest_path.read_text(encoding="utf-8")
    manifest_list = re.findall(r"^- `([^`]+)`$", manifest_text, flags=re.MULTILINE)
    manifest_set = set(manifest_list)

    # 1. Check MANIFEST header counts match actual controlled/sha counts
    header_match = re.search(
        r"共 \*\*(\d+) 个\*\*；校验清单 `SHA256SUMS\.txt` 对上述全部 \*\*(\d+) 个\*\* 受控文件及 `MANIFEST\.md` 自身（共 \*\*(\d+) 个\*\* 文件）",
        manifest_text,
    )
    errors: list[str] = []
    if not header_match:
        errors.append("MANIFEST.md header count sentence not found")
    else:
        hdr_ctrl1 = int(header_match.group(1))
        hdr_ctrl2 = int(header_match.group(2))
        hdr_sha = int(header_match.group(3))
        if hdr_ctrl1 != len(expected_controlled):
            errors.append(
                f"MANIFEST.md first controlled count={hdr_ctrl1} != actual={len(expected_controlled)}"
            )
        if hdr_ctrl2 != len(expected_controlled):
            errors.append(
                f"MANIFEST.md second controlled count={hdr_ctrl2} != actual={len(expected_controlled)}"
            )
        if hdr_sha != len(expected_sha_files):
            errors.append(
                f"MANIFEST.md SHA256 count={hdr_sha} != actual={len(expected_sha_files)}"
            )

    if len(manifest_list) != len(manifest_set):
        errors.append("MANIFEST.md contains duplicate file entries")
    missing_from_manifest = sorted(set(expected_controlled) - manifest_set)
    extra_in_manifest = sorted(manifest_set - set(expected_controlled))
    if missing_from_manifest:
        errors.append(f"Controlled files missing from MANIFEST.md: {missing_from_manifest}")
    if extra_in_manifest:
        errors.append(f"Unexpected entries in MANIFEST.md: {extra_in_manifest}")

    # 2. Parse SHA256SUMS.txt
    sha_entries: dict[str, str] = {}
    for lineno, raw in enumerate(sha_path.read_text(encoding="utf-8").splitlines(), 1):
        if not raw.strip():
            continue
        m = re.match(r"^([0-9a-f]{64})  (.+)$", raw)
        if not m:
            errors.append(f"SHA256SUMS.txt line {lineno}: invalid format: {raw!r}")
            continue
        digest, rel = m.group(1), m.group(2)
        if rel in sha_entries:
            errors.append(f"SHA256SUMS.txt line {lineno}: duplicate entry: {rel}")
        sha_entries[rel] = digest

    if len(sha_entries) != len(expected_sha_files):
        errors.append(
            f"SHA256SUMS.txt record count={len(sha_entries)} != expected={len(expected_sha_files)}"
        )

    # 3 & 4 & 5. Check existence, exact SHA-256, and completeness
    missing_from_sha = sorted(set(expected_sha_files) - set(sha_entries))
    extra_in_sha = sorted(set(sha_entries) - set(expected_sha_files))
    if missing_from_sha:
        errors.append(f"Tracked files missing from SHA256SUMS.txt: {missing_from_sha}")
    if extra_in_sha:
        errors.append(f"Unexpected entries in SHA256SUMS.txt: {extra_in_sha}")

    for rel, expected_digest in sorted(sha_entries.items()):
        path = root / rel
        if not path.is_file():
            errors.append(f"SHA256SUMS.txt entry missing on disk: {rel}")
            continue
        actual_digest = hashlib.sha256(path.read_bytes()).hexdigest()
        if actual_digest != expected_digest:
            errors.append(
                f"SHA-256 mismatch for {rel}: expected={expected_digest} actual={actual_digest}"
            )

    if errors:
        for err in errors:
            print(f"FAIL: {err}", file=sys.stderr)
        return 1

    print(
        f"MANIFEST_INTEGRITY_PASS git_files={len(git_files)} "
        f"controlled={len(expected_controlled)} sha256_entries={len(sha_entries)}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
