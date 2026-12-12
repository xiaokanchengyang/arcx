# ARCX P1-03-01 LibArchive 依赖工程与跨平台静态集成报告

- **当前分支**：`phase1-p1-02b-path-engine`
- **基线提交**：`df91476f8462844b246a5db754d5c205cdfbee48`（GitHub Actions Run `48944499124`：Linux GCC/Clang、Windows MSVC/Clang 4/4 PASS）
- **当前状态**：**`P1-03-01 DEPENDENCY INTEGRATION — IMPLEMENTED / VALIDATION REQUIRED`**
- **公共 ABI 冻结状态**：`ARCX_API_FROZEN == 0`（精确 **30** 个正式导出符号不变，零 `Backend Manager` API 或 C 业务源码引入）
- **边界核验**：`src/libarcx/backend/`、`src/libarcx/capability/`、`include/arcx/capability.h` 均不存在（`ABSENT`）；`<archive.h>` 未出现在 `include/arcx/` 任何公共头文件中。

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
| `utf8proc`（既有） | `2.12.0` | `https://github.com/JuliaStrings/utf8proc/archive/refs/tags/v2.12.0.tar.gz` | SHA-256: `a393fbef160835fb315bc3e91ba8d86f7a73a7cec9e6198b6c60b848b498bfeb` | `MIT` | `third_party/licenses/utf8proc-2.12.0-LICENSE.md` |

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
| `C2-03` (`archive_write_set_bytes_per_block(a, 0)`) | **`PASS`** (`C2_03_bytes_per_block_0 set=0 open=0 err=none`) | **`PASS`** (`C2_03_bytes_per_block_0 set=0 open=0 err=none`) |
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

#### Linux 专项开关与负向检查（实测全部 `PASS`）

1. **`ENABLE_BZIP2=OFF` 开关验证**（`linux-gcc` 独立前缀）：`12` 文件 manifest，测试实测输出 `codec_bzlib=(null)`，`P1_03_01_DepSmoke` `2/2` PASS。
2. **`SYSTEM` 模式离线发现**（本机 Arch 系统 `/usr/include` + `/usr/lib/libarchive.so`）：`SYSTEM offline verified (ver=3008011)`，`C2_03_bytes_per_block_0 set=0 open=0 err=none`，`2/2` PASS。
3. **跨工具链前缀拒绝**：`gcc` 指向 `third_party/staged/linux-clang` -> `rc=1`（`cross-contamination`）。
4. **缺失阶段目录拒绝**：未准备前缀 -> `rc=1`（`Missing offline verified libarchive staged prefix`）。
5. **篡改 `.a` SHA-256 拒绝**：损坏副本 `lib/libarchive.a` -> `rc=1`（`Staged dependency SHA-256 integrity mismatch`）。
6. **损坏缓存包哈希拒绝**：篡改缓存 tarball 后 `prepare_archive_deps.sh` 离线拒绝对外解包（`rc=1`, `Hash mismatch`）。

### 4.2 Windows 本机实测结果（MSVC + LLVM Clang，完全离线 `PASS`）

日志目录：[`tests/phase1/p1_03_01_reports/`](tests/phase1/p1_03_01_reports/)（`p1_03_01_win_summary.log`、`p1_03_01_win_msvc.log`、`p1_03_01_win_clang.log`；执行脚本：[`scripts/verify_p1_03_01_windows.ps1`](scripts/verify_p1_03_01_windows.ps1)）

| 验证项 | `win-msvc` (`MSVC 19.52.37029.0` / `VS 14.52.37025`) | `win-clang` (`LLVM Clang 23.1.4`) |
| :--- | :--- | :--- |
| `prepare_archive_deps.ps1 -Mode offline` | **PASS**（`LIBARCHIVE_CMAKECACHE_AUDIT=PASS`） | **PASS**（`LIBARCHIVE_CMAKECACHE_AUDIT=PASS`） |
| Windows `SYSTEM + ARCX_ENABLE_LIBARCHIVE=ON` 拒绝 | **PASS**（`msvc_WIN_SYSTEM_REJECT=PASS (rc=1)`，匹配 `UNSUPPORTED`） | **PASS**（`clang_WIN_SYSTEM_REJECT=PASS (rc=1)`，匹配 `UNSUPPORTED`） |
| `PORTABLE` + `ARCX_ENABLE_LIBARCHIVE=ON` 配置/编译 | **PASS**（`CONFIGURE_RC=0`, `BUILD_RC=0`） | **PASS**（`CONFIGURE_RC=0`, `BUILD_RC=0`） |
| 完整 CTest（含 `P1_03_01_DepSmokeC11` & `Cpp17`） | **PASS** (`13/13 tests passed, 0 failed`) | **PASS** (`13/13 tests passed, 0 failed`) |
| 运行时 `archive_version_details()` & `crypto_cng` | `libarchive 3.8.11 zlib/1.4 liblzma/5.8.5 bz2lib/1.0.8 liblz4/1.10.0 libzstd/1.5.7 cng/2.0 libb2/bundled`（`crypto_cng=2.0`） | `libarchive 3.8.11 zlib/1.4 liblzma/5.8.5 bz2lib/1.0.8 liblz4/1.10.0 libzstd/1.5.7 cng/2.0 libb2/bundled`（`crypto_cng=2.0`） |
| `C2-03` (`archive_write_set_bytes_per_block(aw, 0)`) | **`PASS`** (`C2_03_bytes_per_block_0 set=0 open=0 err=none`) | **`PASS`** (`C2_03_bytes_per_block_0 set=0 open=0 err=none`) |
| PE 导出白名单（`arcx.dll`, `test_export_visibility.dll`, `test_p1_03_01_dep_visibility.dll`） | **PASS**（3/3 DLL 精确 **30/30**，`0` 第三方/内部泄漏） | **PASS**（3/3 DLL 精确 **30/30**，`0` 第三方/内部泄漏） |
| 公共 `find_package` 消费者（`tests/consumer_smoke`） | **PASS**（6/6 目标全过） | **PASS**（6/6 目标全过） |
| 跨工具链前缀污染拒绝 | **PASS**（`WIN_CROSS_TOOLCHAIN_REJECT=PASS (rc=1)`：`cl` 指向 `staged/win-clang` 被拒绝） | 同左 |

#### Windows 实际产出静态库文件名与 SHA-256（实机 `.arcx_deps_provenance.json`）

> 注：同一 `zlib 1.4` 源码在 `win-msvc` 下默认产物为 **`lib/libzs.lib`**，而在 `win-clang` 下为 **`lib/zs.lib`**；`Resolve-InstalledLib` 与 `ArcxDependencies.cmake` 已精确按工具链映射验证，无任何文件名猜测。

- **`win-msvc`（`cl 14.52.37025`）**：
  - `lib/archive.lib`: `2b1bc8c188dc5331472b0ad1e88649888f2fdbd805858142b017ff5b60f768ee`
  - `lib/libzs.lib`: `dfaa584a4461b1117ea3e5fecf24fd3d8fe1df94e4e23a67fcbc81f6d5551b6e`
  - `lib/zstd_static.lib`: `76bc36806c294ce9e9be5db3664cd1a9900492e3f8255d2aeb6529e2b0b57c9d`
  - `lib/lzma.lib`: `a4ccfff1b64522da51f1e5ae53feb42d7930b71e968a0d9f6e6f607bcd8ab69e`
  - `lib/lz4.lib`: `0f60f0bc890ba3b472d9bfb1d912f0729922eccfd9bf2c2a997d2f0f9efe2e14`
  - `lib/bz2.lib`: `3611ee071eb956d89382ed6b35de4669273b3ceb2fc16a6ce7fc1feedd2336cd`
- **`win-clang`（`LLVM Clang 23.1.4`）**：
  - `lib/archive.lib`: `0bfdf7cfd4dceb9d87eb2576f892ef151ebd37b5d28e92316125da15db441ee7`
  - `lib/zs.lib`: `bbe8eb8dceb49a5400efadcbedfee7b081eef97e4a9a4fe31ba5ef4a868741e9`
  - `lib/zstd_static.lib`: `1844e45982e78e6bc27241ae0894dad2ced36e0d7507319d9f2d309b8b52b94e`
  - `lib/lzma.lib`: `772b1cd154e6bdb12a972d67cffa6a8b873e4bcdc8b3f6ffd88d168db4cfbacd`
  - `lib/lz4.lib`: `d5a858f78101d39efca2ce0a4a20532d444f2707ce11f00a9ad15d061f7b2bc1`
  - `lib/bz2.lib`: `083a447a573b824bd9d1b19b1778464a20b29a6c614fa5ebe6d06a959e76c7ce`

### 4.3 GitHub Actions 云端 CI 状态

| 验证维度 | 状态 | 说明 |
| :--- | :--- | :--- |
| GitHub Actions `p1_03_01_linux`（`gcc` / `clang` + ASan/UBSan） | **`TO_VALIDATE`** | 已在 [`.github/workflows/ci.yml`](.github/workflows/ci.yml) 定义完整流水线，等待推送并取得真实 Run URL。 |
| GitHub Actions `p1_03_01_windows`（`msvc` / `clang`） | **`TO_VALIDATE`** | 同上（注意云端 runner 将在 `23.1.4` 返回 404 时回退安装 LLVM `22.1.8`，本机实测为 `23.1.4`）。 |

---

## 5. 遗留风险与后续门槛

- **Phase 0 遗留开放项（保持原状态不变）**：`OPEN-01`（Linux locale `PARTIAL`）、`OPEN-02`（libarchive ZIP `tzset`/libc TSan `PARTIAL / TO_VALIDATE`）、`OPEN-03`（macOS APFS/dylib `DEFERRED`）、`OPEN-04`（名称合规/安全通道 `NOT_TESTED / PLANNED`）、`OPEN-CI-01`（Windows LLVM 安装包缺少上游 SHA-256 校验 `OPEN`）。
- **`P1-03-01` 验收放行条件**：本机四工具链（Linux GCC/Clang + Windows MSVC/LLVM Clang 23.1.4）已全部实测 `PASS`；须待推送并取得 GitHub Actions `p1_03_01_linux` 与 `p1_03_01_windows` 真实 Run URL 并更新第 4.3 节后，方可标记 `P1-03-01 ACCEPTED / PASS` 并进入 `P1-03-02`（开工 `P1-03-02` 前仍须履行 `C2-05` 规定的 8 个 Backend Manager 公开符号复审批复门槛）。
