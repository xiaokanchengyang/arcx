# ARCX `P1-03-02` 第七轮最终审查报告：Commit Permit 与 Shutdown 生命周期

> **核心裁定区分（严禁混淆）：**
> - **对第六轮基线 `1c9bf13e8a6e4d59394115da744633b06caf5af8` 的四路独立审查结论：** **`REJECTED`（4/4 一致驳回：`Agent A`、`Agent B`、`Agent C`、`Agent D`）**。
> - **本轮统一修订稿（提交后供外部独立复核）的准入评级：** **`APPROVED WITH CONDITIONS`**（**注：本报告不构成 AGY 自行批准编码；即使后续 Platform Sync 获外部批准，也不代表 Backend Manager 公共 API 自动获批，两者严格独立审批。**）

---

> *(后续修订指针：本报告为第七轮基线历史归档；其中 `reserved[0..3]` 与旧命名 `13-J..13-O` 已于 [`P1_03_02_ROUND7_1_ADVERSARIAL_REVIEW.md`](P1_03_02_ROUND7_1_ADVERSARIAL_REVIEW.md) 修正，`QUARANTINED` 方案 A 与 `Reset R1–R7` 事务模型已于 [`P1_03_02_ROUND7_2_QUARANTINE_RESET_REVIEW.md`](P1_03_02_ROUND7_2_QUARANTINE_RESET_REVIEW.md) 与 [`P1_03_02_ROUND7_2_1_REVIEW.md`](P1_03_02_ROUND7_2_1_REVIEW.md) 定案。)*

## 1. 最新基线 Commit SHA

- **仓库：** `xiaokanchengyang/arcx`
- **分支：** `phase1-p1-03-02-prerequisites`
- **审查基线 HEAD（第六轮）：** `1c9bf13e8a6e4d59394115da744633b06caf5af8`
- **历史 CI 说明：** 此前 `Run 50434855281`（`1c9bf13`）及 `Run 50431254714`（`5f0d230`）等仅验证既有已提交源码（`P1-02B`/`P1-03-01`/`P1-05`），**绝不代表本轮尚未编写 C 代码的新同步协议已通过验证**。
- **硬门禁实态：** `ARCX_API_FROZEN == 0`、`EXPORT SYMBOLS == 30/30`、`API APPROVAL == PENDING_APPROVAL`、`PLATFORM SYNC C IMPLEMENTATION == NOT STARTED`、`BACKEND MANAGER C IMPLEMENTATION == NOT STARTED`。

---

## 2. 第六轮遗留问题清单（四路独立发现全量汇总）

1. **`[P0-01]` C11 Permit 线性化夸大与初始化/清理边界缺陷（Agent A / C / D）：** 原设计声称普通结构体 `{ owner, active, reserved[7] }` 为“不可复制线性防双还令牌”，在 C11 下不成立（`p2 = p1;` 复制后双重 `end_commit()` 可窃取他线程计数并提前晋升 `POISONED`）；缺失 `= {0}` 零初始化契约、缺失 `out_permit->active != 0` 重入拒绝、缺失 `owner != c` 不清零 `active` 铁律、缺失 `ACTIVE` vs `CLEANUP` `kind` 区分。
2. **`[P0-02.1]` Shutdown Quiescence 谓词不完整且三份文档互相矛盾（Agent A / B / C / D）：** `P1_03_02_PLATFORM_SYNC_DESIGN.md` L184 & L313 仅检查 3 字段（`commits == 0 && in_flight == 0 && zip_gate_waiters == 0`），遗漏 **`active_probe_budget_bytes == 0`** 与 **`zip_gate_busy == 0`**（唯一持锁者 `waiters==0, busy==1` 会触发 UAF！）；`PREREQUISITE_TEST_PLAN.md` `T-SYNC-13J` 写了另一套 3 字段；`TEST_MATRIX.md` 写了 5 字段。
3. **`[P0-02.2]` `trylock` 入口竞态与非原子 `initialized` 竞争（Agent A / B / C）：** `lock_or_poison(m)` 及 Waiter `load_seq(&chan_seq)` 位于 `begin_commit()` 之外（`T-SYNC-13B1` 甚至明文允许无许可持锁）；并发 `Shutdown` 可销毁 `cache_mutex` 并释放宿主内存导致 UB/UAF。且 §1 #2 错误声称 `coord_ctrl` 可单独串行化 `free(c)`。
4. **`[P0-02.3]` `DRAINING -> destroy -> DESTROYED` 无 `FINALIZING` 保护（Agent A / B / D）：** 销毁在 `DRAINING` 态下执行，并发 `latch_poison()` 可在 `pthread_mutex_destroy()` 期间成功将 `(DRAINING, 0)` 改为 `(POISONED, 0)`，违反“`POISONED` 零销毁”。
5. **`[P0-02.4]` 部分原生 `destroy` 失败未定义（Agent B / C / D）：** 未定义 `cache_mutex` 销毁成功而 `zip_gate_mutex` 失败（或相反、或首锁即败）的状态迁移、逐锁生命周期、重复 `Shutdown` 与宿主内存驻留策略。
6. **`[P0-03]` `drain_seq` 触发缺失与 `end_commit` 后重读风险（Agent A / B / D）：** §4.4 Row 12 与 §5.1 遗漏 `zip_gate_busy: 1 -> 0` 触发 `drain_seq`；未明确禁在 `end_commit` CAS 成功后重读 `c->coord_ctrl`。
7. **`[P1]` 跨平台与文档一致性缺陷（Agent A / B / C / D）：**
   - `TryAcquireSRWLockExclusive` 最低版本误写 Windows Vista（实际 **Windows 7+ / Server 2008 R2+**，ARM64 **Windows 10+**）；
   - Win32 `Sleep(slice_ms)` 在低于 tick 分辨率时**可能早醒**，非 `sleeps >= requested`；
   - `publish_gate()` 须按 `ARCX_COORD_GET_STATE(...) == ARCX_COORD_ACTIVE` 判等（非 raw `== 1u`）；
   - `state 6 (0xC0000000u)` 与 `state 7 (0xE0000000u)` 缺高位位模式测试；
   - `Shutdown` 在 `POISONING`/`POISONED` 下误写“滞留 Quarantine”（不应调 `try_quarantine()`）；
   - POSIX `unlock` 失败、`attr_destroy` 诊断（`primary_err` + `attr_cleanup_unconfirmed` 跨 A/B/C）、POSIX.1-2017 Issue 7 `pthread_cond_destroy` 无规范 `EBUSY`、macOS `_DARWIN_C_SOURCE` / `nanosleep` / `sched_yield` 措辞冲突；
   - 未定义符号 `COORD_LOCK_BUSY_TIMEOUT`、§6 `"7"` vs `8`/`9` 函数计数、§4.4 `POISONING`/`QUARANTINED` 列缺失、`cache_mutex.initialized`/`zip_gate_mutex.initialized`/`arcx_plat_sync_diag` 遗漏；
   - 既有待修源码增补：`platform_posix.c:65` (`__ATOMIC_RELEASE`)、`platform_posix.c:131-143` (`clock_gettime` `EIO`)、`platform_win32.c:36` (`-Wcast-qual`)；
   - 测试矩阵缺 `T-SYNC-13J-1..9` 完整子项、缺场景 **`K–O`**、缺 **Windows ARM64 `/std:c11 /volatile:iso`**、macOS/POSIX 未彻底分离、`TEST_MATRIX.md:6` 缺 Win32 `TSAN=NOT_SUPPORTED / NOT_RUN`。

---

## 3. Permit 两种方案的技术对比

| 审查项目 | **方案 A（选定）：严格线程私有栈上 Permit** | 方案 B1（仅 TID，无表） | 方案 B2（无锁固定原子槽位表 + `thread_uid` + 单调代际） |
|---|---|---|---|
| **线程归属** | 调用契约（可选 `#if !defined(NDEBUG)` 存 `tid` 断言） | TID 检查（有复用盲区） | 单调 `uint64_t thread_uid` + 代际强验证 |
| **重复归还** | 同变量双重调用必返 `ERR_INVALID_PERMIT` | 同左 | `CAS(slot, token -> 0)` 强拒绝 |
| **复制令牌 (`p2 = p1`)** | **C11 不可阻止**（靠审查/单 `cleanup:`/Debug 检查） | **仍失败** | **可阻止** |
| **并发访问安全** | 仅线程私有前提下安全 | 同方案 A | 共享原子槽位无竞争 |
| **数据竞争风险** | 跨线程共享 `&p` 为 C11 UB | 同方案 A | 低（需 64 位原子） |
| **跨平台实现** | **POSIX / Win32 MSVC / Clang / ARM64 全一致** | 差（`pthread_t` vs `DWORD`） | 需新增 §2.2 未有的 `64-bit` CAS |
| **额外内存** | **0 堆分配**（16 B 栈上） | 0 堆分配 | 1–4 KiB 固定表，且 `ACTIVE_COMMITS_MAX` 缩至 `N` |
| **实现复杂度** | **最低**（无新锁、无新失败路径） | 低（虚假安全感） | 高（双字原子顺序 + 槽位耗尽错误） |

---

## 4. 最终选定的 Permit 所有权模型

**选定方案 A（严格线程私有栈上 Permit）**，详见 [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md) §4.2：
1. 撤回 C11 “不可复制线性令牌” 表述，如实记录 C11 语言边界；
2. 结构体为 `{ owner, active, kind, reserved[6] }`，增设 `arcx_coord_permit_kind`（`NONE=0` / `ACTIVE=1` / `CLEANUP=2`）区分新写与清理许可；
3. 强制 `ARCX_COORD_COMMIT_PERMIT_INIT` 初始化；`begin_commit()` 遇 `out_permit->active != 0` 直接拒返 `ERR_INVALID_PERMIT` 且不覆盖活令牌，常规失败分支清零 `*out_permit`；
4. `end_commit()` 仅在 `c != NULL && permit != NULL && active == 1 && owner == c` 全部通过后才清零 `permit`（错误 `owner` 绝不清零 `active`）；
5. 可选 `#if !defined(NDEBUG)` 在 `reserved[0..3]` 记录所有者线程 ID；
6. 若未来要求 Release 期物理防 `p2 = p1`，则明确升级至 **方案 B2**（禁选 B1 或带锁登记表）。

---

## 5. *Exactly-Once* 证明

详见 [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md) §4.2 12 路径证明表：
- `begin_commit()` 先检状态（`UNINIT`/`DESTROYED`/`FINALIZING` -> `POISONING`/`POISONED` -> `QUARANTINED` -> `DRAINING && !allow_draining`），再检 `cnt == ACTIVE_COMMITS_MAX (0x1FFFFFFFu)` 防进位污染状态位，最后强 `cas_seq` 增 `1` 并置 `active = 1`。
- `end_commit()` 验证有效归属后单次清零 `active = 0`，随后在强 `cas_seq` 循环中先检 `cnt == 0` / 非法态（触发 `ERR_UNDERFLOW` + `latch_poison()`），再将 `(st, cnt)` 减 `1`（若 `st == POISONING && cnt == 1` 原子晋升 `(POISONED, 0)`）；`*out_post_state` 仅取自局部 `next_st`。
- **异常线程退出 / 漏调 `end_commit`：** fail-closed——`DRAINING` 等待 `5000 ms` 后转 `QUARANTINED (5)`（`0` 销毁）；`POISONING` 永久停驻（Shutdown 不调 `try_quarantine()`、`0` 销毁、返 `ARCX_ERR_INTERNAL`）。
- 全部 **12 条常规/异常退出路径**（含 POSIX 非 `EBUSY` trylock 错与时钟错）强制经单一 `cleanup:` 标签收尾。

---

## 6. Shutdown 最终销毁谓词

**唯一 5 字段独立 Quiescence 谓词（已同步全仓）：**
```text
coord_ctrl == (DRAINING, 0)         [Step 0: 先验单调前置门]
  && in_flight == 0                 [Step 1: cache_mutex 内独立检查]
  && active_probe_budget_bytes == 0 [Step 1: cache_mutex 内独立检查，绝不由 in_flight 推导]
  && zip_gate_busy == 0             [Step 2: zip_gate_mutex 内独立检查，绝不由 waiters 推导]
  && zip_gate_waiters == 0          [Step 2: zip_gate_mutex 内独立检查]
  -> CAS((DRAINING, 0) -> (FINALIZING, 0)) [Step 3: 独占销毁切换]
```
`in_flight == 0` 不蕴含 `budget == 0`；`zip_gate_waiters == 0` 不蕴含 `zip_gate_busy == 0`。

---

## 7. API 入口竞争的解决方案

采用 **分层混合方案（内部 Option B1 + `ARCX_COORD_FINALIZING = 7u` + 外部 Option A）**：
- **内部（Option B1 + `FINALIZING = 7u`）：** 每一处触及 `cache_mutex`、`zip_gate_mutex`、`initialized` 与 `notify_seq` 的路径（含 Waiter `load_seq(&chan_seq)`）都严格处于 `begin_commit()..end_commit()` 内（Waiter 在 `wait_slice_ms` 前释放 `permit`），且原生 `destroy()` 只能在唯一赢取 `CAS((DRAINING, 0) -> (FINALIZING, 0))` 后执行（`FINALIZING` 拒绝一切新许可与 `latch_poison()` 覆写）。
- **外部（Option A）：** 宿主内存 `free(c)` 与 `DESTROYED -> UNINIT` 重初始化**仍强制要求调用方完成外部 join / 生命周期串行化**。

---

## 8. 原生同步对象的销毁顺序

`ACTIVE -> DRAINING -> Step 0 见 (DRAINING, 0) -> Step 1 检 cache_mutex 两字段 -> Step 2 检 zip_gate_mutex 两字段 -> Step 3 CAS((DRAINING,0)->(FINALIZING,0)) -> Step 4 固定顺序销毁（先 cache_mutex，后 zip_gate_mutex，遇错即停）-> 全部成功 CAS((FINALIZING,0)->(DESTROYED,0))`。
任一步遭遇 `POISONING`/`POISONED` 立即停手（**不调 `try_quarantine()`**、`0` 销毁、返 `ARCX_ERR_INTERNAL`）；超时/时钟错/睡眠错/Trylock 错在 `DRAINING` 下调 `try_quarantine()`（不覆写并发 `POISONING`/`POISONED`/`FINALIZING`）。并发重复 `Shutdown` 收 `ERR_DRAINING` 严禁参与销毁。

---

## 9. 部分销毁失败的处理方式

- **遇错即停 + 逐锁状态追踪：** 维护 `ARCX_MUTEX_LIFE_{LIVE=0, DESTROYED=1, DESTROY_FAILED=2}` 与诊断槽（`quarantine_reason = PARTIAL_DESTROY_FAILED`、`rc_cache_destroy`、`rc_zip_destroy`）。
  - 首锁 `cache_mutex` 失败：`cache = DESTROY_FAILED (initialized=1)`，`zip = LIVE (initialized=1，未尝试)`。
  - **Order 1**（`cache == 0`, `zip != 0`）：`cache = DESTROYED (initialized=0，永不再碰)`，`zip = DESTROY_FAILED (initialized=1，原样保留)`。
  - **Order 2**（reverse hook：`zip == 0`, `cache != 0`）：对称处理。
- **状态迁移与禁令：** 调 `finish_finalize(c, 0)` 转 **`QUARANTINED (5)`**；**绝不**置 `DESTROYED`、**绝不**重 `init` 已销毁锁、**绝不**释放宿主内存；后续重复 `Shutdown()` 幂等返粘滞错且调 `destroy()` **`0` 次**；错误码：`EBUSY -> ARCX_ERR_BUSY`，其余 `-> ARCX_ERR_INTERNAL`。

---

## 10. POSIX / Windows 差异审查结果

| 维度 | POSIX / Linux / FreeBSD | macOS (`__APPLE__`, `OPEN-03`) | Windows 7+ (x64) / Win 10+ (ARM64) |
|---|---|---|---|
| **Mutex / Trylock** | `pthread_mutex_trylock` 直接返 `rc`（不设 `errno`）；`EBUSY` 探测为可选 QoI | 同 POSIX | `TryAcquireSRWLockExclusive` **最低 Windows 7 / Server 2008 R2 (`_WIN32_WINNT >= 0x0601`)**，返 `BOOLEAN` 不设 `LastError` |
| **原生销毁语义** | `pthread_mutex_destroy` 可能返 `EBUSY`；Issue 7 `pthread_cond_destroy` 已移除规范 `EBUSY` | 同 POSIX | **无 `DestroySRWLock` / 无 `EBUSY`**；`destroy==0` 仅证前置校验通过；禁 `memset`/`ZeroMemory`/`RtlZeroMemory`/`SecureZeroMemory`/`RtlSecureZeroMemory` |
| **`unlock` 失败** | `rc!=0` -> `errno=saved_rc`, 返 `-1`, 不重试, Coordinator `latch_poison` | 同 POSIX | `ReleaseSRWLockExclusive` 返 `void`（误用为 UB） |
| **休眠切片** | `clock_nanosleep(CLOCK_MONOTONIC)` 至少睡请求时长（除 `EINTR`），直接返 `rc` | 无 `clock_nanosleep` & `pthread_condattr_setclock`；需 `_DARWIN_C_SOURCE`；`nanosleep` / `mach_wait_until` / `pthread_cond_timedwait_relative_np` | `Sleep(slice_ms)` 低于 tick (~`15.625 ms`) **可早醒或迟醒**；成功路径须 `SetLastError(0)`；必须按 `QPC` 判超 |
| **原子内存序** | C11 `_Atomic` (`ISO/IEC 9899:2011`) | 同 C11 | `Interlocked*` 全屏障 + `memcpy` 位转；**ARM64 强制独立 `/std:c11 /volatile:iso` 核验** |

---

## 11. 四路独立审查意见及分歧

| Subagent 角色 | Conversation ID | 对 `1c9bf13` 裁定 | 核心意见 |
|---|---|---|---|
| **Agent A**（C11 原子与内存模型） | `e6442619-1d37-48b7-8fca-f00322c2589d` | **`REJECTED`** | 发现 Permit 虚假 move-only 宣称与 `p2=p1` 偷计数、缺少 `FINALIZING (7u)` 致 `POISONED` 覆写已销毁锁、谓词缺 `budget`/`zip_gate_busy`、缺 `drain_seq` 触发与 `publish_gate` 掩码错误。推荐 Option A（备选 Option B2）+ Option B1 + `FINALIZING` + Option A。 |
| **Agent B**（POSIX 同步原语） | `19660efd-47a8-4fe5-a235-22a8227cbf3f` | **`REJECTED`** | 发现 `trylock` vs `destroy` POSIX UB/UAF、部分原生 `destroy` 失败未定义、排空谓词缺 `budget`/`zip_gate_busy`、`attr_destroy` 诊断与 `unlock` 失败契约缺漏、POSIX.1-2017 Issue 7 `EBUSY` 与 macOS `_DARWIN_C_SOURCE` 缺漏。 |
| **Agent C**（Windows 同步原语） | `a43634e6-4324-465d-b408-d559c9161549` | **`REJECTED`** | 发现 `SRWLOCK` 入口 UAF + `DESTROYED (6)` 宿主释放缺外部 join、`TryAcquireSRWLockExclusive` 最低版本误写 Vista、Win32 无 `EBUSY` 不对称、`Sleep` 早醒、`state 6/7` 缺测试、ARM64 `/volatile:iso` 与 `platform_win32.c:36` `-Wcast-qual`。 |
| **Agent D**（状态机与测试矩阵） | `3ecae845-b12e-4de5-8142-9e47e55770d3` | **`REJECTED`** | 发现三份文档 3 套不同谓词、`T-SYNC-13J` 缺子项与场景 `K–O` 全缺、`13A` 暂停点不足、未定义 `COORD_LOCK_BUSY_TIMEOUT`、§6 `"7"` 计数矛盾、§4.4 `POISONING`/`QUARANTINED` 不一致及缺 `initialized`/TLS 诊断、缺 Windows ARM64 与 macOS 测试分离。 |

**分歧记录（未忽略任何少数意见）：**
1. **部分销毁失败返回码：** Agent B 建议统一返回 `ARCX_ERR_INTERNAL`（因已排空仍销毁失败属 teardown 不变量异常）；Agent C 建议 `EBUSY -> ARCX_ERR_BUSY`、其余 `-> ARCX_ERR_INTERNAL`。**本修订采纳 Agent C 细粒度映射**，同时在诊断槽保留原始 `rc_cache`/`rc_zip` 与 `PARTIAL_DESTROY_FAILED` 原因码供审计。
2. **Release 期 Permit 复制防护：** 四路均优先推荐 **方案 A**；Agent A 单独保留 **Option B2**（固定大小无锁原子槽位表）作为高安全等级要求下的可切换方案，已如实记录于 §3 与主设计 §4.2。

---

## 12. 新增测试编号与预期结果（全部保持 `PLANNED`，零虚假 `PASS`）

详见 [`P1_03_02_PREREQUISITE_TEST_PLAN.md`](P1_03_02_PREREQUISITE_TEST_PLAN.md) §2.1（未覆盖既有 `A–I`）：
- **`T-SYNC-13J-1..9`（9 个 Permit 子项）：** 正常获取归还、同线程双还（不共享 `&permit`）、错 Coordinator（`active` 保 `1`）& `NULL`/重入拒、方案 A 复制/Debug TID 约束、`8×50k` 并发 & `kind` 写域、上限 `0x1FFFFFFFu` & `0` 下溢（触发 `latch_poison`）、CAS 竞争与 `POISONING (2->1->0)`、线程异常退出（`DRAINING -> QUARANTINED` / `POISONING` 停驻）、全部 12 退出路径与 Rows 10–12 `end_commit` 后零访问检查。
- **`T-SYNC-13-J`（预算非零）：** `in_flight==0, budget!=0` -> 停在 Step 1、`0` 销毁、超时进 `QUARANTINED`。
- **`T-SYNC-13-K`（ZIP Gate 忙碌）：** `waiters==0, busy==1` -> 停在 Step 2、`0` 销毁；释放必增 `drain_seq`。
- **`T-SYNC-13-L`（Trylock 入口竞争）：** L1 内部 Option B1 持许可暂停 `trylock` 前（零提前销毁）；L2 外部 Option A `free(c)` 须先 join。
- **`T-SYNC-13-M`（`DRAINING` 清理许可竞争）：** `CLEANUP` 执行 `unlock -> inc_seq -> end_commit` 期间 `begin_finalize` 必败。
- **`T-SYNC-13-N`（部分原生 `destroy` 失败）：** 首锁失败遇错即停、Order 1、Order 2 -> 全转 `QUARANTINED`、记录逐锁状态、重复 `Shutdown` 调 `destroy` `0` 次、重 `init` 必拒。
- **`T-SYNC-13-O`（Shutdown vs Poison 4 种序）：** 含即将/已进入 `FINALIZING` 时并发 `latch_poison()` -> 绝不将已销毁锁覆写为 `POISONED`。
- **同步强化：** `T-SYNC-01` (`#if !defined(__APPLE__)`)、`T-SYNC-02` (POSIX-only 错误注入)、`T-SYNC-03`/`08` (`EBUSY` QoI)、`T-SYNC-10` (Win32 `GetSystemTimeAdjustment` 与 ARM64 说明)、`T-SYNC-11` (GCC/Clang TSan 范围 + ARM64 + `23.1.7`)、`T-SYNC-12` (state `4..7`, `offsetof`, ARM64 `/std:c11 /volatile:iso`, `-Wcast-qual`, 额外静态扫描)、`T-SYNC-14` (A/B/C/D `primary_err` & `attr_cleanup_unconfirmed`)。

---

## 13. 未解决风险

1. **Permit 方案 A 语言级限制：** C11 Release 下无法物理阻止内部编码误写 `p2 = p1;`，须靠评审、单一 `cleanup:` 标签及 Debug TID 断言防呆。
2. **宿主指针释放外部责任（Option A）：** 若未来上层调用方违反外部 join 契约并发调 `free(c)`，任何对象内原子计数均无法防 UAF。
3. **既有待修源码缺陷（本轮严禁改动）：** `platform_posix.c:63,65,131-143`、`platform_win32.c:36,75-112` 及 `cmake/ArcxCompilerWarnings.cmake` `-Wcast-qual`。
4. **跨平台开放项：** `OPEN-01`（locale）、`OPEN-02`（`0.1` 禁多 Context 并发用户 ZIP 头部）、`OPEN-03`（macOS APFS / `.dylib` / Darwin API 延期）、`OPEN-04`（商标与安全渠道）、`OPEN-P103-02`（Windows CNG AES 运行时待测）、`bzip2 1.0.8` 官方 `SHA-256` 仍 `UNRESOLVED`。

---

## 14. 是否满足进入 Platform Sync 编码阶段的条件

- **对基线 `1c9bf13`（第六轮）：** **`REJECTED`**（4/4 独立审查一致驳回，不可直接编码）。
- **对本轮修订稿（第七轮）：** **`APPROVED WITH CONDITIONS`**
  - **条件 1：** 由外部独立审查方复核本轮提交相对于 `1c9bf13` 的全部修订并正式签署放行；
  - **条件 2：** 放行后仅允许先实施 `platform/`（同步修复 §13 #3 所列既有源码/CMake 缺陷，并纳入 7.1 复审补充的 `platform_posix.c:52`）与 `T-CTX-01`–`12` / `T-SYNC-01`–`14` 内部单元测试（含 Linux GCC 16.2.1 / Clang 23.1.7、ASan+UBSan、零 suppression TSan、Windows MSVC/Clang x64 与 ARM64 `/std:c11 /volatile:iso`）；
  - **条件 3（严格隔离）：** **Backend Manager 公共 API 审批仍为 `PENDING_APPROVAL`（`ARCX_API_FROZEN == 0`、`30/30` 符号），严禁同步开启 `include/arcx/capability.h`、`src/libarcx/backend/` 或 `src/libarcx/capability/` 编码！**

---

## 15. 对应文件修改清单及 SHA256 校验结果

本轮共修改 **14** 份既有文档 + 新增 **`P1_03_02_ROUND7_FINAL_REVIEW.md`**（合计 **15** 个文件变更，**`0` 个 `.c`/`.h` 文件变更**），受控文件数 **`482 -> 483`**，`SHA256SUMS.txt` 条目数 **`483 -> 484`**：
1. `P1_03_02_ROUND7_FINAL_REVIEW.md`（**新增**）
2. `P1_03_02_PLATFORM_SYNC_DESIGN.md`
3. `P1_03_02_PREREQUISITE_TEST_PLAN.md`
4. `P1_03_02_PREREQUISITE_REVIEW.md`
5. `P1_03_02_PRE_REVIEW_PACKAGE.md`
6. `P1_03_02_API_APPROVAL.md`
7. `P1_03_BACKEND_MANAGER_DESIGN.md`
8. `docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md`
9. `docs/decisions/ADR-0012-backend-manager.md`
10. `tests/phase1/p1_03_design/DECISION_LOG.md`
11. `tests/phase1/p1_03_design/TEST_MATRIX.md`
12. `docs/PROJECT_STATUS.md`
13. `docs/ROADMAP.md`
14. `MANIFEST.md` & `SHA256SUMS.txt`（重算校验，提交前执行 `sha256sum -c SHA256SUMS.txt --quiet` 全量通过）
