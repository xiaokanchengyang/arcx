# ARCX P1-03-01-R4 正式收口报告

- **报告状态：** **`P1-03-01 R4 TECHNICAL VERIFICATION PASS / CLOSED`**（保留历史 `R3` `ACCEPTED / PASS` 验收基线；`R4-C3-F2` 已完成全矩阵 8/8 云端 CI 验收）
- **仓库 / 分支：** `https://github.com/xiaokanchengyang/arcx` · `phase1-p1-02b-path-engine`
- **当前 HEAD：** `433459f3aabb139f19404639c5b9df2e088deef8`
- **最新 CI Run：** [`49726913464`](https://github.com/xiaokanchengyang/arcx/actions/runs/49726913464)（**`8/8 Job PASS`**）
- **历史 R3 首次验收基线：** `6335db885342f61d570752d106c549170ed0eaf0` · Run [`49280825916`](https://github.com/xiaokanchengyang/arcx/actions/runs/49280825916)（`8/8 ACCEPTED / PASS`，收口 `68184db`）
- **公共 ABI 红线：** `ARCX_API_FROZEN == 0`（精确 **30** 个导出符号不变；`include/arcx/capability.h`、`src/libarcx/backend/`、`src/libarcx/capability/` 均不存在）

---

## 1. R4 完整修复与 CI 演化历史（保留全部历史追溯）

| 轮次 | Commit | GitHub Actions Run | CI 结果 | 问题根因与修复内容 |
|---|---|---|---|---|
| **Pre-R4 (`P1-03-01` 初版)** | `f9fc3cc` | [`48966321015`](https://github.com/xiaokanchengyang/arcx/actions/runs/48966321015) | `7/8 PARTIAL` | `P1-03-01 Windows Deps (clang)` 在 `p1_03_01_dep_smoke_c11 POST_BUILD` 因目标目录不存在/并发复制竞态失败；`R1-01` 补 `make_directory` + 依赖串行化。 |
| **`R1`** | `bdf9f62` | [`49249113575`](https://github.com/xiaokanchengyang/arcx/actions/runs/49249113575) | `6/8 PARTIAL` | 两个 Windows Deps Job 在 `& .\scripts\prepare_archive_deps.ps1 -FailOnSrcMismatch` 触发预期 `throw` 终止异常时未被当前会话捕获退出码而提前失败；`R2` 改用独立 `pwsh` 子进程。 |
| **`R2`** | `1f6dd14` | [`49267473956`](https://github.com/xiaokanchengyang/arcx/actions/runs/49267473956) | `6/8 PARTIAL` | Windows Deps 在 `Invoke-WinSysCheck` 因 CMake 80 列折行导致单行正则未匹配 `... is UNSUPPORTED on Windows`；`R3` 改为空白规范化后 `.Contains()` 精确短语匹配。 |
| **`R3`（首次 8/8 验收基线）** | `6335db8` | [`49280825916`](https://github.com/xiaokanchengyang/arcx/actions/runs/49280825916) | **`8/8 ACCEPTED / PASS`** | 全 8 Job 通过；因云端 Windows `LLVM 23.1.4` 404 回退至 `LLVM 22.1.8` 且缺官方 SHA-256 校验，记录 **`OPEN-CI-01`** 保持 `OPEN`。 |
| **Pre-R4 (`2770e7f`)** | `2770e7f` | [`49438292420`](https://github.com/xiaokanchengyang/arcx/actions/runs/49438292420) | `FAIL` (`Windows Clang`) | `tests/consumer_smoke/CMakeLists.txt` `find_package` 消费者 `POST_BUILD` 复制 `arcx.dll` 到不存在的 `build_smoke` 子目录失败；暴露 Windows `LLVM 22.1.8` 回退与 Linux `apt install clang` 版本未锁定问题。 |
| **`R4`** | `5b38d27` | [`49447105013`](https://github.com/xiaokanchengyang/arcx/actions/runs/49447105013) | `6/8 PASS` | 双端全面切换为官方 `LLVM 23.1.7` + 官方 SHA-256（删除 `22.1.8` 回退）并修复消费者 DLL 复制；两个 Linux Clang Job（`152211000648`、`152211000716`）因 `grep -qxF "CMAKE_C_COMPILER:FILEPATH=..."` 不兼容 `:STRING=` 而失败。 |
| **`R4-C1`** | `9b39e96` | [`49450586106`](https://github.com/xiaokanchengyang/arcx/actions/runs/49450586106) | `7/8 PASS` | `P1-03-01 Linux Deps (clang)` 通过；`Linux (clang)` `Verify Linux SYSTEM Mode` 失败——因根项目 `project(arcx VERSION 0.1.0 LANGUAGES C)` 仅启用 C 时 `build_sys/CMakeCache.txt` 无 `CMAKE_CXX_COMPILER`，而校验脚本强制要求 C/CXX 同时存在。 |
| **`R4-C2`** | `35c3c5a` | [`49480114681`](https://github.com/xiaokanchengyang/arcx/actions/runs/49480114681) | `7/8 PASS` | [`scripts/verify_linux_cmakecache_clang.sh`](scripts/verify_linux_cmakecache_clang.sh) 修复 C-only 条件校验 CXX 并通过 8 项回归；`P1-03-01 Linux Deps (clang)` 因 `https://zlib.net/zlib-1.4.tar.xz` 瞬态返回 `12189` 字节非归档负载（`SHA256=136df6cb...`）触发严格拒绝但缺少有效载荷分类/重试/官方备用镜像而失败。 |
| **`R4-C3`** | `4f0bbbe` | [`49523356541`](https://github.com/xiaokanchengyang/arcx/actions/runs/49523356541) | `6/8 PASS` | Bash/PS 新增 4 类失败分类、有限重试与 GitHub 官方备用镜像校验及 9 项本地 HTTP Mock 回归（Linux 4/4 `PASS`）；两个 Windows Deps Job 在 `test_prepare_archive_deps.ps1` 第 104 行因 `$CacheDir:` 插值语法报错 `ParserError` 中止。 |
| **`R4-C3-F1`** | `210f47a` | [`49529812007`](https://github.com/xiaokanchengyang/arcx/actions/runs/49529812007) | `6/8 PASS` | 修复 `$CacheDir:` 并引入 `check_ps_parser.ps1` 门禁；Windows Deps 在 `test_prepare_archive_deps.ps1` 失败，因 `prepare_archive_deps.ps1` 的 `Invoke-DownloadSingleAttempt` 同时 `Write-Output` 诊断字符串并返回 `[pscustomobject]`，污染了 `$res` 返回流。 |
| **`R4-C3-F2`（本轮最终收口）** | `42a7bc7` -> **`433459f`** | [**`49726913464`**](https://github.com/xiaokanchengyang/arcx/actions/runs/49726913464) | **`8/8 PASS`** | `42a7bc7` 重构 `New-DownloadAttemptResult`（9 字段单一对象，零 `Write-Output` 污染）、7/7 PS 函数契约测试、5/5 PS 解析门禁、`/__healthz` Mock 服务探针与 `ALL_PROXY`/`NO_PROXY` 隔离；`433459f` 合并 Windows 实测对 `test_prepare_archive_deps.ps1` 第 479 行 Case 6 补充 `(?s)` 多行正则后触发 Run `49726913464`，**全部 8/8 Job PASS**。 |

---

## 2. 最新 8/8 云端 CI 验证矩阵（Run `49726913464` · HEAD `433459f3aabb139f19404639c5b9df2e088deef8`）

Run URL：https://github.com/xiaokanchengyang/arcx/actions/runs/49726913464（对应提交 `433459f3aabb139f19404639c5b9df2e088deef8`，GitHub Job IDs：`153183561355`、`153183561636`、`153183561719`、`153183561797`、`153183561804`、`153183561815`、`153183561854`、`153183561908`）

| GitHub Actions Job | 运行工具链 / 模式 | 核心验证覆盖 | 结论 |
|---|---|---|---|
| **`Windows (msvc)`** | Windows x64 `MSVC cl` | `prepare_utf8proc.ps1`、`SYSTEM` 拒绝、`PORTABLE` 构建、`11/11` CTest、`30/30` PE 导出、C11/C++17 消费者（default/shared/static DLL 复制） | **`PASS`** |
| **`Windows (clang)`** | 官方 `clang+llvm-23.1.7-x86_64-pc-windows-msvc.tar.xz`（SHA-256 `3e54d032...`） | 无回退 `LLVM 23.1.7` 路径与版本硬校验、`utf8proc`、`PORTABLE`、`11/11` CTest、`30/30` PE 导出、独立消费者 DLL 复制与运行 | **`PASS`** |
| **`Linux (gcc)`** | Ubuntu `GCC` | `prepare_utf8proc.sh`、旧 `SYSTEM < 2.12.0` 负向拒绝、`PORTABLE` & `SYSTEM`、`pkg-config --static`、C11/C++17 消费者、`ASan+UBSan`、零 suppression `TSan`、`30/30` ELF | **`PASS`** |
| **`Linux (clang)`** | 官方 `LLVM-23.1.7-Linux-X64.tar.xz`（SHA-256 `18d3b71c...`） | `LLVM 23.1.7` 硬校验、8/8 `verify_linux_cmakecache_clang.sh` C-only/CXX 回归、`PORTABLE` & `SYSTEM`（C-only `CMakeCache`）、`ASan+UBSan`、零 suppression `TSan`、`30/30` ELF | **`PASS`** |
| **`P1-03-01 Windows Deps (msvc)`** | Windows x64 `MSVC cl` | 5/5 PS 解析门禁、`prepare_archive_deps.ps1 -Mode download`、7/7 函数契约 + 9/9 下载回归、离线编译 6 依赖、`WIN_SRC_TAMPER_*` 三步闭环、独立 `utf8proc`/`libarchive` `SYSTEM` 拒绝、`PORTABLE` `13/13` CTest、`C2_03_BYTES_PER_BLOCK_ZERO=PASS`、`30/30` PE 导出、消费者 | **`PASS`** |
| **`P1-03-01 Windows Deps (clang)`** | 官方 `LLVM 23.1.7`（SHA-256 `3e54d032...`） | 5/5 PS 解析门禁、`prepare_archive_deps.ps1 -Mode download`、7/7 契约 + 9/9 回归、`LLVM 23.1.7` 离线构建 6 依赖、`WIN_SRC_TAMPER_*`、`SYSTEM` 双拒绝、`13/13` CTest、`C2_03=PASS`、`30/30` PE 导出、C11/C++17 消费者 | **`PASS`** |
| **`P1-03-01 Linux Deps (gcc)`** | Ubuntu `GCC` | `prepare_archive_deps.sh --download`、9/9 下载回归、离线编译、`ENABLE_BZIP2=OFF` 隔离、源码篡改恢复、系统 `libarchive-dev` `SYSTEM`、`PORTABLE` `13/13` CTest、`30/30` ELF、`ASan+UBSan` | **`PASS`** |
| **`P1-03-01 Linux Deps (clang)`** | 官方 `LLVM 23.1.7`（SHA-256 `18d3b71c...`） | `LLVM 23.1.7` 校验、`prepare_archive_deps.sh --download`（含重试+备用源防御）、9/9 回归、离线构建、源码篡改恢复、`SYSTEM`、`PORTABLE` `13/13` CTest、`30/30` ELF、`ASan+UBSan` | **`PASS`** |

---

## 3. 四平台本机构建、Sanitizer 与消费者实测证据

### 3.1 Linux 本机实测（`R4-C3-F2`）
- **`scripts/verify_p1_03_01_linux.sh`：** `ALL_LINUX_P1_03_01_CHECKS=PASS`
  - `linux-gcc`（`gcc (GCC) 16.2.1 20260810`）：`PORTABLE` **`13/13` CTest**（含 `C2_03_BYTES_PER_BLOCK_ZERO=PASS`）、`30/30` ELF 导出、`LDD_STATIC_ISOLATION_OK`、`SYSTEM`（`2/2`）、`ENABLE_BZIP2=OFF`（`2/2`）、C11/C++17 消费者（含 `-fshort-enums` 针对既有 `0.1` 符号链通）。
  - `linux-clang`（`clang version 23.1.7`）：`PORTABLE` **`13/13` CTest**、`30/30` ELF 导出、`LDD_STATIC_ISOLATION_OK`、`8/8` `CMakeCache` 回归、`-fshort-enums` 消费者（针对既有 `0.1` 符号）。
- **Linux Sanitizer（Clang `23.1.7`）：**
  - `ASan + UBSan`：**`13/13` PASS**；
  - `TSan`：**零 suppression `11/11` PASS**（`LINUX_SANITIZERS_F2=PASS`；注：本次为既定 P1-02B + P1-03-01 核心套件数量 `11/11`）。
- **Linux 下载器与真实网络回退回归（`./scripts/test_prepare_archive_deps.sh --live-fallback`）：**
  - 本地 HTTP Mock 回归：**`DEP_REGRESSION_PASS=9/9`** / **`LINUX_DEP_REGRESSION_PASS=9/9`**；
  - 真实网络 GitHub Fallback 集成测试（主源 mock 故障后实时回退至 `https://github.com/madler/zlib/releases/download/v1.4/zlib-1.4.tar.xz` 并严格校对官方 SHA-256）：**`LIVE_GITHUB_FALLBACK_TEST=PASS`**。

### 3.2 Windows 本机实测（`2026-12-16T13:05:43+08:00` / `13:20:36+08:00`）
- **环境：** `Microsoft Windows NT 10.0.26300.0`、`cmake 4.3.1-msvc1`、`ninja 1.13.2`、`MSVC 19.52.37032.0` (`cl.exe` `14.52.37025`)、`LLVM Clang 23.1.7`（`D:\change\LLVM\bin\clang.exe`，commit `6532c21545b74e8dbc62183785d397da73e2442e`）、Python `3.12.10`。
- **[`verify_p1_03_01_windows.ps1`](scripts/verify_p1_03_01_windows.ps1)（日志：[`p1_03_01_win_summary.log`](tests/phase1/p1_03_01_reports/p1_03_01_win_summary.log)、[`p1_03_01_win_msvc.log`](tests/phase1/p1_03_01_reports/p1_03_01_win_msvc.log)、[`p1_03_01_win_clang.log`](tests/phase1/p1_03_01_reports/p1_03_01_win_clang.log)）：**
  - PowerShell 静态语法门禁：**`POWERSHELL_PARSE_PASS` 5/5**（`prepare_archive_deps.ps1`、`test_prepare_archive_deps.ps1`、`prepare_utf8proc.ps1`、`verify_p1_03_01_windows.ps1`、`check_ps_parser.ps1`）；
  - 函数契约测试：**`PS_CONTRACT_TESTS=PASS (7/7 cases)`**；
  - Mock HTTP 回归：**`DEP_REGRESSION_PASS=9/9`** / **`WINDOWS_DEP_REGRESSION_PASS=9/9`** / **`WIN_ARCHIVE_DEP_DOWNLOAD_REGRESSION=PASS`**；
  - 负向与恢复测试：`WIN_CROSS_TOOLCHAIN_REJECT=PASS (rc=1)`、`WIN_SRC_TAMPER_REJECT=PASS (rc=1)`、`WIN_SRC_TAMPER_REEXTRACT=PASS`、`WIN_SRC_MANIFEST_REVERIFY=PASS`；
  - `msvc` & `clang 23.1.7` 双工具链：`WIN_UTF8PROC_SYSTEM_REJECT=PASS (rc=1)`、`WIN_LIBARCHIVE_SYSTEM_REJECT=PASS (rc=1)`、`LIBARCHIVE_CMAKECACHE_AUDIT=PASS`、**`13/13` CTest**（含 `C2_03_BYTES_PER_BLOCK_ZERO=PASS`）、**3/3 DLL 精确 `30/30` PE 白名单**（`PE_EXPORT_WHITELIST=PASS (30/30 exact symbols verified)`）、5 组独立 `find_package(arcx)` C11/C++17 消费者 `PASS`；总体 **`msvc_OVERALL=PASS`、`clang_OVERALL=PASS`**。
- **[`verify_p1_02b_windows.ps1`](scripts/verify_p1_02b_windows.ps1)（本机未追踪输出 `win_logs/p1_02b_win_summary.log`，`2026-12-16T13:20:36+08:00`）：**
  - 使用 `MSVC 19.52` + `LLVM Clang 23.1.7` 同步复测全通：**`msvc_OVERALL=PASS`、`clang_OVERALL=PASS`**。（注：Git 追踪的历史文件 [`tests/phase1/p1_02b_reports/p1_02b_win_summary.log`](tests/phase1/p1_02b_reports/p1_02b_win_summary.log) 保留 `2026-12-12` `LLVM 23.1.4` 原始归档未改写。）

---

## 4. 最终依赖完整性证据核验（严格区分四类验证口径）

> **口径声明：** 仓库内 `third_party/staged/*` 构建采用 `third_party/cache/` 离线已校验归档；**绝不**将离线缓存构建误述为“每次实时联网下载”。

### 4.1 四类验证区分对照

| 验证类型 | 执行时机 / 命令 | 实际证明边界 |
|---|---|---|
| **(1) 真实网络下载验证** | 1) GitHub Actions `P1-03-01 {Linux,Windows} Deps` 执行 `prepare_archive_deps.{sh,ps1}` `--download` / `-Mode download` 及 LLVM `23.1.7` 在线拉取；<br>2) Linux 本机 `./scripts/test_prepare_archive_deps.sh --live-fallback`（`LIVE_GITHUB_FALLBACK_TEST=PASS`）与 `2026-12-15` `zlib.net` / `github.com` 直连探针 | 实证官方 URL 与 GitHub Release 备用镜像在网络下返回一致字节流并通过官方 SHA-256 / SHA-512；主源模拟失败后能正确回退官方备用源并复核 SHA-256。 |
| **(2) 已有离线缓存包校验** | 本机 `third_party/cache/` 6 个压缩包直接核验 `sha256sum` / `sha512sum` + `third_party/utf8proc` 4 文件逐一哈希 | 证明本地缓存包逐比特等于上游锁定摘要（完全零联网）。 |
| **(3) 解压源码树 Manifest & 许可证核验** | `.arcx_src_manifest.sha256` + `prepare_archive_deps.{sh,ps1}` 篡改拒绝/恢复复核 + `third_party/licenses/` + SPDX 2.3 SBOM | 证明解压后的每个源码常规文件完整未篡改，且许可证原件与 `bzip2_1.0.8_CMakeLists.txt` 包装未被污染。 |
| **(4) 静态库编译与 Provenance 校验** | 4 工具链离线编译后生成 `third_party/staged/<tc>/.arcx_deps_provenance.json` (`p1-03-01-v2`) 与 `.arcx_deps_manifest.sha256`，并在 `CMake` configure 阶段强制校验 | 证明 `libarchive.a`/`archive.lib` 及 5 编解码静态库产物哈希、工具链身份归属（禁跨工具链混用）、版本号与零外部动态依赖隔离。 |

### 4.2 7 项第三方依赖摘要、源码 Manifest 与四工具链静态库实测清单

| 依赖 | 版本 | 官方预期归档摘要（本机 `third_party/cache/` 实核一致） | 源码文件数 / `source_manifest_hash` | 许可证（`third_party/licenses/`） | 四工具链静态库 SHA-256（来自 `.arcx_deps_provenance.json`） |
|---|---|---|---|---|---|
| **`zlib`** | `1.4` | **SHA-256**：`4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c` | `263` / `87029aee0ed8d8e65433edccbb193fbe974f38f3a34bb35dff6088fdd2d3df4a` | `Zlib` (`zlib-1.4-LICENSE`) | - `linux-gcc` (`lib/libz.a`): `1504047e5c3ac701fd089147d36b9aba5ce7d74c3e91253055205a027b982d58`<br>- `linux-clang` (`lib/libz.a`): `2001f108403512e0f651981c1fc63588f4a2591ff32d20ab22f859bf5bb0df22`<br>- `win-msvc` (`lib/libzs.lib`): `04532e9e1c33c030bb92092a683c39748137bb208e931d7b0e8464d24f5e29c8`<br>- `win-clang` (`lib/zs.lib`): `0e0a6c5f92743d56e3b7518d246379f7b68e0e83d1edc4e81dc391691e5b8117` |
| **`zstd`** | `1.5.7` | **SHA-256**：`eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3` | `637` / `ed6bcb1b27282d9ef6f5bcb6df79b78736bc2f70aacf15fb7e02d43f2ea4518e` | `BSD-3-Clause` (`zstd-1.5.7-LICENSE`) | - `linux-gcc` (`lib/libzstd.a`): `49b3b09642404a15786c0d9e97a43efe7477917b316893c0bd9c3e31278f7eb4`<br>- `linux-clang` (`lib/libzstd.a`): `8d6b7d9d8e5d2659fc35e45dc41fa63b9c657c0fe71ac47c9108e6c0a85f585a`<br>- `win-msvc` (`lib/zstd_static.lib`): `c1249115e05860a6cce0c3c26e9a59915cde56c7b69fef52133d5dfd36b6775e`<br>- `win-clang` (`lib/zstd_static.lib`): `e31facf5b009f5a156dc10d787035cee586c46adc8f444ca4decc5f84b60e0cc` |
| **`xz`** | `5.8.5` | **SHA-256**：`753b33d20371fc0765e202763ef7771000b255fcb0b73951cf8c2baa86be47d2` | `688` / `aca4a12eed9c7ad7865b1aec0be49c85b0ee3ec0b0e5dc657038d45a508e0783` | `0BSD` (`xz-5.8.5-COPYING` / `.0BSD`) | - `linux-gcc` (`lib/liblzma.a`): `fb57f8d39b41ec2751e161125e56124024a3e7651c7309e6212634afdfc64a30`<br>- `linux-clang` (`lib/liblzma.a`): `76193a65ef7cdbf55324b7871332caeff8559c30918f002894e40f49778924b6`<br>- `win-msvc` (`lib/lzma.lib`): `c11ab948161ed62187bd5901d0619f16392e6fbbb182f444de5eec88b1374ba4`<br>- `win-clang` (`lib/lzma.lib`): `ad743963767bf2a9030096dd8fb2c2e5b3bf946155ad41a9e8855535e40eedc2` |
| **`lz4`** | `1.10.0` | **SHA-256**：`537512904744b35e232912055ccf8ec66d768639ff3abe5788d90d792ec5f48b` | `208` / `7278ea21c7beb3799d5c6548ceb267c1f6dc7fdae21146adc9244003e1903c29` | `BSD-2-Clause` (`lz4-1.10.0-LICENSE`) | - `linux-gcc` (`lib/liblz4.a`): `15d9511265f88cf06668ef58feadaab30583fee4013429af3419fa700b80ca9f`<br>- `linux-clang` (`lib/liblz4.a`): `d2ae0f7db3f8dd54f81218ed5b3733ca1ee407e844b087918ec173ee2c24aab5`<br>- `win-msvc` (`lib/lz4.lib`): `47a14424086b40d377d1044ba274962ad453c9063e8e9543e393b1af8a2c083a`<br>- `win-clang` (`lib/lz4.lib`): `1f34f75d2f891bd9d640e055e81d5a8152ced415605a2310221487081f3a9c5d` |
| **`bzip2`** | `1.0.8` | **官方 SHA-512**：`083f5e675d73f3233c7930ebe20425a533feedeaaa9d8cc86831312a6581cefbe6ed0d08d2fa89be81082f2a5abdabca8b3c080bf97218a1bd59dc118a30b9f3`（上游 SHA-256=`UNRESOLVED`；缓存实测 SHA-256=`ab5a03176ee106d3f0fa90e381da478ddae405918153cca248e682cd0c4a2269`） | `56` / `893c48d0e493edce68c70e589a841da391c7ea2358ea5a481894214881dc7873` | `bzip2-1.0.6` (`bzip2-1.0.8-LICENSE`) | - `linux-gcc` (`lib/libbz2.a`): `77bb07d5fc59d0857196001ab276f87fc1b940c75a735e9cfbee003357a73ed7`<br>- `linux-clang` (`lib/libbz2.a`): `e8d4cb307e071b7426be0f5d3e4e360d77b16afa25d5fd1d23e1548050d6cd95`<br>- `win-msvc` (`lib/bz2.lib`): `733f0f0a26e46cbc4e1fbbebe1cba893612be98dbf46eeefcea9761693f4fec6`<br>- `win-clang` (`lib/bz2.lib`): `df6b3d9f7de26da175b3470d2c2e3645c211c0fd1732de5c831988083adb4913` |
| **`libarchive`** | `3.8.11` | **SHA-256**：`a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2` | `1796` / `cd1c2d5e55b2193044370d9ebbecfa1e33c4d05261b111dd3a4b76a152340274` | `BSD-2-Clause` (`libarchive-3.8.11-COPYING`) | - `linux-gcc` (`lib/libarchive.a`): `9f51e5051dca0895de91baf120f899cc1fb3249016268f205ef90d4bf6b8d1d6`<br>- `linux-clang` (`lib/libarchive.a`): `f51500e4014af5264a0f4f048f1022724a22c94f780583099d7e5549155c0aea`<br>- `win-msvc` (`lib/archive.lib`): `c95a5a1967aaf0430c18a4854d5c9a8c23d1375c27c3fb1cbb9ee8b2dd4d457a`<br>- `win-clang` (`lib/archive.lib`): `2f933f90af121243452485ebc426a348573da81293a957c31490d16b9584beaf` |
| **`utf8proc`** | `2.12.0` (`Unicode 18.0.0`) | **SHA-256**：`a393fbef160835fb315bc3e91ba8d86f7a73a7cec9e6198b6c60b848b498bfeb`（`https://github.com/JuliaStrings/utf8proc/releases/download/v2.12.0/utf8proc-2.12.0.tar.gz`） | `utf8proc.h` (`08da85e8...`) / `.c` (`f38438eb...`) / `_data.c` (`b4911d41...`) / `LICENSE.md` (`3b510150...`) | `MIT AND Unicode-DFS-2016` (`utf8proc-2.12.0-LICENSE.md`) | 作为静态目标编译编入 `libarcx`（`UTF8PROC_STATIC`），`0` 个导出符号泄漏 |

---

## 5. 公共 ABI 红线核验（`TASK-04`）

- [`src/libarcx/libarcx.map`](src/libarcx/libarcx.map) 精确导出 **30** 个既有符号（无任何 Capability / Backend 新符号）；
- [`CMakeLists.txt`](CMakeLists.txt#L14) 保持 `set(ARCX_API_FROZEN 0)`，[`include/arcx/version.h`](include/arcx/version.h#L26) 保持 `#define ARCX_API_FROZEN 0u`；
- `include/arcx/capability.h`、`src/libarcx/backend/`、`src/libarcx/capability/` 均不存在；
- `include/arcx/`（[`arcx.h`](include/arcx/arcx.h)、[`context.h`](include/arcx/context.h)、[`error.h`](include/arcx/error.h)、[`export.h`](include/arcx/export.h)、[`types.h`](include/arcx/types.h)、[`version.h`](include/arcx/version.h)）严守零 `<archive.h>`、零 `<utf8proc.h>`、零平台头文件。

---

## 6. `OPEN-CI-01` 最终重评估与独立剩余风险清单

### 6.1 `OPEN-CI-01` 状态结论：**`CLOSED / RESOLVED`（于 `R4` · Run `49726913464` 闭环）**
- **原问题描述：** Windows CI 外部下载 `LLVM-$ver-win64.exe` 缺少官方 SHA-256 校验，且 `LLVM 23.1.4` 下载返回 404 时静默回退至 `LLVM 22.1.8`。
- **关闭实证（[`.github/workflows/ci.yml`](.github/workflows/ci.yml) + Run [`49726913464`](https://github.com/xiaokanchengyang/arcx/actions/runs/49726913464)）：**
  1. Windows 两项 Clang Job（`Windows (clang)` 与 `P1-03-01 Windows Deps (clang)`）均强制下载官方 `clang+llvm-23.1.7-x86_64-pc-windows-msvc.tar.xz` 并硬核对官方 SHA-256（`3e54d03209f260e806a303304766ce1c8451b931f846fbfb94938416c632eac0`），已完全删除 `22.1.8` 回退分支；
  2. Linux 两项 Clang Job（`Linux (clang)` 与 `P1-03-01 Linux Deps (clang)`）均强制下载官方 `LLVM-23.1.7-Linux-X64.tar.xz` 并核对官方 SHA-256（`18d3b71c62d87d2593e10fb8043b2c7484f3467fd2628c0055ff4629bfe48d78`）；
  3. 四项 Clang CI Job 与本机 Linux/Windows Clang 现已 **100% 统一至 `LLVM Clang 23.1.7`** 并于 Run `49726913464` 取得 `8/8 PASS`。

### 6.2 独立保留的剩余风险与遗留开放项（不得掩盖）
1. **既定 Phase 0 / 设计开放项原样保留：**
   - **`OPEN-01`**（`PARTIAL`）：Linux 宿主缺失 `en_US.UTF-8` locale；
   - **`OPEN-02`**（`PARTIAL / TO_VALIDATE`）：`libarchive 3.8.11` ZIP `mktime`/`localtime_r` `libc` TSan 竞态（`0.1` 严禁多 Context 并发 ZIP 头部操作）；
   - **`OPEN-03`**（`DEFERRED`）：macOS `APFS` 与 `.dylib` 实机验证延期；
   - **`OPEN-04`**（`NOT_TESTED / PLANNED`）：`ARCX` 命名查重与安全响应渠道尚未建立；
   - **`TO_REVIEW`**（`P1-02A`）：`arcx_context_check_checkpoint()` 与 `arcx_context_monotonic_now_ns()` 保持 `UNFROZEN / TO_REVIEW`。
2. **独立新增/保留的 CI 与供应链留意项：**
   - **`RESIDUAL-SC-01`（`bzip2 1.0.8` 官方 SHA-256）：** 上游未公布官方 SHA-256（维持 `UNRESOLVED`），目前依赖官方 `SHA-512` 与本机缓存 `SHA-256` 双重锚定。
   - **`RESIDUAL-SC-02`（`utf8proc 2.12.0` 文档/SBOM URL 历史差异 — `RESOLVED`）：** [`prepare_utf8proc.sh`](scripts/prepare_utf8proc.sh#L11) 与 [`prepare_utf8proc.ps1`](scripts/prepare_utf8proc.ps1#L17) 始终拉取官方 Release 资产 `https://github.com/JuliaStrings/utf8proc/releases/download/v2.12.0/utf8proc-2.12.0.tar.gz`（匹配 `SHA-256 a393fbef...`）；[`arcx-dependencies.spdx.json`](third_party/sbom/arcx-dependencies.spdx.json#L31) 与 [`P1_03_01_DEPENDENCY_REPORT.md`](P1_03_01_DEPENDENCY_REPORT.md#L47) 中历史遗留的 `archive/refs/tags/v2.12.0.tar.gz` 误写已在 `P1-03-02-COND-CLOSE` 修正，当前五者（两份脚本、依赖报告、SPDX SBOM、本收口报告）已实现 100% 一致对齐（SHA-256 与上游版本均未改变）。
   - **`RESIDUAL-CI-02`（CI 第三方 Action Tag 与 Linux apt 工具未按 Commit SHA 固定）：** `.github/workflows/ci.yml` 中的 `actions/checkout@v4`、`ilammy/msvc-dev-cmd@v1` 及 `apt-get install ninja-build pkg-config libarchive-dev ...` 使用版本 Tag/发行版源，后续安全加固可按需固定到 Commit SHA。
   - **`RESIDUAL-ABI-01`（`D-BM-19` 运行时 ABI 尚未实测）：** `P1_03_01` 验证的 `-fshort-enums` 消费者仅覆盖既有 30 个 `0.1` 符号；`arcx_capability_enum_name(int32_t, int32_t)` 等 8 个新符号须待 `P1-03-02` 获批实现后按 `T-BM-15` 实测，**绝不宣称本轮已测新 ABI 运行时**。
