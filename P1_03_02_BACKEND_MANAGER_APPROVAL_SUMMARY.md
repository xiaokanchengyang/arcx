# ARCX P1-03-02 Backend Manager 公共 API 精简审批包（Approver Summary）

> [!IMPORTANT]
> **审批状态与职责分离声明：**
> - **当前审批状态：** **`PENDING_APPROVAL`**（`READY_FOR_INDEPENDENT_REVIEW`）
> - **ABI 红线：** `ARCX_API_FROZEN = 0` · `EXPORT SYMBOLS = 30/30` · **零** `include/arcx/capability.h` · **零** `src/libarcx/backend/` · **零** `src/libarcx/capability/`
> - **职责边界：** **AGY** 负责前置实现与证据整理；**独立审查者** 负责技术复核；**项目负责人** 负责正式批准。本文档**不**构成批准签字，亦**不**授权提前编码 Backend Manager。
> - **完整设计附件：** [`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md)（530 行完整规范，含全部 C11 原型、枚举定值、`T-BM-01..15` 与 `COND-01..04` / `D-BM-20..21` 细节）

---

## 1. 拟议新增公共函数（精确 8 个：`30 -> 38`）

所属未创建头文件：`include/arcx/capability.h`（`<cplusplus>` `extern "C"` 包裹，不泄漏 `<archive.h>` / `<utf8proc.h>` / OS 平台头，继续使用 `ARCX_API` / `ARCX_CALL`）。

| # | 新增符号名 | 核心作用 | 跨线程 | 堆分配 |
|---:|---|---|---:|---|
| 1 | `arcx_capability_query_init` | 安全清零并初始化 `arcx_capability_query` 默认值 | 无全局状态 | 零 |
| 2 | `arcx_capability_query_run` | 执行 L1–L4 能力查询并返回不可变快照 `*out_report` | 否（`ctx` 单线程拥有者） | 分配快照及字符串池 |
| 3 | `arcx_capability_report_free` | 释放快照及字符串池（`NULL`-safe，禁标准 `free()`） | 释放独占快照 | 释放内存 |
| 4 | `arcx_capability_report_get_backend_count` | `O(1)` 读取快照中后端数量（`2` 或 `1`） | 只读 | 零 |
| 5 | `arcx_capability_report_get_backend_info` | 按 `index` 拷贝后端元数据快照（`struct_size` 校验） | 只读 | 零 |
| 6 | `arcx_capability_report_get_entry_count` | `O(1)` 读取快照中能力条目数量 | 只读 | 零 |
| 7 | `arcx_capability_report_get_entry` | 按 `index` 拷贝能力条目快照（`struct_size` 校验） | 只读 | 零 |
| 8 | `arcx_capability_enum_name(int32_t, int32_t)` | 9 个语义枚举域选择器转静态 `.rodata` 字面量（永不 `NULL`） | 是 | 零 |

---

## 2. 结构体 ABI 布局、生命周期与线程安全

### 2.1 ABI 固定宽度策略（`0.1` 严格匹配，跨版重编译）
全部枚举结构体字段与 `enum_name` 参数均使用固定宽度 **`int32_t`**（免疫 `-fshort-enums` 与 C/C++ enum 底层类型分歧），64 位 LP64（Linux）/ LLP64（Windows x64）下 **0 隐藏填充**：

| 结构体 | `sizeof` / `align` (x64) | 关键偏移 | `0.1` 校验规则 |
|---|---:|---|---|
| `arcx_capability_query` | **`48 B`** / `8` | `mode=12`, `backend_id=16`, `format_id=24`, `reserved=40` | `struct_size == 48`, `version == 1`, `flags == 0`, `reserved == 0` |
| `arcx_backend_info` | **`56 B`** / `8` | `backend_id=8`, `status=48`, `is_builtin=52`, `reserved=53` | `struct_size == 56`, `version in {0,1}`，否则不写任何字节 |
| `arcx_capability_entry` | **`80 B`** / `8` | `backend_id=8`, `format_id=16`, `state=32`, `eligibility=40`, `reserved0=44`, `evidence_source=48`, `eligibility_reason=64`, `reserved=72` | `struct_size == 80`, `version in {0,1}`，否则不写任何字节 |
| `arcx_capability_report` | Opaque | — | 库分配，调用方独占，仅由 `arcx_capability_report_free()` 释放 |

### 2.2 生命周期与所有权铁律
- `query` 可栈分配；`query.backend_id` 仅调用期借用（最多 `64 B`、`[a-z0-9_]` 有界扫描，禁无界 `strlen()`）。
- `report` 内部字符串全深拷贝入独占只读字符串池或静态 `.rodata`，有效期严格绑定 `report`；`report_free()` 后任何已获取的 `const char *` 立即失效。
- 任一失败路径（入参错、取消、超时、OOM、`POISONING`/`POISONED`/`QUARANTINED`/`FINALIZING`）保证 `*out_report == NULL`，无半有效报告；所有 Getter 失败时不改动输出缓冲任何字节。
- `report` 发布后完全不可变，允许重复乱序读取，与后续 `FORCE_REPROBE` 相互隔离。

### 2.3 线程安全与并发协作（底层 Coordinator 已实现并通过本地验证）
- 同一 `arcx_context *` 保持单线程拥有者；唯一允许并发跨线程调用的 Context API 为 `arcx_context_request_cancel(ctx)`。
- **Coordinator 底层同步原语已落地（`src/libarcx/coord/`，接口 `coord_internal.h` v1.1）：** 无阻塞 `mutex_lock`、无关联 Mutex 的 CondVar；统一经 `arcx_coord_mutex_lock_or_poison()` + `coord_ctrl` 原子提交准入 + 方案 B `publish_gate()` + 方案 A 线程私有 Permit + 严格 `unlock -> inc_seq -> end_commit` 顺序。
- **`OPEN-02` 红线继续有效：** `0.1` 严禁宣称支持多 `arcx_context` 并发执行用户态 ZIP 头部操作；`zip_gate_mutex` 仅串行保护 Backend Manager 内部 L4 ZIP 探针。
- **协作取消边界：** 同步第三方 `libarchive` C 调用运行中不可强行抢占或 `pthread_cancel`；取消仅在检查点、回调与无锁等待切片（`<= 5 ms`）生效。

---

## 3. L1–L4 证据层级、四种 Probe Mode 与预算/缓存契约

### 3.1 L1–L4 分层证据与防误判
- **L1（编译期宏）：** 最高 `LOW`，绝不单独证明 `SUPPORTED`。
- **L2（运行时符号与指纹）：** 任意依赖符号缺失标 `UNAVAILABLE` 并阻断外部回退探针。
- **L3（版本受限规则表）：** `LIBARCHIVE_IMPL` 规则仅限 `[3008000, 3008011]`；越界收敛 `UNKNOWN (LOW)`；`POLICY_INVARIANT`（如 `ZipCrypto WRITE = DISABLED`）恒强效。
- **L4（纯内存微型探针）：** 零磁盘、零子进程；`ARCHIVE_WARN` 按因映射；`threads=2` / `compression-level` 仅证 `OPTION_ACCEPTED`，最高 **`LIMITED`**；`STREAM_WRITE` 覆盖 4 写分支且 `ret <= 0` 或 `ret > len` 失败关闭。

### 3.2 正交分离（`D-BM-15` / `COND-01`）
- `entry.state` 仅代表**进程级固有能力**（缓存键含 `(backend, format, filter, op, feature, runtime_fingerprint, probe_proto_ver)`，**不含** `limits`）。
- `entry.eligibility` 仅代表**当前 `Context` 执行资格**；`0.1` 下 `max_threads == 1` **不**拒 `THREAD_OPTION_ACCEPTED`。

### 3.3 四种 Probe Mode（`D-BM-20` / `D-BM-21` / `COND-02`–`03`）
- **`SHALLOW (1)`：** 仅静态注册表 + L1–L3；**即便有热 L4 缓存也绝不返回 L4**。
- **`LAZY (2)`：** 展开真实 5 元组（禁 wildcard 合成不存在组合）；优先读热缓存 / 同代 Single-Flight 等待复用；**仅当恰好 `1` 个冷合格候选时才实探该 1 项**，`> 1` 个冷候选不主动跑冷 L4。
- **`FULL (3)`：** 仅限于 Query 筛选后的候选子集；复用热缓存与同代 Single-Flight，跳过不符合 `B1` 的项（保留 `UNKNOWN`）。
- **`FORCE_REPROBE (4)`：** 参数校验或初始检查点失败**不**递增 `probe_epoch`；通过后在 `cache_mutex` 下**单调不可逆递增 `probe_epoch` 一次**（后续 OOM/取消/超时**不回滚**）。全局旧 `epoch` 缓存整体失效，但实际 L4 实探仅限当前筛选子集；旧代 `in_flight` 禁写新代缓存、仅清自身 `(cache_key, start_epoch)` 槽位与预算。

### 3.4 Single-Flight、缓存提交与分级预算
- **双层提交：** Query 报告原子性（失败必 `*out_report == NULL`）与单条干净固有 L4 缓存独立提交分离；**6 类结果禁入缓存**（失败、取消、`B1` 跳过、deadline/资源中止、旧 `epoch`、指纹变化）。
- **预算模型（非 OS 硬 RSS 上限）：** 全局协作池 **`<= 32 MiB`**、单探针估算硬上限 **`<= 16 MiB`**、输出缓冲 **`<= 1 MiB`**。区分 **B1**（单探针超限/不可估 -> `UNKNOWN`, `NOT_EVALUATED`, 禁入缓存）与 **B2**（全局池暂满 -> 无锁 `sf_budget_seq + wait_slice_ms(<= 5 ms)` 等待，取消/超时返 `CANCELLED`/`RESOURCE_LIMIT` 且 `eligibility != REJECTED_RESOURCE_LIMIT`）。

---

## 4. 导出符号变更（`30 -> 38`）与 ABI 风险清单

### 4.1 精确变更
- **保持不变（现有 30 个）：** `arcx_abi_is_frozen`、`arcx_context_*` (9)、`arcx_error_*` (13)、`arcx_get_version_info`、`arcx_global_init`、`arcx_os_error_domain_name`、`arcx_resource_limits_init`、`arcx_result_status_name`、`arcx_version_numbers`、`arcx_version_string`（见 [`src/libarcx/libarcx.map`](src/libarcx/libarcx.map)）。
- **审批通过后新增（8 个）：** §1 表格中全部 `arcx_capability_*` 符号。
- **同步修改点（仅审批后执行）：** 新增 `include/arcx/capability.h`、`src/libarcx/backend/`；扩展 `src/libarcx/libarcx.map`、PE 导出白名单审计、[`tests/unit/test_coord_static_audit.cmake`](tests/unit/test_coord_static_audit.cmake) 中的 `30` 常量（改为 `38`）及 `T-BM-01..15`。

### 4.2 ABI 与工程风险评估

| 风险项 | 等级 | 缓解措施 / 当前状态 |
|---|---|---|
| `enum` 底层类型跨编译器缩窄（`-fshort-enums`） | 低 | 全部公共字段与 `enum_name` 参数改用 `int32_t` + 编译期 `_Static_assert` / `static_assert` |
| `0.1` 未冻结期结构体尺寸漂移 | 中 | 严格 `struct_size == sizeof` 精确匹配 + 跨版重编译策略（`ARCX_API_FROZEN == 0`） |
| `enum_name()` `"UNKNOWN"` 字符串歧义（`COND-04`） | 低 | 文档强制 Policy Engine 读取数值字段，禁字符串回比 |
| Windows CNG AES-128/256 运行时解密尚未实证（`OPEN-P103-02`） | 中 | 依赖构建已过，实际解密留待 `T-BM-03` / `06d` 实测前保守判定 |
| `libarchive 3.8.11` ZIP TSan 竞态（`OPEN-02`） | 中 | `0.1` 禁多 `ctx` 并发 ZIP 头部操作；内部仅串行 L4 ZIP 探针 |
| `CTX-C1` 上层生产调用方尚未集成（`M-01`） | 低 | Coordinator 内部已实现，待审批后在 Backend Manager 入口强制落实 |
| 未验证平台（ARM64 / macOS / Windows TSan / GCC Sanitizers） | 低 | 均诚实标记 `NOT_RUN` / `DEFERRED` / `NOT_SUPPORTED` |

---

## 5. 审批签署检查表（供独立审查者与项目负责人使用）

- [ ] **同意新增 8 个公共函数**（§1，符号白名单 `30 -> 38`，保持 `ARCX_API_FROZEN == 0`）
- [ ] **同意 3 张公开结构体 ABI 与所有权契约**（§2：`48 B` / `56 B` / `80 B`，`0.1` 严格匹配）
- [ ] **同意 L1–L4、正交资格、四种 Probe Mode、Single-Flight 与预算契约**（§3：`D-BM-15/20/21`, `COND-01..04`）
- [ ] **授权启动 `P1-03-02` Backend Manager C 实现**（仍禁开启归档业务读写 / 压缩 / 解压）

> **附件索引：**
> - 完整规范：[`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md)
> - Coordinator 实现与验证：[`P1_03_02_COORDINATOR_PHASE2_4_COMPLETION_REPORT.md`](P1_03_02_COORDINATOR_PHASE2_4_COMPLETION_REPORT.md)
> - Coordinator 独立审查：[`P1_03_COORDINATOR_INDEPENDENT_REVIEW.md`](P1_03_COORDINATOR_INDEPENDENT_REVIEW.md)
> - Context 外部验收包：[`P1_03_02_CONTEXT_EXTERNAL_ACCEPTANCE_PACKAGE.md`](P1_03_02_CONTEXT_EXTERNAL_ACCEPTANCE_PACKAGE.md)
