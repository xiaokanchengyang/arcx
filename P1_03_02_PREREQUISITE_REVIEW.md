# ARCX `P1-03-02` 前置审查汇总与开工条件评估报告（第五轮审查修订版）

- **工作分支：** `phase1-p1-03-02-prerequisites`（`85a4a29` [`50288453403`](https://github.com/xiaokanchengyang/arcx/actions/runs/50288453403) -> `0379717` [`50417606260`](https://github.com/xiaokanchengyang/arcx/actions/runs/50417606260) -> `15e1231` [`50429028924`](https://github.com/xiaokanchengyang/arcx/actions/runs/50429028924) -> `5f0d230` [`50431254714`](https://github.com/xiaokanchengyang/arcx/actions/runs/50431254714) 均 `8/8 PASS`；**本轮针对第五轮独立审查指出的两项 P0 竞态与两项 P1 契约完成重构修订，当前仍严格等待独立审查批准，未宣布已获准实现**）
- **公共 ABI 门禁实态：** `ARCX_API_FROZEN == 0`、导出符号 **30/30**、零 `include/arcx/capability.h`、零 `src/libarcx/backend/`、零 `src/libarcx/capability/`、零 `.c`/`.h` 源码改动、已验收 `P1-05` JSON Writer 零改动

---

## 1. 第五轮审查修订要点与闭环依据（P0-01 / P0-02 / P1-03 / P1-04）

| 审查条目 | 第四轮遗留缺陷 | 第五轮重构方案与验证依据 |
|---|---|---|
| **P0-01：Poisoned 与共享缓存提交线性化协议** | `latch_poison` 不拿 `cache_mutex`，Thread A 持有 `cache_mutex` 先检 `ACTIVE` 后暂停写缓存仍可写入 `POISONED` 态 | [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md) §4.2–§4.4：设计 **32-bit Packed Atomic Control Word `coord_ctrl`（`[state:3 \| active_commits:29]`）** + `begin_commit` / `end_commit` / `latch_poison` / `publish_gate` 四步全序协议；引入中间态 **`POISONING`**，阻断一切新准入同时确保所有先已准入写的最后 1 个 `end_commit()` 方晋升 **`(POISONED, 0)`**；报告交付与 `end_commit` 共用同一全序门禁；逐一推演 5 大并发交错。 |
| **P0-02：废弃 Coordinator 条件变量等待路径** | `pthread_cond_timedwait` 与 Win32 `SleepConditionVariableSRW` 超时返回前必重取原 Mutex，故障锁不释放会导致兄弟线程永久卡死于 OS wait 内部 | [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md) §1.2, §5, §6：**Coordinator 全路径（Single-Flight / BudgetPool / ZIP Gate / Shutdown）彻底废弃 `probe_cond` / `zip_gate_cond` / `cond_timedwait`**；全面对比方案 A（Event/Pipe）/ 方案 B（原子代际 `notify_seq` + 单调切片休眠 `wait_slice_ms <= 5 ms` + `lock_or_poison`）/ 方案 C（`futex`/`WaitOnAddress`），**选定方案 B** 并彻底消除无锁重取挂死、FD/HANDLE 泄漏与丢失唤醒风险；原 `arcx_plat_cond_*` 降级保留为非 Coordinator 低阶原语（并在 `T-SYNC-13G` 正面验证其超时重取竞态）。 |
| **P1-03：内存序与 `trylock`/Shutdown 退出契约** | `store_seq_cst` 与 `load_acquire` 混用脱离全局全序 `S`；`1 ms` 未与总等待上限区分；`opt_ctx == NULL` Shutdown 边界不明 | [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md) §4.3 & §4.5：`coord_ctrl` 读写全数统一 `memory_order_seq_cst` / Win32 `InterlockedCompareExchange`；明确 **`1 ms` 仅是单轮退避** vs **`ARCX_COORD_LOCK_MAX_WAIT_MS = 5000 ms` 整体上限**；明确 `opt_ctx == NULL` Shutdown 遇 `POISONED` 进 Quarantine（`ARCX_ERR_INTERNAL`）或健康 `BUSY` 达 `5000 ms` 转 **`ARCX_COORD_QUARANTINED`（`ARCX_ERR_BUSY`，绝不调 `pthread_*_destroy`）**。 |
| **P1-04：POSIX `attr_destroy` 双重失败措辞校正** | 未明确区分 IEEE Std 1003.1-2017 明文约定与 ARCX 自选隔离策略 | [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md) §3.1：明确 IEEE Std 1003.1-2017 **未规定** `pthread_*attr_destroy` 失败后的属性资源完整释放与再销毁安全性；保留第三轮 `*_init == 0` 后回滚表，并对前置双重失败将“隔离废弃、禁二次 `destroy`、保 `obj->initialized == 0`、存主错误与次级诊断并披露潜在未回收风险”定性为 **ARCX 自选防御策略**。 |
| **全库交叉引用同步** | 架构/决策/测试文档仍引用 `probe_cond`/`zip_gate_cond`/`cond_timedwait` | 同步清除并对齐 [`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md)、[`BACKEND_MANAGER_ARCHITECTURE.md`](docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md)、[`P1_03_BACKEND_MANAGER_DESIGN.md`](P1_03_BACKEND_MANAGER_DESIGN.md)、[`ADR-0012-backend-manager.md`](docs/decisions/ADR-0012-backend-manager.md)、[`DECISION_LOG.md`](tests/phase1/p1_03_design/DECISION_LOG.md)、[`TEST_MATRIX.md`](tests/phase1/p1_03_design/TEST_MATRIX.md)、[`P1_03_02_PRE_REVIEW_PACKAGE.md`](P1_03_02_PRE_REVIEW_PACKAGE.md) 中的全部矛盾表述，`T-SYNC-13` 扩充场景 **E / F / G**（全 `PLANNED`）。 |

---

## 2. 尚未解决的问题清单（严禁私自声明通过或开启编码）

1. **`P1-03-02` 公共 API 审批（`PENDING_APPROVAL`）：** 未获正式独立批准前严禁创建 `include/arcx/capability.h`、`src/libarcx/backend/`、`src/libarcx/capability/` 或修改 30 导出白名单 / `ARCX_API_FROZEN`。
2. **内部同步原语设计与实现审查仍待确认：** 第五轮重大并发模型重构已完成文档修订，尚未通过独立审查确认，`PLATFORM SYNC C IMPLEMENTATION = NOT STARTED`，全部 `T-CTX-01`–`12`、`T-SYNC-01`–`14`、`T-BM-01`–`15` 保持 **`PLANNED`**。
3. **既有 `Context` 待落实小项（`CTX-C2`）：** [`platform_posix.c:63`](src/libarcx/platform/platform_posix.c#L63) `arcx_plat_atomic_flag_clear_seq` 对齐 `memory_order_seq_cst`、时钟读取前重置 TLS 错误及边界用例待获批编码后一并落实。
4. **`P1-02A` 遗留复评项（`TO_REVIEW`）：** `arcx_context_check_checkpoint()` 与 `arcx_context_monotonic_now_ns()` 维持 `UNFROZEN / TO_REVIEW`。
5. **既有 `OPEN-01`–`OPEN-04` & `OPEN-P103-02`–`05`：** 状态原样保持不变。

---

## 3. 两项独立开工判断

- **判断 A — 是否允许进入 Platform Sync Primitive 实现阶段？**
  **`待独立审查确认后方可准许（CONDITIONED READY FOR INDEPENDENT REVIEW — 本轮不自行宣布获准）`**。在独立技术审查正式确认本轮 `coord_ctrl` 原子提交协议与无互斥等待替代方案前，严禁启动任何 `.c`/`.h` 编码。
- **判断 B — 是否允许进入 Backend Manager 正式实现阶段？**
  **`否 — 严禁提前开工（NO — NOT AUTHORIZED）`**。[`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md) 仍为 **`PENDING_APPROVAL`**，且内部同步原语及跨平台验证尚未启动。
