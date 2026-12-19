# ARCX 7.2.1 最小修订与 7.3 外部复核准备报告

> **核心裁定区分（严格保留四路原始裁定，绝不冒充外部正式批准）：**
> - **对已提交 7.2.1 修订 SHA `9d61b9e92c0f7e1926ac559412b7fb6709a47d73` 的四路独立只读复核结论（4/4 无 `REJECTED`、无 `P0` 技术缺陷）：**
>   - **Agent A**（C11 Atomics / Coordinator State Machine / Permit）：**`APPROVED WITH CONDITIONS`**
>   - **Agent B**（POSIX `pthread` Init / Destroy / Rollback / `errno`）：**`APPROVED WITH CONDITIONS`**
>   - **Agent C**（Windows `SRWLOCK` / MSVC / ARM64）：**`APPROVED WITH CONDITIONS`**
>   - **Agent D**（Adversarial Concurrency Tests / Failure Injection / Falsifiability）：**`APPROVED WITH CONDITIONS`**
> - **本轮最终交付结论：** **`READY FOR EXTERNAL INDEPENDENT REVIEW`**（**严禁输出 `APPROVED FOR IMPLEMENTATION`**；交付后即停止，不得自行启动 `Platform Sync 8.1`；`Backend Manager` 公共 API 仍独立处于 **`PENDING_APPROVAL`**。）

---

## 1. 固定基线与最终 HEAD SHA

- **仓库：** `xiaokanchengyang/arcx`
- **分支：** `phase1-p1-03-02-prerequisites`
- **起始基线（7.2）：** `7208dac237e1104886669c48e1b1daaa3d6066b6`
- **四路独立复核精确目标 SHA（7.2.1 修订提交）：** `9d61b9e92c0f7e1926ac559412b7fb6709a47d73`
- **最终归档提交 HEAD：** 本报告随 `MANIFEST.md` / `SHA256SUMS.txt` 与四路指出的 `D721-01..03` / `F-03` 小项一并提交后，最终完整 SHA 与其独立干净克隆校验结果见交付消息摘要。
- **固定硬门禁：**
  - `ARCX_API_FROZEN = 0`
  - `EXPORT SYMBOLS = 30/30`
  - `API APPROVAL = PENDING_APPROVAL`
  - `PLATFORM SYNC C = NOT STARTED`
  - `BACKEND MANAGER C = NOT STARTED`

---

## 2. Reset 诊断清理顺序（7 步严格前置门禁）

于 [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md) §4.2 明确 `arcx_coord_reset_after_external_join()` 唯一合法执行顺序：
1. 检查 `c != NULL` -> 否则返 `ARCX_COORD_CTRL_ERR_INVALID_ARG (-9)`（零写入）；
2. 检查精确 **`load_seq(&c->coord_ctrl) == (DESTROYED, 0)`** -> 否则零写入、零清诊断并返回：`UNINIT`/`ACTIVE`/`DRAINING`/`FINALIZING`/`(DESTROYED, commits!=0)` -> `ERR_NOT_ACTIVE (-4)`；`POISONING`/`POISONED` -> `ERR_POISONED (-2)`；`QUARANTINED` -> `ERR_QUARANTINED (-3)`；
3. 检查 `cache_mutex.initialized == 0` -> 否则返 `ERR_NOT_ACTIVE (-4)`（零写入、零清诊断）；
4. 检查 `zip_gate_mutex.initialized == 0` -> 否则返 `ERR_NOT_ACTIVE (-4)`（零写入、零清诊断）；
5. **仅当 Steps 1–4 全部通过后**，才清空本轮 `reset_diag`（先保留前序 Shutdown `rc_*_destroy` 直至 R1 提交）；
6. 按序事务性初始化 `cache_mutex`、`zip_gate_mutex`（每把锁仅在其 `init()` 返 `0` 后置 `life = LIVE`）；`R3`/`R5`/`R6` 置 `quarantine_reason = RESET_REINIT_FAILED` 并经 `cas_seq`/Option A `seq_cst` store 迁至 `(QUARANTINED, 0)`（不调 `try_quarantine()`）；
7. 仅当双锁均成功（`R1`）后，才清零 `seqs`/计数/`qreason`/`rc_*_destroy`/`reset_diag` 并置 `coord_ctrl = (UNINIT, 0)`。

---

## 3. `13-SD-R7` / `13-SD-R9` 扩展测试契约（全 `PLANNED`）

于 [`P1_03_02_PREREQUISITE_TEST_PLAN.md`](P1_03_02_PREREQUISITE_TEST_PLAN.md) 落地：
- **`13-SD-R7`：** 调用前向 `reset_diag` 三槽、`quarantine_reason`、`rc_*_destroy` 预置互异非零哨兵，覆盖 `NULL`、`UNINIT`/`ACTIVE`/`DRAINING`/`POISONING`/`POISONED`/`QUARANTINED`/`FINALIZING`、`(DESTROYED, 1)`、`DESTROYED` 单锁失配（`1,0` 与 `0,1`），逐字段比对全部 **7 项快照**（`coord_ctrl`、`reset_diag`、`quarantine_reason`、两锁 `life`、两锁 `initialized`、`rc_*_destroy`）零变化，且 `init_count == 0`、`destroy_count == 0`。
- **`13-SD-R9`：** 明确在 `R3`/`R6` 注入 Branch B（`rc_del != rc_ad`）、在 `R5` 注入 Branch C（`rc_ad != rc_rb`）并使用互异错误码哨兵，验证 `primary_init_error`、`secondary_init_error`、`rollback_destroy_error` 与槽级 `attr_cleanup_unconfirmed` 互不覆盖且与预置 `rc_*_destroy` 完全隔离。

---

## 4. `QUARANTINED` 下 ZIP Waiter 的终态计数生命周期

于 [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md) §4.1 明确：
- 已在锁内登记 `zip_gate_waiters` 并释锁/释许可休眠的 Waiter，醒后调 `begin_commit(0, &p)` 失败（`ERR_QUARANTINED`）时**必须直接返 `ARCX_ERR_INTERNAL`**：新 Permit `0` 次、新锁 `0` 次、禁伪造 `end_commit()`、禁无锁修改受保护字段、禁 destroy/reset/free。
- **`zip_gate_waiters`（及同理未清理之 `in_flight`/`budget`）允许在终态 `QUARANTINED` 下保留非零值**；不再满足正常 Shutdown 排空条件**绝不构成解除隔离的理由**，宿主内存持续保留至进程退出。

---

## 5. `13-SD-Q5` 扩展测试契约（全 `PLANNED`）

于 [`P1_03_02_PREREQUISITE_TEST_PLAN.md`](P1_03_02_PREREQUISITE_TEST_PLAN.md) 落地全部 **8 项**可观测断言（补齐 Waiter 作用域醒后增量计数器与 `zip_gate_waiters` getter、`reset_count`/`free_count`）：
1. 返回 `ARCX_ERR_INTERNAL`；
2. Waiter 醒后 `begin_commit_ok == 0`；
3. Waiter 醒后 `lock_attempts == 0`；
4. Waiter 醒后 `end_commit_calls == 0`；
5. Waiter 醒后 `shared_writes == 0`（受锁字段零无锁写入）；
6. `zip_gate_waiters_after == zip_gate_waiters_snapshot > 0`（按设计保留非零值）；
7. 状态保持 `QUARANTINED` 不变；
8. `destroy_count == 0`、`reset_count == 0`、`free_count == 0`（醒前已取许可分支 `BEFORE_WAITER_REACQUIRE_COMMIT` 同理验证）。

---

## 6. SHA-256 干净克隆验证的真实结果（针对审查目标 `9d61b9e`）

- **验证 Commit SHA：** `9d61b9e92c0f7e1926ac559412b7fb6709a47d73`
- **干净克隆创建方式：** `git clone --quiet --branch phase1-p1-03-02-prerequisites /home/sora/agy/ARCX-Design-Documents-v1.0.5/arcx-design-pack /tmp/arcx-721-verify`
- **受控文件总数：** `485`（不含 `MANIFEST.md` 与 `SHA256SUMS.txt`）
- **`SHA256SUMS.txt` 条目数量：** `486`（含 `MANIFEST.md` 自身）
- **实际执行命令：** `cd /tmp/arcx-721-verify && git rev-parse HEAD && wc -l SHA256SUMS.txt && sha256sum -c SHA256SUMS.txt --quiet ; echo "EXIT_CODE=$?"`
- **退出码：** `0`
- **原始终端输出：**
```text
9d61b9e92c0f7e1926ac559412b7fb6709a47d73
486 SHA256SUMS.txt
EXIT_CODE=0
```
*(日志确认：`sha256sum -c SHA256SUMS.txt --quiet` 无任何错误行输出，验证完成后已 `rm -rf /tmp/arcx-721-verify`；本报告归档提交的二次干净克隆校验输出将在最终交付消息中一并附上。)*

---

## 7. 四路 Agent 最新提交（`9d61b9e`）复核原始结论

| Agent | Conversation ID | 对 `9d61b9e` 裁定 | 历史问题状态 | 本轮观察 / 分歧 |
|---|---|---|---|---|
| **Agent A**（C11 / 状态机 / Permit） | `1693a314-3432-403f-b776-75f41bf2071e` | **`APPROVED WITH CONDITIONS`** | `A-01..A-05` 全部 **`RESOLVED`** | 确认 7 步顺序与 Waiter 终态保留成立；标出 `F-01`（缺本报告文件）、`F-02`（既有 §5.2 Waiter 在正常 `DRAINING`/`cancel`/`deadline` 未走 `CLEANUP` 减计数导致正常 Shutdown 超时进 `QUARANTINED` — **已记录为 8.1 前可评估的 liveness 改进项**）、`F-03`（`(DESTROYED, c>0)` 显式映射）。 |
| **Agent B**（POSIX） | `647b652e-f09d-4cab-8e49-d997841aa280` | **`APPROVED WITH CONDITIONS`** | 7.2 全部 POSIX 问题 **`RESOLVED`** | 确认无 P0/P1 POSIX 缺陷、无 `errno` 混淆；标出 `F-1`（缺本报告文件）、`F-2..F-5`（`R3/R5/R6` 不调 `try_quarantine`、`(DESTROYED, c>0)`、`rollback_destroy_error` 采集源、`DRAINING` waiter 备注）。 |
| **Agent C**（Windows） | `e88b6971-641a-4b7e-a291-92968929e9fb` | **`APPROVED WITH CONDITIONS`** | `C-1..C-5` 全部 **`RESOLVED`** | 确认无 P0/P1 Win32/`SRWLOCK`/MSVC/ARM64 缺陷；标出 `F-1`（缺本报告文件）、`F-2`（L193 `NULL -> -1` 笔误）、`F-3`（`(DESTROYED, c>0)`）、`F-4`（Win32 Reset mock 精化）、`F-5`（`InterlockedIncrement64` debug 辅助原型留待 8.1）。 |
| **Agent D**（测试 / 故障注入） | `0ad55741-4569-4f28-aa6e-da89302fbb56` | **`APPROVED WITH CONDITIONS`** | `D-P0-2`、`D-P1-1/2/3/5` **`RESOLVED`** | 确认全部测试仍为 **`PLANNED`**（71 处，0 虚假 `PASS`）、无 P0；标出 `D721-01`（缺本报告文件）、`D721-02`（`13-SD-R7` 预置非零哨兵）、`D721-03`（`13-SD-Q5` Waiter 醒后增量计数器）、`D721-04..06`（Branch B/C 区分与 `BEFORE_WAITER_REACQUIRE_COMMIT` 断言）。 |

---

## 8. P0 / P1 / P2 问题清单

- **P0：** **`0` 项**（四路一致确认）。
- **P1：**
  - **已于本归档提交关闭：** `F-01`/`F-1`/`D721-01`（创建并入库本报告 `P1_03_02_ROUND7_2_1_REVIEW.md`）、`D721-02`（`13-SD-R7` 预置非零哨兵与扩展 `seed` 钩子）、`D721-03`（`13-SD-Q5` Waiter 醒后增量计数器与 `zip_gate_waiters` getter / `reset_count` / `free_count`）。
  - **记录保留供 7.3 外部复核确认（非 7.2.1 回归）：** Agent A `F-02`（§5.2 Waiter 在正常 `DRAINING`/`cancel`/`deadline` 下若不获取 `CLEANUP` 许可递减 `zip_gate_waiters`，会导致内存安全 fail-closed 但正常 `Shutdown` 易超时进入 `QUARANTINED` — 属 liveness 权衡，建议在 **8.3 Coordinator 实现前**由外部审查方定夺）。
- **P2：** `F-03`/`F-3`（`(DESTROYED, c>0) -> ERR_NOT_ACTIVE`）、`F-2`（L193 `NULL -> -1`）、`F-4`（Win32 Reset mock 与 `rollback_destroy_error` 采集源）、`D721-04..06`（均已于本归档提交同步澄清）；`platform_posix.c:52,63,65,131-143`、`platform_win32.c:36,75-112`、`cmake/ArcxCompilerWarnings.cmake` `-Wcast-qual` 继续排期于获批后的 **8.1 底层实现阶段**修复。

---

## 9. `git diff --stat`

- **`7208dac..9d61b9e`（被复核的 7.2.1 最小修订提交）：** `9 files changed, 30 insertions(+), 21 deletions(-)`。
- **`7208dac..HEAD`（含本报告归档与 P1/P2 小项澄清）：** 于最终交付摘要中附上完整 `git diff --stat`。

---

## 10. 源码零改动证明

- `7208dac..HEAD` 之间 `*.c` / `*.h` 修改数量为 **`0`**；
- 未创建 `include/arcx/capability.h`、`src/libarcx/capability/`、`src/libarcx/backend/`；
- 未修改 `src/libarcx/libarcx.map`、PE 导出白名单、`ARCX_API_FROZEN`（保持 `0`、精确 `30/30` 符号）；
- 未将任何 `PLANNED` 测试改为 `PASS`。

---

## 11. `MANIFEST.md` 与 `SHA256SUMS.txt` 校验情况

- 新增本报告 `P1_03_02_ROUND7_2_1_REVIEW.md` 后，`MANIFEST.md` 受控文件数 **`485 -> 486`**，`SHA256SUMS.txt` 条目数 **`486 -> 487`**；
- 最终提交的干净克隆 `sha256sum -c SHA256SUMS.txt --quiet` 实测结果将在最终交付消息中如实贴出。

---

## 12. 是否满足进入 7.3 独立审查的条件

**结论：`READY FOR EXTERNAL INDEPENDENT REVIEW`**

- 四路独立只读复核对 `9d61b9e` 给出 **`4/4 APPROVED WITH CONDITIONS`**（零 `REJECTED`、零 `P0` 技术缺陷）；
- 唯一打包缺口（`P1_03_02_ROUND7_2_1_REVIEW.md`）与 `D721-02`/`D721-03`/小项精度缺口已全部闭环入库；
- Agent A `F-02`（§5.2 `DRAINING`/`cancel`/`deadline` Waiter 清理 liveness 选项）已显式记录，交由 **7.3 外部独立审查者**一并确认；
- **严禁将本报告视为 `APPROVED FOR IMPLEMENTATION`；已停止，等待外部审查者明确批准后再进入 `Platform Sync 8.1`。**
