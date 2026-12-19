# ARCX `P1-03-02` 前置审查汇总与开工条件评估报告（第七轮终审修订版）

- **工作分支：** `phase1-p1-03-02-prerequisites`（基线 `1c9bf13e8a6e4d59394115da744633b06caf5af8`；本轮并行调度 4 个只读 Subagents `Agent A` [C11 原子]、`Agent B` [POSIX]、`Agent C` [Win32]、`Agent D` [状态机/测试矩阵] 独立终审，**全部 4 路对第六轮基线 `1c9bf13` 独立给出 `REJECTED`**；主 Agent 汇总全部意见并完成第七轮设计修订，完整报告见 [`P1_03_02_ROUND7_FINAL_REVIEW.md`](P1_03_02_ROUND7_FINAL_REVIEW.md)）
- **公共 ABI 门禁实态：** `ARCX_API_FROZEN == 0`、导出符号 **30/30**、零 `include/arcx/capability.h`、零 `src/libarcx/backend/`、零 `src/libarcx/capability/`、零 `.c`/`.h` 改动、已验收 `P1-02B`/`P1-03-01`/`P1-05` 零改动

---

## 1. 第七轮四路独立审查发现（`4/4 REJECTED` @ `1c9bf13`）与修订收口对照

| 独立审查角色 | 对 `1c9bf13` 独立裁定 | 关键阻塞缺陷 / 分歧 | 第七轮正式修订收口 |
|---|---|---|---|
| **Agent A** (`C11`) | **`REJECTED`** | 1) P0-01 夸大 C11 不可复制线性令牌、`begin_commit` 未清零、`end_commit` owner 错清风险；2) P0-02 `lock_or_poison` 无许可竞态 + 无 `FINALIZING (7u)` 致 `POISONED` 覆写已销毁锁；3) P0-03 谓词缺 `budget`/`zip_gate_busy` 与 `drain_seq` 触发 | 采纳 **方案 A**（撤回 C11 move-only 宣称，加 `kind` + `INIT` + Debug TID + 12 路径表）；提升 `7u` 为 **`ARCX_COORD_FINALIZING = 7u`** + **内部 Option B1 + 外部 Option A**；补齐 5 字段谓词与 `zip_gate_busy: 1->0` 触发、`publish_gate` 按状态掩码判等、`end_commit` 禁重读 `coord_ctrl` |
| **Agent B** (`POSIX`) | **`REJECTED`** | 1) P0-02.2 `pthread_mutex_trylock` 与 `pthread_mutex_destroy` 竞态（UB/UAF）；2) P0-02.4 部分原生 `destroy` 失败未定义；3) 排空谓词缺 `budget`/`zip_gate_busy`；4) `attr_destroy` 诊断不一致、`unlock` 错契约、POSIX.1-2017 `EBUSY` QoI 及 macOS `_DARWIN_C_SOURCE` | 同上修复 Option B1 + `FINALIZING` + Option A；定义遇错即停、逐锁 `LIVE`/`DESTROYED`/`DESTROY_FAILED`、转 `QUARANTINED`、重复 `Shutdown` `0` `destroy`；补齐 TLS `arcx_plat_sync_diag` A/B/C/D、`unlock` 不重试并 `latch_poison`、macOS `_DARWIN_C_SOURCE` / `nanosleep` / `sched_yield` |
| **Agent C** (`Win32`) | **`REJECTED`** | 1) `SRWLOCK` 入口 UAF + `DESTROYED (6)` 宿主释放缺外部串行化；2) `TryAcquireSRWLockExclusive` 最低版本误写 Vista；3) 部分 `destroy` 失败与 Win32 无 `EBUSY` 不对称；4) `Sleep` 早醒契约不准确；5) 缺 state `6`/`7`、ARM64 `/volatile:iso`、`platform_win32.c:36` `-Wcast-qual` | 修正最低版本为 **Windows 7+ / Server 2008 R2+ (x64); Windows 10+ (ARM64)**；修正 `Sleep` 早醒/迟醒并补 `SetLastError(0)`；写明 Win32 `destroy==0` 不证明空闲；补全 state `4..7`、`offsetof` 对齐、ARM64 独立验证、`platform_win32.c:36` 待修 |
| **Agent D** (`Test`) | **`REJECTED`** | 1) P0 3 份文档 3 套不同谓词且主设计漏 `budget`/`zip_gate_busy`；2) `latch_poison` vs `destroy` 竞态与 `destroy!=0` 缺失；3) `13J` 缺项、**场景 `K–O` 全缺**、`13A` 暂停点、`COORD_LOCK_BUSY_TIMEOUT` 未定义、§6 `"7"`->`"8"`/`"9"`、Windows ARM64 & macOS 测试分离缺失、`TEST_MATRIX.md:6` 缺 Win32 TSan 标注 | 全仓统一 **5 字段**谓词；扩齐 **`T-SYNC-13J-1..9`**（12 退出路径、方案 A 禁跨线程共享 `&permit`）及独立场景 **`13-J`–`13-O`**；补齐 `T-SYNC-12` 静态扫描、Windows ARM64、macOS 分离、`TEST_MATRIX.md:6` Win32 `TSAN=NOT_SUPPORTED / NOT_RUN` 与 `T-BM-13e` 交叉引用 |

*(少数意见与分歧说明：四路一致裁定 `REJECTED`；在 Permit 方案上四路均优先推荐 **方案 A**，Agent A 另完整列出 **Option B2** 作为若未来要求 Release 抗 `p2 = p1` 时的备选路径；在错误码映射上 Agent B 建议部分销毁失败统一用 `ARCX_ERR_INTERNAL`，Agent C 建议 `EBUSY -> ARCX_ERR_BUSY` / 其他 `-> ARCX_ERR_INTERNAL`——本版采纳 Agent C 的细粒度映射并在诊断槽保留原始 `rc_cache`/`rc_zip` 与 `PARTIAL_DESTROY_FAILED` 标记。)*

---

## 2. 已登记但本轮严禁修改的既有源码前置修补项（待获批编码时落地）

1. [`src/libarcx/platform/platform_posix.c:52,63,65`](src/libarcx/platform/platform_posix.c#L52-L65)：`:52` `const`-cast 违 Clang `-Wcast-qual`；`:63,65` `arcx_plat_atomic_flag_clear_seq` 当前为 `memory_order_release` / `__ATOMIC_RELEASE`，须对齐为 `memory_order_seq_cst` / `__ATOMIC_SEQ_CST`（`CTX-C2` / `T-CTX-11`）。
2. [`src/libarcx/platform/platform_posix.c:131-143`](src/libarcx/platform/platform_posix.c#L131-L143)：`clock_gettime` 失败路径须补 `EIO` 兜底与干净 `errno`。
3. [`src/libarcx/platform/platform_win32.c:36`](src/libarcx/platform/platform_win32.c#L36)：`arcx_plat_atomic_flag_load_acquire` 存在丢弃 `const` 转换 `(volatile long *)&flag->value`（违 Clang `-Wcast-qual`）。
4. [`src/libarcx/platform/platform_win32.c:75-112`](src/libarcx/platform/platform_win32.c#L75-L112)：`arcx_plat_monotonic_now_ns()` 非 API 失败分支前补 `SetLastError(0)` 并在假想超频 `else` 分支钳制 `rem_ns <= 999999999ULL`。
5. `cmake/ArcxCompilerWarnings.cmake`：检查并为 Clang 启用 `-Wcast-qual` 以支撑 `T-SYNC-12`。

---

## 3. 尚未解决的问题清单与双项判断

1. **`P1-03-02` 公共 API 审批：`PENDING_APPROVAL`**（禁建 `include/arcx/capability.h`、`src/libarcx/backend/`、`src/libarcx/capability/`，禁改 `30/30` 白名单与 `ARCX_API_FROZEN`）。
2. **内部同步原语设计与实现审查：** 基线 `1c9bf13` 裁定 **`REJECTED (4/4)`**；第七轮修订稿建议评级 **`APPROVED WITH CONDITIONS`**（条件：外部独立审查方复核本轮修订并通过、落地上节 5 项既有源码/CMake 修补并全量跑通 `T-CTX-01`–`12` / `T-SYNC-01`–`14`），**当前仍 `READY_FOR_INDEPENDENT_REVIEW`，严禁自行宣布获准开工**；全部 `T-CTX-*`、`T-SYNC-*`、`T-BM-*` 严格维持 **`PLANNED`**。
3. **`P1-02A TO_REVIEW` & `OPEN-01`–`04` & `OPEN-P103-02`–`05`：** 保持既有状态不变。

- **判断 A（Platform Sync 实现准入）：** **`APPROVED WITH CONDITIONS`（最新 7.2/7.2.1 修订见 [`P1_03_02_ROUND7_2_QUARANTINE_RESET_REVIEW.md`](P1_03_02_ROUND7_2_QUARANTINE_RESET_REVIEW.md) 与 [`P1_03_02_ROUND7_2_1_REVIEW.md`](P1_03_02_ROUND7_2_1_REVIEW.md)；待外部独立审查方签字复核后方可启动 8.1 C 编码；本轮严禁改动 `.c`/`.h`）**。
- **判断 B（Backend Manager 实现准入）：** **`否 — 严禁提前开工（NO — NOT AUTHORIZED，公共 API 仍 PENDING_APPROVAL）`**。
