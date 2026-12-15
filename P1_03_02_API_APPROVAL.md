# ARCX `P1-03-02` Backend Manager 公共 API 审批包（API Approval Package）

- **审批状态：** **`PROPOSED FOR EXTERNAL APPROVAL (PENDING_APPROVAL)`**
- **仓库与分支：** `https://github.com/xiaokanchengyang/arcx` · 分支 `phase1-p1-02b-path-engine`
- **基线证据：**
  - `P1-03-01` 依赖工程技术提交：`6335db885342f61d570752d106c549170ed0eaf0` · GitHub Actions Run [`49280825916`](https://github.com/xiaokanchengyang/arcx/actions/runs/49280825916)（全 **8/8 Job `PASS`**）
  - `P1-03-01` 正式验收收口提交：`68184dbd96f2a3c4401bef6854535f7e34467c0d`（`ACCEPTED / PASS`）
  - 设计基线：`df91476f8462844b246a5db754d5c205cdfbee48`（[`P1_03_BACKEND_MANAGER_DESIGN.md`](P1_03_BACKEND_MANAGER_DESIGN.md)、[`BACKEND_MANAGER_ARCHITECTURE.md`](docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md)、[`ADR-0012-backend-manager.md`](docs/decisions/ADR-0012-backend-manager.md)、[`DECISION_LOG.md`](tests/phase1/p1_03_design/DECISION_LOG.md) `D-BM-01`–`D-BM-17`、[`TEST_MATRIX.md`](tests/phase1/p1_03_design/TEST_MATRIX.md)）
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
     - `query->backend_id != NULL` 且 `query->backend_id[0] == '\0'`（空串），或非合法 ASCII 标识符，或未匹配任何静态注册后端 -> `ARCX_ERR_INVALID_ARGUMENT`；
     - `format_id`、`filter_id`、`operation`、`feature` 必须落在各自合法定义值（`*_ANY = 0` 允许，`*_INVALID = 0x7FFFFFFF` 及未定义整数值全部拒为 `ARCX_ERR_INVALID_ARGUMENT`）。
  3. 参数合法后立即调用 `arcx_context_check_checkpoint(ctx, start_ns, out_err)`：若 `ctx` 已取消返回 `ARCX_STATUS_CANCELLED`（`ARCX_ERR_CANCELLED`）；若单调时钟失败返回 `ARCX_STATUS_ERROR`（`ARCX_ERR_INTERNAL`）。
- **返回值：**
  - `ARCX_STATUS_OK`：成功产生独立不可变快照 `*out_report != NULL`（`*out_err == NULL`）。*注：即便 `libarchive` 未链接/缺失（`archive_version_number() == 0`），只要查询流程正常执行，仍返 `ARCX_STATUS_OK`，并将对应后端与条目诚实标为 `UNAVAILABLE`（`T-BM-02`）。*
  - `ARCX_STATUS_CANCELLED`：检查点、等待 `BudgetPool` 或等待 `arcx_zip_probe_gate` 期间观测到取消请求（`*out_report == NULL`，`*out_err` 为 `ARCX_ERR_CANCELLED`）。
  - `ARCX_STATUS_ERROR`：入参非法（`ARCX_ERR_INVALID_ARGUMENT`）、超时超限（`ARCX_ERR_RESOURCE_LIMIT`）、OOM 或时钟/内部异常（`ARCX_ERR_INTERNAL`）；`*out_report` 保证保持 `NULL`。
- **失败清理：** 任一异常/取消/OOM 退出路径必须保证：1) `*out_report == NULL`（零半有效对象）；2) 全部临时 `struct archive *` 销毁；3) 已预留的 `active_probe_budget_bytes` 与 `in_flight` 槽位精确回滚并唤醒同键等待者；4) 不写入全局固有缓存。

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

#### `(8) arcx_capability_enum_name`

```c
ARCX_API const char * ARCX_CALL arcx_capability_enum_name(
    arcx_cap_enum_kind kind,
    int32_t value
);
```

- **输入参数：** `kind`（9 类受支持枚举域之一）、`value`（强转自对应枚举的 `int32_t` 值）。
- **输出行为：** 纯静态只读 `.rodata` 字面量查表，**线程安全、零堆分配、永不返回 `NULL`**（未定义的 `kind` 或未映射的 `value` 统一返回 `"UNKNOWN"`，与 `arcx_error_category_name()` 保持 100% 一致约定；具体 `*_ANY`/`*_NONE`/`*_INVALID` 返回 `"ANY"`/`"NONE"`/`"INVALID"` 或稳定规范串）。

---

## 2. B2：完整结构体 ABI 布局、保留字段与全枚举审计表

### 2.1 可扩展公共结构体布局与兼容策略

> 所有结构体字段顺序严格按 **头置 `struct_size` + `version` -> 控制/枚举字段 -> 指针/大容量字段 -> 显式保留字段** 排列；后续版本扩展只允许在结构体**末尾追加**字段并保持新 `version` 递增与向后零初始化检查。

#### 1) `arcx_capability_query`（输入描述符）

```c
typedef struct arcx_capability_query {
    uint32_t struct_size;            /* Must == sizeof(arcx_capability_query) */
    uint32_t version;                /* Must == ARCX_API_DRAFT_VERSION (1u) */
    uint32_t flags;                  /* Reserved bitmask; MUST be 0u in 0.1 */
    arcx_cap_probe_mode mode;        /* SHALLOW / LAZY / FULL / FORCE_REPROBE (0 rejected) */
    const char *backend_id;          /* NULL = all backends; borrowed NUL ASCII ("" rejected) */
    arcx_format_id format_id;        /* ARCX_FMT_ANY (0) = match all */
    arcx_filter_id filter_id;        /* ARCX_FLT_ANY (0) = match all */
    arcx_cap_operation operation;    /* ARCX_CAP_OP_ANY (0) = match all */
    arcx_cap_feature feature;        /* ARCX_CAP_FEAT_ANY (0) = match all */
    uint8_t reserved[8];             /* Must be all zero bytes */
} arcx_capability_query;
```

#### 2) `arcx_backend_info`（输出后端信息）

```c
typedef struct arcx_backend_info {
    uint32_t struct_size;            /* Caller sets sizeof(arcx_backend_info) */
    uint32_t version;                /* Caller sets 0u or ARCX_API_DRAFT_VERSION (1u) */
    const char *backend_id;          /* Report-owned NUL string (e.g. "libarchive") */
    const char *display_name;        /* Report-owned NUL string */
    const char *compile_version;     /* Report-owned L1 compile version ("" if none) */
    const char *runtime_version;     /* Report-owned L2 runtime version ("" if unavailable) */
    const char *runtime_fingerprint; /* Report-owned structured L2 fingerprint text */
    arcx_backend_status status;      /* UNAVAILABLE / READY / DEFERRED */
    uint8_t is_builtin;              /* 1 = builtin static candidate, 0 = external/deferred */
    uint8_t reserved[7];             /* Zeroed by getter on output */
} arcx_backend_info;
```

#### 3) `arcx_capability_entry`（输出单条能力 + 独立资格）

```c
typedef struct arcx_capability_entry {
    uint32_t struct_size;            /* Caller sets sizeof(arcx_capability_entry) */
    uint32_t version;                /* Caller sets 0u or ARCX_API_DRAFT_VERSION (1u) */
    const char *backend_id;          /* Report-owned NUL string */
    arcx_format_id format_id;        /* Concrete format; NEVER ANY(0) or INVALID */
    arcx_filter_id filter_id;        /* Concrete filter; NEVER ANY(0) or INVALID */
    arcx_cap_operation operation;    /* Concrete operation; NEVER ANY(0) or INVALID */
    arcx_cap_feature feature;        /* Concrete feature; NEVER ANY(0) or INVALID */
    arcx_cap_state state;            /* Intrinsic capability ONLY (never altered by ctx budget) */
    arcx_cap_confidence confidence;  /* Confidence of `state` */
    arcx_cap_eligibility eligibility;/* Context execution eligibility (NOT_EVALUATED/ELIGIBLE/REJECTED_RESOURCE_LIMIT) */
    uint32_t reserved0;              /* Alignment padding & reserved, zeroed by getter */
    const char *evidence_source;     /* Report-owned NUL string */
    const char *reason;              /* Report-owned NUL string (intrinsic capability reason) */
    const char *eligibility_reason;  /* Report-owned NUL string ("" unless REJECTED_RESOURCE_LIMIT) */
    uint8_t reserved[8];             /* Zeroed by getter on output */
} arcx_capability_entry;
```

#### 4) `arcx_capability_report`（Opaque 快照）

```c
typedef struct arcx_capability_report arcx_capability_report;
```

#### ABI 布局与兼容策略总结表

| 结构体 | 传递方向 | `struct_size` 检验 | `version` 检验 | 保留字段处理 | 内存所有权 |
|---|---|---|---|---|---|
| `arcx_capability_query` | Caller -> Lib | 必须 `== sizeof(...)` | 必须 `== ARCX_API_DRAFT_VERSION (1)` | `flags == 0` 且 `reserved[0..7] == 0`，否则拒报错 | 调用方拥有结构及 `backend_id` 串（仅调用期借用，**不缓存调用方指针**） |
| `arcx_backend_info` | Lib -> Caller | 必须 `== sizeof(...)` | `0` 或 `1`（输出写 `1`） | 输出 `reserved[7]` 全置 `0` | 调用方拥有容器本身；内嵌 `const char *` 归 `report` 所有 |
| `arcx_capability_entry` | Lib -> Caller | 必须 `== sizeof(...)` | `0` 或 `1`（输出写 `1`） | 输出 `reserved0`、`reserved[8]` 全置 `0` | 调用方拥有容器本身；内嵌 `const char *` 归 `report` 所有 |
| `arcx_capability_report` | Lib -> Caller (Opaque) | N/A（全不透明） | 快照自持协议号 | 内部隐藏可扩展字段 | 库分配，调用方独占，必须调用 `arcx_capability_report_free()` |

---

### 2.2 完整枚举审计表（10 个公开枚举 + C11/C++17 静态防重断言）

严格遵守 `D-BM-01` & `D-BM-15`：**`*_ANY = 0`（仅限 Query 过滤）**、**`*_NONE` / 首具体值 `= 1`**、**`2..999` 现行内置**、**`1000..1999` 扩展预留**、**`0x7FFFFFFF` 为 `*_INVALID` 上界哨兵**（结果输出中禁止出现任何 `*_ANY` 或 `*_INVALID`）。

| 枚举类型 | 完整成员与固定数值 | 合法输入范围 | 合法输出范围 | `arcx_cap_enum_kind` 对应 |
|---|---|---|---|---|
| **`arcx_format_id`** | `ANY=0`, `NONE=1`, `TAR_USTAR=2`, `TAR_PAX_RESTRICTED=3`, `TAR_PAX=4`, `TAR_GNUTAR=5`, `ZIP=6`, `7ZIP=7`, `EXT_BASE=1000`, `INVALID=0x7FFFFFFF` | `{0..7}`（拒 `1000`/`INVALID`） | `{1..7}`（**禁 `0`/`INVALID`**） | `ARCX_CAP_ENUM_FORMAT (1)` |
| **`arcx_filter_id`** | `ANY=0`, `NONE=1`, `GZIP=2`, `ZSTD=3`, `XZ=4`, `LZMA=5`, `BZIP2=6`, `LZ4=7`, `ZIPCRYPT=8`, `AES128=9`, `AES256=10`, `EXT_BASE=1000`, `INVALID=0x7FFFFFFF` | `{0..10}` | `{1..10}`（**禁 `0`/`INVALID`**） | `ARCX_CAP_ENUM_FILTER (2)` |
| **`arcx_cap_operation`** | `ANY=0`, `READ=1`, `WRITE=2`, `LIST=3`, `TEST=4`, `STREAM_READ=5`, `STREAM_WRITE=6`, `INVALID=0x7FFFFFFF` | `{0..6}` | `{1..6}`（**禁 `0`/`INVALID`**） | `ARCX_CAP_ENUM_OPERATION (3)` |
| **`arcx_cap_feature`** | `ANY=0`, `CORE_OP=1`, `COMPRESSION_LEVEL=2`, `MULTITHREAD=3`, `ENCRYPTION_READ=4`, `ENCRYPTION_WRITE=5`, `ENCRYPTION_METADATA=6`, `SOLID_ARCHIVE=7`, `UNICODE_NAMES=8`, `LARGE_FILE=9`, `SPARSE_FILES=10`, `SYMLINK_METADATA=11`, `HARDLINK_METADATA=12`, `SEEK_REQUIRED=13`, `RANDOM_ACCESS=14`, `CODEC_MEMORY_LIMIT=15`, `EXT_BASE=1000`, `INVALID=0x7FFFFFFF` | `{0..15}` | `{1..15}`（**禁 `0`/`INVALID`**） | `ARCX_CAP_ENUM_FEATURE (4)` |
| **`arcx_cap_state`** | `UNKNOWN=0`, `SUPPORTED=1`, `LIMITED=2`, `UNSUPPORTED=3`, `DISABLED=4`, `UNAVAILABLE=5` | 仅输出 | `{0..5}` | `ARCX_CAP_ENUM_STATE (5)` |
| **`arcx_cap_confidence`** | `NONE=0`, `LOW=1`, `MEDIUM=2`, `HIGH=3` | 仅输出 | `{0..3}` | `ARCX_CAP_ENUM_CONFIDENCE (6)` |
| **`arcx_cap_probe_mode`** | `UNSPECIFIED=0`, `SHALLOW=1`, `LAZY=2`, `FULL=3`, `FORCE_REPROBE=4` | `{1..4}`（**拒 `0`**） | 仅 Query 输入 | `ARCX_CAP_ENUM_PROBE_MODE (7)` |
| **`arcx_backend_status`** | `UNAVAILABLE=0`, `READY=1`, `DEFERRED=2` | 仅输出 | `{0..2}` | `ARCX_CAP_ENUM_BACKEND_STATUS (8)` |
| **`arcx_cap_eligibility`** | `NOT_EVALUATED=0`, `ELIGIBLE=1`, `REJECTED_RESOURCE_LIMIT=2` | 仅输出 | `{0..2}` | `ARCX_CAP_ENUM_ELIGIBILITY (9)` |
| **`arcx_cap_enum_kind`** | `FORMAT=1`, `FILTER=2`, `OPERATION=3`, `FEATURE=4`, `STATE=5`, `CONFIDENCE=6`, `PROBE_MODE=7`, `BACKEND_STATUS=8`, `ELIGIBILITY=9` | `{1..9}`（`enum_name`） | 仅输入 | 自身为查找索引键 |

> **编译期与运行期防重保证（进入 `include/arcx/capability.h` 与 `T-BM-01`）：** 头文件同时提供 `_Static_assert` / `static_assert`（验证 `ANY==0`、`NONE==1`、`ANY != NONE`、`STATE_UNKNOWN==0`、`INVALID==0x7FFFFFFF` 在 32 位有符号 `int` 内），且 `T-BM-01` 在运行期逐域遍历上述各枚举数组验证数值零重复、有序及输出项零哨兵泄漏。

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
   - **绝对不将 `ctx->limits`（`max_codec_memory_bytes`、`max_total_size_bytes`、`max_elapsed_ms` 等）放入缓存键**。
   - 只有完整基于事实（L1–L4 + 版本受限 L3）客观证明的固有能力才可进入缓存并反映在 `entry.state`。低预算 `Context` 绝不允许把已知固有状态（例如 `xz MULTITHREAD == LIMITED`）改写为 `UNKNOWN`。
2. **每 `Context` 执行资格评估（`Context Execution Constraints` -> `entry.eligibility`）：**
   - 在 `arcx_capability_query_run(ctx, ...)` 将缓存或实时探测到的固有条目深拷贝至本次 `report` 快照时，按 `ctx->limits` 正交计算：

| `arcx_cap_eligibility` | 数值 | 产生条件 | `entry.state` 是否改变 | `eligibility_reason` 约定 |
|---|---:|---|---|---|
| **`ARCX_CAP_ELIG_NOT_EVALUATED`** | `0` | 固有能力 `entry.state` 为 `UNKNOWN`、`UNSUPPORTED`、`DISABLED` 或 `UNAVAILABLE`（尚未具可用执行基础，不进行 Context 限额放行判定） | 保持原值不变 | `""`（固有原因见 `entry.reason`） |
| **`ARCX_CAP_ELIG_ELIGIBLE`** | `1` | 固有 `entry.state` 为 `SUPPORTED` 或 `LIMITED`，且与当前 `ctx->limits`（如 `max_codec_memory_bytes`、`max_threads`）兼容 | 保持原值不变 | `""` |
| **`ARCX_CAP_ELIG_REJECTED_RESOURCE_LIMIT`** | `2` | 固有 `entry.state` 为 `SUPPORTED` 或 `LIMITED`（后端确实有该能力），但受限于当前 `ctx->limits` 不准许在本 `Context` 使用（例如 `Context A` 配置 `max_codec_memory_bytes = 256 KiB` 低于所需估算边界，或要求硬性内存限制而当前编解码器只具备 `LIMITED` 约束能力） | **绝对保持原值（如 `LIMITED`/`SUPPORTED`），绝不篡改为 `UNKNOWN`！** | 非空可读诊断（如 `"ctx.max_codec_memory_bytes (262144) below codec requirement"`） |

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
2. **两级无环锁序、Single-Flight 与可取消 `arcx_zip_probe_gate`（`D-BM-11`）：**
   - **细粒度微秒级 `cache_mutex` + `probe_cond`：** 仅保护 L2 指纹核对、热缓存快照拷贝、`in_flight` 表登记与 `active_probe_budget_bytes` 预留会计；**不在持锁状态下执行任何耗时 L4 探针**。同一冷键的多线程并发查询通过 `in_flight` 合并为 **1 次** L4 实探（Single-Flight）。
   - **零锁嵌套：`cache_mutex` 与 `zip_gate_mutex` 永不嵌套！** 持有 `cache_mutex` 时绝不请求 `zip_gate_mutex`；持有或等待 `zip_gate_mutex` 时绝不持有 `cache_mutex`。
   - **可取消 `arcx_zip_probe_gate`：** 全部 `ARCX_FMT_ZIP` L4 探针在执行时由 `zip_gate_mutex + zip_gate_cond` 串行保护。竞争线程在 `zip_gate_busy == 1` 时调用 `platform/` `arcx_plat_cond_timedwait_ms(..., 5)`（POSIX `CLOCK_MONOTONIC` / Win32 `SleepConditionVariable*`，零 CPU 空转，零 `pthread_barrier_t`）；一旦收到 `arcx_context_request_cancel(ctx)`，线程在 `<= 5 ms` 唤醒周期内（测试预期 `<= 30 ms`）退出等待，释放预算预留，并在重新持 `cache_mutex` 后摘除自己的 `in_flight` 槽位、广播 `probe_cond` 并返 `ARCX_STATUS_CANCELLED`（不阻塞同周期的非 ZIP `tar+zstd` 并行探针）。
   - **同步第三方 CPU 调用不可强行中断：** 一旦已经进入 `libarchive` 同步 C 压缩/解压调用，协同取消只发生在探针循环间隙、自定义流回调与门控等待期，**绝不宣称可强行抢占或 `pthread_cancel` 终止运行中的第三方函数**。
3. **五域分离的 Probe Resource Budget 与真实保证声明（`D-BM-14`）：**
   - **全局并行探针协作预留上限 `<= 32 MiB`：** **ZIP 探针与非 ZIP 探针共享同一 `active_probe_budget_bytes <= 32 MiB` 全局预留池**。**明确声明：此 `32 MiB` 为已知可估算探针之间的内部协作预算上限，不是 OS 级 `RLIMIT_AS`/Win32 Job Memory 硬 RSS 上限，不构成硬内存沙箱保证！**
   - **单探针估算硬上限 `<= 16 MiB`：** 每项允许进入 L4 的算法必须给出可追溯静态估值来源（如 `gzip = 512 KiB`、`lz4 = 4 MiB`、`bzip2 = 8 MiB`、`zstd -T2 L1 = 8 MiB`、`xz -T1 L1 = 12 MiB` [`C2-04` 基于 `liblzma 5.8.5 lzma_easy_encoder_memusage(1) = 9,015,815 B` + 缓冲/状态与安全系数]）。
   - **探针输出缓冲硬上限 `<= 1 MiB`**（初始 `64 KiB`）。
   - **高内存 / 不可估界探针处置：** 对预估超 `16 MiB` 或内部堆不可事前估界的配置（如 `xz -T4` `P0-03` 实测 `~191 MiB` RSS），**直接拒绝执行 L4 探针并保持 `UNKNOWN`**（`[3008000, 3008011]` 内 `xz MT` 依 L3 实证维持 `LIMITED`）。
   - **禁止污染全局缓存：** 因探针预算不足跳过、等待取消、探针自身报错或 OOM 的任何结果**严禁写入全局固有能力缓存**；所有退出路径（包括过时 `start_epoch != state.probe_epoch` 丢弃）必须严格成对归还预留预算至 `0`。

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

（基线约束：C11 `-Werror` / MSVC `/W4 /WX`、Linux `ASan+UBSan` [`detect_leaks=1`]、**零 suppression TSan**、全程严禁 `pthread_barrier_t`，详见 [`tests/phase1/p1_03_design/TEST_MATRIX.md`](tests/phase1/p1_03_design/TEST_MATRIX.md)）

| 测试 ID | 覆盖主题 | 测试方法 | 预期能力状态 / 资格 / 错误码 | 量化验收标准 |
|---|---|---|---|---|
| **`T-BM-01`** | **API 生命周期、输入校验与枚举防重** | 1) `query_init` 错 `struct_size`/`NULL` 负向测试；2) 遍历 9 个枚举域全部成员值及 `enum_name`；3) 输入 `backend_id=""`/`flags!=0`/`reserved!=0`/`mode=UNSPECIFIED`/`*_INVALID`；4) `get_backend_info`/`get_entry` 错 `index`/`struct_size` 及 `report_free(NULL)` 与多次重复读取 | `OK` 返回 2 静态后端（`libarchive`, `external_process DEFERRED`）；全部非法输入返 `ARCX_STATUS_ERROR` + `ARCX_ERR_INVALID_ARGUMENT`，输出保持未改或 `NULL`；输出条目永无 `*_ANY`/`*_INVALID` | `_Static_assert` + `static_assert` + 运行期逐域无重复断言；所有 `enum_name` 非 `NULL` |
| **`T-BM-02`** | **后端缺失安全降级** | 测试桩置 L2 `archive_version_number()==0` 并执行 `query_run` | 查询仍返回 `ARCX_STATUS_OK`，`libarchive` 状态与条目全部为 `ARCX_CAP_STATE_UNAVAILABLE` | `0` 空指针解引用、`0` 崩溃、CTest 退出 `0` |
| **`T-BM-03`** | **L2 运行时符号与缺库诚实性** | 真实链接依赖库 + 桩模拟 `archive_zstd_version()` / `archive_openssl_version()` / `archive_cng_version()` 为 `NULL` | 对应压缩写/读及加密读立即报 **`UNAVAILABLE`**（`MEDIUM`/`HIGH`），禁止流向 L4 外部回退 | `evidence_source` 与真实库版本号指纹逐项核对一致 |
| **`T-BM-04`** | **L2 vs L1 漂移与版本越界** | 模拟 L2 `3.7.x` 与 `3.9.x (> 3008011)` | `L2 != L1` 触发指纹刷新使旧缓存失效；超 `3.8.11` 保留 `POLICY_INVARIANT`，高风险不可自证项（如 `xz codec_mem`）降为 **`UNKNOWN (LOW)`** | 指纹摘要字段变更、`UNKNOWN` 附版本边界诊断原因 |
| **`T-BM-05`** | **缓存隔离 & `state` vs `eligibility` 正交解耦** | `Context A (256 KiB)` 与 `Context B (512 MiB)` 顺序及反向交错查 `xz MT`、`tar+zstd`、`xz -T4`、`LARGE_FILE` | `xz -T4` / `LARGE_FILE` 保持 `state=UNKNOWN` + `eligibility=NOT_EVALUATED`；**`xz MT` 在 A 与 B 中 `entry.state` 均保持客观 `LIMITED`（绝不改 `UNKNOWN`），而 `A` 产出 `eligibility=REJECTED_RESOURCE_LIMIT`、`B` 产出 `ELIGIBLE`** | 白盒断言缓存键零 `max_codec_memory_bytes`；A 不污染缓存且不窃取 B 的 `ELIGIBLE` |
| **`T-BM-06`** | **L4 分层证据与 `STREAM_WRITE` 四分支** | 执行 `T-BM-06a..06e`：`READ`/`WRITE`、`STREAM_READ (seek_cb=NULL)`、`STREAM_WRITE` 四写分支（含 `bytes_per_block=0` 及短写闭环）、`threads=2` / `compression-level=3`、`AES` 读至 `data_block()` + 错密拒绝、`codec_mem`、`LARGE_FILE` | `tar_ustar`=`LIMITED`；`7zip STREAM_READ`=`UNSUPPORTED`；`zip STREAM_READ`=`LIMITED`；**`zstd`/`xz MULTITHREAD` 与 `COMPRESSION_LEVEL` 严格标 `LIMITED`**；`ZipCrypto`/`0.1 AES WRITE`=`DISABLED`；`LARGE_FILE`=`UNKNOWN` | 全 4 写分支覆盖计数及载荷字节逐一还原核对一致（四工具链分支 1 实测可进入） |
| **`T-BM-07`** | **`ARCHIVE_WARN` 分因映射** | `07a` 缺原生库/确认外部回退 WARN vs `07b` 选项/配置/功能 WARN | 均立刻 `archive_*_free()` 禁入 `open` 并保留 `archive_error_string()`；`07a`=`UNAVAILABLE`、`07b`=`UNSUPPORTED`/`LIMITED`（禁全标 `UNAVAILABLE`） | `ASan+LSan` `0` 泄漏、`0` 子进程、`reason` 含底层警告串 |
| **`T-BM-08`** | **禁止 API 与精确导出白名单审计** | Linux `nm -u`/`nm -D`/`readelf`；Windows `llvm-readobj --coff-exports`/`dumpbin` | 零禁用符号引用；**`libarcx` 导出精确白名单 `38/38`**（零 `archive_*`/`utf8proc_*`/内部符号泄漏） | 审计脚本精确匹配 `38/38`，`0` 违规符号 |
| **`T-BM-09`** | **无外部进程实证** | Linux `strace -f -e trace=process` + 投毒 Canary `PATH`；Windows `Win32 Job Object (ActiveProcessLimit=1)` + Canary `PATH` | Linux `fork/vfork/child execve == 0`；Windows `TotalProcesses == 1`；Canary 命中 `== 0` | 两端隔离进程统计日志 `PASS` |
| **`T-BM-10`** | **零磁盘副作用验证** | 空 CWD + 私有 `TMPDIR` + Linux `strace -e trace=%file` 跑全量探针 | CWD 与 `TMPDIR` 文件创建数 `== 0` | 目录前/后快照 diff 为空、`0` 临时文件写入 |
| **`T-BM-11`** | **`STREAM_WRITE` 异常回调、超时与越界拒续** | 四写入分支下注入 `write_cb` 返 `0` / `-1`、`close_cb` 返错、适配器内部 `ret > len` 及 `max_elapsed_ms` 检查点超时 | `0`/`-1` 立即返 `ARCHIVE_FATAL`（看门狗无死循环）；`ret > len` 立刻设错拒绝续写（禁截断）；超时返 `ARCX_ERR_RESOURCE_LIMIT`；失败结果禁入缓存 | `detect_leaks=1` `0` 泄漏；预留预算计数器精确回 `0` |
| **`T-BM-12`** | **缓存键、Epoch 隔离与跳过禁缓存** | 两次 `LAZY`；指纹 4 维分别注入变化；`FORCE_REPROBE` 与慢冷探针并发撞 `epoch`；触发预算不足跳过 | 热命中 `0` 重探；指纹变动立即失效；`start_epoch != state.probe_epoch` 过时结果丢弃不入缓存；跳过不写缓存；旧 `report` 在 `FORCE_REPROBE` 后读值不变有效 | 白盒 `probe_counter` 与 `epoch` 计数器精确匹配 |
| **`T-BM-13`** | **全阶段并发、共享预算、`T-BM-13d` ZIP 锁取消** | `T-BM-13a..13e`：`8` 线程 Single-Flight；ZIP+非 ZIP 共享 `<= 32 MiB`；A/B 交错读资格；`T-BM-13d` B 等待慢 ZIP Gate 期间被主线程 `request_cancel(ctx_b)` 同时 C 跑非 ZIP；销毁期唤醒所有等待者 | Single-Flight 仅跑 `1` 次；活跃预算峰值严格 `<= 32 MiB` 且退出归 `0`；C 零阻塞先完成；**B 在 `<= 30 ms` 返 `ARCX_STATUS_CANCELLED` 并彻底清理 `in_flight` 与预算**；TSan **零 suppression `exit=0`** | Linux Clang `TSan` `0` 警告退出 `0` + Windows MSVC/Clang 并行压测全过 |
| **`T-BM-14`** | **OOM 故障注入 & 成对回滚** | 分配器故障注入遍历第 `0..N` 次 `malloc`/`realloc`（覆盖并发预约与 `in_flight` 占位中路径） | 任一点失败均返回 `ARCX_STATUS_ERROR`、`*out_report == NULL`、`out_err == NULL` 不崩、全局缓存零污染、`active_probe_budget_bytes == 0` | `LSan` `0` 泄漏、预算归 `0` 断言 100% 通过 |
| **`T-BM-15`** | **C11/C++17 ABI 消费者与跨工具链矩阵** | Linux GCC/Clang（`PORTABLE`/`SYSTEM`、`ASan+UBSan`、零 suppression `TSan`）、Windows MSVC/Clang（`PORTABLE` `archive.lib`+`libzs.lib`）、独立 `find_package`/`pkg-config` C11/C++17 消费者 | 四平台 `-Werror` / `/WX` 零警告、`ARCX_API_FROZEN == 0`、独立包含 `<arcx/capability.h>` 无第三方头泄漏、`38/38` 白名单全过 | C11 & C++17 静态/动态消费者全部 `PASS` |

---

## 8. B8：开放问题、未冻结条款与外部审批签署检查表

### 8.1 遗留开放项与待实测验证清单（严禁私自改写为已解决）

| 编号 | 当前真实状态 | 说明与边界约束 |
|---|---|---|
| **`OPEN-01`** | **`PARTIAL`** | Linux 验证环境缺 `en_US.UTF-8` locale（当前仅 `C`/`C.utf8`/`POSIX`），与 `0.1` 不相冲突但限制非 `C.utf8` 覆盖宣称。 |
| **`OPEN-02`** | **`PARTIAL` / `TO_VALIDATE`** | `libarchive 3.8.11` ZIP `mktime`/`localtime_r` 引发 `libc` TSan 竞态。**`0.1` 依然严禁多 `arcx_context` 并发 ZIP 头部操作**；`arcx_zip_probe_gate` 仅串行保护 Backend Manager 内部 L4 ZIP 探针。 |
| **`OPEN-03`** | **`DEFERRED`** | macOS `APFS` 实卷与 `.dylib` 符号导出尚未上机实测。 |
| **`OPEN-04`** | **`NOT_TESTED` / `PLANNED`** | `ARCX` 商标/包名/域名查重及正式私密安全响应通道尚未建立。 |
| **`OPEN-CI-01`** | **`OPEN`** | GitHub Actions Windows Clang 使用回退版本 `LLVM 22.1.8`（`23.1.4` 下载返回 HTTP `404`），且外网安装包公式 SHA-256 校验仍未落实（本机 Windows 使用 `LLVM 23.1.4`）。 |
| **`OPEN-P103-03`–`05`** | **`TO_VALIDATE`** | 待 `P1-03-02` 编码完成后实测：L4 冷启动/全量探针耗时、并发 `T-BM-13d` 零 suppression TSan `exit=0` 与 L2 运行时指纹变动失效。 |
| **`TO_REVIEW`（`P1-02A` 旧项）** | **`UNFROZEN / TO_REVIEW`** | `arcx_context_check_checkpoint()` 与 `arcx_context_monotonic_now_ns()` 继续保留在原有 30 符号中，待 `0.2+` 操作层落地前复评去留。 |

### 8.2 外部复审批准门槛（Part C 强制门禁）

在外部独立审查明确批准本审批包之前，本仓库严格保持以下不可越界红线：
1. **禁止创建** `include/arcx/capability.h`、`src/libarcx/capability/` 与 `src/libarcx/backend/`；
2. **禁止修改** 既有 `30/30` 导出符号白名单（`libarcx.map` 与 PE 导出检查保持 **30** 不变）；
3. **禁止更改** `ARCX_API_FROZEN`（必须保持 `0`）；
4. **禁止开始** L1–L4 实际探测 C 业务代码及归档读写/压缩/解压实现。

> **批准签署检查项（待外部审查回复）：**
> - [ ] 批准上述 **8** 个拟议公开函数原型及参数/错误契约（`P1-03-02` 白名单由 `30` 扩至 `38`）；
> - [ ] 批准 `arcx_capability_query` / `arcx_backend_info` / `arcx_capability_entry` 结构体 ABI 布局及生命周期所有权契约；
> - [ ] 批准 10 个枚举定值及 `*_ANY=0` / `*_INVALID=0x7FFFFFFF` / `execution_eligibility` 正交分离模型；
> - [ ] 批准按 `T-BM-01`–`T-BM-15` 授权启动 `P1-03-02` Backend Manager 实现阶段（仍维持 `ARCX_API_FROZEN == 0` 且不进入归档业务读写）。
