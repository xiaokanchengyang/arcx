# ARCX `P1-03-02` 前置审查汇总与开工条件评估报告（二次修订版）

- **工作分支：** `phase1-p1-03-02-prerequisites`（首版提交 `85a4a2975c59e2d8fbc046b5a811c517d7ddb770`，Run [`50288453403`](https://github.com/xiaokanchengyang/arcx/actions/runs/50288453403) 8/8 `PASS`；本轮针对独立审查指出的 Platform Sync 设计问题完成二次修订）
- **公共 ABI 门禁实态：** `ARCX_API_FROZEN == 0`、导出符号 **30/30**、零 `include/arcx/capability.h`、零 `src/libarcx/backend/`、零 `src/libarcx/capability/`、零 Mutex/CondVar C 代码实现

---

## 1. 本轮二次修订要点及修改依据（§1–§8 闭环对照）

| 修订条目 | 原设计问题 | 二次修订方案与依据 |
|---|---|---|
| **1. POSIX `pthread_*` 错误传递** | 未明言全部 12 个 `pthread_*` API 不自动写 `errno`；前序 TLS `errno` 可能污染 `arcx_plat_capture_os_error()` | [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md) §2.1 逐一核对全部 12 个 `pthread_*` API（+ `signal`/`broadcast`），确定唯一机制：封装层在 `rc != 0` 且非 `ETIMEDOUT` 时保存 `saved_rc` 并在清理完成后显式 `errno = saved_rc`，参数失败设 `errno = EINVAL` / `SetLastError(ERROR_INVALID_PARAMETER)`，调用方立即捕获，杜绝过期 OS 错误码。 |
| **2. Mutex `unlock()` 契约** | 误写非法 `unlock()` 可跨平台返回 `-1` | 核实 POSIX `PTHREAD_MUTEX_NORMAL` 与 Win32 `SRWLOCK` 对未持有解锁均属 UB：**撤回非法 unlock 返回 `-1` 承诺**，将“`unlock` 前由当前线程独占持有且 `Lock/Unlock` 1:1 配对”确立为明确调用者前置条件；`T-SYNC-03` 移除普通锁未持有 unlock 期望 `-1` 断言（Debug `ARCX_DEBUG_SYNC` 另立方案，不混入 Release）。 |
| **3. 初始化与销毁状态生命周期** | 原“先清 `initialized = 0` 再调 `pthread_*_destroy`”会在 `EBUSY` 失败时破坏真实对象状态 | 严格规则：仅原生初始化全成功才置 `initialized = 1`；**仅原生销毁 `rc == 0` 后才清 `initialized = 0`（`EBUSY` 保留 `1` 并返 `-1`）**；初始化失败逐步清理 `attr`；销毁前先持锁确认零等待者并说明 POSIX（支持 `EBUSY`）vs Windows（无失败销毁 syscall）。 |
| **4. Timed Wait 固定边界** | “钳制或拒绝”表述模糊，存在 `UINT32_MAX` 误碰 `INFINITE` 风险 | 唯一固定契约：`timeout_ms == 0` 立即超时检查、`[1..60000]` 正常等待、**`timeout_ms > 60000`（含 `UINT32_MAX`）一律入参拒为 `ARCX_PLAT_WAIT_ERROR`（`EINVAL`/`ERROR_INVALID_PARAMETER`）**，绝不向 `SleepConditionVariableSRW` 传入 `UINT32_MAX`；POSIX 强制 `CLOCK_MONOTONIC`（不支持直接失败，绝不回退 `CLOCK_REALTIME`）。 |
| **5. Wait 错误路径 Mutex 所有权** | 假定底层 wait 错误也一定重持有锁；`T-SYNC-09` 曾用未初始化 `cond` 制造错误 | 明确拆分为：1) 前置校验/时钟读取失败（未进原生 wait -> 保持持锁不变）；2) `SIGNALED`/`TIMEOUT`（100% 重持锁）；3) 原生 OS wait 自身返回系统错（**跨平台锁所有权声明为不确定 `INDETERMINATE`**，fail-closed 中止禁回退成 `TIMEOUT`）。`T-SYNC-09` 改用内部系统调用故障注入钩子。 |
| **6. Windows 原生存储方式** | `void *opaque_ptr` 强转违反 C11 `6.5p7` 严格别名且缺对齐检查 | 在严格私有的 `src/libarcx/platform/platform.h` (`#if defined(_WIN32)`) 中直接包含 `<windows.h>` 并存储原生 **`SRWLOCK native;`** 与 **`CONDITION_VARIABLE native;`**，彻底消除别名与对齐风险。 |
| **7. 不透明 `arcx_context` 访问 & `clear_seq` 对齐** | 文本曾出现 `ctx->limits.max_elapsed_ms` 直接访问写法；`clear_seq` 实为 `release` | 全部修正为通过公共稳定接口 **`arcx_context_get_limits(ctx, &limits, out_err)`** 读取（零堆分配）+ 保留 `CTX-C1`；锁定在同步实现轮次将 `platform_posix.c` `arcx_plat_atomic_flag_clear_seq` 对齐为 **`memory_order_seq_cst`** 消除与命名分裂。 |
| **8. Windows 取消延迟非实时性** | 将 `5 ms` / `<= 30 ms` 写得像无条件延迟保证 | 明确 `5 ms` 是**建议轮询切片（`ARCX_SYNC_CANCEL_SLICE_MS = 5u`），不是 OS 实时保证**；绝不将 `<= 30 ms` 宣称为 Windows 无条件 SLA，改以 `T-SYNC-10`/`T-BM-13` 实测延迟分布（min/p50/p95/max）与测试环境作为实证记录。 |

---

## 2. `P1-03-02` API 与架构一致性复核汇总

经与 [`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md)、[`P1_03_02_PRE_REVIEW_PACKAGE.md`](P1_03_02_PRE_REVIEW_PACKAGE.md)、[`BACKEND_MANAGER_ARCHITECTURE.md`](docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md)、[`DECISION_LOG.md`](tests/phase1/p1_03_design/DECISION_LOG.md) 与 [`TEST_MATRIX.md`](tests/phase1/p1_03_design/TEST_MATRIX.md) 核对，同步完成不透明 `arcx_context_get_limits()` 访问修正、`CTX-C1` 强制守卫、取消延迟非实时表述修正以及分支信息同步，8 函数原型、`48B / 56B / 80B` 布局、9 语义枚举、`D-BM-21` 不可逆 `epoch`、双层缓存提交、同代 Single-Flight、零嵌套锁与 `T-BM-01`–`T-BM-15`（全 `PLANNED`）全部保持一致。

---

## 3. 尚未解决的问题清单

1. **`P1-03-02` 公共 API 审批（`PENDING_APPROVAL`）：** 未获正式独立批准前严禁创建 `include/arcx/capability.h`、`src/libarcx/backend/`、`src/libarcx/capability/` 或改 30 导出白名单 / `ARCX_API_FROZEN`。
2. **内部同步原语尚未实施与实测：** 本次仅完成设计二次修订；`arcx_plat_mutex_*` / `arcx_plat_cond_*` C 代码与 `T-CTX-01`–`T-CTX-12`、`T-SYNC-01`–`T-SYNC-12` 均仍为 **`PLANNED`**。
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
  **`待独立审查确认后即可准许（CONDITIONED READY FOR REVIEW）`**。二次修订已消除 POSIX `errno` 传递、Unlock 前置条件、销毁状态保活、固定 `[0..60000]` 边界、原生 Windows 存储、`arcx_context_get_limits()` 不透明访问与非实时延迟表述全部 8 项审查问题；**一旦独立审查确认本设计修订，即可仅开放内部 `src/libarcx/platform/` 同步原语及 `T-CTX-*`/`T-SYNC-*` C 实测实现**（继续维持 30/30 导出符号与 `ARCX_API_FROZEN == 0`）。
- **判断 B — 是否允许进入 Backend Manager 正式实现阶段？**
  **`否 — 严禁提前开工（NO — NOT AUTHORIZED）`**。[`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md) 仍为 **`PENDING_APPROVAL`**，且内部 Platform Sync 原语及其 POSIX+Windows+TSan 验证尚未完成；必须待 `API APPROVAL` 获批与同步原语前置验证通过双双达成后方可开工。
