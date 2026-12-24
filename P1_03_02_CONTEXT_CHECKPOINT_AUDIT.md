# ARCX `P1-03-02` 前置审查报告：Context 时间、Checkpoint 与取消机制源码审计

- **审查对象：** `arcx_context_check_checkpoint()`、`arcx_context_monotonic_now_ns()`、`arcx_context_is_cancelled()`、`arcx_context_request_cancel()`、`arcx_context_reset_cancel()` 及 `arcx_context_create()` / `arcx_context_destroy()`
- **审查范围与源码定位：**
  - [`include/arcx/context.h`](include/arcx/context.h)（L1–L156）
  - [`include/arcx/types.h`](include/arcx/types.h)（L20–L78）
  - [`src/libarcx/core/context.c`](src/libarcx/core/context.c)（L1–L535）
  - [`src/libarcx/platform/platform.h`](src/libarcx/platform/platform.h)（L1–L53）
  - [`src/libarcx/platform/platform_posix.c`](src/libarcx/platform/platform_posix.c)（历史审查快照 L1–L155；当前 `c0dcd97` 实码 L1–L947）
  - [`src/libarcx/platform/platform_win32.c`](src/libarcx/platform/platform_win32.c)（历史审查快照 L1–L123；当前 `c0dcd97` 实码 L1–L550）
- **现有测试源码定位：** [`tests/unit/test_context_cancel.c`](tests/unit/test_context_cancel.c)、[`tests/unit/test_tsan_cancel.c`](tests/unit/test_tsan_cancel.c)（`9538f85` 加固覆盖 `T-CTX-12` 及跨轮 `reset_cancel`）、[`tests/unit/test_clock_fault.c`](tests/unit/test_clock_fault.c)、[`tests/unit/test_context_checkpoint.c`](tests/unit/test_context_checkpoint.c)（CTest `P1_03_02_ContextCheckpoint`，`c20978a` / `650a44e` 覆盖 `T-CTX-01`–`T-CTX-11`；`guarded_checkpoint_c1()` 仅作测试文件本地辅助函数，位于 L156–L214）及跨平台时钟错误清理与故障注入覆盖 [`tests/unit/test_platform_sync.c`](tests/unit/test_platform_sync.c#L587-L660)
- **同步说明（最新 HEAD `e118b3906c63b726492d847d9df29a3bab567db5` / `e118b39`，最新 CI GitHub Actions Run #55 `51564313054` `8/8 SUCCESS`；`8.2` 测试实际动态 CI 基线 `650a44ef5ba3d0c31148071439477aaf1d4feb94` / `650a44e`，GitHub Actions Run #54 `51291339097` `8/8 SUCCESS` [任务上报 CI 摘要；原始 CI 日志未存于本地仓库]；保留历史 `c0dcd97` / `6b1aa5e` Run #53 `50793036119` 快照）：** 本文保留原始前置审查结论与历史发现记录，并同步 `Platform Sync 8.1`（`7541546`）、`8.1 R1`（`5f2d632` + `6142198`）及 `8.1` 审查加固（`63d357f`）对 `F-03`、`F-04` 与 `M-01`/`L-01`–`L-06` 的实际修复状态。**严格区分三件事：** (a) **`T-CTX-01`–`T-CTX-12` 测试套件已实现并通过 Run #54（`51291339097`，`14/14 PASS` [Linux Release、`ASan+UBSan`、`TSan` Debug；Windows MSVC/Clang x64 Debug & Release；ELF/PE `30/30`；Manifest CI `PASS`]；另注推送前在 `650a44e` 本地 `TSan -R` 运行 `3/3 PASS`；`Windows ARM64 = NOT_RUN`、`Windows TSan = NOT_SUPPORTED / NOT_RUN`、`macOS = DEFERRED / NOT_RUN`），且 `8.2` 独立代码审查已完成（[`8.2_INDEPENDENT_REVIEW.md`](8.2_INDEPENDENT_REVIEW.md)，`0 Critical / 0 High`）**；(b) **`CTX-C1` 守卫 `guarded_checkpoint_c1()` 目前仅存在于测试辅助代码中（`tests/unit/test_context_checkpoint.c:156-214`），生产上层调用方集成 `NOT STARTED`（Backend Manager 未启动）**；(c) **`8.2` 与 `8.1` 均处于 `PENDING EXTERNAL ACCEPTANCE`（非 `ACCEPTED`）**。硬红线不变：`ARCX_API_FROZEN = 0`、`API APPROVAL = PENDING_APPROVAL`、`EXPORT SYMBOLS = 30/30`、`COORDINATOR 8.3/8.4 = NOT STARTED`（仅就绪蓝图 [`8.3_COORDINATOR_READINESS.md`](8.3_COORDINATOR_READINESS.md) + 内部头文件草案，零 `.c` 实现）、`BACKEND MANAGER C = NOT STARTED`。
- **公共文档现状：** `arcx_context_check_checkpoint()` 与 `arcx_context_monotonic_now_ns()` 在项目状态文档中保留 **`UNFROZEN / TO_REVIEW`** 标记（本轮未改变任何公共 API/ABI 与导出符号）。

---

## 1. 接口清单与源码实现定位

| 公共符号 | 头文件位置 | 核心实现位置 | 平台原语调用 |
|---|---|---|---|
| `arcx_context_request_cancel` | `include/arcx/context.h:112` | `src/libarcx/core/context.c:406-411` | `arcx_plat_atomic_flag_set_release()` |
| `arcx_context_is_cancelled` | `include/arcx/context.h:115` | `src/libarcx/core/context.c:413-418` | `arcx_plat_atomic_flag_load_acquire()` |
| `arcx_context_reset_cancel` | `include/arcx/context.h:121-124` | `src/libarcx/core/context.c:420-443` | `arcx_plat_atomic_flag_clear_seq()` |
| `arcx_context_check_checkpoint` | `include/arcx/context.h:138-142` | `src/libarcx/core/context.c:445-531` | `load_acquire()` + `monotonic_now_ns()` + `capture_os_error()` |
| `arcx_context_monotonic_now_ns` | `include/arcx/context.h:150` | `src/libarcx/core/context.c:533-535` | `arcx_plat_monotonic_now_ns()` |

---

## 2. Checkpoint 语义逐项审查（§3.1 十条与五类超时边界）

核查 [`src/libarcx/core/context.c`](src/libarcx/core/context.c#L445-L531) 实码逻辑：

| 审查项 | 源码依据与实态 | 结论 |
|---|---|---|
| 1. Cancel 原子读取 | `arcx_plat_atomic_flag_load_acquire(&ctx->cancel_flag)`（历史审查快照：POSIX `platform_posix.c:52` / Win32 `platform_win32.c:36`；当前 `c0dcd97`：POSIX `atomic_load_explicit(..., memory_order_acquire)`，`platform_posix.c:116-125`；Win32 MSVC `ReadAcquire` / Clang·GCC `__atomic_load_n(..., __ATOMIC_ACQUIRE)`，`platform_win32.c:98-109`）。 | **符合**（附条件注 `F-01`） |
| 2. Cancel 与 Deadline 优先级 | 第 `467` 行先查 `cancel_flag`，命中即返 `ARCX_STATUS_CANCELLED`（`ARCX_ERR_CANCELLED`，code `-11`），随后第 `481` 行才判 deadline。**Cancel 严格优先于 Deadline。** | **符合** |
| 3. `start_ns == 0` 处理 | 第 `481` 行 `if (start_ns > 0u && ctx->limits.max_elapsed_ms > 0u)`：当 `start_ns == 0u` 时直接跳过 deadline 检查（仅做取消检查，如 `test_tsan_cancel.c:77`）；注：外部模块因 `arcx_context` 不透明，应通过 `arcx_context_get_limits()` 读取 `limits.max_elapsed_ms` | **需加前置守卫**（见 `F-02` / `CTX-C1`） |
| 4. `max_elapsed_ms == 0` 处理 | 同第 `481` 行：`max_elapsed_ms == 0u` 表示禁用超时限制，跳过时钟读取并返 `ARCX_STATUS_OK`（默认限制由 `arcx_fill_default_limits` 设为 `0u`）。 | **符合** |
| 5. Deadline 到达边界 | 第 `514-515` 行：`(now_ns - start_ns) / UINT64_C(1000000) >= ctx->limits.max_elapsed_ms` -> 返回 `ARCX_STATUS_ERROR` + `ARCX_ERR_RESOURCE_LIMIT`（code `-7`）。 | **符合** |
| 6. 单调时钟读取失败 | 第 `483-499` 行：`now_ns == 0u` 立即 fail-closed，捕获 OS 错误并返 `ARCX_STATUS_ERROR` + `ARCX_ERR_INTERNAL`（code `-13`），绝不将失败当 `0` 耗时。 | **符合**（`F-04` 平台旧错误清理已于 `8.1 R1` 修复，见 §3 第 6 项与 §8） |
| 7. `now_ns < start_ns` 异常 | 第 `500-513` 行：立即 fail-closed，返 `ARCX_STATUS_ERROR` + `ARCX_ERR_INTERNAL`（code `-14`），绝不出现无符号下溢绕回。 | **符合** |
| 8. 时间换算整数溢出 | 先求非负差 `elapsed_ns = now_ns - start_ns`，再做**整数除法** `elapsed_ns / 1000000` 与 `max_elapsed_ms` 比较；**不对 `max_elapsed_ms * 1000000` 做乘法**，即便 `max_elapsed_ms == UINT64_MAX` 亦无溢出。 | **符合**（见 `F-05` 警示） |
| 9. 纳秒转毫秒精度截断 | `elapsed_ns / 1000000` 向零截断：`4,999,999,999 ns` 商为 `4999 ms < 5000 ms`（放行），`5,000,000,000 ns` 商为 `5000 >= 5000`（触发超时），绝不提前 1ms 误超时。 | **符合** |
| 10. 时钟源单调性 | 全路径仅用 POSIX `CLOCK_MONOTONIC` 与 Windows QPC，完全隔离 wall clock。 | **符合** |

### 五类关键边界实码输出表

| 边界场景 | 前置条件 | 返回 `arcx_result_status` | `arcx_error_category` | `error_get_code` |
|---|---|---|---|---|
| 未到截止时间 | 未取消、`0 <= (now_ns - start_ns)/1e6 < max_elapsed_ms` | `ARCX_STATUS_OK` | `N/A` (`*out_err == NULL`) | `N/A` |
| 恰好达到截止时间 | 未取消、`elapsed_ns == max_elapsed_ms * 1000000` | `ARCX_STATUS_ERROR` | `ARCX_ERR_RESOURCE_LIMIT` | `-7` |
| 超过截止时间 | 未取消、`elapsed_ns > max_elapsed_ms * 1000000` | `ARCX_STATUS_ERROR` | `ARCX_ERR_RESOURCE_LIMIT` | `-7` |
| 时钟读取失败 | 未取消、`now_ns == 0` | `ARCX_STATUS_ERROR` | `ARCX_ERR_INTERNAL` | `-13`（带 OS 错误域/码） |
| 时钟异常倒退/未来 `start_ns` | 未取消、`now_ns < start_ns` | `ARCX_STATUS_ERROR` | `ARCX_ERR_INTERNAL` | `-14` |
| Cancel 与 Deadline 同时触发 | `cancel_flag == 1` 且已过期/时钟坏 | `ARCX_STATUS_CANCELLED` | `ARCX_ERR_CANCELLED` | `-11` |

---

## 3. POSIX 单调时钟审查（历史快照 `platform_posix.c:120-144`；当前 `c0dcd97`：`platform_posix.c:812-856`）

1. **`clock_gettime(CLOCK_MONOTONIC, &ts)`**：非 `0` 返回立刻 return `0u`，调用方 fail-closed。
2. **字段合法性守卫**：第 `134` 行严格检查 `ts.tv_sec < 0 || ts.tv_nsec < 0 || ts.tv_nsec >= 1000000000L`，任一越界即返 `0u`。
3. **纳秒溢出防护**：第 `139` 行 `if (sec > (UINT64_MAX - nsec) / UINT64_C(1000000000)) return 0u;`，`sec * 1e9 + nsec`（覆盖上限 ~584.9 年运行时间）绝不溢出。
4. **`0` 哨兵避让**：第 `143` 行 `(total == 0u) ? 1u : total` 确保有效单调时钟永远 `> 0`，与失败哨兵 `0u` 彻底分离。
5. **多线程共享状态**：`g_arcx_clock_hook_mutex` 仅在读取全局测试钩子指针时加/解锁（微秒级无状态竞争），`clock_gettime` 使用栈局部变量 `ts`，多线程并发读取零共享写入竞争。
6. **细节提示（`F-04`）：**
   - **历史审计发现（修复前）：** 若测试钩子强制返回 `0u`（或 `tv_sec < 0` 触发非 syscall 错误），`arcx_plat_monotonic_now_ns()` 未预先清零 `errno`，`arcx_context_check_checkpoint()` 调用 `arcx_plat_capture_os_error()` 时可能携带有先验 TLS `errno`（仅当触发真实 `clock_gettime == -1` 时绝对准确）。
   - **状态更新 — `FIXED`（平台层旧 TLS 错误隔离，`8.1 R1` 基线 `5f2d632` + `6142198`）：**
     - **POSIX（[`src/libarcx/platform/platform_posix.c`](src/libarcx/platform/platform_posix.c#L812-L856)）：** 读取钩子指针后立即置 `errno = 0`（L819）；钩子返回非 `0u` 时再次置 `errno = 0`（L822–L824）；钩子返回 `0u` 时保留钩子显式设置的错误（未设置则为 `0`，L820–L826）；`ARCX_PLAT_FAULT_CLOCK_GETTIME` 故障注入置注入错误并返 `0u`（L831–L834），真实 `clock_gettime()` 前重置 `errno = 0`（L836）；真实 `clock_gettime()` 失败经 `arcx_norm_posix_err(saved)` 兜底非零（`saved == 0` 时为 `EIO`，L838–L842）；非法 `timespec` 置 `EIO`（L843–L846）、溢出置 `EOVERFLOW`（L849–L852）、成功置 `errno = 0`（L854）。
     - **Win32（[`src/libarcx/platform/platform_win32.c`](src/libarcx/platform/platform_win32.c#L430-L506)）：** 读取钩子指针后立即 `SetLastError(ERROR_SUCCESS)`（L437）；钩子返回非 `0u` 时清零（L440–L442）；钩子返回 `0u` 时保留钩子显式设置的错误（未设置则为 `ERROR_SUCCESS`，L438–L444）；`ARCX_PLAT_FAULT_CLOCK_QPF` / `QPC` 故障注入置注入错误并返 `0u`（L450–L453、L466–L469），真实 `QPF`/`QPC` 前清零 `LastError`（L454、L470）；真实 `QPF`/`QPC` 失败**原样保留** `GetLastError()`（L456–L459、L472–L475）；非法 `freq`/`counter`、溢出及成功均清零 `LastError`（L460–L463、L476–L479、L484–L487、L499–L502、L504）。
     - **单元测试证据：** [`tests/unit/test_platform_sync.c`](tests/unit/test_platform_sync.c#L587-L660)（`test_clock_and_wait_slice()`）已覆盖无错误 `0u` 钩子清零、带显式错误 `0u` 钩子保留、非零钩子清零及 `CLOCK_GETTIME` / `CLOCK_QPF` / `CLOCK_QPC` 注入路径。
   - **剩余风险与未关闭事项（与已修复部分严格区分）：**
     - **上层调用方 `CTX-C1` 契约仍待后续落实（生产代码未开始）：** `guarded_checkpoint_c1()` 目前**仅作为测试本地辅助函数**存在于 `tests/unit/test_context_checkpoint.c:156-214`，**尚未集成到任何生产上层调用方**。未来上层模块（如 `Backend Manager`）在 `max_elapsed_ms > 0u` 时仍必须显式调用 `start_ns = arcx_context_monotonic_now_ns()` 并在 `start_ns == 0u` 时立即 fail-closed，严禁把 `start_ns == 0u` 传入 `arcx_context_check_checkpoint()`。
     - **双端真实失败零错误码差异：** POSIX `clock_gettime()` 失败若 `errno == 0` 会兜底为 `EIO`（`platform_posix.c`）；Win32 真实 `QPF`/`QPC` 失败原样保留 `GetLastError()`，若 OS 未置错则 `arcx_plat_capture_os_error()` 映射为 `ARCX_OS_ERR_DOMAIN_NONE` / `0`（已于 `63d357f` `M-01` 明确文档化契约并经 Run #54 `51291339097` 验证）。
     - **测试钩子返回 `0u` 未置错语义：** 此时 `errno` / `LastError` 确定为 `0` / `ERROR_SUCCESS`（`ARCX_OS_ERR_DOMAIN_NONE`、`0`），不再泄漏旧 TLS 错误；`arcx_context_check_checkpoint()`（`src/libarcx/core/context.c:483-499`）仍 fail-closed 返回 `ARCX_ERR_INTERNAL`（`-13`）。
     - **`8.2` 测试与验收状态：** `T-CTX-01`–`T-CTX-12` 测试套件已合并至 `650a44e` 并通过 **GitHub Actions Run #54（`51291339097`，`8/8 SUCCESS`，`8.2` 动态 CI 基线）**，最新 HEAD `e118b39`（**Run #55 `51564313054` `8/8 SUCCESS`**；任务上报摘要，原始 CI 日志未存于本地仓库）已完成 `8.2` 独立代码审查（[`8.2_INDEPENDENT_REVIEW.md`](8.2_INDEPENDENT_REVIEW.md)，`0 Critical / 0 High`），但 **`8.2` 仍待外部独立验收（`PENDING EXTERNAL ACCEPTANCE`）**，且 **`CTX-C1` 生产调用方集成 `NOT STARTED`**。

---

## 4. Windows 单调时钟审查（历史快照 `platform_win32.c:75-112`；当前 `c0dcd97`：`platform_win32.c:430-506`）

1. **`QueryPerformanceFrequency` 与 `QueryPerformanceCounter`**：第 `86-91` 行同时检验返回值布尔真假与 `QuadPart` 符号（`freq.QuadPart <= 0` 或 `counter.QuadPart < 0` 一律返 `0u`），不信任异常/负值计数。
2. **QPF 并发安全性**：每次调用在栈上声明 `LARGE_INTEGER freq;`，**未使用未同步的全局缓存频率变量**，多线程并发调用零数据竞争；同时测试钩子 `g_arcx_win_clock_hook_lock` 通过 `SRWLOCK` 共享锁安全读取。
3. **64-bit QPC -> ns 防溢出换算**：
   - 将 `q / f` 拆分为 `sec` 与 `rem = q % f`（保证 `rem < f`）。
   - 第 `96` 行先判 `sec > UINT64_MAX / 1000000000`；第 `101-106` 行常规硬件频率（`f <= ~18.4 GHz`，常见 Windows TSC/QPC 为 `10 MHz`）精准执行 `(rem * 1000000000) / f`；仅在极罕见 `f > 18.4 GHz` 时进入微秒阶兜底 `(rem / (f / 1000000)) * 1000`；第 `107` 行再次校检 `rem_ns > UINT64_MAX - sec_ns`，最终 `(total == 0u) ? 1u : total`。
   - **评估结论：** 无 64 位乘法溢出漏洞，常见频率精度达纳秒级。
4. **Windows 启动与失败传播**：`arcx_core_bootstrap_once()`（`context.c:23`）调 `arcx_plat_monotonic_now_ns() == 0u` 检验可用性；失败时 `arcx_plat_global_init_once` 置 `state = -1` 允许后续调用重试，并通过 `GetLastError()` 传播错误。

---

## 5. Context 生命周期与并发契约审查（§3.4）

依据 [`include/arcx/context.h`](include/arcx/context.h#L7-L20) 与 [`src/libarcx/core/context.c`](src/libarcx/core/context.c) 实码：

1. **单拥有者线程规则（`DECIDED`）：** 同一 `arcx_context *ctx` 任意时刻至多只能由一个拥有者线程顺序调用（含 `query_run`、`check_checkpoint`、`is_cancelled`、`reset_cancel`、`get_limits`）；回调函数 `log_cb` 内严禁重入同一 `ctx` 的任何 API。
2. **唯一跨线程允许接口：** **仅 `arcx_context_request_cancel(ctx)`** 允许从外部工作/控制线程并发调用（通过原子释放写 `set_release` 对拥有者线程 `load_acquire` 可见；非异步信号安全）。
3. **销毁前置同步契约（防 UAF 铁律）：** `arcx_context_destroy(ctx)` 直接执行 `free(ctx)`（`context.c:349`），内部不自带引用计数或线程等待。调用方**必须**在调用 `arcx_context_destroy(ctx)` 前同步回收（`join`/停止）所有可能调用 `arcx_context_request_cancel(ctx)` 的外部线程；并发 `destroy()` 与 `request_cancel()` 属于未定义行为。
4. **`reset_cancel()` 生命周期与命名/内存序不一致（`F-03`）：**
   - **生命周期契约（持续有效）：** `arcx_context_reset_cancel()` 仅允许由拥有者线程在两次顺序操作之间、且**确认没有任何活跃外部线程仍在调用 `request_cancel()`** 时调用；若外部取消线程尚未停止，清除与置位将竞争。
   - **历史审计发现（修复前）：** 实码历史快照 `platform_posix.c:58-67` 将函数命名为 `arcx_plat_atomic_flag_clear_seq` 却使用了 `memory_order_release`（而 Win32 使用 `InterlockedExchange` seq_cst）——已在 [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md) §5 锁定在同步原语实现获批阶段**统一修正 POSIX `clear_seq` 为 `memory_order_seq_cst`（`__ATOMIC_SEQ_CST`）**，避免函数命名与实际内存序语义分裂。
   - **状态更新 — `FIXED`（基线 `7541546`，`c0dcd97` 复核）：**
     - **POSIX（[`src/libarcx/platform/platform_posix.c`](src/libarcx/platform/platform_posix.c#L127-L136)）：** `atomic_store_explicit(&flag->value, 0, memory_order_seq_cst)`（L132），`__STDC_NO_ATOMICS__` 回退分支为 `__atomic_store_n(&flag->value, 0, __ATOMIC_SEQ_CST)`（L134）。
     - **Win32（[`src/libarcx/platform/platform_win32.c`](src/libarcx/platform/platform_win32.c#L111-L116)）：** `(void)InterlockedExchange(&flag->value, 0L)`（L115，全屏障 `seq_cst`）。
     - **剩余说明：** 仅消除内存序分裂；`reset_cancel()` 的单拥有者线程与无并发 `request_cancel()` 调用前件约束**保持不变**。
5. **`Backend Manager` 多线程交互安全验证：** 在未来 `Single-Flight`、`BudgetPool` 或 `arcx_zip_probe_gate` 场景下，各线程持有**各自的独立 `ctx_i`**：线程 1 绝不访问线程 2 的 `ctx_2`（亦无后台分离线程继续借用已返回函数的 `ctx` 指针），故不会发生 `ctx` 跨请求悬空访问。
6. **`const` 转换边界（`F-01`）：** `platform_posix.c:52` 与 `platform_win32.c:36` 为读取原子标志丢弃了 `const` 限定符，仅因 `ctx` 总由 `calloc` 分配于可写堆而安全（如 `ctx == NULL` 则提前返回 `0`）。

---

## 6. 现有测试核查与未覆盖缺口

已现场运行通过的 `P1-02A` 相关测试（`GNU 16.2.1` Linux 本地 12/12 CTest 含下列 3 项，Windows 在 CI Run `50282925401` 验证基线通过）：
- [`test_context_cancel.c`](tests/unit/test_context_cancel.c)：覆盖 `global_init` 幂等、默认/非法 `opts`/`limits`/`struct_size`/`version`/`flags`/`reserved0`/`max_threads`、单线程 cancel/reset、`future start_ns`、`expired_start` 等；
- [`test_tsan_cancel.c`](tests/unit/test_tsan_cancel.c)：4 轮并发控制线程 `1,000` 次 `request_cancel()` + worker 轮询（zero `Sleep()`, mutex+condvar 同步，先 `join` 再 `reset_cancel`/`destroy`）；
- [`test_clock_fault.c`](tests/unit/test_clock_fault.c)：使用测试钩子 `arcx_plat_set_monotonic_hook_for_test` 覆盖引导期 `0u` 失败恢复、`+100ms < 5000ms`、`now_ns == 0u`、`now_ns == start_ns - 1` 与恰好等于 `+5000ms` 触发 `RESOURCE_LIMIT`。

**已识别缺口的最新覆盖状态（基线 `650a44e` / Run #54 `51291339097`）：**
1. `elapsed_ns == max_elapsed_ms * 1000000 - 1`（`4999.999999 ms` 恰未超时）及 `max_elapsed_ms == UINT64_MAX` 溢出边界实测 — **已由 `tests/unit/test_context_checkpoint.c` (`T-CTX-03` / `T-CTX-09`) 覆盖并通过 Run #54**；
2. Cancel 与 Expired Deadline **同时存在**时返回 `ARCX_STATUS_CANCELLED` 优于 `ARCX_ERR_RESOURCE_LIMIT` 的显式断言测试 — **已由 `tests/unit/test_context_checkpoint.c` (`T-CTX-10`) 覆盖并通过 Run #54**；
3. `start_ns == 0 && max_elapsed_ms > 0` 跳过检查 vs 调用方 fail-closed 契约验证 — **已由测试本地辅助函数 `guarded_checkpoint_c1()`（`tests/unit/test_context_checkpoint.c:156-214`, `T-CTX-06`）覆盖并通过 Run #54；但生产上层调用方集成尚未实现（Backend Manager 未启动）**；
4. Windows 实机/CI 使用平台钩子/真实 QPC 对 `P1_03_02_ContextCheckpoint` 与 `test_clock_fault` 边界复核 — **已在 Windows MSVC/Clang x64 Debug & Release Run #54 (`51291339097`, 任务上报摘要) 通过 `14/14 PASS`（`Windows ARM64 = NOT_RUN`，`Windows TSan = NOT_SUPPORTED / NOT_RUN`，`macOS = DEFERRED / NOT_RUN`）**。

---

## 7. 正式审查结论与保留条件（`ACCEPTED WITH CONDITIONS`）

> **最终结论：** **`ACCEPTED WITH CONDITIONS`**
> `Context` 时间、Checkpoint 与取消 API 底层无数据竞争或算术溢出硬伤，**满足作为 `P1-03-02`（以及同步原语轮询等待）可信依赖的技术基础**，无需更改公共函数签名或破坏现有 30 符号 ABI；但**在进入 Backend Manager 编码前，必须强制满足以下 3 项前提条件**，且两个相关接口仍维持 `UNFROZEN / TO_REVIEW`：

1. **条件 `CTX-C1`（强制禁止传入 `start_ns == 0` 且禁直接解引用不透明 `arcx_context`）：** 因 [`include/arcx/context.h`](include/arcx/context.h#L29) 将 `arcx_context` 定义为不透明类型，`Backend Manager` 等外部/上层模块**绝不可直接访问 `ctx->limits.max_elapsed_ms`**，必须使用栈上 `arcx_resource_limits lim;` 调用 **`arcx_context_get_limits(ctx, &lim, out_err)`**；当 `lim.max_elapsed_ms > 0u` 时，**必须在入口显式调用 `start_ns = arcx_context_monotonic_now_ns()`，若 `start_ns == 0u` 必须立即 fail-closed 返回 `ARCX_STATUS_ERROR` (`ARCX_ERR_INTERNAL`)**，严禁将 `start_ns = 0u` 传给 `arcx_context_check_checkpoint()` 造成无声禁用 deadline！
2. **条件 `CTX-C2`（补齐前置测试 `T-CTX-01`–`T-CTX-12` 与内存序/错误清洁）：** 在 Backend Manager 编码前完成 [`P1_03_02_PREREQUISITE_TEST_PLAN.md`](P1_03_02_PREREQUISITE_TEST_PLAN.md) 中 `T-CTX-*` 欠缺边界测试用例（`4999.999999 ms`、Cancel+Deadline 并存、巨大 `max_elapsed_ms` 与四平台验证）。其中 `platform_posix.c` `arcx_plat_atomic_flag_clear_seq` 对齐为 **`memory_order_seq_cst`（`__ATOMIC_SEQ_CST`）**（`F-03`，基线 `7541546`）与单调时钟读取前清零 `errno` / `SetLastError(ERROR_SUCCESS)`（`F-04`，基线 `5f2d632` + `6142198`；`M-01`/`L-03` 见 `63d357f`）**已修复**；**`T-CTX-01`–`T-CTX-12` 测试套件已实现并通过 Run #54（`51291339097`，`8/8 SUCCESS` @ `650a44e`，`8.2` 动态 CI 基线；最新 HEAD `e118b39` / Run #55 `51564313054` `8/8 SUCCESS`；任务上报摘要；另注推送前 `650a44e` 本地 `TSan -R` `3/3 PASS`），已完成 `8.2` 独立代码审查（[`8.2_INDEPENDENT_REVIEW.md`](8.2_INDEPENDENT_REVIEW.md)，`0 Critical / 0 High`），但 `8.2` 仍待外部独立验收（`PENDING EXTERNAL ACCEPTANCE`）且 `CTX-C1` 生产上层调用方集成 `NOT STARTED`**。
3. **条件 `CTX-C3`（同步销毁边界不变）：** 所有内部等待原语在调用 `arcx_context_check_checkpoint` 期间仅由 `ctx` 拥有者线程本人持用，绝不把 `ctx` 转交分离后台线程，保证调用方执行 `arcx_context_destroy(ctx)` 时零悬空访问。

---

## 8. 审计发现同步状态汇总（历史 `c0dcd97` / `6b1aa5e` · `8.2` 动态基线 `650a44e` · 最新 `e118b39`）

| 编号 | 原始审查状态（历史） | 当前状态（HEAD `e118b39` / Run #55 `51564313054`；`8.2` 基线 `650a44e` / Run #54 `51291339097`） | 修复基线与实码证据 | 剩余风险 / 备注 |
|---|---|---|---|---|
| `F-03` | OPEN（POSIX `clear_seq` 使用 `memory_order_release`） | **`FIXED`** | `7541546`；`src/libarcx/platform/platform_posix.c:127-136`（L132 `memory_order_seq_cst` / L134 `__ATOMIC_SEQ_CST`）、`src/libarcx/platform/platform_win32.c:111-116`（L115 `InterlockedExchange`） | `reset_cancel()` 仍要求拥有者线程调用且无并发 `request_cancel()` |
| `F-04` | OPEN（`monotonic_now_ns()` 未清零先验 TLS `errno` / `LastError`） | **`FIXED`（平台层旧错误清理）** | `5f2d632` + `6142198` + `63d357f`（`M-01`/`L-03`）；`src/libarcx/platform/platform_posix.c`、`src/libarcx/platform/platform_win32.c`、`tests/unit/test_platform_sync.c:587-660`、`tests/unit/test_context_checkpoint.c` | (a) `T-CTX-01`–`T-CTX-12` 测试套件已实现并通过 Run #54（`51291339097`，`14/14 PASS` @ `650a44e`，`8.2` 动态 CI 基线；最新 Run #55 `51564313054` @ `e118b39`；任务上报摘要，原始 CI 日志未存于本地仓库）；(b) `8.2` 独立代码审查已完成（[`8.2_INDEPENDENT_REVIEW.md`](8.2_INDEPENDENT_REVIEW.md)，`0 Critical / 0 High`），**`CTX-C1`（`guarded_checkpoint_c1()`）仅存在于测试辅助代码中，生产上层调用方集成 `NOT STARTED`**；(c) **`8.2` 待外部独立验收（`PENDING EXTERNAL ACCEPTANCE`）**；POSIX `clock_gettime` 兜底 `EIO` vs Win32 真实 `QPF`/`QPC` 原样保留 `GetLastError()` 契约已文档化（详见 `8.1_INDEPENDENT_REVIEW.md` `M-01`） |
