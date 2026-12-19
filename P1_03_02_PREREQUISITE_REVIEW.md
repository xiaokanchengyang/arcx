# ARCX `P1-03-02` 前置审查汇总与开工条件评估报告（第三轮最终收口版）

- **工作分支：** `phase1-p1-03-02-prerequisites`（首版 `85a4a29` Run [`50288453403`](https://github.com/xiaokanchengyang/arcx/actions/runs/50288453403) `8/8 PASS` -> 二轮 `0379717` Run [`50417606260`](https://github.com/xiaokanchengyang/arcx/actions/runs/50417606260) `8/8 PASS`；本轮针对第三轮独立审查指出的三项最终收口问题完成修订）
- **公共 ABI 门禁实态：** `ARCX_API_FROZEN == 0`、导出符号 **30/30**、零 `include/arcx/capability.h`、零 `src/libarcx/backend/`、零 `src/libarcx/capability/`、零 Mutex/CondVar C 代码实现

---

## 1. 第三轮最终收口修订要点及依据（§1–§3 闭环对照）

| 收口条目 | 二次修订遗留风险 | 第三轮最终收口方案与依据 |
|---|---|---|
| **1. Wait 错误的 `Coordinator Poisoned` 恢复策略** | 仅声明原生 wait 错误下锁所有权为 `INDETERMINATE` 并要求中止，缺少明确返回值区分、不可逆状态机及 `in_flight`/预算/新请求/销毁边界 | [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md) §2 & §4：将 wait 错误拆为 **`ARCX_PLAT_WAIT_ERROR_PRECHECK (-1)`**（入口/范围/`clock_gettime` 失败，未进 OS wait，**锁保持 HELD**）与 **`ARCX_PLAT_WAIT_ERROR_NATIVE (-2)`**（原生 OS wait 系统错，**锁 `INDETERMINATE`**）；确立无锁原子 **`ARCX_COORD_POISONED`** 状态机：触发后**严禁对不确定锁调 `unlock()` 或篡改共享表**，禁止新请求与任何再次 `wait`，正在执行的 L4 探针见 `POISONED` 跳过加锁并直接丢弃结果（防止脏缓存或假 `in_flight` 提交），健康醒来线程不复用/提交，仅允许已交付旧 `report` 正常只读释放；**禁止对 `POISONED` Coordinator 执行常规销毁**（Quarantine 直至进程退出），并新增 `T-SYNC-13`。 |
| **2. POSIX 属性销毁失败回滚语义** | `pthread_*_init == 0` 后若 `pthread_*attr_destroy` 失败，缺少原生对象存活标定、确认回滚成功与调用者销毁判定机制 | [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md) §3.1：`pthread_*_init == 0` 即置 `initialized = 1`；若随后 `pthread_*attr_destroy` 失败则调 `pthread_*_destroy` 回滚：**仅确认回滚 `== 0` 方清 `initialized = 0` 并返 `-1`**（调用者无需销毁）；**若回滚 `destroy != 0` 则严格保留 `initialized = 1` 并返 `-2`（`ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED`）** + `arcx_plat_*_is_initialized()` 双向确证，附全 8 路径状态转换图与转换表，并新增 `T-SYNC-14`。 |
| **3. Windows 原生同步对象销毁策略** | 二次修订仍在 Win32 `destroy()` 说明保留 `memset(&m->native, 0, ...)` / `memset(&c->native, 0, ...)` | [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md) §3.3：**彻底移除 Windows 通用销毁中对 `memset()` 原始清零的依赖**，禁止假设 `SRWLOCK` / `CONDITION_VARIABLE` 内部内存布局；明确 Windows 无对应 destroy syscall；**仅确认全部使用者与等待者完全退出后才清包装标记 `initialized = 0`**；任何重初始化必须显式调用 **`InitializeSRWLock` / `InitializeConditionVariable`**（同步更新 `T-SYNC-03`/`08`/`12`）。 |

*(注：前序第二轮已完成的 `pthread_*` `errno` 传递、Unlock 硬前置条件、`[0..60000]` Timed Wait 固定边界、Win32 私有头直存 `SRWLOCK`/`CONDITION_VARIABLE`、`arcx_context_get_limits()` 不透明访问、`clear_seq -> seq_cst` 对齐及非实时延迟分布声明均完整保留。)*

---

## 2. `P1-03-02` API 与设计一致性复核汇总

经核对 [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md)、[`P1_03_02_PREREQUISITE_TEST_PLAN.md`](P1_03_02_PREREQUISITE_TEST_PLAN.md)、[`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md)、[`BACKEND_MANAGER_ARCHITECTURE.md`](docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md)、[`DECISION_LOG.md`](tests/phase1/p1_03_design/DECISION_LOG.md) 与 [`TEST_MATRIX.md`](tests/phase1/p1_03_design/TEST_MATRIX.md)：
- 8 函数原型、`48B / 56B / 80B` 结构体布局、9 语义枚举、`D-BM-20`–`D-BM-21`、双层缓存语义及 **`T-BM-01`–`T-BM-15`（全 `PLANNED`）**与 **`T-CTX-01`–`T-CTX-12` / `T-SYNC-01`–`T-SYNC-14`（全 `PLANNED`）**全部一致；
- [P1_03_02_API_APPROVAL.md](P1_03_02_API_APPROVAL.md) 已同步协调器遇底层原生等待错误跃迁 `ARCX_COORD_POISONED` 不可逆状态机的防脏提交与拒绝服务契约，且零改动公共函数签名与结构体 ABI。

---

## 3. 尚未解决的问题清单

1. **`P1-03-02` 公共 API 审批（`PENDING_APPROVAL`）：** 未获正式独立批准前严禁创建 `include/arcx/capability.h`、`src/libarcx/backend/`、`src/libarcx/capability/` 或修改 30 导出白名单 / `ARCX_API_FROZEN`。
2. **内部同步原语尚未实施与实测：** 本次仅完成第三轮设计最终收口；`arcx_plat_mutex_*` / `arcx_plat_cond_*` / `arcx_backend_coordinator` 毒化测试 C 代码及全部 `T-CTX-01`–`T-CTX-12`、`T-SYNC-01`–`T-SYNC-14`、`T-BM-01`–`T-BM-15` 仍为 **`PLANNED`**。
3. **既有 `Context` 待落实小项（`CTX-C2`）：** `platform_posix.c:63` `arcx_plat_atomic_flag_clear_seq` 改为 `memory_order_seq_cst`、时钟读取前重置 TLS `errno`/`SetLastError`、`-1 ns` & Cancel+Deadline 并存用例待随同步层获批编码一并落地。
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
  **`待独立审查确认后即可准许（CONDITIONED READY FOR REVIEW — 等待第三轮最终收口审查）`**。本轮未自行宣布获准实现；需由独立审查确认 Coordinator `POISONED` 策略、POSIX 属性销毁回滚状态机与 Windows 无 `memset` 原生销毁规则后，方可仅开放内部 `src/libarcx/platform/` 同步原语及 `T-CTX-*`/`T-SYNC-*` C 实测实现（维持 `30/30` 导出符号与 `ARCX_API_FROZEN == 0`）。
- **判断 B — 是否允许进入 Backend Manager 正式实现阶段？**
  **`否 — 严禁提前开工（NO — NOT AUTHORIZED）`**。[`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md) 仍为 **`PENDING_APPROVAL`**，且内部 Platform Sync 原语及其 POSIX+Windows+TSan 前置验证尚未完成；必须待 `API APPROVAL` 获批与同步原语前置验证通过双双达成后方可开工。
