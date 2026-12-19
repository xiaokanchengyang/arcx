# ARCX `P1-03-02` 前置审查汇总与开工条件评估报告（第四轮审查修订版）

- **工作分支：** `phase1-p1-03-02-prerequisites`（首版 `85a4a29` Run [`50288453403`](https://github.com/xiaokanchengyang/arcx/actions/runs/50288453403) `8/8 PASS` -> 二轮 `0379717` Run [`50417606260`](https://github.com/xiaokanchengyang/arcx/actions/runs/50417606260) `8/8 PASS` -> 三轮 `15e1231` Run [`50429028924`](https://github.com/xiaokanchengyang/arcx/actions/runs/50429028924) `8/8 PASS`；**本轮针对第四轮独立审查指出的 TOCTOU 竞态、Coordinator Wait 全路径及 POSIX `attr_destroy` 双重失败完成修订，当前仍严格等待独立审查批准，未宣布已获准实现**）
- **公共 ABI 门禁实态：** `ARCX_API_FROZEN == 0`、导出符号 **30/30**、零 `include/arcx/capability.h`、零 `src/libarcx/backend/`、零 `src/libarcx/capability/`、零 Mutex/CondVar C 代码实现、已验收 `P1-05` JSON Writer 零改动

---

## 1. 第四轮审查修订要点及闭环依据（P0 & §4 逐项回应）

| 审查问题 | 第三轮遗留缺陷 / 竞态风险 | 第四轮最终修订方案与验证依据 |
|---|---|---|
| **1. `POISONED` 与 `mutex_lock` TOCTOU 竞态（P0）** | 先 `atomic_load(coord_state) == ACTIVE` 再调普通阻塞式 `arcx_plat_mutex_lock()`，线程暂停期间若他线程置 `POISONED` 且持故障锁不 `unlock()`，恢复线程将永久死等 | [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md) §4.1–§4.3：**Coordinator 全路径废除普通阻塞式 `mutex_lock`**，统一使用 **`arcx_coord_mutex_lock_or_poison()`**：`load_acquire` -> 非阻塞 **`arcx_plat_mutex_trylock()`**（POSIX `pthread_mutex_trylock` / Win32 `TryAcquireSRWLockExclusive`）-> **获锁后强制二次检查 `coord_state`**（若已 `POISONED` 因自身刚获锁确定持有故安全 `unlock()` 退错）-> `BUSY` 时先重查 `POISONED` 再有界 `yield`/`<= 1 ms` 退避。给出完整线性化证明（交错 1–4）及 `T_poison` 前后临界区/全局缓存提交硬门禁。 |
| **2. Coordinator 全 Wait 路径审计与 `Shutdown` 调整（P0）** | 对 `Shutdown / Teardown` 与内部等待曾保留 `arcx_plat_cond_wait()` 空间；若他线程发生 `POISONED` 且无法安全 `signal`/`broadcast`，无超时等待可致永久挂起 | [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md) §4.4：逐一审计 `cache_mutex`、`probe_cond`、`zip_gate_mutex`、`zip_gate_cond`、Single-Flight、BudgetPool、ZIP Gate 与 **`Shutdown / Teardown`**：**100% 禁止任何 Coordinator 执行期与排空期路径调用无超时 `arcx_plat_cond_wait()`**；`Shutdown (ACTIVE -> DRAINING)` 改用 `lock_or_poison` + `cond_timedwait_ms(..., 5u)` 循环，确保所有退出路径无需 `signal` 即可在有限时间内发现 `POISONED`。 |
| **3. 扩充 `T-SYNC-13` 确定性并发故障注入矩阵** | 原 `T-SYNC-13` 缺少 TOCTOU 暂停恢复交错、临界区竞态与无超时审计覆盖 | [`P1_03_02_PREREQUISITE_TEST_PLAN.md`](P1_03_02_PREREQUISITE_TEST_PLAN.md) `T-SYNC-13`（仍 `PLANNED`）：使用确定性原子条件钩子（**禁用 `pthread_barrier_t`**）覆盖 **场景 A（入口锁竞态）**、**场景 B（L4 提交前后竞态 `B1`/`B2`）**、**场景 C（`trylock == ACQUIRED` 与 `POISONED` 并发 vs `NATIVE -2` `INDETERMINATE`）** 与 **场景 D（全 4 等待路径 + `DRAINING` 有限退出审计）**。 |
| **4. POSIX `attr_destroy` 双重失败处理补充审计** | 原文在 `settype`/`setclock`/`*_init` 主失败后的清理分支仅使用 `(void)pthread_*attr_destroy(&attr)`，未分析 `attr_destroy` 自身失败时的属性状态与资源风险 | [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md) §3.1 & `T-SYNC-14` 分支 C：完整保留 `*_init == 0` 成功后 `attr_destroy != 0` 的第三轮回滚机制（`-1` 清 `0` vs `-2` 保 `1`）；针对主失败后 `attr_destroy` 亦失败的**双重失败**，依据 POSIX.1-2017 将 `attr` 标为状态不确定/不可复用、禁二次销毁防 UB、保持 `obj->initialized == 0`、保留 `saved_primary_rc` 返 `-1` 并通过次级错误诊断通道如实上报属性潜在滞留（绝不静默伪称“100% 完全清理”）。 |

*(注：前序第二轮与第三轮确认的 12+2 `pthread_*` `errno` 写回、Unlock 硬前置条件、`[0..60000]` Timed Wait、Win32 原生存储及无 `memset` 销毁、`arcx_context_get_limits()` 不透明访问、`clear_seq -> seq_cst` 对齐与非实时延迟声明全部保留一致。)*

---

## 2. `P1-03-02` API 与设计一致性复核汇总

经逐文件核对 [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md)、[`P1_03_02_PREREQUISITE_TEST_PLAN.md`](P1_03_02_PREREQUISITE_TEST_PLAN.md)、[`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md)、[`BACKEND_MANAGER_ARCHITECTURE.md`](docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md)、[`DECISION_LOG.md`](tests/phase1/p1_03_design/DECISION_LOG.md) 与 [`TEST_MATRIX.md`](tests/phase1/p1_03_design/TEST_MATRIX.md)：
- 8 函数原型、`48B / 56B / 80B` ABI 布局、9 语义枚举、`D-BM-20`–`D-BM-21`、双层缓存提交及 **`T-BM-01`–`T-BM-15`（全 `PLANNED`）**与 **`T-CTX-01`–`12` / `T-SYNC-01`–`14`（全 `PLANNED`）**全部闭环一致；
- [P1_03_02_API_APPROVAL.md](P1_03_02_API_APPROVAL.md) §1.2 与 §5.2 已同步 `arcx_coord_mutex_lock_or_poison()`（`trylock` + 状态重检 + 有界退避）、L4 后缓存提交前/中 `coord_state` 线性化屏障，以及 `Coordinator` 禁用 `arcx_plat_cond_wait()` 规范。

---

## 3. 尚未解决的问题清单（严禁私自声明通过或开启编码）

1. **`P1-03-02` 公共 API 审批（`PENDING_APPROVAL`）：** 未获正式独立批准前严禁创建 `include/arcx/capability.h`、`src/libarcx/backend/`、`src/libarcx/capability/` 或修改 30 导出白名单 / `ARCX_API_FROZEN`。
2. **内部同步原语设计与实现审查仍待确认：** 本轮第四轮修订针对 TOCTOU 竞态与 Wait 全路径审计完成文档修订；在独立审查明确批准前，`PLATFORM SYNC C IMPLEMENTATION = NOT STARTED`，且 `T-CTX-01`–`12`、`T-SYNC-01`–`14`、`T-BM-01`–`15` 全部保持 **`PLANNED`**（绝不标 `PASS`）。
3. **既有 `Context` 待落实小项（`CTX-C2`）：** [`platform_posix.c:63`](src/libarcx/platform/platform_posix.c#L63) `arcx_plat_atomic_flag_clear_seq` 对齐 `memory_order_seq_cst`、时钟读取前重置 TLS `errno`/`SetLastError`、`-1 ns` & Cancel+Deadline 并存用例待随同步层获批编码一并落地。
4. **`P1-02A` 遗留复评项（`TO_REVIEW`）：** `arcx_context_check_checkpoint()` 与 `arcx_context_monotonic_now_ns()` 维持 `UNFROZEN / TO_REVIEW`。
5. **既有 `OPEN-01`–`OPEN-04` & `OPEN-P103-02`–`05`：**
   - `OPEN-01` (`PARTIAL`：缺 `en_US.UTF-8` locale)；
   - `OPEN-02` (`PARTIAL / TO_VALIDATE`：`0.1` 严禁多 Context 并发用户态 ZIP 头部读写，禁 TSan suppression)；
   - `OPEN-03` (`DEFERRED`：macOS `APFS`/`.dylib`)；
   - `OPEN-04` (`NOT_TESTED / PLANNED`：商标/安全响应渠道)；
   - `OPEN-P103-02` (`BUILD_VERIFIED / RUNTIME TO_VALIDATE`：WinZip AES 运行时解密待 `T-BM-03`/`06d`)；`bzip2 1.0.8` 官方 `SHA-256 = UNRESOLVED`（用 `SHA-512`）；
   - `OPEN-P103-03`–`05` (`TO_VALIDATE`：L4 耗时、`T-BM-13` 零 suppression TSan、指纹热失效待 `P1-03-02` 编码实测)。

---

## 4. 两项独立开工判断

- **判断 A — 是否允许进入 Platform Sync Primitive 实现阶段？**
  **`待独立审查确认后方可准许（CONDITIONED READY FOR INDEPENDENT REVIEW — 本轮不自行宣布获准）`**。本次已完成 `arcx_coord_mutex_lock_or_poison()` Poison-aware 锁原语、全 Wait 路径禁用 `cond_wait` 审计及 POSIX `attr_destroy` 双重失败隔离；在独立技术审查正式确认本轮修订前，不得启动任何 `.c`/`.h` 编码。
- **判断 B — 是否允许进入 Backend Manager 正式实现阶段？**
  **`否 — 严禁提前开工（NO — NOT AUTHORIZED）`**。[`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md) 仍为 **`PENDING_APPROVAL`**，且内部 Platform Sync 原语及其 POSIX+Windows+TSan 前置验证尚未完成。
