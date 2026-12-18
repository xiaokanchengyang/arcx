# ARCX P1-03-02 Backend Manager API 独立设计审查与外部审批包

- **审查对象：** [`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md)、[`P1_03_BACKEND_MANAGER_DESIGN.md`](P1_03_BACKEND_MANAGER_DESIGN.md)、[`docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md`](docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md)、[`ADR-0012`](docs/decisions/ADR-0012-backend-manager.md)、[`DECISION_LOG.md`](tests/phase1/p1_03_design/DECISION_LOG.md)（`D-BM-01`–`D-BM-21`）、[`TEST_MATRIX.md`](tests/phase1/p1_03_design/TEST_MATRIX.md) 及现行 `0.1` 公共头与实现（[`include/arcx/*.h`](include/arcx/types.h)、[`src/libarcx/core/context.c`](src/libarcx/core/context.c)、[`src/libarcx/core/error.c`](src/libarcx/core/error.c)、[`src/libarcx/platform/platform.h`](src/libarcx/platform/platform.h)）
- **基线状态：** 分支 `phase1-p1-02b-path-engine` · 代码验证基线 `433459f3aabb139f19404639c5b9df2e088deef8`（Run [`49726913464`](https://github.com/xiaokanchengyang/arcx/actions/runs/49726913464) `8/8 PASS`）· 上一文档快照 `a832494f0e5de17638be8046c50fdba7906ef7ec`（Run [`50194513357`](https://github.com/xiaokanchengyang/arcx/actions/runs/50194513357) `8/8 PASS`；前续 `ca5c264` Run `49760050682` `8/8 PASS`）
- **红线约束核验：** 当前 `ARCX_API_FROZEN == 0`、精确导出 **30** 个符号、未创建 `include/arcx/capability.h`、`src/libarcx/backend/`、`src/libarcx/capability/`，本轮未编写任何 Backend Manager C 代码。
- **审查建议与条件收敛状态：** 审查建议为 **`APPROVED WITH CONDITIONS`**（仅表达独立技术评审意见，**不代表 API 已正式获批**——`API APPROVAL` 仍严格保持 **`PENDING_APPROVAL`**）；截至本轮（`D-BM-20`–`D-BM-21`），**`COND-01`–`COND-04` 及第二轮审查修订已全部落地收敛**，当前状态 **`READY_FOR_INDEPENDENT_REVIEW`**。

---

## 1. 独立审阅总评与四项前置批准条件（`COND-01`–`COND-04`）

### 1.1 为什么建议 **`APPROVED WITH CONDITIONS`**
设计演进经历 `R1`、`R2`、`R2-C1`、`D-BM-18` 与 `D-BM-19` 后，已妥善解决以下高风险缺陷：
1. 消除 `*_ANY == *_NONE == 0` 枚举冲突（`D-BM-01`）；
2. 将 `12` 个拟议符号收敛至 `8` 个并消除悬空指针（`D-BM-07`）；
3. 严禁 `threads=2` / `compression-level` 虚标 `SUPPORTED + HIGH`（`D-BM-09`）；
4. 正交隔离 `capability_state` 与 `execution_eligibility`（`D-BM-10`, `D-BM-15`）；
5. 构建可取消 `arcx_zip_probe_gate` 与共享 `<= 32 MiB` 非硬 OS 内存池声明（`D-BM-11`, `D-BM-14`）；
6. 消除结构体跨编译器枚举宽度分歧与 `-fshort-enums` 函数传参风险（`D-BM-18`, `D-BM-19`）。

### 1.2 实码对照发现的 4 项审查条件（`COND-01`–`COND-04` 均已收敛为 **`RESOLVED`**）

| 条件编号 | 状态 | 原冲突点 | 最终收敛规则（落地文档位置 & 验收测试 ID） |
|---|---|---|---|
| **`COND-01`** | **`RESOLVED`** | [`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md#L401) §4.1 曾将 `max_threads` 列入 `ELIGIBLE` 判定，与现行 `0.1` [`context.c`](src/libarcx/core/context.c#L93-L106) 限制 `max_threads==1` 及 `T-BM-05` 冲突。 | 明确 `0.1` 区分 `THREAD_OPTION_ACCEPTED` 与真实多线程执行：`MULTITHREAD` 资格在 `0.1` 仅检编解码估算内存与硬内存限制要求，绝不因 `max_threads == 1` 自动拒为 `REJECTED_RESOURCE_LIMIT`；真实 `max_threads` 调度校验延后至 `0.2+`，`entry.state` 绝不被 Context 预算/线程数改写。落地：[`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md) §4.1、[`BACKEND_MANAGER_ARCHITECTURE.md`](docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md) §2.2、[`P1_03_BACKEND_MANAGER_DESIGN.md`](P1_03_BACKEND_MANAGER_DESIGN.md) §3.2、[`DECISION_LOG.md`](tests/phase1/p1_03_design/DECISION_LOG.md)、[`TEST_MATRIX.md`](tests/phase1/p1_03_design/TEST_MATRIX.md) **`T-BM-05`**。 |
| **`COND-02`** | **`RESOLVED`** | `FORCE_REPROBE` 后旧 `epoch=1` 探针回锁若只按 `cache_key` 删槽位，可能误删/覆盖 `epoch=2` 新建 `in_flight` 槽位。 | 强制 **`in_flight` 槽位以 `(cache_key, epoch)` 唯一标识**；`FORCE_REPROBE` 递增 `epoch` 后允许新探针立即登记新 `epoch` 槽位；旧探针仅允许清理自身 `(cache_key, start_epoch)` 槽位与预算预留，绝不碰触或错唤醒新槽位，所有路径精准归零预留预算。落地：[`BACKEND_MANAGER_ARCHITECTURE.md`](docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md) §2.2、[`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md) §5、[`DECISION_LOG.md`](tests/phase1/p1_03_design/DECISION_LOG.md)、[`TEST_MATRIX.md`](tests/phase1/p1_03_design/TEST_MATRIX.md) **`T-BM-12c`**（Thread A/B/C 显式构造）。 |
| **`COND-03`** | **`RESOLVED`** | 1) `SHALLOW` 在热 L4 缓存存在时口径不清；2) `(NONE, NONE)` 及非候选格式组合边界缺明确矩阵；3) Linux vs Windows `PORTABLE` `AES READ` 预期未分 platform 区分。 | 1) **`SHALLOW` 严格仅走静态注册表+L1–L3，即便热 L4 缓存已存在也不返 L4**；2) `(NONE, NONE)` 返 `OK` 与 `0` 条目，建显式 `k_libarchive_candidates[]` 矩阵，非候选/不存在组合返 `0` 条目且禁通配合成；3) **Linux `PORTABLE`** (`OPENSSL=OFF`) `AES READ = UNAVAILABLE`；**Windows `PORTABLE`** (`CNG=ON`) 禁直接套用 Linux 且禁只凭编译开关报 `SUPPORTED`，须依 CNG L2+加密微样本解密实证判定（缺实证保守返 `UNKNOWN`/`UNAVAILABLE`）。落地：[`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md) §1.2(2)/§2.4、[`BACKEND_MANAGER_ARCHITECTURE.md`](docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md) §2.2、[`P1_03_BACKEND_MANAGER_DESIGN.md`](P1_03_BACKEND_MANAGER_DESIGN.md) §3.3、[`TEST_MATRIX.md`](tests/phase1/p1_03_design/TEST_MATRIX.md) **`T-BM-03`/`06d`/`12`**。 |
| **`COND-04`** | **`RESOLVED`** | `query.backend_id` 缺最大长度与字符集限制；`"UNKNOWN"` 与真实 `UNKNOWN(0)` 字符串重叠。 | 规定 `query.backend_id` 最大 **`64` B**、仅允许 **`[a-z0-9_]`**、至多 `65` B 有界扫描（禁无界 `strlen`），`""`/超长/非 ASCII/非法字符/未匹配静态注册表全拒 `ARCX_ERR_INVALID_ARGUMENT`；明确 `enum_name` 返 `"UNKNOWN"` 不唯一代表状态，调用方必读数值字段。落地：[`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md) §1.2(2)&(8)、[`DECISION_LOG.md`](tests/phase1/p1_03_design/DECISION_LOG.md)、[`TEST_MATRIX.md`](tests/phase1/p1_03_design/TEST_MATRIX.md) **`T-BM-01`**。 |

---

## 2. `TASK-05`：逐项复核 `D-BM-01` 至 `D-BM-19`（架构、C11 约束与实现风险）

| 决策 ID & 审查主题 | 设计依据（仓库现有规范） | C11 代码实现约束 | 失败路径 | 对应测试方案 | 未解决问题 / 条件 |
|---|---|---|---|---|---|
| **`D-BM-01`** 公开枚举固定数值与冲突消除 | `DECISION_LOG.md` `D-BM-01`；`API_DESIGN.md`；`P1_03_02_API_APPROVAL.md` §2.3 | 所有公开枚举值限定 `[0..0x7FFFFFFF]`（`INT32_MAX` 之内避免 C11 `int` 溢出），查询通配 `*_ANY=0` 与具体 `*_NONE=1` 隔离，`*_INVALID=0x7FFFFFFF`。 | 输入非法整型、未映射枚举或将 `*_ANY`/`*_INVALID` 传入内部探针 -> 返回 `ARCX_ERR_INVALID_ARGUMENT`。 | `T-BM-01` 编译期 `_Static_assert` + 运行期 9 域逐值无重验证。 | 无阻断性问题。 |
| **`D-BM-02`** 五域 L4 内存预算分离 | `DECISION_LOG.md` `D-BM-02`；`P0-03` (`xz -T4` ~191 MiB 实测) | 将 Output Buffer (`<=1 MiB`)、Codec 估算堆 (`<=16 MiB`)、Backend 状态、Cache (`<=512` 条 / `<=256 KiB`)、进程总 RSS 严格分离；禁止把 Output 容量充当 Codec 内存限制。 | 单探针超 `16 MiB` 或不可估界（`xz -T4`）-> 拒跑 L4 并报 `UNKNOWN`；超缓存条目上限采用安全拒绝/淘汰且禁泄漏。 | `T-BM-05`, `T-BM-12`, `T-BM-13b`。 | 须声明不构成 OS `RLIMIT` 硬限制（由 `D-BM-14` 补齐）。 |
| **`D-BM-03`** L4 逐特性证明标准与诚实 `UNKNOWN` | `P1_03_BACKEND_MANAGER_DESIGN.md` §3.3；`P0-02`–`P0-05` | 禁止无证据晋升 `SUPPORTED`；未写专属内存往返探针之特性（`LARGE_FILE`、`SPARSE_FILES` 等）直接由静态规则输出 `UNKNOWN (LOW)`。 | 任一微样本字节还原不符或配置错误 -> 销毁句柄并降级 `UNSUPPORTED` 或 `LIMITED`。 | `T-BM-06a..06e`。 | `threads` 与 `compression-level` 已由 `D-BM-09` 纠偏。 |
| **`D-BM-04`** 两级锁、Single-Flight 与 `arcx_zip_tz_mutex` | `BACKEND_MANAGER_ARCHITECTURE.md` §2.2 & §4；`OPEN-02` | `cache_mutex` 仅护持指纹/缓存/`in_flight`/预算会计，耗时 L4 在锁外执行；同键并发通过 `in_flight` + `probe_cond` 合并。 | 锁等待期间收到取消信号 -> 安全退出并返回 `ARCX_STATUS_CANCELLED`；锁获取失败/OOM 不留死槽。 | `T-BM-13a..13e`。 | 细化为 `D-BM-11` (`cond_timedwait`) 及 **`COND-02`** (`epoch` 槽隔离)。 |
| **`D-BM-05`** 版本受限 L3 规则引擎 | `P1_03_BACKEND_MANAGER_DESIGN.md` §4 | 每条规则附 `rule_kind` (`POLICY_INVARIANT` / `FORMAT_ARCH` / `LIBARCHIVE_IMPL`) 与 `[min_ver, max_ver]` (`[3008000, 3008011]`)。 | 运行时 `archive_version_number()` 超 `3008011` -> 策略禁写不变，高风险未自证机制收敛 `UNKNOWN (LOW)`。 | `T-BM-04`（钩子注入 `3.7.x` 与 `3.9.x`）。 | 依赖版本号静态规则维护。 |
| **`D-BM-06`** Runtime Fingerprint 与缓存失效 | `BACKEND_MANAGER_ARCHITECTURE.md` §2.2；`DECISION_LOG.md` `D-BM-06` | `arcx_runtime_fingerprint` 含 `abi_magic`、`protocol_ver`、`dep_mode`、`compile_ver`、`runtime_ver`、`details_siphash`（覆盖全 `archive_*_version()`）、`probe_epoch`。 | 任一子库版本或模式变动 -> 触发指纹不一致失效并递增 `probe_epoch`。 | `T-BM-04`, `T-BM-12`（四维变更注入）。 | **`OPEN-P103-05`** 待实测验证。 |
| **`D-BM-07`** 统一命名、消除悬空指针、8 符号收敛 | `ADR-0012` 决策 D；`P1_03_02_API_APPROVAL.md` §1 & §3 | 统一 `ARCX_CAP_PROBE_*`；`arcx_capability_report` 内部私有字符串池深拷贝所有字符串，绝不返回全局缓存内部指针。 | OOM 构建字符串池失败 -> 释放全量半成品并保 `*out_report == NULL`。 | `T-BM-01`, `T-BM-12`, `T-BM-14`。 | **`COND-04`**（`backend_id` 有界 ASCII 校验）。 |
| **`D-BM-08`** 测试真实性修复与 Win32 Job / 无 `pthread_barrier_t` | `TEST_MATRIX.md`；`P0-04` | 全平台线程同步禁 `pthread_barrier_t`，一律扩充 `src/libarcx/platform/` 原语；Windows 使用 Job Object (`ActiveProcessLimit=1`) 证零子进程。 | 任意子进程、`*_program` 或 TSan 警告（零 suppression）直接 FAIL。 | `T-BM-08`, `T-BM-09`, `T-BM-13`。 | 本身已完全落地可行。 |
| **`D-BM-09`** `MULTITHREAD` & `COMPRESSION_LEVEL` 证据分层 | `P1_03_BACKEND_MANAGER_DESIGN.md` §3.3；`ADR-0012` 决策 B | `threads=2` / `compression-level=3` 返回 `ARCHIVE_OK` 仅证 `THREAD_OPTION_ACCEPTED` / `OPTION_ACCEPTED`，C 代码硬编码最高仅能输出 `LIMITED`。 | 选项报 `Undefined option` 或 `ARCHIVE_WARN` -> `UNSUPPORTED`；缺库 -> `UNAVAILABLE`。 | `T-BM-06c` 明确断言绝无 `SUPPORTED`。 | 与 **`COND-01`** 相关（`max_threads` 解释口径）。 |
| **`D-BM-10`** 固有能力、Context 约束与 Probe Budget 三分 | `BACKEND_MANAGER_ARCHITECTURE.md` §2.2；`D-BM-10` | 缓存键绝不包含 `ctx->limits`；`probe_micro_l4` 仅收 `probe_codec_budget_bytes`；`ctx->limits` 仅在生成私有快照时叠加。 | 低预算 `ctx` 跳过或超时 -> 禁入全局缓存；全局缓存保持不受污染。 | `T-BM-05`, `T-BM-12`, `T-BM-13c`。 | 需严格对齐 **`COND-01`** 与 **`COND-02`**。 |
| **`D-BM-11`** 可取消 ZIP 探针执行门（`arcx_zip_probe_gate`） | `BACKEND_MANAGER_ARCHITECTURE.md` §4；`platform.h`；`OPEN-02` | `platform/` 新增 `arcx_plat_mutex` & `arcx_plat_cond_timedwait_ms` (`CLOCK_MONOTONIC` / `SleepConditionVariableSRW`)；`cache_mutex` 与 `zip_gate_mutex` 永不嵌套。 | 等待 `zip_gate_busy` 期间每 `<= 5 ms` 检查 `arcx_context_is_cancelled(ctx)`，命中立即归还预算并删己方 `in_flight` 返 `CANCELLED`。 | `T-BM-13d`（并发 ZIP 锁取消 + TSan 零 suppression）。 | **`OPEN-P103-04`** 待 `P1-03-02` 实测 TSan `exit=0`。 |
| **`D-BM-12` & `D-BM-17`** `libarchive 3.8.11` / `zlib 1.4` 依赖参数纠偏 | `P1-03-01` R4 收口报告 [`P1-03-01-R4-CLOSE.md`](P1-03-01-R4-CLOSE.md) | 工程层面已由 `P1-03-01` 全量实现并 8/8 CI 验证通过（`ENABLE_BZip2`、`archive.lib`、`libzs.lib`/`zs.lib`、禁 `OPENSSL`/全 `*program`）。 | 缺失或版本校验失败于 CMake 配置期 `FATAL_ERROR` 拒止。 | `P1-03-01` 全套已 `PASS`。 | 无（依赖层已闭环）。 |
| **`D-BM-13` & `D-BM-16`** `STREAM_WRITE` 四分支与严格失败关闭 overrun 防护 | `v3.8.11 archive_write.c:392,430-491,521-581`；`C2-02` / `C2-03` | 自实现 `write_cb`/`close_cb` 非寻址流，适配器层在调/接处校验 `0 < ret <= len`，`ret == 0` / `< 0` 立即失败；`ret > len` 判定适配器契约违规立刻设错拒续，禁截断成合法短写。 | 任何 `write_cb`/`close_cb` 错或 `ret > len` 均须 `archive_write_free()` 并清除状态、禁入缓存。 | `T-BM-06b`（4 分支覆盖，含已 4 平台实测通过的 `bytes_per_block=0`）& `T-BM-11`。 | 四平台 `malloc(0)` 已于 `P1-03-01` 实测 `C2_03=PASS`，`P1-03-02` 需再测 L4 写循环。 |
| **`D-BM-14`** Global Probe Budget Pool 真边界声明 | `BACKEND_MANAGER_ARCHITECTURE.md` §2.2；`P0-03` | 全局 `active_probe_budget_bytes <= 32 MiB` 由 `cache_mutex + probe_cond` 管理，ZIP 与非 ZIP 探针共同计数预留；单探针 `est_probe_bytes` 硬上限 `<= 16 MiB` 并带静态出处。 | 超限等待取消、OOM、失败或过时 `epoch` -> 成对扣减恢复预算至 `0`。 | `T-BM-12`, `T-BM-13b`, `T-BM-14`。 | 明确非 OS 硬 RSS 沙箱（不可做硬限制承诺）。 |
| **`D-BM-15`** `execution_eligibility` 正交分离 | `P1_03_02_API_APPROVAL.md` §4 | 固有能力 `entry.state` 绝不因 `ctx` 被写成 `UNKNOWN`；单独计算 `entry.eligibility` (`0..2`) 与 `eligibility_reason`。 | `state` 为 `UNKNOWN`/`UNSUPPORTED`/`DISABLED`/`UNAVAILABLE` -> `NOT_EVALUATED (0)`；预算不足 -> `REJECTED_RESOURCE_LIMIT (2)`。 | `T-BM-05`, `T-BM-13c`。 | **`COND-01`**（明确 `max_threads` 在 `0.1` 资格计算中角色）。 |
| **`D-BM-18`** 固定宽度 ABI、`struct_size` 精确匹配与 `48/56/80B` 布局 | `P1_03_02_API_APPROVAL.md` §2；`types.h` (`int32_t`) | 公开结构体枚举成员统一为 `int32_t`；`0.1` 输入 `struct_size==sizeof` & `version==1`，输出 `struct_size==sizeof` & `version in {0,1}`；显式填充清零。 | 尺寸/版本/`flags!=0`/`reserved!=0` 不符 -> 拒写目标缓冲任何字节并返 `ARCX_ERR_INVALID_ARGUMENT`。 | `T-BM-01`, `T-BM-15`。 | C11 `_Static_assert` + C++17 `static_assert` 覆盖。 |
| **`D-BM-19`** `arcx_capability_enum_name(int32_t kind, int32_t value)` | `P1_03_02_API_APPROVAL.md` §1.2(8)；`error.c` | 参数使用 `int32_t` 免疫 `-fshort-enums`；`kind` 取值 `[1..9]`（非第 10 域）；纯 `.rodata` 字面量查找，零分配，线程安全。 | 越界 `kind` (`<1 || >9`) 或未知 `value` -> 统一返 `"UNKNOWN"`（永不返 `NULL`）。 | `T-BM-01`, `T-BM-15`（含 `-fshort-enums` 消费者）。 | **`RESIDUAL-ABI-01`**（尚未编码实测）；**`COND-04`**。 |

---

## 3. `TASK-06`：8 个拟议公共 API 逐项合同审查（零第 9 符号）

> **边界确认：** 仅限以下 **8 个**符号（`30 -> 38`），**禁止新增第 9 个导出符号**。公共头 `include/arcx/capability.h` 仅允许 `#include "arcx/types.h"`、`#include "arcx/error.h"`、`#include "arcx/context.h"`（严禁包含 `<archive.h>`、`<utf8proc.h>` 或平台头）。

| 序号 | 函数原型与角色 | 输入/输出所有权 | NULL & 失败输出不变性 | `struct_size` / `version` / `reserved` | enum 边界 & `-fshort-enums` | 字符串生命周期 & 线程安全 | OOM & Context 取消 |
|---:|---|---|---|---|---|---|---|
| **1** | `arcx_capability_query_init(query, struct_size, out_err)` | 调用方拥有 `*query`（可栈分配）；`out_err` 可 NULL，有故障时调用方拥有并用 `arcx_error_free` 释放 | 入口先置 `*out_err=NULL`；`query==NULL` 或 `struct_size!=48` 时**零字节写入 `*query`** | 输出全零清零，置 `struct_size=48`、`version=1`、`flags=0`、`mode=LAZY(2)`、`reserved[8]=0` | 内置字段均为 `int32_t`；无枚举形参 | 无输出字符串；无全局状态，完全可重入 | 零堆分配（仅 `out_err` 错误构造失败时 `*out_err` 可保留 `NULL`）；无 `ctx` 参 |
| **2** | `arcx_capability_query_run(ctx, query, out_report, out_err)` | `ctx` 调用期由单拥有线程借用；`query`（及 `backend_id`）仅调用期借用；成功时 `*out_report` 交调用方拥有（须经 `report_free`） | 入口先置 `*out_report=NULL`、`*out_err=NULL`；**任意失败路径确保 `*out_report==NULL`**，零半成品 | 拒绝 `struct_size!=48`、`version!=1`、`flags!=0`、`reserved[0..7]!=0` | 拒绝 `mode==UNSPECIFIED(0)` / 非 `{1..4}`、`*_INVALID` 及未定义整数值；`format/filter/op/feat` 允许 `ANY(0)` | 返回独立深拷贝快照；同一 `ctx` 禁多线程并入或回调重入；多 `ctx` 可并发查询共享后端 | 内部任意 `malloc` OOM 彻底释放并返回 `ERROR`（`*out_report==NULL`, `*out_err` 可为 `NULL`）；入检查点及 `BudgetPool`/`ZipGate` 均支持合作取消返 `CANCELLED` |
| **3** | `arcx_capability_report_free(report)` | 消费并释放库分配的 `arcx_capability_report *`（严禁调 stdlib `free`） | `report == NULL` 安全无操作（NULL-safe） | N/A | N/A | 释放后该报告先前导出的所有 `const char *` 立即失效；释放独立报告不阻塞其他快照 | 绝不分配内存、无取消、不返回错误 |
| **4** | `arcx_capability_report_get_backend_count(report)` | 只读观察调用方拥有的 `report` | `report == NULL` 安全返回 `0` | N/A | 返回 `size_t` | 只读不可变对象并发读安全 | 零堆分配、零失败 |
| **5** | `arcx_capability_report_get_backend_info(report, index, out_info, out_err)` | 调用方提供 `*out_info` 缓冲；内置指针属 `report` 只读字符串池 | 入口先置 `*out_err=NULL`；`report==NULL`、`out_info==NULL`、`index>=count` 或尺寸/版本错时**绝不改动 `*out_info` 任何字节** | `out_info->struct_size==56` 且 `version in {0,1}`；输出清零 `reserved[3]` 并置 `version=1` | `status` 写入 `int32_t` (`0..2`) | 字符串有效至 `report_free`；可重复读取同一或不同索引；同一不可变 `report` 多线程只读安全 | 零堆分配、无取消 |
| **6** | `arcx_capability_report_get_entry_count(report)` | 只读观察调用方拥有的 `report` | `report == NULL` 安全返回 `0` | N/A | 返回 `size_t` | 只读不可变、无悬空 | 零堆分配、零失败 |
| **7** | `arcx_capability_report_get_entry(report, index, out_entry, out_err)` | 调用方提供 `*out_entry` 缓冲；内置指针属 `report` | 入口先置 `*out_err=NULL`；参数/索引/尺寸/版本非法时**绝不改动 `*out_entry` 任何字节** | `out_entry->struct_size==80` 且 `version in {0,1}`；输出清零 `reserved0` 与 `reserved[8]` 并置 `version=1` | `format/filter/op/feat` **永不含 `ANY(0)` 或 `INVALID`**；全字段 `int32_t` 免疫 `-fshort-enums` | 所有 `const char *` 非 `NULL`（空为 `""`），有效至 `report_free`；可任意重复读取 | 零堆分配、无取消 |
| **8** | `arcx_capability_enum_name(kind, value)` | 纯输入值映射，返 `.rodata` 静态常量指针（调用方不得释放） | 越界 `kind` (`<1 || >9`) 或未知 `value` 统一返回 `"UNKNOWN"`，**永不返回 `NULL`** | N/A | 参数为 `int32_t kind, int32_t value`（禁 `enum` 形参），免疫 `-fshort-enums`；`kind` 取值 `1..9` | 返静态字面量，进程生命期有效，100% 线程安全 | 零堆分配、零加锁、零失败 |

**C11/C++17 及静态/动态库一致性确认：** 全部 8 个函数均由 `ARCX_API` / `ARCX_CALL`（[`include/arcx/export.h`](include/arcx/export.h)）修饰并包裹在 `#ifdef __cplusplus extern "C" { #endif` 中；不暴露可变全局数据符号，Windows DLL (`__declspec(dllexport/dllimport)`)、Windows Static (`ARCX_STATIC`) 与 Linux `.so`/`.a` 具有完全一致导出行为。

---

## 4. `TASK-07`：专题深审 `D-BM-18` 与 `D-BM-19`

### 4.1 `D-BM-18` x64 LP64（Linux）& LLP64（Windows）字节布局复算

在 64 位 LP64 与 LLP64 目标上，`uint32_t`/`int32_t` 均占 `4 B`（`align 4`），`uint8_t` 占 `1 B`，`const char *` 均占 `8 B`（`align 8`）：

1. **`arcx_capability_query`（总计 `48 B`，`align 8`，`0` 隐藏填充）：**
   `[0..4] uint32 struct_size` + `[4..8] uint32 version` + `[8..12] uint32 flags` + `[12..16] int32 mode` + `[16..24] const char *backend_id` + `[24..28] int32 format_id` + `[28..32] int32 filter_id` + `[32..36] int32 operation` + `[36..40] int32 feature` + `[40..48] uint8 reserved[8]` -> 总计 `48 B`（8 字节对齐整除）。
2. **`arcx_backend_info`（总计 `56 B`，`align 8`，`0` 隐藏填充）：**
   `[0..4] uint32 struct_size` + `[4..8] uint32 version` + `[8..16] const char *backend_id` + `[16..24] const char *display_name` + `[24..32] const char *compile_version` + `[32..40] const char *runtime_version` + `[40..48] const char *runtime_fingerprint` + `[48..52] int32 status` + `[52..53] uint8 is_builtin` + `[53..56] uint8 reserved[3]` -> 总计 `56 B`（`53 + 3 = 56`，准确消除 R1 原 `reserved[7]` 所致 `4 B` 尾部空洞）。
3. **`arcx_capability_entry`（总计 `80 B`，`align 8`，`0` 隐藏填充）：**
   `[0..4] uint32 struct_size` + `[4..8] uint32 version` + `[8..16] const char *backend_id` + `[16..20] int32 format_id` + `[20..24] int32 filter_id` + `[24..28] int32 operation` + `[28..32] int32 feature` + `[32..36] int32 state` + `[36..40] int32 confidence` + `[40..44] int32 eligibility` + `[44..48] uint32 reserved0` + `[48..56] const char *evidence_source` + `[56..64] const char *reason` + `[64..72] const char *eligibility_reason` + `[72..80] uint8 reserved[8]` -> 总计 `80 B`（显式 `reserved0` 对齐 `[48]` 指针，零隐式空洞）。

- **0.1 精确尺寸策略：** 与 [`version.h`](include/arcx/version.h) 及 [`context.h`](include/arcx/context.h) 完全对齐，采用 Exact-Match（`struct_size == sizeof(...)`），拒绝跨草案长度前缀兼容，避免未冻结期隐蔽错配；
- **编译期静态断言：** [`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md#L297-L330) 在 `#if UINTPTR_MAX == UINT64_MAX` 下完整配备 C11 `_Static_assert` 与 C++17 `static_assert` 核验 `sizeof`、`_Alignof` 与关键 `offsetof`，并检查各枚举 `sizeof(enum_t) <= 4`。

### 4.2 `D-BM-19` `arcx_capability_enum_name(int32_t kind, int32_t value)` 专项核查
- 严格不使用 `enum` 作为函数形参（杜绝 `-fshort-enums` 调用方参数尺寸偏差）；
- 覆盖精确 **9** 个枚举值域选择器 `ARCX_CAP_ENUM_*` (`1..9`)，`arcx_cap_enum_kind` 本身仅作为 `kind` 选择常量而非第 10 域；
- 内部 `switch (kind)` 覆盖 `1..9`，对非法 `kind` 及各域内未定义 `value` 一律返回 `.rodata` 字面量 `"UNKNOWN"`（零堆分配、永不返 `NULL`、线程安全）；
- **诚实边界声明：** 因 `P1-03-02` 尚未获批编写 `include/arcx/capability.h` 与对应 C 实现，**`arcx_capability_enum_name` 及其新 ABI 结构体目前仅完成静态规范审查，尚未经过实际运行时 ABI 测试**（`P1-03-01` 的 `-fshort-enums` 验证仅覆盖既有 30 符号；8 个新符号的 `-fshort-enums` 运行时实测归 `P1-03-02` 阶段 `T-BM-15` 完成）。

---

## 5. `TASK-08`：C11 可行性审查与 10 个核心架构问答

1. **0.1 阶段应该内置多少个 Backend？**
   **精确 2 个静态条目**（存放在只读 `.rodata` 描述符表 `k_static_backends[2]`）：`"libarchive"`（`is_builtin = 1`，唯一可执行候选，状态随 L2 运行时为 `READY` 或 `UNAVAILABLE`）与 `"external_process"`（`is_builtin = 0`，固定 `ARCX_BACKEND_DEFERRED`，0.1 严禁生成或调用外部子进程）。
2. **`libarchive` Backend 与 `external_process` Deferred Backend 如何区分？**
   通过静态描述符元数据字段（`backend_id`、候选表函数指针为 `NULL` vs `libarchive` 适配器函数表、`is_builtin = 1` vs `0`）区分：`external_process` 在 `query_run()` 中直接产出 `status = ARCX_BACKEND_DEFERRED (2)` 及静态只读元信息，不参与任何 L2/L4 探针和预算分配；当 `query.backend_id = "external_process"` 时，后端表返 1 条 `DEFERRED` 信息，能力条目返回空集合（或全 `UNAVAILABLE/UNSUPPORTED`？注：按规则占位后端不提供能力条目，`entry_count == 0` 附 `status=DEFERRED` 最清晰，建议编码前确认写入注释）。
3. **缺失依赖应该怎样表达？**
   在 L2 阶段调全量符号：若 `archive_version_number() == 0`（如缺失桩），`libarchive` 后端自身标 `ARCX_BACKEND_UNAVAILABLE (0)`，对应条目状态为 `UNAVAILABLE`；若 `libarchive` 就位但某子库函数（如 `archive_zstd_version()` / `archive_openssl_version()` / `archive_cng_version()` / `archive_bzlib_version()`）返回 `NULL`，则后端维持 `READY`，而涉及该编解码/加密的条目直接标 **`ARCX_CAP_STATE_UNAVAILABLE (5)`**（`evidence_source = L2:runtime_sym(...)`），禁止流向 L4。
4. **Backend 不可用和 Capability 不支持有什么区别？**
   `ARCX_BACKEND_UNAVAILABLE`（或单条 `ARCX_CAP_STATE_UNAVAILABLE`）表示**运行环境或构建依赖缺口**（未编译进该编解码库/运行时未加载），换环境或带依赖构建后即可存在；`ARCX_CAP_STATE_UNSUPPORTED` 表示**后端已加载就绪，但该格式/特性在协议设计或当前算法实现中明确不支撑**（如 `7zip` 非 seek 流读、`gzip` 多线程 `threads` 选项报 `Undefined option`）；`ARCX_CAP_STATE_DISABLED` 表示**即便库能跑但策略禁止使用**（如 `ZipCrypto WRITE` 与 `0.1` `AES WRITE`）。
5. **同一 Backend 的探测结果如何缓存？**
   在进程全局单例 `arcx_cap_registry_state`（含 `cache_mutex` + `probe_cond` + 最多 `512` 槽/`<= 256 KiB` 有界缓存数组）中，以 `(backend_id, format_id, filter_id, operation, feature, runtime_fingerprint_digest, probe_protocol_version)` 为键缓存**纯后端固有条目**（不包含 `ctx->limits`）。读取热命中时在 `cache_mutex` 下确认运行态 L2 指纹一致，再锁外拷贝进 `arcx_capability_report` 私有字符串池。
6. **Context 的资源限制如何影响执行资格，而不是改变后端固有能力？**
   缓存中的 `intrinsic_entry.state` 始终反映真实探测/L3 状态（绝不改成 `UNKNOWN`）。当 `arcx_capability_query_run(ctx, ...)` 为本次私有 `report` 复制条目时，单独调用 `eval_context_eligibility(intrinsic_entry, &ctx->limits)` 计算 `entry.eligibility`（`NOT_EVALUATED` / `ELIGIBLE` / `REJECTED_RESOURCE_LIMIT`）及 `eligibility_reason`（需落地 **`COND-01`** 明确 `max_threads` 判定规则）。
7. **并发探测如何保证取消与清理？**
   1) `arcx_context_request_cancel(ctx)` 仅做原子 `release` 置位，完全无锁；2) 进入耗时探针前在 `cache_mutex` 内检查 `in_flight` 避免重复，合并等待者；3) 无论是等待他人 `in_flight` (`probe_cond`)、等待 `BudgetPool` (`probe_cond`) 还是等待 `arcx_zip_probe_gate` (`zip_gate_cond`)，均使用 `platform/` 的 `arcx_plat_cond_timedwait_ms(..., 5)`，周期性检测 `arcx_context_is_cancelled(ctx)` 及 `max_elapsed_ms` 检查点；4) 一旦取消，持短暂锁清理己方登记的 `in_flight` / 等待计数、归还预算预留、广播唤醒等待者，并返回 `ARCX_STATUS_CANCELLED`（`*out_report == NULL`）。
8. **ZIP Probe Gate 如何避免死锁？**
   严格遵守**零锁嵌套总序律**：`cache_mutex` 与 `zip_gate_mutex` 之间存在**绝对互斥嵌套禁令**——先释放 `cache_mutex` 再去请求/等待 `zip_gate_mutex`；在获得 `zip_gate_busy = 1` 所有权后立即释放 `zip_gate_mutex`，才进入同步 `libarchive` ZIP L4 探针；完成后先持 `zip_gate_mutex` 清零 `zip_gate_busy` 并唤醒，再释放之，最后重取 `cache_mutex` 检查 `epoch` 提交结果或归还 `BudgetPool`。同步 CPU 调用期间虽不能强中断，但持锁时间为微秒级状态位翻转，等待者可 `<= 5 ms` 取消退出，从结构上无环消除了死锁与长期锁占。
9. **L4 Probe 如何保证零磁盘副作用？**
   1) 构建层与代码层禁用 `archive_write_disk_*`、`archive_read_disk_*`、`*_extract*`、`*_format_all`、`*_filter_all`、`*_program`；2) 所有 L4 写探针使用纯内存回调 `archive_write_open()` 写入受限 `<= 1 MiB` 堆内存接收槽，所有 L4 读探针使用 `.rodata` 常量样本或 `archive_read_open()` / `archive_read_open_memory()` 内存缓冲，严禁传任何路径字符串给 `open_filename`。
10. **如何保证任何探测失败都不会污染全局缓存？**
    采用**局部暂存 -> 统一门控提交**流：1) L4 探针结果先写入线程栈/局部变量，绝不直接写入全局缓存表；2) 发生 OOM、取消、`max_elapsed_ms` 超时、`BudgetPool` 预算不足跳过、或 `start_epoch != state.probe_epoch` 过时，均在入表分支前直接走清理回滚路径，归还预留预算并摘除自己所属的 `epoch` `in_flight` 槽位（`COND-02`）；3) 仅当函数执行成功且经过完整性验证（含 `ARCHIVE_WARN` 立即销毁句柄分类）并校对 `start_epoch == state.probe_epoch` 后，才允许提交缓存。

### 推荐 C11 模块实现顺序与依赖关系
1. **Step 1（平台扩展）：** 先行在 [`src/libarcx/platform/platform.h`](src/libarcx/platform/platform.h)、`platform_posix.c`、`platform_win32.c` 增加内部互斥量与毫秒级条件变量原语（`arcx_plat_mutex`、`arcx_plat_cond` + `arcx_plat_cond_timedwait_ms`），并单测高并发取消/超时唤醒零死锁、TSan `0` 告警。
2. **Step 2（公共头文件与符号导出审批生效）：** 解决 `COND-01`–`COND-04` 后创建 `include/arcx/capability.h`（带全部 `_Static_assert`），更新 [`src/libarcx/libarcx.map`](src/libarcx/libarcx.map) 与 PE 白名单（`30 -> 38`）。
3. **Step 3（注册表 + L1/L2/L3 + 枚举名查表）：** 实现 `src/libarcx/backend/backend_registry.c`、`libarchive_probe_l123.c`（L1 宏、L2 指纹与缺失库检测、L3 `[3008000, 3008011]` 规则表）与 `arcx_capability_enum_name()`，先测通 `T-BM-01`..`T-BM-04`。
4. **Step 4（L4 纯内存微探针适配器）：** 实现 `libarchive_probe_l4.c`（`.rodata` 读样本、4 分支非寻址 `STREAM_WRITE`、分因 `ARCHIVE_WARN`、`THREAD_OPTION_ACCEPTED`/`OPTION_ACCEPTED` 严格标 `LIMITED`），测通 `T-BM-06`..`T-BM-11`。
5. **Step 5（Single-Flight + BudgetPool + 可取消 ZipGate + 快照构建）：** 实现 `src/libarcx/capability/capability_engine.c`（`epoch` 隔离 `in_flight`、`<=32 MiB` 预算池、`zip_probe_gate`、深拷贝 `report` 池与 `eval_context_eligibility`），测通 `T-BM-05`, `T-BM-12`..`T-BM-15` 与全量 ASan/UBSan/零 suppression TSan/Fuzz/C11+C++17 (`-fshort-enums`) 消费者。

---

## 6. `TASK-09`：`P1-03-02` 全维度验收测试矩阵

下表覆盖全部 21 项强制测试维度，并与 `T-BM-01`–`T-BM-15` 一一锚定（均在未启用 TSan suppression 下执行）：

| 测试维 / 用例 ID | 覆盖维度 | 正常路径 | 失败路径 | 预期结果 | 资源清理要求 | `0.1` 必过项 |
|---|---|---|---|---|---|---:|
| **`T-BM-01a`** | API 参数合法性 & `backend_id` 有界检查 | `query_init(&q, sizeof(q), &err)`、`query_run(ctx, &q, &rpt, &err)`（含 `query==NULL`、`64 B` `[a-z0-9_]` 边界及 `(NONE, NONE)` 组合）正常返回快照 | 传 `ctx=NULL`/`out_report=NULL`/`flags!=0`/`reserved!=0`/`mode=0`/`backend_id=""`/`65 B` 超长/非 ASCII/`A-Z`/`-`/未注册/`struct_size!=48`/`version!=1` | 正常返 `OK`（`(NONE, NONE)` 返 `0` 条目）；非法全返 `ERROR` + `INVALID_ARGUMENT`、`*out_report==NULL` | 失败路径无半成品分配；有界扫描禁无界 `strlen`；成功释放 `rpt` 与 `err` 无泄漏 | **是** |
| **`T-BM-01b`** | API 错误输出不变性 | 合法调用 `query_init`/`get_backend_info`/`get_entry` 成功填充 | 预先填入魔数哨兵字节至 `*query`/`*out_info`/`*out_entry`，传入错 `struct_size`/错 `version`/`index>=count`/`report==NULL` | 失败返 `ERROR` + `INVALID_ARGUMENT`，**`memcmp` 验证调用方目标缓冲一字节未改** | 释放 `*out_err`，不写入输出结构 | **是** |
| **`T-BM-14A/B/C`** | OOM/取消/超时注入与 `FORCE_REPROBE` 提交点 | 正常配额下成功构建缓存条目与深拷贝快照 | 分三类：A) `LAZY`/`FULL` 第 `0..N` 次 `malloc`/`realloc` OOM+取消/超时；B) `FORCE_REPROBE` 入参/初始检查点失败（提交前）；C) `FORCE_REPROBE` `epoch++` 后 OOM/取消/超时（提交后） | 任一点失败返非 `OK`、`*out_report==NULL`、`out_err==NULL` 不崩溃；A/B `probe_epoch` 不增、C **`probe_epoch` 不可逆保留新代（绝不回滚）**、失败/取消/`B1`/中止项禁入缓存，干净同代 L4 可独立缓存 | **LSan 0 泄漏**、`active_probe_budget_bytes == 0`、`in_flight == 0`、旧 `report` 仍可读 | **是** |
| **`T-BM-13d` / `01c`** | Context 取消 | 正常无取消探针顺利返回 `ARCX_STATUS_OK` | 1) 入口前 `request_cancel(ctx)`；2) 阻塞等待 `BudgetPool` 或 `arcx_zip_probe_gate` 期间另线程调 `request_cancel(ctx)`；3) 超出 `max_elapsed_ms` | 检查点或等待周期（`<=30 ms`）返 `ARCX_STATUS_CANCELLED` (`ARCX_ERR_CANCELLED`)；超时返 `ARCX_ERR_RESOURCE_LIMIT` | 归还预留预算、摘除自己 `in_flight` 槽位、释放本地句柄与临时槽 | **是** |
| **`T-BM-13b` / `12b`** | Probe Budget | 单探针 `<=16 MiB`、ZIP 与非 ZIP 并行总活跃预留 `<=32 MiB` 依次获得放行并完结 | 1) 不可估/超限 `xz -T4` 拒跑 L4；2) 多并发使总预留接近 `32 MiB` 触发等待/跳过 | `xz -T4` 保持 `UNKNOWN`；活跃峰值严格 `<=32 MiB`；被跳过不写缓存 | 全路径成对释放预算，完结后 `active_probe_budget_bytes == 0` | **是** |
| **`T-BM-05` / `12a`** | Probe Cache | 冷态运行后第二次 `LAZY` 零重探命中；A (`256 KiB`)/B (`512 MiB`) 互读同一 `state` 不同 `eligibility` | 错误/跳过/取消结果试图回写 | 热命中 `probe_counter` 增量 `== 0`；失败跳过不入缓存；`state` 不受低预算篡改 | `report_free` 释放深拷贝串池，在 `FORCE_REPROBE` 后旧 `report` 仍可读 | **是** |
| **`T-BM-12d`** | Epoch 全局失效、局部探测 & 槽位所有权 (`COND-02`, `D-BM-21`) | 两次相同 `epoch` 正常提交缓存；`FORCE_REPROBE` 递增 `probe_epoch` 并重探 | **1) 先 `FULL` 缓存 A+B 并保留 `report_1` -> `FORCE_REPROBE(仅A)` -> `LAZY(仅B)` -> 查 `report_1`；2) Thread A (`epoch=1` 慢探针) -> Thread B (`FORCE_REPROBE`, `epoch=2`) -> Thread C (`epoch=2` 同 `cache_key`) -> Thread A 返回清理** | `FORCE_REPROBE(仅A)` 仅探 A、使全局旧代缓存失效故随后 `LAZY(B)` 必 miss；Thread A 仅清理 `(cache_key, 1)` 并禁入缓存，**绝不删除/覆盖/误唤醒 Thread C 的 `(cache_key, 2)` 槽位**；`SHALLOW` 即使有热 L4 缓存亦不返 L4 | 清理过时 `in_flight` 槽与预留预算；`budget==0`、`in_flight==0`；旧 `report_1` 仍可读 | **是** |
| **`T-BM-13d`** | ZIP Gate | 多条 ZIP L4 探针按门控串行通过；非 ZIP (`tar+zstd`) 并行不阻塞 | 持门线程耗时期间等待线程被 `request_cancel` | C 并行先返 `OK`；B `<=30 ms` 返 `CANCELLED`；A/D 正常 `OK`；`0` 死锁 | 归零 `zip_gate_waiters`、`zip_gate_busy`、预算及 `in_flight` | **是** |
| **`T-BM-01d` / `02`** | Registry | 返 2 个静态后端（`libarchive READY`, `external_process DEFERRED`） | 传未知 `backend_id` 拒为 `INVALID_ARGUMENT`；`archive_version_number()==0` 降级 | 静态表只读不变；`external_process` 不执行探针；缺失 `libarchive` 标 `UNAVAILABLE` | 零全局泄漏，未修改 `.rodata` 描述符 | **是** |
| **`T-BM-04` / `12d`** | Runtime Fingerprint | 指纹包含 7 要素并在匹配时命中热缓存 | 钩子模拟 L2 `runtime_ver`/`details_siphash`/`dep_mode`/`protocol_ver` 变更与超 `3008011` (`3.9.x`) | 任一维度变更即触发缓存重探；超 `3.8.11` 保留 `POLICY_INVARIANT`、高风险不可自证降 `UNKNOWN` | 旧槽位与失效指纹内存彻底回收，不留旧指纹串悬空 | **是** |
| **`T-BM-03` / `06` / `07`** | L1-L4 能力判定 & 跨平台 `AES READ` | L1–L4 各层按证据等级判定（`tar_pax SUPPORTED`、`zip STREAM_READ LIMITED`、`7z STREAM_READ UNSUPPORTED`、`MT`/`LEVEL LIMITED`） | L2 缺子库（Linux `PORTABLE OPENSSL=OFF` -> `AES READ UNAVAILABLE`；Windows `PORTABLE CNG=ON` 依 L2+加密微样本解密实证，无实证保守 `UNKNOWN`/`UNAVAILABLE`）；`ARCHIVE_WARN` 立即销毁 | `ARCHIVE_WARN` 分因映射 `UNAVAILABLE` vs `UNSUPPORTED/LIMITED`（禁全标 `UNAVAILABLE`）；零虚报 `SUPPORTED` | 所有 `struct archive *` 在分支返回前必调用 `archive_*_free()` | **是** |
| **`T-BM-06b`** | `STREAM_WRITE` 四分支 | 用 `archive_write_open` 跑通：`bytes_per_block=0` (`buffer_size=0`)、小块刷出、大块直写、`close` 尾块，含短写还原 | 短写回读载荷不一致或某平台 `malloc(0)` 无法入分支 1 | 4 分支还原载荷与原始逐字节一致；若分支不可入按实降级不虚宣 | 释放测试接收缓冲及 `struct archive *`，ASan `0` 泄漏 | **是** |
| **`T-BM-11`** | `STREAM_WRITE` 非法回调 | 合法短写 `0 < ret <= len` 续传成功 | 分别注入 `write_cb` 返 `0`、返 `-1`、`close_cb` 返错及内部 `ret > len` 越界分支 | `0`/`-1` 立即 `ARCHIVE_FATAL`（看门狗证明 0 死循环）；`ret > len` 立刻设错拒绝续写（禁截断） | 立即销毁写句柄、清理预算，失败不写入全局缓存 | **是** |
| **`T-BM-01e`** | 枚举边界 | 遍历 9 域合法值与 `enum_name(1..9, val)` | `enum_name` 传 `kind=0, -1, 10` 及域外值 `99, 0x7FFFFFFF`；输入传未定义枚举值 | `enum_name` 越界全返 `"UNKNOWN"`；`query_run` 拒绝未定义枚举；输出永无 `*_ANY` / `*_INVALID` | 零堆分配（纯 `.rodata` 字面量） | **是** |
| **`T-BM-15a`** | C11 / C++17 | 纯净 `-std=c11 -Werror` 与 `-std=c++17 -Werror` 消费者直接包含 `arcx/capability.h` 并调用 8 API | 误暴露 `<archive.h>` 或 C++ 关键字冲突或缺 `extern "C"` | 零告警编译链接并全量运行通过；静态断言通过 | 消费者按 `query`->`run`->`free` 释放全数对象 | **是** |
| **`T-BM-15b`** | GCC / Clang / MSVC | 四工具链（Linux GCC, Linux Clang 23.1.7, Win MSVC, Win Clang 23.1.7）编译运行 | `-Werror` / `/W4 /WX` 任意警告、导出白名单偏差 | 全部 4 工具链编译、CTest、**38/38** 导出白名单与消费者全绿 | 构建产物隔离、零第三方符号泄漏 | **是** |
| **`T-BM-15c`** | Static / Shared | 独立消费者分别以 Default、Shared (`.so`/`.dll`)、Static (`.a`/`_static.lib`, `ARCX_STATIC`) 链接 | Static/Shared 缺失导入库或重复符号冲突、`pkg-config --static` 缺私有依赖 | Default/Shared/Static C11 & C++17 六组全通，Linux `ldd` 零动态三方库依赖 | 安装前缀清洁，消费端自清理临时 `build_smoke` | **是** |
| **`T-BM-15d`** | `-fshort-enums` | 使用 `-fshort-enums` 编译的 C11/C++17 消费者链接**正常编译**的 `libarcx` 调用 8 个新 API（含 `enum_name(int32_t, int32_t)` 与 48/56/80B 结构体） | 结构体或 `kind`/`value` 参数若依赖编译器枚举宽度则偏移错位崩溃 | 静态断言 `sizeof(48/56/80)` 通过，运行时读写全字段及 `enum_name` 返回值 100% 正确 | 正常释放 `report` 与 `err` | **是** |
| **`T-BM-11`/`14` + CI** | ASan / UBSan | 全套单元测试与探针故障注入在 `ARCX_SANITIZER=ASAN_UBSAN` (`detect_leaks=1`) 运行 | 任意 UAF、越界读/写、UB 移位或 1 字节泄漏 | 0 告警、0 泄漏、退出码 `0` | 强制全量清理所有缓存、字符串池、`report` 与 `err` | **是** |
| **`T-BM-13` + CI** | 零 suppression TSan | `T-BM-13a..13e` 在 `ARCX_SANITIZER=TSAN` 下跑通（**零 `TSAN_OPTIONS` suppression**） | 任意数据竞争、锁序倒置或 `ZIP_PROBE_GATE` 竞态（注意不并发测用户态多 Context ZIP 写，恪守 `OPEN-02`） | TSan `0` 警告、退出码 `0` | 全部子线程 `join` 后销毁上下文与全局同步状态 | **是** |
| **Fuzz (`LibFuzzer`)** | 畸形输入 Fuzz | `LLVMFuzzerTestOneInput` 构造随机 `arcx_capability_query` 字节、`backend_id` 串与混合 L4 流输入回调 | 畸形超长 `backend_id`、`struct_size`/`flags`/`reserved`/枚举随机位与损坏样本内存读 | 无崩溃、无断言越界、无越界读/写（1,000+ 次稳定无挂死） | 每次迭代成对调用 `report_free` / `error_free`、`budget == 0` | **是** *(Linux LibFuzzer)* |

> **注：** 另含 `T-BM-09`（Linux `strace` + Windows Win32 Job Object `ActiveProcessLimit=1` 零子进程隔离实测）与 `T-BM-10`（空 CWD + `TMPDIR` 零磁盘副作用实测），均为 `0.1` 必过验收项。

---

## 7. 已知风险、开放项与外部审批结论

### 7.1 已知风险与需外部审批/确认的事项
1. **已收敛的 4 项审查条件（`COND-01`–`COND-04` 均已于本轮标为 `RESOLVED` 并同步入规范与测试矩阵）：**
   - **`COND-01` (`RESOLVED`)**：`0.1` `MULTITHREAD` (`THREAD_OPTION_ACCEPTED`) 的 `execution_eligibility` 仅检验编解码估算内存与硬内存限制，不因 `max_threads == 1` 拒 `Context B` 得 `ELIGIBLE`；
   - **`COND-02` (`RESOLVED`)**：`in_flight` 槽位以 `(cache_key, epoch)` 唯一标识，确保并发 `FORCE_REPROBE` 下 `epoch=1` 旧探针绝不误删 `epoch=2` 新槽位；
   - **`COND-03` (`RESOLVED`)**：明确 `SHALLOW` 严格不返 L4 热缓存、`(NONE, NONE)` 返 `OK` `0` 条目及显式候选矩阵、Linux `PORTABLE` (`OPENSSL=OFF` -> `AES READ UNAVAILABLE`) vs Windows `PORTABLE` (`CNG=ON` 依实证判定)；
   - **`COND-04` (`RESOLVED`)**：`query->backend_id` 上限 `64 B`、仅 `[a-z0-9_]`、有界扫描、`enum_name` `"UNKNOWN"` 不唯一代表具体状态。
2. **保留既往开放项（不因本次审批改写状态）：**
   - `OPEN-01` (`PARTIAL`)、`OPEN-02` (`PARTIAL / TO_VALIDATE` — `0.1` 严禁多 Context 并发 ZIP 头部)、`OPEN-03` (`DEFERRED`)、`OPEN-04` (`NOT_TESTED / PLANNED`)、`TO_REVIEW`（`arcx_context_check_checkpoint` / `arcx_context_monotonic_now_ns` 暂保 `UNFROZEN / TO_REVIEW`）、`OPEN-P103-03`–`05`（`TO_VALIDATE`：真实编码后实测耗时、TSan `T-BM-13d` 与指纹失效）。
   - `OPEN-CI-01` 已于 [`P1-03-01-R4-CLOSE.md`](P1-03-01-R4-CLOSE.md) 中根据 Run `49726913464`（`8/8 PASS`）正式关闭（`CLOSED / RESOLVED`）。

### 7.2 最终外部审批建议与当前门槛状态

- **独立审查建议：** **`APPROVED WITH CONDITIONS`**（仅表达技术审查建议；**正式批准状态当前仍为 `API APPROVAL = PENDING_APPROVAL`**）
- **当前状态：** **`READY_FOR_INDEPENDENT_REVIEW`**（上述 4 项条件与 `D-BM-20`–`D-BM-21` 已全部收敛入 [`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md)、[`ADR-0012-backend-manager.md`](docs/decisions/ADR-0012-backend-manager.md)、[`DECISION_LOG.md`](tests/phase1/p1_03_design/DECISION_LOG.md) 与 [`TEST_MATRIX.md`](tests/phase1/p1_03_design/TEST_MATRIX.md)；**正式批准仍为 `PENDING_APPROVAL`**）
- **待正式批准后生效之执行边界：**
  1. 获正式批准后 `P1-03-02` 仅可实施 `Backend Manager` 静态注册与 L1–L4 **只读能力探测**，严格维持 `ARCX_API_FROZEN == 0`，白名单从 **30** 扩展为 **38**（**绝不得**扩展 `48B/56B/80B` 布局、增第 9 符号或顺带开始归档读写/压缩解压/写盘业务）；
  2. **`P1-03-02` 未获外部/用户正式批准前，本仓库严守 `API APPROVAL = PENDING_APPROVAL`、`ARCX_API_FROZEN == 0`、`EXPORT SYMBOLS = 30`、`BACKEND MANAGER C IMPLEMENTATION = NOT STARTED`。**
