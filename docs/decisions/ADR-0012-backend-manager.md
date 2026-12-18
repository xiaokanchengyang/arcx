# ADR-0012：Backend Manager、静态注册与四层能力探测架构（Rev.2-C1）

- **状态：** `Proposed`（`P1-03-01` 依赖集成已 **`ACCEPTED / PASS`**，[`P1_03_02_API_APPROVAL.md`](../../P1_03_02_API_APPROVAL.md) 已完成 `COND-01`–`COND-04` 与 **`D-BM-20`** 收敛 — **`READY_FOR_INDEPENDENT_REVIEW`，`API APPROVAL = PENDING_APPROVAL`，8 符号审批包获批前不得开始 `P1-03-02` C 代码实现**）
- **日期：** 2026-12-18
- **基线：** 分支 `phase1-p1-02b-path-engine` · R2-C1 `df91476` (`48944499124`) · **`P1-03-01` R3 `6335db8` (`49280825916` 8/8 `PASS`) / `R4` `433459f` (`49726913464` 8/8 `PASS`)** · `P1-05` `c5e8cb7` (`49996390293` 8/8 `PASS`) / `660a7bd` (`49998876647` 8/8 `PASS`)
- **决策追踪：** [`DECISION_LOG.md`](../../tests/phase1/p1_03_design/DECISION_LOG.md)（`D-BM-01`–`D-BM-20`，含 `D-BM-18` 固定宽度 ABI、`D-BM-19` `arcx_capability_enum_name(int32_t, int32_t)` 及 **`D-BM-20`** 四种 `Probe Mode` 行为契约与 `Probe Resource Budget` 分因规则）
- **关联 ADR：** `ADR-0001`、`ADR-0002`、`ADR-0003`、`ADR-0004`、`ADR-0006`、`ADR-0007`、`ADR-0010`（及保留暂缓的 `ADR-0011` 研究提案）

---

## 1. 背景

`P1-01A`、`P1-02A` 与 `P1-02B` 已完成构建系统、Core Context/Error/Cancellation 以及 Path Engine 的设计与实现验收。经 `P1-03-00-R1` 与 `P1-03-00-R2` 两轮独立审查，明确必须通过结构化架构契约消除所有设计和供应链缺口后才可进入编码：
1. 系统模式下运行时动态库（`.so`/`.dll`）与头文件版本漂移或超出 `[3008000, 3008011]` 已验证范围；
2. 枚举通配值冲突（已在 R1 修复为 `*_ANY=0, *_NONE=1`）及返回值越界检查需求；
3. **证据层次混淆：** 仅靠 `archive_write_set_options("threads=2")` / `"compression-level=3"` 返 `ARCHIVE_OK` 只能证明参数被接受（`THREAD_OPTION_ACCEPTED` / `OPTION_ACCEPTED`），绝不能当成“已启动 OS 多线程执行”或“实际流已采用指定压缩等级”而标为 `SUPPORTED + HIGH`；
4. **Context 预算与全局缓存耦合危机：** 不能把低预算 `arcx_context`（如 `256 KiB`）的跳过结论写入进程级能力缓存污染高预算 `Context`（`512 MiB`），也不能让低预算 `Context` 错误继承高预算执行资格，同时必须控制并发探针总 RSS 预算；
5. **不可取消阻塞等待：** 常规阻塞式 `arcx_zip_tz_mutex` 在等待期间无法按时限响应 `arcx_context_request_cancel(ctx)`；
6. **`STREAM_WRITE` 回调短写/零返契约及上游 `libarchive 3.8.11` 依赖实态纠偏：** 上游实际开关为 `ENABLE_BZip2`，`-DBUILD_SHARED_LIBS=OFF` 下 Windows 静态产物实出 `archive.lib`（非 `archive_static.lib`），且 `archive_write.c` 在 `bytes_written <= 0`（含 `0`）时立刻返 `ARCHIVE_FATAL`。

---

## 2. 核心决策（Rev.2 最终定案）

### 决策 A：静态只读后端注册表与唯一命名空间（遵循 `ADR-0004`）
1. 首版仅采用编译期静态注册表 `static const arcx_backend_descriptor *`（`.rodata` 只读区），仅包含 `"libarchive"`（内置候选）与 `"external_process"`（`DEFERRED` 占位，禁止调用）；动态插件保持 `DEFERRED`。
2. 严格区分不可变描述符与运行态管理对象，对公共调用方永不暴露可变全局变量或内部指针，只经 `arcx_capability_query_run()` 返回呼叫方独占、只读不变的 `arcx_capability_report *`。

### 决策 B：能力证据分层、版本受限 L3 与逐特性证明标准（`D-BM-09`, `D-BM-13`）
1. **`MULTITHREAD` 三层证据模型：** `THREAD_OPTION_ACCEPTED`（参数被接收+编解码闭环）、`MULTITHREAD_EXECUTION`（真实 OS 多线程运行证据）、`MULTITHREAD_PERFORMANCE`（基准测试加速比）。16 B L4 探针仅能证明第一层，故接受多线程参数者（**含 `zstd` 与 `xz`**）**统一标记 `LIMITED`**（`reason` 含 `THREAD_OPTION_ACCEPTED`，`xz` 兼含 `P0-03` `-T4` `~191 MiB` 高内存倍率警告）；不接受者（`gzip`/`bzip2`/`lz4`）标 **`UNSUPPORTED`**。
2. **`COMPRESSION_LEVEL` 三层证据模型：** `OPTION_ACCEPTED`、`EFFECTIVE_COMPRESSION_PARAMETER`、`UNABLE_TO_VERIFY`。因 `libarchive` 无通用参数回读 API 且微样本无法分辨等级差异，未运行有效压缩流实测对比前一律只标 **`LIMITED`（`OPTION_ACCEPTED / UNABLE_TO_VERIFY`）**，禁止虚标 `SUPPORTED + HIGH`。
3. **`STREAM_READ` / `STREAM_WRITE` 非可寻址回调（`D-BM-13`, `D-BM-16`）：**
   - `STREAM_READ` 必须走 `seek_cb = NULL, skip_cb = NULL` 自定义读回调；
   - `STREAM_WRITE` 必须走 `archive_write_open()` 自定义 `write_cb`/`close_cb`（零 seek/skip），依据 `libarchive 3.8.11` `archive_write.c` 全部 4 条写入分支（`buffer_size==0` 调 `malloc(0)` 且与直接块写均缺上游 overrun 检查；仅缓冲刷出与 `close` 含 overrun 检查）规定 **严格失败关闭语义：`ret > length` 视为内部契约违规立即设错并拒绝继续写入（严禁把非法 overrun 截断为合法短写）**，`0`/`-1` 立即失败无死循环，并在四工具链验证 `bytes_per_block=0` 路径稳定性。
4. **`L3` 版本作用域与 `UNKNOWN` 诚实保留：** `LIBARCHIVE_IMPL` 规则限定 `[3008000, 3008011]`；超出范围时不假设未实证缺陷已修或未修；`LARGE_FILE`、未启用专属 L4 探针的特性及超界无法自证特性一律保持 **`UNKNOWN (LOW)`**。

### 决策 C：三分资源与缓存隔离模型、四种 `Probe Mode` 行为契约及 Probe Budget 处理语义（`D-BM-10`, `D-BM-14`, `D-BM-15`, **`D-BM-20`**）
1. 严格分离与三者不可替代原则：
   - **`Backend Intrinsic Capability`**（进程级共享缓存，`entry.state`）：缓存键严格由 **`(backend_id, format_id, filter_id, operation, feature, runtime_fingerprint_digest, probe_protocol_version)`** 构成，**绝不纳入任何 Context 资源限制，亦永不因调用方 Context 而修改 `state` 为 `UNKNOWN`**；提交前必检 `start_epoch == global_epoch`，过时探针直接丢弃；
   - **`Context Execution Constraints`**（`entry.eligibility` + `eligibility_reason`，与 `capability_state` 及 `Probe Resource Budget` 三者正交不可互相替代）：构造私有 `arcx_capability_report` 时独立评估 `ctx->limits` 产出 `ELIGIBLE` / `REJECTED_RESOURCE_LIMIT` / `NOT_EVALUATED`，保持 `capability_state != execution_eligibility`，绝不因共享探针预算不足或超时而把 `eligibility` 设为 `REJECTED_RESOURCE_LIMIT`，绝不新增公共导出函数；
   - **`Probe Resource Budget`**（探针独立协作预留池 — **明确不提供 OS 级硬 RSS 上限**）：`Probe Output <= 1 MiB`（初 `64 KiB`）、单次探针编码估算上限 `<= 16 MiB`（每项须具出处）、**ZIP 与非 ZIP 共同计入全局并发预留池 `<= 32 MiB`**。严格区分：**B1 单探针无法安全准入**（`est_probe_bytes > 16 MiB` 或无法获得可信追溯估值）时直接跳过 L4、保留 `UNKNOWN` 写明原因、禁标 `UNSUPPORTED` 且禁入缓存；**B2 全局 `32 MiB` 池暂满**时通过可取消 `cond_timedwait`（单次 `<= 5 ms`，零忙等）等待释放，取消返 `ARCX_STATUS_CANCELLED`、整体 deadline 耗尽返 `ARCX_ERR_RESOURCE_LIMIT`，全退出路径严格成对释放并精确回滚 `in_flight` 槽位。
   - **四种 `Probe Mode` 固定契约（`D-BM-20`）：** `SHALLOW`（仅注册表+L1–L3，禁读/返热 L4 缓存，不受历史查询顺序影响）；`LAZY`（按四维展开真实 5 元组 `(backend, format, filter, operation, feature)`，优先读当前指纹+`epoch` 热缓存，**仅当筛选后恰好 1 个冷 L4 合格候选项时启动该冷 L4**，多冷候选项禁启矩阵冷探，禁由 wildcard 合成不存在组合）；`FULL`（严格限于 Query 筛选候选集内复用有效缓存并实探其余合格冷候选项，对受限项保留 `UNKNOWN`，完探即释预算，整体取消/超时/OOM 致 Query 失败并保证 `*out_report == NULL`）；`FORCE_REPROBE`（入参校验通过进入查询时同步单增 `probe_epoch` 1 次，忽略旧缓存并按 `FULL` 实探新代，旧代仅限按 `(cache_key, start_epoch)` 清理自己槽位且禁写新缓存或干扰新代槽位，旧 `report` 快照依然独立有效）。
2. **同步调用不可抢占红线与 `ARCHIVE_WARN` 统一处理（`C2-01`）：** 协同取消仅在等待间隙和探针循环间隙生效；任一 `ARCHIVE_WARN` 立即 `archive_*_free()` 并**一律保存真实错误信息**，严格区分：缺失原生依赖/外部程序回退 -> **`UNAVAILABLE`**；选项不支持/配置/功能告警 -> **`UNSUPPORTED` 或 `LIMITED`**（绝不把所有 WARN 一律标 `UNAVAILABLE`）；Windows 追加 **Win32 Job Object (`ActiveProcessLimit=1`) + Canary `PATH`** 实测证明 0 子进程。

### 决策 D：可取消 ZIP 探针执行门（`D-BM-11`）、8 符号收敛与上游构建纠偏（`D-BM-12`）
1. **可取消 `arcx_zip_probe_gate`：** 采用基于 `platform/` `mutex + cond_timedwait`（`<= 5 ms` 定时唤醒，零 CPU 空转，零 `pthread_barrier_t`，与 `cache_mutex` 严格非嵌套解耦）的二元状态门串行化所有 `ARCX_FMT_ZIP` 探针：等待期间随时响应 `arcx_context_request_cancel(ctx)`，及时清理 `in_flight` 与预算预留并返 `ARCX_STATUS_CANCELLED`；**`OPEN-02` 原样保留（`0.1` 依然严禁多 Context 并发用户 ZIP 头部读写）**。
2. **公共 ABI 收敛：** 全员统一 `ARCX_CAP_PROBE_*`，枚举完整表覆盖全值无重名校验（`C11 _Static_assert` + `C++17 static_assert` + 运行时遍历），新增拟议符号维持收敛后的 **8 个**（`PROPOSED_NOT_IN_WHITELIST`、`ARCX_API_FROZEN == 0`）。
3. **上游依赖构建契约与状态拆分（`D-BM-12`, `D-BM-17`）：** 已由 `P1-03-01`（R3 `6335db8` Run `49280825916` & `R4` `433459f` Run `49726913464` 全 8/8 `PASS`）实证完成 `ENABLE_BZip2`、`ENABLE_WERROR=OFF`、Windows 静态 `archive.lib` + **`libzs.lib`** (`win-msvc`) / **`zs.lib`** (`win-clang`) 与 Linux `libarchive.a` + `libz.a`，锁定 `libarchive 3.8.11`、`zlib 1.4`、`zstd 1.5.7`、`xz 5.8.5`、`lz4 1.10.0` 官方 SHA-256 及 `bzip2 1.0.8` 官方 SHA-512（官方 SHA-256 保持 `UNRESOLVED`）。**`OPEN-P103-01`（依赖工程构建/链接）已于 `P1-03-01` 闭环解决（`RESOLVED / PASS`）；`OPEN-P103-02` 按“Dependency Build Verified ≠ Runtime Capability Proven”拆分：`ENABLE_CNG=ON` 编译链接已 verified，WinZip AES-128/256 运行时实际加解密能力保持 `TO_VALIDATE @ P1-03-02`。**

---

## 3. 分阶段退出与准入条件（`C2-05` 明确拆分 `P1-03-01` vs `P1-03-02`）

1. **`P1-03-01` 准入与完成状态（`ACCEPTED / PASS`，零 API 变更）：** 只进行 `libarchive 3.8.11` 与传递依赖的离线准备、静态构建、安装前缀校验、`Arcx::*` Imported Target 集成及纯版本/符号 smoke test，**已于提交 `6335db8`（Run [`49280825916`](https://github.com/xiaokanchengyang/arcx/actions/runs/49280825916) 全 8/8 `PASS`，收口 `68184db`）完成技术验收**；全程维持 `ARCX_API_FROZEN == 0` 与精确 30 符号白名单。
2. **`P1-03-02` 准入（Backend Manager 编码与公开 API 扩展门槛）：** 在创建 `include/arcx/capability.h` 与对应公共 API 之前，**必须外部独立审批通过 [`P1_03_02_API_APPROVAL.md`](../../P1_03_02_API_APPROVAL.md) 所载 8 个拟议符号的完整接口方案、ABI 布局与测试契约**，且不得修改 `OPEN-01`–`OPEN-04` 与 `OPEN-CI-01` 真实状态。
