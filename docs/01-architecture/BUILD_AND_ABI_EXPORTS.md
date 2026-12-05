# 构建体系与 ABI 导出规范（v1.0.5）

本文档补齐 v1.0.0 缺失的 CMake 构建目标命名、符号可见性控制、导出宏、版本脚本与包分发导出细节。

## 1. 构建系统基线（`DECIDED` / 环境 `TO_VALIDATE`）

- **构建工具：** `CMake`（建议最低 `3.20+`，将在 `P0-01` 验证锁定）+ `Ninja`（推荐生成器）。
- **语言标准：** C11（`CMAKE_C_STANDARD 11`、`CMAKE_C_STANDARD_REQUIRED ON`、`CMAKE_C_EXTENSIONS OFF`）。
- **警告基线：** 在 GCC/Clang 下启用严格警告（`-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror=implicit-function-declaration` 等，`PLANNED`）；MSVC 下启用 `/W4`（`PLANNED`）。

## 2. 符号可见性与导出宏 `ARCX_API`（`DECIDED`）

1. **默认隐藏所有内部符号：**
   - 编译库目标时默认设置 `C_VISIBILITY_PRESET hidden` 与 `VISIBILITY_INLINES_HIDDEN ON`（GCC/Clang `-fvisibility=hidden`）。
   - Windows 不使用全局 `.def` 模糊通配，仅显式导出公共符号。
2. **标准导出头文件（`include/arcx/export.h`，`PLANNED` 草案）：**
   ```c
   #ifndef ARCX_EXPORT_H
   #define ARCX_EXPORT_H

   #if defined(ARCX_STATIC)
       #define ARCX_API
   #elif defined(_WIN32) || defined(__CYGWIN__)
       #if defined(ARCX_BUILDING_DLL)
           #define ARCX_API __declspec(dllexport)
       #else
           #define ARCX_API __declspec(dllimport)
       #endif
   #elif defined(__GNUC__) && __GNUC__ >= 4
       #define ARCX_API __attribute__((visibility("default")))
   #else
       #define ARCX_API
   #endif

   #if defined(_WIN32) && !defined(ARCX_CALL)
       #define ARCX_CALL __cdecl
   #else
       #define ARCX_CALL
   #endif

   #endif
   ```
   所有公共函数原型均采用 `ARCX_API ret_type ARCX_CALL arcx_*(...)` 形式（或由 `P0-11` 验证是否统一省略内部调用约定差异）。

## 3. 版本脚本与库目标命名（`PLANNED`）

- **CMake 目标：**
  - `arcx::libarcx_shared`（动态库 `libarcx.so` / `arcx.dll` / `libarcx.dylib`）
  - `arcx::libarcx_static`（静态库 `libarcx.a` / `arcx_static.lib`）
  - `arcx::libarcx`（别名指向默认构建模式目标）
  - `arcx::cli`（可执行程序 `arcx`）
- **Linux ELF 版本脚本（`libarcx.map`）：** 仅暴露 `arcx_*` 公共符号，按主/次版本节点（如 `ARCX_1.0`）追踪符号版本，其余内部符号统归 `local: *;`。
- **`VERSION` 与 `SOVERSION`：** `0.x` 阶段每次不兼容 ABI 变动递增 `SOVERSION`（如 `0.1`、`0.2`）；`1.0.0` 起 `SOVERSION = 1`，仅重大 ABI 破坏性升级才递增。

## 4. 包集成与双模式依赖开关（`DECIDED` / `PLANNED`）

支持 `ADR-0003` 双模式（系统动态依赖 vs 便携模式）：
- CMake 选项规划：`ARCX_DEPENDENCY_MODE=SYSTEM|PORTABLE`、`ARCX_BUILD_SHARED=ON|OFF`、`ARCX_BUILD_STATIC=ON|OFF`、`ARCX_BUILD_CLI=ON|OFF`、`ARCX_BUILD_TESTS=ON|OFF`。
- 安装产出包含：
  - `include/arcx/*.h`
  - `lib/cmake/arcx/arcxConfig.cmake` & `arcxConfigVersion.cmake` & `arcxTargets.cmake`
  - `lib/pkgconfig/arcx.pc`（静态链接时正确声明 `Libs.private` 与 `Requires.private`）

> **前置约束与 Phase 0 原型验证结果（`P0-11` Linux + Windows `PASS`；macOS `.dylib` `DEFERRED`）：** 本规范的宏定义、`ARCX_PROTO_API`/`ARCX_PROTO_CALL`、`uint32_t struct_size`、不透明句柄、`alloc/free` 边界、`C_VISIBILITY_PRESET hidden` 与 ELF `.map` 版本脚本已通过独立最小原型（[p0_11_abi_prototype](../../tests/phase0/p0_11_abi_prototype)，**非冻结正式 API**）在 Linux（GCC/G++ 16.2.1、Clang/Clang++ 23.1.5 及 ASan+UBSan）与 Windows 11 NTFS（Clang/Clang++ 23.1.4、`arcx_proto.dll`/`arcx_proto_cpp.dll` `COFF-x86-64`、`llvm-readobj --coff-exports` 严格 9 符号）全部验证通过（见 [ABI_PROTOTYPE_REPORT.md](../../tests/phase0/reports/ABI_PROTOTYPE_REPORT.md)）。macOS `.dylib` 验证正式 **`DEFERRED`**；正式 `include/arcx/` API 继续保持**未冻结**。
