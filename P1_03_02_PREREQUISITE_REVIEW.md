# ARCX `P1-03-02` 前置审查汇总与开工条件评估报告（第六轮终审收口版）

- **工作分支：** `phase1-p1-03-02-prerequisites`（基线 `81636eba46fd7ad49dbcc9aa15f320ef4d99351e`；本轮并行调度 4 个只读 Subagents `Agent A` [C11 原子]、`Agent B` [POSIX]、`Agent C` [Win32]、`Agent D` [测试矩阵] 独立终审后由主 Agent 统一收口）
- **公共 ABI 门禁实态：** `ARCX_API_FROZEN == 0`、导出符号 **30/30**、零 `include/arcx/capability.h`、零 `src/libarcx/backend/`、零 `src/libarcx/capability/`、零 `.c`/`.h` 改动、已验收 `P1-05` 零改动

---

## 1. 第六轮并行独立审查发现与统一收口对照

| 来源 | 发现的关键缺陷 / 风险 | 第六轮正式收口决定 |
|---|---|---|
| **Agent A** (`C11`) | `P0-01` `publish_gate()` 与 `*out_report` 写入间边界未定案 | **正式采纳方案 B：** `publish_gate()` (`load_seq == ACTIVE`) 为报告发布唯一逻辑线性化点；物理零写不变量仅约束共享 Coordinator 状态；`*out_report` 交付完全自包含不可变快照（零共享引用），入口置 `NULL` 且失败必为 `NULL`；新增 **`T-SYNC-13H`**。 |
| **Agent A** (`C11`) | `DRAINING` 拒新许可致运行中探针无法清理；`inc_seq()` 在 `end_commit()` 后存在 UAF/终态后写窗口；缺 `DESTROYED (6)` 与 `ACTIVE_COMMITS_MAX`；缺防双还令牌；`try_quarantine` 禁盲写；缺 `QUARANTINED` 分支拦截 | 新增 **`ACTIVE \| DRAINING` 清理许可**（删己槽/还预算/释 ZIP Gate/减 waiter）；强制顺序 **`unlock -> inc_seq -> end_commit`**；枚举补齐 **`ARCX_COORD_DESTROYED = 6`**（保留 `7`）；定义 **`ACTIVE_COMMITS_MAX = 0x1FFFFFFFu`** + `0` 下溢防护 + **`arcx_coord_commit_permit`** 线性令牌；`try_quarantine` 改强 CAS；统一 `BUSY`/Wait 分支拦截 `{POISONING, POISONED, QUARANTINED, UNINIT, DESTROYED}`。 |
| **Agent B** (`POSIX`) | macOS 无 `clock_nanosleep`/`pthread_condattr_setclock`；`clock_nanosleep` 直接返 `rc` 非 `errno`；`slice_ms==0` 矛盾文案；成功/非错路径未明 `errno = 0`；`initialized` 非原子；`EBUSY` 属可选 QoI；`secondary_attr_destroy_err` 缺声明 | 在 §2.3 补齐 **Linux/FreeBSD vs macOS vs Win32 可移植矩阵**；纠正 `rc -> errno = saved_rc` 表述与 `rmtp = NULL`；明确 `errno = 0` 全非错路径与 `initialized` 外部串行化前提；在 §2.2 声明 **`arcx_plat_sync_diag`** 诊断结构；校准 **`T-SYNC-14`** 与 IEEE Std 1003.1-2017 分层措辞并增分支 D（`attr_init` 失败 `0` 次销毁）。 |
| **Agent C** (`Win32`) | `4 << 29` / `5 << 29` 有符号左移 UB & `LONG` 位模式转换；`inc_seq` 返回旧/新值不一致；`load_seq` `const`-cast 违 `-Wcast-qual`；缺 `LONG`/`SRWLOCK` 对齐 `_Static_assert`；`Sleep` 句误写 `1–5 ms` 延迟；`platform_win32.c` 既有 `LastError` 漏清 | 全部移位限定 `UINT32_C` 并引入 **`memcpy` 位模式转换辅助** (`arcx_u32_to_win32_long` / `arcx_win32_long_to_u32`)；`inc_seq` 统一返回**新值**；`load_seq` 移除 `const` 并注明 RFO 权衡；补齐 5 条 `_Static_assert`；注明 Win32 `TRYLOCK_ERROR` 仅来自前置校验；统一非实时延迟表述；登记 `platform_win32.c:75-112` 清理项（获批编码时修复）。 |
| **Agent D** (`Test`) | 43 行测试均 `PLANNED` 零冲突；`TEST_MATRIX.md:6` 残留 `mutex + condvar`；缺 `T-SYNC-13 H/I/J`、10 退出路径、Shutdown `5000 ms` 全路径、Watchdog 负向自检；`T-SYNC-09` 混淆锁外 `wait_slice_ms` 与 `NATIVE (-2)` | 同步修复 `TEST_MATRIX.md:6`；拆清 `T-SYNC-09` 持锁 vs 零锁；`T-SYNC-10` 明确双禁 `<= 5 ms`/`<= 30 ms` 无条件 SLA；`T-SYNC-11` 增 Watchdog 自检；`T-SYNC-12` 扩零 CondVar/零 `memset`/高位状态测试；`T-SYNC-13` 扩齐 **A–I + `13J`**（计数边界/10 退出路径/14 字段审计/Shutdown `5000 ms`）；`T-BM-13` 同步 `active_commits == 0` 与 `T-SYNC-13D/I`。 |

---

## 2. 已登记但本轮严禁修改的既有源码前置修补项（待获批编码时落地）

1. [`src/libarcx/platform/platform_posix.c:63`](src/libarcx/platform/platform_posix.c#L63)：`arcx_plat_atomic_flag_clear_seq` 当前为 `memory_order_release` / `__ATOMIC_RELEASE`，须对齐为 `memory_order_seq_cst` / `__ATOMIC_SEQ_CST`（`CTX-C2` / `T-CTX-11`）。
2. [`src/libarcx/platform/platform_win32.c:75-112`](src/libarcx/platform/platform_win32.c#L75-L112)：`arcx_plat_monotonic_now_ns()` 非 API 失败分支前补 `SetLastError(0)`（防脏 `LastError` 泄入 `T-CTX-07`）并在假想超频 `else` 分支钳制 `rem_ns <= 999999999ULL`。

---

## 3. 尚未解决的问题清单与双项判断

1. **`P1-03-02` 公共 API 审批：`PENDING_APPROVAL`**（禁建 `include/arcx/capability.h`、`src/libarcx/backend/`、`src/libarcx/capability/`，禁改 `30/30` 白名单与 `ARCX_API_FROZEN`）。
2. **内部同步原语设计与实现审查：`READY_FOR_INDEPENDENT_REVIEW`（未宣称获准）**，全部 `T-CTX-01`–`12`、`T-SYNC-01`–`14`、`T-BM-01`–`15` 严格维持 **`PLANNED`**。
3. **`P1-02A TO_REVIEW` & `OPEN-01`–`04` & `OPEN-P103-02`–`05`：** 保持既有状态不变。

- **判断 A（Platform Sync 实现准入）：** **`待独立审查确认（NOT YET APPROVED — 本轮不自行宣布获准）`**。
- **判断 B（Backend Manager 实现准入）：** **`否 — 严禁提前开工（NO — NOT AUTHORIZED）`**。
