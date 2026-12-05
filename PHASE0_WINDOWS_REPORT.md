# ARCX Phase 0 Windows 实机补充验证报告（P0-09 & P0-11 Windows）

> **[v1.0.5 复跑说明]** 已于 `v1.0.5` 基线通过独立测试包 `C:\ARCX-Windows-Test-v1.0.5` 再次实机复跑全部 `12/12` 项构建与运行（`RC=0`，长路径实测 `len~364 wchar > 320`，`P0-09`/`P0-10 NTFS`/`P0-11 DLL` 全项一致通过），当前 `tests/phase0/reports/` 中保留该次最新原始日志。
>
> **[v1.0.4 状态对齐说明]** 本报告记录 Windows 11 实机验证（v1.0.3）的原始证据；v1.0.4 在此基础上进一步完善了 `P0-07`、`P0-10`（明确区分真实 FS 与模拟策略，macOS APFS 标记 `DEFERRED`）及 `P0-12` 流水线（详见 [`docs/05-quality/PHASE0_RESULTS.md`](docs/05-quality/PHASE0_RESULTS.md) 与 [`PHASE0_CLOSURE_V1_0_4.md`](PHASE0_CLOSURE_V1_0_4.md)）。

> **用途：** 记录在真实 Windows 11 NTFS + LLVM 23.1.4 + 原生 MSVC 19.52 环境下完成 `P0-09` 与 `P0-11` Windows DLL 验证的完整实测证据，以及发现的真实 Win32 行为差异与文档回写范围（仍**未冻结正式公共 C API**，**未进入 `0.1` 业务开发**）。

---

## 1. 实测环境与原始证据

- **主机系统：** `Microsoft Windows NT 10.0.26300.0`（本地 NTFS 工作目录 `C:\ARCX-Windows-Test`，标准普通用户 Medium Mandatory Level 会话）
- **工具链：**
  - LLVM `clang 23.1.4`（`Target: x86_64-pc-windows-msvc`）、`clang++`、`clang-cl`、`lld-link`、`llvm-nm`、`llvm-readobj`
  - 原生 MSVC `cl 19.52.37029` x64（`MSVC 14.52.37025`，VS 18 + Windows 11 SDK + CMake + Ninja）
- **脚本与源码：**
  - [`tests/phase0/run_windows_checks.ps1`](tests/phase0/run_windows_checks.ps1)
  - [`tests/phase0/p0_09_windows_safety/src/main.c`](tests/phase0/p0_09_windows_safety/src/main.c)
  - [`tests/phase0/p0_11_abi_prototype/`](tests/phase0/p0_11_abi_prototype/)
- **原始运行日志：**
  - [`tests/phase0/reports/p0_09_windows_env_summary.log`](tests/phase0/reports/p0_09_windows_env_summary.log)
  - [`tests/phase0/reports/p0_09_windows_safety_clang.log`](tests/phase0/reports/p0_09_windows_safety_clang.log)
  - [`tests/phase0/reports/p0_09_windows_safety_msvc_cl.log`](tests/phase0/reports/p0_09_windows_safety_msvc_cl.log)
  - [`tests/phase0/reports/p0_11_windows_dll.log`](tests/phase0/reports/p0_11_windows_dll.log)
- **详细英文分析报告：** [`tests/phase0/reports/WINDOWS_SAFETY_AND_NTFS_VALIDATION.md`](tests/phase0/reports/WINDOWS_SAFETY_AND_NTFS_VALIDATION.md)

---

## 2. 验证结果总览（12/12 `RC=0`）

1. **`P0-09`（`PASS` —— Clang 与原生 MSVC `cl.exe` 双编译器一致通过）：**
   - 严格 UTF-8 → UTF-16LE（`MB_ERR_INVALID_CHARS`）：合法 ASCII/中文+Emoji 通过，非法序列/截断/代理项返回 `ERR_INVALID_UTF8 (win_err=1113)`；
   - 12 条 Windows 路径安全规则（盘符、UNC、`\\?\`、穿越、`CON`/`nul.tar.gz`/`COM1.txt` 保留名、尾空格/尾点、`:` 非法字符、合法中文相对路径）全数通过；
   - `\\?\` 深层嵌套（`len~357 wchar (>320)`）提取与迭代栈非递归清理均返回 `OK`；
   - **无特权 NTFS Directory Junction 防护：** 通过 `FSCTL_SET_REPARSE_POINT` 无需管理员权限创建真实 Junction（`rc=0 err=0`），随后提取 `sym_dir/pwned.txt` 被 `FILE_FLAG_OPEN_REPARSE_POINT` + 属性检查拦截并返回 `ERR_REPARSE_POINT`（`outside_file_exists=0`）；
   - **真实 NTFS 卷语义（`P0-10` Windows 补充）：** `Readme.md` vs `README.MD` 冲突（`win_err=80`），而 `café` NFC 与 NFD 在 NTFS 下可共存（`DISTINCT`, `win_err=0`），与 `P0-10` 设计的 `NTFS_WIN32` 策略（`utf8proc_tolower()` 不折叠 NFC/NFD）实测完全吻合；
   - 沙盒退出清理 `Sandbox cleanup rc=0`。
2. **`P0-11` Windows DLL & PE 导出表（`PASS` —— Linux `.so` + Windows `.dll` 双端齐备）：**
   - `arcx_proto.dll`、`arcx_proto_cpp.dll` 及 C11/C++17 `.exe` 消费端 5 项构建与 3 项运行全部 `RC=0`；
   - 跨语言布局一致：`sizeof(opts)=24 align=8 sizeof(enum)=4`；
   - `llvm-readobj --coff-exports` 确认两份 `COFF-x86-64` DLL 均仅导出精确 9 个 `arcx_proto_*` C 符号，无 C++ 修饰名泄漏。

---

## 3. 实机运行揭露的两条重要工程发现（已回写设计文档）

1. **`MoveFileExW(..., MOVEFILE_REPLACE_EXISTING)` 在目标文件被占用时返回 `ERROR_ACCESS_DENIED (5)` 而非仅 `ERROR_SHARING_VIOLATION (32)`：**
   - 当另一句柄以 `GENERIC_READ, FILE_SHARE_READ`（未共享 `FILE_SHARE_DELETE`）打开 `locked_dst.txt` 时，`CreateFileW(..., GENERIC_WRITE, 0, ...)` 返回 **`win_err=32 (ERROR_SHARING_VIOLATION)`**，而 `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING)` 返回的是 **`win_err=5 (ERROR_ACCESS_DENIED)`**。
   - **设计修正（已回写 `STAGING_AND_RECOVERY.md`、`CROSS_PLATFORM.md`、`ADR-0008`）：** ARCX 在 Windows 上的 Mode B 文件覆盖/提交冲突诊断**必须同时识别 `ERROR_SHARING_VIOLATION (32)` 与 `ERROR_ACCESS_DENIED (5)`**，避免误将占用冲突当成普通 ACL 权限不足。
2. **Windows `Low Mandatory Level`（`S-1-16-4096`）与重解析点创建权限：**
   - 排查过程中实测确认：`Low Mandatory Level` 沙盒终端会被 Windows MIC 内核策略拒绝 `FSCTL_SET_REPARSE_POINT`/`mklink /J`（`err=5`），而在标准普通用户 `Medium Mandatory Level` 会话下可无需管理员权限直接成功。

---

## 4. Phase 0 遗留客观边界（保持诚实标注，不夸大）

- **`P0-07`（`PARTIAL`）：** Linux 宿主未生成 `en_US.UTF-8` locale，且 `libarchive 3.8.11` ZIP `mktime`/`localtime_r` 保留 3 条 `libc` 时区缓存 TSan 告警；
- **`P0-10`（`PARTIAL`）：** Linux 逻辑矩阵 + Windows NTFS 真卷已完成验证，**macOS APFS 真卷（NFC/NFD 冲突实机测试）** 待 macOS Runner 补齐；
- **`P0-12`（`PARTIAL`）：** Linux GCC/Clang/ASan+UBSan/clang-tidy/CTest 全过，TSan 如实保留 `P0-07` 上游 `libc` 告警，Windows 端目前通过独立 `run_windows_checks.ps1` 运行（待 `0.1` 正式工程纳入跨平台 GitHub Actions CTest 矩阵）。
