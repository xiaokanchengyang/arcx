# P0-11 C11 / C++17 ABI & Symbol Visibility Prototype

## Scope
**PROTOTYPE ONLY — NOT FINAL FROZEN PUBLIC C API.**
Validates `extern "C"`, `ARCX_PROTO_API`/`ARCX_PROTO_CALL` export macros, `C_VISIBILITY_PRESET hidden`, Linux ELF version script (`libarcx_proto.map`), struct layout (`uint32_t struct_size`, fixed-width integers, opaque handle, library-owned alloc/free boundary), C11 -> C, C++17 -> C, and C11 -> C++17 `extern "C"` ABI boundary on both GCC/G++ and Clang/Clang++.

## Build & Run
```bash
./tests/phase0/p0_11_abi_prototype/run.sh gcc
./tests/phase0/p0_11_abi_prototype/run.sh clang
./tests/phase0/p0_11_abi_prototype/run.sh asan
```

## Raw Logs
- `tests/phase0/reports/p0_11_abi_prototype.log` (GCC/G++ 16.2.1)
- `tests/phase0/reports/p0_11_abi_prototype_clang.log` (Clang/Clang++ 23.1.5)
- `tests/phase0/reports/p0_11_abi_prototype_asan.log` (Clang ASan+UBSan)
