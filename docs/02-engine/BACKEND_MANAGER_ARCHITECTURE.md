# ARCX `Backend Manager` 与四层能力探测架构规范（`P1-03-00`）

- **状态：** `PROPOSED_FOR_REVIEW`（`P1-03-00 DESIGN REVIEW REQUIRED` — 本阶段**仅设计**，未实现 C 代码）
- **关联文档：** [`P1_03_BACKEND_MANAGER_DESIGN.md`](../../P1_03_BACKEND_MANAGER_DESIGN.md)、[`CAPABILITY_MODEL.md`](CAPABILITY_MODEL.md)、[`BACKEND_SYSTEM.md`](BACKEND_SYSTEM.md)、[`ADR-0012-backend-manager.md`](../decisions/ADR-0012-backend-manager.md)

---

## 1. 模块职责边界与依赖拓扑

`Backend Manager` 是 ARCX `0.1 Core Skeleton` 中连接核心执行环境（`core/`）与底层归档编解码依赖（`libarchive`）的唯一隔离控制面。其职责**严格收口为四项**：
1. 维护编译期静态后端注册表（Static Backend Registry）并隔离元数据与运行态；
2. 在安全门禁与双锁守卫下协调执行 L1–L4 能力探测；
3. 管理进程级只读能力缓存与可安全释放的能力报告快照；
4. 为后续 `P1-04` 诊断接口（`doctor`/`backends`/`formats`）和未来 `Policy Engine` 提供诚实、带可信度证据的能力查询。

**严格禁止边界：** `Backend Manager` 在 `P1-03` 中**不**提供归档解压、压缩、条目列表执行入口，**不**接触磁盘写盘路径，**不**依赖 `src/libarcx/path/`，且在 `include/arcx/` 中**绝对不暴露 `<archive.h>` 或平台原生句柄**。

```mermaid
flowchart TD
    PublicAPI["Public C API (include/arcx/*.h, ARC_API_FROZEN == 0)"]
    CoreMod["Core Layer (src/libarcx/core: context, error)"]
    BM["Backend Manager (src/libarcx/backend/backend_manager.c)"]
    Registry["Static Backend Registry (const arcx_backend_descriptor)"]
    CapEngine["Capability Engine (src/libarcx/capability: L1-L4 & Cache)"]
    Adapter["Libarchive Adapter (src/libarcx/backend/libarchive_adapter.c)"]
    ExtStub["External Process Adapter (DEFERRED Metadata Placeholder)"]
    Platform["Platform Primitives (src/libarcx/platform: Mutex, Clock, Init)"]
    LibArchive["libarchive 3.8.x Runtime (SYSTEM or PORTABLE, Hidden Symbols)"]
    FuturePolicy["Future P1-04 Diag CLI & 0.4 Policy Engine (Consume Immutable Snapshot)"]

    PublicAPI --> CoreMod
    PublicAPI --> BM
    FuturePolicy -.-> PublicAPI
    BM --> CoreMod
    BM --> Registry
    BM --> CapEngine
    BM --> Platform
    CapEngine --> Adapter
    CapEngine --> ExtStub
    CapEngine --> Platform
    Adapter --> Platform
    Adapter --> LibArchive
```

---

## 2. 静态注册表与元数据 vs 运行状态分离

### 2.1 不可变静态描述符（Compile-Time Constant）

```c
/* 内部头文件 src/libarcx/backend/backend_internal.h（草案，P1-03-00 尚未创建） */
typedef enum arcx_backend_kind {
    ARCX_BACKEND_KIND_NATIVE_LIB = 1,
    ARCX_BACKEND_KIND_EXTERNAL_CLI = 2   /* DEFERRED placeholder */
} arcx_backend_kind;

typedef struct arcx_backend_vtable {
    /* L2 运行时库版本/符号/依赖库指针检查，绝不触发外部进程 */
    arcx_result_status (*probe_runtime_l2)(
        arcx_backend_runtime_info *out_rt,
        arcx_error **out_err
    );
    /* L4 纯内存微型操作探针（针对单一能力切片执行，必须零磁盘零子进程） */
    arcx_result_status (*probe_micro_l4)(
        const arcx_cap_probe_target *target,
        arcx_capability_entry *out_entry,
        arcx_error **out_err
    );
} arcx_backend_vtable;

typedef struct arcx_backend_descriptor {
    const char *backend_id;          /* "libarchive" | "external_process" */
    const char *display_name;
    arcx_backend_kind kind;
    uint8_t enabled_in_build;        /* 1 for libarchive when linked; 0 for external_process (DEFERRED) */
    uint8_t is_deferred;             /* 0 for libarchive; 1 for external_process */
    const char *compile_version_str; /* L1 compile-time ARCHIVE_VERSION_ONLY_STRING or "N/A" */
    int32_t compile_version_num;     /* L1 compile-time ARCHIVE_VERSION_NUMBER or 0 */
    const arcx_backend_vtable *vtable; /* NULL when deferred/not built */
} arcx_backend_descriptor;
```

### 2.2 动态运行态与进程级缓存（Runtime Isolated State）

- 静态注册表数组为只读 `.rodata`，绝不原地修改；
- 运行期状态由 `arcx_backend_manager_state` 单例管理，受 `platform/` 互斥锁保护：
  - 每个已注册后端对应独立的运行槽位 `arcx_backend_slot_state`：
    - `lifecycle_state`（`UNINITIALIZED` / `RUNTIME_READY` / `UNAVAILABLE` / `DEFERRED`）
    - `runtime_fingerprint`（运行时库版本号 + `archive_version_details()` 摘要哈希 + 构建依赖模式标记）
    - `probe_epoch`（全局强制重探代际计数器）
    - L4 缓存条目表（按键 `(format_id, filter_id, operation, feature)` 存储已完结探针结果、耗时微秒、`evidence_source` 和 `probe_epoch`）

```mermaid
stateDiagram-v2
    [*] --> STATIC_REGISTERED: "Process Load (.rodata descriptors)"
    STATIC_REGISTERED --> DEFERRED: "is_deferred == 1 (external_process)"
    STATIC_REGISTERED --> BOOTSTRAPPING: "arcx_backend_manager_init()"
    BOOTSTRAPPING --> L2_UNAVAILABLE: "archive_version_number() == 0 or missing library"
    BOOTSTRAPPING --> L2_L3_READY: "L2 runtime symbols OK & L3 rule table loaded"
    L2_L3_READY --> CACHED_QUERY: "Query Snapshot (Read Cached / Lazy On-Demand L4)"
    CACHED_QUERY --> CACHED_QUERY: "Fingerprint Match -> Return Immutable Snapshot"
    CACHED_QUERY --> REPROBING: "force_reprobe OR Runtime Fingerprint Mismatch"
    REPROBING --> L2_L3_READY: "Rebuild L2/L3 & Clear Stale L4 Entries"
    CACHED_QUERY --> SHUTDOWN: "Controlled Teardown / Test Reset"
    L2_UNAVAILABLE --> SHUTDOWN: "Controlled Teardown"
    DEFERRED --> SHUTDOWN: "Zero Cleanup Required"
    SHUTDOWN --> [*]
```

---

## 3. 能力数据模型：`operation` 与 `feature` 正交防歧义设计

为了避免 `CAPABILITY_MODEL.md` 中的“操作”与“特性”在同一枚举里重叠冲突（导致同一能力出现两条矛盾记录），`P1-03` 统一采用**作用域绑定模型**：

1. **核心维度键（Primary Scope）：** `(backend_id, format_id, filter_id, operation, feature)`
   - **`format_id`：** `ARCX_FMT_NONE`（裸压缩流 `--stream`）、`ARCX_FMT_TAR_USTAR`、`ARCX_FMT_TAR_PAX_RESTRICTED`、`ARCX_FMT_TAR_PAX`、`ARCX_FMT_TAR_GNUTAR`、`ARCX_FMT_ZIP`、`ARCX_FMT_7ZIP`（Tier-3 扩展保持 `DISABLED`）。
   - **`filter_id`：** `ARCX_FLT_NONE`（无过滤/内部编码）、`ARCX_FLT_GZIP`、`ARCX_FLT_ZSTD`、`ARCX_FLT_XZ`、`ARCX_FLT_LZMA`、`ARCX_FLT_BZIP2`、`ARCX_FLT_LZ4`、`ARCX_FLT_ZIPCRYPT`、`ARCX_FLT_AES128`、`ARCX_FLT_AES256`（`lrzip`/`grzip` 等永久 `UNAVAILABLE`/`DISABLED`）。
   - **`operation`：** `READ`、`WRITE`、`LIST`、`TEST`、`STREAM_READ`、`STREAM_WRITE`。
   - **`feature`：**
     - `ARCX_FEAT_CORE_OP`（代表该 `(format_id, filter_id, operation)` 基础读写/流式操作本身是否支持）；
     - 附加限定特性：`ARCX_FEAT_COMPRESSION_LEVEL`、`ARCX_FEAT_MULTITHREAD`、`ARCX_FEAT_ENCRYPTION_READ`、`ARCX_FEAT_ENCRYPTION_WRITE`、`ARCX_FEAT_ENCRYPTION_METADATA`、`ARCX_FEAT_SOLID_ARCHIVE`、`ARCX_FEAT_UNICODE_NAMES`、`ARCX_FEAT_LARGE_FILE`、`ARCX_FEAT_SPARSE_FILES`、`ARCX_FEAT_SYMLINK_METADATA`、`ARCX_FEAT_HARDLINK_METADATA`、`ARCX_FEAT_SEEK_REQUIRED`、`ARCX_FEAT_RANDOM_ACCESS`、`ARCX_FEAT_CODEC_MEMORY_LIMIT`。
2. **明确绑定规则（消除冗余）：**
   - 当 `feature == ARCX_FEAT_CORE_OP` 时，记录表达的是该 `(format_id, filter_id, operation)` 基础组合能否运行；
   - 若基础 `CORE_OP` 为 `UNSUPPORTED`、`DISABLED` 或 `UNAVAILABLE`，其派生特征记录**不得高于基础状态**（自动受限于基础状态）；
   - `MULTITHREAD` 仅适用于 `WRITE` / `STREAM_WRITE`；`CODEC_MEMORY_LIMIT` 仅绑定于 `READ` / `STREAM_READ` / `TEST`（对应 Phase 0 `max_codec_memory_bytes` 审计结论）；`ENCRYPTION_*` 明确拆分读与写（例如 ZIP `ZipCrypto` 读写：`READ = LIMITED/LEGACY_ONLY` 或 `SUPPORTED(兼容只读)` 视策略而定，`WRITE = DISABLED`）。

### 3.1 状态优先级与自动选择过滤规则

- **状态约束严格优先级（从强否定到可用）：**
  `DISABLED` > `UNAVAILABLE` > `UNSUPPORTED` > `UNKNOWN` > `LIMITED` > `SUPPORTED`
- **`Policy Engine` 候选过滤硬规则：**
  1. 凡 `state` 属于 `{DISABLED, UNAVAILABLE, UNSUPPORTED, UNKNOWN}` 者，**一律禁止选入自动执行计划**；
  2. 仅允许 `SUPPORTED`（置信度 `HIGH`）及满足显式策略前提（且向用户/计划输出明确 `warnings`）的 `LIMITED` 候选进入规则树匹配；
  3. 当某条目在 L4 未执行（如惰性项处于 `ARCX_CAP_QUERY_SHALLOW` 模式）且无 L3 明确硬否定约束时，其 `CORE_OP` 或 `feature` 状态必须报告为 **`UNKNOWN`**（附 `confidence = ARCX_CONF_LOW`），**严禁把 `UNKNOWN` 视为 `SUPPORTED`**。

---

## 4. 四层探测执行时序与缓存流程

```mermaid
sequenceDiagram
    participant Caller as "Caller / Future Policy Engine"
    participant BM as "Backend Manager"
    participant Lock as "Platform Global Init/Probe Mutex"
    participant Cache as "Process L2-L4 Cache"
    participant Adapter as "Libarchive Adapter"
    participant Lib as "libarchive Runtime (.so / .dll)"

    Caller->>BM: "arcx_capability_query(ctx, &query, &out_report, &out_err)"
    BM->>BM: "Validate ctx (single-thread owner) & query struct_size/version"
    BM->>Lock: "Acquire Global Manager Mutex"
    BM->>Adapter: "Read live L2 runtime fingerprint (archive_version_number & details)"
    Adapter->>Lib: "archive_version_number(), archive_version_details()"
    Lib-->>Adapter: "runtime_ver, runtime_details"
    alt "Runtime Fingerprint Changed OR force_reprobe == 1"
        BM->>Cache: "Invalidate cached L2/L4 entries, bump probe_epoch"
    end
    alt "Backend missing / deferred"
        BM-->>Cache: "Mark backend UNAVAILABLE or DEFERRED"
    else "L2 & L3 Baseline Ready"
        BM->>Cache: "Check L4 cache entries for requested scope"
        alt "Cache Miss AND Query Permits L4 Probe"
            BM->>Adapter: "Execute pure in-memory L4 micro-probe (0 disk, 0 fork)"
            Adapter->>Lib: "archive_write_open_memory / archive_read_open_memory + exact format/filter"
            alt "Any *_support/*_add_filter/*_set_options returns != ARCHIVE_OK (incl. ARCHIVE_WARN)"
                Adapter->>Lib: "archive_write_free / archive_read_free immediately"
                Adapter-->>BM: "state = UNAVAILABLE/UNSUPPORTED, confidence = HIGH"
            else "In-memory roundtrip & sample check == ARCHIVE_OK"
                Adapter->>Lib: "archive_write_free / archive_read_free"
                Adapter-->>BM: "state = SUPPORTED or LIMITED (if L3 hard bound applies), confidence = HIGH"
            end
            BM->>Cache: "Store immutable entry stamped with probe_epoch"
        end
    end
    BM->>BM: "Deep-copy immutable arcx_capability_report snapshot inside Lock or from immutable entry"
    BM->>Lock: "Release Global Manager Mutex"
    BM-->>Caller: "Return ARCX_STATUS_OK & caller-owned arcx_capability_report*"
```

---

## 5. 并发隔离与生命周期规则

1. **所有权：** Caller 通过 `arcx_capability_query()` 获取只读不透明对象 `arcx_capability_report *`（或 `arcx_backend_list *`），拥有其内存所有权，必须通过专属 `arcx_capability_report_free()` 释放；报告中的字符串与数组字段生命周期严格绑定至该报告对象。
2. **线程模型：**
   - **进程全局探测锁：** `Backend Manager` 内部通过 `platform/` 互斥原语串行化 L2 指纹检验、L4 微型探针执行以及全局能力缓存写入，避免多线程初始化各自运行 `arcx_context` 时同时发起重复 `zip_zstd` 探针，或并发触发未插桩系统库初始化竞争；
   - **不持有跨长周期 IO 锁：** 查询时仅在内存探针 / 快照复制微秒级周期持锁，报告构建完成后即解锁；
   - **单一 `arcx_context` 边界：** 调用 `arcx_capability_query(ctx, ...)` 时仍必须遵守 `ctx` 的单线程使用原则（不可与同一 `ctx` 其他业务方法并发，且探测长耗时循环可检查 `arcx_context_is_cancelled(ctx)` 取消令牌）；
   - **`OPEN-02` 明确边界：** 本模块不启用、不承诺多 `arcx_context` 并发 ZIP 读写；仅在设计中为将来 `0.2+` 预留 `arcx_zip_tz_mutex` 接口槽位（当前状态保持 `TO_VALIDATE`）。
