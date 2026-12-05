# P0-11 C11 / C++17 ABI & Symbol Visibility Prototype Report

> **NOTICE:** Headers and symbols validated here are a **Phase 0 ABI prototype (`arcx_proto_*`, ABI `0.0.1`)**, strictly separated from the planned formal `include/arcx/` API, which remains **UNFROZEN** pending full Phase 0 sign-off.

- **Prototype Sources:** [export.h](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_11_abi_prototype/include/arcx_proto/export.h), [arcx_proto.h](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_11_abi_prototype/include/arcx_proto/arcx_proto.h), [arcx_proto.c](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_11_abi_prototype/src/arcx_proto.c), [arcx_proto_cpp_impl.cpp](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_11_abi_prototype/src/arcx_proto_cpp_impl.cpp), [libarcx_proto.map](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_11_abi_prototype/src/libarcx_proto.map)
- **Consumers:** [consumer_c11.c](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_11_abi_prototype/tests/consumer_c11.c), [consumer_cpp17.cpp](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_11_abi_prototype/tests/consumer_cpp17.cpp)
- **Raw Logs:** [p0_11_abi_prototype.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_11_abi_prototype.log) (GCC/G++ 16.2.1), [p0_11_abi_prototype_clang.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_11_abi_prototype_clang.log) (Clang/Clang++ 23.1.5), [p0_11_abi_prototype_asan.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_11_abi_prototype_asan.log) (ASan+UBSan)

---

## 1. Validated ABI Mechanisms

1. **Pure C11 Header Isolation & `extern "C"`:** Zero third-party or OS headers in `include/arcx_proto/`; compiles under strict `-std=c11 -Werror` and `-std=c++17 -Werror` across GCC, G++, Clang, and Clang++.
2. **Versioned Options Struct & Enum ABI Safety:**
   - `arcx_proto_options_t`: `uint32_t struct_size`, fixed-width fields (`uint32_t`, `uint64_t`, `int32_t`), explicit reservation `reserved0`. Rejection of mismatched `struct_size` verified (`ARCX_PROTO_ERR_STRUCT_SIZE`).
   - `arcx_proto_i32_status_t` (`int32_t`) used on struct/out-parameter boundaries to insulate against C/C++ enum size divergence, while probing `sizeof(enum)` directly (`4` bytes on LP64 x86_64).
   - **Verified cross-language layout parity:** `sizeof(opts)=24`, `align=8`, `sizeof(enum)=4` matched identically across C11 library, C++17 library, C11 caller, and C++17 caller.
3. **Opaque Handle & Allocation Ownership Boundary:** `arcx_proto_ctx_t` opaque pointer; strings returned by `arcx_proto_alloc_summary()` freed strictly via `arcx_proto_free()` across shared-library and C++ `new`/`std::string` boundaries (0 ASan leaks).
4. **C11 Calling C++17 `extern "C"` Boundary:** `consumer_c11_calls_cpp17` (pure ISO C11) links against `libarcx_proto_cpp.so` (C++17 internal `std::string` + `try/catch (...)` exception firewall). All C++ exceptions are converted cleanly to integer error codes; zero C++ symbols leak across the `.so` interface.
5. **Visibility & Linux ELF Version Script (`C_VISIBILITY_PRESET hidden` + `libarcx_proto.map`):**
   - Verified via `nm -D --defined-only` and `readelf --dyn-syms` on BOTH `libarcx_proto.so` and `libarcx_proto_cpp.so`: **ONLY the exact 9 versioned `arcx_proto_*@@ARCX_PROTO_0.0` symbols are exported** (`SYMBOL_AUDIT: PASS`). Both `arcx_internal_unexported_helper` and `arcx_cpp_internal_should_be_hidden` plus all `std::*` C++ symbols are hidden (`local: *;`).

---

## 2. Linux `.so` and Windows `.dll` Validation (`PASS`)

- **Validated on Linux ELF:** `-fvisibility=hidden` + `-Wl,--version-script` + `-Wl,--exclude-libs,ALL` (GCC 16.2.1 & Clang 23.1.5 + ASan/UBSan).
- **Validated on Windows PE/COFF ([`p0_11_windows_dll.log`](p0_11_windows_dll.log), [`WINDOWS_SAFETY_AND_NTFS_VALIDATION.md`](WINDOWS_SAFETY_AND_NTFS_VALIDATION.md)):**
  - Executed natively on `Microsoft Windows NT 10.0.26300.0` (`x86_64-pc-windows-msvc`, LLVM `clang/clang++ 23.1.4` + `lld-link` + `llvm-readobj`).
  - Built and ran `arcx_proto.dll`, `consumer_c11_dll.exe`, `consumer_cpp17_dll.exe`, `arcx_proto_cpp.dll`, and `consumer_c11_calls_cpp17_dll.exe` with `RC=0` across all 5 builds and 3 executions (`layout_match=YES sizeof(opts)=24 align=8 sizeof(enum)=4`).
  - `llvm-readobj --coff-exports` verified both `COFF-x86-64` DLLs export ONLY the exact 9 C symbols (`arcx_proto_*`).
- **Remaining Future CI Expansion:** Explicit mixed-CRT `/MD` vs `/MT` stress verification across separate DLL/EXE binaries stays queued for `0.1`+ Windows CI matrix expansion (`arcx_proto_free` boundary is already exercised under `x86_64-pc-windows-msvc`).
