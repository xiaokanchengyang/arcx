# ARCX 第七轮修订后 7.1 任务：`Platform Sync` 并发协议对抗性复审报告

> **核心结论（严禁混淆内部预审与外部正式批准）：**
> - **对不可变审查基线 `3442f1f104d5441ad18b96d59e6a68610fd8eea9` 的四路独立预审裁定：**
>   - **Agent A（C11 原子与生命周期）：** **`APPROVED WITH CONDITIONS`**
>   - **Agent B（POSIX 同步原语）：** **`APPROVED WITH CONDITIONS`**
>   - **Agent C（Windows x64/ARM64 同步原语）：** **`APPROVED WITH CONDITIONS`**
>   - **Agent D（对抗性测试矩阵与可证伪性）：** **`REJECTED`**（`P0-1..P0-3` 测试可证伪性缺口 + `P1-1..P1-7`）
> - **本轮最小范围修订后交付结论：** **`APPROVED WITH CONDITIONS`**（**绝非** `APPROVED FOR IMPLEMENTATION`；AGY 不是最终独立批准方。须由外部独立审查者复核本报告及最小修订补丁，并确认 `API APPROVAL = PENDING_APPROVAL`、`ARCX_API_FROZEN == 0`、`30/30` 导出不变。）

---

> *(7.2 后续更新：`e954199` 中遗留的 `QUARANTINED` 无条件禁写矛盾与 `reset_after_external_join()` 失败误置 `UNINIT` 缺陷已于 [`P1_03_02_ROUND7_2_QUARANTINE_RESET_REVIEW.md`](P1_03_02_ROUND7_2_QUARANTINE_RESET_REVIEW.md) 闭环修订。)*

## 1. 固定审查 Commit SHA

- **仓库：** `xiaokanchengyang/arcx`
- **分支：** `phase1-p1-03-02-prerequisites`
- **不可变审查基线（第七轮）：** `3442f1f104d5441ad18b96d59e6a68610fd8eea9`
- **上一轮基线（第六轮）：** `1c9bf13e8a6e4d59394115da744633b06caf5af8`（曾遭 4/4 `REJECTED`）
- **门禁实态：** `ARCX_API_FROZEN == 0`、`EXPORT SYMBOLS == 30/30`、`API APPROVAL == PENDING_APPROVAL`、`PLATFORM SYNC C IMPLEMENTATION == NOT STARTED`、`BACKEND MANAGER C IMPLEMENTATION == NOT STARTED`、零 `.c`/`.h` 修改、全部测试维持 **`PLANNED`**。

---

## 2. 第七轮解决的旧问题（对比 `1c9bf13 -> 3442f1f`）

已通过四路独立复核确认结构性关闭：
1. 撤回 C11 “不可复制线性令牌” 夸大表述，改为诚实的 **方案 A 线程私有栈上 Permit** + `arcx_coord_permit_kind`；
2. 提升保留态 `7u` 为 **`ARCX_COORD_FINALIZING = 7u`**，彻底堵死 `DRAINING -> destroy` 期间被 `latch_poison()` 覆写为 `POISONED` 的反转竞态；
3. 以分层混合 **内部 Option B1**（`begin_commit..end_commit` 全程包裹 `lock_or_poison` 与 Waiter `load_seq`）+ **外部 Option A**（宿主 `free(c)` / `DESTROYED -> UNINIT` 必须先 `join`）关闭 `trylock(destroyed)` 与非原子 `initialized` 竞态；
4. 全仓统一 **5 字段** Shutdown Quiescence 谓词（补齐 `active_probe_budget_bytes == 0` 与 `zip_gate_busy == 0`）；
5. 修正 Win32 `TryAcquireSRWLockExclusive` 最低版本（**Windows 7+ / Server 2008 R2+ `_WIN32_WINNT >= 0x0601`**，ARM64 **Windows 10+**）、`Sleep()` 早醒/迟醒契约、`memcpy` 位转与 `state 4..7` 无符号掩码、`GetSystemTimeAdjustment` 基值说明。

---

## 3. 新旧状态机对比

| 维度 | 第六轮 (`1c9bf13`) | 第七轮 (`3442f1f`) | 第 7.1 轮最小修订 |
|---|---|---|---|
| 状态编码 `7u` | 保留未使用哨兵 | **`ARCX_COORD_FINALIZING = 7u`** | 补齐 `finish_finalize` CAS 失败 fail-closed、重复 `Shutdown` 见 `FINALIZING` -> `ARCX_ERR_BUSY` |
| Shutdown 谓词 | 3 字段（漏 `budget`、`zip_gate_busy`） | 5 字段（`Step 0 -> 1 -> 2 -> 3`） | 删去死变量 `seen_drain`；Step 1/2 传递 `remaining_ms` 并补齐失败分支 |
| `lock_or_poison` 边界 | 可在 `begin_commit` 外调用 | 强制内部 Option B1 | 修正注释（`held_permit->kind != CLEANUP`）、定义 `max_wait_ms=0/>60000` 与 `SLEEP_FAIL` 确定性规则 |
| Debug Permit TID | 无 | `reserved[0..3]`（**偏移 10 未对齐 + 截断 `pthread_t`**） | 改为对齐 `8 B` `#if !defined(NDEBUG) uint64_t debug_thread_uid;`（TLS 单调原子 ID） |
| 诊断字段并发 | 未入 §4.4 | 提及 `quarantine_reason` / `rc_*` | 增补 §4.4 **Rows 18–20**，`quarantine_reason` 改 write-once 原子、`rc_*` 用 `{rc, domain, os_code}`、`initialized` 遇错保持原值不变 |
| Waiter 协议 | 锁外 `load_seq` | 误传 `allow_draining` 且拒后误调 `end_commit` | 改为 `allow_draining = 0`，拒后绝不调 `end_commit`，补齐退出解锁 |
| 宿主释放 / 重初始化 | 误述 `coord_ctrl` 可单独保护 | 强制外部 Option A `join` | 补齐 `arcx_coord_reset_after_external_join()` 严拒非 `DESTROYED` 态 |

---

## 4. `FINALIZING` 并发证明（13 条状态转移 & 关键竞争 A/B）

完整 13 转移表见 Agent A 报告（覆盖 `ACTIVE->DRAINING`、`DRAINING` `CLEANUP` acquire/release、`DRAINING->POISONING`、`POISONING->POISONED`、`DRAINING->FINALIZING`、`FINALIZING->DESTROYED/QUARANTINED`、重复 `Shutdown` 于 `FINALIZING`/`QUARANTINED`、`latch_poison` 于 `FINALIZING`、`Shutdown` 于 `POISONED`、`DESTROYED` 误重 `init`）。

- **关键竞争 A（Shutdown Step 3 vs `CLEANUP` permit）：**
  - **Order A1（B 先赢 `CLEANUP`）：** `CAS((2,0)->(2,1))` 成功后，ThA 的 `CAS((2,0)->(7,0))` 必败（见 `(2,1)`），回 Step 0，`0` 销毁。
  - **Order A2（A 先赢 `FINALIZING`）：** `CAS((2,0)->(7,0))` 成功后，`FINALIZING` 单调不可逆，ThB 的 `begin_commit(c,1,&p)` 必败返 `ERR_NOT_ACTIVE`，零锁零写。
  - **跨步序列（`Step 1 -> unlock -> end_commit -> 新 CLEANUP -> Step 2 -> unlock -> end_commit -> Step 3`）：** 成立。Step 0 `seq_cst` 观察 `(DRAINING, 0)` 与全部 `ACTIVE` 许可 `end_commit` 建立同步；后续仅存 `CLEANUP` 许可，受锁 4 计数单调不增，且 Step 3 仍须原子赢取 `CAS((2,0)->(7,0))`。
- **关键竞争 B（`FINALIZING` `pthread_mutex_destroy()` vs `latch_poison()`）：**
  - **Order B1（A 先赢 `FINALIZING`）：** ThB 的 `latch_poison()` 对 `(7,0)` 必败返 `ERR_ALREADY_STATE`，零覆写、零互斥操作；`finish_finalize` 仅允许迁至 `DESTROYED(6)` 或 `QUARANTINED(5)`。
  - **Order B2（B 先赢 `latch_poison`）：** `coord_ctrl == (4,0)`，ThA 的 `begin_finalize` 必败，不调 `try_quarantine`，`0` 销毁，返 `ARCX_ERR_INTERNAL`。

---

## 5. API 入口与 Coordinator 生命周期证明（8 类线程模型）

**必须严格区分两个生命周期：**
1. **原生同步对象生命周期**（由内部 **Option B1 `commit_permit` + `ARCX_COORD_FINALIZING (7u)`** 保护）；
2. **Coordinator 宿主内存生命周期**（`active_commits == 0` **绝不**代表无线程持有裸指针 `c`；由外部 **Option A `join` / 生命周期串行化** 保护）。

| 线程类型 | 可读 `coord_ctrl`？ | 可碰原生锁？ | 可读非原子 `initialized`？ | 可访 `notify_seq`？ | `free(c)` 后风险？ | 需外部 `join`？ | 需内部 `Permit`？ |
|---|---|---|---|---|---|---|---|
| 1. 持 `ACTIVE` 许可线程 | 是（`end_commit` 前） | 是（阻 `7`） | 是（持许可） | 是（`end_commit` 前） | 仅释放后尾段 | **是** | **是（持有）** |
| 2. 处于 `trylock()` 线程 | 是 | 是（`cnt>=1` 安全） | 是 | 否 | 同上 | **是** | **是（持有）** |
| 3. 持锁待提交线程 | 是 | 持许可则安全 | 持许可则安全 | 持许可则安全 | 同上 | **是** | **是** |
| 4. 释放许可休眠 Waiter | 睡时否 | 否 | 否 | 否 | **醒时 UAF** | **是（关键）** | 睡时否，醒时需 |
| 5. 醒来重取许可 Waiter | 是（`begin_commit`） | 仅成功后 | 仅成功后 | 仅成功后 | **UAF** | **是（关键）** | **是** |
| 6. 停在 `publish_gate()` 的 Query | 是（无许可 `load_seq`） | 否 | 否 | 否 | **UAF** | **是（关键）** | 否 |
| 7. 见 `DESTROYED` 后仍持 `c` 指针 | `free` 后禁读 | 否 | 否 | 否 | **UAF** | **是（关键）** | 否 |
| 8. 与 Shutdown 并发进入 API 线程 | 是 | 仅胜于 `DRAINING` 前 | 仅胜出者 | 仅胜出者 | **UAF** | **是（关键）** | **是** |

---

## 6. Permit *Exactly-Once* 审查

13 条路径计数全部核验：正常 `begin/end` (`+1/-1`)、顺序双 `end` (`ERR_INVALID_PERMIT`, `0`)、重复 `begin`（不覆盖活令牌，`0`）、`begin` 失败（清零 `*out_permit`，`0`；`c==NULL` 不清零活令牌）、错 Coordinator（`owner!=c` 保 `active==1`，`0`）、多线程独立 Permit、上限 `0x1FFFFFFFu`（`OVERFLOW` 零进位）、零计数下溢（`UNDERFLOW` + `latch_poison`）、连续 CAS 失败（`active` 仅清 1 次）、`POISONING` 末次归还（精确 1 线程见 `POISONED`）、`CLEANUP` 归还（补验 `kind in {ACTIVE,CLEANUP}`）、线程异常退出（fail-closed `QUARANTINED` 或滞留 `POISONING`）、单一 `cleanup:` 退出。
- **方案 A 真实限制（不夸大）：** C11 无法物理阻止同线程 `p2 = p1;` 复制后双还（`UNDERFLOW` 仅在归零时触发，无法拦截 `cnt>=2` 时提前偷计数）；`Release` 期依靠审查、禁按值传参（`T-SYNC-12` 扫描）与单一 `cleanup:`。若未来要求 Release 期物理防复制，须切换至方案 B2。

---

## 7. Debug Thread ID 可移植性结论（7.1 新发现并修复）

基线 `3442f1f` 中 `reserved[0..3]` 存 4 字节 Debug TID **存在跨平台与对齐缺陷（P1）**：
1. `owner` (8B) + `active` (1B) + `kind` (1B) 使 `reserved[0]` 位于 **字节偏移 `10`**（`10 % 4 == 2`），强转 `uint32_t *` 触发未对齐访问与严格别名 UB；
2. POSIX `pthread_t` 为不透明类型（Linux LP64 / macOS 为 `8 B`，需用 `pthread_equal()`），强压 4 字节导致截断碰撞；
3. Win32 `DWORD` 线程退出后会快速复用。
- **最小修复：** 保持 `reserved[6]` 为纯填充零，改为 **`#if !defined(NDEBUG) uint64_t debug_thread_uid; #endif`**（8 字节自然对齐，取自 TLS 单调原子 `uint64_t` 计数器，零截断、零复用、POSIX/macOS/Win32 x64/ARM64 全一致）。

---

## 8. Shutdown 五字段谓词审查

- 保护与顺序：`coord_ctrl == (DRAINING, 0)`（原子前置门，先于锁检） -> `cache_mutex` 内独立检 `in_flight == 0 && active_probe_budget_bytes == 0` -> `zip_gate_mutex` 内独立检 `zip_gate_busy == 0 && zip_gate_waiters == 0` -> `CAS((DRAINING,0)->(FINALIZING,0))`。
- 异常注入：`in_flight==0, budget!=0` 与 `waiters==0, zip_gate_busy==1` 均阻止销毁并停在 Step 1 / Step 2 至超时转 `QUARANTINED`。
- **7.1 修订项：** 移除无用死变量 `seen_drain`；Step 1/2 改为传递剩余预算 `remaining_ms = 5000u - elapsed_ms`（防 `5s+5s+5s = 15s`）；补齐 `Step 1/2` 失败退出与 `FINALIZING`/`UNINIT`/`DESTROYED` 下重复 `Shutdown` 契约；补齐 `13-SD-STEP0` 与 `13-SD-M` 抢入验证。

---

## 9. `publish_gate()` 竞争分析（方案 B）

交错：`ThA: unlock -> inc_seq -> end_commit -> [暂停] -> ThB: DRAINING -> FINALIZING -> destroy -> DESTROYED -> [ThA 恢复] -> publish_gate()`：
- 无需已销毁 Mutex；仅执行 `ARCX_COORD_GET_STATE(load_seq(&c->coord_ctrl)) == ARCX_COORD_ACTIVE`（`6 != 1`），释放私有 `built_report`，保 `*out_report == NULL` 返错（绝无半成品）。
- `publish_gate()` 未包裹在 `begin_commit` 内，故 `Shutdown() == OK` **不**允许在未完成外部 `join`（Option A）前释放 `c`；已于 `P1_03_02_API_APPROVAL.md:116` 清除过期 `load_seq == ACTIVE` 与 `线性令牌` 写法。

---

## 10. POSIX 专项结论（Agent B — `APPROVED WITH CONDITIONS`）

| 主题 | POSIX.1-2017 / Linux / macOS (`OPEN-03`) | 状态 |
|---|---|---|
| `pthread_mutex_trylock` / `unlock` | 直接返 `rc`（不设 `errno`）；`NORMAL` 未持有 `unlock` 为 UB；`unlock` 败禁重试并 `latch_poison` | OK（已补 §2.2 原型与 `errno=0/EINVAL`） |
| `pthread_mutex_destroy` / `cond_destroy` | `EBUSY` 属可选 QoI；Issue 7 移除 `cond_destroy` 规范 `EBUSY`；遇错即停，`initialized` **保持调用前原值** | 已修复 `rc_*` 单位与 `QUARANTINED` 终态说明 |
| `attr_destroy` & `arcx_plat_sync_diag` | 分支 A `unconfirmed=1` 与定义一致；已补分支 E、TLS 指针寿命与 `__STDC_NO_THREADS__` 回退 | OK |
| `clock_nanosleep` / `sched_yield` / macOS | `wait_slice_ms(0)` 改直调 `sched_yield()`（`EIO` 兜底）；`_DARWIN_C_SOURCE` 扩展至 `timedwait_relative_np`；`mach_wait_until` 单列 `kern_return_t` | OK |
| `platform_posix.c` 待修引用 | `:1`, `:63`, `:65`, `:131-143` 准确；**7.1 新增发现 `:52` (`const`-cast `-Wcast-qual`)** | 已补入清单 |

---

## 11. Windows 专项结论（Agent C — `APPROVED WITH CONDITIONS`）

| 主题 | Windows x64 (Win7+ / Server 2008 R2+) | Windows ARM64 (Win10+) | 7.1 修复项 |
|---|---|---|---|
| `Interlocked*` + `memcpy` | 全屏障 `seq_cst`，无符号位转零 UB | 全屏障，须独立 `/std:c11 /volatile:iso` | `T-SYNC-12` 扩禁 `_acq`/`_rel`/`_nf` |
| `SRWLOCK` / `TryAcquire` | `_WIN32_WINNT >= 0x0601`，无 `DestroySRWLock`/`EBUSY` | 同左（8B 自然对齐） | **已补 `_WIN32_WINNT >= 0x0601` 强制守卫** |
| MSVC `/std:c11` 阻断项 | **`_Thread_local` 在 MSVC C 模式不支持！** SDK `< 10.0.20348.0` 触发 **`C5105` `/WX`** | 同左 | **已定义 `ARCX_THREAD_LOCAL` (`__declspec(thread)`) 与 SDK 版本要求** |
| QPC / `Sleep` | `:36` & `:75-112`（`>18.4 GHz` 下 `rem_ns` 未钳制可倒跳 ~52 µs）；`Sleep` 可早醒/迟醒 | 异构核/合并增大抖动 | 已登记钳制与 `SetLastError(0)` |
| 部分 `destroy` 失败 | 仅预检错（`ERROR_INVALID_PARAMETER -> ARCX_ERR_INTERNAL`） | 同左 | 已修正 `initialized` 保持原值不变 |

---

## 12. 四路 Agent 原始独立裁定汇总

| Agent | Conversation ID | 对 `3442f1f` 裁定 | 核心意见摘要 |
|---|---|---|---|
| **Agent A**（C11 原子与生命周期） | `de3a9048-75ba-4d95-a2ef-d25713b5820c` | **`APPROVED WITH CONDITIONS`** | 核心 `FINALIZING = 7u`、Race A/B 与 `publish_gate()` 成立；指出 **F1–F9 (`P1`)**（`API_APPROVAL:116`、§5.2 Waiter、重复 `Shutdown`、Step 1/2 `remaining_ms`、`finish_finalize` 失败、`quarantine_reason`/`rc_*` 同步、Debug TID、`reset` 守卫、`SLEEP_FAIL` 矛盾）及 **F10–F11 (`P2`)**（含 GCC `16.2.1` 笔误）。 |
| **Agent B**（POSIX 同步原语） | `ceb35bac-fca9-4894-959c-f90cab2e6be2` | **`APPROVED WITH CONDITIONS`** | 第六轮 POSIX P0 已闭环；指出 **3 项 `P1`**（Debug TID 截断与偏移 10 UB、`quarantine_reason`/`rc_*` §4.4 缺失与写后 CAS 规则、`arcx_plat_mutex_destroy` 契约/`rc_*` 单位/`EBUSY -> ARCX_ERR_BUSY` 语义警示）及 **4 项 `P2`**（分支 E、`unlock`/`sched_yield`、macOS `_DARWIN_C_SOURCE`/`kern_return_t`、Step 1/2 `remaining_ms`）。 |
| **Agent C**（Windows x64/ARM64） | `38ffa69a-e1a4-4829-8562-a831d611fde9` | **`APPROVED WITH CONDITIONS`** | Win32 核心逻辑正确；指出 **5 项 `P1`**（`P1-W01` MSVC `/std:c11` 缺 `_Thread_local`、`P1-W02` `C5105` + `_WIN32_WINNT >= 0x0601`、`P1-W03` `DESTROY_FAILED` `initialized` 与 `rc_*`、`P1-W04` `lock_or_poison` 注释与 `max_wait_ms`/`SLEEP_FAIL`、`P1-W05` `API_APPROVAL:116`）及 **4 项 `P2`**（偏移 10、QPC `rem_ns` 倒跳证明、Win32 `unlock`/扫描、§5.2 Waiter）。 |
| **Agent D**（对抗性测试矩阵） | `c7f01b02-ca45-496c-90ca-8b5140c25340` | **`REJECTED`** | 确认零虚假 `PASS`（全 `PLANNED`）；指出 **3 项 `P0`**（`P0-1` Step 0 倒序未测、`P0-2` `13-M` 缺预 CAS 暂停与新 `CLEANUP` 抢入、`P0-3` `13-K` 因 `seen_drain` 未用无法证伪漏 `drain_seq`）及 **7 项 `P1`**（`13-O`/`try_quarantine`、重复 `Shutdown`、`13-N` Order 2 钩子、Debug TID、`13-L2` 诚实定性、测试钩子/LSan 静态存储、编号歧义 `13J` vs `13-J` / `quarantine_from_finalizing` / `drain_seq` 矛盾 / `PRE_REVIEW_PACKAGE:103` & `DECISION_LOG` 旧 CondVar / `BACKEND_MANAGER_ARCHITECTURE:201-208` / **`platform_posix.c:52`**）。 |

---

## 13. P0 / P1 / P2 问题与最小修复处置总表

- **全部 3 项 `P0`（Agent D 测试可证伪性）：已在本轮最小修订补齐**（新增 `13-SD-STEP0`、重写 `13-SD-M` 精确暂停与新 `CLEANUP` 抢入、在 `13-SD-K` 增 `d0 != d1` 直验并移除死变量 `seen_drain`）。
- **全部 `P1`（Agent A/B/C/D 收敛项）：已在本轮最小修订补齐**（`ARCX_THREAD_LOCAL`、`_WIN32_WINNT >= 0x0601` + SDK `>= 10.0.20348.0`、§2.2 完整原型、`uint64_t debug_thread_uid`、§4.4 Rows 18–20、`arcx_coord_destroy_diag` 与 `initialized` 保持原值、`lock_or_poison` 完整规则、§5.2 Waiter 伪代码、§5.4.2 重复 `Shutdown` + `remaining_ms` + `finish_finalize` 失败、`reset_after_external_join` 守卫、内部测试钩子契约、消歧 `13-SD-*`、`API_APPROVAL:116`、`PRE_REVIEW_PACKAGE:103`、`BACKEND_MANAGER_ARCHITECTURE:201-208`、`DECISION_LOG`、`platform_posix.c:52`）。
- **既有源码/CMake 登记项（严禁本轮改动，待获批实现时落地）：** `platform_posix.c:52,63,65,131-143`、`platform_win32.c:36,75-112`、`cmake/ArcxCompilerWarnings.cmake` `-Wcast-qual`。

---

## 14. 测试矩阵缺口闭环状态

已补齐：确定性暂停钩子枚举、故障/倒序/种子钩子清单、可观测计数 getter、`cache/zip_destroy_count` 与 `post_destroy_op_count == 0`、LSan 洁净静态存储、显式 `join` 要求、TSan 盲区警示、Windows 运行时 vs ARM64 `DEFERRED / NOT_RUN` 区分、`13-SD-L2` 诚实定性、`OPEN-03` 标注及 `T-SYNC-12` 扩展静态扫描（含 `permit` 按值/复制禁令与 `Interlocked*_{acq,rel,nf}`）。**全部用例仍严格维持 `PLANNED`，零虚假 `PASS`。**

---

## 15. 未解决风险

1. 方案 A 在 C11 Release 下无法物理阻止内部误写 `p2 = p1;`；
2. 外部 Option A 要求调用方在 `free(c)` / 重初始化前必先 `join`（不可运行时证伪违反者的 UB）；
3. `OPEN-01`（locale）、`OPEN-02`（`0.1` 禁多 Context 并发用户 ZIP 头部）、`OPEN-03`（macOS 延期）、`OPEN-04`（商标/安全渠道）、`OPEN-P103-02`（Windows CNG AES 运行时待测）、`bzip2 1.0.8` 官方 `SHA-256 = UNRESOLVED`；
4. 尚未在 Windows ARM64 实机执行运行时验证。

---

## 16. 最终准入意见

- **对基线 `3442f1f`：** Agent A/B/C **`APPROVED WITH CONDITIONS`**，Agent D **`REJECTED`**。
- **本轮最小修订提交后的最终结论：** **`APPROVED WITH CONDITIONS`**
  - **条件：** 由外部独立审查方复核本报告及本轮针对 `3442f1f` 的最小文档补丁，确认全部 `P0`/`P1` 修订无误后方可单独批准进入 `Platform Sync` C 编码阶段。
  - **严格保留边界：** **绝不输出 `APPROVED FOR IMPLEMENTATION`**；`API APPROVAL = PENDING_APPROVAL`、`ARCX_API_FROZEN == 0`、`EXPORT SYMBOLS = 30/30`、`PLATFORM SYNC C IMPLEMENTATION = NOT STARTED`、`BACKEND MANAGER C IMPLEMENTATION = NOT STARTED`。
