# ARCX 第七轮 7.2 任务：`QUARANTINED` 生命周期语义与 Coordinator Reset 事务性终审报告

> **核心裁定区分（严格保留四路原始分歧，绝不冒充外部最终批准）：**
> - **对固定基线 `e9541992c2c0f935588e6f55b5a7a20fbf156ea6` 的四路独立预审裁定：**
>   - **Agent A**（C11 / Coordinator 状态机）：**`REJECTED`**（`A-01` P0、`A-02` P0、`A-03..A-05` P1、`A-06` P2）
>   - **Agent B**（POSIX 同步原语）：**`REJECTED`**（`P0-1` Reset R1–R6 UB/`UNINIT`、`P1-1..P1-4`、`P2`）
>   - **Agent C**（Windows 同步原语）：**`APPROVED WITH CONDITIONS`**（`C-1` P1 Reset R1–R6 + Win32 mock/OS、`C-2..C-5` P2）
>   - **Agent D**（并发测试与故障注入）：**`REJECTED`**（`P0-1` Reset 契约、`P0-2` `QUARANTINED` 矛盾、`P1-1..P1-5`、`P2`）
> - **本轮最小范围修订完成后最终结论：** **`APPROVED WITH CONDITIONS`**（**绝不**输出 `APPROVED FOR IMPLEMENTATION`；须待外部独立复核通过后方可进入 `Platform Sync 8.1` 编码阶段；`Backend Manager` 公共 API 仍独立处于 **`PENDING_APPROVAL`**。）

---

## 1. 固定审查基线 SHA

- **仓库：** `xiaokanchengyang/arcx`
- **分支：** `phase1-p1-03-02-prerequisites`
- **固定审查基线（7.1）：** `e9541992c2c0f935588e6f55b5a7a20fbf156ea6`（前一基线 `3442f1f104d5441ad18b96d59e6a68610fd8eea9`）
- **硬门禁实态：** `ARCX_API_FROZEN = 0`、`EXPORT SYMBOLS = 30/30`、`API APPROVAL = PENDING_APPROVAL`、`PLATFORM SYNC C IMPLEMENTATION = NOT STARTED`、`BACKEND MANAGER C IMPLEMENTATION = NOT STARTED`、3-bit 状态编码 `0..7` **未修改**、全部测试维持 **`PLANNED`**、零 `.c`/`.h` 修改。

---

## 2. 7.1 的原始两个遗留问题

1. **`P0-01`：`QUARANTINED` 立即原子生效 vs “禁止一切已有 Permit 继续修改 Rows 1–7 / 递增 Rows 10–12” 的逻辑矛盾**（基线 `e954199` 中 §4.1:230 与 §4.4 Rows 1–7/10–12 无条件禁写，却允许 `(DRAINING, c>0) -> (QUARANTINED, c>0)`）。
2. **`P0-04`：`arcx_coord_reset_after_external_join()` 缺失两把 Mutex 的事务性初始化/回滚与失败状态语义**（基线 `e954199` 中 §4.2:382-385 误写“失败保持 `UNINIT`”且先置 `life = LIVE`，会导致 R2/R4 允许 `init_activate()` 用未初始化锁进入 `ACTIVE`、R3/R5/R6 吞没未确认存活锁而不转 `QUARANTINED`）。

---

## 3. `QUARANTINED` 两种方案的完整对照

| 比较项 | **方案 A（选定）：立即 CAS 生效 + 已持锁临界区安全完成** | 方案 B（新增隔离请求标志 + 等待 Permit 归零） |
|---|---|---|
| `QUARANTINED` 生效时机 | `try_quarantine()` 单字 `seq_cst` CAS 线性化点立即生效 | 延迟至最后 Permit 归还（卡死则无限期） |
| 已有 Mutex 持有者行为 | 允许完成当前有界临界区、`unlock`、必要 `inc_seq`、`end_commit` | 期间照常运行，超时仍须强制切隔离（退化为方案 A） |
| 已有 Permit 行为（未持锁） | 随后 `lock_or_poison` 必返 `ERR_QUARANTINED`（`trylock` 并发刚获锁则零写立即 `unlock`），调用 `end_commit` | 须额外检查第二原子标志 |
| 新工作入口 | `begin_commit(0/1)` 立即全拒 `ERR_QUARANTINED` | 须双字联合检查 |
| `in_flight` 清理 | 已持锁者完成删己槽；未持锁者退出（终态滞留零 UAF） | 与方案 A 权衡一致 |
| 预算归还 | 同上（已持锁者完成归还；未持锁者退出） | 同上 |
| `notify_seq` | 仅当已持锁临界区确实修改了受护状态，严守 `unlock -> inc_seq -> end_commit` | 强制隔离后同方案 A |
| `5000 ms` 总时限 | **严格满足** | **无法保证** |
| 卡死线程处理（`Q14`） | **干净 fail-closed：** `(QUARANTINED, c>=1)`，`0` 销毁，`0` 释放 | **永久挂死**，除非回退方案 A |
| `POISONING` 竞争 | 单字 `coord_ctrl` `seq_cst` 全序（无双字分裂） | 双字 `q_req + coord_ctrl` 需定义优先级与回滚 |
| 实现复杂度 | **最低**：保留 3-bit `0..7` 与 `ACTIVE_COMMITS_MAX = 0x1FFFFFFFu` | 高：3-bit 已满，须缩减计数位或增第二原子 |
| 对 TSan / ASan 验证的影响 | 零数据竞争、零 UAF（终态禁销毁/释放/重初始化） | 扩大竞争面且无额外内存安全收益 |

---

## 4. 最终选定方案及完整状态语义

**正式采纳方案 A**（保留 3-bit `0..7`，不混入方案 B）：
1. `try_quarantine()` 成功后，禁止一切新的 `begin_commit(0/1)`、一切新的原生锁获取与新工作；
2. 已取得 Permit 但未持锁者退出归还 `end_commit()`；若 `trylock` 并发刚返回 `ACQUIRED`，`lock_or_poison()` 必因 `!(state == ACTIVE || (state == DRAINING && kind == CLEANUP))` **零写入立即 `unlock`**；
3. 已持有 Mutex 并进入临界区者允许安全完成当前有界临界区，并严守 **`unlock -> 必要的 inc_seq（仅改动了受护状态且 became_zero 在锁内采样）-> end_commit`**，严禁 `end_commit()` 后再访问任何 Coordinator 字段；
4. `QUARANTINED` 为不可逆终态：持续至进程退出，**严禁 `destroy`、`reset`、`free(c)`**。

---

## 5. 已有 Permit 行为矩阵（`Q1`–`Q14`）

| 编号 | 情形 | 继续？ | 新锁？ | 完成当前 CS？ | 改共享状态？ | `inc sf_budget_seq` | `inc zip_gate_seq` | `inc drain_seq` | 必调 `end_commit`？ | `commits` 变化 | 升级隔离？ |
|---|---|---|---|---|---|---|---|---|---|---|---|
| **Q1** | Permit 已取、未 `trylock` | 否 | 否 | N/A | 否 | 否 | 否 | 否 | 是 | `-1` | 否 |
| **Q2** | 处于 `trylock` 退避 | 否 | 否（并发获锁零写即 `unlock`） | N/A | 否 | 否 | 否 | 否 | 是 | `-1` | 否 |
| **Q3** | 已获锁、未开始写 | 可中止或完成有界 CS | 否 | 可选 | 中止则否 | 改了才加 | 改了才加 | 锁内归 0 才加 | 是 | `-1` | 否 |
| **Q4** | 已获锁、写中 | 完成当前有界 CS | 否 | **是** | **是（仅当前 CS）** | 改了才加 | 改了才加 | 锁内归 0 才加 | 是 | `-1` | 否 |
| **Q5** | 已改 `in_flight`、未通知 | 完成收尾 | 否 | 是（需 `unlock`） | 否 | **是** | 否 | 锁内归 0 才加 | 是 | `-1` | 否 |
| **Q6** | 写完、待 `unlock` | 完成收尾 | 否 | **是（`unlock`）** | 否 | 改了才加 | 改了才加 | 锁内归 0 才加 | 是 | `-1` | 否 |
| **Q7** | 已 `unlock`、未 `inc_seq` | 完成 `inc_seq` | 否 | N/A | 仅原子通知 | 改了才加 | 改了才加 | 锁内归 0 才加 | 是 | `-1` | 否 |
| **Q8** | 已 `inc_seq`、未 `end_commit` | 立即 `end_commit` | 否 | N/A | 否 | 否 | 否 | 否 | 是 | `-1` | 否 |
| **Q9** | 归还预算（a未锁 / b已锁） | a否 / b是 | 否 | aN/A / b是 | a否 / b减预算 | a否 / b是 | 否 | b归 0 才加 | 是 | `-1` | 否 |
| **Q10** | 清理己 `in_flight`（a未锁 / b已锁） | a否 / b是 | 否 | aN/A / b是 | a否 / b删己槽 | a否 / b是 | 否 | b归 0 才加 | 是 | `-1` | 否 |
| **Q11** | `zip_gate_busy==1`（a锁内清0 / b锁外L4） | a是 / b中止 | 否 | a是 / bN/A | a清0 / b否 | 否 | a是 / b否 | a锁内 `waiters==0` | a是 / b按持否 | a `-1` / b `-1`或`0` | 否 |
| **Q12** | ZIP waiter 睡于锁外 | 醒后返 `ERR_QUARANTINED` | 否 | N/A | 否 | 否 | 否 | 否 | **否（0 许可）** | `0` | 否 |
| **Q13** | 完工仍持 Permit | 立即 `end_commit` | 否 | N/A | 否 | 否 | 否 | 否 | 是 | `-1` | 否 |
| **Q14** | 线程永久退出/崩溃 | 不可执行 | N/A | N/A | N/A | 否 | 否 | 否 | 漏还 | `0`（常驻 `>=1`） | 否（已终态，`0` 销毁/释放） |

---

## 6. `QUARANTINED` 与 Poison / Shutdown 三方竞争证明

- **场景 A（Quarantine 先赢）：** `try_quarantine` `CAS((2,1)->(5,1))` 胜 -> `latch_poison` 返 `ERR_ALREADY_STATE` -> 重复 `Shutdown` 读 `SHUTDOWN_TIMEOUT` 返 `ARCX_ERR_BUSY`（`0` 销毁）-> `ThA` 完成当前 CS + `unlock` + `inc_seq` + `end_commit` 至 `(QUARANTINED=5, 0) = 0xA0000000u`。`cache`/`zip` 均 `{1, LIVE}` 未锁，宿主内存滞留至进程退出。
- **场景 B（Poison 先赢）：** `latch_poison` `CAS((2,1)->(3,1))` 胜 -> `try_quarantine` 返 `ERR_ALREADY_STATE` -> `Shutdown` **重读 `coord_ctrl` 返 `ARCX_ERR_INTERNAL`**（不返 `BUSY`，`0` 销毁）-> `ThA` 完成收尾并晋升 `(POISONED=4, 0) = 0x80000000u`（唯一线程见 `POISONED`）。`Row 18` 确保非 `QUARANTINED` 时忽略推测写入的 `quarantine_reason`。
- **场景 C（`ThA` 持 `cache_mutex` + `ThB` `Shutdown->Quarantine` + `ThC` ZIP Waiter）：** `ThB` 置 `DRAINING (2,1)` 后超时置 `QUARANTINED (5,1)`；`ThC` 醒后 `begin_commit(0)` 得 `ERR_QUARANTINED`（`0` 锁、`0` `end_commit`；若醒前刚取许可则 `lock_or_poison` 返 `ERR_QUARANTINED` 后归还）；`ThA` 按方案 A 完成 `in_flight=0, budget=0` -> `unlock` -> `inc_seq(sf_budget_seq, drain_seq)` -> `end_commit` 至 `(5,0)`。`0` 销毁，宿主滞留，显式 `join` 后安全。

---

## 7. Reset 事务模型（无需 `RESETTING` 第 4 位）

- **结论：不需要 `RESETTING` 新状态，保持 3-bit `0..7` 编码不变。**
  *证明：* `arcx_coord_reset_after_external_join()` 强制要求外部 **Option A**（全部工作线程、Waiter 与并发 `Shutdown` 均已 `join` 退出），调用期间恰有 **1** 个线程独占 `*c`，无并发观察者能看到中间态；若调用方违反 Option A，新增 `RESETTING` 位也无法防止非原子 `initialized` 或 OS 锁重初始化的 UB。
- **8 态合法性：** 仅精确 **`coord_ctrl == (DESTROYED, 0)`** 且双锁 `initialized == 0` 允许进入；`UNINIT`/`ACTIVE`/`DRAINING`/`FINALIZING -> ERR_NOT_ACTIVE`；`POISONING`/`POISONED -> ERR_POISONED`；`QUARANTINED -> ERR_QUARANTINED`；`c == NULL -> INVALID_ARG`。

---

## 8. 全部 Reset 初始化失败和回滚路径（`R1`–`R7`）

| 路径 | `cache.init` | `zip.init` | 回滚 `cache.destroy` | 最终 `cache` / `zip` | 最终 `coord_ctrl` | 返回码 |
|---|---|---|---|---|---|---|
| **R1** | `0` | `0` | — | `{1, LIVE}` / `{1, LIVE}` | **`(UNINIT, 0)`** | `OK (0)` |
| **R2** | `-1` 干净败 | 不调 | 不调 (`0`) | `{0, DESTROYED}` / `{0, DESTROYED}` | **`(DESTROYED, 0)`**（可重试） | `ERR_RESET_INIT_FAILED (-10)` |
| **R3** | `-2` 存活回滚败 | 不调 | 不调 | `{1, DESTROY_FAILED}` / `{0, DESTROYED}` | **`(QUARANTINED, 0)`**（终态） | `ERR_RESET_QUARANTINED (-11)` |
| **R4** | `0` | `-1` 干净败 | `0`（成功） | `{0, DESTROYED}` / `{0, DESTROYED}` | **`(DESTROYED, 0)`**（可重试） | `ERR_RESET_INIT_FAILED (-10)` |
| **R5** | `0` | `-1` 干净败 | `-1`（失败） | `{1, DESTROY_FAILED}` / `{0, DESTROYED}` | **`(QUARANTINED, 0)`**（终态） | `ERR_RESET_QUARANTINED (-11)` |
| **R6** | `0` | `-2` 存活回滚败 | **Policy 1 单次回滚** | `zip={1,DESTROY_FAILED}`；`cache` 按回滚 `0`/`-1` | **`(QUARANTINED, 0)`**（终态） | `ERR_RESET_QUARANTINED (-11)` |

- **`R7` 诊断字段彻底隔离：** 新增独立持久化结构 **`arcx_coord_reset_diag`**（§4.4 Rows 21–23），分设 `primary_init_error`、`secondary_init_error`、`rollback_destroy_error`，每槽均含 `{mutex_role, rc, domain, os_code, attr_cleanup_unconfirmed}`，绝不覆盖 `rc_cache_destroy`/`rc_zip_destroy`，亦绝不被回滚 `errno=0`/`SetLastError(0)` 抹除！`R3/R5/R6` 置 `quarantine_reason = RESET_REINIT_FAILED (5u)`。

---

## 9. POSIX 错误回滚行为

- `pthread_*` 直接返回正错误号（绝不混同 `errno`）；`attr_destroy` 仅调 `1` 次（Branch D `0` 次），失败保持 `attr_cleanup_unconfirmed = 1`。
- `arcx_plat_mutex_destroy()` 失败时保留 `obj->initialized` 原值不变；`unlock` / `clock_nanosleep` 错误加 `EIO` 兜底；`destroy` 前置校验写 `errno = EINVAL`。
- **§2.2 `ARCX_THREAD_LOCAL` 注释纠偏：** 明确非 MSVC 使用 C11 核心关键字 `_Thread_local`（与 `<threads.h>`/`__STDC_NO_THREADS__` 解耦）。

---

## 10. Windows 对象生命周期行为

- `InitializeSRWLock` 返回 `void` 不可原生失败，重初始化必须调用（严禁 `memset`/`*ZeroMemory`）；无 `DestroySRWLock`、无 OS `EBUSY`。
- **明确区分真实 OS 行为 vs mock 故障：** `R2–R6` 与 `destroy` 失败在 Win32 上仅源自包装层前置校验（`-2` / `ERROR_INVALID_PARAMETER`）或内部故障注入 mock hook（绝不宣称向不存在的 `DestroySRWLock` 注入 OS 错误）。
- Win32 错误兜底使用 `ERROR_INVALID_PARAMETER`（绝不混入 POSIX `EIO`）；`debug_thread_uid` 更正为**进程全局 `_Alignas(8)` 原子 `uint64_t` 生成器（Win32 `InterlockedIncrement64`），每线程缓存在 `ARCX_THREAD_LOCAL`**。

---

## 11. 新增测试编号和实际可执行性（全 `PLANNED`）

于 [`P1_03_02_PREREQUISITE_TEST_PLAN.md`](P1_03_02_PREREQUISITE_TEST_PLAN.md) 新增全部 **15 项**确定性测试（未覆盖任何既有编号，全量 **`PLANNED`**）：
- **`13-SD-Q1..Q6`**（6 项 `QUARANTINED` 方案 A 并发测试，配套新增 `AFTER_LOCK_BEFORE_WRITE`、`AFTER_SHARED_WRITE_BEFORE_UNLOCK`、`BEFORE_END_COMMIT`、`WAITER_SLEEPING_NO_PERMIT`、`BEFORE_WAITER_REACQUIRE_COMMIT`、`BEFORE_TRY_QUARANTINE` 暂停钩子）；
- **`13-SD-R1..R9`**（9 项 `Reset` 事务与诊断测试，**严格单线程 post-join**，零违规并发 `Reset` 数据竞争）；
- 完整定义全部 **8 项故障注入能力**（按 `phase / role / call_ordinal` 选择，拦截底层 libc/OS 调用）与缺失可观测计数器，**LSan 洁净静态存储**、**TSan/ASan/UBSan** 覆盖边界清晰。

---

## 12. 四路独立审查原始结论

| Agent | Conversation ID | 对 `e954199` 裁定 | 原始关键发现 |
|---|---|---|---|
| **Agent A**（C11 / 状态机） | `e107d8d8-3917-45d0-9ee3-44dc4ccac0b5` | **`REJECTED`** | **A-01 (P0)** `QUARANTINED` 矛盾；**A-02 (P0)** `Reset` 失败置 `UNINIT`；**A-03..A-05 (P1)** `try_quarantine` `ERR_ALREADY_STATE`、Step 1/2 `end_commit` & `SLEEP_ERROR`、`lock_or_poison` 获锁复查；**A-06 (P2)**。 |
| **Agent B**（POSIX） | `eb97963d-99f7-4582-a703-2ed70fabeaf8` | **`REJECTED`** | **P0-1** `Reset` R1–R6 UB/`UNINIT` 缺陷；**P1-1..P1-4** `arcx_coord_reset_diag`、`ARCX_THREAD_LOCAL` 注释、`QUARANTINED` `unlock`/`inc_seq`/`lock_or_poison`、Step 1/2 `end_commit` & `TRYLOCK_FAIL`；**P2** 8 项细节（含 §3.1 `4->5` 分支）。 |
| **Agent C**（Windows） | `ac7d9597-735b-4714-b1ba-b687d5c6f588` | **`APPROVED WITH CONDITIONS`** | **C-1 (P1)** `Reset` R1–R6 & Win32 mock/OS 区分；**C-2..C-5 (P2)** `debug_thread_uid` 全局生成器措辞、获锁复查 `QUARANTINED`、MSVC `<17.8` 注释、Win32 `ERROR_INVALID_PARAMETER` 兜底。 |
| **Agent D**（测试/故障注入） | `abd9a730-f720-41b5-9ff3-eac42d2d4ede` | **`REJECTED`** | **P0-1** `Reset` 契约/诊断缺失；**P0-2** `QUARANTINED` 矛盾；**P1-1..P1-5** `quarantine_reason` 时序、缺失暂停点、8 项故障注入选择器、缺失计数器、`Q5` 触发与错误映射；**P2-1..P2-2** LSan/TSan 与交叉链接。 |

*(少数意见与设计选择说明：关于 R6 下已成功初始化的 `cache_mutex`，Agent B 列出 Policy 1 [单次回滚] 与 Policy 2 [遇错即停]，本修订采纳 **Policy 1** 以尽量回收已知空闲锁并由 `13-SD-R6` 双子支验证。)*

---

## 13. P0 / P1 / P2 问题清单与闭环状态

全部 **P0**（`A-01`/`A-02`/`B-P0-1`/`D-P0-1`/`D-P0-2`）与 **P1**（`A-03..05`/`B-P1-1..4`/`C-1`/`D-P1-1..5`）以及关键 **P2**（`C-2..5`、§3.1 `4->5`、`EIO`/`EINVAL`/`ERROR_INVALID_PARAMETER`、链接对齐）均已在本轮文档补丁中闭环修订。**零新增 `P0` 阻断问题。**

---

## 14. 修改文件清单

共更新 **15** 份既有文档 + 新增 **`P1_03_02_ROUND7_2_QUARANTINE_RESET_REVIEW.md`**（合计 **16** 项变更，**`0` 个 `.c`/`.h` 修改**），受控文件 **`484 -> 485`**，`SHA256SUMS.txt` 条目 **`485 -> 486`**：
1. `P1_03_02_ROUND7_2_QUARANTINE_RESET_REVIEW.md`（**新增**）
2. `P1_03_02_PLATFORM_SYNC_DESIGN.md`
3. `P1_03_02_PREREQUISITE_TEST_PLAN.md`
4. `P1_03_02_ROUND7_1_ADVERSARIAL_REVIEW.md`
5. `P1_03_02_ROUND7_FINAL_REVIEW.md`
6. `P1_03_02_PREREQUISITE_REVIEW.md`
7. `P1_03_02_PRE_REVIEW_PACKAGE.md`
8. `P1_03_BACKEND_MANAGER_DESIGN.md`
9. `docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md`
10. `docs/decisions/ADR-0012-backend-manager.md`
11. `tests/phase1/p1_03_design/DECISION_LOG.md`
12. `tests/phase1/p1_03_design/TEST_MATRIX.md`
13. `docs/PROJECT_STATUS.md`、`docs/ROADMAP.md`、`MANIFEST.md`、`SHA256SUMS.txt`（实际以 `git diff --stat` 为准）

---

## 15. SHA256 校验结果

本报告于提交 `7208dac237e1104886669c48e1b1daaa3d6066b6` 时曾记录待补可审计证据；现于 **7.2.1 最小修订**中补齐独立干净克隆的完整 SHA-256 实测输出（含 commit SHA、克隆命令、文件总数、退出码及原始输出），详见 [`P1_03_02_ROUND7_2_1_REVIEW.md`](P1_03_02_ROUND7_2_1_REVIEW.md) §6。

---

## 16. 是否满足进入 7.3 外部正式复核的条件

- **对基线 `e954199`：** `3/4 REJECTED`（Agent A/B/D）+ `1/4 APPROVED WITH CONDITIONS`（Agent C）。
- **本轮最小修订后结论：** **`APPROVED WITH CONDITIONS`**
  - **已满足外部正式复核前置条件：** `QUARANTINED` 方案 A 逻辑自洽、`Q1–Q14` 全覆盖、三方竞争证明完备、`Reset R1–R7` 事务/诊断契约完备、3-bit 状态编码零改动、15 项新增测试具备确定性钩子与断言。
  - **保留条件：** 由外部独立复核确认本轮修订补丁（**严禁将本报告视为 `APPROVED FOR IMPLEMENTATION`**），且通过后仅授权先启动 **`Platform Sync 8.1`**（底层 `platform/` 原语），`Backend Manager` 公共 API 仍独立处于 **`PENDING_APPROVAL`**（`ARCX_API_FROZEN = 0`，`30/30` 导出不变）。
