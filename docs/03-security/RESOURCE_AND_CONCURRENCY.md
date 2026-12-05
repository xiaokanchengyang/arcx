# 资源限制与并发模型（v1.0.5）

本文档补齐 v1.0.0 中缺失的完整资源预算体系（含稀疏文件、元数据炸弹、算法内存、并发内存乘数）以及取消与多线程语义的诚实边界。

## 1. 统一资源限制体系（`DECIDED`）

所有限额均在 `arcx_context` 或单次请求配置中显式设置，采用安全默认上限（即使调用方未显式传入限制，引擎也必须激活合理防御性默认值，防止“忘记设上限即暴露 DoS”）。所有计数器必须使用无符号 64 位整数或带溢出检查的算术运算（`__builtin_add_overflow` 等封装）。

| 限制字段 | 作用阶段 | 保护目标与说明 | 状态 |
|---|---|---|---|
| `max_entries` | 读取/解压/压缩枚举 | 防止百万级极小文件耗尽 inode、内存索引或目录遍历时间 | `DECIDED` |
| `max_file_size_bytes` | 解压单文件写出 / 压缩单文件 | 按**实际解码写出字节**统计（不信任归档头声明 `size`；若声明值已超限可提前快速拒绝） | `DECIDED` |
| `max_total_size_bytes` | 解压/压缩全过程 | 累计全包实际写出/读取总字节，防御多文件累加型 Zip/Tar Bomb | `DECIDED` |
| `max_path_length` | 路径解析 | 限制归档路径与目标总路径字节/UTF-16 长度 | `DECIDED` |
| `max_directory_depth` | 路径解析 / 目录遍历 | 限制最大目录层数（如默认 64–128），配合非递归遍历防止栈溢出与极深目录清理失败 | `DECIDED` |
| `max_metadata_bytes` | 条目头/扩展头读取 | 限制单条目 PAX 扩展属性、长文件名、注释等元数据缓冲内存消耗 | `DECIDED` |
| `max_sparse_logical_bytes` | 稀疏条目处理 | **极关键：** 防止 1KB 归档声明 10TB 全零稀疏空洞导致写盘时间/逻辑限额被绕过或耗尽目标磁盘配额；稀疏空洞逻辑跨度必须计入 `max_sparse_logical_bytes` 及（按策略）`max_total_size_bytes` | `DECIDED` |
| `max_compression_ratio` | 解压过程（辅助指标） | 仅作辅助阈值（且需设置最小豁免起算体积如 1MB，避免几十字节全零样本误杀），**绝不能替代 `max_total_size_bytes`** | `DECIDED` |
| `max_codec_memory_bytes` | 解压/压缩算法内部状态（`Codec Memory Limit`） | 仅指编解码算法自身的字典、滑动窗口或压缩上下文堆内存上限（**绝不等同于输出缓冲区大小**）。**`P0-03` 与 `libarchive 3.8.11` 源码审计已确认：** `archive_read_set_filter_option()` 为空桩且 XZ/LZMA 硬编码 `UINT64_MAX`、Zstd 固定 128 MiB 默认且不可下调。因此通过 `libarchive` 路径对 `xz`/`lzma`/`lzip`/`7z`/`zipx` 的硬编码解码内存限制当前为 **`UNSUPPORTED`**。当调用方显式要求硬性 `max_codec_memory_bytes` 保证时，严禁静默降级忽略限制，必须直接拒绝执行（`UNSUPPORTED_FORMAT` / `RESOURCE_LIMIT` 约束不可满足）；仅 `gzip`/`bzip2`/`lz4` 协议天然有界（≤8 MiB）。 | `DECIDED` / `libarchive` 路径对 XZ/Zstd 等 `UNSUPPORTED` |
| `max_output_buffer_bytes` | 输出 I/O 缓冲与内存暂存（`Output Memory Limit`） | 限制引擎自身的读取块缓冲、条目写出缓冲及内存输出缓冲区上限。**严禁把输出缓冲区限制冒充为解码器内部内存限制。** | `DECIDED` |
| `max_elapsed_ms` | 全操作周期（墙钟超时） | 涵盖总等待与处理时间 | `DECIDED` |
| `max_cpu_time_ms` | 可选（平台支持时） | 辅助限制 CPU 消耗（`PLANNED`，跨平台语义差异大） | `PLANNED` |
| `max_threads` & `total_memory_budget` | 多线程压缩/并发操作 | 线程数上限与内存总预算联动（参见第 3 节） | `DECIDED` |

### 1.1 三类内存与资源边界的严格区分（`DECIDED`）

为防止工程误用与虚假安全感，设计上强制区分以下三个独立概念：
1. **Codec Memory Limit（`max_codec_memory_bytes`）：** 底层算法（如 `liblzma` 字典、`libzstd` 窗口）内部分配的解压/压缩状态内存。该限制只能由支持对应参数的解码器内部强制执行；若后端不支持（如当前 `libarchive` 对 XZ/Zstd），能力必须明确标为 `UNSUPPORTED` 或 `LIMITED`，绝不以其他指标冒充，且在用户要求硬性保证时必须拒绝执行（不可静默降级）。
2. **Output Memory Limit（`max_output_buffer_bytes`）：** ARCX 引擎层自身持有的读写临时缓冲区上限（例如流式块缓冲、条目缓冲），与底层算法字典无关。
3. **Total Resource Budget（总资源预算）：** 贯穿全操作生命周期的综合边界，由 `max_entries`、`max_file_size_bytes`、`max_total_size_bytes`、`max_sparse_logical_bytes`、`max_metadata_bytes`、`max_path_length`、`max_directory_depth`、`max_elapsed_ms` 以及多线程内存乘数共同构成。

---

## 2. 取消与超时的真实边界（`DECIDED` / `P0-06 VERIFIED`）

**工程诚实声明：在单进程 C 库调用第三方同步编解码器时，无法承诺“毫秒级硬中断任意纯 CPU 运算”。**

1. **可及时中断的检查点：**
   - 条目之间（每处理完一个条目头或条目体）；
   - 自定义 I/O 回调内（每次 `libarchive` 调用 `read_callback` / `write_callback` / `skip_callback` 时检查原子取消标志与单调时钟是否超过 `max_elapsed_ms`）；
   - **解压数据块外层循环必检（`P0-06` 实证强制要求）：** 在每次 `archive_read_data_block()` 返回后立即检查原子取消标志与截止时间。
2. **不可强行打断的区间边界：**
   - 当第三方底层库（如 `liblzma`、`libzstd`）处于**单次 `archive_read_next_header()` 或单次 `archive_read_data_block()` 内部的纯 CPU 解压循环**且未向 I/O 回调索取新数据时，协作式取消信号与超时无法瞬间抢占该 CPU 循环（库内禁止使用 `pthread_cancel` 或 `siglongjmp` 等危险异步中断手段，以免破坏堆状态和锁）。
   - `P0-06` 实测证据（128 MiB 全零炸弹，`read_callback` 单独检查 vs 加外层 `data_block` 检查）：仅靠 `read_callback` 时，4,184 B Zstd 炸弹仅触发 2 次回调即解出 131.46 MB（延迟 `17.84–20.99 ms`），19,708 B XZ 炸弹解出 27.20 MB（延迟 `51.03–51.26 ms`）；叠加每次 `archive_read_data_block()` 外层检查后，XZ 炸弹中断延迟降至 **`0.04–0.10 ms`**（解出 `3.01–3.08 MB`）。
   - **错误覆写约束（`P0-06` 实证）：** 即使 `read_callback` 显式调用 `archive_set_error(a, ECANCELED/ETIMEDOUT, ...)`，`tar`/`zip` 层仍经常覆写为 `errno=-1`/`134` 并报告 `"Truncated ..."`；**引擎必须优先检查自身原子取消/超时状态，严禁靠 `archive_errno()` 逆推是否被取消！**
   - 若未来引入受控外部进程适配器（`DEFERRED`），对外部子进程可通过平台层 `kill` / `TerminateProcess` 实现强制超时终止。

---

## 3. 并发模型与内存预算（`DECIDED`）

### 3.1 Context 并发规则与 `0.1` / `0.2+` 演进边界
- **单 `arcx_context` 非线程安全（`DECIDED`）：** 同一时间只能在一个线程上对同一 `arcx_context` 执行操作（含在回调中严禁重入同一 `context`），唯一跨线程安全接口为 `arcx_context_request_cancel(ctx)`。
- **宿主进程不可变前置约束（`DECIDED`）：** 库内禁止调用 `setlocale()`；宿主进程在任意 `libarcx` 调用期间**严禁并发修改进程级 `TZ`（`setenv("TZ", ...)` / `unsetenv("TZ")`）或 `LC_CTYPE`（`setlocale()`）**。
- **`0.1 Core Skeleton` 并发契约明确边界（`DECIDED` 范围限定）：**
  1. `0.1` 仅交付单线程/串行上下文骨架、四层能力探测、`doctor`/`backends`/`formats` 与 ABI 冒烟；**`0.1` 不支持也不承诺多 `arcx_context` 并发执行 ZIP 头部读写**（`UNSUPPORTED` / 明确串行化边界）。
  2. **关于 `tzset()` 预热的诚实界定（`TO_VALIDATE`）：** 在初始化中调用一次 `tzset()` 属于必要准备，**但绝不等同于已消除所有未插桩 `libc.so.6` `__tzstring` / `mktime()` TSan 竞态**；未经过独立 TSan 实测归零前，严禁将其标为 `PASS` 或 `DECIDED`。
- **`P0-07` 实测证据（GCC / Clang / SHA-256 校验插桩 `libarchive 3.8.11` — 状态 `PARTIAL`）：**
  - 8 线程 × 125 次 × 2 组 = 2,000 次独立句柄并发往返功能零失败（`failures=0`），`pax`/`tar`/`gzip`/`zstd` 路径 0 数据竞争；
  - **`zip` 时间转换（`archive_time.c:80, 102`，原始告警完整保留不得屏蔽）：** `slurp_central_directory` / `zip_read_local_file_header` / `archive_write_zip_header` 调用 `mktime()` / `localtime_r()` 触发未插桩 `libc.so.6` `__tzstring` (`free`/`strdup`) TSan 数据竞争告警（独立测试退出码 66，CTest 退出码 8；详细三方案分析见 [`P0_07_RISK_CLOSURE_REPORT.md`](../../tests/phase0/reports/P0_07_RISK_CLOSURE_REPORT.md)）。
  - **默认 `"C"` locale PAX 防护（已闭环）：** 通过只读 `nl_langinfo(CODESET)` + 严格 UTF-8 校验 + `REQUIRE_UTF8`/`ALLOW_RAW` 阻断 `archive_write_set_format_pax.c:338,1172` 空指针 `SIGSEGV`。
- **`0.2+` 解锁多 Context ZIP 并发的升级门禁（`PLANNED` / `TO_VALIDATE`，未验证前不得提前宣称可用）：**
  1. **Mutex 归属与保护范围（`PLANNED`）：** 由 `Backend Manager` 内的 `libarchive` 适配器单例通过 `platform/` 互斥原语（POSIX `pthread_mutex_t` / Win32 `SRWLOCK`）持有 **`arcx_zip_tz_mutex`**，**仅**包裹 ZIP 格式的 `archive_read_next_header()` 与 `archive_write_header()` 调用（绝不锁住 `data_block` 流解码/压缩或 `tar`/`pax` 等非 ZIP 格式）；
  2. **准入验证条件（`TO_VALIDATE`）：** 必须完成 `tzset()` 预热探针（Experiment 1）与 `arcx_zip_tz_mutex` 并发 8 线程 × 1,000 次 ZIP TSan 回归（Experiment 2），并在**零 suppression** 下实现 `0` 告警 `exit=0`，方可升级状态并开放 `0.2+` 多线程 ZIP 支持。
- **子进程内存限制与 Sanitizer 交互（`P0-12` 实证）：** `setrlimit(RLIMIT_AS)` 会与 ASan/TSan 虚拟影子内存冲突引发 `mmap ENOMEM`，Sanitizer 构建下子进程隔离须改用 `RLIMIT_CPU` + 看门狗（或 `RLIMIT_DATA`）。

### 3.2 多线程过滤器与内存乘数控制
- 启用多核压缩（例如 `zstd -T N`、`xz -T N`）时，每个工作线程都需要独立的压缩窗口和历史缓冲区，内存开销呈 $O(N \times \text{block\_or\_window\_size})$ 增长。
- 策略与执行层在分配线程数时：
  $$\text{effective\_threads} = \min(\text{requested\_threads}, \text{cpu\_cores}, \lfloor \text{total\_memory\_budget} / \text{per\_thread\_codec\_mem} \rfloor)$$
  若预算甚至不足以支撑 2 个线程，自动降级为单线程并在计划说明与结果 warning 中写明原因；若连单线程最低算法内存都超限，直接拒绝执行并报 `RESOURCE_LIMIT`。

### 3.3 平台并发原语封装（`P1-02A` 已实现基础骨架）
- 考虑到 C11 标准允许实现不提供 `<threads.h>`（如某些 MSVC/嵌入式环境配置 `__STDC_NO_THREADS__`），引擎内部的原子取消标志、可重试一次性初始化锁与单调时钟统一封装在 `platform/` 适配层（POSIX `pthread_mutex_t` + `clock_gettime(CLOCK_MONOTONIC)` + C11 `<stdatomic.h>` / `__atomic`；Windows `SRWLOCK` + `InterlockedExchange` / `InterlockedCompareExchange` + `QueryPerformanceCounter` + `GetLastError()`），`core/` 及上层业务代码不直接假设 `<threads.h>` 存在，亦不直接依赖平台私有原子原语。`P1-02A` 同时通过 `arcx_resource_limits_init()` 在 `arcx_context` 落盘默认防御限额，并在 `arcx_context_check_checkpoint()` 执行溢出安全的单调时钟截止比对。
