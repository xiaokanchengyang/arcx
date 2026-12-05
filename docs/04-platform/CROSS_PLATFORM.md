# 跨平台设计（v1.0.5）

## 1. 目标平台矩阵（`PLANNED`）

| 平台 | 定位 | 重点技术难点与验证项 |
|---|---|---|
| Linux x86_64 | 首发开发与主 CI | Arch Linux 主开发（不依赖 Arch 专有补丁）；`openat`/`O_NOFOLLOW`、非 UTF-8 原始字节、NFS/FUSE 限制（`P0-08`） |
| Linux ARM64 | 首个稳定版 | 对齐、汇编/SIMD 子库兼容与打包校验 |
| Windows x64 | 首个稳定版 | UTF-16 严格校验、`\\?\` 长路径、保留名与尾随空格/句点、`FILE_FLAG_OPEN_REPARSE_POINT`、文件占用锁 `ERROR_ACCESS_DENIED (5)`/`ERROR_SHARING_VIOLATION (32)`、DLL 导出（`P0-09` / `P0-11` 已 `PASS`） |
| macOS ARM64 | 首个稳定版 | APFS 大小写不敏感 + NFC/NFD 规范化碰撞（`P0-10`）、无 Homebrew 假设的依赖封装 |
| macOS x86_64 | 尽力支持 | 按维护成本与 CI 配额决定窗口 |

## 2. 平台适配层（`src/libarcx/platform/`，`DECIDED`）

所有 OS 差异集中封装在统一内部接口之后，业务层不直接包含 `<windows.h>` 或直接调用裸 POSIX 路径函数：
- **目录句柄与相对安全操作：** `arcx_plat_dir_open`、`arcx_plat_dir_step_nofollow`、`arcx_plat_file_open_excl`、`arcx_plat_rename_at`；
- **文件唯一身份校验（压缩防自递归 & TOCTOU）：** POSIX `(st_dev, st_ino)` vs Win32 `FILE_ID_INFO (VolumeSerialNumber, FileId)`；
- **路径编码校验与转换：** UTF-8 ↔ UTF-16 严格无损校验（拒绝代理对错误与替换字符）；
- **Staging 权限与属性：** POSIX `0700` vs Windows 受限 DACL；
- **安全内存清零与密码擦除：** `explicit_bzero` / `SecureZeroMemory` / `memset_s` / fallback；
- **高分辨单调时钟、并发原语（互斥锁/原子标志）：** 屏蔽 C11 `<threads.h>` 在 MSVC/旧环境下的可选性差异（`__STDC_NO_THREADS__`），统一由平台层提供 `arcx_mutex` 与原子状态操作；
- **强随机数与受控进程适配（`DEFERRED`）：** `getrandom` / `BCryptGenRandom` / `arc4random_buf`；以及未来 `CreateProcessW` / `posix_spawn` 进程启动与进程树终止。

## 3. 各平台特有工程边界（`DECIDED` / `TO_VALIDATE`）

### Linux / POSIX
- 不依赖 Linux 专有 `openat2()` 作为唯一实现，基础路径采用纯 POSIX `openat` + `O_DIRECTORY` + `O_NOFOLLOW` 步进（`openat2` 可作优化补充）。
- 对 NFS/SMB/FUSE 等非本地文件系统，若原子性或 `O_EXCL` 语义退化，在能力探测与警告中显式提示。

### Windows
- 全部采用宽字符 Win32 API（`CreateFileW`、`MoveFileExW`、`CreateProcessW` 等），禁用 ANSI `*A` 系列接口。
- 针对 Windows 无法在普通用户权限下随意创建 symlink 的情况，安全原型测试已实测覆盖无需提权的 **Directory Junction (Reparse Point)** 对抗验证（`P0-09 PASS`：注意 `Low Mandatory Level` `S-1-16-4096` 沙盒被系统 MIC 拒绝 `FSCTL_SET_REPARSE_POINT`，标准 `Medium Mandatory Level` 用户会话无管理员权限即可成功创建并被 `FILE_FLAG_OPEN_REPARSE_POINT` 可靠拦截）。
- 针对文件被杀毒软件/资源管理器锁住的情形，`P0-09` Windows 11 实测确认：并发写 `CreateFileW` 报 `ERROR_SHARING_VIOLATION (32)`，而 **`MoveFileExW(..., MOVEFILE_REPLACE_EXISTING)` 替换只读打开的目标文件会返回 `ERROR_ACCESS_DENIED (5)`**；两者均必须纳入冲突诊断并映射到 `IO_ERROR`，安全触发 Mode B 停止/上报而不破坏原有文件。

### macOS（`DEFERRED`）
- APFS 下必须启用 `MACOS_APFS` 碰撞键检测（大小写折叠 + NFC/NFD 规范化键），但写盘依然保留归档内原始合法字节（前提是系统允许）。
- **当前状态（`v1.0.5`）：** macOS `APFS` 实卷验证与 `.dylib` 验证已正式延期（`DEFERRED`，见 `PHASE0_OPEN_ISSUES.md` `OPEN-03`），当前仅具备 Linux `utf8proc` 规则模拟覆盖，不得冒充真机实测结果。

## 4. 一致性目标（`DECIDED`）

同语义的错误类别、安全默认值与能力状态保持跨平台一致；若平台客观限制导致无法提供等价保证（例如某系统不支持符号链接或特殊属性），必须在能力模型与结果警告中如实标记，**不得静默降级后假装等价**。
