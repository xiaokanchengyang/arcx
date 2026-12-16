# ARCX P1-03-01 LibArchive 依赖工程与跨平台静态集成报告

- **当前分支**：`phase1-p1-02b-path-engine`
- **基线提交**：`df91476f8462844b246a5db754d5c205cdfbee48`（Run `48944499124`）；`P1-03-01` 首次提交：`f9fc3ccdf6f3b65314fb14fc3ba1c8535c3c0295`（Run [`48966321015`](https://github.com/xiaokanchengyang/arcx/actions/runs/48966321015)）；`R1`：`bdf9f62dcd98892723f332a0490dfeebbbe59cfe`（Run [`49249113575`](https://github.com/xiaokanchengyang/arcx/actions/runs/49249113575)）；`R2`：`1f6dd144e0ecf88815499213cd7a42d40e30540b`（Run [`49267473956`](https://github.com/xiaokanchengyang/arcx/actions/runs/49267473956)）；**`R3` 技术验收基线：`6335db885342f61d570752d106c549170ed0eaf0`（Run [`49280825916`](https://github.com/xiaokanchengyang/arcx/actions/runs/49280825916)）**
- **当前状态**：**`P1-03-01 DEPENDENCY INTEGRATION — ACCEPTED / PASS`**（`R3` 提交 `6335db8` 取得 GitHub Actions 首次全 **8/8 Job PASS** [Run [`49280825916`](https://github.com/xiaokanchengyang/arcx/actions/runs/49280825916)]；`R4`–`R4-C3-F2` 收口至 HEAD `433459f3aabb139f19404639c5b9df2e088deef8` 并在 Run [`49726913464`](https://github.com/xiaokanchengyang/arcx/actions/runs/49726913464) 取得 **8/8 Job PASS**，技术验证通过并正式收口于 [`P1-03-01-R4-CLOSE.md`](P1-03-01-R4-CLOSE.md)；统一 `LLVM 23.1.7` + 官方 SHA-256 校验且删除 `22.1.8` 回退后，**`OPEN-CI-01` 正式评估为 `CLOSED / RESOLVED`**，`OPEN-01`–`OPEN-04` 保持原状态）
- **公共 ABI 冻结状态**：`ARCX_API_FROZEN == 0`（精确 **30** 个正式导出符号不变，零 `Backend Manager` API 或 C 业务源码引入）
- **边界核验**：`src/libarcx/backend/`、`src/libarcx/capability/`、`include/arcx/capability.h` 均不存在（`ABSENT`）；`<archive.h>` 未出现在 `include/arcx/` 任何公共头文件中。

---

## 0. `P1-03-01-R1` 修订记录（针对 Run `48966321015` 与独立审查）

在提交 [`f9fc3cc`](https://github.com/xiaokanchengyang/arcx/commit/f9fc3ccdf6f3b65314fb14fc3ba1c8535c3c0295) / GitHub Actions Run [`48966321015`](https://github.com/xiaokanchengyang/arcx/actions/runs/48966321015) 中，原有 `P1-02B` 四平台（`PASS`）、`P1-03-01` Linux GCC（`PASS`）、Linux Clang（`PASS`）与 Windows MSVC（`PASS`）均通过，仅 **`P1-03-01 Windows Deps (clang)` 在 `p1_03_01_dep_smoke_c11 POST_BUILD` 失败**：
- **失败原错误**：`Error copying file (if different) from "build/arcx.dll" to "build/tests/phase1/p1_03_01_dependencies": No such file or directory`。
- **`R1-01` 修复**（[`tests/phase1/p1_03_01_dependencies/CMakeLists.txt`](tests/phase1/p1_03_01_dependencies/CMakeLists.txt)）：显式声明 `add_dependencies(p1_03_01_dep_smoke_c11 libarcx_shared)` 与 `add_dependencies(p1_03_01_dep_smoke_cpp17 libarcx_shared p1_03_01_dep_smoke_c11)` 消除并行写入同一目标目录的竞争，并在 `POST_BUILD` 使用 `cmake -E make_directory "$<TARGET_FILE_DIR:...>"` + 显式目标文件路径 `"$<TARGET_FILE_DIR:...>/$<TARGET_FILE_NAME:libarcx_shared>"`。
- **`R1-02` 修复**（[`tests/phase1/p1_03_01_dependencies/smoke.c`](tests/phase1/p1_03_01_dependencies/smoke.c)）：将 `C2-03`（`archive_write_set_bytes_per_block(aw, 0)`）改为严格失败关闭——`new` / `set_bytes_per_block(0)` / `open` / `close` / `free` 任一步非 `ARCHIVE_OK` 均打印 `archive_error_string()` 并返回 `1`，全部通过后输出 `C2_03_BYTES_PER_BLOCK_ZERO=PASS`。
- **`R1-03` 修复**（[`cmake/ArcxDependencies.cmake`](cmake/ArcxDependencies.cmake)、[`scripts/verify_p1_03_01_windows.ps1`](scripts/verify_p1_03_01_windows.ps1)、[`.github/workflows/ci.yml`](.github/workflows/ci.yml)）：在 `arcx_configure_dependencies()` 中对 `WIN32 + SYSTEM + ARCX_ENABLE_LIBARCHIVE=ON` 先触发 `_arcx_configure_libarchive_system()`，使 Windows 验证分别精确断言 `ARCX_DEPENDENCY_MODE=SYSTEM with ARCX_ENABLE_UTF8PROC=ON is UNSUPPORTED on Windows` 与 `ARCX_DEPENDENCY_MODE=SYSTEM with ARCX_ENABLE_LIBARCHIVE=ON is UNSUPPORTED on Windows`，避免被 `utf8proc` 检查遮蔽。
- **`R1-04` 修复**（[`scripts/prepare_archive_deps.sh`](scripts/prepare_archive_deps.sh)、[`scripts/prepare_archive_deps.ps1`](scripts/prepare_archive_deps.ps1)）：废弃仅凭 `.arcx_src_hash` + 单标记文件复用源码树；改为生成并全量核对 `.arcx_src_manifest.sha256`（对解压树全部常规非注入文件逐一校验 SHA-256 与文件集合完整一致，且独立核对 `bzip2/CMakeLists.txt` 包装哈希），新增 `--fail-on-src-mismatch` / `-FailOnSrcMismatch`；默认模式一旦发现篡改/缺删/多余文件即清空重建，严格模式下直接退出报错（`SOURCE_INTEGRITY_MISMATCH`）。
- **`R1-05` 修复**（同上脚本）：Linux 与 Windows `.arcx_deps_provenance.json` 统一升级至 `schema_version = "p1-03-01-v2"`，补齐每个源码包的 `official_download_url`、`filename`、`hash_algorithm`、`expected_hash`、`actual_hash`、`source_dir`、`source_manifest_hash`、`source_file_count`、`license_identifier`、`license_file`、`static_lib_relpath`、`static_lib_sha256` 及 `cmake_version`、`ninja_version`、`dependency_build_config`、`libarchive_cmake_options`。
- **`R1-06` 修复**（[`.github/workflows/ci.yml`](.github/workflows/ci.yml)）：`p1_03_01_linux` 新增安装 `libarchive-dev` 与离线 `SYSTEM` 验证步骤（搭配分段 `utf8proc 2.12.0`，不放宽 `>= 3007000` 版本限制，并对比输出 `PORTABLE` 与 `SYSTEM` 版本详情）。

---

## 1. 第一部分：R2-C1 文档勘误（`C2-01` ~ `C2-06`）

在编码之前，以下勘误已全部同步至 `P1_03_BACKEND_MANAGER_DESIGN.md`、`docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md`、`docs/decisions/ADR-0012-backend-manager.md`、`tests/phase1/p1_03_design/{DECISION_LOG.md,TEST_MATRIX.md,DEPENDENCY_FEASIBILITY.md}`、`PHASE1_IMPLEMENTATION_PLAN.md`、`docs/ROADMAP.md` 与 `docs/PROJECT_STATUS.md`：

1. **`C2-01` (`ARCHIVE_WARN` 状态映射细化)**：缺失原生依赖或外部回退警告映射为 `UNAVAILABLE`；选项不支持、配置告警或其他功能降级警告按原因映射为 `UNSUPPORTED` 或 `LIMITED`，且所有 `ARCHIVE_WARN` 必须保存底层 `archive_error_string()`；严禁把所有 warn 统一标成 `UNAVAILABLE`。
2. **`C2-02` (`STREAM_WRITE` 严格失败关闭契约)**：删除“钳制 `0 <= ret <= len`”措辞；明确正常短写 `0 < ret <= len` 允许续传、`ret == 0` 禁止死循环并按失败处理、`ret < 0` 传播失败并清理、`ret > len` 判定为内部适配器契约违规并立刻终止写入；不依赖 libarchive 对全部写入分支自动检查 overrun。
3. **`C2-03` (`buffer_size == 0` / `malloc(0)` 可移植性验证)**：记录 `archive_write_client_open()` 在 `bytes_per_block == 0` 时调用 `malloc(0)`，跨工具链通过 `p1_03_01_dep_smoke_c11` 实测 `archive_write_set_bytes_per_block(aw, 0)`；不可跨平台静默假设 `malloc(0) != NULL`。
4. **`C2-04` (`xz -T1 level=1 = 12 MiB` 估值来源)**：明确 `12 MiB` 属于基于 `liblzma 5.8.5` 编码器估算 API（实测 `lzma_easy_encoder_memusage(1) == 9,015,815 bytes (~8.598 MiB)`，叠加上游 `64 KiB` 输出块、`~128 KiB` 状态头及保守安全余量后 `<= 16 MiB` 准入上限），不是 OS 进程 RSS 实测值。
5. **`C2-05` (`P1-03-01` 与公共 API 批复门槛解耦)**：`P1-03-01` 严格禁止创建 `include/arcx/capability.h` 与变更 30 个导出符号；8 个拟议 Backend Manager 公共符号须待 `P1-03-02` 正式开工前重新提交审查并获批。
6. **`C2-06` (基线追溯一致性)**：统一保留 `086d08d`、`df91476`、Run `48944499124` 与原始设计报告间的完整追溯链，并保留 `OPEN-01`、`OPEN-02`、`OPEN-03`、`OPEN-04`、`OPEN-CI-01`。

---

## 2. 离线验证依赖清单与哈希策略

| 依赖 | 固定版本 | 官方下载 URL | 强校验摘要（官方来源） | 许可证 | 本地许可证归档 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `zlib` | `1.4` | `https://zlib.net/zlib-1.4.tar.xz` | SHA-256: `4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c` | `Zlib` | `third_party/licenses/zlib-1.4-LICENSE` |
| `zstd` | `1.5.7` | `https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz` | SHA-256: `eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3` | `BSD-3-Clause` | `third_party/licenses/zstd-1.5.7-LICENSE` |
| `xz` (`liblzma`) | `5.8.5` | `https://github.com/tukaani-project/xz/releases/download/v5.8.5/xz-5.8.5.tar.xz` | SHA-256: `753b33d20371fc0765e202763ef7771000b255fcb0b73951cf8c2baa86be47d2` | `0BSD` | `third_party/licenses/xz-5.8.5-COPYING` / `.0BSD` |
| `lz4` | `1.10.0` | `https://github.com/lz4/lz4/releases/download/v1.10.0/lz4-1.10.0.tar.gz` | SHA-256: `537512904744b35e232912055ccf8ec66d768639ff3abe5788d90d792ec5f48b` | `BSD-2-Clause` | `third_party/licenses/lz4-1.10.0-LICENSE` |
| `bzip2` | `1.0.8` | `https://sourceware.org/pub/bzip2/bzip2-1.0.8.tar.gz` | **SHA-512**: `083f5e675d73f3233c7930ebe20425a533feedeaaa9d8cc86831312a6581cefbe6ed0d08d2fa89be81082f2a5abdabca8b3c080bf97218a1bd59dc118a30b9f3`（官方 SHA-256 为 `UNRESOLVED`） | `bzip2-1.0.6` | `third_party/licenses/bzip2-1.0.8-LICENSE` |
| `libarchive` | `3.8.11` | `https://github.com/libarchive/libarchive/releases/download/v3.8.11/libarchive-3.8.11.tar.xz` | SHA-256: `a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2` | `BSD-2-Clause` | `third_party/licenses/libarchive-3.8.11-COPYING` |
| `utf8proc`（既有） | `2.12.0` | `https://github.com/JuliaStrings/utf8proc/releases/download/v2.12.0/utf8proc-2.12.0.tar.gz` | SHA-256: `a393fbef160835fb315bc3e91ba8d86f7a73a7cec9e6198b6c60b848b498bfeb` | `MIT` | `third_party/licenses/utf8proc-2.12.0-LICENSE.md` |

- **SPDX 2.3 SBOM**：[`third_party/sbom/arcx-dependencies.spdx.json`](third_party/sbom/arcx-dependencies.spdx.json) 已更新至 `arcx` + `utf8proc` + `libarchive` + 5 个编解码器完整包记录与依赖关系（含 `bzip2` 的 `SHA512` 校验及 `UNRESOLVED` SHA-256 说明）。
- **`bzip2 1.0.8` 无补丁静态构建方案**：通过独立脚本 [`scripts/cmake/bzip2_1.0.8_CMakeLists.txt`](scripts/cmake/bzip2_1.0.8_CMakeLists.txt) 注入未修改源码树编译静态 `bz2`，并通过 `ENABLE_BZIP2=ON/OFF` 开关控制；关闭时配置日志与冒烟测试明确输出 `codec_bzlib=(null)`，无静默回退。
- **构建/配置隔离**：`prepare_archive_deps.{sh,ps1}` 固定构建 `libarchive` 且显式关闭 `OpenSSL/MbedTLS/Nettle/LibB2/LibXML2/BSDXML/Expat/Iconv/ACL/XAttr/PCREPOSIX/LZO/bsdtar/bsdcpio/bsdcat/bsdunzip` 与外部 `*program*` 回退；Windows 启用系统自带 OS CNG (`ENABLE_CNG=ON` + `bcrypt`)，POSIX Regex 使用 `-DPOSIX_REGEX_LIB=LIBC`（Linux）/ `-DPOSIX_REGEX_LIB=NONE`（Windows）。

---

## 3. CMake 静态目标与精确链接顺序

[`cmake/ArcxDependencies.cmake`](cmake/ArcxDependencies.cmake) 定义以下全局只读 Imported Targets（`ARCX_ENABLE_LIBARCHIVE` 默认 `OFF`，避免影响既有 `P1-02B` 流水线）：

- `Arcx::ZlibStatic` / `Arcx::ZstdStatic` / `Arcx::LzmaStatic` / `Arcx::Lz4Static` / `Arcx::BZip2Static`（按 `enable_bzip2` 条件创建）/ `Arcx::LibArchive`
- **静态链接顺序（`Arcx::LibArchive` `INTERFACE_LINK_LIBRARIES`）**：
  1. `Arcx::LibArchive`（`lib/libarchive.a` 或 `lib/archive.lib`）
  2. `Arcx::ZstdStatic` -> `Arcx::LzmaStatic` -> `Arcx::Lz4Static` -> `Arcx::BZip2Static`（仅当 `enable_bzip2 == true`）-> `Arcx::ZlibStatic`
  3. 平台系统库：`Threads::Threads`（Linux / POSIX）或 `bcrypt`（Windows CNG）
- **配置期校验门槛**：
  - `PORTABLE` 模式读取 `third_party/staged/<toolchain>/.arcx_deps_provenance.json` 与 `.arcx_deps_manifest.sha256`：校验工具链身份一致（防止跨工具链前缀混用）、逐文件检验所有头文件和 `.a`/`.lib` SHA-256、校验 `ARCHIVE_VERSION_NUMBER == 3008011`。
  - `SYSTEM` 模式：Windows 直接 `FATAL_ERROR` 显式拒绝并输出 `UNSUPPORTED`；Linux 离线通过 `pkg-config` / 系统前缀发现并至少要求 `>= 3007000`。

---

## 4. 跨平台真实构建与验证记录

### 4.1 Linux 实测结果（本机完全离线沙盒实测通过）

日志目录：[`tests/phase1/p1_03_01_reports/`](tests/phase1/p1_03_01_reports/)（执行脚本：[`scripts/verify_p1_03_01_linux.sh`](scripts/verify_p1_03_01_linux.sh)）

| 验证项 | `linux-gcc` (`GCC 16.2.1`) | `linux-clang` (`Clang 23.1.7`) |
| :--- | :--- | :--- |
| `prepare_archive_deps.sh --offline` | **PASS**（6 依赖构建 + `LIBARCHIVE_CMAKECACHE_AUDIT=PASS`，`files=14`） | **PASS**（6 依赖构建 + `LIBARCHIVE_CMAKECACHE_AUDIT=PASS`，`files=14`） |
| 默认 `ARCX_ENABLE_LIBARCHIVE=OFF` 回归 | **PASS**（`11/11` CTest 全过） | **PASS**（`11/11` CTest 全过） |
| `PORTABLE` + `ARCX_ENABLE_LIBARCHIVE=ON` 离线 CMake/Ninja | **PASS**（`ver=3008011`, `lib/libarchive.a` 等 14 项逐一 SHA-256 通过） | **PASS**（`ver=3008011`, `lib/libarchive.a` 等 14 项逐一 SHA-256 通过） |
| 完整 CTest（含 `P1_03_01_DepSmokeC11` & `Cpp17`） | **PASS** (`13/13` tests passed, `-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror`) | **PASS** (`13/13` tests passed, `-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror`) |
| 运行时 `archive_version_details()` | `libarchive 3.8.11 zlib/1.4 liblzma/5.8.5 bz2lib/1.0.8 liblz4/1.10.0 libzstd/1.5.7 libb2/bundled` | `libarchive 3.8.11 zlib/1.4 liblzma/5.8.5 bz2lib/1.0.8 liblz4/1.10.0 libzstd/1.5.7 libb2/bundled` |
| `C2-03` (`archive_write_set_bytes_per_block(aw, 0)`) | **`PASS`** (`set=0 open=0 close=0 free=0 err=none`, `C2_03_BYTES_PER_BLOCK_ZERO=PASS`) | **`PASS`** (`set=0 open=0 close=0 free=0 err=none`, `C2_03_BYTES_PER_BLOCK_ZERO=PASS`) |
| ELF 导出白名单（`libarcx.so`, `test_export_visibility`, `test_p1_03_01_dep_visibility`） | **PASS**（精确 **30/30**，`0` 第三方/内部泄漏） | **PASS**（精确 **30/30**，`0` 第三方/内部泄漏） |
| `ldd` 静态隔离（`.so` 与 C11/C++17 冒烟可执行程序） | **PASS**（零动态 `libarchive`/`libz`/`libzstd`/`liblzma`/`liblz4`/`libbz2`/`libutf8proc` 依赖） | **PASS**（零动态 `libarchive`/`libz`/`libzstd`/`liblzma`/`liblz4`/`libbz2`/`libutf8proc` 依赖） |
| 公共 `find_package` 消费者（`tests/consumer_smoke`） | **PASS**（6/6 目标全过，未暴露 `<archive.h>`） | **PASS**（6/6 目标全过，未暴露 `<archive.h>`） |

#### Linux 产出静态库 SHA-256（来自实际 `.arcx_deps_provenance.json`）

- **`linux-gcc`（GCC 16.2.1）**：
  - `lib/libarchive.a`: `9f51e5051dca0895de91baf120f899cc1fb3249016268f205ef90d4bf6b8d1d6`
  - `lib/libz.a`: `1504047e5c3ac701fd089147d36b9aba5ce7d74c3e91253055205a027b982d58`
  - `lib/libzstd.a`: `49b3b09642404a15786c0d9e97a43efe7477917b316893c0bd9c3e31278f7eb4`
  - `lib/liblzma.a`: `fb57f8d39b41ec2751e161125e56124024a3e7651c7309e6212634afdfc64a30`
  - `lib/liblz4.a`: `15d9511265f88cf06668ef58feadaab30583fee4013429af3419fa700b80ca9f`
  - `lib/libbz2.a`: `77bb07d5fc59d0857196001ab276f87fc1b940c75a735e9cfbee003357a73ed7`

- **`linux-clang`（Clang 23.1.7）**：
  - `lib/libarchive.a`: `f51500e4014af5264a0f4f048f1022724a22c94f780583099d7e5549155c0aea`
  - `lib/libz.a`: `2001f108403512e0f651981c1fc63588f4a2591ff32d20ab22f859bf5bb0df22`
  - `lib/libzstd.a`: `8d6b7d9d8e5d2659fc35e45dc41fa63b9c657c0fe71ac47c9108e6c0a85f585a`
  - `lib/liblzma.a`: `76193a65ef7cdbf55324b7871332caeff8559c30918f002894e40f49778924b6`
  - `lib/liblz4.a`: `d2ae0f7db3f8dd54f81218ed5b3733ca1ee407e844b087918ec173ee2c24aab5`
  - `lib/libbz2.a`: `e8d4cb307e071b7426be0f5d3e4e360d77b16afa25d5fd1d23e1548050d6cd95`

#### Linux 专项开关、系统模式与供应链负向检查（R1 本机实测全部 `PASS`）

1. **`ENABLE_BZIP2=OFF` 开关验证**（`linux-gcc` 独立前缀）：`12` 文件 manifest，测试实测输出 `codec_bzlib=(null)`，`P1_03_01_DepSmoke` `2/2` PASS。
2. **`SYSTEM` 模式离线发现**（本机 Arch 系统 `/usr/include` + `/usr/lib/libarchive.so`）：`SYSTEM offline verified (ver=3008011)`，`C2_03_bytes_per_block_0 set=0 open=0 close=0 free=0 err=none`，`2/2` PASS。
3. **策略/完整性负向验证（4/4 PASS）**：
   - `cross_toolchain_prefix` -> `rc=1`（`cross-contamination`）；
   - `missing_staged_prefix` -> `rc=1`（`Missing offline verified libarchive staged prefix`）；
   - `corrupted_staged_archive_sha256` -> `rc=1`（`Staged dependency SHA-256 integrity mismatch`）；
   - `corrupted_cached_tarball_sha256` -> `rc=1`（`Hash mismatch`）。
4. **R1-04 解压源码树篡改与恢复测试（4/4 PASS）**：
   - 修改非 marker 源码 `libarchive-3.8.11/libarchive/archive_read.c`：`--fail-on-src-mismatch` 拒绝（`rc=1`, `SOURCE_INTEGRITY_MISMATCH`）；
   - 默认模式恢复：清空脏树并从校验缓存包干净重新解压（`SOURCE_EXTRACTED_AND_HASHED name=libarchive`）；
   - 删除非 marker 文件 `zlib-1.4/deflate.c`：`--fail-on-src-mismatch` 拒绝（`rc=1`, `SOURCE_INTEGRITY_MISMATCH`）；
   - 注入额外文件 `lz4-1.10.0/lib/rogue_injected.c`：`--fail-on-src-mismatch` 拒绝（`rc=1`, `SOURCE_INTEGRITY_MISMATCH`）。

#### Linux `p1-03-01-v2` Provenance 样例摘要（来自 `third_party/staged/linux-gcc/.arcx_deps_provenance.json`）

- `schema_version`: `p1-03-01-v2`
- `cmake_version`: `cmake version 4.5.1`，`ninja_version`: `1.13.2`
- `dependency_build_config`: `build_shared_libs=false`, `position_independent_code=true`, `enable_bzip2=true`, `msvc_use_static_crt=false`, `posix_regex_lib="LIBC"`
- `dependencies.libarchive`: `version="3.8.11"`, `hash_algorithm="SHA256"`, `actual_hash="a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2"`, `source_manifest_hash="cd1c2d5e55b2193044370d9ebbecfa1e33c4d05261b111dd3a4b76a152340274"`（`1796` 文件）, `license_identifier="BSD-2-Clause"`, `static_lib_relpath="lib/libarchive.a"`。

### 4.2 Windows 本机 R3 实测结果（MSVC + LLVM Clang 23.1.4，完全离线 **`PASS`**）

> 实测时间：`2026-12-14T19:39:18+08:00`（`Microsoft Windows NT 10.0.26300.0`，`cmake 4.3.1-msvc1`，`ninja 1.13.2`）。日志目录：[`tests/phase1/p1_03_01_reports/`](tests/phase1/p1_03_01_reports/)（[`p1_03_01_win_summary.log`](tests/phase1/p1_03_01_reports/p1_03_01_win_summary.log)、[`p1_03_01_win_msvc.log`](tests/phase1/p1_03_01_reports/p1_03_01_win_msvc.log)、[`p1_03_01_win_clang.log`](tests/phase1/p1_03_01_reports/p1_03_01_win_clang.log)；执行脚本：[`scripts/verify_p1_03_01_windows.ps1`](scripts/verify_p1_03_01_windows.ps1)）。

| 验证项 | `win-msvc` (`MSVC 19.52.37032.0` / `VS 14.52.37025`) | `win-clang` (`LLVM Clang 23.1.4`) |
| :--- | :--- | :--- |
| `prepare_archive_deps.ps1 -Mode offline`（含 `p1-03-01-v2` provenance） | **PASS**（`LIBARCHIVE_CMAKECACHE_AUDIT=PASS`） | **PASS**（`LIBARCHIVE_CMAKECACHE_AUDIT=PASS`） |
| `R3-01` / `R3-02` Windows `SYSTEM + utf8proc=ON` 规范化短语拒绝 | **PASS**（`WINDOWS_SYSTEM_CHECK=utf8proc` -> `msvc_WIN_UTF8PROC_SYSTEM_REJECT=PASS (rc=1)`） | **PASS**（`WINDOWS_SYSTEM_CHECK=utf8proc` -> `clang_WIN_UTF8PROC_SYSTEM_REJECT=PASS (rc=1)`） |
| `R3-01` / `R3-02` Windows `SYSTEM + utf8proc=OFF + libarchive=ON` 独立拒绝 | **PASS**（`WINDOWS_SYSTEM_CHECK=libarchive` -> `msvc_WIN_LIBARCHIVE_SYSTEM_REJECT=PASS (rc=1)`，禁匹配 `utf8proc` 短语） | **PASS**（`WINDOWS_SYSTEM_CHECK=libarchive` -> `clang_WIN_LIBARCHIVE_SYSTEM_REJECT=PASS (rc=1)`，禁匹配 `utf8proc` 短语） |
| `R1-01` `PORTABLE` 配置、编译与 `POST_BUILD` 复制 `arcx.dll` | **PASS**（`CONFIGURE_RC=0`, `BUILD_RC=0`） | **PASS**（`CONFIGURE_RC=0`, `BUILD_RC=0`，`POST_BUILD` 复制稳定通过） |
| 完整 CTest（含 `P1_03_01_DepSmokeC11` & `Cpp17`） | **PASS** (`13/13 tests passed, 0 failed`) | **PASS** (`13/13 tests passed, 0 failed`) |
| 运行时 `archive_version_details()` & `crypto_cng` | `libarchive 3.8.11 zlib/1.4 liblzma/5.8.5 bz2lib/1.0.8 liblz4/1.10.0 libzstd/1.5.7 cng/2.0 libb2/bundled`（`crypto_cng=2.0`） | `libarchive 3.8.11 zlib/1.4 liblzma/5.8.5 bz2lib/1.0.8 liblz4/1.10.0 libzstd/1.5.7 cng/2.0 libb2/bundled`（`crypto_cng=2.0`） |
| `R1-02` `C2-03` (`archive_write_set_bytes_per_block(aw, 0)`) | **`PASS`** (`set=0 open=0 close=0 free=0 err=none`, **`C2_03_BYTES_PER_BLOCK_ZERO=PASS`**) | **`PASS`** (`set=0 open=0 close=0 free=0 err=none`, **`C2_03_BYTES_PER_BLOCK_ZERO=PASS`**) |
| PE 导出白名单（`arcx.dll`, `test_export_visibility.dll`, `test_p1_03_01_dep_visibility.dll`） | **PASS**（3/3 DLL 精确 **30/30**，`0` 第三方/内部泄漏） | **PASS**（3/3 DLL 精确 **30/30**，`0` 第三方/内部泄漏） |
| 公共 `find_package` 消费者（`tests/consumer_smoke`） | **PASS**（6/6 目标全过） | **PASS**（6/6 目标全过） |
| 跨工具链前缀污染拒绝 | **PASS**（`WIN_CROSS_TOOLCHAIN_REJECT=PASS (rc=1)`：`cl` 指向 `staged/win-clang` 被拒绝） | 同左 |
| `R2-01` / `R2-02` 解压源码树篡改-恢复-复核三步验证 | **PASS**（`WIN_SRC_TAMPER_REJECT=PASS (rc=1)` -> `WIN_SRC_TAMPER_REEXTRACT=PASS` -> `WIN_SRC_MANIFEST_REVERIFY=PASS`） | 同左 |

#### Windows R3 实际产出静态库与 `p1-03-01-v2` Provenance 核对（`.arcx_deps_provenance.json`）

> 注：同一 `zlib 1.4` 源码在 `win-msvc` 下默认产物为 **`lib/libzs.lib`**，而在 `win-clang` 下为 **`lib/zs.lib`**；且 Windows 两端 `zlib/zstd/xz/lz4/bzip2/libarchive` 的 `source_manifest_hash` 与 Linux 实测值（`87029aee...` / `ed6bcb1b...` / `aca4a12e...` / `7278ea21...` / `893c48d0...` / `cd1c2d5e...`）完全逐比特一致。

- **`win-msvc`（`MSVC 19.52.37032.0`）**：
  - `lib/archive.lib`: `c250def559130932bb04ff83938e3696fd44e4ad4d1b8ba15a8453601b6b1db1`
  - `lib/libzs.lib`: `88bd73c3059475497603d0d0535531a3a261edf7d0adc01d0eaa7568a60dbfea`
  - `lib/zstd_static.lib`: `298fe876b1baa881fd589495bb88255488c03b7ad3c9823f6a5f5ae877576877`
  - `lib/lzma.lib`: `58c0034ed46eff6facd5365ee25762c5cc3e0be8d486adfa5411dc0eb179ee43`
  - `lib/lz4.lib`: `56cf7e6248187542090b288dc3519967469e520ac4bbe8c0d83572e8949d6c67`
  - `lib/bz2.lib`: `26a8a54a94e18f3a9e38c84501afa442cf51a1a18edfe782f831dff5cb07ba4e`
- **`win-clang`（`LLVM Clang 23.1.4`）**：
  - `lib/archive.lib`: `537f8dd5fcff233d088396dc7ae1d635c775c05c66696b6e8a1fb0a17a2eba5a`
  - `lib/zs.lib`: `cee1130abb596055e245958585e142504ecf21a62d149c2d78d7cada8737419c`
  - `lib/zstd_static.lib`: `c33279b45082833d5290a44d66c7e6a06aacdc42492ef74641e80f608b49e9e9`
  - `lib/lzma.lib`: `9cfbb31e9811e2fed9096292a74b9f096f6fb7322c8120342a7a0a9f18da9d38`
  - `lib/lz4.lib`: `8d04f9bcd0d6d9efdf6c9587654a43593ae6aac270d174ece328bc439bb4cf7f`
  - `lib/bz2.lib`: `5b3f9735fa3b618b6aecfd3153fc245f9a0c260ecb81b7841b43aeeab9b39b8c`

### 4.3 GitHub Actions 云端 CI 状态

| 运行 / Job | 状态 | 说明 |
| :--- | :--- | :--- |
| Run [`48966321015`](https://github.com/xiaokanchengyang/arcx/actions/runs/48966321015)（`f9fc3cc`） | **`PARTIAL / PRE_R1`** | `P1-02B` 4/4 PASS、`P1-03-01` Linux GCC/Clang PASS、Windows MSVC PASS、**Windows Clang FAIL**（`p1_03_01_dep_smoke_c11 POST_BUILD` DLL 复制目录竞态/缺失）。 |
| Run [`49249113575`](https://github.com/xiaokanchengyang/arcx/actions/runs/49249113575)（`bdf9f62`，R1） | **`6/8 PARTIAL`** | `P1-02B` 4/4 PASS、`P1-03-01` Linux GCC/Clang（含 `PORTABLE`、`SYSTEM`、ASan/UBSan、`R1-04`）PASS；**两个 Windows 依赖 Job (`msvc` / `clang`) FAIL**——因 `.github/workflows/ci.yml` 在当前 `pwsh` 会话直接 `& .\scripts\prepare_archive_deps.ps1 -FailOnSrcMismatch`，触发预期 `throw "[libarchive] SOURCE_INTEGRITY_MISMATCH: modified file: libarchive/archive_read.c"` 终止异常后未捕获子进程退出码即提前退出，未进入后续恢复验证、依赖编译、`CTest` 与 PE 导出审计。 |
| Run [`49267473956`](https://github.com/xiaokanchengyang/arcx/actions/runs/49267473956)（`1f6dd14`，R2） | **`6/8 PARTIAL`** | `P1-02B` 4/4 PASS、`P1-03-01` Linux `GCC`/`Clang` PASS；**两个 Windows 依赖 Job (`msvc` / `clang`) 已完成依赖下载/编译与三步源码篡改-恢复-复核（`WIN_SRC_TAMPER_REJECT=PASS`、`WIN_SRC_TAMPER_REEXTRACT=PASS`、`WIN_SRC_MANIFEST_REVERIFY=PASS`），但均在 `Invoke-WinSysCheck` 文本断言失败**——因 CMake 80 列错误输出将 `... is UNSUPPORTED on Windows` 折行，单行连续正则匹配不到，实机 CMake 拒绝理由本身正确。 |
| Run [`49280825916`](https://github.com/xiaokanchengyang/arcx/actions/runs/49280825916)（`6335db8`，R3） | **`8/8 ACCEPTED / PASS`** | **全部 8/8 Job PASS**：1) `P1-02B` 4 平台（Linux GCC/Clang、Windows MSVC/Clang）全部 `PASS`；2) `P1-03-01` Linux GCC/Clang（`PORTABLE`、`SYSTEM`、ASan+UBSan、负向及 `R1-04` 恢复验证）全部 `PASS`；3) `P1-03-01` Windows MSVC/Clang 均完成源码 manifest 验证、三步源码篡改-恢复-复核、Windows `SYSTEM` 对 `utf8proc` 与 `libarchive` 独立拒绝、静态依赖编译、`PORTABLE` 配置与构建、CTest `13/13`、`bytes_per_block=0` 严格测试、精确 `30/30` PE 导出白名单及 C11/C++17 消费者测试并全部 **`PASS`**。注：本机 Windows Clang 使用 **LLVM 23.1.4**；云端 CI 因 LLVM 23.1.4 下载返回 HTTP 404 回退安装 **LLVM 22.1.8**，且外网安装包公式 SHA-256 校验仍未建立，**`OPEN-CI-01` 继续保持 `OPEN`**。 |

---

## 5. `P1-03-01-R2` / `R3` 修复明细与未解决问题

### 5.1 `R2-01` ~ `R3-06` 修改

1. **`R2-01` / `R2-02` 独立 `pwsh` 子进程捕获预期异常与三步恢复闭环**（[`.github/workflows/ci.yml`](.github/workflows/ci.yml)、[`scripts/verify_p1_03_01_windows.ps1`](scripts/verify_p1_03_01_windows.ps1)）：使用独立 `$pwshExe` 子进程验证 `WIN_SRC_TAMPER_REJECT=PASS` -> `WIN_SRC_TAMPER_REEXTRACT=PASS` -> `WIN_SRC_MANIFEST_REVERIFY=PASS`，并在 `finally` 中清除/恢复 `ARCX_DEPS_SRC_DIR`。
2. **`R3-01` / `R3-02` Windows `SYSTEM` 多行换行规范化断言与独立 `utf8proc=OFF` 证明**（[`.github/workflows/ci.yml`](.github/workflows/ci.yml)、[`scripts/verify_p1_03_01_windows.ps1`](scripts/verify_p1_03_01_windows.ps1)）：保留原始 `$combined` 诊断输出，规范化空白后用 `.Contains(...)` 大小写敏感匹配完整精确拒绝短语，新增 `WINDOWS_SYSTEM_CHECK=utf8proc` 与 `WINDOWS_SYSTEM_CHECK=libarchive` 明确日志；测试 B 显式设置 `-DARCX_ENABLE_UTF8PROC=OFF -DARCX_ENABLE_LIBARCHIVE=ON` 并禁止匹配 `utf8proc` 错误短语。
3. **`R2-03` Linux 校验一致性同步**（[`scripts/prepare_archive_deps.sh`](scripts/prepare_archive_deps.sh)、[`scripts/verify_p1_03_01_linux.sh`](scripts/verify_p1_03_01_linux.sh)）：统一非 marker 修改诊断文本为 `modified file: <path>`，并补充恢复后的 `--fail-on-src-mismatch` 严格复核。
4. **`R2-05` / `R3-05` 工具链真实记录**：严格区分本机 Windows `LLVM 23.1.4` 与云端 23.1.4 下载返回 404 后的回退版本 `22.1.8`；`OPEN-CI-01` 保持未关闭。

### 5.2 遗留风险与验收门槛

- **Phase 0 历史开放项与 R3 时期遗留记录：** `OPEN-01`（Linux locale `PARTIAL`）、`OPEN-02`（libarchive ZIP `tzset`/libc TSan `PARTIAL / TO_VALIDATE`）、`OPEN-03`（macOS APFS/dylib `DEFERRED`）、`OPEN-04`（名称合规/安全通道 `NOT_TESTED / PLANNED`）继续保持原状态不变；历史 `R3` 时 `OPEN-CI-01` 保持 `OPEN` 追踪，后续已于下节 §6 `R4` 统一 `LLVM 23.1.7` + SHA-256 闭环关闭。
- **`P1-03-01` 正式验收结论（`ACCEPTED / PASS`）：** 提交 `6335db885342f61d570752d106c549170ed0eaf0` 已获得 GitHub Actions Run [`49280825916`](https://github.com/xiaokanchengyang/arcx/actions/runs/49280825916) 全 **8/8 Job PASS**（`P1-02B` 4 个 + `P1-03-01` Linux `GCC`/`Clang` + `P1-03-01` Windows `MSVC`/`Clang` 全部通过），`P1-03-01` 正式技术验收收口为 **`ACCEPTED / PASS`**（收口提交 `68184dbd96f2a3c4401bef6854535f7e34467c0d`）。后续进入 `P1-03-02` 创建 `include/arcx/capability.h` 与编写 `Backend Manager` C 代码前，仍须严格遵守 `C2-05` 门禁：完成并获外部独立批准 [`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md)，同时保持 `ARCX_API_FROZEN == 0`、精确 30 符号导出白名单与上述 `OPEN-*` 原有状态不被篡改。

---

## 6. `P1-03-01-R4` / `R4-C1` / `R4-C2` / `R4-C3` / `R4-C3-F1` / `R4-C3-F2` 工具链统一、Consumer DLL 与下载可靠性修复收口（`技术验证通过 / CLOSED`）

1. **历史失败追溯（完整保留）：**
   - Run [`49438292420`](https://github.com/xiaokanchengyang/arcx/actions/runs/49438292420)（`2770e7f`）：Windows Clang Job 在 `Install & Test Standalone Consumer (find_package)` 的 `cmake -E copy_if_different` 复制 `install_prefix/bin/arcx.dll` 到 `build_smoke` 阶段失败；同时原 CI 存在 Windows `LLVM 23.1.4 -> 22.1.8` 无官方 SHA-256 回退与 Linux `apt install clang` 版本未锁定问题。
   - Run [`49447105013`](https://github.com/xiaokanchengyang/arcx/actions/runs/49447105013)（`5b38d27`，`R4`）：**`6/8 PASS`**——Windows `MSVC`/`Clang 23.1.7` 与 Linux `GCC`（2 个 Job）全部 `PASS`；仅两个 Linux Clang Job（`152211000648`、`152211000716`）因 `grep -qxF "CMAKE_C_COMPILER:FILEPATH=..."` 不容 `:STRING=` 而失败。
   - Run [`49450586106`](https://github.com/xiaokanchengyang/arcx/actions/runs/49450586106)（`9b39e96`，`R4-C1`）：**`7/8 PASS`**——`P1-03-01 Linux Deps (clang)` 及全部 `GCC`/Windows `MSVC`/`Clang 23.1.7`（7 个 Job）全部 `PASS`；仅 `Linux (clang)` 在 `Verify Linux SYSTEM Mode` 步骤失败——因根工程 `project(arcx VERSION 0.1.0 LANGUAGES C)` 在未启用 `libarchive` 时属于合法 C-only 配置，`build_sys/CMakeCache.txt` 中不存在 `CMAKE_CXX_COMPILER`，而 `R4-C1` 校验脚本错误地强制要求 C 与 CXX Cache 项同时存在。
   - Run [`49480114681`](https://github.com/xiaokanchengyang/arcx/actions/runs/49480114681)（`35c3c5a`，`R4-C2`）：**`7/8 PASS`**——普通 Linux `GCC`/`Clang 23.1.7`、Windows `MSVC`/`Clang 23.1.7` 及其他 3 个 Deps Job（共 7 个 Job）全部 `PASS`（验证 C-only `CMakeCache` 修复生效）；仅 `P1-03-01 Linux Deps (clang)` 在 `Stage & Hash-Verify Offline Dependency Tarballs` 失败——`https://zlib.net/zlib-1.4.tar.xz` 瞬态返回 `12189` 字节响应（`SHA256=136df6cbfed546769770dc6c76e730c280e249ad16f27186711dedb804133506`），`prepare_archive_deps.sh` 正确触发 SHA-256 拒绝并在解压前终止，但脚本缺少有效载荷分类/有限重试与官方备用镜像回退。
   - Run [`49523356541`](https://github.com/xiaokanchengyang/arcx/actions/runs/49523356541)（`4f0bbbe`，`R4-C3`）：**`6/8 PASS`**——Linux 全 4 个 Job（含 `P1-03-01 Linux Deps` `gcc`/`clang` 的 `zlib 1.4` 下载及 `9/9` 本地 HTTP 回归测试）与普通 Windows `MSVC`/`Clang 23.1.7` 全部 `PASS`；仅两个 `P1-03-01 Windows Deps`（`msvc`、`clang`）在 `scripts/test_prepare_archive_deps.ps1` 第 104 行因 PowerShell `$CacheDir:` 变量冒号解析触发 `ParserError` 而提前中止。
   - Run [`49529812007`](https://github.com/xiaokanchengyang/arcx/actions/runs/49529812007)（`210f47a`，`R4-C3-F1`）：**`6/8 PASS`**——Linux 4 个 Job 与普通 Windows `MSVC`/`Clang 23.1.7` 全部 `PASS`；`P1-03-01 Windows Deps`（`msvc`、`clang`）已通过 PowerShell Parser 门禁，但在 `test_prepare_archive_deps.ps1` 中失败——因 `prepare_archive_deps.ps1` 的 `Invoke-DownloadSingleAttempt` 在 Success Output Stream 同时调用 `Write-Output` 输出 `DOWNLOAD_REJECTED` 诊断字符串并返回 `[pscustomobject]`，导致 `$res` 被污染成混合数组而丢失外层诊断分类日志。
2. **`R4` / `R4-C1` / `R4-C2` / `R4-C3` 修复明细：**
   - **全矩阵官方 `LLVM 23.1.7` + 官方 SHA-256 校验与 C-only / C+CXX 双态 `CMakeCache` 解析（[`.github/workflows/ci.yml`](.github/workflows/ci.yml)、[`scripts/verify_linux_cmakecache_clang.sh`](scripts/verify_linux_cmakecache_clang.sh)、[`scripts/test_verify_linux_cmakecache_clang.sh`](scripts/test_verify_linux_cmakecache_clang.sh)）：**
     - **Windows (`windows` + `p1_03_01_windows`)**：彻底删除 `LLVM 23.1.4` / `22.1.8` 回退，统一使用官方 `clang+llvm-23.1.7-x86_64-pc-windows-msvc.tar.xz`（官方 SHA-256：`3e54d03209f260e806a303304766ce1c8451b931f846fbfb94938416c632eac0`）解压至 `C:\arcx-llvm`；
     - **Linux (`linux` + `p1_03_01_linux`)**：改用官方 `LLVM-23.1.7-Linux-X64.tar.xz`（官方 SHA-256：`18d3b71c62d87d2593e10fb8043b2c7484f3467fd2628c0055ff4629bfe48d78`）解压至 `/opt/arcx-llvm`；`verify_linux_cmakecache_clang.sh` 强制检验 `CMAKE_C_COMPILER` 非空/`realpath`/版本 `23.1.7`，对 `CMAKE_CXX_COMPILER` 改为条件校验（存在则严检 `realpath` 与 `23.1.7`，C-only 缺失则显式输出 `CXX_COMPILER=NOT_CONFIGURED`）并**无条件**检验预期 `clang++` 存在且为 `23.1.7`（不篡改根工程 `LANGUAGES C`）；新增 8 项正反回归测试 `test_verify_linux_cmakecache_clang.sh`。
   - **修复 Windows Standalone Consumer `POST_BUILD` DLL 复制及既有消费者 `-fshort-enums` 测试（[`tests/consumer_smoke/CMakeLists.txt`](tests/consumer_smoke/CMakeLists.txt)、[`CMakeLists.txt`](CMakeLists.txt)、[`scripts/verify_p1_03_01_linux.sh`](scripts/verify_p1_03_01_linux.sh)）：**
     - 所有 `default` 与 `shared` Windows `POST_BUILD` 复制均先执行 `make_directory`、复制到完整目标 DLL 文件路径、用 `check_runtime_dll.cmake` 校验存在性并串行同目录拷贝；`static` 消费者无 DLL 复制污染；
     - Linux `GCC` 与 `Clang 23.1.7` 追加 `-DCMAKE_C_FLAGS="-fshort-enums" -DCMAKE_CXX_FLAGS="-fshort-enums"` 验证**既有 `0.1` 公共头（`arcx_version_info` / `arcx_context` / `arcx_error` / `arcx_path_input`）**在消费者独立 `-fshort-enums` 下链接正常构建 ARCX 库运行通过（注：尚未实现的 `D-BM-19` `arcx_capability_enum_name` ABI 将在 `P1-03-02` `T-BM-15` 获批实现后另行实测，不得将本轮既有消费者测试宣称为已测 `D-BM-19` 运行时）。
   - **`R4-C3` `zlib 1.4` 下载异常根因核实与下载可靠性整改（[`scripts/prepare_archive_deps.sh`](scripts/prepare_archive_deps.sh)、[`scripts/prepare_archive_deps.ps1`](scripts/prepare_archive_deps.ps1)、[`scripts/test_prepare_archive_deps.sh`](scripts/test_prepare_archive_deps.sh)、[`scripts/test_prepare_archive_deps.ps1`](scripts/test_prepare_archive_deps.ps1)、[`scripts/mock_dep_http_server.py`](scripts/mock_dep_http_server.py)）：**
     - **实测排查（`2026-12-15T18:37+08:00`）**：直连探测 `https://zlib.net/zlib-1.4.tar.xz` 返回 `HTTP/1.1 200 OK`、`Content-Type: application/x-xz`、`Content-Length: 1320316`、`Last-Modified: Thu, 05 Nov 2026 04:32:10 GMT`、XZ 魔数 `fd377a585a00`、`xz -t` 通过且 `SHA256=4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c`；官方 GitHub 镜像 `https://github.com/madler/zlib/releases/download/v1.4/zlib-1.4.tar.xz` 经 `302` 重定向至 `release-assets.githubusercontent.com` 返回完全逐字节一致的 `1320316` 字节与同一官方 SHA-256。结论：上游 `zlib 1.4` 发布归档未变，Run `49480114681` 系 `zlib.net` 瞬态响应 `12189` 字节非归档/残缺负载且 `curl -fSL --retry 2` 在 HTTP 200 下未重试所致。
     - **Bash / PowerShell 对称加固与 `R4-C3-F1` / `R4-C3-F2` 收口（[`scripts/check_ps_parser.ps1`](scripts/check_ps_parser.ps1)）**：保留 `zlib 1.4` 及官方 SHA-256 `4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c`；引入有限重试（`ARCX_DOWNLOAD_RETRIES=2`）与官方备用源（`https://github.com/madler/zlib/releases/download/v1.4/zlib-1.4.tar.xz`，同 SHA-256 严格校验并完整记录 `DOWNLOAD_FALLBACK_VERIFIED`）；双端统一四类显式失败分类：`HTTP_REQUEST_ERROR`、`DOWNLOAD_CONTENT_INVALID`、`ARCHIVE_INTEGRITY_ERROR`、`HASH_MISMATCH`；`R4-C3-F2` 重构 `Invoke-DownloadSingleAttempt`（通过 `New-DownloadAttemptResult` 严格仅返回 9 字段单一 `[pscustomobject]`，零 `Write-Output` 污染，所有重试失败详情由 `Invoke-FetchAndVerify` 统一打印并在全失败异常中保留），增加 7 项函数输出契约测试（`PS_CONTRACT_TESTS=PASS (7/7 cases)`），扩展 `check_ps_parser.ps1` 覆盖全部 5 个 CI `.ps1` 脚本，补充 `ALL_PROXY`/`all_proxy` 隔离、`mock_dep_http_server.py` `/__healthz` 活性探针与服务端日志输出，以及独立可选 GitHub 真实回退集成测试（`--live-fallback` / `-RunLiveFallbackCheck`，已在 Linux 实测 `LIVE_GITHUB_FALLBACK_TEST=PASS`）。
3. **当前最终验证与收口结论（历史 `49280825916` 保持 `ACCEPTED / PASS`，`R4-C3-F2` 标记为 `技术验证通过`，`OPEN-CI-01` 评估为 `CLOSED / RESOLVED`）：**
   - **云端最终 CI（HEAD `433459f3aabb139f19404639c5b9df2e088deef8` · Run [`49726913464`](https://github.com/xiaokanchengyang/arcx/actions/runs/49726913464)）：** **`8/8 Job PASS`**——`Windows (msvc)`、`Windows (clang 23.1.7)`、`Linux (gcc)`、`Linux (clang 23.1.7)`、`P1-03-01 Windows Deps (msvc)`、`P1-03-01 Windows Deps (clang 23.1.7)`、`P1-03-01 Linux Deps (gcc)`、`P1-03-01 Linux Deps (clang 23.1.7)` 全部 `PASS`，正式收口文档见 [`P1-03-01-R4-CLOSE.md`](P1-03-01-R4-CLOSE.md)。
   - **本机 Linux（`R4-C3-F2`）**：[`verify_p1_03_01_linux.sh`](scripts/verify_p1_03_01_linux.sh) 全量通过（GCC + Clang 23.1.7 `PORTABLE` 13/13、`SYSTEM` 2/2、`BZIP2_OFF_TOGGLE` 2/2、`30/30` ELF、`LDD_STATIC_ISOLATION_OK`、`-fshort-enums`、8/8 `CMakeCache` 回归、9/9 下载回归 + 独立 `LIVE_GITHUB_FALLBACK_TEST=PASS`），以及 Clang 23.1.7 `ASan+UBSan`（13/13）、零 suppression `TSan`（11/11）、C11/C++17 独立 `find_package(arcx)` 全套消费者通过。
   - **本机 Windows（`2026-12-16T13:05:43+08:00`，`R4-C3-F2` 全量实测，MSVC `19.52.37032.0` + `LLVM Clang 23.1.7` [`D:\change\LLVM\bin\clang.exe`]）**：Windows 端在 [`scripts/test_prepare_archive_deps.ps1`](scripts/test_prepare_archive_deps.ps1) 第 479 行 Case 6 正则补充多行匹配标记 `(?s)` 后，[`verify_p1_03_01_windows.ps1`](scripts/verify_p1_03_01_windows.ps1) 全量通过——5 份 CI PowerShell 脚本静态解析全过（`POWERSHELL_PARSE_PASS` 5/5）、`PS_CONTRACT_TESTS=PASS (7/7 cases)`、`DEP_REGRESSION_PASS=9/9`、`WINDOWS_DEP_REGRESSION_PASS=9/9`、交叉工具链前缀拒绝（`WIN_CROSS_TOOLCHAIN_REJECT=PASS`）、源码篡改拒绝+自动恢复+全量复核（`WIN_SRC_TAMPER_REJECT` / `REEXTRACT` / `REVERIFY=PASS`），以及 MSVC 与 Clang 23.1.7 双链路 `SYSTEM` 拒绝（`utf8proc` + `libarchive`）、`PORTABLE` 构建、`13/13` CTest、`C2_03_BYTES_PER_BLOCK_ZERO=PASS`、`LIBARCHIVE_CMAKECACHE_AUDIT=PASS`、`30/30` PE 导出符号审计、5 组独立 `find_package(arcx)` C11/C++17 消费者验证全通过（`msvc_OVERALL=PASS`, `clang_OVERALL=PASS`）；另于 `2026-12-16T13:20:36+08:00` 同步复测 [`verify_p1_02b_windows.ps1`](scripts/verify_p1_02b_windows.ps1) 全通（`msvc_OVERALL=PASS`, `clang_OVERALL=PASS`）：
     - `win-msvc`：`archive.lib` `c95a5a1967aaf0430c18a4854d5c9a8c23d1375c27c3fb1cbb9ee8b2dd4d457a`，`libzs.lib` `04532e9e1c33c030bb92092a683c39748137bb208e931d7b0e8464d24f5e29c8`，`zstd_static.lib` `c1249115e05860a6cce0c3c26e9a59915cde56c7b69fef52133d5dfd36b6775e`，`lzma.lib` `c11ab948161ed62187bd5901d0619f16392e6fbbb182f444de5eec88b1374ba`，`lz4.lib` `47a14424086b40d377d1044ba274962ad453c9063e8e9543e393b1af8a2c083a`，`bz2.lib` `733f0f0a26e46cbc4e1fbbebe1cba893612be98dbf46eeefcea9761693f4fec6`；
     - `win-clang`（`clang 23.1.7`）：`archive.lib` `2f933f90af121243452485ebc426a348573da81293a957c31490d16b9584beaf`，`zs.lib` `0e0a6c5f92743d56e3b7518d246379f7b68e0e83d1edc4e81dc391691e5b8117`，`zstd_static.lib` `e31facf5b009f5a156dc10d787035cee586c46adc8f444ca4decc5f84b60e0cc`，`lzma.lib` `ad743963767bf2a9030096dd8fb2c2e5b3bf946155ad41a9e8855535e40eedc2`，`lz4.lib` `1f34f75d2f891bd9d640e055e81d5a8152ced415605a2310221487081f3a9c5d`，`bz2.lib` `df6b3d9f7de26da175b3470d2c2e3645c211c0fd1732de5c831988083adb4913`。
   - **最终收口与独立剩余风险：** `R4-C3-F2` 已经在 Linux、Windows 本机及 GitHub Actions Run [`49726913464`](https://github.com/xiaokanchengyang/arcx/actions/runs/49726913464)（**`8/8 Job PASS`**）完成技术验证与正式收口；`OPEN-CI-01` 已关闭（`LLVM 23.1.7` 官方 SHA-256 全矩阵统一），`utf8proc 2.12.0` URL 已同步对齐官方 Release 资产地址 `releases/download/v2.12.0/utf8proc-2.12.0.tar.gz`（SHA-256 保持 `a393fbef...` 不变，`bzip2 1.0.8` 官方 SHA-256 保持 `UNRESOLVED`），其余独立剩余风险单独列示于 [`P1-03-01-R4-CLOSE.md`](P1-03-01-R4-CLOSE.md) §6。
