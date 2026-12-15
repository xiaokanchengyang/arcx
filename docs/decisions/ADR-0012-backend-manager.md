# ADR-0012：Backend Manager、静态注册与四层能力探测架构（Rev.2-C1）

- **状态：** `Proposed`（`P1-03-01` 依赖集成已 **`ACCEPTED / PASS`**，[`P1_03_02_API_APPROVAL.md`](../../P1_03_02_API_APPROVAL.md) 已就绪 — **8 符号公共 API 审批包获批前不得开始 `P1-03-02` C 代码实现**）
- **日期：** 2026-12-15
- **基线：** 分支 `phase1-p1-02b-path-engine` · R1 `7e11d34` (`48936765730`) · R2 `0f8debb` (`48938921392`) · R2-C1 前基线 `086d08d` (`48941701765`) · R2-C1 提交 `df91476f8462844b246a5db754d5c205cdfbee48` (`48944499124`) · **`P1-03-01` R3 验收 `6335db885342f61d570752d106c549170ed0eaf0`（Run [`49280825916`](https://github.com/xiaokanchengyang/arcx/actions/runs/49280825916) 8/8 `PASS`，收口 `68184db`）**
- **决策追踪：** [`DECISION_LOG.md`](../../tests/phase1/p1_03_design/DECISION_LOG.md)（保留 `D-BM-01`–`D-BM-17`，新增 **`D-BM-18`** 固定宽度结构体 ABI & **`D-BM-19`** `arcx_capability_enum_name(int32_t, int32_t)`）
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

### 决策 C：三分资源与缓存隔离模型及 Probe Budget 真实保证边界（`D-BM-10`, `D-BM-14`, `D-BM-15`）
1. 严格分离：
   - **`Backend Intrinsic Capability`**（进程级共享缓存，`entry.state`）：缓存键严格由 **`(backend_id, format_id, filter_id, operation, feature, runtime_fingerprint_digest, probe_protocol_version)`** 构成，**绝不纳入任何 Context 资源限制，亦永不因调用方 Context 而修改 `state` 为 `UNKNOWN`**；提交前必检 `start_epoch == global_epoch`，过时探针直接丢弃；
   - **`Context Execution Constraints`**（`entry.eligibility` + `eligibility_reason`，与 `capability_state` 正交分离）：构造私有 `arcx_capability_report` 时独立评估 `ctx->limits` 产出 `ELIGIBLE` / `REJECTED_RESOURCE_LIMIT` / `NOT_EVALUATED`，保持 `capability_state != execution_eligibility`，绝不新增公共导出函数；
   - **`Probe Resource Budget`**（探针独立协作预留池 — **明确不提供 OS 级硬 RSS 上限**）：`Probe Output <= 1 MiB`（初 `64 KiB`）、单次探针编码估算上限 `<= 16 MiB`（每项须具出处；高内存或不可估界如 `xz -T4` 直接拒跑 L4 保留 `UNKNOWN`）、**ZIP 与非 ZIP 共同计入全局并发预留池 `<= 32 MiB`**，全退出路径严格成对释放，跳过/取消结果严禁写入缓存。
2. **同步调用不可抢占红线与 `ARCHIVE_WARN` 统一处理（`C2-01`）：** 协同取消仅在等待间隙和探针循环间隙生效；任一 `ARCHIVE_WARN` 立即 `archive_*_free()` 并**一律保存真实错误信息**，严格区分：缺失原生依赖/外部程序回退 -> **`UNAVAILABLE`**；选项不支持/配置/功能告警 -> **`UNSUPPORTED` 或 `LIMITED`**（绝不把所有 WARN 一律标 `UNAVAILABLE`）；Windows 追加 **Win32 Job Object (`ActiveProcessLimit=1`) + Canary `PATH`** 实测证明 0 子进程。

### 决策 D：可取消 ZIP 探针执行门（`D-BM-11`）、8 符号收敛与上游构建纠偏（`D-BM-12`）
1. **可取消 `arcx_zip_probe_gate`：** 采用基于 `platform/` `mutex + cond_timedwait`（`<= 5 ms` 定时唤醒，零 CPU 空转，零 `pthread_barrier_t`，与 `cache_mutex` 严格非嵌套解耦）的二元状态门串行化所有 `ARCX_FMT_ZIP` 探针：等待期间随时响应 `arcx_context_request_cancel(ctx)`，及时清理 `in_flight` 与预算预留并返 `ARCX_STATUS_CANCELLED`；**`OPEN-02` 原样保留（`0.1` 依然严禁多 Context 并发用户 ZIP 头部读写）**。
2. **公共 ABI 收敛：** 全员统一 `ARCX_CAP_PROBE_*`，枚举完整表覆盖全值无重名校验（`C11 _Static_assert` + `C++17 static_assert` + 运行时遍历），新增拟议符号维持收敛后的 **8 个**（`PROPOSED_NOT_IN_WHITELIST`、`ARCX_API_FROZEN == 0`）。
3. **上游依赖构建契约（`D-BM-12`, `D-BM-17`）：** 修正 `ENABLE_BZip2`、`ENABLE_WERROR` Debug 默认 `ON`、显式固定全量 `ENABLE_*_SHARED`/`COVERAGE`/`CLANG_TIDY`/`INSTALL` 及全部无关传递依赖、Windows 静态库实出 `archive.lib` 与 `zlib 1.4` 实名 **`libzs.lib`**（`ZLIB::ZLIBSTATIC`），锁定 `libarchive 3.8.11`、`zlib 1.4`、`zstd 1.5.7`、`xz 5.8.5`、`lz4 1.10.0` 官方 SHA-256 及 `bzip2 1.0.8` 官方 SHA-512（官方 SHA-256 标 `UNRESOLVED`）；明确 `OPEN-P103-01`/`02` 当前仅设计定案、尚未构建验证（`TO_VALIDATE` @ `P1-03-01`）。

---

## 3. 分阶段退出与准入条件（`C2-05` 明确拆分 `P1-03-01` vs `P1-03-02`）

1. **`P1-03-01` 准入与完成状态（`ACCEPTED / PASS`，零 API 变更）：** 只进行 `libarchive 3.8.11` 与传递依赖的离线准备、静态构建、安装前缀校验、`Arcx::*` Imported Target 集成及纯版本/符号 smoke test，**已于提交 `6335db8`（Run [`49280825916`](https://github.com/xiaokanchengyang/arcx/actions/runs/49280825916) 全 8/8 `PASS`，收口 `68184db`）完成技术验收**；全程维持 `ARCX_API_FROZEN == 0` 与精确 30 符号白名单。
2. **`P1-03-02` 准入（Backend Manager 编码与公开 API 扩展门槛）：** 在创建 `include/arcx/capability.h` 与对应公共 API 之前，**必须外部独立审批通过 [`P1_03_02_API_APPROVAL.md`](../../P1_03_02_API_APPROVAL.md) 所载 8 个拟议符号的完整接口方案、ABI 布局与测试契约**，且不得修改 `OPEN-01`–`OPEN-04` 与 `OPEN-CI-01` 真实状态。
