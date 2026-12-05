# P0-04：`libarchive 3.8.11` 外部程序回退验证

## 测试内容
- 构建工具：`CMake 4.5.1 + Ninja 1.13.2`（`gcc 16.2.1` 与 `clang 23.1.5` 双编译器均验证通过）
- 源码与脚本：[`CMakeLists.txt`](CMakeLists.txt)、[`src/main.c`](src/main.c)、[`run.sh`](run.sh)
- 专项源码审计报告：[`../reports/p0_external_source_audit.md`](../reports/p0_external_source_audit.md)
- GCC / Clang 独立子进程主日志：
  - [`../reports/p0_04_external_fallback.log`](../reports/p0_04_external_fallback.log)
  - [`../reports/p0_04_external_fallback_clang.log`](../reports/p0_04_external_fallback_clang.log)
  - 单例隔离 `strace` 日志位于 `case_logs/{gcc,clang}/*.strace`

## 核心验证结果
1. **源码全路径审计（`/tmp/libarchive-3.8.11/libarchive/` + Arch `3.8.11-2` PKGBUILD）：**
   - 确认 Arch `3.8.11-2` 无额外补丁；全库外部进程入口唯一收敛于 `__archive_create_child()`（`filter_fork_posix.c` / `filter_fork_windows.c`），全库零 `system()` / `popen()`。
   - 确认 `archive_read_support_filter_all()` 会吞掉警告并注册外部分支；`archive_read_support_filter_*` / `archive_write_add_filter_*` 在触发外部回退时**先注册过滤器再返回 `ARCHIVE_WARN`**。
2. **双编译器独立子进程 `strace` 验证（每例独立子进程）：**
   - **Suite 1（`guarded`：5 原生 + 2 内置 × 3 种 `PATH` = 21 进程）：** GCC 与 Clang 下全部 `rc=0`, `sigpipe=0`, `fork/clone=0`, `ext_exec=0`, `canary=0` -> **`PASS`**。
   - **Suite 2（`doublelock`：`lzop`/`lrzip`/`grzip` 检测到非 `ARCHIVE_OK` 立即释放不 `open` = 3 进程）：** GCC 与 Clang 下全部 `rc=0`, `sigpipe=0`, `fork/clone=0`, `ext_exec=0`, `canary=0` -> **`PASS`**。
   - **Suite 3（`control`：12 个无守卫对照子进程）：** `empty` `PATH` 写入均触发 **`SIGPIPE` (`rc=141`, `signal_13`, `sigpipe=2`) 崩溃**；`canary` `PATH` 读写均记录 `vfork` + `execve` 且命中 Canary。

## 当前状态：**`PASS`**（源码全量审计与 GCC/Clang 双编译器独立子进程 `strace` 证据已相互印证闭环）
