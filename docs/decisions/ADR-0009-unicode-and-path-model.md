# ADR-0009：统一路径与 Unicode 碰撞模型

- 状态：Accepted (`DECIDED`；`P0-10`/`P0-07` 与 Windows NTFS 实卷 `P0-09` 已完成验证，macOS APFS 实卷正式延期 `DEFERRED`，`en_US.UTF-8` 待跨平台 CI 补测，`P0-10` 总体保持 `PARTIAL`)
- 日期：2026-12-04

## 背景

v1.0.0 虽然提及防大小写碰撞、Unicode 规范化与 POSIX 非 UTF-8 文件名，但未定义统一数据结构，且存在“直接对路径做全局规范化破坏原始文件名”的隐患。

## 问题

1. 如何在 C API 中无损表达可能非 UTF-8 的 POSIX 路径？
2. 如何在不篡改原始文件名的前提下，防止 Windows 与 macOS APFS 上的大小写与 NFC/NFD 隐蔽覆盖攻击？

## 备选方案

- **方案 A：** 内部强制把所有路径转为 UTF-8 并统一做 NFC 规范化后存入或写出。  
  *否定理由：* 会破坏 Linux 遗留项目原始字节路径，也会改变依赖特定 NFC/NFD 精确字节名的程序/校验期望。
- **方案 B（选定）：** 原始字节保真（`arcx_path_view`）+ 分离“内存碰撞检测键（Collision Key）”。

## 最终决定（`DECIDED`）

1. 所有公共与内部路径接口传递 `arcx_path_view`（含 `raw_bytes`、`raw_len`、`encoding` 与仅作展示用的 `display_utf8`）。
2. 绝不对写盘或打包的路径做破坏性全局 Unicode 规范化。
3. 在内存中针对目标挂载点策略构建碰撞键（如 NTFS 用大小写折叠键，APFS 用大小写折叠 + NFD/NFC 规范化键），发现冲突一律阻止覆写。
4. 禁止库内调用 `setlocale()`；边界处（如 Windows UTF-16）执行严格无损转换，无法表示的字符直接拒绝写入，绝不替换成 `?`。

## 代价

碰撞检测表需要额外的 Unicode 映射数据与内存索引开销；Windows 端无法解压包含非法 UTF-8 字节的 Linux 归档条目（这是安全必然取舍）。

## Phase 0 验证更新与尚未解决的问题（`P0-07` / `P0-10`）

- **`utf8proc`（MIT）选型落地（`P0-10`）：** 实测 `utf8proc 2.12.0`（`358 KB`，Unicode `18.0.0`）全面胜任 `POSIX_BYTES`、`NTFS_WIN32`（`utf8proc_tolower` 1:1 映射 + 保留名/尾随点空格校验）、`MACOS_APFS`（`UTF8PROC_DECOMPOSE | UTF8PROC_CASEFOLD`）与 `CROSS_STRICT`，且保持 `raw_bytes` 100% `INTACT`。
- **PAX `"C"` locale 防护闭环（`P0-07` + `TASK-02`）：** 确认 `libarchive 3.8.11` `archive_write_set_format_pax.c:338,1172` 在非 UTF-8 locale 调用 `update_pathname_utf8` 会触发 `SIGSEGV`；已验证只读 `nl_langinfo(CODESET)` + 显式 `REQUIRE_UTF8`/`ALLOW_RAW` 分层策略可实现 0 崩溃、0 `setlocale()`。
- **Windows NTFS 实卷验证已补齐（`P0-09` 第 6 节）：** Windows 11 NTFS 实测 `Readme.md` vs `README.MD` 碰撞（`win_err=80`），而 `café` NFC 与 NFD 可并存（`DISTINCT`, `win_err=0`），与上述 `NTFS_WIN32` 模型完全吻合。
- **延期项（`DEFERRED`）与待后续阶段完成：** macOS APFS 真实卷验证正式延期至后续独立 macOS 阶段（未在本轮实施）；`en_US.UTF-8` locale 对比待带对应 locale 的容器/CI 环境验证。

## Revision 1：`P1-02B-00` 架构边界细化（2026-12-11）

基于 [`P1_02B_PATH_ENGINE_DESIGN_REVIEW.md`](../../P1_02B_PATH_ENGINE_DESIGN_REVIEW.md)，对原决策作如下精确修订（未改变原始字节保真核心原则）：
1. **严格剥离 `collision_key` 出 `arcx_path_view`：** `arcx_path_view` 仅作为非拥有只读借用视图（`raw_bytes`, `raw_len`, `encoding`, `display_utf8`），不持有堆内存或碰撞键；按组件与策略计算的 `collision_key` 仅存在于内部拥有结构 `arcx_prepared_path` 与目录树 Trie 碰撞索引（`arcx_collision_index`）中。
2. **统一 4 个规范策略命名与双正交轴：** 统一使用 `POSIX_BYTES`、`NTFS_WIN32`、`MACOS_APFS`、`CROSS_STRICT`（废弃 `STRICT_POSIX_BYTES`/`CASE_INSENSITIVE`/`CROSS_PLATFORM_STRICT` 混用），明确区分“路径语法/编码合法性策略”与“组件碰撞键规则”（拒绝将普通 `CASE_INSENSITIVE` 混同于 `NTFS_WIN32`）。
3. **归档条目路径反斜杠规则对齐：** 区分“POSIX 本地宿主机原始文件名”与“ARCX 可移植归档条目相对路径语法”；归档条目路径以 `/` 为唯一分隔符，在 4 种策略下均默认拒绝未转义 `\`（与 `P0-10` `10_backslash_sep` 一致）。
4. **Windows `utf8proc` 零符号导出规则：** `PORTABLE`/Windows 静态编译 `utf8proc 2.12.0` 必须启用 `UTF8PROC_STATIC` 与隐藏可见性，确保不向 `arcx.dll` / `libarcx.so` 泄漏任何 `utf8proc_*` 导出符号。
