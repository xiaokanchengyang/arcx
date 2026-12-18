# ARCX `P1-03-02` 前置审查汇总与开工条件评估报告

- **工作分支：** `phase1-p1-03-02-prerequisites`（切出于最新远端/本地基准提交 `8c31ba0f149af95a0e9c70a95876fb1e12f4f240`）
- **仓库与基线状态：** 远端 `origin/phase1-p1-02b-path-engine` 与本地 `HEAD` 一致为 `8c31ba0f149af95a0e9c70a95876fb1e12f4f240`（无未追踪漂移或覆盖历史提交；`origin/phase1-p1-02b-path-engine` 最新 GitHub Actions Run [`50282925401`](https://github.com/xiaokanchengyang/arcx/actions/runs/50282925401) 8/8 PASS）
- **公共 ABI 门禁实态：** `ARCX_API_FROZEN == 0`、导出符号 **30/30**、零 `include/arcx/capability.h`、零 `src/libarcx/backend/`、零 `src/libarcx/capability/`、零 `Platform Sync` C 源码修改

---

## 1. 本轮完成情况与三份前置交付物

1. **Context 时间、Checkpoint 与取消源码审计** -> [`P1_03_02_CONTEXT_CHECKPOINT_AUDIT.md`](P1_03_02_CONTEXT_CHECKPOINT_AUDIT.md)
   - 完成 `context.h` / `context.c` / `platform.h` / `platform_posix.c` / `platform_win32.c` 全量逐行源码核查；
   - 核实 10 项语义与 5 类超时边界、POSIX `CLOCK_MONOTONIC` 防溢出与 `0->1` 哨兵、Windows QPF/QPC 栈局部安全读取与 remainder 防溢出计算、单线程拥有者 + 跨线程唯一取消接口 + 先 `join` 后 `destroy` 契约；
   - **正式审计结论：** **`ACCEPTED WITH CONDITIONS`**（附 `CTX-C1` 禁 `start_ns == 0` 隐式禁用 deadline、`CTX-C2` 补齐 `T-CTX-01`–`T-CTX-12` 实测、及 `CTX-C3` 单线程持有 `ctx` 等待边界条件）。
2. **跨平台 Mutex / Condition Variable / Timed Wait 内部同步设计** -> [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md)
   - 定义仅存在于 `src/libarcx/platform/platform.h` 的 `arcx_plat_mutex`（POSIX `PTHREAD_MUTEX_NORMAL` / Win32 `SRWLOCK`）与 `arcx_plat_cond`（POSIX `CLOCK_MONOTONIC` + `pthread_cond_timedwait` / Win32 `CONDITION_VARIABLE` + `SleepConditionVariableSRW`）；
   - 明确跨平台时间与 `0`/`UINT32_MAX` 边界、禁止 wall clock、区分 `SIGNALED`/`TIMEOUT`/`ERROR`（禁止误将系统调用失败当 `TIMEOUT`）、诚实记录 Windows ~15.6 ms 调度粒度差异、有限切片（`<= 5 ms`）可取消等待循环与零嵌套叶锁层级关系表。
3. **前置独立测试计划** -> [`P1_03_02_PREREQUISITE_TEST_PLAN.md`](P1_03_02_PREREQUISITE_TEST_PLAN.md)
   - 建立独立 **`T-CTX-01`–`T-CTX-12`** 与 **`T-SYNC-01`–`T-SYNC-12`** 矩阵，与 `TEST_MATRIX.md` 的 `T-BM-01`–`T-BM-15` 完全隔离；**全部新增/待测项目均诚实标为 `PLANNED`**。

---

## 2. `P1-03-02` API 与架构 15 点一致性复核结果（第五部分 §六）

对 [`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md)、[`P1_03_02_PRE_REVIEW_PACKAGE.md`](P1_03_02_PRE_REVIEW_PACKAGE.md)、[`BACKEND_MANAGER_ARCHITECTURE.md`](docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md)、[`DECISION_LOG.md`](tests/phase1/p1_03_design/DECISION_LOG.md)、[`TEST_MATRIX.md`](tests/phase1/p1_03_design/TEST_MATRIX.md)、[`docs/PROJECT_STATUS.md`](docs/PROJECT_STATUS.md) 与 [`docs/ROADMAP.md`](docs/ROADMAP.md) 逐项核对结果：

| 复核条目 | 核对结果 | 依据位置 |
|---:|---|---|
| 1. 八个拟议公共函数原型一致 | **一致** | `API_APPROVAL.md` §1、`PRE_REVIEW_PACKAGE.md` 产物 3 |
| 2. 八个函数输入/输出/错误语义一致 | **一致**（附 `CTX-C1` 启动取 `start_ns` 守卫） | `API_APPROVAL.md` §1.2 |
| 3. `arcx_capability_query` 保持 `48B` | **一致**（`_Static_assert` + `offsetof` 完整） | `API_APPROVAL.md` §2.2(1) |
| 4. `arcx_backend_info` 保持 `56B` | **一致**（`reserved[3]`，0 隐藏填充） | `API_APPROVAL.md` §2.2(2) |
| 5. `arcx_capability_entry` 保持 `80B` | **一致**（`reserved0` + `reserved[8]`，0 隐藏填充） | `API_APPROVAL.md` §2.2(3) |
| 6. 对齐、填充、偏移与固定宽度类型 | **一致**（`int32_t`/`uint32_t`/`uint8_t`，`UINTPTR_MAX == UINT64_MAX` 守卫） | `API_APPROVAL.md` §2.2(4) |
| 7. 枚举值明确稳定无隐式歧义 | **一致**（`*_ANY=0`, `*_NONE=1`, `UNSPECIFIED=0` 拒, `arcx_cap_enum_kind` 为选择器） | `API_APPROVAL.md` §2.3 |
| 8. `32 MiB` 总预算 + `16 MiB` 单探针上限一致 | **一致**（明确非 OS 硬 RSS 上限） | `BACKEND_MANAGER_ARCHITECTURE.md` §2.2 |
| 9. `FORCE_REPROBE` 不可逆 `epoch` 提交点 | **一致**（符合 `D-BM-21`） | `ADR-0012` 决策 C、`DECISION_LOG.md` `D-BM-21` |
| 10. Single-Flight 严格按 `(cache_key, epoch)` 区分 | **一致** | `API_APPROVAL.md` §1.2 & §5、`TEST_MATRIX.md` `T-BM-13a` |
| 11. 旧代任务不能污染新代缓存 | **一致**（只清理 `(cache_key, start_epoch)`，禁写新缓存） | `BACKEND_MANAGER_ARCHITECTURE.md` §2.2 |
| 12. Query Report 原子性 vs 单条固有缓存独立提交 | **一致** | `API_APPROVAL.md` §1.2 失败清理 |
| 13. 六类失败/取消/跳过/旧代/指纹变化禁入缓存 | **一致** | `API_APPROVAL.md` §1.2、`ADR-0012` 决策 C |
| 14. Cache 与 ZIP Gate 零嵌套锁约束 | **一致** | `BACKEND_MANAGER_ARCHITECTURE.md` §4、`PLATFORM_SYNC_DESIGN.md` §6 |
| 15. Windows `CNG` 构建 vs `WinZip AES` 运行时能力 | **一致**（严格维持 `OPEN-P103-02 = BUILD_VERIFIED / RUNTIME TO_VALIDATE`） | `API_APPROVAL.md` §8.1、`PROJECT_STATUS.md` |

- **状态审计结论：** `TEST_MATRIX.md` 全部 `T-BM-01`–`T-BM-15`（含 `T-BM-14A/B/C`）当前均为 **`PLANNED`**；未实现能力均诚实保持 `UNKNOWN`/`TO_VALIDATE`/`PLANNED`；Windows 与 TSan 未跑内容未标记为 `PASS`；`OPEN-01`–`OPEN-04` 原样保留。
- **附带小勘误（仅记录并补入审查注意，不修改 `D-BM-21` 语义）：** 在 [`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md#L105) §1.2(2) 第 3 步调用 `arcx_context_check_checkpoint(ctx, start_ns, out_err)` 前，依据 `context.c:481` 实码语义，**必须补充前置规则 `CTX-C1`**：当 `ctx->limits.max_elapsed_ms > 0` 时，应先读取 `start_ns = arcx_context_monotonic_now_ns()` 并严格拒掉 `start_ns == 0`（返回 `ARCX_ERR_INTERNAL`），避免将 `0` 传入 `check_checkpoint` 意外跳过超时检查。

---

## 3. 关键发现汇总

1. **`context.c` / `platform_*.c` 时间与取消主逻辑稳健：** Cancel > Deadline 优先级确定；纳秒差先减后整除毫秒避免 `max_elapsed_ms * 1000000` 溢出；POSIX `clock_gettime(CLOCK_MONOTONIC)` 与 Win32 栈局部 `QPF/QPC` 均无多线程共享写入竞争且正确避让哨兵 `0`。
2. **必须受约束的使用边界（`CTX-C1` / `CTX-C2` / `CTX-C3`）：** `start_ns == 0` 会禁用 `max_elapsed_ms` 判定；`arcx_plat_atomic_flag_clear_seq` POSIX 实现当前使用 `memory_order_release` 而非 `seq_cst`（依赖严格在外部线程 join 后 reset 的合同）；`-1 ns` 临界、Cancel+Deadline 共存及 `UINT64_MAX` 极值尚缺独立单元测试。
3. **跨平台同步选型差异透明化：** POSIX 用 `PTHREAD_MUTEX_NORMAL` + `CLOCK_MONOTONIC pthread_cond_t`（若系统不支持单调 condattr 直接失败不回退 `REALTIME`）；Windows 用原生 `SRWLOCK` + `CONDITION_VARIABLE` (`SleepConditionVariableSRW`)，需钳制 `timeout_ms` 避免命中 `INFINITE` (`0xFFFFFFFF`)，且如实接受 Windows ~15.6 ms 默认系统时钟粒度（与 `<= 30 ms` 响应契约兼容）。
4. **零嵌套双叶锁最简拓扑：** 推荐 `cache_mutex`（微秒级统一护持 `fingerprint`/`probe_epoch`/`intrinsic_cache`/`in_flight`/`active_probe_budget_bytes`）与 `zip_gate_mutex`（微秒级护持 `zip_gate_busy`/`waiters`）彻底互不嵌套，L4 探针全程在两锁外无锁运行，从结构上杜绝锁序环死锁。

---

## 4. 尚未解决的问题清单

1. **`P1-03-02` 公共 API 审批：** 仍为 **`PENDING_APPROVAL`**，未获批前严禁创建 `include/arcx/capability.h`、`src/libarcx/backend/`、`src/libarcx/capability/` 或更改 30 导出白名单 / `ARCX_API_FROZEN`。
2. **内部同步原语尚未实施与实测：** `arcx_plat_mutex_*` / `arcx_plat_cond_*` 及 `T-CTX-01`–`T-CTX-12`、`T-SYNC-01`–`T-SYNC-12` 当前均为 **`PLANNED`**，尚待独立审查批准先实施同步层与前置测试。
3. **既有 `Context` 小项待随同步层测试收尾（`CTX-C2`）：** `platform_posix.c` `clear_seq` 实为 `release`、测试钩子失败路径未预先重置 TLS `errno`/`SetLastError`、`-1 ns` & Cancel+Deadline 并存用例尚未编码。
4. **`P1-02A` 遗留复评项（`TO_REVIEW`）：** `arcx_context_check_checkpoint()` 与 `arcx_context_monotonic_now_ns()` 公共状态暂维持 `UNFROZEN / TO_REVIEW`。
5. **既有 `OPEN-01`–`OPEN-04` & `OPEN-P103-02`–`05`：**
   - `OPEN-01` (`PARTIAL`：缺 `en_US.UTF-8`)；
   - `OPEN-02` (`PARTIAL / TO_VALIDATE`：`0.1` 严禁多 Context 并发用户态 ZIP 头部读写，禁 TSan suppression)；
   - `OPEN-03` (`DEFERRED`：macOS `APFS`/`.dylib`)；
   - `OPEN-04` (`NOT_TESTED / PLANNED`：商标/安全响应渠道)；
   - `OPEN-P103-02` (`BUILD_VERIFIED / RUNTIME TO_VALIDATE`：WinZip AES 运行时解密待 `T-BM-03`/`06d`)；`bzip2 1.0.8` 官方 `SHA-256 = UNRESOLVED`（用 `SHA-512`）；
   - `OPEN-P103-03`–`05` (`TO_VALIDATE`：`P1-03-02` 编码后实测耗时、并发 TSan 与指纹热失效)。

---

## 5. 两项独立开工判断（严格区分，禁止混淆）

### **判断 A：是否允许进入 Platform Sync Primitive 实现阶段？**
- **当前结论：** **`待独立审查确认后即可准许（CONDITIONED READY FOR REVIEW）`**。
- **依据：** Context 时间/Checkpoint/取消源码已完成审计并定为 `ACCEPTED WITH CONDITIONS`；内部 Mutex/CondVar/TimedWait 跨平台设计、锁层级关系与 `T-CTX-*`/`T-SYNC-*` 测试计划已完备、无新增公共 ABI 冲突；一旦独立审查者批准本前置审查材料，即可**仅开放内部 `src/libarcx/platform/` 同步原语及 `T-CTX-*`/`T-SYNC-*` 单元测试实现**（仍维持 30/30 导出符号与 `ARCX_API_FROZEN == 0`）。

### **判断 B：是否允许进入 Backend Manager 正式实现阶段？**
- **当前结论：** **`否 — 明确禁止提前开工（NO — NOT AUTHORIZED）`**。
- **依据：**
  1. [`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md) 的正式公共 API 审批状态仍为 **`PENDING_APPROVAL`**，尚未获得独立审查正式批准；
  2. 作为 Backend Manager 并发/超时的直接底层前提，内部 `Platform Sync` 原语（Mutex/CondVar/TimedWait）及其跨平台 POSIX+Windows+TSan 验证尚未开始实施与通过；
  3. 仅当 **1) `P1-03-02` 公共 API 审批包获批** 且 **2) `Platform Sync` 原语通过 `T-CTX-*` / `T-SYNC-*` 跨平台及零 suppression TSan 验证** 后，方可授权开启 `P1-03-02` Backend Manager 正式实现。

---

## 6. 需独立审查者确认与批准的事项

1. 确认对 [`context.c`](src/libarcx/core/context.c) / [`platform_*.c`](src/libarcx/platform/platform.h) 给出 **`ACCEPTED WITH CONDITIONS`** 结论及 `CTX-C1`–`CTX-C3` 三项前置约束。
2. 审阅并决定是否批准进入 **阶段 A（仅内部 `Platform Sync` 原语编码与 `T-CTX-*`/`T-SYNC-*` 四平台实测）**。
3. 另行单独审阅 [`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md) 与 [`P1_03_02_PRE_REVIEW_PACKAGE.md`](P1_03_02_PRE_REVIEW_PACKAGE.md)，决定是否正式批准 `P1-03-02` 8 符号公共 API（**目前维持 `PENDING_APPROVAL`**）。
