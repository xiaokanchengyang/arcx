# ARCX `Backend Manager` 与四层能力探测架构规范（`P1-03-00-R2`）

- **状态：** `PROPOSED_FOR_REVIEW`（`READY_FOR_INDEPENDENT_REVIEW` — 已收敛 **`COND-01`–`COND-04`** 与 **`D-BM-20`**；**`API APPROVAL = PENDING_APPROVAL`**，未实现任何 C 代码）
- **基线：** 分支 `phase1-p1-02b-path-engine` · R2-C1 `df91476` (`48944499124`) · `P1-03-01` `6335db8` (`49280825916`) / `R4` `433459f` (`49726913464`) · `P1-05` `c5e8cb7` (`49996390293`) / `660a7bd` (`49998876647`)
- **阶段边界（`C2-05`）：** **`P1-03-01`** 已完成验收（`OPEN-P103-01 = RESOLVED / PASS`、`OPEN-P103-02` 编译链接已验证而运行时 AES 能力保持 `TO_VALIDATE`，零公共 API/零导出变更）；进入 **`P1-03-02`** 创建 `include/arcx/capability.h` 与实施 Backend Manager C 代码前，必须先经外部独立审批通过 [`P1_03_02_API_APPROVAL.md`](../../P1_03_02_API_APPROVAL.md)（8 个拟议导出符号及完整 ABI 契约）。
- **关联文档：** [`P1_03_02_API_APPROVAL.md`](../../P1_03_02_API_APPROVAL.md)、[`P1_03_02_PLATFORM_SYNC_DESIGN.md`](../../P1_03_02_PLATFORM_SYNC_DESIGN.md)、[`P1_03_02_ROUND7_FINAL_REVIEW.md`](../../P1_03_02_ROUND7_FINAL_REVIEW.md)、[`P1_03_02_ROUND7_1_ADVERSARIAL_REVIEW.md`](../../P1_03_02_ROUND7_1_ADVERSARIAL_REVIEW.md)、[`P1_03_02_ROUND7_2_QUARANTINE_RESET_REVIEW.md`](../../P1_03_02_ROUND7_2_QUARANTINE_RESET_REVIEW.md)、[`P1_03_BACKEND_MANAGER_DESIGN.md`](../../P1_03_BACKEND_MANAGER_DESIGN.md)、[`CAPABILITY_MODEL.md`](CAPABILITY_MODEL.md)、[`BACKEND_SYSTEM.md`](BACKEND_SYSTEM.md)、[`ADR-0012-backend-manager.md`](../decisions/ADR-0012-backend-manager.md)、[`DECISION_LOG.md`](../../tests/phase1/p1_03_design/DECISION_LOG.md)（`D-BM-01`–`D-BM-21`）、[`DEPENDENCY_FEASIBILITY.md`](../../tests/phase1/p1_03_design/DEPENDENCY_FEASIBILITY.md)

---

## 1. 模块职责边界与依赖拓扑

`Backend Manager` 是 ARCX `0.1 Core Skeleton` 中连接核心执行环境（`core/`）与底层归档编解码依赖（`libarchive`）的唯一隔离控制面。其职责**严格收口为四项**：
1. 维护编译期只读静态后端注册表（Static Backend Registry），严格隔离元数据与运行态；
2. 在安全门禁、可取消 ZIP 执行门（`arcx_zip_probe_gate`）、全局探针预留预算与 Single-Flight 守卫下执行 L1–L4 固有能力探测；
3. 管理**纯固有能力、与 Context 资源限额解耦**的有界进程级缓存，并在返回快照时独立计算 **`execution_eligibility`**（**绝不修改固有 `capability_state`**）；
4. 为后续 `P1-04` 诊断接口（`doctor`/`backends`/`formats`）和未来 `Policy Engine` 提供诚实证据分层（区分 `THREAD_OPTION_ACCEPTED` vs `MULTITHREAD_EXECUTION`）的不可变 `arcx_capability_report *`。

**严格禁止边界：** `Backend Manager` 在 `P1-03` 中**不**提供归档解压、压缩、条目列表执行入口，**不**接触磁盘写盘路径，**不**依赖 `src/libarcx/path/`，且在 `include/arcx/` 中**绝对不暴露 `<archive.h>` 或平台原生句柄**。

```mermaid
flowchart TD
    PublicAPI["Public C API (include/arcx/*.h, ARCX_API_FROZEN == 0, 8 proposed symbols pending)"]
    CoreMod["Core Layer (src/libarcx/core: context limits, error, atomic cancel)"]
    BM["Backend Manager (src/libarcx/backend/backend_manager.c)"]
    Registry["Static Backend Registry (.rodata arcx_backend_descriptor)"]
    CapEngine["Capability Engine (src/libarcx/capability: Intrinsic Cache, Single-Flight, Context Overlay)"]
    ZipGate["Cancelable ZIP Probe Gate (lock_or_poison + zip_gate_seq + wait_slice_ms <=5ms)"]
    BudgetPool["Global Probe Budget Pool (total <= 32 MiB reservation)"]
    Adapter["Libarchive Adapter (src/libarcx/backend/libarchive_adapter.c)"]
    ExtStub["External Process Adapter (DEFERRED Metadata Placeholder)"]
    Platform["Platform Primitives (src/libarcx/platform: Trylock, AtomicSeq, WaitSlice, Clock)"]
    LibArchive["libarchive 3.8.11 Runtime (SYSTEM or PORTABLE archive.lib/libarchive.a)"]

    PublicAPI --> CoreMod
    PublicAPI --> BM
    BM --> CoreMod
    BM --> Registry
    BM --> CapEngine
    BM --> Platform
    CapEngine --> BudgetPool
    CapEngine --> ZipGate
    CapEngine --> Adapter
    CapEngine --> ExtStub
    CapEngine --> Platform
    ZipGate --> Platform
    BudgetPool --> Platform
    Adapter --> Platform
    Adapter --> LibArchive
```

---

## 2. 静态注册表与三分资源/缓存隔离架构

### 2.1 不可变静态描述符（`.rodata`）

静态描述符 `arcx_backend_descriptor` 保持编译期全只读常量（同 R1，见 [`BACKEND_MANAGER_ARCHITECTURE.md`](BACKEND_MANAGER_ARCHITECTURE.md) §2.1 设计结构）；唯一区别在于内部 `probe_micro_l4` 不再接收调用方 `limits.max_codec_memory_bytes` 作为缓存污染源，而是仅依据 Backend Manager 的独立 **Probe Resource Budget** 准入：

```c
/* 内部探针仅评估后端固有能力 + 独立探针安全预算（与外部 ctx 资源约束解耦） */
arcx_result_status (*probe_micro_l4)(
    const arcx_cap_probe_target *target,
    uint64_t probe_codec_budget_bytes, /* 来自全局 Probe Resource Budget，而非不透明 ctx limits */
    arcx_capability_entry *out_entry,
    arcx_error **out_err
);
```

### 2.2 精确缓存键、三分隔离模型与 `probe_epoch` 生命周期

1. **三类概念绝对解耦（`D-BM-10` & `D-BM-14` & `D-BM-15`）：**
   - **`Backend Intrinsic Capability`（全局共享缓存）：** 记录后端客观固有能力，严格归属于唯一缓存键：
     `cache_key = (backend_id, format_id, filter_id, operation, feature, runtime_fingerprint_digest, probe_protocol_version)`
     **`arcx_context` 的 `max_codec_memory_bytes` / `max_total_size_bytes` / `max_elapsed_ms` 绝不参与该缓存键！**
   - **`Context Execution Constraints` 与独立 `execution_eligibility`（per-Context 非缓存字段，`COND-01` 已收敛）：** `capability_state != execution_eligibility`！`arcx_context` 为不透明类型，在 `arcx_capability_query_run(ctx, ...)` 构造**本次私有** `arcx_capability_report` 时须先经 `arcx_context_get_limits(ctx, &limits, out_err)` 安全读取配置：**`entry.state` 始终保持真实的后端固有能力状态（例如 `xz MT` 保持 `LIMITED`，绝不因 Context 预算或 `max_threads` 被篡改为 `UNKNOWN`）**；同时针对 `limits` 独立评估 **`entry.eligibility`**：
     - `ARCX_CAP_ELIG_NOT_EVALUATED (0)`：固有能力自身处于 `UNKNOWN`/`UNSUPPORTED`/`DISABLED`/`UNAVAILABLE` 时置位；
     - `ARCX_CAP_ELIG_ELIGIBLE (1)`：当前 `limits`（编解码内存限额及硬内存限制要求）允许使用该能力。**`COND-01` 明确规则：** 在 `0.1` 仅探测能力阶段，`MULTITHREAD` 最高实证仅为 `THREAD_OPTION_ACCEPTED`（不代表真实启动并发线程）；因现行 `0.1` `arcx_context_create()` 将 `max_threads=0` 归一化为 `1` 且拒绝 `> 1`，`0.1` 对 `MULTITHREAD` 的 `execution_eligibility` **仅检验编解码估算内存约束与当前 Context 是否要求不可提供的硬内存上限，绝不因 `limits.max_threads == 1` 自动将 `THREAD_OPTION_ACCEPTED` 判为 `REJECTED_RESOURCE_LIMIT`**（真实并发线程数门禁留待 `0.2+` 执行计划阶段）；
     - `ARCX_CAP_ELIG_REJECTED_RESOURCE_LIMIT (2)`：后端具备该能力，但 `limits`（如 `max_codec_memory_bytes = 256 KiB` 低于所需估算边界，或要求硬内存限额而编码器无法保证）拒绝执行，`eligibility_reason` 注明拒绝原因。
     因此 Context A（`256 KiB`）与 Context B（`512 MiB`）在交错执行后读到的固有 `state` 完全一致，各按自身 `limits` 独立获得正确的 `eligibility`！
   - **`Probe Resource Budget`（独立协作预留池 — 非 OS 级硬 RSS 沙箱）：**
     - `probe_output_buffer_max = 1 MiB`（初配 `64 KiB`）；
     - `probe_single_codec_max = 16 MiB`（所有 L4 探针必须有明确 `est_probe_bytes` 出处；对于高内存、内部堆不可事前估界或无法证明 `<= 16 MiB` 安全边界的编码器配置，例如 `xz -T4` 或无上限 MT 默认块分配，**直接拒绝执行 L4 探针并保留 `UNKNOWN`**）；
     - **全局并发预留池 `global_active_probe_budget_cap = 32 MiB`**：**ZIP 探针与非 ZIP 探针共用同一全局预算池**（`zip_probe_gate` 之外的 ZIP 探针仍可与非 ZIP 探针同时运行，故必须共同计入 `active_probe_budget_bytes` 预留总额！）。
     - **两级锁与无互斥等待原语（第七轮定案，见 [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](../../P1_03_02_PLATFORM_SYNC_DESIGN.md) §4–§5）：** 使用 **方案 A 线程私有栈上 `arcx_coord_commit_permit`** 全程包裹 **`arcx_coord_mutex_lock_or_poison()`**（内部 Option B1）与 Waiter `load_seq(&chan_seq)`，并以无锁原子代际计数 **`sf_budget_seq`** / **`zip_gate_seq`** / **`drain_seq`**（含 `zip_gate_busy: 1->0` 触发）+ 单调切片休眠 **`wait_slice_ms(<= 5 ms)`** 取代 `probe_cond`/`zip_gate_cond`/`cond_timedwait`；`Shutdown` 须先观察 `(DRAINING, 0)` 并独立校验全部 **5 字段**（`active_commits`, `in_flight`, `active_probe_budget_bytes`, `zip_gate_busy`, `zip_gate_waiters`）归零后赢取 **`ARCX_COORD_FINALIZING (7u)`** 方可销毁原生锁（遇错即停、部分销毁失败转 `QUARANTINED (5)`），宿主 `free(c)` 与重初始化强制外部 Option A join；报告发布采纳 **方案 B（`publish_gate()` 按状态掩码判等）**；
   - **真实保证范围红线（`D-BM-14`）：** `32 MiB` 仅为对已知可估算编解码器的协作式内部预留上限，**不是 OS 级强制作业（`RLIMIT` / Job Memory Limit）保证，严禁宣称进程总 RSS 必定不超过 `32 MiB`**；
     - **两类预算失败处置与三概念正交（`D-BM-20`）：** **B1（单探针无法安全准入：`est_probe_bytes > 16 MiB` 或无可靠可追溯估值）**：不跑 L4、固有 `entry.state` 保留 `UNKNOWN` 写明跳过原因、绝不标 `UNSUPPORTED`、禁入全局缓存、`entry.eligibility = NOT_EVALUATED`；**B2（单探针 `<= 16 MiB` 但全局 `32 MiB` 池暂满）**：记录 **`sf_budget_seq`** 并先解锁 `cache_mutex` 后于锁外执行可取消 **`wait_slice_ms(<= 5 ms)`** 切片休眠（零 CondVar 锁重取挂死、零忙等，见 [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](../../P1_03_02_PLATFORM_SYNC_DESIGN.md) §5），取消返 `ARCX_STATUS_CANCELLED`、整体 deadline 耗尽返 `ARCX_ERR_RESOURCE_LIMIT`、`POISONING`/`POISONED` 零锁返 `ARCX_ERR_INTERNAL`（`*out_report == NULL`）；**严格隔离 `entry.state`（固有能力）、`entry.eligibility`（Context 配额资格）与 `Probe Resource Budget`（安全探针预留），共享预算暂满绝不将 `eligibility` 设为 `REJECTED_RESOURCE_LIMIT`**；
     - **全路径成对释放 & 严格禁入缓存六边界（`D-BM-21`）：** 无论正常提交、OOM、探测报错、锁等待取消、`BudgetPool` 等待取消、Single-Flight 等待取消还是过时 `epoch`，均必须严格成对归还 Query 预留的 `active_probe_budget_bytes` 与自有 `(cache_key, start_epoch)` `in_flight` 槽位；**Query 报告原子性**（任一 OOM/取消/deadline/内部错误必返非成功、`*out_report == NULL`）与**固有能力缓存独立提交**明确分层：严禁缓存探针失败、被取消、`B1` 跳过、deadline/资源错误中止、过时 `start_epoch` 及指纹变化的结果；而单条已完整成功且未取消、无资源错误、`start_epoch == current_epoch`、指纹及 `(cache_key, epoch)` 槽位均归己所有的 L4 固有结果允许独立提交保留在全局缓存。

   - **四种 `Probe Mode` 与同代 Single-Flight 固定行为矩阵（`D-BM-20`, `D-BM-21`）：**
     1. **`SHALLOW`：** 仅静态注册表 + L1–L3，绝不启动 L4，且即使缓存已有热 L4 也绝不返回热 L4（输出与历史 `FULL`/`LAZY` 无关）；
     2. **`LAZY`：** 按 Query 四维从静态候选矩阵 `k_libarchive_candidates[]` 展开具体 5 元组 `(backend, format, filter, operation, feature)`（禁 wildcard 合成），先查当前指纹+`epoch` 热缓存；遇同代 `(cache_key, current_epoch)` 已有 `in_flight` 时记录 **`sf_budget_seq` 并先解锁 `cache_mutex`**，在锁外通过 **`wait_slice_ms(<= 5 ms)` + `lock_or_poison`** 可取消/限期等待复用（**同代 Single-Flight，禁发重复 L4，零 CondVar 锁重取挂死**）；**仅当筛选后恰好 `1` 个无热缓存且无同代 `in_flight` 的冷 L4 合格候选项时运行该冷 L4**；多个冷候选项禁由宽泛/`ANY` 查询启动多冷探针（只返有效热缓存+已有同代复用+L1–L3）；`0` 合格候选项不启 L4；
     3. **`FULL`：** 严格限于本次 Query 筛选候选集（禁越界探测），复用当前有效缓存，遇同代 `in_flight` 走 **Single-Flight** 等待复用（禁重复启动 L4），并实探其余合格冷候选项，对 L4 资源受限候选项保留 `UNKNOWN`，完探即释预算，池满走无锁 **`sf_budget_seq + wait_slice_ms(<= 5 ms)`**（禁忙等），`ctx` 取消/整体超时/OOM/`POISONED` 致整个 Query 失败并保证 `*out_report == NULL`；
     4. **`FORCE_REPROBE`：** 参数校验或初始检查点失败**绝不递增 `probe_epoch`**；通过后于 `cache_mutex` 内单调唯一递增全局 `probe_epoch` `1` 次作为**不可逆提交点**（并发有序递增，此后 OOM/取消/整体超时**严禁回滚 `probe_epoch`**）；此递增使**全局全部**旧代缓存（含未选候选项）整体失效，仅在当前筛选候选子集内按 `FULL` 实探新代（不主动探未选候选项，后续 `LAZY` 查未选候选项必 cache miss），旧 `in_flight` 禁写新代缓存且仅限清理自己 `(cache_key, start_epoch)` 槽位（禁删改新代同键槽位），新代探针可立即登记运行，旧 `report` 独立可读不变。

2. **精确运行态指纹与 `probe_epoch` 过时丢弃契约：**
   - `arcx_runtime_fingerprint` 包含：`abi_magic`、`probe_protocol_version`、`dependency_mode` (`SYSTEM`/`PORTABLE`)、`compile_version_num`、`runtime_version_num`、`details_siphash`（含 `archive_version_details()` 与全量 `archive_*_version()` 子库串）与 `probe_epoch`。
   - **并发 `FORCE_REPROBE` 与 `(cache_key, epoch)` 槽位所有权隔离（`COND-02`, `D-BM-21`）：**
     1) 每个 `in_flight` 槽位必须由 **`(cache_key, epoch)`** 唯一标识（或等价唯一代际 token）；
     2) 当其他线程执行有效 `ARCX_CAP_PROBE_FORCE_REPROBE` 不可逆递增 `state.probe_epoch`（例如 `1 -> 2`）并全局失效全部旧 `epoch` 缓存条目后，新一代冷探针可立即建立并登记自己的 `(cache_key, epoch=2)` 槽位，不受旧代慢探针阻挡；
     3) 旧探针（`start_epoch = 1`）完成耗时 L4 经 `lock_or_poison` 回到 `cache_mutex` 后，发现 `start_epoch != state.probe_epoch` 时：**严禁**把过时结果写入缓存，**仅允许按 `(cache_key, start_epoch)` 匹配并删除自己创建的那一个旧槽位**、解锁后递增原子 **`sf_budget_seq`** 通知旧代等待者、并成对释放自己预留的 `active_probe_budget_bytes`；**绝不允许**按 `cache_key` 无差别删除、覆盖新代 `(cache_key, epoch=2)` 槽位；
     4) 所有成功、失败、OOM、取消与过时路径均须准确归还各自的预算预留。
   - **`SHALLOW` 模式确定性边界与 `(format_id, filter_id)` 组合矩阵（`COND-03` 已收敛）：**
     1) **`ARCX_CAP_PROBE_SHALLOW` 严格不返 L4：** `SHALLOW` 仅执行静态注册表 + L1 + L2 + L3，不主动启动 L4；**即使全局固有缓存已存有某条目的热 L4 结果，`SHALLOW` 仍严格仅产出 L1–L3 状态**，保证查询输出完全不依赖此前调用历史；
     2) **无容器与非法组合矩阵：** `(ARCX_FMT_NONE, ARCX_FLT_NONE)` 返回 `ARCX_STATUS_OK` 且 `entry_count == 0`；`*_ANY` 仅枚举显式静态候选矩阵 `k_libarchive_candidates[]`（`TAR_*`×`{NONE,GZIP,ZSTD,XZ,LZMA,BZIP2,LZ4}`、`ZIP`×`{NONE,ZSTD,XZ,LZMA,BZIP2,ZIPCRYPT,AES128,AES256}`、`7ZIP`×`{NONE}` 及裸滤器流 `NONE`×`{GZIP,ZSTD,XZ,LZMA,BZIP2,LZ4}`），对不存在或非候选组合（如 `(TAR_*, ZIPCRYPT/AES*)`、`(NONE, ZIPCRYPT/AES*)`、`(ZIP, LZ4)`、`(7ZIP, GZIP/ZSTD/BZIP2/LZ4/ZIPCRYPT)`）直接产出 `0` 条目（`OK`），绝不允许默认通配合成；
     3) **跨平台 `AES READ` 口径：** Linux `PORTABLE` 因 `ENABLE_OPENSSL=OFF`（`archive_openssl_version()==NULL` 且无 CNG），`AES128`/`AES256` `ENCRYPTION_READ` 必为 `UNAVAILABLE`；Windows `PORTABLE` 因 `ENABLE_CNG=ON`，不可套用 Linux 预期，亦不得仅凭编译开关报 `SUPPORTED`，必须经 L2 CNG 检测 + 真实加密微样本读穿 `data_block()` + 错密拒绝实证（证据不足保守返 `UNKNOWN` 或 `UNAVAILABLE` 并写明原因）。
   - **报告快照永久有效：** `arcx_capability_report` 内含全部字符串与条目的深拷贝私有内存池。哪怕返回后旧代全局缓存被后续 `FORCE_REPROBE` 置为失效或由 teardown 清理，已发出的 `report` 在调用 `arcx_capability_report_free()` 前依然 `100%` 有效且线程独立。
   - **有界缓存容限：** 最多 `512` 条记录 / `<= 256 KiB` 堆占。

```mermaid
stateDiagram-v2
    [*] --> STATIC_REGISTERED: "Process Load (.rodata)"
    STATIC_REGISTERED --> DEFERRED: "external_process (DEFERRED)"
    STATIC_REGISTERED --> BOOTSTRAPPING: "arcx_backend_manager_init()"
    BOOTSTRAPPING --> L2_UNAVAILABLE: "archive_version_number() == 0"
    BOOTSTRAPPING --> L2_L3_READY: "L2 Fingerprint + L3 Version-Scoped Rules Ready"
    L2_L3_READY --> CACHED_QUERY: "cache_mutex: Check Epoch + Intrinsic Cache"
    CACHED_QUERY --> CONTEXT_OVERLAY: "Intrinsic Cache Hit OR SHALLOW Mode -> Release cache_mutex"
    CACHED_QUERY --> IN_FLIGHT_WAIT: "Same-Gen (key, epoch) in_flight -> Release mutex, wait_slice_ms(<=5ms) + notify_seq"
    IN_FLIGHT_WAIT --> CONTEXT_OVERLAY: "Reuse Completed Result / Error"
    CACHED_QUERY --> IN_FLIGHT_PROBE: "Cold Miss & Permits L4: Claim (key, epoch) + Reserve Budget (<=32MiB)"
    IN_FLIGHT_PROBE --> ZIP_GATE_WAIT: "If ARCX_FMT_ZIP: Wait Zip Gate (zip_gate_seq + wait_slice_ms <=5ms)"
    ZIP_GATE_WAIT --> CACHED_QUERY: "If ctx Cancelled -> Release Budget + Remove (key, epoch) -> CANCELLED"
    ZIP_GATE_WAIT --> RUN_L4_PROBE: "Acquired Zip Gate (or Non-ZIP skips Gate directly)"
    IN_FLIGHT_PROBE --> RUN_L4_PROBE: "Non-ZIP Parallel Execution (Unlock cache_mutex)"
    RUN_L4_PROBE --> COMMIT_CHECK: "Release Zip Gate & Budget -> lock_or_poison(cache_mutex)"
    COMMIT_CHECK --> CONTEXT_OVERLAY: "If coord_ctrl ACTIVE & ok & uncancelled & start_epoch == current_epoch -> Atomic Commit, else Discard"
    CONTEXT_OVERLAY --> [*]: "Evaluate Per-Context execution_eligibility & publish_gate -> Return Snapshot"
    CACHED_QUERY --> REPROBING: "Valid FORCE_REPROBE (After Checkpoint) OR L2 Fingerprint Changed"
    REPROBING --> L2_L3_READY: "probe_epoch++ (Irreversible), Global-Invalidate Old Cache, Unlock & inc(sf_budget_seq)"
```

---

## 3. 能力数据模型：无冲突完整枚举与 `operation × feature` 绑定

### 3.1 完整枚举成员数值表（零重复保证）

延续 R1 修复约定：`*_ANY = 0`（**专作 `arcx_capability_query` 筛选通配，严禁落入结果条目**）；`*_NONE = 1`（裸流/无过滤具体语义）；`2..N` 现行条目；`1000..1999` 扩展保留；`0x7FFFFFFF` 为保留无效哨兵 `*_INVALID`（严禁作为合法输入或输出）。单元测试除编译期 `C11 _Static_assert` + `C++17 static_assert` 外，**必须同域遍历枚举集合检查数值严格唯一且非零越界（不同枚举域不跨界混比）**：

- **`arcx_format_id`：** `ANY=0`, `NONE=1`, `TAR_USTAR=2`, `TAR_PAX_RESTRICTED=3`, `TAR_PAX=4`, `TAR_GNUTAR=5`, `ZIP=6`, `7ZIP=7`, `EXT_BASE=1000`, `INVALID=0x7FFFFFFF`
- **`arcx_filter_id`：** `ANY=0`, `NONE=1`, `GZIP=2`, `ZSTD=3`, `XZ=4`, `LZMA=5`, `BZIP2=6`, `LZ4=7`, `ZIPCRYPT=8`, `AES128=9`, `AES256=10`, `EXT_BASE=1000`, `INVALID=0x7FFFFFFF`
- **`arcx_cap_operation`：** `ANY=0`, `READ=1`, `WRITE=2`, `LIST=3`, `TEST=4`, `STREAM_READ=5`, `STREAM_WRITE=6`, `INVALID=0x7FFFFFFF`
- **`arcx_cap_feature`：** `ANY=0`, `CORE_OP=1`, `COMPRESSION_LEVEL=2`, `MULTITHREAD=3`, `ENCRYPTION_READ=4`, `ENCRYPTION_WRITE=5`, `ENCRYPTION_METADATA=6`, `SOLID_ARCHIVE=7`, `UNICODE_NAMES=8`, `LARGE_FILE=9`, `SPARSE_FILES=10`, `SYMLINK_METADATA=11`, `HARDLINK_METADATA=12`, `SEEK_REQUIRED=13`, `RANDOM_ACCESS=14`, `CODEC_MEMORY_LIMIT=15`, `EXT_BASE=1000`, `INVALID=0x7FFFFFFF`
- **`arcx_cap_state`：** `UNKNOWN=0`, `SUPPORTED=1`, `LIMITED=2`, `UNSUPPORTED=3`, `DISABLED=4`, `UNAVAILABLE=5`
- **`arcx_cap_confidence`：** `NONE=0`, `LOW=1`, `MEDIUM=2`, `HIGH=3`
- **`arcx_cap_probe_mode`（全仓唯一命名）：** `UNSPECIFIED=0`（**严格拒绝**，仅作未初始化哨兵）, `SHALLOW=1`, `LAZY=2`, `FULL=3`, `FORCE_REPROBE=4`
- **`arcx_backend_status`：** `UNAVAILABLE=0`, `READY=1`, `DEFERRED=2`
- **`arcx_cap_eligibility`：** `NOT_EVALUATED=0`, `ELIGIBLE=1`, `REJECTED_RESOURCE_LIMIT=2`（**与 `arcx_cap_state` 正交分离：`capability_state != execution_eligibility`**）
- **域选择器 `arcx_cap_enum_kind`（仅用作 `arcx_capability_enum_name(int32_t kind, int32_t value)` 的语义常量，非第 10 个能力值域，`D-BM-19`）：** `FORMAT=1`, `FILTER=2`, `OPERATION=3`, `FEATURE=4`, `STATE=5`, `CONFIDENCE=6`, `PROBE_MODE=7`, `BACKEND_STATUS=8`, **`ELIGIBILITY=9`**（`kind` 参数使用固定宽度 `int32_t`，内部校验 `[1..9]`，越界统一返回 `"UNKNOWN"`）

### 3.2 状态约束优先级、诚实分层与 `execution_eligibility` 独立输出契约
`DISABLED` > `UNAVAILABLE` > `UNSUPPORTED` > `UNKNOWN` > `LIMITED` > `SUPPORTED`。
针对 `MULTITHREAD`（最高实证为 `THREAD_OPTION_ACCEPTED` -> **`LIMITED`**）与 `COMPRESSION_LEVEL`（无通用参数生效回读机制 -> **`LIMITED`**），全文严格禁止将“选项返回 `ARCHIVE_OK`”误报告为 `SUPPORTED + HIGH`。

```c
/* include/arcx/capability.h 条目结构体草案（PROPOSED_NOT_IN_WHITELIST，保持 8 个拟议符号不变；完整 48/56/80B 固定宽度 ABI 契约见 P1_03_02_API_APPROVAL.md） */
typedef struct arcx_capability_entry {
    uint32_t struct_size;
    uint32_t version;
    const char *backend_id;          /* Owned by immutable report snapshot */
    int32_t  format_id;              /* arcx_format_id; NEVER ANY(0) or INVALID */
    int32_t  filter_id;              /* arcx_filter_id; NEVER ANY(0) or INVALID */
    int32_t  operation;              /* arcx_cap_operation; NEVER ANY(0) or INVALID */
    int32_t  feature;                /* arcx_cap_feature; NEVER ANY(0) or INVALID */
    int32_t  state;                  /* arcx_cap_state (intrinsic only; never altered by ctx budget) */
    int32_t  confidence;             /* arcx_cap_confidence */
    int32_t  eligibility;            /* arcx_cap_eligibility (NOT_EVALUATED/ELIGIBLE/REJECTED_RESOURCE_LIMIT) */
    uint32_t reserved0;              /* 显式对齐保留位，输出清零 */
    const char *evidence_source;     /* Owned by immutable report snapshot */
    const char *reason;              /* Owned by immutable report snapshot */
    const char *eligibility_reason;  /* Context 拒绝具体原因（ELIGIBLE/NOT_EVALUATED 时为 ""） */
    uint8_t  reserved[8];            /* 显式扩展保留位，输出清零 */
} arcx_capability_entry;             /* 80B @ 64-bit, 0 hidden padding */
```

---

## 4. 可取消 ZIP 探针执行门（`arcx_zip_probe_gate`）状态机与无锁取消时序（`D-BM-11`）

### 4.1 为什么原生阻塞互斥锁不够
`arcx_context_request_cancel(ctx)` 严格要求可跨线程仅做纯原子 `release` 置位（无锁、不反锁其他互斥量以免死锁）。因此若线程 B 直接阻塞在 `pthread_mutex_lock(&zip_mutex)` 或 Win32 `EnterCriticalSection` 上，在持锁线程 A 耗时几十毫秒期间 B 无法被通知退出。

### 4.2 `arcx_zip_probe_gate` 结构、无锁等待 (`zip_gate_seq + wait_slice_ms`) 与清理保证（`D-BM-11` / 第五轮协调器收敛）
为彻底消除原生阻塞锁及 `CondVar` 超时重取原 Mutex 可能永久卡死 OS 内部的竞态，Coordinator 全路径废弃 `probe_cond`/`zip_gate_cond`/`cond_timedwait_ms`，统一采用 [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](../../P1_03_02_PLATFORM_SYNC_DESIGN.md) §4–§5 规范的 **Poison-Aware `arcx_coord_mutex_lock_or_poison()` + 无锁原子代际 `zip_gate_seq` + 单调有限切片休眠 `arcx_plat_wait_slice_ms(<= 5 ms)`**（POSIX `clock_nanosleep` / Win32 `Sleep`，零锁重取、零忙等、零 `pthread_barrier_t`）。

```mermaid
sequenceDiagram
    participant Main as "Main Thread"
    participant ThA as "Thread A (ctx_a, Slow ZIP Probe)"
    participant ThB as "Thread B (ctx_b, Contending ZIP Probe)"
    participant ThC as "Thread C (ctx_c, Non-ZIP tar+zstd)"
    participant Gate as "arcx_zip_probe_gate (zip_gate_mutex + zip_gate_seq)"
    participant Cache as "cache_mutex + coord_ctrl + sf_budget_seq"

    ThA->>Cache: "lock_or_poison(cache_mutex), claim zip_deflate in_flight, UNLOCK"
    ThA->>Gate: "lock_or_poison(zip_gate_mutex) -> zip_gate_busy=1 -> UNLOCK"
    ThA->>ThA: "Executing controlled slow ZIP L4 probe (ALL mutexes FREE!)"
    ThC->>Cache: "begin_commit(ACTIVE) -> lock_or_poison -> claim tar_pax in_flight -> UNLOCK -> end_commit"
    ThC->>ThC: "Runs tar_pax L4 in PARALLEL without touching Gate!"
    ThB->>Cache: "begin_commit(ACTIVE) -> lock_or_poison -> claim zip_zstd in_flight -> UNLOCK -> end_commit"
    ThB->>Gate: "begin_commit(ACTIVE) -> lock_or_poison -> zip_gate_busy==1 -> seen=zip_gate_seq, waiters++ -> UNLOCK -> end_commit"
    loop "Wait unlocked while busy == 1"
        ThB->>ThB: "check cancel/deadline -> wait_slice_ms(<=5 ms, non-SLA) [0 locks, 0 permits!] -> begin_commit(0) -> load_seq(coord_ctrl/zip_gate_seq) -> end_commit"
        Main->>ThB: "arcx_context_request_cancel(ctx_b) [pure atomic release]"
        ThB->>ThB: "Wakes after slice (or POISONED zero-lock exit) -> sees cancelled==1"
    end
    ThB->>Gate: "begin_commit(CLEANUP) -> lock_or_poison -> waiters-- -> UNLOCK -> if waiters==0 inc(drain_seq) -> end_commit"
    ThB->>Cache: "begin_commit(CLEANUP) -> lock_or_poison -> erase own (key, start_epoch), release budget -> UNLOCK -> inc(sf_budget_seq & drain_seq if 0) -> end_commit"
    ThB-->>Main: "Return ARCX_STATUS_CANCELLED (NO deadlock, NO leaked lock, NO CondVar reacquire hang)"
    ThA->>Gate: "begin_commit(CLEANUP) -> lock_or_poison -> zip_gate_busy=0 -> UNLOCK -> inc(zip_gate_seq & drain_seq if waiters==0) -> end_commit"
    ThA->>Cache: "begin_commit(ACTIVE) -> lock_or_poison -> write cache -> UNLOCK -> inc(sf_budget_seq) -> end_commit -> publish_gate (Option B)"
```

1. **严格无环锁层级（Deadlock Freedom）：** 获取或等待 `zip_gate_mutex` 时**绝不同时持有 `cache_mutex`**；休眠切片期间**不持有任何互斥锁**；获取任一 Coordinator 锁仅通过 `arcx_coord_mutex_lock_or_poison()`（`trylock` + `<= 1 ms` 退避 + `5000 ms` 总限）。
2. **失败、毒化与异常清理：** `arcx_zip_gate_acquire()` 返回取消后，健康路径下通过 `lock_or_poison` 依次归还 `BudgetPool` 预算、按 `(cache_key, start_epoch)` 仅删除自己登记的 `in_flight` 槽位、解锁并递增原子 `sf_budget_seq`；若任一节点遭遇 `POISONING`/`POISONED`，**绝不触碰故障失效锁**，零锁直接退出返回 `ARCX_ERR_INTERNAL`。
3. **`OPEN-02` 红线继续原样保留：** 该闸门仅序列化 `Backend Manager` 内部 ZIP L4 能力探针，**绝不宣称已解决 `libarchive` 全局时区缓存竞态，亦不开放 `0.1` 多 `arcx_context` 并发 ZIP 归档读/写**。
