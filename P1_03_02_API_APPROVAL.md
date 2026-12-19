# ARCX `P1-03-02` Backend Manager 公共 API 审批包（API Approval Package）

- **审批状态：** **`PENDING_APPROVAL`**（`READY_FOR_INDEPENDENT_REVIEW` — **`COND-01`–`COND-04` 与 `D-BM-20`–`D-BM-21` 已全部收敛**；在取得正式独立批准前继续维持 `ARCX_API_FROZEN == 0`、`EXPORT SYMBOLS = 30` 与零 C 业务实现）
- **仓库与分支：** `https://github.com/xiaokanchengyang/arcx` · 当前审查分支 **`phase1-p1-03-02-prerequisites`**（切出于开发主干分支 `phase1-p1-02b-path-engine` 基线 `8c31ba0f149af95a0e9c70a95876fb1e12f4f240`）
- **基线证据：**
  - `P1-03-01` 历史首次 8/8 验收：`6335db885342f61d570752d106c549170ed0eaf0` · GitHub Actions Run [`49280825916`](https://github.com/xiaokanchengyang/arcx/actions/runs/49280825916)（全 **8/8 Job `PASS`**）与正式收口提交 `68184dbd96f2a3c4401bef6854535f7e34467c0d`（`ACCEPTED / PASS`）
  - `R4`–`R4-C3-F2` 收口追踪（保留历史失败）：`5b38d27`（Run [`49447105013`](https://github.com/xiaokanchengyang/arcx/actions/runs/49447105013) 6/8）、`9b39e96`（Run [`49450586106`](https://github.com/xiaokanchengyang/arcx/actions/runs/49450586106) 7/8）、`35c3c5a`（Run [`49480114681`](https://github.com/xiaokanchengyang/arcx/actions/runs/49480114681) 7/8）、`4f0bbbe`（Run [`49523356541`](https://github.com/xiaokanchengyang/arcx/actions/runs/49523356541) 6/8）、`210f47a`（Run [`49529812007`](https://github.com/xiaokanchengyang/arcx/actions/runs/49529812007) 6/8）；**`R4` 代码验证基线 `433459f3aabb139f19404639c5b9df2e088deef8`（Run [`49726913464`](https://github.com/xiaokanchengyang/arcx/actions/runs/49726913464) `8/8 PASS`）**、文档收口 `a832494`（Run [`50194513357`](https://github.com/xiaokanchengyang/arcx/actions/runs/50194513357) `8/8 PASS`）、`D-BM-21` 设计基线 `f94177d`（Run [`50206968201`](https://github.com/xiaokanchengyang/arcx/actions/runs/50206968201) `8/8 PASS`）、审前收口 `8c31ba0f149af95a0e9c70a95876fb1e12f4f240`（Run [`50282925401`](https://github.com/xiaokanchengyang/arcx/actions/runs/50282925401) `8/8 PASS`）与前置分支基线 `85a4a29` / `0379717` / `15e1231` / `5f0d230`（Run [`50431254714`](https://github.com/xiaokanchengyang/arcx/actions/runs/50431254714) `8/8 PASS`），正式收口与前置审查材料见 [`P1-03-01-R4-CLOSE.md`](P1-03-01-R4-CLOSE.md)、[`P1-03-02-EXTERNAL-REVIEW.md`](P1-03-02-EXTERNAL-REVIEW.md)、[`P1_03_02_PRE_REVIEW_PACKAGE.md`](P1_03_02_PRE_REVIEW_PACKAGE.md) 与 [`P1_03_02_PREREQUISITE_REVIEW.md`](P1_03_02_PREREQUISITE_REVIEW.md)（**正式批准仍严格为 `PENDING_APPROVAL`**）
  - 设计与 `P1-05` 基线：`df91476f` (`48944499124`) -> `c5e8cb7a0d02cfc0ceecfcdbff07bd04371766bc` (`P1-05` Run [`49996390293`](https://github.com/xiaokanchengyang/arcx/actions/runs/49996390293) `8/8 PASS`) / `660a7bd442e0bdc834d399e4dce93fc39dbc59ba` (Run [`49998876647`](https://github.com/xiaokanchengyang/arcx/actions/runs/49998876647) `8/8 PASS`) · 协同设计文档：[`P1_03_BACKEND_MANAGER_DESIGN.md`](P1_03_BACKEND_MANAGER_DESIGN.md)、[`BACKEND_MANAGER_ARCHITECTURE.md`](docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md)、[`ADR-0012-backend-manager.md`](docs/decisions/ADR-0012-backend-manager.md)、[`DECISION_LOG.md`](tests/phase1/p1_03_design/DECISION_LOG.md)（`D-BM-01`–`D-BM-21`）、[`DEPENDENCY_FEASIBILITY.md`](tests/phase1/p1_03_design/DEPENDENCY_FEASIBILITY.md)、[`TEST_MATRIX.md`](tests/phase1/p1_03_design/TEST_MATRIX.md)
- **当前 ABI 门禁状态：**
  - **`ARCX_API_FROZEN == 0`**（[version.h](include/arcx/version.h#L26)，`1.0` 发布前永不冻结）；
  - 当前导出符号精确维持 **30/30**（未创建 `include/arcx/capability.h`、`src/libarcx/capability/` 或 `src/libarcx/backend/`，未修改 `libarcx.map` 或 PE 白名单）；
  - **审批门禁（`C2-05`）：** 本审批包须经外部独立复审明确批准后，方可授权开启 `P1-03-02`（写入 `include/arcx/capability.h`、实现 L1–L4 只读能力探测，并将正式白名单从 **30** 扩展为 **38**）。

---

## 目录

1. [B1：八个拟议公共函数完整 C11 原型清单与行为契约](#1-b1八个拟议公共函数完整-c11-原型清单与行为契约)
2. [B2：完整结构体 ABI 布局、保留字段与全枚举审计表](#2-b2完整结构体-abi-布局保留字段与全枚举审计表)
3. [B3：对象生命周期、分配责任与所有权矩阵](#3-b3对象生命周期分配责任与所有权矩阵)
4. [B4：固有能力状态与 Context 执行资格正交分离（`D-BM-15`）](#4-b4固有能力状态与-context-执行资格正交分离d-bm-15)
5. [B5：线程安全、跨线程取消与分级资源预算模型](#5-b5线程安全跨线程取消与分级资源预算模型)
6. [B6：L1–L4 四层能力探测证据分层与防误判规则](#6-b6l1l4-四层能力探测证据分层与防误判规则)
7. [B7：`T-BM-01`～`T-BM-15` 完整测试契约映射表](#7-b7t-bm-01t-bm-15-完整测试契约映射表)
8. [B8：开放问题、未冻结条款与外部审批签署检查表](#8-b8开放问题未冻结条款与外部审批签署检查表)

---

## 1. B1：八个拟议公共函数完整 C11 原型清单与行为契约

所有拟议符号均归属未创建之头文件 `include/arcx/capability.h`（`<cplusplus>` `extern "C"` 包裹，严格不包含 `<archive.h>`、`<utf8proc.h>` 或 OS 平台头），继续使用 [export.h](include/arcx/export.h) 中的 `ARCX_API` / `ARCX_CALL`，依赖 [types.h](include/arcx/types.h) 与 [error.h](include/arcx/error.h)，前置声明 [context.h](include/arcx/context.h) 中的 `arcx_context`（或 `#include "arcx/context.h"`）。

> **通用输出错误约定（与 `include/arcx/error.h` 一致）：** 凡接收 `arcx_error **out_err` 参数的函数，若 `out_err != NULL`，**进入函数第一步立即执行 `*out_err = NULL`**；仅在返回非 `ARCX_STATUS_OK` 时分配故障对象写入 `*out_err`（OOM 时 `*out_err` 可保持 `NULL`，返回值仍忠实报告失败状态）。

### 1.1 符号总表（精确 **8** 个新增符号：`30 -> 38`）

| 序号 | 符号名称 | 类别 | 是否可跨线程 | 堆分配行为 |
|---:|---|---|---:|---|
| 1 | `arcx_capability_query_init` | 查询结构体初始化 | 无全局状态 | 零堆分配 |
| 2 | `arcx_capability_query_run` | 核心能力查询与探测快照生成 | **否**（`ctx` 单线程拥有者） | 分配 `*out_report` 及其内部字符串池 |
| 3 | `arcx_capability_report_free` | 快照及字符串池释放 | 只释放调用方独占快照 | 释放内存（`NULL`-safe） |
| 4 | `arcx_capability_report_get_backend_count` | 快照后端计数读取 | 同报告可多只读读，但通常单拥有者读取 | 零堆分配 |
| 5 | `arcx_capability_report_get_backend_info` | 拷贝后端元数据快照 | 同上（只读拷贝至调用方结构体） | 零堆分配 |
| 6 | `arcx_capability_report_get_entry_count` | 快照能力条目计数读取 | 同上 | 零堆分配 |
| 7 | `arcx_capability_report_get_entry` | 拷贝能力条目快照 | 同上（只读拷贝至调用方结构体） | 零堆分配 |
| 8 | `arcx_capability_enum_name` | 枚举值静态常量字符串映射 | **是**（纯 `.rodata` 字面量查找） | 零堆分配 |

---

### 1.2 逐函数完整 C11 原型与契约规范

#### `(1) arcx_capability_query_init`

```c
ARCX_API arcx_result_status ARCX_CALL arcx_capability_query_init(
    arcx_capability_query *query,
    uint32_t struct_size,
    arcx_error **out_err
);
```

- **输入参数：**
  - `query`：指向调用方栈或堆分配的 `arcx_capability_query` 缓冲（不可为 `NULL`）。
  - `struct_size`：必须精确等于 `(uint32_t)sizeof(arcx_capability_query)`。
  - `out_err`：可选错误输出指针（可为 `NULL`）。
- **输出参数：**
  - 成功时将 `*query` 全字节清零后设置默认安全查询：`struct_size = sizeof(arcx_capability_query)`、`version = ARCX_API_DRAFT_VERSION`（`1u`）、`flags = 0u`、`mode = ARCX_CAP_PROBE_LAZY`、`backend_id = NULL`、`format_id = ARCX_FMT_ANY`、`filter_id = ARCX_FLT_ANY`、`operation = ARCX_CAP_OP_ANY`、`feature = ARCX_CAP_FEAT_ANY`、`reserved[8] = {0}`。
- **返回值：**
  - `ARCX_STATUS_OK`（`*out_err == NULL`）；
  - `ARCX_STATUS_ERROR`（`ARCX_ERR_INVALID_ARGUMENT`）。
- **失败行为：** 当 `query == NULL` 或 `struct_size != (uint32_t)sizeof(arcx_capability_query)` 时，**绝不向 `query` 写入任何字节**，写入 `*out_err`（`ARCX_ERR_INVALID_ARGUMENT`）并返回 `ARCX_STATUS_ERROR`。
- **生命周期与线程约定：** 纯同步结构体初始化；无状态、无全局变量写操作。

---

#### `(2) arcx_capability_query_run`

```c
ARCX_API arcx_result_status ARCX_CALL arcx_capability_query_run(
    arcx_context *ctx,
    const arcx_capability_query *query,
    arcx_capability_report **out_report,
    arcx_error **out_err
);
```

- **输入参数：**
  - `ctx`：存活的调用方拥有之 `arcx_context *`（不可为 `NULL`；`0.1` 严禁多线程并发使用同一个 `ctx`，回调中禁重入）。
  - `query`：指向已初始化查询配置的指针；若为 `NULL`，等效使用默认查询（`mode = ARCX_CAP_PROBE_LAZY`、`backend_id = NULL`、四维全 `*_ANY = 0`、`flags = 0`）。
  - `out_report`：接收新分配快照句柄的输出地址（不可为 `NULL`；函数入口在校验前先置 `*out_report = NULL`）。
  - `out_err`：可选错误输出指针（入口先置 `*out_err = NULL`）。
- **参数校验规则：**
  1. `ctx == NULL` 或 `out_report == NULL` -> `ARCX_STATUS_ERROR`（`ARCX_ERR_INVALID_ARGUMENT`）。
  2. 若 `query != NULL`：
     - `query->struct_size != sizeof(arcx_capability_query)` 或 `query->version != ARCX_API_DRAFT_VERSION` -> `ARCX_ERR_INVALID_ARGUMENT`；
     - `query->flags != 0u` 或任意 `query->reserved[i] != 0u` -> `ARCX_ERR_INVALID_ARGUMENT`；
     - `query->mode` 不在 `{SHALLOW, LAZY, FULL, FORCE_REPROBE}`（含 `ARCX_CAP_PROBE_UNSPECIFIED == 0`） -> `ARCX_ERR_INVALID_ARGUMENT`；
       - **四种 `Probe Mode` 固定行为契约（`COND-03`, `D-BM-20`, `D-BM-21`）：**
         1. **`ARCX_CAP_PROBE_SHALLOW`：** 仅执行静态注册表 + L1 + L2 + L3，**绝不主动执行 L4**；**即使全局固有缓存中已有某条目的 L4 热结果，`SHALLOW` 也绝不返回热 L4 结果（严格只返 L1–L3 状态）**，查询结果完全确定且不受先前是否执行过 `FULL` 或 `LAZY` 影响；
         2. **`ARCX_CAP_PROBE_LAZY`：** 首先按 Query 四维过滤条件从静态候选矩阵 `k_libarchive_candidates[]` 展开具体 5 元组 **`(backend, format, filter, operation, feature)`**（**禁由 wildcard 合成不存在组合**）；优先读取当前运行态指纹 + 当前 `probe_epoch` 的有效热 L4 缓存；遇同代 `(cache_key, current_epoch)` 已有 `in_flight` 槽位时遵循 **Single-Flight**（先记录 `sf_budget_seq` 并释放 `cache_mutex`，随后通过无锁 `wait_slice_ms(<= 5 ms)` + `lock_or_poison` 可取消/受 deadline 约束等待复用结果，**绝不启动重复 L4 探针**）；**仅当筛选后恰好存在 `1` 个无热缓存且无同代 `in_flight` 的冷 L4 合格候选项时，才允许运行该 1 项的冷 L4**；若存在 **多个（`> 1`）** 符合 L4 条件的冷候选项，**禁止因一次宽泛/`ANY` 查询而启动多个冷探针**（多候选查询仅返回已有有效热缓存结果、已有同代 `in_flight` 复用结果与其他候选的 L1–L3 结果）；`0` 合格冷候选项时不启动 L4；
         3. **`ARCX_CAP_PROBE_FULL`：** **严格限于本次 Query 筛选后的候选集合**，绝不探测候选集合之外的格式/过滤器/操作；当前 `epoch`+指纹有效缓存直接复用，同代 `(cache_key, current_epoch)` 已有活跃 `in_flight` 时遵循 **Single-Flight** 等待并复用结果（禁启动重复 L4 探针），其余全部符合 L4 条件且尚无有效缓存的候选项均执行 L4；对不符合 L4 资源约束（B1）的候选项跳过并保留 `UNKNOWN`（禁伪造结论）；每个探针完结立即释放预算预留，全局 `32 MiB` 预算暂满时通过无互斥依赖的 `sf_budget_seq + wait_slice_ms(<= 5 ms)` 等待（禁忙等、禁 CondVar 锁重取）；`ctx` 取消、整体超时、OOM 或 `POISONING`/`POISONED` 必令整个 Query 失败并保证 `*out_report == NULL`（Query 报告原子性与单条固有能力缓存独立提交区分见下）；
         4. **`ARCX_CAP_PROBE_FORCE_REPROBE`（`D-BM-21` 不可逆提交点 & 全局失效 vs 局部探测）：**
            - 参数校验失败或初始 `arcx_context_check_checkpoint()` 失败：**严禁**递增全局 `probe_epoch`；
            - 参数校验与初始检查点均通过后，在统一 `cache_mutex` 同步下**单调、唯一递增全局 `probe_epoch` `1` 次**——该递增即构成**不可逆提交点**（并发多次 `FORCE_REPROBE` 严格序列化单增）；此后若发生后续 OOM、取消或整体 deadline 超时，**严禁回滚 `probe_epoch`**；
            - **全局缓存失效 vs Query 探测范围：** 递增 `probe_epoch` 使全局**所有**格式/过滤器的旧 `epoch` 缓存整体失效（含本次 Query 未筛选到的候选项——旧代缓存永不重激活，后续针对未选候选项的 `LAZY` 查询必 cache miss），而实际 L4 实探**严格仅限于当前 `FORCE_REPROBE` Query 筛选出的候选子集**（不主动探测未选候选项），对筛选候选集执行与 `FULL` 等价的探测策略；
            - 旧代 `in_flight` 探针可完成但**禁写新代缓存**，且**仅允许清理自身 `(cache_key, start_epoch)` 槽位**与自身预算（绝不删改、覆盖或误唤醒新代同键槽位），新代探针无需等待旧代结束即可登记运行；既已交付的旧 `arcx_capability_report` 独立不可变快照继续有效，不受 `epoch` 递增破坏。*(注：Coordinator 全部加锁与提交受 [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md) §4 `lock_or_poison` + `coord_ctrl` 原子准入保护。)*
     - `query->backend_id != NULL`（**`COND-04` 有界校验固定规则**）：最大允许长度 **`64` 字节**，允许字符严格限定为 **`[a-z0-9_]`**；实现必须采用至多 `65` 字节的有界扫描（**禁止不受限制的 `strlen()`**）；空串 `""`、长度 `> 64` 字节、非 ASCII 字节（`>= 0x80`）或含 `[a-z0-9_]` 以外字符一律拒为 `ARCX_ERR_INVALID_ARGUMENT`；通过字符与长度校验后再精确匹配静态注册表，未匹配已注册后端同样返回 `ARCX_ERR_INVALID_ARGUMENT`；
     - `format_id`、`filter_id`、`operation`、`feature` 必须落在各自合法定义值（`*_ANY = 0` 允许，`*_INVALID = 0x7FFFFFFF`、未定义整数值及 `EXT_BASE = 1000` 全部拒为 `ARCX_ERR_INVALID_ARGUMENT`）；其中 `(ARCX_FMT_NONE, ARCX_FLT_NONE)` 及其他合法但非 `0.1` 候选之不存在格式组合返回 `ARCX_STATUS_OK` 且 **`entry_count == 0`**（严禁由通配规则合成不存在组合，详见 §2.4）。
  3. **时间起点获取与初始检查点（`CTX-C1` 强制前置规则）：** 因 `arcx_context` 为严格不透明类型，必须先在栈上调用 `arcx_context_get_limits(ctx, &limits, out_err)` 安全读取 `limits`；当 `limits.max_elapsed_ms > 0u` 时，必须先调 `start_ns = arcx_context_monotonic_now_ns()`，若 `start_ns == 0u` 则**立即 fail-closed 返回 `ARCX_STATUS_ERROR`（`ARCX_ERR_INTERNAL`）**，**绝不允许**将 `start_ns == 0u` 传给 `arcx_context_check_checkpoint()` 导致悄然跳过 deadline 检查；参数与 `start_ns` 合法后立即调用 `arcx_context_check_checkpoint(ctx, start_ns, out_err)`：若 `ctx` 已取消返回 `ARCX_STATUS_CANCELLED`（`ARCX_ERR_CANCELLED`），若单调时钟失败返回 `ARCX_STATUS_ERROR`（`ARCX_ERR_INTERNAL`），若已达超时阈值返回 `ARCX_STATUS_ERROR`（`ARCX_ERR_RESOURCE_LIMIT`）。
- **返回值：**
  - `ARCX_STATUS_OK`：成功产生独立不可变快照 `*out_report != NULL`（`*out_err == NULL`）。*注：即便 `libarchive` 未链接/缺失（`archive_version_number() == 0`），只要查询流程正常执行，仍返 `ARCX_STATUS_OK`，并将对应后端与条目诚实标为 `UNAVAILABLE`（`T-BM-02`）。*
  - `ARCX_STATUS_CANCELLED`：检查点、等待 `BudgetPool` 或等待 `arcx_zip_probe_gate` 期间观测到取消请求（`*out_report == NULL`，`*out_err` 为 `ARCX_ERR_CANCELLED`）。
  - `ARCX_STATUS_ERROR`：入参非法（`ARCX_ERR_INVALID_ARGUMENT`）、超时超限（`ARCX_ERR_RESOURCE_LIMIT`）、OOM 或时钟/内部异常（`ARCX_ERR_INTERNAL`）；`*out_report` 保证保持 `NULL`。
- **失败清理与双层提交语义（`D-BM-21` & 第七轮 `coord_ctrl` + `FINALIZING` + 方案 B 收口）：**
  1. **Query 报告原子性：** 任一 OOM、取消、deadline 超时、协调器 `POISONING`/`POISONED`/`QUARANTINED`/`FINALIZING` 或内部错误退出路径必须保证返非 `OK`、**`*out_report == NULL`**（入口首行在 `out_report != NULL` 下置 `NULL`；严禁交付半有效报告）、销毁全部临时 `struct archive *`；健康或 `DRAINING` 清理态下通过 **方案 A 线程私有 `arcx_coord_commit_permit` (`CLEANUP`)** + `arcx_coord_mutex_lock_or_poison()` 回滚当前 Query 预留的 `active_probe_budget_bytes` 与自有 `in_flight` `(cache_key, start_epoch)` 槽位，严格遵守 **`unlock(mutex) -> inc_seq(sf_budget_seq / zip_gate_seq / drain_seq) -> end_commit(&permit)`**（若无锁读 `coord_ctrl` 见 `POISONING`/`POISONED`/`QUARANTINED`/`FINALIZING`，**绝不调用阻塞 `mutex_lock`、绝不触碰故障锁、绝不对不确定锁调 `unlock`**，详见 [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md) §4–§5 与 [`P1_03_02_ROUND7_FINAL_REVIEW.md`](P1_03_02_ROUND7_FINAL_REVIEW.md)；既已交付的旧 `report` 快照仍可只读及释放）；
  2. **固有能力缓存独立提交与方案 B 报告发布：** 已经完整执行并验证成功的**单个** L4 探针结果属于独立固有能力事实；在同时满足：**a)** 探针自身完整成功；**b)** 未收到取消；**c)** 未发生资源错误；**d)** `start_epoch == current_epoch`；**e)** `runtime_fingerprint` 仍匹配；**f)** 对应 `(cache_key, epoch)` 槽位仍归当前探针所有；**g)** **先取得 `ACTIVE` 提交许可 `arcx_coord_begin_commit(c, 0, &permit)`（仅 `ACTIVE` 且 `commits < ACTIVE_COMMITS_MAX` 方递增；方案 A 线程私有栈上 Permit），再经 `arcx_coord_mutex_lock_or_poison(cache_mutex, ...)` 入锁写入**，并在 `unlock -> inc_seq -> end_commit` 后由 **`arcx_coord_publish_gate()`（`ARCX_COORD_GET_STATE(load_seq(&c->coord_ctrl)) == ARCX_COORD_ACTIVE`，唯一逻辑线性化点 `T_publish` — 方案 B；宿主内存释放/重初始化须由外部 Option A join 保护）** 确认交付私有自包含不可变 `*out_report`；`T_poisoned_terminal` 后共享 Coordinator 状态零写入，未通过 `T_publish` 者释放 `built_report` 保持 `*out_report == NULL`。
  3. **严禁写入全局缓存的六类结果：** 探针失败结果、被取消的结果、因 `B1` 资源拒入跳过的结果、因 deadline/资源错误中止的结果、`start_epoch != current_epoch` 旧 `epoch` 结果、指纹已变化的结果。
  4. **`epoch` 提交点不变量：** `LAZY`/`FULL` 失败以及 `FORCE_REPROBE` 参数/初始检查点失败不改变 `probe_epoch`；`FORCE_REPROBE` 通过初始检查点并完成 `probe_epoch` 递增后的任何失败均不得回滚 `probe_epoch`。

---

#### `(3) arcx_capability_report_free`

```c
ARCX_API void ARCX_CALL arcx_capability_report_free(
    arcx_capability_report *report
);
```

- **输入参数：** `arcx_capability_report *report`（允许 `NULL`）。
- **行为与所有权：** 释放快照结构、后端记录数组、能力条目数组及其深拷贝字符串池。传入 `NULL` 安全无操作。调用方**严禁**对 `report` 调用标准库 `free()`。调用后，所有此前从该 `report` 中获取的 `arcx_backend_info` / `arcx_capability_entry` 内 `const char *` 字段指针立即失效。

---

#### `(4) arcx_capability_report_get_backend_count`

```c
ARCX_API size_t ARCX_CALL arcx_capability_report_get_backend_count(
    const arcx_capability_report *report
);
```

- **输入/输出：** 传入只读 `report`；`report == NULL` 返回 `0`。
- **行为：** `O(1)` 只读返回本次快照收录的后端元数据条数（`query.backend_id == NULL` 时为全静态注册表个数 `2`，包含 `libarchive` 与 `external_process [DEFERRED]`；按 `backend_id` 过滤时为 `1`）。无堆分配，不修改对象状态。

---

#### `(5) arcx_capability_report_get_backend_info`

```c
ARCX_API arcx_result_status ARCX_CALL arcx_capability_report_get_backend_info(
    const arcx_capability_report *report,
    size_t index,
    arcx_backend_info *out_info,
    arcx_error **out_err
);
```

- **前置初始化契约（与 `arcx_context_get_limits` 对齐）：** 调用方在调用前**必须**设置 `out_info->struct_size = (uint32_t)sizeof(arcx_backend_info)` 且 `out_info->version` 为 `0u` 或 `ARCX_API_DRAFT_VERSION`（推荐清零整个结构体后再置 `struct_size` 与 `version`）。
- **失败行为：** 当 `report == NULL`、`out_info == NULL`、`index >= backend_count`、`out_info->struct_size != sizeof(arcx_backend_info)` 或 `out_info->version` 不合法时，不修改 `*out_info` 任何字节，置 `*out_err` 为 `ARCX_ERR_INVALID_ARGUMENT` 并返回 `ARCX_STATUS_ERROR`。
- **成功行为：** 零堆分配将第 `index` 个后端元数据填入 `*out_info`，各 `const char *` 指针均指向 `report` 内部只读字符串池或静态常量字面量（非 `NULL`，空语义用 `""`）。支持同索引或不同索引任意次重复读取。

---

#### `(6) arcx_capability_report_get_entry_count`

```c
ARCX_API size_t ARCX_CALL arcx_capability_report_get_entry_count(
    const arcx_capability_report *report
);
```

- **输入/输出：** `report == NULL` 返回 `0`；否则 `O(1)` 只读返回快照中的能力条目数量，零堆分配，绝不失败。

---

#### `(7) arcx_capability_report_get_entry`

```c
ARCX_API arcx_result_status ARCX_CALL arcx_capability_report_get_entry(
    const arcx_capability_report *report,
    size_t index,
    arcx_capability_entry *out_entry,
    arcx_error **out_err
);
```

- **前置初始化契约：** 调用前**必须**置 `out_entry->struct_size = (uint32_t)sizeof(arcx_capability_entry)` 且 `out_entry->version` 为 `0u` 或 `ARCX_API_DRAFT_VERSION`。
- **失败行为：** `report == NULL`、`out_entry == NULL`、`index >= entry_count`、`struct_size` 或 `version` 不匹配时，不向 `*out_entry` 写入任何字节，置 `*out_err` 为 `ARCX_ERR_INVALID_ARGUMENT` 并返回 `ARCX_STATUS_ERROR`。
- **成功行为与输出不变量：**
  - 零堆分配写入第 `index` 条记录（**允许任意次反复读取同一条目**）；
  - 输出条目中的 `format_id`、`filter_id`、`operation`、`feature` **绝对不包含 `*_ANY (0)` 或 `*_INVALID (0x7FFFFFFF)`**；
  - `backend_id`、`evidence_source`、`reason`、`eligibility_reason` 保证非 `NULL`（无拒绝原因时 `eligibility_reason == ""`），且有效期严格绑定所属 `report`。

---

#### `(8) arcx_capability_enum_name`（`D-BM-19`）

```c
ARCX_API const char * ARCX_CALL arcx_capability_enum_name(
    int32_t kind,
    int32_t value
);
```

- **输入参数：** `kind`（`int32_t` 固定宽度 ABI 传参，语义常量来自 `arcx_cap_enum_kind` `{1..9}`，代表 **9 个可查询语义值域的选择器**而非第 10 个能力被查域）、`value`（`int32_t` 固定宽度值，语义常量来自对应枚举）。调用方即使使用 `-fshort-enums`（如 GCC/Clang 缩窄 `arcx_cap_enum_kind` 至 `1` 字节）编译，传参仍遵循 C 默认整数提升/`int32_t` ABI 与库侧 100% 二进制一致，彻底杜绝函数参数枚举宽度分歧！
- **内部校验与输出行为：** 函数内部严格验证 `kind` 属于 `[1..9]`；纯静态只读 `.rodata` 字面量查表，**线程安全、零堆分配、永不返回 `NULL`**：
  - `*_ANY (0)` -> `"ANY"`（仅存在于 `FORMAT`/`FILTER`/`OPERATION`/`FEATURE`）；
  - `*_NONE` -> `"NONE"`（对应 `FORMAT`/`FILTER`/`CONFIDENCE`；注意 `CONFIDENCE_NONE == 0`，`FORMAT_NONE`/`FILTER_NONE == 1`）；
  - `*_INVALID (0x7FFFFFFF)` -> `"INVALID"`（对应 `FORMAT`/`FILTER`/`OPERATION`/`FEATURE`）；
  - 合法定义枚举值 -> 返回其固定大写/规范 ASCII 字面量（如 `"TAR_PAX"`、`"ZSTD"`、`"SUPPORTED"`、`"LIMITED"`、`"ELIGIBLE"`）；
  - **未定义的 `kind`（`kind < 1 || kind > 9`）或对应域内未映射/越界 `value`（如传给 `STATE` 的 `-1`、`99` 或 `0x7FFFFFFF`）**：统一返回 `"UNKNOWN"`，与 [error.c](src/libarcx/core/error.c) 中 `arcx_result_status_name()` / `arcx_error_category_name()` 保持 100% 一致约定。**明确契约边界（`COND-04`）：** `arcx_capability_enum_name()` 返回 `"UNKNOWN"` 同时覆盖合法的 `ARCX_CAP_STATE_UNKNOWN (0)` 与未映射/非法输入，因此它**不能**唯一标识原始枚举值；调用方（如 Policy Engine）必须直接读取 `arcx_capability_entry` / `arcx_backend_info` 中的数值字段进行逻辑分支，严禁通过字符串回比判断状态。

---

## 2. B2：固定公共 ABI 布局、`struct_size`/`version` 策略与全枚举审计表（`D-BM-18`）

### 2.1 `struct_size` 与 `version` 最终兼容性策略（消除规则冲突）

> **最终工程决策（`0.1` 未冻结期严格尺寸精确匹配 + 重编译策略，`ARCX_API_FROZEN == 0`）：**
> 在 `ARCX_API_FROZEN == 0` 的 `0.1` Core Skeleton 阶段，**明确不宣称也不实现“无需重新编译即可跨草案版本混用不同长度结构体（向后前缀读 + 尾部补零）”的二进制 ABI 兼容**；与 [version.h](include/arcx/version.h) (`arcx_get_version_info`) 及 [context.h](include/arcx/context.h) (`arcx_context_create` / `arcx_context_get_limits`) 保持彻底一致，采用 **严格尺寸匹配（Exact-Match）+ 跨版重编译策略**：

1. **输入结构体（`arcx_capability_query`）规则：**
   - 调用方必须使用同版头文件编译，并经 `arcx_capability_query_init()` 或显式清零后严格满足：
     - `query->struct_size == (uint32_t)sizeof(arcx_capability_query)`（`48` 字节 @ x64 LP64/LLP64）；
     - `query->version == ARCX_API_DRAFT_VERSION`（`1u`）；
     - `query->flags == 0u` 且 `query->reserved[0..7]` 全为 `0u`。
   - **失败闭环：** 任何更小、更大或版本/保留位不匹配的 `arcx_capability_query` **一律立即失败关闭**，返回 `ARCX_STATUS_ERROR`（`ARCX_ERR_INVALID_ARGUMENT`）。若未来 `0.x` 草案扩展字段，须同步递增结构体尺寸并要求调用方重编译。
2. **输出结构体（`arcx_backend_info`、`arcx_capability_entry`）规则：**
   - 调用方**必须**按当前头文件预先清零输出缓冲并设置 `out->struct_size = (uint32_t)sizeof(out_struct)` 与 `out->version = 0u` 或 `ARCX_API_DRAFT_VERSION`（`1u`）。
   - Getter 函数（`get_backend_info` / `get_entry`）写入前先严格校检 `out->struct_size == (uint32_t)sizeof(out_struct)` 与 `out->version in {0u, 1u}`：
     - 不匹配则**拒绝写入任何字节**，保持调用方缓冲区原样不变并返回 `ARCX_STATUS_ERROR`（`ARCX_ERR_INVALID_ARGUMENT`）；
     - 匹配则将输出 `out->version` 统一写为 `ARCX_API_DRAFT_VERSION`（`1u`），将所有显式保留位（`reserved[]`/`reserved0`）全数清零，并填充所有字段。
3. **未来 `1.0` ABI 冻结期演进说明（仅作 Phase 6 规划，不在 `0.1` 生效）：** 只有当 Phase 6 将 `ARCX_API_FROZEN` 改为 `1` 时，才会为已冻结版本 `vN` 锁定历史最小尺寸表 `ARCX_<STRUCT>_V1_SIZE` 与尾部新增字段零扩展规则；在此之前，`0.1` 绝不留含糊的双轨兼容承诺。

---

### 2.2 固定宽度 ABI 布局评估（GCC / Clang / MSVC 跨编译器一致）

#### 为什么公开结构体字段改用固定宽度 `int32_t`，而保留 `enum` 作为语义常量？

1. **C11 / C++17 `enum` 底层表示跨编译器风险：** 依据 `ISO C11 6.7.2.2p4`，`enum` 底层整数类型由实现定义——部分编译器或 `-fshort-enums` 会把最大值为 `5`/`10` 的 `arcx_cap_state`、`arcx_cap_confidence`、`arcx_cap_eligibility`、`arcx_backend_status` 缩窄为 `1` 字节；同时当某枚举包含 `0x7FFFFFFF` 时，GCC/Clang 与 MSVC 对其无符号/有符号底层类型归属亦可能存在差异。
2. **最终裁定（与 `include/arcx/error.h` 中 `int32_t code` 路线一致）：**
   - 所有公开 ABI 结构体中的枚举成员字段统一使用 **`int32_t`**（精确 `4` 字节、`_Alignof == 4`、明确有符号 32 位二进制补码）；
   - 全部 9 组语义枚举值均落在 `[0, 0x7FFFFFFF]`（严格位于 `INT32_MAX` 之内），C11 与 C++17 调用方直接写 `q.format_id = ARCX_FMT_ZIP;` 或 `if (e.state == ARCX_CAP_STATE_SUPPORTED)` **零 `-Wconversion` / `-Wsign-compare` 告警**（已在 GCC `16.2.1` 与 Clang `23.1.7` `-std=c11`/`-std=c++17 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror` 实测零告警通过）；
   - 在头文件同步静态断言每一个枚举类型满足 `sizeof(enum_t) <= sizeof(int32_t)`（正常无 `-fshort-enums` ABI 下为 `4`），并由结构体内部 `int32_t` 确保即便某消费者误传 `-fshort-enums` 也**绝不改变结构体任何偏移或尺寸**；
   - **主目标 ABI（64-bit `x86_64` SysV LP64 [Linux GCC/Clang] & Windows x64 LLP64 [MSVC/Clang]）：** 两者 `uint32_t` / `int32_t` 均为 `4 B`、`const char *` 均为 `8 B`（`align 8`），三张公开结构体 **完全消除所有编译器隐式尾部或中间填充空洞（0 隐藏 padding bytes）**！*(注：次级 32 位 ILP32 平台指针为 `4 B`，通过 `#if UINTPTR_MAX == UINT64_MAX` / `sizeof(void*) == 8` 条件守卫静态断言，避免误伤 32 位编译。)*

#### 1) `arcx_capability_query`（输入描述符：`sizeof == 48`, `_Alignof == 8` @ 64-bit，0 隐藏填充）

```c
typedef struct arcx_capability_query {
    uint32_t struct_size;            /* offset  0 (4B): MUST == sizeof(arcx_capability_query) */
    uint32_t version;                /* offset  4 (4B): MUST == ARCX_API_DRAFT_VERSION (1u) */
    uint32_t flags;                  /* offset  8 (4B): MUST == 0u in 0.1 */
    int32_t  mode;                   /* offset 12 (4B): arcx_cap_probe_mode; MUST in [1..4] (0 rejected) */
    const char *backend_id;          /* offset 16 (8B): NULL = all; borrowed NUL ASCII ("" rejected) */
    int32_t  format_id;              /* offset 24 (4B): arcx_format_id; ANY(0) allowed in query */
    int32_t  filter_id;              /* offset 28 (4B): arcx_filter_id; ANY(0) allowed in query */
    int32_t  operation;              /* offset 32 (4B): arcx_cap_operation; ANY(0) allowed in query */
    int32_t  feature;                /* offset 36 (4B): arcx_cap_feature; ANY(0) allowed in query */
    uint8_t  reserved[8];            /* offset 40 (8B): MUST be all zero bytes */
} arcx_capability_query;             /* total  48B (8B aligned) */
```

#### 2) `arcx_backend_info`（输出后端信息：`sizeof == 56`, `_Alignof == 8` @ 64-bit，0 隐藏填充）

```c
typedef struct arcx_backend_info {
    uint32_t struct_size;            /* offset  0 (4B): Caller sets sizeof(arcx_backend_info) */
    uint32_t version;                /* offset  4 (4B): Caller sets 0u or 1u; lib writes 1u */
    const char *backend_id;          /* offset  8 (8B): Report-owned NUL string */
    const char *display_name;        /* offset 16 (8B): Report-owned NUL string */
    const char *compile_version;     /* offset 24 (8B): Report-owned L1 string ("" if none) */
    const char *runtime_version;     /* offset 32 (8B): Report-owned L2 string ("" if unavail) */
    const char *runtime_fingerprint; /* offset 40 (8B): Report-owned L2 digest fingerprint */
    int32_t  status;                 /* offset 48 (4B): arcx_backend_status [0..2] */
    uint8_t  is_builtin;             /* offset 52 (1B): 1 = builtin static candidate, 0 = deferred */
    uint8_t  reserved[3];            /* offset 53 (3B): Zeroed by getter on output (no tail hole) */
} arcx_backend_info;                 /* total  56B (8B aligned) */
```

#### 3) `arcx_capability_entry`（输出单条能力 + 独立资格：`sizeof == 80`, `_Alignof == 8` @ 64-bit，0 隐藏填充）

```c
typedef struct arcx_capability_entry {
    uint32_t struct_size;            /* offset  0 (4B): Caller sets sizeof(arcx_capability_entry) */
    uint32_t version;                /* offset  4 (4B): Caller sets 0u or 1u; lib writes 1u */
    const char *backend_id;          /* offset  8 (8B): Report-owned NUL string */
    int32_t  format_id;              /* offset 16 (4B): arcx_format_id; NEVER ANY(0)/INVALID */
    int32_t  filter_id;              /* offset 20 (4B): arcx_filter_id; NEVER ANY(0)/INVALID */
    int32_t  operation;              /* offset 24 (4B): arcx_cap_operation; NEVER ANY(0)/INVALID */
    int32_t  feature;                /* offset 28 (4B): arcx_cap_feature; NEVER ANY(0)/INVALID */
    int32_t  state;                  /* offset 32 (4B): arcx_cap_state [0..5] (intrinsic only) */
    int32_t  confidence;             /* offset 36 (4B): arcx_cap_confidence [0..3] */
    int32_t  eligibility;            /* offset 40 (4B): arcx_cap_eligibility [0..2] */
    uint32_t reserved0;              /* offset 44 (4B): Explicit 8B align pad; zeroed on output */
    const char *evidence_source;     /* offset 48 (8B): Report-owned NUL string */
    const char *reason;              /* offset 56 (8B): Report-owned NUL string */
    const char *eligibility_reason;  /* offset 64 (8B): Report-owned NUL string ("" unless limited) */
    uint8_t  reserved[8];            /* offset 72 (8B): Zeroed by getter on output */
} arcx_capability_entry;             /* total  80B (8B aligned) */
```

#### 4) `arcx_capability_report`（Opaque 快照）与 C11 / C++17 编译期布局静态断言

```c
typedef struct arcx_capability_report arcx_capability_report;

#if defined(__cplusplus)
#  define ARCX_CAP_STATIC_ASSERT(cond, msg) static_assert(cond, msg)
#  define ARCX_CAP_ALIGNOF(T) alignof(T)
#else
#  define ARCX_CAP_STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)
#  define ARCX_CAP_ALIGNOF(T) _Alignof(T)
#endif

#if UINTPTR_MAX == UINT64_MAX
ARCX_CAP_STATIC_ASSERT(sizeof(arcx_capability_query) == 48u, "arcx_capability_query ABI size must be 48");
ARCX_CAP_STATIC_ASSERT(ARCX_CAP_ALIGNOF(arcx_capability_query) == 8u, "arcx_capability_query align must be 8");
ARCX_CAP_STATIC_ASSERT(offsetof(arcx_capability_query, mode) == 12u, "query.mode offset mismatch");
ARCX_CAP_STATIC_ASSERT(offsetof(arcx_capability_query, backend_id) == 16u, "query.backend_id offset mismatch");
ARCX_CAP_STATIC_ASSERT(offsetof(arcx_capability_query, format_id) == 24u, "query.format_id offset mismatch");
ARCX_CAP_STATIC_ASSERT(offsetof(arcx_capability_query, reserved) == 40u, "query.reserved offset mismatch");

ARCX_CAP_STATIC_ASSERT(sizeof(arcx_backend_info) == 56u, "arcx_backend_info ABI size must be 56");
ARCX_CAP_STATIC_ASSERT(ARCX_CAP_ALIGNOF(arcx_backend_info) == 8u, "arcx_backend_info align must be 8");
ARCX_CAP_STATIC_ASSERT(offsetof(arcx_backend_info, backend_id) == 8u, "info.backend_id offset mismatch");
ARCX_CAP_STATIC_ASSERT(offsetof(arcx_backend_info, status) == 48u, "info.status offset mismatch");
ARCX_CAP_STATIC_ASSERT(offsetof(arcx_backend_info, is_builtin) == 52u, "info.is_builtin offset mismatch");
ARCX_CAP_STATIC_ASSERT(offsetof(arcx_backend_info, reserved) == 53u, "info.reserved offset mismatch");

ARCX_CAP_STATIC_ASSERT(sizeof(arcx_capability_entry) == 80u, "arcx_capability_entry ABI size must be 80");
ARCX_CAP_STATIC_ASSERT(ARCX_CAP_ALIGNOF(arcx_capability_entry) == 8u, "arcx_capability_entry align must be 8");
ARCX_CAP_STATIC_ASSERT(offsetof(arcx_capability_entry, backend_id) == 8u, "entry.backend_id offset mismatch");
ARCX_CAP_STATIC_ASSERT(offsetof(arcx_capability_entry, format_id) == 16u, "entry.format_id offset mismatch");
ARCX_CAP_STATIC_ASSERT(offsetof(arcx_capability_entry, state) == 32u, "entry.state offset mismatch");
ARCX_CAP_STATIC_ASSERT(offsetof(arcx_capability_entry, eligibility) == 40u, "entry.eligibility offset mismatch");
ARCX_CAP_STATIC_ASSERT(offsetof(arcx_capability_entry, reserved0) == 44u, "entry.reserved0 offset mismatch");
ARCX_CAP_STATIC_ASSERT(offsetof(arcx_capability_entry, evidence_source) == 48u, "entry.evidence_source offset mismatch");
ARCX_CAP_STATIC_ASSERT(offsetof(arcx_capability_entry, eligibility_reason) == 64u, "entry.eligibility_reason offset mismatch");
ARCX_CAP_STATIC_ASSERT(offsetof(arcx_capability_entry, reserved) == 72u, "entry.reserved offset mismatch");
#endif
```

#### ABI 布局、兼容性与跨编译器（GCC / Clang / MSVC）对照表

| 结构体 | 64-bit `sizeof` / `align` (Linux GCC/Clang & Win x64 MSVC/Clang) | 关键 `offsetof` | 0.1 `struct_size` / `version` 规则 | 保留字段与所有权 |
|---|---|---|---|---|
| `arcx_capability_query` | `48` / `8`（0 隐藏填充） | `mode=12`, `backend_id=16`, `format_id=24`, `reserved=40` | **严格匹配**：`== 48` 且 `version == 1`，不合返 `INVALID_ARGUMENT`（跨版需重编译） | `flags==0` & `reserved[8]==0`；调用方拥有，`backend_id` 仅调用期借用 |
| `arcx_backend_info` | `56` / `8`（0 隐藏填充） | `backend_id=8`, `status=48`, `is_builtin=52`, `reserved=53` | **严格匹配**：`== 56` 且 `version in {0,1}`，不合不写入任何字节 | Getter 清零 `reserved[3]` 并置 `version=1`；内含 `const char *` 属 `report` |
| `arcx_capability_entry` | `80` / `8`（0 隐藏填充） | `backend_id=8`, `format_id=16`, `state=32`, `eligibility=40`, `reserved0=44`, `evidence_source=48`, `eligibility_reason=64`, `reserved=72` | **严格匹配**：`== 80` 且 `version in {0,1}`，不合不写入任何字节 | Getter 清零 `reserved0`/`reserved[8]` 并置 `version=1`；内含 `const char *` 属 `report` |
| `arcx_capability_report` | Opaque 指针 | N/A | 内部自持版本 | 库分配、调用方独占，仅由 `arcx_capability_report_free()` 释放 |

---

### 2.3 完整枚举契约审计表（9 个可查询语义枚举域 + 1 个枚举域选择器 `arcx_cap_enum_kind`）

> **概念严格澄清：** ARCX 能力系统共有 **9 个独立语义值域**（对应 `ARCX_CAP_ENUM_FORMAT (1)` 至 `ARCX_CAP_ENUM_ELIGIBILITY (9)`），而 **`arcx_cap_enum_kind` 本身是传给 `arcx_capability_enum_name(kind, value)` 的域选择器（Selector）**，绝不是第 10 个被查询的能力值域。
> 1. **查询通配与无效哨兵边界：** `*_ANY = 0` 仅存在于 `FORMAT`/`FILTER`/`OPERATION`/`FEATURE` 且**只能出现在输入 `arcx_capability_query`**，任何输出 `arcx_capability_entry` 严禁出现 `*_ANY (0)` 或 `*_INVALID (0x7FFFFFFF)`；
> 2. **未指定模式零容忍：** `ARCX_CAP_PROBE_UNSPECIFIED == 0` 专作未初始化侦测哨兵，**`arcx_capability_query_run()` 一律以 `ARCX_ERR_INVALID_ARGUMENT` 拒绝 `mode == 0`**，合法查询模式严格仅限 `SHALLOW (1)`、`LAZY (2)`、`FULL (3)`、`FORCE_REPROBE (4)`；
> 3. **零值语义分域辨析：** `*_NONE = 0` 在 `arcx_cap_confidence` 中为合法输出值（当 `state == UNKNOWN`），而容器/过滤中的具体“无”分别占 `1`（`ARCX_FMT_NONE = 1`、`ARCX_FLT_NONE = 1`），二者绝不与 `0` (`*_ANY`) 混淆。

| 分类 | 枚举类型与数值成员 | 合法输入（`query_run` / `enum_name`） | 合法输出（`entry` / `backend_info`） | 拒绝输入（必返 `INVALID_ARGUMENT`） |
|---|---|---|---|---|
| **值域 1 (`ENUM_FORMAT=1`)** | `arcx_format_id`: `ANY=0`, `NONE=1`, `TAR_USTAR=2`, `TAR_PAX_RESTRICTED=3`, `TAR_PAX=4`, `TAR_GNUTAR=5`, `ZIP=6`, `7ZIP=7`, `EXT_BASE=1000`, `INVALID=0x7FFFFFFF` | `{0..7}` | **`{1..7}`（禁 `0`, `1000`, `0x7FFFFFFF`）** | `<0`, `8..999`, `EXT_BASE(1000)`, `>=1001`, `INVALID` |
| **值域 2 (`ENUM_FILTER=2`)** | `arcx_filter_id`: `ANY=0`, `NONE=1`, `GZIP=2`, `ZSTD=3`, `XZ=4`, `LZMA=5`, `BZIP2=6`, `LZ4=7`, `ZIPCRYPT=8`, `AES128=9`, `AES256=10`, `EXT_BASE=1000`, `INVALID=0x7FFFFFFF` | `{0..10}` | **`{1..10}`（禁 `0`, `1000`, `0x7FFFFFFF`）** | `<0`, `11..999`, `EXT_BASE(1000)`, `>=1001`, `INVALID` |
| **值域 3 (`ENUM_OPERATION=3`)** | `arcx_cap_operation`: `ANY=0`, `READ=1`, `WRITE=2`, `LIST=3`, `TEST=4`, `STREAM_READ=5`, `STREAM_WRITE=6`, `INVALID=0x7FFFFFFF` | `{0..6}` | **`{1..6}`（禁 `0`, `0x7FFFFFFF`）** | `<0`, `>=7`, `INVALID` |
| **值域 4 (`ENUM_FEATURE=4`)** | `arcx_cap_feature`: `ANY=0`, `CORE_OP=1`, `COMPRESSION_LEVEL=2`, `MULTITHREAD=3`, `ENCRYPTION_READ=4`, `ENCRYPTION_WRITE=5`, `ENCRYPTION_METADATA=6`, `SOLID_ARCHIVE=7`, `UNICODE_NAMES=8`, `LARGE_FILE=9`, `SPARSE_FILES=10`, `SYMLINK_METADATA=11`, `HARDLINK_METADATA=12`, `SEEK_REQUIRED=13`, `RANDOM_ACCESS=14`, `CODEC_MEMORY_LIMIT=15`, `EXT_BASE=1000`, `INVALID=0x7FFFFFFF` | `{0..15}` | **`{1..15}`（禁 `0`, `1000`, `0x7FFFFFFF`）** | `<0`, `16..999`, `EXT_BASE(1000)`, `>=1001`, `INVALID` |
| **值域 5 (`ENUM_STATE=5`)** | `arcx_cap_state`: `UNKNOWN=0`, `SUPPORTED=1`, `LIMITED=2`, `UNSUPPORTED=3`, `DISABLED=4`, `UNAVAILABLE=5` | 仅输出（`enum_name` 接受 `{0..5}`） | `{0..5}` | N/A（非查询输入） |
| **值域 6 (`ENUM_CONFIDENCE=6`)** | `arcx_cap_confidence`: `NONE=0`, `LOW=1`, `MEDIUM=2`, `HIGH=3` | 仅输出（`enum_name` 接受 `{0..3}`） | `{0..3}` | N/A（非查询输入） |
| **值域 7 (`ENUM_PROBE_MODE=7`)** | `arcx_cap_probe_mode`: `UNSPECIFIED=0`, `SHALLOW=1`, `LAZY=2`, `FULL=3`, `FORCE_REPROBE=4` | **`{1..4}`**（`enum_name` 可查 `{0..4}`） | 仅 Query 输入 | **`UNSPECIFIED(0)`** 及非 `{1..4}` 一律拒绝 |
| **值域 8 (`ENUM_BACKEND_STATUS=8`)** | `arcx_backend_status`: `UNAVAILABLE=0`, `READY=1`, `DEFERRED=2` | 仅输出（`enum_name` 接受 `{0..2}`） | `{0..2}` | N/A（非查询输入） |
| **值域 9 (`ENUM_ELIGIBILITY=9`)** | `arcx_cap_eligibility`: `NOT_EVALUATED=0`, `ELIGIBLE=1`, `REJECTED_RESOURCE_LIMIT=2` | 仅输出（`enum_name` 接受 `{0..2}`） | `{0..2}` | N/A（非查询输入） |
| **域选择器** | `arcx_cap_enum_kind`: `FORMAT=1`, `FILTER=2`, `OPERATION=3`, `FEATURE=4`, `STATE=5`, `CONFIDENCE=6`, `PROBE_MODE=7`, `BACKEND_STATUS=8`, `ELIGIBILITY=9` | **选择器：`{1..9}` 仅限 `arcx_capability_enum_name` 第 1 参数** | 非数据值域 | 非 `{1..9}` 时 `enum_name` 安全返回 `"UNKNOWN"` |

> **编译期与运行期防重保证（进入 `include/arcx/capability.h` 与 `T-BM-01`）：** 头文件同时提供 `_Static_assert` / `static_assert`（验证全部结构体大小/对齐/关键偏移、`*_ANY==0`、`*_NONE==1`、`*_INVALID==0x7FFFFFFF` 在 `int32_t` 范围内及枚举尺寸 `<= 4`），且 `T-BM-01` 在运行期逐域遍历上述 9 组枚举检查域内数值零重复、有序及输出项零哨兵泄漏。

### 2.4 `0.1` `(format_id, filter_id)` 组合矩阵与 `NONE` 边界规则（`COND-03`）

`Backend Manager` 不允许对 `(format_id, filter_id)` 做无约束笛卡尔积合成；`*_ANY (0)` 通配查询严格只遍历显式静态候选矩阵 **`k_libarchive_candidates[]`**：

| 组合类别 | `(format_id, filter_id)` 集合 | 枚举边界与归属结论 | 查询行为（显式查询 vs `*_ANY`） |
|---|---|---|---|
| **双无组合** | `(ARCX_FMT_NONE, ARCX_FLT_NONE)` | 合法枚举输入，**非** `0.1` 能力条目 | 显式查询返 `ARCX_STATUS_OK`、**`entry_count == 0`**（`*out_err == NULL`）；`*_ANY` 绝不生成 |
| **裸滤器流（Raw Filter Stream）** | `(ARCX_FMT_NONE, ARCX_FLT_{GZIP, ZSTD, XZ, LZMA, BZIP2, LZ4})` | **`0.1` 显式候选能力项**（单滤器流读写与编解码参数/内存边界） | 参与 `k_libarchive_candidates[]` 探测并输出有效条目 |
| **TAR 容器 × 压缩滤器** | `{TAR_USTAR, TAR_PAX_RESTRICTED, TAR_PAX, TAR_GNUTAR}` × `{NONE, GZIP, ZSTD, XZ, LZMA, BZIP2, LZ4}` | **`0.1` 显式候选能力项** | 参与 L1–L4 探测并输出 |
| **ZIP 容器 × 压缩/加密滤器** | `ZIP` × `{NONE (store/deflate), ZSTD, XZ, LZMA, BZIP2, ZIPCRYPT, AES128, AES256}` | **`0.1` 显式候选能力项**（注：`ZipCrypto`/`AES` 写入受 `POLICY_INVARIANT` 保持 `DISABLED`） | 参与 L1–L4 探测并输出（加密读按平台真实依赖与样本判定） |
| **7ZIP 容器** | `(ARCX_FMT_7ZIP, ARCX_FLT_NONE)` | **`0.1` 显式候选能力项**（内置默认编码器与可寻址/流式差异） | 参与 L1–L4 探测并输出 |
| **非候选 / 不存在组合** | - `(ARCX_FMT_NONE, ARCX_FLT_{ZIPCRYPT, AES128, AES256})`<br>- `(TAR_*, ARCX_FLT_{ZIPCRYPT, AES128, AES256})`<br>- `(ARCX_FMT_ZIP, ARCX_FLT_LZ4)`<br>- `(ARCX_FMT_7ZIP, ARCX_FLT_{GZIP, ZSTD, BZIP2, LZ4, ZIPCRYPT, AES128, AES256})` | 枚举语法合法但**不存在 / 非 `0.1` 候选**（不产生结果） | 显式查询返 `ARCX_STATUS_OK`、**`entry_count == 0`**；**`*_ANY` 严禁合成此类不存在组合进入输出快照** |
| **非法整数 / 越界枚举** | `< 0`、`EXT_BASE(1000)`、未定义枚举号、`*_INVALID(0x7FFFFFFF)` | **必须拒绝** | 立即返 `ARCX_STATUS_ERROR` + `ARCX_ERR_INVALID_ARGUMENT`、`*out_report == NULL` |

---

## 3. B3：对象生命周期、分配责任与所有权矩阵

下表直接且毫无歧义地回答外部审查关注的 **8 项生命周期核心问题**：

| 序号 | 审查问题 | 明确契约规定 |
|---:|---|---|
| **1** | **`query` 是否允许调用方栈分配？** | **是。** `arcx_capability_query` 为纯输入值描述符，鼓励调用方栈上声明并通过 `arcx_capability_query_init(&q, sizeof(q), &err)` 初始化；若传入自定义 `q.backend_id`，仅在 `arcx_capability_query_run()` 调用期间借用，库不保留该外部指针。 |
| **2** | **`report` 由谁分配和释放？** | **由库分配，由调用方负责释放。** `arcx_capability_query_run()` 在成功时内部分配 `*out_report`，调用方必须显式且仅能调用 `arcx_capability_report_free(report)` 释放；**严禁调用标准库 `free()`**。 |
| **3** | **`report` 内部字符串的有效期是否严格绑定 `report`？** | **是。** 每次生成 `report` 时，后端名、指纹串、`evidence_source`、`reason` 与 `eligibility_reason` 均深拷贝入 `report` 独占只读字符串池（或静态 `.rodata` 字面量）。即便之后其它线程调用 `FORCE_REPROBE` 刷新或销毁了全局缓存，既有 `report` 在 `arcx_capability_report_free()` 调用前依然 **100% 有效**。 |
| **4** | **是否允许保存 `Entry` 指针并在 `report` 释放后使用？** | **禁止。** `arcx_capability_report_get_entry()` 与 `get_backend_info()` 返回结构体中携带的 `const char *` 指针有效期**严格止于 `arcx_capability_report_free(report)` 开始执行之刻**。若调用方需跨越 `report` 生命周期保存字符串，必须自行复制（`strdup`/`memcpy`）。 |
| **5** | **每个 Getter 是否可能分配内存？** | **绝不。** `get_backend_count`、`get_backend_info`、`get_entry_count`、`get_entry`、`enum_name` **全数零堆分配**、`O(1)` 确定执行，无隐式分配责任或隐藏 OOM。 |
| **6** | **失败时输出参数如何保证不留下半有效对象？** | 遵循严格失败关闭与事务性原子发布：1) `query_run` 入口先置 `*out_report = NULL`，仅当整个快照数组与字符串池 100% 构造成型后才写入 `*out_report`；任何入参错误、取消、超时或 OOM 均在内部彻底释放半成品并保证 `*out_report == NULL`；2) `get_backend_info` / `get_entry` 先验证 `report`、`index`、`struct_size` 与 `version` 全部合法后再写入目标结构体，任何失败均保持调用方输出结构体一字节未改。 |
| **7** | **是否允许同一 `report` 多次读取？** | **是。** `report` 在构造完成交付后完全不可变（immutable），调用方可在其生命周期内以任意顺序、任意次数重复读取计数、后端信息与能力条目，每次得到完全一致结果。 |
| **8** | **多次查询是否产生独立快照？** | **是。** 每次成功的 `arcx_capability_query_run()` 调用都会返回一个互相独立、各自拥有独立字符串池的新 `arcx_capability_report *`，各自独立调用 `arcx_capability_report_free()` 释放，互不干扰。 |

---

## 4. B4：固有能力状态与 Context 执行资格正交分离（`D-BM-15`）

> **核心不变量：`capability_state != execution_eligibility`**

### 4.1 架构分离原则

1. **进程级固有能力缓存（`Backend Intrinsic Capability` -> `entry.state`）：**
   - 缓存键仅由 `(backend_id, format_id, filter_id, operation, feature, runtime_fingerprint_digest, probe_protocol_version)` 构成。
    - **绝对不将 `arcx_context` 的资源约束 `limits`（通过 `arcx_context_get_limits()` 读取，含 `max_codec_memory_bytes`、`max_total_size_bytes`、`max_elapsed_ms` 等）放入缓存键**。
    - 只有完整基于事实（L1–L4 + 版本受限 L3）客观证明的固有能力才可进入缓存并反映在 `entry.state`。低预算 `Context` 绝不允许把已知固有状态（例如 `xz MULTITHREAD == LIMITED`）改写为 `UNKNOWN`。
 2. **每 `Context` 执行资格评估（`Context Execution Constraints` -> `entry.eligibility`，`COND-01` 已收敛）：**
    - 在 `arcx_capability_query_run(ctx, ...)` 将缓存或实时探测到的固有条目深拷贝至本次 `report` 快照时，先经 `arcx_context_get_limits(ctx, &limits, out_err)` 读取配置并按 `limits` 正交计算（因 `arcx_context` 为不透明类型，外部不得直接解引用 `ctx->limits`）：
    - **明确 `0.1` `MULTITHREAD` 与 `max_threads` 语义分界（`COND-01`）：**
      1. 现行 `0.1` [`arcx_context_create()`](src/libarcx/core/context.c#L93-L106) 将 `max_threads == 0` 归一化为 `1` 并拒绝任何 `max_threads > 1`；
      2. `0.1` 中 `ARCX_CAP_FEAT_MULTITHREAD` 最高仅证明 `THREAD_OPTION_ACCEPTED`（不代表实际启动并发工作线程）；
      3. 因此在 `0.1` 阶段，`MULTITHREAD` 条目的 `execution_eligibility` **仅检验编解码估算内存与当前 Context 是否要求无法提供的硬性内存限制，绝不因 `limits.max_threads == 1` 自动将 `THREAD_OPTION_ACCEPTED` 判为 `REJECTED_RESOURCE_LIMIT`**；
      4. 真实多线程并发执行资源规划和 `max_threads` 线程数校验统一延后至 `0.2+` 执行计划阶段（Phase 2+）；
      5. `entry.state` 始终客观反映后端固有能力，绝不被 Context 预算或 `max_threads` 改写。

 | `arcx_cap_eligibility` | 数值 | 产生条件 | `entry.state` 是否改变 | `eligibility_reason` 约定 |
 |---|---:|---|---|---|
 | **`ARCX_CAP_ELIG_NOT_EVALUATED`** | `0` | 固有能力 `entry.state` 为 `UNKNOWN`、`UNSUPPORTED`、`DISABLED` 或 `UNAVAILABLE`（尚未具可用执行基础，不进行 Context 限额放行判定） | 保持原值不变 | `""`（固有原因见 `entry.reason`） |
 | **`ARCX_CAP_ELIG_ELIGIBLE`** | `1` | 固有 `entry.state` 为 `SUPPORTED` 或 `LIMITED`，且符合当前 `limits` 编解码内存约束及硬内存限额兼容性（`0.1` `max_threads == 1` 不拒 `THREAD_OPTION_ACCEPTED`） | 保持原值不变 | `""` |
 | **`ARCX_CAP_ELIG_REJECTED_RESOURCE_LIMIT`** | `2` | 固有 `entry.state` 为 `SUPPORTED` 或 `LIMITED`（后端确实有该能力），但受限于当前 `limits`（如 `max_codec_memory_bytes = 256 KiB` 低于编解码估算下限，或要求强限而编解码器无法提供硬性上限）不准许在本 `Context` 使用 | **绝对保持原值（如 `LIMITED`/`SUPPORTED`），绝不篡改为 `UNKNOWN`！** | 非空可读诊断（如 `"ctx.max_codec_memory_bytes (262144) below codec requirement"`） |

### 4.2 调用方（如 Policy Engine / `doctor` / `formats`）正确判读准则

- **`state == SUPPORTED` 且 `eligibility == ELIGIBLE`**：后端具备完整可靠能力，且当前 `Context` 约束准许使用。
- **`state == LIMITED` 且 `eligibility == ELIGIBLE`**：后端能力仅部分受限可用（如 `tar_ustar` 100/155B、或 `MULTITHREAD` 仅证 `THREAD_OPTION_ACCEPTED`），当前 `Context` 预算允许在遵守该限制前提下选用（`P0-02`–`P0-05` 政策过滤规则仍生效）。
- **`state == SUPPORTED` / `LIMITED` 但 `eligibility == REJECTED_RESOURCE_LIMIT`**：**后端本身支持该能力**，但因**当前 `arcx_context` 自身配额过低**而被拒绝执行——Policy Engine 不可据此误报“引擎/系统缺该格式”，而应明确提示是资源预算限制导致拒选；高预算 `Context B`（`512 MiB`）并发/随后查询同一项仍见同一 `state` 并获得 `ELIGIBLE`。

---

## 5. B5：线程安全、跨线程取消与分级资源预算模型

1. **`0.1` 单 `Context` 单线程拥有者（继承 `context.h`）：**
   - 同一 `arcx_context *ctx` 在任意时刻仅允许一个拥有线程顺序调用 `arcx_capability_query_run(ctx, ...)` 及其他上下文 API；回调（如 `log_cb`）内**严禁重入**任何 API。
   - **唯一跨线程允许接口：** 仅 `arcx_context_request_cancel(ctx)` 可从其他工作/控制线程并发调用（通过原子 `release` 置位，非异步信号安全）；`arcx_context_destroy(ctx)` 开始前，调用方必须先同步回收所有可能调用 `request_cancel` 的外部线程。
   - **`OPEN-02` 红线维持不变：** 严禁宣称 `0.1` 支持多 `arcx_context` 并发执行用户态 ZIP 归档头部读写。
2. **两级无环锁序、无互斥等待 (`notify_seq + wait_slice_ms`) 与线性化提交协议（`D-BM-11` / 第五轮收敛）：**
   - **细粒度微秒级 `cache_mutex` 与 Poison-Aware 提交协议（`COND-02`, `D-BM-21`）：** 仅保护 L2 指纹核对、热缓存快照拷贝、`in_flight` 表登记与 `active_probe_budget_bytes` 预留会计；**不在持锁状态下执行任何耗时 L4 探针**；Coordinator 对 `cache_mutex` / `zip_gate_mutex` **严禁使用阻塞式 `mutex_lock()` 与关联 Mutex 的 Condition Variable (`probe_cond` / `zip_gate_cond` / `cond_timedwait`)**，统一改用 **`arcx_coord_mutex_lock_or_poison()`**（`trylock` + 获锁后 `seq_cst` 复查 + `<= 1 ms` 单轮退避 + `5000 ms` 总限）与 **`coord_ctrl` 原子提交准入门禁**。**同代 Single-Flight：** 在 `LAZY`/`FULL` 模式下，若同一 `(cache_key, current_epoch)` 已有活跃 `in_flight` 槽位，第二个并发请求**严禁**启动重复 L4 探针，记录 `sf_budget_seq` 并**先释放 `cache_mutex`** 后在**无锁态**通过 `arcx_plat_wait_slice_ms(<= 5 ms)` 有限切片循环（受整体 `max_elapsed_ms` deadline 约束）等待并随时无锁检 `coord_ctrl` 与 `sf_budget_seq`；若等待期间取消返 `ARCX_STATUS_CANCELLED`、超时返 `ARCX_ERR_RESOURCE_LIMIT`、遇到 `POISONING`/`POISONED` **无需再获取原失效 Mutex 直接返 `ARCX_ERR_INTERNAL`**（均置 `*out_report == NULL` 且绝不干扰首个探针收尾）。当其他线程调用 `FORCE_REPROBE` 递增 `epoch`（`1 -> 2`）从而全局失效全部旧 `epoch` 缓存后，新一代冷探针可立即创建 `(cache_key, 2)` 新槽位；旧探针（`start_epoch = 1`）返回时**仅允许**按 `(cache_key, start_epoch)` 精确清理自己创建的旧槽位及自身预留预算并禁入缓存，**绝不允许**删除或覆盖新 `epoch` 槽位。
   - **零锁嵌套：`cache_mutex` 与 `zip_gate_mutex` 永不嵌套！** 持有 `cache_mutex` 时绝不请求 `zip_gate_mutex`；持有 `zip_gate_mutex` 时绝不持 `cache_mutex`。
   - **可取消 `arcx_zip_probe_gate`：** 全部 `ARCX_FMT_ZIP` L4 探针在执行时由 `zip_gate_mutex` + 无锁 `zip_gate_seq` 串行保护。竞争线程见 `zip_gate_busy == 1` 时记录 `zip_gate_seq`、**释放 `zip_gate_mutex`** 后调用 `arcx_plat_wait_slice_ms(<= 5 ms)` 请求切片休眠（POSIX `clock_nanosleep` [macOS `nanosleep`/`mach_wait_until`] / Win32 `Sleep`，零锁重取阻塞、零忙等、零 `pthread_barrier_t`）；一旦收到 `arcx_context_request_cancel(ctx)`，线程在下一次检查点立即退出（记录实测 `min/p50/p95/max` 分布，非 POSIX/Windows `<= 5 ms` 或 `<= 30 ms` 无条件实时保证），见 `POISONING`/`POISONED`/`QUARANTINED` 零锁退出；健康或 `DRAINING` 清理态下经 **`arcx_coord_mutex_lock_or_poison()` + `ACTIVE | DRAINING` 清理许可**摘除自身 `in_flight` 槽位、`unlock -> inc_seq(sf_budget_seq / drain_seq) -> end_commit(&permit)` 并返 `ARCX_STATUS_CANCELLED`（不阻塞同周期的非 ZIP `tar+zstd` 并行探针）。
   - **同步第三方 CPU 调用不可强行中断：** 一旦已经进入 `libarchive` 同步 C 压缩/解压调用，协同取消只发生在探针循环间隙、自定义流回调与无锁等待切片间隙，**绝不宣称可强行抢占或 `pthread_cancel` 终止运行中的第三方函数**。
3. **五域分离的 Probe Resource Budget 与两类阻塞/拒入语义（`D-BM-14`, `D-BM-20`）：**
   - **全局并行探针协作预留上限 `<= 32 MiB`：** **ZIP 探针与非 ZIP 探针共享同一 `active_probe_budget_bytes <= 32 MiB` 全局预留池**。**明确声明：此 `32 MiB` 为已知可估算探针之间的内部协作预算上限，不是 OS 级 `RLIMIT_AS`/Win32 Job Memory 硬 RSS 上限，严禁宣称为进程硬内存上限！**
   - **单探针估算硬上限 `<= 16 MiB`**（`gzip = 512 KiB`、`lz4 = 4 MiB`、`bzip2 = 8 MiB`、`zstd -T2 L1 = 8 MiB`、`xz -T1 L1 = 12 MiB` [`C2-04`]），**探针输出缓冲硬上限 `<= 1 MiB`**（初 `64 KiB`）。
   - **严格区分两类预算处置（三者：`entry.state`、Context `entry.eligibility`、`Probe Resource Budget` 不可互相替代）：**
     - **B1（单探针自身无法安全准入）：** 若 `est_probe_bytes > 16 MiB` 或无法得到可信且可追溯的内存估算（如 `xz -T4` 实测 `~191 MiB` 或未知 MT 块配额） -> **不执行 L4**，对应固有 `entry.state` 保留 **`UNKNOWN`**（在 `reason` 中写明具体跳过原因），**绝不写入全局缓存，绝不解释为 `UNSUPPORTED`**，且 `entry.eligibility = NOT_EVALUATED`（绝不误设为 `REJECTED_RESOURCE_LIMIT`）；
     - **B2（单探针 `<= 16 MiB` 但全局 `32 MiB` `BudgetPool` 暂时不足）：** 通过无锁代际计数 `sf_budget_seq` + 可取消 `wait_slice_ms(<= 5 ms)` 有限休眠（零锁重取阻塞、零忙等）等待释放；收到取消及时返回 `ARCX_STATUS_CANCELLED`，整体 deadline 耗尽返回 `ARCX_ERR_RESOURCE_LIMIT`（`*out_report == NULL`）；所有提前占用的预算预留、`in_flight` 槽位及旧代过时退出路径必须精确成对回滚归 `0`；**因共享探针预算池暂满而跳过/超时/取消，不等价于调用方 Context 自身配额拒绝，绝不随意将 `entry.eligibility` 设为 `REJECTED_RESOURCE_LIMIT`**。

---

## 6. B6：L1–L4 四层能力探测证据分层与防误判规则

| 探测层级 | 依据输入 | 最大可得状态与置信度 | 强制防误判与降级铁律 |
|---|---|---|---|
| **L1（编译期）** | CMake 模式、`<archive.h>` `ARCHIVE_VERSION_NUMBER` 宏 | 记录基线，最高 `LOW` | **L1 编译期宏绝不能单独证明 `SUPPORTED`！** 若运行时缺失或版本漂移，须由 L2 覆盖失效。 |
| **L2（运行时符号与指纹）** | `archive_version_number()`、`archive_version_details()`、全量 `archive_*_version()` 原生依赖函数 | 缺失时定 **`UNAVAILABLE` (`MEDIUM`/`HIGH`)**；其余作为 L3/L4 前置验证 (`MEDIUM`) | 1) 必须校验全部相关子库函数指针/返回值及 `archive_version_details()` 指纹；<br>2) 任意编解码或加密依赖（如 `archive_zstd_version()`、`archive_openssl_version()`、`archive_cng_version()`）返回 `NULL` 时，直接标 **`UNAVAILABLE`** 且禁止进入可能外部落盘或回退的 L4 探针。 |
| **L3（版本受限规则表）** | L2 运行时版本号 + 规则分类（`POLICY_INVARIANT` / `FORMAT_ARCH` / `LIBARCHIVE_IMPL`） | 已知否定与策略禁用可得 `HIGH`；其余收敛至 L4 或 `UNKNOWN (LOW)` | 1) **`LIBARCHIVE_IMPL` 规则严格限定在 `[3008000, 3008011]` 已实证区间**；<br>2) **超出 `[3008000, 3008011]` 不得擅自推断旧缺陷已修复或仍存在**：`POLICY_INVARIANT`（如 `ZipCrypto WRITE = DISABLED`）恒强效，其余无法由 L4 自证的高风险项（如未知新版 XZ 解码器内存上限拒绝）收敛为 **`UNKNOWN (LOW)`** + 版本越界诊断；<br>3) 状态优先级硬序：`DISABLED` > `UNAVAILABLE` > `UNSUPPORTED` > `UNKNOWN` > `LIMITED` > `SUPPORTED`。 |
| **L4（纯内存微型探针）** | `.rodata` 内置独立样本与非可寻址自定义回调流（零磁盘文件路径） | 仅当**完整物理/协议闭环实证**时方可得 `SUPPORTED (HIGH)` | 1) **纯内存零磁盘副作用：** 严禁打开任何路径、创建临时文件、调用 `archive_*_disk()`、`*_format_all()`、`*_filter_all()`、`*_program()` 或产生子进程；<br>2) **`ARCHIVE_WARN` 严格分因处理（`C2-01`）：** 任何登记/配置返 `ARCHIVE_WARN` 须立刻销毁句柄并保留真实 `archive_error_string()`：缺原生依赖或外部命令回退 -> **`UNAVAILABLE`**；选项不支持/配置告警/功能降级 -> **`UNSUPPORTED` 或 `LIMITED`**，绝不一律标 `UNAVAILABLE`；<br>3) **证据分层禁止虚报（`D-BM-09`）：** `set_options("threads=2") == ARCHIVE_OK` 仅证 **`THREAD_OPTION_ACCEPTED`**，未证实实际 OS 多线程工作且微样本无对比意义，一律最高标 **`LIMITED`**（不可标 `SUPPORTED + HIGH`）；`compression-level` 无通用回读 API 证明实际流参数生效，仅证 **`OPTION_ACCEPTED`**，一律最高标 **`LIMITED`**；<br>4) **`STREAM_WRITE` 严格失败关闭（`C2-02` / `D-BM-16`）：** 必须使用 `archive_write_open()` 无 seek/skip 回调覆盖全 4 条写分支，`0 < ret <= len` 短写续传，`ret <= 0`（含 `0`）立即终止禁死循环，适配器内部 `ret > len` 判定为契约违规立即设错拒绝继续写入（绝不截断成合法短写）。 |

---

## 7. B7：`T-BM-01`～`T-BM-15` 完整测试契约映射表

（基线约束：C11 `-Werror` / MSVC `/W4 /WX`、Linux `ASan+UBSan` [`detect_leaks=1`]、**零 suppression TSan**、全程严禁 `pthread_barrier_t`，详见 [`tests/phase1/p1_03_design/TEST_MATRIX.md`](tests/phase1/p1_03_design/TEST_MATRIX.md)；**本表全部用例当前执行状态为 `PLANNED`，未获批实施前严禁标 `PASS`**）

| 测试 ID | 状态 | 覆盖主题 | 测试方法（含初始/时序/故障注入） | 预期能力状态 / 资格 / 错误码 | 待验准出标准与资源清理断言 |
|---|---|---|---|---|---|
| **`T-BM-01`** | **`PLANNED`** | **API 生命周期、输入校验、`backend_id` 有界检查与枚举防重** | 1) `query_init` 错 `struct_size`/`NULL` 负向测试；2) 遍历 9 个枚举域全部成员值及 `enum_name`（验 `"UNKNOWN"` 不唯一代表枚举，须读数值字段）；3) 输入 `backend_id=""`/超长 `65 B`/非 ASCII/大写/合法 `64 B` 边界、`flags!=0`/`reserved!=0`/`mode=UNSPECIFIED`/`*_INVALID`/`(NONE, NONE)` 及非候选组合；4) `get_backend_info`/`get_entry` 错 `index`/`struct_size` 及 `report_free(NULL)` 与多次重复读取 | `OK` 返回 2 静态后端（`libarchive`, `external_process DEFERRED`）；`(NONE, NONE)` 及非候选组合返 `OK` 与 `0` 条目；`backend_id` `""`/`65 B`/非法字符/`flags`/`mode=0`/`*_INVALID`/`struct_size!=sizeof` 返 `INVALID_ARGUMENT` 且输出保持未改 | `_Static_assert` + `static_assert` + 运行期逐域无重复断言；有界扫描零超长 `strlen` 越界、`enum_name` 越界返 `"UNKNOWN"`；`0` 泄漏 |
| **`T-BM-02`** | **`PLANNED`** | **后端缺失安全降级** | 测试桩置 L2 `archive_version_number()==0` 并执行 `query_run` | 查询仍返回 `ARCX_STATUS_OK`，`libarchive` 状态与条目全部为 `ARCX_CAP_STATE_UNAVAILABLE` | `0` 空指针解引用、`0` 崩溃、CTest 退出 `0`、`budget == 0` & `in_flight == 0` |
| **`T-BM-03`** | **`PLANNED`** | **L2 运行时符号、缺库与跨平台 `AES` 诚实性** | 真实链接依赖库 + 桩模拟 `archive_zstd_version()` / `archive_openssl_version()` / `archive_cng_version()` 为 `NULL`（含 Linux `PORTABLE OPENSSL=OFF` vs Windows `PORTABLE CNG=ON`） | Linux `PORTABLE` (`OPENSSL=OFF`) `AES READ` 必报 **`UNAVAILABLE`**；Windows `PORTABLE` (`CNG=ON`) 依 CNG 运行时检测+加密微样本实证判定（不可仅凭编译开关标 `SUPPORTED`）；缺库禁止流向 L4 外部回退 | `evidence_source` 与真实库版本号指纹逐项核对一致；`budget == 0` & `0` 泄漏 |
| **`T-BM-04`** | **`PLANNED`** | **L2 vs L1 漂移与版本越界** | 模拟 L2 `3.7.x` 与 `3.9.x (> 3008011)` | `L2 != L1` 触发指纹刷新使旧缓存失效；超 `3.8.11` 保留 `POLICY_INVARIANT`，高风险不可自证项（如 `xz codec_mem`）降为 **`UNKNOWN (LOW)`** | 指纹摘要字段变更、`UNKNOWN` 附版本边界诊断原因、`0` 泄漏 |
| **`T-BM-05`** | **`PLANNED`** | **缓存隔离 & `state` vs `eligibility` 正交解耦（`COND-01`）** | `Context A (256 KiB, max_threads=1)` 与 `Context B (512 MiB, max_threads=1)` 顺序及反向交错查 `xz MT`、`tar+zstd`、`xz -T4`、`LARGE_FILE` | `xz -T4` / `LARGE_FILE` 保持 `state=UNKNOWN` + `eligibility=NOT_EVALUATED`；**`xz MT` 在 A 与 B 中 `entry.state` 均保持客观 `LIMITED`（绝不改 `UNKNOWN`），`0.1` 不因 `max_threads==1` 拒 `THREAD_OPTION_ACCEPTED`，`A` 产出 `REJECTED_RESOURCE_LIMIT`、`B` 产出 `ELIGIBLE`** | 白盒断言缓存键零 `max_codec_memory_bytes`/`max_threads`；A 不污染缓存且不窃取 B 的 `ELIGIBLE`、`budget == 0` |
| **`T-BM-06`** | **`PLANNED`** | **L4 分层证据、`STREAM_WRITE` 四分支与跨平台 `AES READ`** | 执行 `T-BM-06a..06e`：`READ`/`WRITE`、`STREAM_READ`、`STREAM_WRITE` 四写分支、`threads=2`/`compression-level=3`、`AES` 读至 `data_block()` + 错密拒绝（区分 Linux `OPENSSL=OFF` vs Windows `CNG=ON`）、`codec_mem`、`LARGE_FILE` | `tar_ustar`=`LIMITED`；`7zip STREAM_READ`=`UNSUPPORTED`；`zip STREAM_READ`=`LIMITED`；**`zstd`/`xz MULTITHREAD` 与 `COMPRESSION_LEVEL` 严格标 `LIMITED`**；**Linux `PORTABLE` `AES READ`=`UNAVAILABLE`，Windows `PORTABLE` `AES READ` 依 CNG 检测与真实解密实证（缺实证保守 `UNKNOWN`/`UNAVAILABLE`）**；`ZipCrypto`/`0.1 AES WRITE`=`DISABLED`；`LARGE_FILE`=`UNKNOWN` | 全 4 写分支覆盖计数及载荷字节逐一还原核对一致；两端 `AES READ` 状态匹配真实依赖与样本证据；全 `struct archive *` 释放归 `0` |
| **`T-BM-07`** | **`PLANNED`** | **`ARCHIVE_WARN` 分因映射** | `07a` 缺原生库/确认外部回退 WARN vs `07b` 选项/配置/功能 WARN | 均立刻 `archive_*_free()` 禁入 `open` 并保留 `archive_error_string()`；`07a`=`UNAVAILABLE`、`07b`=`UNSUPPORTED`/`LIMITED`（禁全标 `UNAVAILABLE`） | `ASan+LSan` `0` 泄漏、`0` 子进程、`reason` 含底层警告串、`budget == 0` |
| **`T-BM-08`** | **`PLANNED`** | **禁止 API 与精确导出白名单审计** | Linux `nm -u`/`nm -D`/`readelf`；Windows `llvm-readobj --coff-exports`/`dumpbin` | 零禁用符号引用；**`libarcx` 导出精确白名单 `38/38`**（零 `archive_*`/`utf8proc_*`/内部符号泄漏） | 审计脚本精确匹配 `38/38`，`0` 违规符号 |
| **`T-BM-09`** | **`PLANNED`** | **无外部进程实证** | Linux `strace -f -e trace=process` + 投毒 Canary `PATH`；Windows `Win32 Job Object (ActiveProcessLimit=1)` + Canary `PATH` | Linux `fork/vfork/child execve == 0`；Windows `TotalProcesses == 1`；Canary 命中 `== 0` | 两端隔离进程统计日志 `0` 违规子进程 |
| **`T-BM-10`** | **`PLANNED`** | **零磁盘副作用验证** | 空 CWD + 私有 `TMPDIR` + Linux `strace -e trace=%file` 跑全量探针 | CWD 与 `TMPDIR` 文件创建数 `== 0` | 目录前/后快照 diff 为空、`0` 临时文件写入、`budget == 0` |
| **`T-BM-11`** | **`PLANNED`** | **`STREAM_WRITE` 异常回调、超时与越界拒续** | 四写入分支下注入 `write_cb` 返 `0` / `-1`、`close_cb` 返错、适配器内部 `ret > len` 及 `max_elapsed_ms` 检查点超时 | `0`/`-1` 立即返 `ARCHIVE_FATAL`（看门狗无死循环）；`ret > len` 立刻设错拒绝续写（禁截断）；超时返 `ARCX_ERR_RESOURCE_LIMIT`；失败结果禁入缓存 | `detect_leaks=1` `0` 泄漏；预留预算与 `in_flight` 精确回 `0` |
| **`T-BM-12`** | **`PLANNED`** | **四种 `Probe Mode`、`FORCE_REPROBE` 全局失效 vs 局部探测、跨代 `(cache_key, epoch)` 隔离与单探针跳过（`COND-02`/`03`/`D-BM-20`/`D-BM-21`）** | `12a` `SHALLOW` 无缓存 vs 热 L4 后重查；`12b` `LAZY` 单冷候选项 vs 多冷/`ANY` 候选项 vs 热缓存 vs 0 候选项；`12c` `FULL` 筛选界内探针 + `>16 MiB`/不可估内存跳过；`12d-1` 先 `FULL` 缓存 A+B 并保留 `report_1` -> `FORCE_REPROBE(仅A)` -> `LAZY(仅B)` -> 查 `report_1`；`12d-2` `FORCE_REPROBE` 递增 `epoch` + Thread A (`epoch=1`) vs Thread C (`epoch=2`) 竞争 | `SHALLOW` `0` 次 L4 且热命中后仍只返 L1–L3；`LAZY` 单冷跑 `1` 次 L4、多冷跑 `0` 冷探针仅返热命中+L1–L3；`FULL` 越界探 `0` 次、`>16 MiB`/不可估保留 `UNKNOWN`（写因，非 `UNSUPPORTED`）禁入缓存；`12d-1`：`FORCE_REPROBE` 只实探 A（B `0` 次探针），但 `epoch` 递增使全局旧代缓存失效故随后 `LAZY(B)` 必 miss 并重新运行，且旧 `report_1` 不破坏；`12d-2`：`FORCE_REPROBE` 有序单增、Thread A 禁写新代缓存且只清 `(cache_key, 1)` | 白盒 `probe_counter`、`(key, epoch)` 槽位、`budget == 0` & `in_flight == 0` |
| **`T-BM-13`** | **`PLANNED`** | **全阶段并发、同代 `(cache_key, epoch)` Single-Flight、`32 MiB` 预算竞争取消 & ZIP 锁取消（`D-BM-20`/`D-BM-21`）** | `T-BM-13a`：`LAZY`/`FULL` 下 8 线程同代 `(cache_key, epoch)` Single-Flight（无互斥依赖 `sf_budget_seq` + `<= 5 ms` 请求切片休眠 + 中途取消/超时不干扰首探针）；`T-BM-13b` ZIP+非 ZIP 占满 `32 MiB` 触发 `<= 5 ms` 请求切片取消/超时/正常放行；`T-BM-13c` A/B 交错读资格；`T-BM-13d` B 等待慢 ZIP Gate (`zip_gate_seq`) 取消同时 C 跑非 ZIP；`T-BM-13e` `DRAINING -> FINALIZING -> DESTROYED (6)` (`5 ms` 请求切片/`5000 ms` 总限)/`POISONING`/`POISONED`/`QUARANTINED`/`ARCX_COORD_LOCK_ERR_BUSY_TIMEOUT`、Permit `13J-1..9` 与 Shutdown `13-SD-STEP0` / `13-SD-J..O`（详见 [`P1_03_02_PREREQUISITE_TEST_PLAN.md`](P1_03_02_PREREQUISITE_TEST_PLAN.md) §2.1） | 同代 Single-Flight 仅 `1` 次 L4 实探（等待取消/超时返 `CANCELLED`/`RESOURCE_LIMIT` 且 `*out_report == NULL`）；活跃预算峰值 `<= 32 MiB` 且退出全归 `0`；**预算竞争取消/超时均使 Query 失败且 `*out_report == NULL`、`eligibility != REJECTED_RESOURCE_LIMIT`、`in_flight == 0`**；C 零阻塞先完；**B 及时退出返 `ARCX_STATUS_CANCELLED` 并实测记录延迟分布（非 POSIX/Windows `<= 5 ms`/`<= 30 ms` 无条件实时保证）**；TSan **零 suppression `exit=0`** | Linux Clang `TSan` `0` 警告退出 `0` + Windows MSVC/Clang 并行压测 + 实测延迟分布日志；`active_commits == 0`、`zip_gate_busy == 0`、`zip_gate_waiters == 0`、`budget == 0` & `in_flight == 0` |
| **`T-BM-14A`** | **`PLANNED`** | **普通 Query (`LAZY`/`FULL`) 失败原子回滚与单条固有 L4 保留（`D-BM-21`）** | 干净 `E0` 状态，分配故障注入第 `0..N` 次 `malloc`/`realloc`（覆盖占位与 `report` 构造），以及运行中注入取消/超时 | 返 `ARCX_STATUS_ERROR`/`CANCELLED` 且 **`*out_report == NULL`**；**`probe_epoch` 严守不变**；探针失败/取消/`B1`/deadline 结果禁入缓存，先于报告 OOM 已完整干净成功的同代单条固有 L4 允许保留 | `LSan` `0` 泄漏、`budget == 0`、`in_flight == 0` & `probe_epoch == E0` 断言 |
| **`T-BM-14B`** | **`PLANNED`** | **`FORCE_REPROBE` 提交前失败：`epoch` 不变（`D-BM-21`）** | 非法入参（`struct_size`/`version`/`flags`/`reserved`/`mode=0`/`backend_id`/非法枚举）及入口前 `request_cancel`/时钟错误 | 返 `ARCX_ERR_INVALID_ARGUMENT` / `CANCELLED` / `INTERNAL`；**`*out_report == NULL`**；**`probe_epoch` 严格不变（0 增量）**；旧缓存与旧 `report` 完整无损 | `0` 泄漏、`budget == 0` & `in_flight == 0` & `probe_epoch` 未变动断言 |
| **`T-BM-14C`** | **`PLANNED`** | **`FORCE_REPROBE` 提交后失败：`epoch` 不可逆不回滚（`D-BM-21`）** | 预先缓存 A+B 并保 `report_0` -> `FORCE_REPROBE` 通过初始检查点并提交 `probe_epoch++` 后，注入 `report` OOM / 取消 / deadline 超时 | 返 `ARCX_STATUS_ERROR`/`CANCELLED` 且 **`*out_report == NULL`**；**`probe_epoch` 保持递增新代（绝不回滚）**；旧代缓存失效永不重激活；`report_0` 仍可读；失败/取消/中止项禁入缓存，干净同代单条 L4 可独立留存 | `LSan` `0` 泄漏、`budget == 0`、`in_flight == 0` & `probe_epoch == E0+1` 断言 |
| **`T-BM-15`** | **`PLANNED`** | **C11/C++17 ABI（含 `-fshort-enums`）与跨工具链矩阵** | Linux GCC/Clang（`PORTABLE`/`SYSTEM`、`ASan+UBSan`、零 suppression `TSan`）、Windows MSVC/Clang（`PORTABLE` `archive.lib`+`libzs.lib`）、独立 `find_package`/`pkg-config` 正常 C11/C++17 及 **`-fshort-enums` C11/C++17 消费者** | 四平台 `-Werror` / `/WX` 零警告、`ARCX_API_FROZEN == 0`、`-fshort-enums` 消费者链接正常构建库且结构体/参数 `int32_t` 无 ABI 偏移错误、`38/38` 白名单全过 | C11 & C++17（常规 + `-fshort-enums`）静态/动态消费者全部零错退出 `0` |

---

## 8. B8：开放问题、未冻结条款与外部审批签署检查表

### 8.1 遗留开放项与待实测验证清单（严禁私自改写为已解决）

| 编号 | 当前真实状态 | 说明与边界约束 |
|---|---|---|
| **`OPEN-01`** | **`PARTIAL`** | Linux 验证环境缺 `en_US.UTF-8` locale（当前仅 `C`/`C.utf8`/`POSIX`），与 `0.1` 不相冲突但限制非 `C.utf8` 覆盖宣称。 |
| **`OPEN-02`** | **`PARTIAL` / `TO_VALIDATE`** | `libarchive 3.8.11` ZIP `mktime`/`localtime_r` 引发 `libc` TSan 竞态。**`0.1` 依然严禁多 `arcx_context` 并发 ZIP 头部操作**；`arcx_zip_probe_gate` 仅串行保护 Backend Manager 内部 L4 ZIP 探针。 |
| **`OPEN-03`** | **`DEFERRED`** | macOS `APFS` 实卷与 `.dylib` 符号导出尚未上机实测。 |
| **`OPEN-04`** | **`NOT_TESTED` / `PLANNED`** | `ARCX` 商标/包名/域名查重及正式私密安全响应通道尚未建立。 |
| **`OPEN-CI-01`** | **`CLOSED (R4)`** | 历史 Run `49280825916` 曾记录云端 Windows Clang 回退 `LLVM 22.1.8`；`R4`–`R4-C3-F2`（`433459f3aabb139f19404639c5b9df2e088deef8` · Run [`49726913464`](https://github.com/xiaokanchengyang/arcx/actions/runs/49726913464) **`8/8 PASS`**）与后续 Run [`49760050682`](https://github.com/xiaokanchengyang/arcx/actions/runs/49760050682) / [`49996390293`](https://github.com/xiaokanchengyang/arcx/actions/runs/49996390293) / [`50194513357`](https://github.com/xiaokanchengyang/arcx/actions/runs/50194513357) / [`50206968201`](https://github.com/xiaokanchengyang/arcx/actions/runs/50206968201)（**`8/8 PASS`**）已全矩阵统一官方 `LLVM 23.1.7` + SHA-256 校验并关闭 `OPEN-CI-01`；`COND-01`–`COND-04` 与 `D-BM-20`–`D-BM-21` 已全部收敛（正式批准仍为 `PENDING_APPROVAL`）。 |
| **`OPEN-P103-01`** | **`RESOLVED (@ P1-03-01)`** | 依赖工程静态制备、四平台 `PORTABLE`/`SYSTEM`、`libarchive 3.8.11` / `libzs.lib` / `zs.lib` / `libz.a` 及 30/30 隔离已由 `P1-03-01` 验收闭环（Run `49280825916` / `49726913464` 8/8 `PASS`）；`bzip2` 官方 `SHA-256` 保持 `UNRESOLVED`（用官方 `SHA-512`）。 |
| **`OPEN-P103-02`** | **`BUILD_VERIFIED / RUNTIME TO_VALIDATE`** | **严守 Dependency Build Verified ≠ Runtime Capability Proven：** Windows `ENABLE_CNG=ON` 静态编译与 `bcrypt` 链接已在 `P1-03-01` 完成；但 WinZip AES-128/256 实际运行时解密能力仍保持 **`TO_VALIDATE`**，须待 `P1-03-02` `T-BM-03`/`06d` 实测。 |
| **`OPEN-P103-03`–`05`** | **`TO_VALIDATE`** | 待 `P1-03-02` 编码完成后实测：L4 冷启动/全量探针耗时、并发 `T-BM-13d` 零 suppression TSan `exit=0` 与 L2 运行时指纹变动失效。 |
| **`TO_REVIEW`（`P1-02A` 旧项）** | **`UNFROZEN / TO_REVIEW`** | `arcx_context_check_checkpoint()` 与 `arcx_context_monotonic_now_ns()` 继续保留在原有 30 符号中，待 `0.2+` 操作层落地前复评去留。 |

### 8.2 外部复审批准门槛（Part C 强制门禁）

在外部独立审查明确批准本审批包之前，本仓库严格保持以下不可越界红线：
1. **禁止创建** `include/arcx/capability.h`、`src/libarcx/capability/` 与 `src/libarcx/backend/`；
2. **禁止修改** 既有 `30/30` 导出符号白名单（`libarcx.map` 与 PE 导出检查保持 **30** 不变）；
3. **禁止更改** `ARCX_API_FROZEN`（必须保持 `0`）；
4. **禁止开始** L1–L4 实际探测 C 业务代码及归档读写/压缩/解压实现。

> **最终批准签署检查项（`READY_FOR_INDEPENDENT_REVIEW`，当前状态 `API APPROVAL = PENDING_APPROVAL`）：**
> - [ ] 批准上述 **8** 个拟议公开函数原型及参数/错误契约（含 `D-BM-19` `arcx_capability_enum_name(int32_t kind, int32_t value)` 与 **`D-BM-20`–`D-BM-21` 四种 `Probe Mode`、`FORCE_REPROBE` 不可逆提交点、双层缓存语义及同代 Single-Flight 契约**，维持 `8` 个符号不增，白名单由 `30` 扩至 `38`）；
> - [ ] 批准 `arcx_capability_query`（`48 B`）/ `arcx_backend_info`（`56 B`）/ `arcx_capability_entry`（`80 B`）固定宽度 `int32_t` ABI 布局、`0.1` 严格 `struct_size` 匹配策略与生命周期所有权契约；
> - [ ] 批准 9 个能力语义枚举域 + `arcx_cap_enum_kind` 选择器定值、`*_ANY=0` / `*_INVALID=0x7FFFFFFF` / `execution_eligibility` 正交分离模型及已收敛的 `COND-01`–`COND-04` 规则；
> - [ ] 批准按 `T-BM-01`–`T-BM-15` 授权启动 `P1-03-02` Backend Manager 实现阶段（仍维持 `ARCX_API_FROZEN == 0` 且不进入归档业务读写）。
