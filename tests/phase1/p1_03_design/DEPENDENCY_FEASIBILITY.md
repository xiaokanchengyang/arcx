# ARCX `P1-03` 依赖工程可行性与供应链审查（`OPEN-P103-01` & `OPEN-P103-02`）

- **状态：** `P1-03-00-R1 DESIGN REVIEW REQUIRED`（设计审查完成，**尚未在 `CMakeLists.txt` 或 C 源码接入 `libarchive`**）
- **基线：** 分支 `phase1-p1-02b-path-engine` · `7e11d34632d7164f8304871c1a8260c0c1cccb47` · Run [`48936765730`](https://github.com/xiaokanchengyang/arcx/actions/runs/48936765730)
- **前置约束：** [`cmake/ArcxDependencies.cmake`](../../../cmake/ArcxDependencies.cmake)（严禁 configure/build 阶段隐式联网；Windows `SYSTEM` 模式标为 `UNSUPPORTED`）、[`DEPENDENCY_POLICY.md`](../../../docs/04-platform/DEPENDENCY_POLICY.md)、[`P1_02B` 供应链模板](../../../scripts/prepare_utf8proc.sh)

---

## 1. `libarchive` 核心基准版本与官方校验信息（已验证事实）

`Phase 0` 全部实测（`P0-01`–`P0-07`、`P0-12` [`prepare_libarchive.sh`](../../phase0/p0_12_quality_pipeline/prepare_libarchive.sh)）及上游发布已核实：

| 字段 | 权威锁定值 |
|---|---|
| **上游版本** | **`libarchive 3.8.11`**（`ARCHIVE_VERSION_NUMBER = 3008011`） |
| **上游许可证** | `BSD-2-Clause`（内附多种可选组件兼容条款，归档至 `third_party/licenses/`） |
| **官方 `.tar.xz` URL** | `https://github.com/libarchive/libarchive/releases/download/v3.8.11/libarchive-3.8.11.tar.xz` / `https://libarchive.org/downloads/libarchive-3.8.11.tar.xz` |
| **官方 `.tar.xz` SHA-256** | **`a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2`** *(已在本仓 `P0-12` 实测使用)* |
| **官方 `.tar.gz` SHA-256** | `900fe9fc7237c2b04f090f3c3648de8fe597525771f5035016537ce2d667d12b` |
| **官方 `.zip` SHA-256** | `647cd02966d99033498955d9f6227cffa6e83899acc11b50afaaea3cbe8861bc` |

> **关键供应链纪律（延续 `P1-02B-R1`）：** 不能仅凭可被手工改动的单个 `.stamp` 文件信任离线解压源码目录！`ArcxDependencies.cmake` 在 `PORTABLE` 模式下必须同时校验构建阶段消费的已准备/预编译静态前缀清单校验和（或核心文件/归档清单哈希）及 `ARCHIVE_VERSION_NUMBER == 3008011`。

---

## 2. 跨平台依赖模式矩阵（`SYSTEM` vs `PORTABLE`）

| 平台 × 工具链 | `SYSTEM` 模式支持 | `PORTABLE` 模式支持 | 关键工程依据与约束 |
|---|---|---|---|
| **Linux GCC** | **SUPPORTED** | **SUPPORTED** | `SYSTEM` 通过 `PkgConfig` + `FindLibArchive` 离线发现系统共享库（如 Arch `libarchive 3.8.11-2` / Ubuntu `libarchive-dev`，需 `L2` 动态探测实际运行版本）；`PORTABLE` 消费离线预构建静态前缀。 |
| **Linux Clang** *(含 ASan/UBSan/TSan)* | **SUPPORTED** | **SUPPORTED** | 注意：**TSan 验证 `libarchive` 内部符号时（例如 `T-BM-13`、`OPEN-02` 复测）必须使用 `-fsanitize=thread` 插桩的 `PORTABLE` / 专用 TSan 源码构建**，否则系统无插桩 `.so` 会遗漏内部同步分析。 |
| **Windows MSVC (`cl`)** | **`UNSUPPORTED`** *(显式 `FATAL_ERROR`)* | **SUPPORTED** | 与 `utf8proc` 规则完全一致：Windows 无标准化发行版共享包 ABI，禁止假定系统路径存在 `archive.dll`；通过离线准备脚本 + SHA-256 校验构建静态依赖前缀并声明 `LIBARCHIVE_STATIC`。 |
| **Windows LLVM Clang (`clang`)** | **`UNSUPPORTED`** *(显式 `FATAL_ERROR`)* | **SUPPORTED** | 与 MSVC 共用同一 Windows 静态 ABI（VS STL / MSVC CRT）；必须确保 `CMake` 对第三方依赖子构建强制传递完全一致的 `CMAKE_C_COMPILER`、`CMAKE_CXX_COMPILER` 与 CRT 运行库设置（`/MD` vs `/MT` 统一）。 |
| **macOS** | `DEFERRED` *(保留 `OPEN-03`)* | `DEFERRED` *(保留 `OPEN-03`)* | 本阶段不宣称 macOS 实机或 CI 验证。 |

---

## 3. `PORTABLE` 静态构建配置、编码器/加密开关与诚实 `UNAVAILABLE` 原则

### 3.1 `libarchive 3.8.11` 静态裁剪核心 CMake 开关

为避免引入 CLI 二进制、XML 外部解析器、系统 ACL 或 POSIX/PCRE 额外依赖，所有 `PORTABLE` 构建**统一强制关闭非必要面**：

```cmake
-DBUILD_SHARED_LIBS=OFF
-DENABLE_TEST=OFF
-DENABLE_TAR=OFF -DENABLE_CPIO=OFF -DENABLE_CAT=OFF -DENABLE_UNZIP=OFF
-DENABLE_WERROR=OFF                    # 避免第三方上游新编译器告警中断 ARCX /WX/-Werror
-DENABLE_LIBXML2=OFF -DENABLE_EXPAT=OFF
-DENABLE_PCREPOSIX=OFF -DENABLE_PCRE2POSIX=OFF
-DENABLE_LIBB2=OFF -DENABLE_ICONV=OFF  # Windows 原生使用 Win32 CP_UTF8/UTF-16 转换；Linux P1-03 L4 探针仅 ASCII 样本且 0.1 禁跨 locale 转码依赖
-DENABLE_ACL=OFF -DENABLE_XATTR=OFF
```

- **符号隔离与导出防护：**
  - ARCX 内部编解码目标在编译引入 `archive.h` 时定义 **`LIBARCHIVE_STATIC`**（避免 Windows 下生成 `__declspec(dllimport)` 链接错）；
  - ARCX 共享库（`libarcx.so` / `arcx.dll`）与导出测试继续通过 `C_VISIBILITY_PRESET hidden`、`-Wl,--exclude-libs,ALL`（Linux ELF）及 `libarcx.map` 保证 **零 `archive_*` / 零 `zlib` / 零 `zstd` / 零 `lzma` 内部符号泄漏到公共 ABI**！

### 3.2 压缩与加密传递依赖评估（`zlib` / `zstd` / `xz` / `bzip2` / `lz4` / `OpenSSL` / `WinCNG`）

1. **为什么 `PORTABLE` 模式不能只下载单一 `libarchive` 源码包而不解决底层 Codec？**
   - `libarchive` 自身**不内嵌** `deflate` / `zstd` / `lzma2` / `bzip2` / `lz4` 算法实现！若关闭或缺失上述原生库，L2 `archive_*_version()` 将返回 `NULL`，注册写过滤器将退回外部命令路径（返回 `ARCHIVE_WARN` 或 `ARCHIVE_FATAL`）。
   - **强制诚实原则（绝不假设存在）：** **无论在 `SYSTEM` 还是 `PORTABLE` 构建中，凡某个底层库未被实际编译链接进当前构建产物，L2 + L4 必须如实将该过滤器/加密能力报告为 `UNAVAILABLE`（`reason = "Underlying native library not linked in this build"`）！**

2. **`P1-03` 首版 `PORTABLE` 传递依赖两层方案对比与选型：**

| 传递依赖 | 源码构建复杂度（Linux / Windows MSVC & Clang） | 上游许可证 | `P1-03` `PORTABLE` 推荐开关与落地方案 |
|---|---|---|---|
| **`zlib`** (如 `1.3.1` 稳定纯 CMake) | **极低**（纯 C，原生 `CMakeLists.txt`，无外部工具链） | `zlib License` | **必选 `ENABLE_ZLIB=ON`**（支撑 `gzip` 与 `zip(deflate)` 基础能力） |
| **`libzstd`** (如 `1.5.x`/`1.6.x` `build/cmake`) | **极低**（纯 C，`CMakeLists.txt`，`ZSTD_LEGACY_SUPPORT=OFF`, `ZSTD_BUILD_PROGRAMS=OFF`, `ZSTD_MULTITHREAD_SUPPORT=ON`） | `BSD-3-Clause` | **必选 `ENABLE_ZSTD=ON`**（支撑 `zstd` 与 `zip_zstd` 关键 L4 惰性/多线程用例） |
| **`xz` / `liblzma`** (`5.x` 原生 `CMakeLists.txt`) | **低**（纯 C，支持 Windows MSVC/Clang CMake 构建及 `lzma_stream_encoder_mt`） | `0BSD` / Public Domain | **必选 `ENABLE_LZMA=ON`**（支撑 `xz`、`lzma`、`7zip` 与 L3/L4 `HIGH_MEMORY_MULTIPLIER` / `codec_memory_limit` 验证） |
| **`lz4`** (`1.10.0` `build/cmake`) | **极低**（纯 C，几秒编完） | `BSD-2-Clause` | **建议 `ENABLE_LZ4=ON`**（极轻量，完整对齐 Tier-1 矩阵） |
| **`bzip2`** (`1.0.8` 7 个 `.c` 文件 + CMake 目标) | **极低**（官方无现代 CMake，可用固定 15 行 SHA-256 校验静态包装脚本或从系统可选） | `bzip2-1.0.6` (BSD-like) | **推荐 `ENABLE_BZIP2=ON`**；若构建开关显式置 `OFF`，L2 诚实报 `bzip2 = UNAVAILABLE` |
| **`OpenSSL`** vs **`Windows CNG`** | **OpenSSL 极高**（Windows 编译需 **Perl + NASM**、耗时长、引入 Apache-2.0 庞大密码包）；**Windows CNG 零外部源码**（直链系统 `bcrypt.lib`） | `OpenSSL`: `Apache-2.0`; `WinCNG`: 系统组件 | **选型决策：** `P1-03` `PORTABLE` **默认设 `ENABLE_OPENSSL=OFF`**（不在 Windows CI 现场编译 OpenSSL！）。在 **Windows `PORTABLE`** 开启 **`-DENABLE_CNG=ON`**（链接系统 `bcrypt.lib`），并在 `P1-03-01` 实测 `archive_cng_version()` 与 L4 `zip aes256` 读/写能力（实测前 `AES` 在 Win32 上标 `TO_VALIDATE`，若 CNG 不支撑特定 ZIP AES 原语则诚实标 `UNAVAILABLE`！）。在 **Linux `PORTABLE`** 不自编 OpenSSL（若未开启 `ENABLE_OPENSSL` 链接系统 `libcrypto`，则 `AES` 诚实报 **`UNAVAILABLE`**；`Linux SYSTEM` 构建随宿主 `libarchive` 链 `OpenSSL` 时按 L2+L4 实探如实报告）。 |

> **关键核查点：** 在 `P1-03-01` 提交实际 `prepare_libarchive_deps.{sh,ps1}` 前，所有拟引入的传递源码包（`zlib`、`zstd`、`xz`、`lz4`、`bzip2`）均**必须先锁定精确版本号、官方 Release 下载 URL 与官方已验证 SHA-256 校验值**（严禁未核校验和直接从网络或 `FetchContent` 拉取；GitHub Actions 仅通过前置显式准备脚本下载、SHA-256 检验后编译至本地受控缓存目录，随后 `ARCX` 主工程 `CMake configure` 阶段在 `-DFETCHCONTENT_FULLY_DISCONNECTED=ON` 离线条件下读取该受控目录！）。

---

## 4. 离线准备流水线、Windows 构建产物与许可证 / SBOM 归档契约

### 4.1 两阶段离线工作流（Zero Network in `CMake configure`）

1. **阶段 A — 前置离线准备脚本（`scripts/prepare_libarchive.{sh,ps1}`，允许在离线缓存目录复用或在线首次获取并强校验）：**
   - 检查本地缓存归档包或外部 `ARCX_DEPS_CACHE_DIR` 离线 tarball；
   - **解压前强制计算每个归档包 SHA-256**，任一 mismatch 立刻 `exit 1`；
   - 解压并生成只读源码完整性清单（逐关键文件 SHA-256），按工具链隔离路径（如 `third_party/staged/libarchive-<os>-<cc>-<cfg>/`）调用 `CMake + Ninja` 静态编译 `zlib` -> `zstd` -> `liblzma` -> `lz4` -> `bzip2` -> `libarchive_static` 并 `cmake --install` 到受控 `prefix`；
   - 将每个源码包许可证复制归档至 `third_party/licenses/`，并校验头文件版本宏（`ARCHIVE_VERSION_NUMBER == 3008011`）。
2. **阶段 B — `ARCX` 主工程配置与编译（`ARCX` 自身永不联网）：**
   - `cmake/ArcxDependencies.cmake` 在 `ARCX_ENABLE_LIBARCHIVE=ON` 且 `ARCX_DEPENDENCY_MODE=PORTABLE` 时：
     - 校验 `staged prefix` 存在且 `.arcx_deps_manifest.sha256`（含静态库与 `archive.h` 逐文件哈希，而非单一 `.stamp`）匹配；
     - 注入 `IMPORTED` 静态目标与传递依赖链接序（`archive` -> `zstd`/`lzma`/`bz2`/`lz4`/`z` + Windows `bcrypt` / POSIX `-lpthread`）；
     - 若文件缺失或哈希不符，立刻 `FATAL_ERROR` 并给出 `prepare_libarchive` 指引。

### 4.2 Windows 构建产物与 CRT / 符号安全要求

- **产物目录隔离：** Windows 本地及 CI 必须按 `msvc` 与 `clang` 分设独立已安装前缀（例如 `third_party/staged/win-msvc` 与 `third_party/staged/win-clang`），防止不同编译器或 `/MT` vs `/MD` CRT 模型混用导致 `LNK2038`（`RuntimeLibrary` mismatch）。
- **静态产物（不分发散落 `.dll`）：** `zlibstatic.lib`、`zstd.lib`、`liblzma.lib`、`lz4.lib`、`bz2.lib`、`archive_static.lib`（外加系统 `bcrypt.lib` 若开启 `CNG`）全部仅被 `libarcx` 内部静态吸收：
  - 对 `arcx.dll`：仅导出精确批准白名单中的公共 `arcx_*` 符号，**零** `archive_*` / `ZSTD_*` / `lzma_*` PE 导出；
  - 对 `arcx_static.lib`：安装时的 `arcxConfig.cmake` 仅在 `PORTABLE` 模式记录必要的私有链接依赖（禁止向外部消费者传播 `<archive.h>` include 路径！）。

### 4.3 许可证与 SPDX SBOM 扩展计划

进入 `P1-03-01` 时必须同步扩展 [`third_party/sbom/arcx-dependencies.spdx.json`](../../../third_party/sbom/arcx-dependencies.spdx.json) 与 `third_party/licenses/`：
1. `third_party/licenses/libarchive-3.8.11-COPYING`（`BSD-2-Clause`）
2. `third_party/licenses/zlib-<ver>-LICENSE`（`Zlib`）
3. `third_party/licenses/zstd-<ver>-LICENSE`（`BSD-3-Clause`）
4. `third_party/licenses/xz-<ver>-COPYING`（`0BSD`）
5. `third_party/licenses/lz4-<ver>-LICENSE`（`BSD-2-Clause`）
6. `third_party/licenses/bzip2-<ver>-LICENSE`（`bzip2-1.0.6`）
7. 若 `Linux SYSTEM` 下通过共享库间接引入 `OpenSSL`，`doc`/`doctor`/`backends` 诊断如实说明运行期系统分发责任归属；静态 `PORTABLE` 若未来启用任何额外加密库，必须先经许可证与体积独立审批并补入 SPDX `2.3` SBOM。

---

## 5. `OPEN-P103-01` 与 `OPEN-P103-02` 设计期审查结论

- **`OPEN-P103-01`（策略与开关界定）：** 已明确 `LIBARCHIVE_STATIC` 静态裁剪开关、排除 `libxml2`/`expat`/`pcre`/`acl`/`xattr`/`iconv`/`OpenSSL`（`0.1 PORTABLE` 默认关闭 OpenSSL，Windows 测试 `ENABLE_CNG=ON` + `bcrypt.lib`，缺库必报 `UNAVAILABLE`）与无头泄露构建原则。**`P1-03-01` 编码前仅待补全各小版本传递压缩库（`zlib`/`zstd`/`xz`/`lz4`/`bzip2`）的精准 SHA-256 锁定表并实跑脚本。**
- **`OPEN-P103-02`（Windows 离线制备与 MSVC/Clang 双通道）：** 已明确 `Windows SYSTEM = UNSUPPORTED` 与分编译器前缀隔离的离线制备流水线，与 `P1-02B` 供应链审计标准完全对齐。
