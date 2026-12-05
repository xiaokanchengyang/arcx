# P0-05 ZIP Compression & Encryption Capability Matrix

- **Validation Target:** `libarchive 3.8.11` (linked against `OpenSSL 4.1.0`, `zlib 1.4`, `libzstd 1.6.0`, `liblzma 5.8.4`)
- **Tooling:** GCC 16.2.1 (`-std=c11 -Werror`), Clang 23.1.5 (`-std=c11 -Werror`), `7z 26.06`, `zip 3.0`, `unzip 6.00`
- **Source & Harness:** [CMakeLists.txt](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_05_encryption/CMakeLists.txt), [main.c](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_05_encryption/src/main.c), [run.sh](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_05_encryption/run.sh)
- **Raw Logs:** [p0_05_encryption.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_05_encryption.log) (GCC), [p0_05_encryption_clang.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_05_encryption_clang.log) (Clang)

---

## 1. libarchive 3.8.11 ZIP Self Write × Read Matrix (20 Combinations)

Tested across 5 compression methods (`store`, `deflate`, `zstd`, `lzma`, `xz`) × 4 encryption schemes (`none`, `zipcrypt`/`traditional`, `aes128`, `aes256`), reading back via independent seekable (`archive_read_open_memory` + `archive_read_support_format_zip`) and streamable (`read_callback` 1024 B chunks + `archive_read_support_format_zip_streamable`) handles.

| Compression | Encryption | `libarchive` Write | `add_passphrase` (Seek & Stream) | `passphrase_callback` | `7z t` (26.06) Good / Wrong | `unzip -t` (6.00) |
|---|---|---|---|---|---|---|
| `store` | `none` | `ARCHIVE_OK` | `PASS` (64 B match) | N/A | N/A | N/A |
| `store` | `zipcrypt` | `ARCHIVE_OK` | `PASS` (64 B match) | `PASS` (`cb=1`) | `OK` / `REJECTED` | `OK` |
| `store` | `aes128` | `ARCHIVE_OK` | `PASS` (64 B match) | `PASS` (`cb=1`) | `OK` / `REJECTED` | `UNSUPPORTED_OR_FAIL` |
| `store` | `aes256` | `ARCHIVE_OK` | `PASS` (64 B match) | `PASS` (`cb=1`) | `OK` / `REJECTED` | `UNSUPPORTED_OR_FAIL` |
| `deflate` | `none` | `ARCHIVE_OK` | `PASS` (64 B match) | N/A | N/A | N/A |
| `deflate` | `zipcrypt` | `ARCHIVE_OK` | `PASS` (64 B match) | `PASS` (`cb=1`) | `OK` / `REJECTED` | `OK` |
| `deflate` | `aes128` | `ARCHIVE_OK` | `PASS` (64 B match) | `PASS` (`cb=1`) | `OK` / `REJECTED` | `UNSUPPORTED_OR_FAIL` |
| `deflate` | `aes256` | `ARCHIVE_OK` | `PASS` (64 B match) | `PASS` (`cb=1`) | `OK` / `REJECTED` | `UNSUPPORTED_OR_FAIL` |
| `zstd` | `none` | `ARCHIVE_OK` | `PASS` (64 B match) | N/A | N/A | N/A |
| `zstd` | `zipcrypt` | `ARCHIVE_OK` | `PASS` (64 B match) | `PASS` (`cb=1`) | `OK` / `REJECTED` | `UNSUPPORTED_OR_FAIL` |
| `zstd` | `aes128` | `ARCHIVE_OK` | `PASS` (64 B match) | `PASS` (`cb=1`) | `OK` / `REJECTED` | `UNSUPPORTED_OR_FAIL` |
| `zstd` | `aes256` | `ARCHIVE_OK` | `PASS` (64 B match) | `PASS` (`cb=1`) | `OK` / `REJECTED` | `UNSUPPORTED_OR_FAIL` |
| `lzma` | `none` | `ARCHIVE_OK` | `PASS` (64 B match) | N/A | N/A | N/A |
| `lzma` | `zipcrypt` | `ARCHIVE_OK` | `PASS` (64 B match) | `PASS` (`cb=1`) | `OK` / `REJECTED` | `UNSUPPORTED_OR_FAIL` |
| `lzma` | `aes128` | `ARCHIVE_OK` | `PASS` (64 B match) | `PASS` (`cb=1`) | `OK` / `REJECTED` | `UNSUPPORTED_OR_FAIL` |
| `lzma` | `aes256` | `ARCHIVE_OK` | `PASS` (64 B match) | `PASS` (`cb=1`) | `OK` / `REJECTED` | `UNSUPPORTED_OR_FAIL` |
| `xz` | `none` | `ARCHIVE_OK` | `PASS` (64 B match) | N/A | N/A | N/A |
| `xz` | `zipcrypt` | `ARCHIVE_OK` | `PASS` (64 B match) | `PASS` (`cb=1`) | `OK` / `REJECTED` | `UNSUPPORTED_OR_FAIL` |
| `xz` | `aes128` | `ARCHIVE_OK` | `PASS` (64 B match) | `PASS` (`cb=1`) | `OK` / `REJECTED` | `UNSUPPORTED_OR_FAIL` |
| `xz` | `aes256` | `ARCHIVE_OK` | `PASS` (64 B match) | `PASS` (`cb=1`) | `OK` / `REJECTED` | `UNSUPPORTED_OR_FAIL` |

**GCC vs Clang Parity:** Identical `PASS` / `REJECTED` / `UNSUPPORTED_OR_FAIL` outcomes across all 20 internal and 5 external samples.

---

## 2. Third-Party Producer Compatibility Matrix (External -> libarchive Read)

| Sample | Producer Tool | Method / Encryption | Missing Pass | Wrong Pass | `add_passphrase` (Seek & Stream) | `passphrase_callback` |
|---|---|---|---|---|---|---|
| `ext_7z_zipcrypt.zip` | `7z 26.06` (`-mem=ZipCrypto`) | Deflate + ZipCrypto | `ARCHIVE_FAILED`, `errno=-1`, `"Passphrase required for this entry"` | `ARCHIVE_FAILED`, `errno=-1`, `"Incorrect passphrase"` | `ARCHIVE_EOF` (100% byte match) | `PASS` (`cb=1`) |
| `ext_7z_aes128.zip` | `7z 26.06` (`-mem=AES128`) | Deflate + WinZip AES-128 | `ARCHIVE_FAILED`, `errno=-1`, `"Passphrase required for this entry"` | `ARCHIVE_FAILED`, `errno=-1`, `"Incorrect passphrase"` | `ARCHIVE_EOF` (100% byte match) | `PASS` (`cb=1`) |
| `ext_7z_aes256.zip` | `7z 26.06` (`-mem=AES256`) | Deflate + WinZip AES-256 | `ARCHIVE_FAILED`, `errno=-1`, `"Passphrase required for this entry"` | `ARCHIVE_FAILED`, `errno=-1`, `"Incorrect passphrase"` | `ARCHIVE_EOF` (100% byte match) | `PASS` (`cb=1`) |
| `ext_7z_lzma_aes256.zip` | `7z 26.06` (`-mm=LZMA -mem=AES256`) | LZMA + WinZip AES-256 | `ARCHIVE_FAILED`, `errno=-1`, `"Passphrase required for this entry"` | `ARCHIVE_FAILED`, `errno=-1`, `"Incorrect passphrase"` | `ARCHIVE_EOF` (100% byte match) | `PASS` (`cb=1`) |
| `ext_infozip_zipcrypt.zip` | Info-ZIP `zip 3.0` (`-P`) | Deflate + ZipCrypto | `ARCHIVE_FAILED`, `errno=-1`, `"Passphrase required for this entry"` | `ARCHIVE_FAILED`, `errno=-1`, `"Incorrect passphrase"` | `ARCHIVE_EOF` (100% byte match) | `PASS` (`cb=1`) |

---

## 3. Encryption Detection API & Error Semantics Behavior

1. **`archive_read_has_encrypted_entries()` Timing:**
   - **Before `archive_read_next_header()`**: Always returned `-1` (`ARCHIVE_READ_FORMAT_ENCRYPTION_DONT_KNOW`), even after `archive_read_open_memory()` succeeded.
   - **After `archive_read_next_header()`**: Returned `1` for encrypted ZIP entries and `0` for unencrypted entries across both seekable and streamable readers.
   - **Format capability bits (`archive_read_format_capabilities()`):** Returned `0x3` (`ARCHIVE_READ_FORMAT_CAPS_ENCRYPT_DATA | ARCHIVE_READ_FORMAT_CAPS_ENCRYPT_METADATA`).
   - **Entry flags:** `archive_entry_is_data_encrypted()` returned `1` (`0` when unencrypted); `archive_entry_is_metadata_encrypted()` returned `0` for all ZIP encryption modes (ZIP local/central directory names remain unencrypted).
2. **Passphrase Failure Error Semantics (Critical Design Finding):**
   - `archive_read_next_header()` returns **`ARCHIVE_OK` (`0`)** on encrypted entries without a passphrase.
   - Decryption failure manifests at the first `archive_read_data_block()` call, returning **`ARCHIVE_FAILED`** (per-entry non-fatal failure), **NOT** `ARCHIVE_FATAL`.
   - **CRITICAL:** `archive_errno(a)` returns **`-1`** for BOTH missing passphrase (`msg="Passphrase required for this entry"`) and wrong passphrase (`msg="Incorrect passphrase"`). Numeric `archive_errno(a)` alone cannot distinguish missing vs. wrong passphrase vs. generic format errors!
3. **Compatibility & Security Boundaries:**
   - **ZipCrypto (`traditional` / `zipcrypt`):** Verified weak legacy cipher (`1/256` false check-byte acceptance possible on wrong pass before downstream inflate/CRC failure); **MUST NOT** be treated as cryptographic security and **MUST NOT** be offered for encrypted archive creation unless an explicit insecure legacy opt-in exists (recommended v1.0 write status: **DISABLED** / `ENCRYPTION_WRITE = UNSUPPORTED_OR_DISABLED` in v1.0 baseline until key-handling/AES-only policy is finalized).
   - **System `unzip 6.00`:** Fails on all WinZip AES (`aes128`/`aes256`) and all modern codecs (`zstd`, `lzma`, `xz`); interoperability with legacy `unzip` requires `deflate` + unencrypted/ZipCrypto, whereas `7z` and `libarchive` (OpenSSL) interoperate cleanly on AES-128/AES-256 across Store, Deflate, Zstd, LZMA, XZ.
   - **No conflation of auth failure with corruption:** Missing/wrong passphrase MUST map to distinct auth error classes (`ARCX_ERR_PASSPHRASE_REQUIRED` / `ARCX_ERR_WRONG_PASSPHRASE`), never `ARCX_ERR_CORRUPT_ARCHIVE`.
