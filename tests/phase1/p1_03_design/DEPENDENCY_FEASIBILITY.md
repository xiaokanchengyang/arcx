# ARCX `P1-03` 依赖工程可行性与供应链审查（`OPEN-P103-01` & `OPEN-P103-02`，`P1-03-01` 已验收更新版）

- **状态：** **`OPEN-P103-01 = RESOLVED / PASS (@ P1-03-01)`；`OPEN-P103-02 = BUILD_LINK_VERIFIED (@ P1-03-01) / RUNTIME_AES_CAPABILITY = TO_VALIDATE (@ P1-03-02)`**（严守 **Dependency Build Verified ≠ Runtime Capability Proven** 铁律）
- **基线：** 分支 `phase1-p1-02b-path-engine` · R2-C1 `df91476` (`48944499124`) · **`P1-03-01` R3 首次 8/8 `6335db8` (`49280825916` `ACCEPTED / PASS`)** · **`P1-03-01-R4` `433459f` (`49726913464` 8/8 `PASS`，[`P1-03-01-R4-CLOSE.md`](../../../P1-03-01-R4-CLOSE.md) 闭环并关闭 `OPEN-CI-01`)** · `P1-05` `c5e8cb7` (`49996390293` 8/8 `PASS`) / `660a7bd` (`49998876647` 8/8 `PASS`)
- **上游核查依据：** [`libarchive v3.8.11 CMakeLists.txt`](https://github.com/libarchive/libarchive/blob/v3.8.11/CMakeLists.txt)、[`libarchive v3.8.11 libarchive/CMakeLists.txt`](https://github.com/libarchive/libarchive/blob/v3.8.11/libarchive/CMakeLists.txt)、[`zlib v1.4 CMakeLists.txt`](https://github.com/madler/zlib/blob/v1.4/CMakeLists.txt)、[`cmake/ArcxDependencies.cmake`](../../../cmake/ArcxDependencies.cmake)、[`prepare_libarchive.sh`](../../phase0/p0_12_quality_pipeline/prepare_libarchive.sh)

---

## 1. `libarchive 3.8.11` 静态目标与 Windows 产物名修正（R2 纠偏）

经直接核验 `libarchive` 官方 `v3.8.11` 上游 `libarchive/CMakeLists.txt:266-294`：
```cmake
ADD_LIBRARY(archive_static STATIC ${libarchive_SOURCES} ${include_HEADERS})
...
SET_TARGET_PROPERTIES(archive_static PROPERTIES COMPILE_DEFINITIONS LIBARCHIVE_STATIC)
IF(NOT WIN32 OR CYGWIN OR NOT BUILD_SHARED_LIBS)
  SET_TARGET_PROPERTIES(archive_static PROPERTIES OUTPUT_NAME archive)
ENDIF(NOT WIN32 OR CYGWIN OR NOT BUILD_SHARED_LIBS)
```

由此修正 R1 文档中的产物命名误差：
1. **CMake 构建目标名：** `archive_static`（ARCX `ArcxDependencies.cmake` 中以 `Arcx::LibArchive` `STATIC IMPORTED` 封装）。
2. **实际磁盘静态库文件名（当显式传 `-DBUILD_SHARED_LIBS=OFF` 时）：** 因 `NOT BUILD_SHARED_LIBS` 为真，`OUTPUT_NAME` 被上游脚本设为 `archive`：
   - **Linux `PORTABLE`：** `${CMAKE_INSTALL_LIBDIR}/libarchive.a`
   - **Windows MSVC / Clang `PORTABLE`：** **`${CMAKE_INSTALL_LIBDIR}/archive.lib`**（**不是** `archive_static.lib`！仅当 `WIN32` 且 `BUILD_SHARED_LIBS=ON` 时才同时产出共享库 `archive.dll` 与静态库 `archive_static.lib`）。
3. **CRT 一致性：** 上游 `MSVC_USE_STATIC_CRT` 默认 `OFF`（`/MD` / `MultiThreadedDLL`），与 ARCX 默认动态 CRT 一致；R2 强制显式 `-DMSVC_USE_STATIC_CRT=OFF`。
4. **消费侧编译定义：** ARCX `libarcx` 编译链接静态 `libarchive` 内部翻译单元时必须加 `LIBARCHIVE_STATIC`（禁止暴露至公共 `include/arcx/`）。

---

## 2. 上游 `libarchive 3.8.11` 全量可选 CMake 开关审查表

不允许依赖上游默认 `ON` 或隐式 `FIND_PACKAGE()` 自动探测。`PORTABLE` 构建必须**显式传入**以下全量配置（所有开关名已按 `v3.8.11/CMakeLists.txt:221-259` 大小写逐字核正）：

| CMake 开关（精确拼写） | 上游默认值 (`v3.8.11`) | 选项存在 | Linux PORTABLE 设定 | Windows MSVC PORTABLE 设定 | Windows Clang PORTABLE 设定 | 是否引入额外依赖 / 许可证 & 能力报告影响 |
|---|---:|:---:|---|---|---|---|
| **`BUILD_SHARED_LIBS`** | `ON` | 是 | `OFF` | `OFF` | `OFF` | 无；使 `archive_static` 输出 `libarchive.a` / `archive.lib` |
| **`ENABLE_WERROR`** | **`ON` (`Debug`) / `OFF` (其他)** *(见 `CMakeLists.txt:109-113`)* | 是 | `OFF` | `OFF` | `OFF` | **必须显式设 `OFF`**：上游在 `Debug` 下默认 `ON`，防止新编译器无害告警破坏 ASan/TSan Debug 构建 |
| **`ENABLE_ZLIB`** | `ON` | 是 | `ON` | `ON` | `ON` | 链接 `zlib 1.4` (`Zlib`)；缺失则 `gzip`/`zip(deflate)` 标 **`UNAVAILABLE`** |
| **`ENABLE_ZSTD`** | `ON` | 是 | `ON` | `ON` | `ON` | 链接 `zstd 1.5.7` (`BSD-3-Clause`)；缺失则 `zstd`/`zip_zstd` 标 **`UNAVAILABLE`** |
| **`ENABLE_LZMA`** | `ON` | 是 | `ON` | `ON` | `ON` | 链接 `xz 5.8.5` (`0BSD`)；缺失则 `xz`/`lzma`/`7zip` LZMA 标 **`UNAVAILABLE`** |
| **`ENABLE_LZ4`** | `ON` | 是 | `ON` | `ON` | `ON` | 链接 `lz4 1.10.0` (`BSD-2-Clause`)；缺失则 `lz4` 标 **`UNAVAILABLE`** |
| **`ENABLE_BZip2`** *(注意大小写)* | `ON` | 是 | `ON` | `ON` *(或阶段开关 `OFF`)* | `ON` *(或阶段开关 `OFF`)* | 链接 `bzip2 1.0.8`；若不制备直接显式 `OFF`，L2 必报 **`bzip2 = UNAVAILABLE`** |
| **`ENABLE_LZO`** | `OFF` | 是 | `OFF` | `OFF` | `OFF` | 无 GPL `liblzo2` 引入；`lzo`/`lzop` 恒报 **`UNAVAILABLE`** |
| **`ENABLE_OPENSSL`** | `ON` | 是 | `OFF` | `OFF` | `OFF` | `0.1 PORTABLE` 不自编 OpenSSL（避开 Perl+NASM 及 Apache-2.0 庞大加密体积）；Linux PORTABLE 下 AES 加密读**诚实报 `UNAVAILABLE`**（Linux `SYSTEM` 若链宿主 OpenSSL 按实探报告） |
| **`ENABLE_CNG`** | `ON` | 是 | `OFF` *(非 Win32)* | **`ON`** *(链接系统 `bcrypt.lib`)* | **`ON`** *(链接系统 `bcrypt.lib`)* | 无额外源码；`v3.8.11` 注释标注 CNG 用于 Windows ZIP 加解密，是否支撑 AES-128/256 读待 `P1-03-01` 实测（**`TO_VALIDATE`**），失败或不支持则报 **`UNAVAILABLE`/`UNSUPPORTED`** |
| **`ENABLE_MBEDTLS`** | `OFF` | 是 | `OFF` | `OFF` | `OFF` | 不引入 |
| **`ENABLE_NETTLE`** | `OFF` | 是 | `OFF` | `OFF` | `OFF` | 不引入（避开 LGPL/GPLv2+ 传染风险） |
| **`ENABLE_MD`** | `ON` | 是 | `OFF` | `OFF` | `OFF` | 显式禁止 POSIX 下隐式探测 FreeBSD `libmd` |
| **`ENABLE_LIBB2`** | `ON` | 是 | `OFF` | `OFF` | `OFF` | 显式禁止隐式抓取系统 `libb2`（BLAKE2） |
| **`ENABLE_LIBXML2`** | `ON` | 是 | `OFF` | `OFF` | `OFF` | 显式禁止 `libxml2`（MIT）外部 XML 解析依赖 |
| **`ENABLE_BSDXML`** | `ON` | 是 | `OFF` | `OFF` | `OFF` | 显式禁止系统 `bsdxml` 隐式依赖（`xar` XML 解析停用/`UNAVAILABLE`） |
| **`ENABLE_EXPAT`** | `ON` | 是 | `OFF` | `OFF` | `OFF` | 显式禁止 `expat` 隐式依赖 |
| **`ENABLE_WIN32_XMLLITE`** | `ON` | 是 | `OFF` | `OFF` | `OFF` | 显式禁止 Windows 链接 `xmllite.lib` / `uuid.lib` |
| **`ENABLE_PCREPOSIX`** | `ON` | 是 | `OFF` | `OFF` | `OFF` | 显式禁止 `pcreposix` |
| **`ENABLE_PCRE2POSIX`** | `ON` | 是 | `OFF` | `OFF` | `OFF` | 显式禁止 `pcre2posix` |
| **`ENABLE_LIBGCC`** | `ON` | 是 | `OFF` | `OFF` | `OFF` | 仅与 PCRE 联动，关闭 PCRE 后置 `OFF` 防异常（`CMakeLists.txt:1354`） |
| **`ENABLE_ACL`** | `ON` | 是 | `OFF` | `OFF` | `OFF` | `0.1` 不落盘亦无 `libacl` 依赖 |
| **`ENABLE_XATTR`** | `ON` | 是 | `OFF` | `OFF` | `OFF` | 禁止系统 `libattr` 渗入 |
| **`ENABLE_ICONV`** | `ON` | 是 | `OFF` | `OFF` | `OFF` | Windows 原生用 Win32 CP_UTF8/UTF-16；`P1-03` L4 探针仅 ASCII 样本，无 `libiconv` 许可证传染问题 |
| **`ENABLE_TAR` / `_CPIO` / `_CAT` / `_UNZIP`** | `ON` | 是 | `OFF` | `OFF` | `OFF` | 仅编纯静态库，零上游 CLI 工具二进制产物 |
| **`ENABLE_TAR_SHARED` / `_CPIO_SHARED` / `_CAT_SHARED` / `_UNZIP_SHARED`** | `FALSE` (`OFF`) | 是 | `OFF` | `OFF` | `OFF` | 显式禁止任何动态 CLI 变体启用，保证仅静态库链路 |
| **`ENABLE_TEST`** | `ON` | 是 | `OFF` | `OFF` | `OFF` | 禁用上游测试可执行文件 |
| **`ENABLE_COVERAGE`** | `FALSE` (`OFF`) *(若 `ON` 会自动开 `ENABLE_TEST`)* | 是 | `OFF` | `OFF` | `OFF` | 严禁触发额外覆盖率插桩与隐式测试启用 |
| **`ENABLE_INSTALL`** | `ON` | 是 | **`ON`** | **`ON`** | **`ON`** | **显式固定 `ON`**：确保头文件与 `libarchive.a` / `archive.lib` 正确安装至受控 `staged` 前缀 |
| **`ENABLE_CLANG_TIDY`** | `OFF` | 是 | `OFF` | `OFF` | `OFF` | 代码静态检查由 ARCX 独立质量流水线控制 |
| **`MSVC_USE_STATIC_CRT`** | `OFF` | 是 | — | `OFF` | `OFF` | 统一使用动态 CRT `/MD`，对齐 ARCX 主工程 |

---

## 3. 精确锁定的官方上游源码、URL、SHA-256 与许可证清单

严守“绝不推测或凑数 SHA-256”原则——下表每一行均直接核对自各项目官方 Release 页面、`.sha256` 清单或 `sha512.sum`：

| 依赖组件 | 精确锁定版本 | 官方权威下载 URL | 校验算法与官方可追溯检验值 | 校验值官方来源 | 许可证 |
|---|---|---|---|---|---|
| **`libarchive`** | **`3.8.11`** (`3008011`) | `https://github.com/libarchive/libarchive/releases/download/v3.8.11/libarchive-3.8.11.tar.xz` | `SHA-256`: **`a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2`** *(另有 `.tar.gz`: `900fe9fc7237c2b04f090f3c3648de8fe597525771f5035016537ce2d667d12b`)* | `libarchive/libarchive` GitHub `v3.8.11` Release + 仓内 `P0-12` [`prepare_libarchive.sh`](../../phase0/p0_12_quality_pipeline/prepare_libarchive.sh) | `BSD-2-Clause` |
| **`zlib`** | **`1.4`** | `https://zlib.net/zlib-1.4.tar.xz` | `SHA-256`: **`4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c`** *(另有 `.tar.gz`: `02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584`)* | 官方主页 `https://zlib.net/` 公布哈希（附 `.asc` GPG 签名）及 GitHub `madler/zlib` `v1.4` | `Zlib` |
| **`zstd`** | **`1.5.7`** | `https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz` | `SHA-256`: **`eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3`** | 官方发布清单 `https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz.sha256` | `BSD-3-Clause` |
| **`xz` (`liblzma`)** | **`5.8.5`** | `https://github.com/tukaani-project/xz/releases/download/v5.8.5/xz-5.8.5.tar.xz` | `SHA-256`: **`753b33d20371fc0765e202763ef7771000b255fcb0b73951cf8c2baa86be47d2`** *(另有 `.tar.gz`: `7393bd41ebac79c9817547f27b599a55db5574978f5902453f5a9e6665fec789`)* | `tukaani-project/xz` GitHub `v5.8.5` Release Asset 摘要（附 `.sig` 签名） | `0BSD` |
| **`lz4`** | **`1.10.0`** | `https://github.com/lz4/lz4/releases/download/v1.10.0/lz4-1.10.0.tar.gz` | `SHA-256`: **`537512904744b35e232912055ccf8ec66d768639ff3abe5788d90d792ec5f48b`** | 官方发布清单 `https://github.com/lz4/lz4/releases/download/v1.10.0/lz4-1.10.0.tar.gz.sha256` | `BSD-2-Clause` |
| **`bzip2`** | **`1.0.8`** | `https://sourceware.org/pub/bzip2/bzip2-1.0.8.tar.gz` | **`SHA-256`: `UNRESOLVED`**（上游未发布官方 `.sha256`）<br>**官方 `SHA-512`：** `083f5e675d73f3233c7930ebe20425a533feedeaaa9d8cc86831312a6581cefbe6ed0d08d2fa89be81082f2a5abdabca8b3c080bf97218a1bd59dc118a30b9f3` | `https://sourceware.org/pub/bzip2/sha512.sum`（附 `.sig` GPG 签名） | `bzip2-1.0.6` |

> **`bzip2` 校验决策：** 绝不从第三方镜像猜测填补 `SHA-256`。`P1-03-01` 离线准备脚本对 `bzip2-1.0.8.tar.gz` 强制使用官方 **`SHA-512`** 验证（或支持 `ENABLE_BZip2=OFF` 显式裁剪开关，此时 L2 诚实报 `bzip2 = UNAVAILABLE`）。

---

## 4. 双平台依赖模式、离线制备、链接顺序与 SBOM / 许可证归档

### 4.1 `SYSTEM` vs `PORTABLE` 支持范围

| 平台 × 工具链 | `SYSTEM` 模式 | `PORTABLE` 模式 | 落地关键约束 |
|---|---|---|---|
| **Linux GCC / Clang** | **SUPPORTED** | **SUPPORTED** | `SYSTEM` 仅离线查找（`pkg-config`/`FindLibArchive`）；TSan 深入检验 `libarchive` 内部时须用 `-fsanitize=thread` 插桩源码编译前缀。 |
| **Windows MSVC / LLVM Clang** | **`UNSUPPORTED`** *(CMake `FATAL_ERROR`)* | **SUPPORTED** | 与 `utf8proc` 一致。`msvc` 与 `clang` 各自编译至独立前缀（`third_party/staged/win-msvc` 与 `third_party/staged/win-clang`），防止工具链/CRT 混用。 |
| **macOS** | `DEFERRED` (`OPEN-03`) | `DEFERRED` (`OPEN-03`) | 本阶段不作实机验证宣称。 |

### 4.2 `zlib 1.4` CMake 构建配置、Windows 静态产物 `libzs.lib` 及链接契约

经核验 [`zlib v1.4 CMakeLists.txt`](https://github.com/madler/zlib/blob/v1.4/CMakeLists.txt)（`22-25, 236-239, 301-338, 368-382` 行）：
- **显式 `zlib 1.4` PORTABLE 构建开关：** `-DZLIB_BUILD_TESTING=OFF -DZLIB_BUILD_SHARED=OFF -DZLIB_BUILD_STATIC=ON -DZLIB_INSTALL=ON`；
- **实际输出目标与产物名称（`P1-03-01` 四平台实测确认）：** 目标 `zlibstatic`（导出 `ZLIB::ZLIBSTATIC` 于 `lib/cmake/zlib/ZLIB-static.cmake`）：
  - 在 `WIN32` 上游设 `zlib_static_suffix = "s"`（Debug 后缀 `"d"`）：**`win-msvc` Release 实出 `lib/libzs.lib`**（SHA-256 已锁定于 [`P1-03-01-R4-CLOSE.md`](../../../P1-03-01-R4-CLOSE.md)），**`win-clang` Release 实出 `lib/zs.lib`**（因 Windows Clang 驱动未置位 `if(MSVC)` 而走 `else(MSVC)` 分支，与 R2 预判完全一致！）；
  - **Linux：** `linux-gcc` 与 `linux-clang` 均实出 `lib/libz.a`。
- **`libarchive` 配置集成：** 配置 `libarchive` 静态子工程时通过 `-DZLIB_INCLUDE_DIR="<staged>/include"` 与 `-DZLIB_LIBRARY="<staged>/lib/<resolved_zlib_static>"`（直接绑定真实产物或 `ZLIB::ZLIBSTATIC`）精确注入，不依赖 `FindZLIB` 模糊搜索。
- **安装目录结构（以 `third_party/staged/<tc>` 四平台 `P1-03-01` 实测为准）：**
  - `include/`：`archive.h`, `archive_entry.h`, `zlib.h`, `zconf.h`, `zstd.h`, `lzma.h`, `lz4.h`（如有 `bzip2` 则加 `bzlib.h`；**仅对 `libarcx` 私有目标可见，绝不传入公开头文件或消费者 `target_include_directories`**）
  - `lib/`：
    - **`archive.lib`**（Windows MSVC / Clang 均实出 `lib/archive.lib`；Linux 实出 `lib/libarchive.a`）
    - **`libzs.lib`**（`win-msvc`）/ **`zs.lib`**（`win-clang`）/ **`libz.a`**（Linux）
    - **`zstd_static.lib`** / **`libzstd.a`**、**`lzma.lib`** / **`liblzma.a`**、**`lz4.lib`** / **`liblz4.a`**、**`bz2.lib`** / **`libbz2.a`**（各平台真实产物哈希及 provenance 已在 `P1-03-01` 闭环写入 **`staged/<tc>/.arcx_deps_manifest.sha256`** 与 `.arcx_deps_provenance.json`，详见 [`P1_03_01_DEPENDENCY_REPORT.md`](../../../P1_03_01_DEPENDENCY_REPORT.md) §6）
- **未来 `ArcxDependencies.cmake` Imported Target 与链接顺序：**
  - 通过 `add_library(Arcx::LibArchive STATIC IMPORTED)` + `add_library(Arcx::ZlibStatic STATIC IMPORTED)` 绑定受控前缀内通过 `file(SHA256 ...)` 验签的静态产物（并置 `LIBARCHIVE_STATIC` 私有宏，不传播至 `INTERFACE`）；
  - **Windows MSVC / Clang 链接顺序：** `Arcx::LibArchive` (`archive.lib`) -> `zstd` -> `liblzma` -> `lz4` -> `bz2`（若启用）-> **`Arcx::ZlibStatic` (`libzs.lib`)** -> `bcrypt`（当 `ENABLE_CNG=ON`）
  - **Linux `PORTABLE` 链接顺序：** `libarchive.a` -> `libzstd.a` -> `liblzma.a` -> `liblz4.a` -> `libbz2.a` -> **`libz.a`** -> `-lpthread`（叠加 `-Wl,--exclude-libs,ALL` 阻断底层符号进入 `libarcx.so`）。
- **防虚假信任：** 校验 `staged` 前缀不依赖单个易篡改 `.stamp` 文件，而是逐文件检验包含 `archive.lib`/`libarchive.a`、`libzs.lib`/`libz.a` 及关键头文件的 **`staged/.arcx_deps_manifest.sha256`**，并核对 `ARCHIVE_VERSION_NUMBER == 3008011`。

### 4.3 许可证与 SPDX SBOM 计划

- `P1-03-01` 接入编码时同步扩充 [`third_party/sbom/arcx-dependencies.spdx.json`](../../../third_party/sbom/arcx-dependencies.spdx.json)（升级包记录覆盖 `libarchive`、`zlib`、`zstd`、`xz`、`lz4` 及 `bzip2` 的 `downloadLocation`、哈希与 SPDX License Expression），并将全部上游 `LICENSE`/`COPYING` 文本归档至 `third_party/licenses/`。
- **未构建必报 `UNAVAILABLE` 红线：** 任何未在当次构建启用的组件（如 `PORTABLE` Linux 未链接 `OpenSSL` -> `AES` 加密读；`ENABLE_BZip2=OFF` -> `bzip2`；`ENABLE_CNG=ON` 若 L4 实测不支持 WinZip AES -> `AES`）必须报告 **`UNAVAILABLE` / `UNSUPPORTED`**，严禁假设存在。

---

## 5. `OPEN-P103-01` 与 `OPEN-P103-02` 当前真实状态声明（Dependency Build Verified ≠ Runtime Capability Proven）

- **`OPEN-P103-01`（依赖工程、`libarchive 3.8.11` 与传递静态库构建/链接验证）— 当前状态：`RESOLVED / PASS (@ P1-03-01)`**
  - 已由 `P1-03-01` 在 Linux GCC/Clang（`PORTABLE` 与 `SYSTEM`）及 Windows MSVC/Clang 23.1.7（`PORTABLE`，`SYSTEM=UNSUPPORTED` 明确拒绝）全部实际构建与 CI 验收闭环（R3 `6335db8` Run [`49280825916`](https://github.com/xiaokanchengyang/arcx/actions/runs/49280825916) `8/8 ACCEPTED / PASS`；`R4` `433459f` Run [`49726913464`](https://github.com/xiaokanchengyang/arcx/actions/runs/49726913464) `8/8 PASS`，详见 [`P1-03-01-R4-CLOSE.md`](../../../P1-03-01-R4-CLOSE.md) & [`P1_03_01_DEPENDENCY_REPORT.md`](../../../P1_03_01_DEPENDENCY_REPORT.md)）。
  - 全部静态库产出名称、SHA-256 provenance、Windows `libzs.lib`/`zs.lib`/`archive.lib`、Linux `libz.a`/`libarchive.a`、`ENABLE_BZip2=OFF` 开关、`bytes_per_block=0` 路径及 30/30 零泄漏隔离均已实证；`bzip2 1.0.8` 官方 `SHA-256` 仍诚实保留 **`UNRESOLVED`**（统一使用官方 `SHA-512` 校验，绝不从第三方镜像编造）。
- **`OPEN-P103-02`（Windows `ENABLE_CNG=ON` 与 WinZip AES-128/256 运行时实际能力）— 当前状态：拆分保留（`DEPENDENCY_BUILD_LINK = VERIFIED @ P1-03-01`，`RUNTIME_AES_CAPABILITY = TO_VALIDATE @ P1-03-02`）**
  - **严格区分 `Dependency Build Verified ≠ Runtime Capability Proven`：** `P1-03-01` 已证明 Windows MSVC/Clang 可离线静态编译并链接 `ENABLE_CNG=ON` (`bcrypt`)；但这**不代表** WinZip AES-128/256 的真实运行时加解密能力已在 `Backend Manager` 中实证通过。
  - Windows `PORTABLE` 下 `AES-128/256 READ` 仍保持 **`TO_VALIDATE`**，待 `P1-03-02` 获批实现后经 `T-BM-03` 与 `T-BM-06d`（真实加密微样本读穿 `data_block()` + 错密拒绝）实测证明（缺运行时实证前绝不宣称 `SUPPORTED`）。
- **既有开放项真实状态保持不变：** `OPEN-01` (`PARTIAL`)、`OPEN-02` (`PARTIAL / TO_VALIDATE`)、`OPEN-03` (`DEFERRED`)、`OPEN-04` (`NOT_TESTED / PLANNED`) 严禁改写为 `PASS`；`OPEN-CI-01` 保持 `CLOSED / RESOLVED (@ R4)`。
