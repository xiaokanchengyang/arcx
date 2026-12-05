# ARCX Phase 0 第一阶段（P0-01 至 P0-04）工作与验证汇总报告

> **[v1.0.4 历史快照说明]** 本文件保留为第一批（Round 1）执行时的原始历史记录快照；截至 **v1.0.4**，全量 `P0-01`～`P0-12` 的唯一权威当前状态请以 [`docs/05-quality/PHASE0_RESULTS.md`](docs/05-quality/PHASE0_RESULTS.md)、[`docs/PROJECT_STATUS.md`](docs/PROJECT_STATUS.md) 与 [`PHASE0_CLOSURE_V1_0_4.md`](PHASE0_CLOSURE_V1_0_4.md) 为准。

> **用途：** 本文件汇总本轮在 ARCX v1.0.1 基线上执行的全部 Phase 0 技术验证原型、命令、编译/测试结果、实测原始数据、暴露的架构问题及文档同步清单，供外部审阅（如 GPT 独立校验）逐项核对。

---

## 1. 任务范围与约束遵守情况

- **基线目录：** `/home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack`
- **执行范围：** 严格限定为 `P0-01`、`P0-02`、`P0-03`、`P0-04`；**未**提前实现 `P0-05` 至 `P0-12`，**未**启动 `0.1 Core Skeleton` 业务开发，**未**冻结公共 C API。
- **工程红线核查：**
  - 核心语言：ISO C11（`CMAKE_C_STANDARD 11`, `CMAKE_C_EXTENSIONS OFF`），严厉警告 `-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror` 全开零警告通过；
  - 构建体系：`CMake 4.5.1 + Ninja 1.13.2`；
  - 禁止项：C 测试原型中**未使用** `system()`、`popen()`、`archive_write_disk`、`archive_read_support_format_all()`；
  - 系统权限：未擅自修改系统配置或执行 `pacman` 安装，所有工具均在用户完成安装确认后验证使用。

---

## 2. 本轮新增与修改文件清单

### 2.1 新增测试工程与日志（`tests/phase0/`）
- **`P0-01` 构建环境验证：**
  - `tests/phase0/p0_01_environment/CMakeLists.txt`
  - `tests/phase0/p0_01_environment/src/main.c`
  - `tests/phase0/p0_01_environment/check_env.sh`
  - `tests/phase0/p0_01_environment/build_and_run.sh`
  - `tests/phase0/p0_01_environment/README.md`
  - 日志：`tests/phase0/reports/p0_01_env_check.log`、`p0_01_build_gcc.log`、`p0_01_build_clang.log`
- **`P0-02` 核心格式能力验证：**
  - `tests/phase0/p0_02_format_matrix/CMakeLists.txt`
  - `tests/phase0/p0_02_format_matrix/src/main.c`
  - `tests/phase0/p0_02_format_matrix/run.sh`
  - `tests/phase0/p0_02_format_matrix/README.md`
  - 日志：`tests/phase0/reports/p0_02_format_matrix.log`
- **`P0-03` 过滤器与多线程验证：**
  - `tests/phase0/p0_03_filter_matrix/CMakeLists.txt`
  - `tests/phase0/p0_03_filter_matrix/src/main.c`
  - `tests/phase0/p0_03_filter_matrix/run.sh`
  - `tests/phase0/p0_03_filter_matrix/README.md`
  - 日志：`tests/phase0/reports/p0_03_filter_matrix.log`
- **`P0-04` 外部程序回退验证：**
  - `tests/phase0/p0_04_external_fallback/CMakeLists.txt`
  - `tests/phase0/p0_04_external_fallback/src/main.c`
  - `tests/phase0/p0_04_external_fallback/run.sh`
  - `tests/phase0/p0_04_external_fallback/canary_bin/{gzip,zstd,xz,bzip2,lz4,lzop,lrzip,grzip,compress}`（受控陷阱脚本）
  - `tests/phase0/p0_04_external_fallback/canary_hits.log`
  - `tests/phase0/p0_04_external_fallback/README.md`
  - 日志：`tests/phase0/reports/p0_04_external_fallback.log` 及 6 份 `p0_04_strace_*.log`

### 2.2 新增与同步的设计/状态文档（`docs/`）
- **新建：** `docs/05-quality/PHASE0_RESULTS.md`（统一验证结果台账）
- **同步更新：**
  - `docs/PROJECT_STATUS.md`
  - `docs/ROADMAP.md`
  - `docs/02-engine/CAPABILITY_MODEL.md`
  - `docs/02-engine/FORMAT_SUPPORT.md`
  - `docs/03-security/RESOURCE_AND_CONCURRENCY.md`
  - `docs/decisions/ADR-0006-libarchive-boundary.md`

---

## 3. 实验环境实测基线

- **OS：** `Linux sandbox 6.18.58.1-microsoft-standard-WSL2 x86_64 GNU/Linux` (Arch Linux)
- **编译器与构建工具：** `gcc 16.2.1`、`clang 23.1.5`（含 `compiler-rt 23.1.5-1`、`llvm 23.1.5-1`、`clang-tidy`）、`cmake 4.5.1`、`ninja 1.13.2`、`pkgconf 3.0.11`
- **调试/监控/交叉工具：** `strace 7.3`、`gdb 18.1`、`tar 1.35`、`zip 3.0`、`unzip 6.00`、`7z 26.06`
- **核心库与头文件：** `libarchive 3.8.11-2`（`/usr/include/archive.h`, `archive_entry.h`）、`zlib 1.4`、`zstd 1.6.0`、`xz 5.8.4`、`bzip2 1.0.8`、`lz4 1.11.1`
- **本机仍缺：** `libarchive 3.8.11` 上游 `.c` 源码包（`/usr/src` 与 `/var/cache/pacman/pkg/` 均无）

---

## 4. 逐项实测细节与原始结论

### P0-01：构建环境验证 — **`PASS`**
- **执行脚本：** `check_env.sh` & `build_and_run.sh`
- **编译覆盖：** 分别以 `CC=gcc` 与 `CC=clang` 执行 `cmake -G Ninja` 与 `cmake --build`，均零警告通过并运行成功。
- **运行输出（GCC 与 Clang 一致）：**
  - `__STDC_VERSION__`: `201112L`
  - `libarchive` 头文件与运行时一致：`libarchive 3.8.11 (3008011)`
  - `archive_version_details()`:
    `libarchive 3.8.11 zlib/1.4 liblzma/5.8.4 bz2lib/1.0.8 liblz4/1.11.1 libzstd/1.6.0 libxml2/2.15.4 openssl/4.1.0 libb2/bundled libacl/2.4.0`
  - `archive_liblzo2_version()`: `NULL`（未链接 `lzo2`）
- **附加发现（`ldd /usr/lib/libarchive.so.13.8.11`）：** Arch 官方 `libarchive` 因链接 `libxml2.so.16` 而传递拉入 `libicuuc.so.78`、`libicudata.so.78`、`libstdc++.so.6`。

---

### P0-02：`libarchive 3.8.11` 核心格式能力验证 — **`PASS`**
- **编译构建：** `CC=gcc cmake -G Ninja` 编译通过（初次因 `-std=c11` 禁扩展导致 `clock_gettime` 隐式声明，已改为 ISO C11 `timespec_get(&ts, TIME_UTC)` 并重跑通过）。
- **测试样本：** 多文件（文本 `4096B` + 二进制 `1024B` + 短文本 `18B`）、0 字节空文件（`empty.bin`）、`271` 字节深层长路径；覆盖可寻址内存（`archive_write_open_memory`/`archive_read_open_memory`）与不可寻址流回调（仅 `open/write/close` 或 `read`，无 `seek` 回调）；读路径禁止 `archive_read_support_format_all()`。

| 格式 | `write(seek_mem)` | `write(stream_cb)` | `read(seek_mem)` | `read(stream_cb)` | L4 探针耗时 | 外部 CLI 双向交叉验证 |
|---|---|---|---|---|---|---|
| `tar_ustar` | **FAIL** (271B 长路径 `write_header` 返回 `ARCHIVE_FAILED`) | **FAIL** (同左) | 未生成完整包 | 未生成完整包 | `0.027 ms` | `tar -tf` 仅见前 4 条短路径；**`LIMITED`** |
| `tar_gnutar` | `PASS` (`10752B`) | `PASS` (`20480B`) | `PASS` (`5` 条目) | `PASS` (`5` 条目) | `0.003 ms` | `tar -tf` & 反向读取全通过；**`SUPPORTED`** |
| `pax_restricted` | `PASS` (`10752B`) | `PASS` (`20480B`) | `PASS` (`5` 条目) | `PASS` (`5` 条目) | `0.004 ms` | `tar -tf` 全通过；**`SUPPORTED`** |
| `pax` | `PASS` (`10752B`) | `PASS` (`20480B`) | `PASS` (`5` 条目) | `PASS` (`5` 条目) | `0.008 ms` | `tar -tf` 全通过；**`SUPPORTED`** |
| `zip_deflate` | `PASS` (`1596B`) | `PASS` (`10240B`) | `PASS` (`5` 条目) | `PASS`* (`LIMITED`) | `0.011 ms` | `unzip -t`、`7z t` 及反向 `zip` 读取全通过 |
| `zip_store` | `PASS` (`6375B`) | `PASS` (`10240B`) | `PASS` (`5` 条目) | `PASS`* (`LIMITED`) | `0.008 ms` | `unzip -t`、`7z t` 全通过 |
| `zip_zstd` | `PASS` (`1600B`) | `PASS` (`10240B`) | `PASS` (`5` 条目) | `PASS`* (`LIMITED`) | **`31.182 ms`** | `7z t` (26.06) 通过，但 **`unzip 6.00` 拒绝：`need PK compat. v6.3 (can do v4.6)`** |
| `7zip` | `PASS` (`648B`) | `PASS` (`10240B`) | `PASS` (`5` 条目) | **FAIL** (`ARCHIVE_FATAL`, `Seek error`) | `1.430 ms` | `7z t` & 反向 `7z` 读取全通过；`stream_read` 为 **`UNSUPPORTED`** |

*\*注：`zip_*` 在 `read(stream_cb)` 使用 `archive_read_support_format_zip_streamable()` 时，由于 `libarchive` 写出 ZIP 使用 Data Descriptor，**局部文件头中 `archive_entry_size_is_set(entry) == 0`（`size` 直到读完条目数据块后才确定）**。按实际读出字节做 `memcmp` 校验全部通过，因此流式 ZIP 读归类为 **`LIMITED`**。*

---

### P0-03：过滤器与多线程验证 — **`PASS`（暴露关键安全缺口）**
- **编译构建：** `CC=gcc cmake -G Ninja` 编译通过（定义了 `_POSIX_C_SOURCE=200809L` 以使用 `clock_gettime` 与 `getrusage`）。
- **选项探测结果（`archive_write_set_filter_option` / `archive_read_set_filter_option`）：**
  - `compression-level`（写）：`gzip`/`zstd`/`xz`/`bzip2`/`lz4` 均接受合法级别返回 `ARCHIVE_OK`；越界/非数字均返回 `ARCHIVE_FAILED`。
  - `threads`（写）：
    - `zstd` 与 `xz`：`threads=1`, `4`, `0` 返回 `ARCHIVE_OK`；`threads=-1` 返回 `ARCHIVE_FAILED`（**`SUPPORTED`**）。
    - `gzip`、`bzip2`、`lz4`：均返回 `ARCHIVE_FAILED (Undefined option)`（**`UNSUPPORTED`**）。
  - 写入侧 `memlimit` / `windowLog`：5 个过滤器均返回 `ARCHIVE_FAILED (Undefined option)`。
  - **解压侧内存限制（重大安全发现）：**
    - 对 5 个过滤器调用 `archive_read_set_filter_option(ar, "<name>", "memlimit", ...)` 全部返回 **`ARCHIVE_FAILED (Unknown module name: '<name>')`**；
    - 构造 `XZ level=9`（~64 MiB 字典）归档后，设置 `memlimit=1048576`（1 MiB）依然无任何拦截地解压出了全部 `4,194,304` 字节；
    - 用 `strings /usr/lib/libarchive.so.13.8.11 | grep memlimit` 确认二进制中**根本不存在 `memlimit` 选项字符串**。
- **独立进程多线程基准（`32 MiB` 半可压缩数据，每个配置单独进程运行以隔离 `ru_maxrss`）：**

| 过滤器 | `threads` | `level` | Wall (ms) | CPU (ms) | 输出大小 (bytes) | 峰值 RSS (KiB) |
|---|---:|---:|---:|---:|---:|---:|
| `zstd` | `1` | `6` | `403.8` | `443.3` | `11,370,625` | `92,784` |
| `zstd` | `2` | `6` | `220.3` | `462.5` | `11,370,625` | `98,208` |
| `zstd` | `4` | `6` | `167.6` | `584.5` | `11,370,625` | `106,264` |
| `xz` | `1` | `3` | `6,804.2` | `6,800.0` | `11,976,064` | `83,200` |
| `xz` | `2` | `3` | `3,272.2` | `5,727.8` | `11,954,480` | `151,124` |
| `xz` | `4` | `3` | `1,810.8` | `4,690.4` | `11,954,480` | `190,916` |
| `gzip` | `-` | `6` | `501.4` | `501.4` | `12,296,797` | `52,484` |
| `bzip2` | `-` | `6` | `1,120.7` | `1,120.6` | `11,973,726` | `56,208` |
| `lz4` | `-` | `1` | `45.4` | `45.4` | `15,315,192` | `64,616` |

---

### P0-04：外部程序回退验证 — **`PARTIAL`**
- **已完成（运行时 `strace` + 二进制字符串验证）：**
  1. `strings /usr/lib/libarchive.so.13.8.11` 检出：
     `Using external {grzip,lrzip,lzop} program for {decompression,compression}` 与 `Can't launch external program: %s`。
  2. **ARCX 安全守卫开启（`native-only`：检查 `archive_*_version() != NULL`，禁用 `*_program`）：**
     在正常 `PATH`、空 `PATH=""`、Canary 陷阱 `PATH` 三种环境下，`gzip`/`zstd`/`xz`/`bzip2`/`lz4` 全通过内存写入+读回，`lzop` 被守卫跳过；`strace -f -e trace=execve,clone,clone3,vfork,fork` 记录到 **0 次子进程创建（`vfork`/`clone`/`fork` = 0，0 次外部 `execve`，0 次 Canary 命中）**。
  3. **无守卫对照组（`unlinked-write` & `read-probes`）：**
     - 写入探测：`archive_write_add_filter_{lzop,lrzip,grzip}` 返回 `ARCHIVE_WARN`，随后立即调用 `vfork()` + `execve("lzop" / "lrzip -q" / "grzip")`；首轮未忽略 `SIGPIPE` 时，因外部子进程早退写管道直接触发 `SIGPIPE` 杀掉了测试进程！
     - 读取探测：`archive_read_support_filter_{lzop,lrzip,grzip}` 遇到对应魔数（`LZO`/`LRZI`/`GRZipII`）打开时立即 `vfork()` + `execve("... -d ...")` 并触发 Canary 命中。
     - `compress`（LZW）、`b64encode`、`uu`、`rpm` 经测无外部进程派生。
- **未完成（故标 `PARTIAL`）：**
  - 本地尚无 `libarchive 3.8.11` 上游 `.c` 源码，未能对全部过滤器源码中的 `#ifndef HAVE_LIB...` 回退分支进行静态源码全路径审计。

---

## 5. 暴露出的架构/设计关键点（供 GPT 重点复核）

1. **`max_codec_memory_bytes` 在 `libarchive` 解压路径不可执行（最高优先技术问题）：**  
   `RESOURCE_AND_CONCURRENCY.md` 原设计希望限制解码算法内存，但 `P0-03` 实证 `libarchive 3.8.11` 根本不接受解压侧 `memlimit` 选项。需复核：首版是诚实将其在 `libarchive` 后端标为 `UNSUPPORTED`，还是对高频裸流/高风险压缩器（如 `xz`/`zstd`）引入直连 `liblzma` (`lzma_stream_decoder` 自带 memlimit) / `libzstd` 解码封装？
2. **库内 `SIGPIPE` 防护风险：**  
   即使理论上阻断外部进程，作为一个可嵌入 C 库，`libarchive` 或平台层向失效管道写数据时若宿主未屏蔽 `SIGPIPE`，可能导致宿主崩溃；需要确认在 `platform/` 或进程层策略中明确处理边界（库内不能随意改进程全局 `signal()` 处理函数，但必须确保绝不进入能触发子进程管道的 `libarchive` 路径）。
3. **流式 ZIP 读取（Data Descriptor）与预先配额检查：**  
   Mode S2 流式解压不能依赖 `archive_entry_size()` 事前拦截炸弹，必须按 `archive_read_data_block()` 实际累计输出字节实时截断。
4. **`zip_zstd` 的策略定位与 L4 探针缓存：**  
   `zip_zstd` 不兼容传统 `unzip 6.00`，且每次最小内存探针耗时 `~31–44 ms`。必须确保 `portable` 禁用 `zip_zstd`，并考虑 L4 探针缓存/按需触发。
5. **`PORTABLE` 打包的 `libxml2 -> ICU -> libstdc++` 依赖链：**  
   若便携分发自行编译 `libarchive`，必须禁用非必要的 `libxml2` 支持以避免引入巨型 ICU 与 C++ 运行时。

---

## 6. 希望 GPT 重点校验的问题清单

1. **实验严谨性校验：** `P0-01`–`P0-04` 的测试方法（如 `P0-03` 独立子进程测 RSS、`P0-04` Canary `PATH` + `strace` 跟踪 `execve,clone,clone3,vfork,fork`、`P0-02` 禁用 `format_all` + `archive_entry_size_is_set` 检查）是否存在盲区或方法论漏洞？
2. **Clang 覆盖度提示：** 注意 `P0-01` 验证了 `GCC + Clang` 双编译器，而 `P0-02`、`P0-03`、`P0-04` 本轮脚本仅使用 `CC=gcc` 编译运行（尚未用 `CC=clang` 复跑一遍，虽然它们都是标准 C11 且 `-Werror`）。是否建议补跑 Clang 构建？
3. **`max_codec_memory_bytes` 架构决策建议：** 面对 `libarchive` 不支持解压 `memlimit` 的实测事实，v1.0.1 后续应选择“诚实降级标记不支持”还是“对 `xz`/`zstd` 流补充直连原生库解码器”？
4. **`P0-04` 源码审计收口条件：** 目前已有 `strace` + 二进制 `strings`/`ldd` 证据，是否必须等获取 `libarchive 3.8.11` 上游完整 `.c` 源码后再标 `PASS`？（本报告坚持严谨原则暂标为 `PARTIAL`。）
