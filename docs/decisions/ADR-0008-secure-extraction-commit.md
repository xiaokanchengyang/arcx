# ADR-0008：安全解压提交与恢复模型

- 状态：Accepted (`DECIDED`；POSIX `P0-08` 与 Windows `P0-09` 已完成实机原型验证)
- 日期：2026-12-04

## 背景

v1.0.0 要求解压先写 Staging 再“原子提交”，但没有区分目标目录“全新创建”与“已存在非空目录”，在已有目录下存在无法一次 `rename()` 完成原子合并的工程现实冲突。

## 问题

1. 当目标目录已存在大量用户文件时，如何安全合并解压内容而不破坏现有数据？
2. 合并中途出错或进程被 `SIGKILL`/断电杀死后如何收尾？

## 备选方案

- **方案 A：** 把目标目录现有内容全部复制或硬链接到 Staging，合并后再替换目录。  
  *否定理由：* 对大目录代价不可接受，跨文件/目录权限复杂，且硬链接受限于不可跨挂载点与权限限制。
- **方案 B（选定）：** 明确区分 **Mode A（新建目录整树 Staging 原子切换）** 与 **Mode B（已有目录预检 + 文件级安全合并）**，并定义可追踪的孤儿标记与 `PARTIAL_SUCCESS` 状态。

## 最终决定（`DECIDED`）

1. **Mode A：** 当目标目录不存在时，写入同挂载点 `.arcx-stage-<pid>-<rand>`，校验全部完成后单次 `renameat` 切换到位，失败全删 Staging。
2. **Mode B：** 当目标目录已存在时，先在内部隐藏 Staging 写入并校验全部条目，随后做整包与目标之间的预检碰撞扫描（默认 `overwrite=never` 时任意冲突即整批中止、原目录零改动），通过后再逐条目 `renameat` 安全合入；不在文档中谎称 Mode B 是“整包原子提交”。
3. **异常清理：** 写入 `.arcx-stage.meta` 标明 PID 与状态；禁止新进程自动盲删其它进程可能正在使用的 staging 目录，仅在确认 PID 已死后通过诊断/显式命令清理孤儿目录。

## 代价

Mode B 提交阶段若遭遇 `ENOSPC` 或 Windows `ERROR_ACCESS_DENIED` (`5`) / `ERROR_SHARING_VIOLATION` (`32`) 等中途错误，会产生部分落地状态（`PARTIAL_SUCCESS`），需要由调用方决定是否重试或手动处理（未来可评估可选备份撤回日志）。

## Phase 0 验证更新与遗留细节

- **Windows 占用锁与长路径实证（`P0-09 PASS`）：** 已在 Windows 11 NTFS（Clang 23.1.4 + MSVC 19.52）实测验证：当另一句柄以 `GENERIC_READ, FILE_SHARE_READ` 打开目标时，`CreateFileW(..., GENERIC_WRITE, 0, ...)` 返回 `ERROR_SHARING_VIOLATION (32)`，而 `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING)` 返回 `ERROR_ACCESS_DENIED (5)`；`\\?\` 357 字符非递归删除与 Junction `RemoveDirectoryW` 隔离清理均已实测通过。
- POSIX `openat`/`renameat` 在各类特殊文件系统（NFS/FUSE）下的冲突降级检测将在后续阶段进一步补充测试。
