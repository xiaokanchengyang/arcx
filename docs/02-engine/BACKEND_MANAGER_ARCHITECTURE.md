# ARCX `Backend Manager` 与四层能力探测架构规范（`P1-03-00-R1`）

- **状态：** `PROPOSED_FOR_REVIEW`（`P1-03-00-R1 DESIGN REVIEW REQUIRED` — 本阶段**仅设计修订**，未实现任何 C 代码）
- **基线：** 分支 `phase1-p1-02b-path-engine` · `7e11d34` · Run [`48936765730`](https://github.com/xiaokanchengyang/arcx/actions/runs/48936765730)
- **关联文档：** [`P1_03_BACKEND_MANAGER_DESIGN.md`](../../P1_03_BACKEND_MANAGER_DESIGN.md)、[`CAPABILITY_MODEL.md`](CAPABILITY_MODEL.md)、[`BACKEND_SYSTEM.md`](BACKEND_SYSTEM.md)、[`ADR-0012-backend-manager.md`](../decisions/ADR-0012-backend-manager.md)、[`DECISION_LOG.md`](../../tests/phase1/p1_03_design/DECISION_LOG.md)

---

## 1. 模块职责边界与依赖拓扑

`Backend Manager` 是 ARCX `0.1 Core Skeleton` 中连接核心执行环境（`core/`）与底层归档编解码依赖（`libarchive`）的唯一隔离控制面。其职责**严格收口为四项**：
1. 维护编译期只读静态后端注册表（Static Backend Registry），严格隔离元数据与运行态；
2. 在安全门禁与细粒度两级锁/Single-Flight 守卫下协调执行 L1–L4 能力探测；
3. 管理有界进程级只读能力缓存，并构造调用方独占、内部无外部可变引用的不可变快照 `arcx_capability_report *`；
4. 为后续 `P1-04` 诊断接口（`doctor`/`backends`/`formats`）和未来 `Policy Engine` 提供版本受控、带真实可信度证据的能力查询。

**严格禁止边界：** `Backend Manager` 在 `P1-03` 中**不**提供归档解压、压缩、条目列表执行入口，**不**接触磁盘写盘路径，**不**依赖 `src/libarcx/path/`，且在 `include/arcx/` 中**绝对不暴露 `<archive.h>` 或平台原生句柄**。

```mermaid
flowchart TD
    PublicAPI["Public C API (include/arcx/*.h, ARCX_API_FROZEN == 0, 8 proposed symbols pending)"]
    CoreMod["Core Layer (src/libarcx/core: context, error)"]
    BM["Backend Manager (src/libarcx/backend/backend_manager.c)"]
    Registry["Static Backend Registry (.rodata arcx_backend_descriptor)"]
    CapEngine["Capability Engine (src/libarcx/capability: L1-L4, Bounded Cache & Single-Flight)"]
    Adapter["Libarchive Adapter (src/libarcx/backend/libarchive_adapter.c)"]
    ExtStub["External Process Adapter (DEFERRED Metadata Placeholder)"]
    Platform["Platform Primitives (src/libarcx/platform: Cache Mutex, Condvar, ZipTzMutex, Clock)"]
    LibArchive["libarchive 3.8.11 Runtime (SYSTEM or PORTABLE static, Hidden Symbols)"]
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

### 2.1 不可变静态描述符（Compile-Time Constant `.rodata`）

```c
/* 内部头文件 src/libarcx/backend/backend_internal.h（草案，P1-03-00-R1 尚未创建） */
typedef enum arcx_backend_kind {
    ARCX_BACKEND_KIND_NATIVE_LIB = 1,
    ARCX_BACKEND_KIND_EXTERNAL_CLI = 2   /* DEFERRED placeholder */
} arcx_backend_kind;

typedef struct arcx_backend_vtable {
    /* L2 运行时库版本/符号/依赖库指针与指纹采集，绝不触发外部进程 */
    arcx_result_status (*probe_runtime_l2)(
        arcx_backend_runtime_info *out_rt,
        arcx_error **out_err
    );
    /* L4 纯内存微型操作探针（针对单一能力切片执行，零磁盘零子进程；ZIP 探针须先持 zip_tz_mutex） */
    arcx_result_status (*probe_micro_l4)(
        const arcx_cap_probe_target *target,
        uint64_t max_codec_memory_bytes,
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

### 2.2 动态运行态、精确结构化指纹与有界进程缓存

- 静态注册表数组位于只读 `.rodata`，绝不原地修改；
- 运行期状态由 `arcx_backend_manager_state` 单例管理，内含两类隔离的 `platform/` 锁：
  1. `cache_mutex` + `probe_cond`：仅短时保护运行态指纹、热缓存读/提交及 `in_flight` Single-Flight 槽位列表（**绝不在持 `cache_mutex` 期间执行 L4 编码/解码！**）；
  2. `zip_tz_mutex`：专用于隔离所有 `ARCX_FMT_ZIP` L4 探针，防止并发 ZIP `mktime`/`localtime_r` 竞态（并预留为 `0.2+` `arcx_zip_tz_mutex` 架构槽位，`TO_VALIDATE`）。
- **精确运行态指纹结构（`arcx_runtime_fingerprint`）：**
  - `uint32_t abi_magic` (`ARCX_CAP_CACHE_ABI_MAGIC`)
  - `uint32_t probe_protocol_version` (L4 探针协议版本，初值 `1u`)
  - `uint32_t dependency_mode` (`ARCX_DEP_MODE_SYSTEM=1` / `ARCX_DEP_MODE_PORTABLE=2`)
  - `int32_t compile_version_num` (`ARCHIVE_VERSION_NUMBER`)
  - `int32_t runtime_version_num` (`archive_version_number()`)
  - `uint64_t details_siphash`（对规范化 `archive_version_details()` 及全量原生依赖查询串 `zlib`/`liblzma`/`bzlib`/`liblz4`/`libzstd`/`liblzo2`/`openssl`/`cng`/`mbedtls`/`nettle`/`commoncrypto`/`wincrypt` 拼接做密钥/固定域哈希，并与格式化指纹文本 `runtime_fingerprint_text` 同步保存）
  - `uint64_t probe_epoch`（初始 `1u`，随每次指纹变化或 `ARCX_CAP_PROBE_FORCE_REPROBE` 递增 `1`）
  - *可选诊断元数据（不放入热点查询比对）：* OS 镜像标识（如 Linux `NT_GNU_BUILD_ID` / PE `TimeDateStamp`，用于 `doctor` 排错）。
- **热替换 vs 跨进程升级语义：** OS 动态链接器在同进程内不会未经显式 `dlclose`/`dlopen` 静默替换已映射的 `.so`/`.dll` 代码页；包管理器升级生效于新建进程（天然从零构建缓存），而测试桩或显式重载场景通过 L2 实时比对 + `ARCX_CAP_PROBE_FORCE_REPROBE` 触发 `probe_epoch++` 清空旧缓存。
- **缓存空间硬界：** 进程级能力缓存条目池受固定配额控制（上限 **`<= 512` 条记录 / `<= 256 KiB`** 内存），防止异常查询扇出导致缓存无限增长。

```mermaid
stateDiagram-v2
    [*] --> STATIC_REGISTERED: "Process Load (.rodata descriptors)"
    STATIC_REGISTERED --> DEFERRED: "is_deferred == 1 (external_process)"
    STATIC_REGISTERED --> BOOTSTRAPPING: "arcx_backend_manager_init()"
    BOOTSTRAPPING --> L2_UNAVAILABLE: "archive_version_number() == 0 or missing library"
    BOOTSTRAPPING --> L2_L3_READY: "L2 runtime symbols OK & L3 version-scoped rules loaded"
    L2_L3_READY --> CACHED_QUERY: "Short cache_mutex check (Fingerprint Match + Copy Snapshot)"
    CACHED_QUERY --> IN_FLIGHT_PROBE: "Cache Miss & Probe Mode Permits L4 -> Register Key, Unlock cache_mutex"
    IN_FLIGHT_PROBE --> CACHED_QUERY: "Re-lock cache_mutex, Commit Epoch-Stamped Entry, Wake Waiters"
    CACHED_QUERY --> REPROBING: "ARCX_CAP_PROBE_FORCE_REPROBE OR Fingerprint Mismatch"
    REPROBING --> L2_L3_READY: "Increment probe_epoch & Evict Stale Cache"
    CACHED_QUERY --> SHUTDOWN: "Controlled Teardown / Test Reset"
    L2_UNAVAILABLE --> SHUTDOWN: "Controlled Teardown"
    DEFERRED --> SHUTDOWN: "Zero Cleanup Required"
    SHUTDOWN --> [*]
```

---

## 3. 能力数据模型：无冲突枚举契约与正交防歧义设计

### 3.1 枚举值严格分配律（消除 `NONE == ANY == 0` 冲突）

所有查询维度枚举统一遵守以下规则（且常量上限控制在 `int` 正值范围内，完全符合 ISO C11 `-Wpedantic`）：
- **`0` (`*_ANY`)：** **专用于 `arcx_capability_query` 筛选通配符**（使 C11 `{0}` 零初始化自然表达“不过滤此维”）；**绝不允许出现在 `arcx_capability_entry` 返回结果条目中！**
- **`1` (`*_NONE` / `CORE_OP` / `READ`)：** 具体的“无外层容器（`--stream` 裸流）”、“无过滤/容器内置（`none`）”或核心主操作枚举值，与通配符 `0` 严格正交分离；
- **`2..999`：** `0.1` 稳定内置枚举成员；
- **`1000..1999`：** 预留给后续 Phase 2+ 扩展成员，避免重排现有 ABI 数值；
- **`0x7FFFFFFF` (`*_INVALID`)：** 保留上界无效哨兵（禁止当作合法输入或输出）。

### 3.2 `operation` 与 `feature` 正交作用域绑定

1. **核心维度键（Primary Scope）：** `(backend_id, format_id, filter_id, operation, feature)`
   - **`format_id`：** `ARCX_FMT_ANY (0)` [仅查询]；具体值 `ARCX_FMT_NONE (1)`、`ARCX_FMT_TAR_USTAR (2)`、`ARCX_FMT_TAR_PAX_RESTRICTED (3)`、`ARCX_FMT_TAR_PAX (4)`、`ARCX_FMT_TAR_GNUTAR (5)`、`ARCX_FMT_ZIP (6)`、`ARCX_FMT_7ZIP (7)`。
   - **`filter_id`：** `ARCX_FLT_ANY (0)` [仅查询]；具体值 `ARCX_FLT_NONE (1)`、`ARCX_FLT_GZIP (2)`、`ARCX_FLT_ZSTD (3)`、`ARCX_FLT_XZ (4)`、`ARCX_FLT_LZMA (5)`、`ARCX_FLT_BZIP2 (6)`、`ARCX_FLT_LZ4 (7)`、`ARCX_FLT_ZIPCRYPT (8)`、`ARCX_FLT_AES128 (9)`、`ARCX_FLT_AES256 (10)`。
   - **`operation`：** `ARCX_CAP_OP_ANY (0)` [仅查询]；具体值 `READ (1)`、`WRITE (2)`、`LIST (3)`、`TEST (4)`、`STREAM_READ (5)`、`STREAM_WRITE (6)`。
   - **`feature`：** `ARCX_CAP_FEAT_ANY (0)` [仅查询]；具体值 `CORE_OP (1)`、`COMPRESSION_LEVEL (2)`、`MULTITHREAD (3)`、`ENCRYPTION_READ (4)`、`ENCRYPTION_WRITE (5)`、`ENCRYPTION_METADATA (6)`、`SOLID_ARCHIVE (7)`、`UNICODE_NAMES (8)`、`LARGE_FILE (9)`、`SPARSE_FILES (10)`、`SYMLINK_METADATA (11)`、`HARDLINK_METADATA (12)`、`SEEK_REQUIRED (13)`、`RANDOM_ACCESS (14)`、`CODEC_MEMORY_LIMIT (15)`。
2. **绑定硬规则：**
   - 当 `CORE_OP` 为 `UNSUPPORTED`、`DISABLED` 或 `UNAVAILABLE` 时，同轴派生的附加特性记录状态**不得高于 `CORE_OP`**；
   - `MULTITHREAD` 与 `COMPRESSION_LEVEL` 仅绑定 `WRITE` / `STREAM_WRITE`；
   - `CODEC_MEMORY_LIMIT` 仅绑定 `READ` / `STREAM_READ` / `TEST`；
   - `ENCRYPTION_READ` 仅绑定 `READ` / `LIST` / `TEST` / `STREAM_READ`；`ENCRYPTION_WRITE` 仅绑定 `WRITE` / `STREAM_WRITE`。

### 3.3 状态优先级与自动选择过滤规则

- **状态约束严格优先级（从强否定到可用）：**
  `DISABLED` > `UNAVAILABLE` > `UNSUPPORTED` > `UNKNOWN` > `LIMITED` > `SUPPORTED`
- **`Policy Engine` 候选过滤硬规则：**
  1. 凡 `state` 属于 `{DISABLED, UNAVAILABLE, UNSUPPORTED, UNKNOWN}` 者，**一律禁止选入自动执行计划**；
  2. 仅允许 `SUPPORTED`（置信度 `HIGH`）及满足显式策略前提（且向调用方输出明确 `warnings`）的 `LIMITED` 候选进入规则树匹配；
  3. 对未经对应 L4 实证的能力（含 `SHALLOW` 查询冷项、超 `3.8.11` 版本且无直接证明的新功能、`LARGE_FILE` 等高开销项），**一律保持 `UNKNOWN` (`LOW`)，绝不升级为 `SUPPORTED`**。

---

## 4. 两级并发、Single-Flight 与取消响应执行时序

```mermaid
sequenceDiagram
    participant Caller as "Caller (Thread owning ctx)"
    participant BM as "Backend Manager"
    participant CacheLock as "cache_mutex + probe_cond"
    participant ZipLock as "arcx_zip_tz_mutex (ZIP probes only)"
    participant Adapter as "Libarchive Adapter"

    Caller->>BM: "arcx_capability_query_run(ctx, &query, &out_report, &out_err)"
    BM->>BM: "Check ctx (single-owner), check cancel flag, validate query & backend_id"
    BM->>CacheLock: "Lock cache_mutex"
    BM->>Adapter: "Lightweight L2 fingerprint check"
    alt "Fingerprint Changed OR mode == ARCX_CAP_PROBE_FORCE_REPROBE"
        BM->>CacheLock: "probe_epoch++, clear stale cache entries"
    end
    BM->>CacheLock: "Lookup requested scope in bounded cache"
    alt "Hot Cache Hit OR mode == ARCX_CAP_PROBE_SHALLOW"
        BM->>BM: "Copy cached + L1-L3 entries into report builder buffer"
        BM->>CacheLock: "Unlock cache_mutex"
    else "Cold Cache Miss AND Probe Permits L4"
        alt "Same Key Already In-Flight by Peer Thread"
            BM->>CacheLock: "Wait on probe_cond (check ctx cancel on wakeup/timeout!)"
            Note over BM,CacheLock: "If cancelled while waiting -> Unlock & return ARCX_STATUS_CANCELLED"
        else "This Thread Claims Single-Flight Ownership"
            BM->>CacheLock: "Register key in in_flight table & UNLOCK cache_mutex"
            Note over BM,Adapter: "cache_mutex NOT held during potentially 31ms L4 codec calls!"
            alt "target format == ARCX_FMT_ZIP"
                BM->>ZipLock: "Acquire arcx_zip_tz_mutex (check cancel before/after wait)"
            end
            BM->>Adapter: "Execute pure in-memory L4 micro-probe (5-domain budget gate, 0 disk, 0 fork)"
            Adapter-->>BM: "L4 + L3 resolved entry (immediate free on ARCHIVE_WARN/err)"
            opt "target format == ARCX_FMT_ZIP"
                BM->>ZipLock: "Release arcx_zip_tz_mutex"
            end
            BM->>CacheLock: "Re-lock cache_mutex, commit entry (if epoch unchanged), erase in_flight, broadcast probe_cond"
            BM->>CacheLock: "Copy snapshot into report builder & UNLOCK cache_mutex"
        end
    end
    BM-->>Caller: "Return immutable caller-owned arcx_capability_report* (or ARCX_STATUS_CANCELLED)"
```

---

## 5. 并发隔离、取消边界与生命周期规则

1. **所有权（消除悬空指针）：** `arcx_capability_query_run()` 返回呼叫方独占的不透明 **`arcx_capability_report *`**。**所有后端摘要 (`arcx_backend_info`) 与能力条目 (`arcx_capability_entry`) 均只从 `report` 只读快照中读取**，内部字符串全部拷贝进 `report` 自有只读字符串池，有效期与 `report` 严格一致，直到 `arcx_capability_report_free(report)` 才释放——**绝不向调用方返回指向全局可变缓存或静态可变槽位的指针**。
2. **两级锁与非阻塞并行：**
   - **冷探测并发不相互饥饿：** 非 ZIP 探针（如 `tar_pax + zstd`）释放 `cache_mutex` 后并行执行互不卡死，而同 key 并发请求通过 Single-Flight 合并，确保冷 `zip_zstd` 仅跑 1 次；
   - **ZIP 专用时区锁隔离：** 所有 `ARCX_FMT_ZIP` L4 探针须先持 `arcx_zip_tz_mutex` 才能进入 `libarchive` ZIP 读写头部逻辑。
3. **取消响应与非抢占红线：**
   - **可取消点：** API 入口、获取锁/条件变量等待期间、`FULL` 多条目探针循环每一项之间；一旦检测到 `arcx_context_is_cancelled(ctx)`，未提交的当前轮询中止并返回 `ARCX_STATUS_CANCELLED`（不将半途中止探针误记为缓存 `SUPPORTED`/`UNSUPPORTED`）；
   - **不可抢占边界：** 一旦控制流已进入第三方同步 C 函数（如 `archive_write_data()`、`archive_read_data_block()`），协作式取消**无法在函数内部强行中断 CPU 执行**，需待该函数返回并在下一检查点立即退出。
4. **`OPEN-02` 明确边界：** `0.1` 保持“**不支持多 `arcx_context` 并发执行用户 ZIP 头部读写**”。`arcx_zip_tz_mutex` 在 `P1-03` 仅服务于 Backend Manager 自身 L4 探针串行化，并保留为 `0.2+` 并发架构预留槽位（**当前保持 `TO_VALIDATE`，严禁标 `PASS`，严禁使用 TSan suppression 或靠 `tzset()` 预热声称竞态已消除**）。
