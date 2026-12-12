# ARCX `P1-02B` / `P1-02B-R1` / `P1-02B-R2` Path Engine 最终验收报告

- **验收结论：** **`P1-02B ACCEPTED`（设计冻结、代码实现、Linux/Windows 本地实机与 GitHub Actions 四平台 CI 全部 `PASS`）**
- **仓库：** `https://github.com/xiaokanchengyang/arcx`
- **开发分支：** `phase1-p1-02b-path-engine`
- **P1-02A 基线分支 / Commit：** `phase1-p1-02a-context-error-cancel` (`042dc08ea62a1d0ee45982dac90c52cac9febf17`)
- **已通过四平台 CI 的代码基线 Commit：** `f87a0c4`（`f87a0c4968d3b5c213c85b6fa8818f77d6c64f8d`）
- **最新四平台 CI Run URL：** https://github.com/xiaokanchengyang/arcx/actions/runs/48932776888 （**Linux GCC / Linux Clang / Windows MSVC / Windows Clang 全部 `PASS`**）
- **公共 C API 状态：** **`UNFROZEN`（`ARCX_API_FROZEN == 0`，`ARCX_API_DRAFT_VERSION == 1u`，`0.1.0-dev`）**
- **导出符号范围：** **精确 30/30 公开函数白名单不变**（[`src/libarcx/libarcx.map`](src/libarcx/libarcx.map) 与 [`scripts/verify_pe_exports.ps1`](scripts/verify_pe_exports.ps1)），`0` 个 `utf8proc_*`、`arcx_prepared_path*`、`arcx_collision_*`、`arcx_siphash*` 或 `arcx_plat_*` 符号泄漏。
- **阶段红线确认：** 未引入 `libarchive`、未启动 `P1-03` Backend Manager、未编写 JSON Writer / `doctor` / `backends` / `formats` / 真实归档读写或写盘压缩解压业务、未使用 TSan suppression。

---

## 1. 交付 Commit 清单（`042dc08..f87a0c4`）

| 序号 | Commit | 说明 |
|---:|---|---|
| 1 | `d697b6b` | `docs(p1-02b): finalize path engine implementation contract`（`P1-02B-00-R2` & `ADR-0009 Rev.3` 冻结） |
| 2 | `0803712` | `build(p1-02b): integrate pinned utf8proc dependency`（`utf8proc 2.12.0` + `CMake` + `SBOM` + `LICENSE`） |
| 3 | `a570635` | `feat(p1-02b): implement path parser and validation`（早快照 13 步解析 + 双正交策略 + 展示转义） |
| 4 | `15e0ee5` | `feat(p1-02b): implement transactional collision trie`（CSPRNG SipHash-2-4 + Robin Hood + 两阶段事务 Trie） |
| 5 | `9bbbdd7` | `test(p1-02b): complete path security and fault injection suite`（`20×4`、`S-01`–`S-23`、OOM、`fuzz_path_engine.c` + 7 语料） |
| 6 | `466baa6` | `ci(p1-02b): validate Linux and Windows dependency modes`（CI 矩阵与双平台验证脚本） |
| 7 | `3b136dd` | `fix(ci): handle expected Windows CMake rejection`（R1 独立 `Invoke-ExpectedCMakeFailure` 与显式编译器校验） |
| 8 | `a7d4685` | `fix(path): resolve parser, collision and utf8proc review findings`（`limits` 校验、`SIZE_MAX` 溢出保护、CMake `utf8proc` 逐文件 `SHA-256`） |
| 9 | `0f54a8f` | `test(path): strengthen transaction and portability regressions`（`matched_stack` OOM、`explicit_dir`、全 7 语料、`utf8proc` 篡改负向测试） |
| 10 | `3df6eac` | `fix(ci): stream live output in Windows verification script`（消除 PowerShell 函数输出捕获阻塞） |
| 11 | `7d2f3b3` | `fix(platform): include limits.h for ULONG_MAX on Windows`（修复 `MSVC 19.52` / `Clang 23.1.4` 实测暴露的 `ULONG_MAX` 编译错误） |
| 12 | `9484d45` | `ci(p1-02b): pass Windows MSVC and Clang portable lanes`（归档 Windows 11 本地双工具链 PASS 日志） |
| 13 | `f87a0c4` | `fix(ci): support arbitrary CMakeCache CMAKE_C_COMPILER types on Windows`（R2 修复 `CMakeCache.txt` `CMAKE_C_COMPILER` 缓存类型通配与路径规范化对比，消除 CI Step 7 `Start-Process` 阻塞） |

---

## 2. 独立审查与 R1 / R2 修复明细

1. **Path Parser 与平台层审查（`arcx_path.c` / `platform_win32.c`）：**
   - 保留**早快照隔离**（先验证输入结构体与长度上限，深拷贝至私有 `pp->raw_bytes`，后续仅读私有快照，`raw_bytes` 绝对不可变）；
   - R1 补充 `limits != NULL` 时的 `limits->struct_size` / `limits->version` 校验（拒绝未初始化/错误版本结构体返 `ARCX_PERR_INVALID_ARG`）及 `raw_len > SIZE_MAX - 1u` 防回绕；
   - R2 前实机 Windows 验证暴露 `src/libarcx/platform/platform_win32.c:144` 引用 `ULONG_MAX` 缺 `<limits.h>`，已在 `7d2f3b3` 补齐 `#include <limits.h>` 并在 MSVC `/W4 /WX` 与 Clang `-Werror` 双通。
2. **Collision Trie 与 SipHash 审查（`collision_key.c`）：**
   - 官方 SipHash-2-4 `64` 组参考向量校验通过；每个 `arcx_collision_index` 独立调用 OS CSPRNG（Linux `getrandom`/`/dev/urandom`；Windows `BCryptGenRandom`），RNG 失败强制 Fail-Closed（`ARCX_PERR_RNG_FAILED = 1502`）；
   - Robin Hood Open Addressing（硬探针上限 `64`、负载因子 `0.70`）+ `hash_hook` 模拟同摘要碰撞；两阶段只读探路 + 预分配 + 单点提交，`OOM` 或冲突发生后 0 索引污染、0 计数变化；非递归迭代析构验证 `1000` 层深度；
   - R1 补充 `arcx_trie_node_create()` / `arcx_rh_needs_grow()` 整数溢出边界、`opts->limits` 结构体校验、`matched_stack` 超过 128 层堆分配路径 OOM 回归以及 `implicit_dir -> explicit_dir` 状态查找断言。
3. **依赖供应链与构建校验（`ArcxDependencies.cmake` / `prepare_utf8proc.{sh,ps1}`）：**
   - 锁定 `utf8proc 2.12.0`（commit `79cdd5ab40c79afa559f689ffc13b76812dee1ac`，Unicode `18.0.0`，Release tarball SHA-256 `a393fbef160835fb315bc3e91ba8d86f7a73a7cec9e6198b6c60b848b498bfeb`）；
   - `ArcxDependencies.cmake` 与准备脚本均不单独依赖 `.arcx_utf8proc.stamp`，在 `PORTABLE` 配置阶段强制对 `utf8proc.h`（`08da85e8...`）、`utf8proc.c`（`f38438eb...`）、`utf8proc_data.c`（`b4911d41...`）、`LICENSE.md`（`3b510150...`）逐文件执行 `file(SHA256 ...)` 校验，已在 `NEGATIVE_UTF8PROC_TAMPER` 验证单字节篡改即 `FATAL_ERROR`；
   - Linux 支持 `SYSTEM`（拒绝 `< 2.12.0`）与 `PORTABLE`；Windows `SYSTEM` + `ARCX_ENABLE_UTF8PROC=ON` 明确 `FATAL_ERROR` (`UNSUPPORTED`)，Windows 仅支持 `-DARCX_DEPENDENCY_MODE=PORTABLE` + `-DUTF8PROC_STATIC` 静态内嵌（`0` 导出泄漏）；CMake 配置阶段 `FETCHCONTENT_FULLY_DISCONNECTED=OFF` 强制拒绝。
4. **Windows CI 失败闭环（R1 / R2）：**
   - R1 修复 `Verify Windows SYSTEM + utf8proc=ON Fails Explicitly (UNSUPPORTED)` 在 PowerShell 下因 `2>&1` 抛出 `NativeCommandError` 导致退出码 1 的问题，封装 `Invoke-ExpectedCMakeFailure`；
   - R2 修复 Run `48908009142` 中 `CMakeCache.txt` 正则 `^CMAKE_C_COMPILER:FILEPATH=(.+)$` 因部分环境下未带 `:FILEPATH` 导致误报 `Missing CMAKE_C_COMPILER`，改为显式传 `-DCMAKE_C_COMPILER:FILEPATH=...` 并用 `^CMAKE_C_COMPILER(?::[^=]+)?=(.+)$` + `[System.IO.Path]::GetFullPath(...)` 规范化路径比对；同时在 `ci.yml` 与 `verify_p1_02b_windows.ps1` 中统一去掉 `Start-Process` 阻塞，确保不允许缺失时静默跳过检查。

---

## 3. 测试覆盖真实性核查

1. **20×4 矩阵（[test_path_matrix_20x4.c](tests/unit/test_path_matrix_20x4.c)）：** `20` 组路径输入 × `4` 种策略（`POSIX_BYTES`、`NTFS_WIN32`、`MACOS_APFS`、`CROSS_STRICT`）= **80/80 项**真实调用 `arcx_collision_index_insert_input()` 并校验 `status`、`arcx_error_category`、`arcx_path_error_code` 及 `raw_bytes` 逐字节不可变，在全平台 CTest `P1_02B_PathMatrix20x4` 中实际运行。
2. **S-01～S-23 安全/边界测试（[test_path_parser.c](tests/unit/test_path_parser.c)、[test_path_collision.c](tests/unit/test_path_collision.c)、[test_path_security_fuzz.c](tests/unit/test_path_security_fuzz.c)）：**
   - 覆盖空路径 `1101`、全分隔符 `///` `1102`、文件尾 `/` `1104`、恶意参数/结构体/limits `1103`、内嵌 NUL `1201`、反斜杠/UNC `1202`、盘符 `1203`、前导 `/` 绝对路径 `1204`、`.`/`..` `1205`、RFC-3629 UTF-8（overlong / surrogate / `> U+10FFFF` / 截断 / 非法 continuation）`1206`、Win32 非法字符 `1207`、Win32 保留名（含 `COM1–9`/`LPT1–9`、`COM¹–COM³`/`LPT¹–LPT³` 上标、多扩展名、主干尾空格）`1208`、尾随点空格 `1209`、路径超长 `1301`、深度超限 `1302`、条目上限 `1303`、单目录子节点预算 `1304`、Hash 探测预算 64 `1305`、Trie 节点上限 `1306`、精确/大小写/Unicode 规范化/文件-目录双向碰撞 `1401–1404`、OOM 全注入 `1501` 与 CSPRNG 失败闭锁 `1502`。
3. **OOM 故障注入：** 通过内部白盒钩子 `arcx_path_set_alloc_hooks_for_test()` 对 `arcx_prepared_path_create`、`arcx_collision_index_create`、`arcx_collision_index_insert`（含 `matched_stack` 堆路径、Rehash `pending_slots`、多级节点及 `branch_table` 分配点）逐一注入分配失败，验证返回 `ARCX_PERR_OOM`、`out_err == NULL` 不崩溃、零泄漏（ASan+LSan）且既有 Trie 统计和 `lookup` 结果完全不变。
4. **Fuzz 测试真实状态区分：**
   - **CTest 内置确定性 Fuzz + 回归语料：** `P1_02B_PathSecurityFuzz` 执行 2,500 次伪随机变异（含单调严格性不变量与展示 UTF-8 安全检查）及全部 7 组种子语料回归 —— 在 Linux 与 Windows **全量 CTest PASS**。
   - **本机 LibFuzzer 实跑：** 编译 [tests/fuzz/fuzz_path_engine.c](tests/fuzz/fuzz_path_engine.c)（`clang -fsanitize=fuzzer,address,undefined -DARCX_STATIC -DUTF8PROC_STATIC`）加载 `tests/fuzz/corpus/*`（7 个 `.bin` 种子），在 R2 代码基线本地实跑 **`-runs=1000`**：完成 1,000 次迭代（`<1s`，`cov: 1049 ft: 2351`），`0` 崩溃 / `0` 内存泄漏 / `0` UBSan 触发。
   - **GitHub Actions LibFuzzer 状态：** `ubuntu-latest` runner 若未预装 `libclang_rt.fuzzer`，工作流编译 `fuzz_path_engine.c` 目标（`-Werror`）后会在尝试链接 `-fsanitize=fuzzer` 时回退报告跳过 LibFuzzer 二进制执行，此时以 `P1_02B_PathSecurityFuzz` 覆盖确定性 fuzz，不在未实际安装运行库的 CI 环境虚报 LibFuzzer 跑过。

---

## 4. 验证矩阵（云端 CI 与本地实机严格分离）

### 4.1 GitHub Actions 云端验证（Commit `f87a0c4` -> Run [`48932776888`](https://github.com/xiaokanchengyang/arcx/actions/runs/48932776888)）

| Job | 执行覆盖项 | 最终结论 |
|---|---|---:|
| **`Linux (gcc)`** (`150498845444`) | `prepare_utf8proc.sh`、负向检查（旧 system `utf8proc` & `FETCHCONTENT_FULLY_DISCONNECTED=OFF`）、`PORTABLE` 构建与 `11/11` CTest、`30/30` ELF、安装与 C11/C++17 + `pkg-config` 动静消费者、`SYSTEM` 预装前缀构建与 `11/11` CTest | **`PASS`** |
| **`Linux (clang)`** (`150498845385`) | 同上全部 `PORTABLE` + `SYSTEM` + `30/30` ELF + 消费者 + `ASan+UBSan` (`11/11`, `detect_leaks=1`) + **零 suppression `TSan`** (`11/11`) + Fuzz 目标编译检查 | **`PASS`** |
| **`Windows (msvc)`** (`150498845446`) | VS x64 + `prepare_utf8proc.ps1`、`SYSTEM + utf8proc=ON -> UNSUPPORTED` 负向拒绝、`PORTABLE` Release（DLL + Static + CLI + Tests `/W4 /WX`）与 `CMakeCache` 编译器校验、`11/11` CTest、`arcx.dll` & `test_export_visibility.dll` **30/30 PE 白名单**、`find_package` 默认/Shared/Static C11 & C++17 消费者 | **`PASS`** |
| **`Windows (clang)`** (`150498845176`) | VS x64 + LLVM 22+ 安装（`OPEN-CI-01`：`23.1.4` 404 时回退 `22.1.8`）+ 同目录/版本检查、`prepare_utf8proc.ps1`、`SYSTEM -> UNSUPPORTED`、`PORTABLE` Release（`-Werror`）与 `CMakeCache` 编译器校验、`11/11` CTest、**30/30 PE 白名单**、全套 `find_package` C11 & C++17 消费者 | **`PASS`** |

### 4.2 本地实机验证（Commit `0f54a8f` / `7d2f3b3` / `9484d45` / `f87a0c4`）

| 验证维度 | 实测环境与版本 | 覆盖项与核心指标 | 归档日志 | 状态 |
|---|---|---|---|---:|
| **Linux GCC (`PORTABLE` + `SYSTEM`)** | `gcc 16.2.1` + `cmake 4.5.1` + `ninja 1.13.2` | Release 动/静双库、CLI、`11/11` CTest、`30/30` ELF、`find_package` C11/C++17、`pkg-config --static` (`-lpthread` / `-lutf8proc`) | [`p1_02b_linux_gcc_portable.log`](tests/phase1/p1_02b_reports/p1_02b_linux_gcc_portable.log)、[`p1_02b_linux_gcc_system.log`](tests/phase1/p1_02b_reports/p1_02b_linux_gcc_system.log) | **`PASS`** |
| **Linux Clang (`PORTABLE` + `SYSTEM`)** | `clang 23.1.5` + `cmake 4.5.1` + `ninja 1.13.2` | 同上全流程 + `30/30` ELF + `pkg-config --static` | [`p1_02b_linux_clang_portable.log`](tests/phase1/p1_02b_reports/p1_02b_linux_clang_portable.log)、[`p1_02b_linux_clang_system.log`](tests/phase1/p1_02b_reports/p1_02b_linux_clang_system.log) | **`PASS`** |
| **Linux 清理器与负向门禁** | `clang 23.1.5` Debug (`ASAN_UBSAN` & 零 suppression `TSAN`) | `ASan+UBSan` `11/11`、`TSan` `11/11`（0 suppression）、`NEGATIVE_OLD_UTF8PROC`、`NEGATIVE_NETWORK_BLOCK`、`NEGATIVE_UTF8PROC_TAMPER`、`ARCX_API_FROZEN == 0` | [`p1_02b_linux_sanitizers_neg.log`](tests/phase1/p1_02b_reports/p1_02b_linux_sanitizers_neg.log) | **`PASS`** |
| **本地 LibFuzzer** | `clang 23.1.5` (`-fsanitize=fuzzer,address,undefined`) | `tests/fuzz/fuzz_path_engine.c` + 7 种子语料，`-runs=1000` (`cov: 1049 ft: 2351`, `0` 崩溃/泄漏) | 本轮 R2 实测命令 | **`PASS`** |
| **Windows 11 本地 MSVC** | `Windows NT 10.0.26300.0`, `MSVC 19.52.37029` (`cl 14.52.37025`), `CMake 4.3.1-msvc1`, `Ninja 1.13.2` | `prepare_utf8proc.ps1`、`WIN_SYSTEM_REJECT=PASS (rc=1)`、`PORTABLE` `/W4 /WX`、`11/11` CTest（`80/80` 矩阵、`rounds=4 total_polls=3084`）、`30/30` PE exports、8/8 C11/C++17 消费者 | [`p1_02b_win_summary.log`](tests/phase1/p1_02b_reports/p1_02b_win_summary.log)、[`p1_02b_win_msvc.log`](tests/phase1/p1_02b_reports/p1_02b_win_msvc.log) | **`PASS`** |
| **Windows 11 本地 Clang** | `Windows NT 10.0.26300.0`, **LLVM `Clang 23.1.4`** (`D:\change\LLVM\bin\clang.exe`) | 同上全流程 + `-Werror`、`11/11` CTest（`80/80` 矩阵、`rounds=4 total_polls=2495`）、`30/30` PE exports (`llvm-readobj`)、8/8 C11/C++17 消费者 | [`p1_02b_win_summary.log`](tests/phase1/p1_02b_reports/p1_02b_win_summary.log)、[`p1_02b_win_clang.log`](tests/phase1/p1_02b_reports/p1_02b_win_clang.log) | **`PASS`** |
| **macOS `APFS` 实卷 / `.dylib`** | — | 继续按 `OPEN-03` 延期，不用 Linux 模拟代替实机验证 | — | **`DEFERRED`** |

---

## 5. 保留的未解决事项（未随本轮关闭）

1. **`OPEN-01`（`PARTIAL`）：** Linux 测试环境缺失 `en_US.UTF-8` locale。
2. **`OPEN-02`（`PARTIAL` / `TO_VALIDATE`）：** `libarchive 3.8.11` ZIP `mktime`/`localtime_r` `libc` TSan 竞态（`0.1` 禁用多 Context 并发 ZIP 头部）。
3. **`OPEN-03`（`DEFERRED`）：** macOS `APFS` 实卷大小写/NFD 验证与 `.dylib` 构建验证继续延期。
4. **`OPEN-04`（`NOT_TESTED` / `PLANNED`）：** `ARCX` 命名合规检索与正式漏洞响应渠道尚未建立。
5. **`OPEN-CI-01`（未解决）：** [`.github/workflows/ci.yml`](.github/workflows/ci.yml) Windows `Clang` CI 在线下载 `LLVM-$ver-win64.exe` 缺少官方 SHA-256 校验（且 `23.1.4` 404 时回退 `22.1.8`）；`NTFS_WIN32` 碰撞策略保持已记录的保守 `utf8proc_tolower()` 近似边界模型（`TO_VALIDATE` 宿主真实 NTFS `$UpCase` 大集合对照）。

> **阶段停步声明：** `P1-02B` 现已正式达到 **`ACCEPTED`** 条件；按规划停止在 `P1-02B` 收口点，**不自动启动 `P1-03`（Backend Manager）开发**，等待外部独立复审确认。
