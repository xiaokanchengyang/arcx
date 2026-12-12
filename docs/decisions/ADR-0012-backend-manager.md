# ADR-0012：Backend Manager、静态注册与四层能力探测架构（Rev.1）

- **状态：** `Proposed`（`P1-03-00-R1 DESIGN REVIEW REQUIRED` — 冻结并批准前不得启动 `P1-03-01` C 代码实现）
- **日期：** 2026-12-12
- **基线：** `phase1-p1-02b-path-engine` (`7e11d34` / Run [`48936765730`](https://github.com/xiaokanchengyang/arcx/actions/runs/48936765730)；代码验收 `f87a0c4` / Run [`48932776888`](https://github.com/xiaokanchengyang/arcx/actions/runs/48932776888))
- **复审追踪：** [`DECISION_LOG.md`](../../tests/phase1/p1_03_design/DECISION_LOG.md)（`D-BM-01`～`D-BM-08`）
- **关联 ADR：** `ADR-0001`、`ADR-0002`、`ADR-0003`、`ADR-0004`、`ADR-0006`、`ADR-0007`、`ADR-0010`（及保留暂缓的 `ADR-0011` 研究提案）

---

## 1. 背景

`P1-01A`、`P1-02A` 与 `P1-02B` 已完成构建系统、Core Context/Error/Cancellation 以及 Path Engine 的设计与实现验收。`P1-03` 需要落地 `Backend Manager` 与四层能力探测框架（L1–L4），用于支撑后续 `P1-04`（`doctor`/`backends`/`formats`）和未来 `Policy Engine`。

根据 Phase 0（`P0-02`–`P0-07`）实测、`libarchive 3.8.11` 源码审计及 `P1-03-00` 独立设计与代码审查反馈，必须通过结构化契约消除七类工程漏洞：
1. 系统模式下运行时动态库（`.so`/`.dll`）与编译期头文件版本不一致，甚至超出 `3.8.11` 已验证范围，仅凭宏或无边界版本推导误报 `SUPPORTED`；
2. 枚举通配值与具体无容器/无过滤语义冲突（`NONE == ANY == 0`）、公共结构体字符串指针直接指向可变全局缓存造成悬空风险，或单阶段盲目扩大过多公共导出符号；
3. 注册过滤器时未严格校验 `ARCHIVE_WARN`（并按具体诊断归因）或缺少 `archive_*_version()` 前置守卫，引发隐式 `__archive_create_child()` 外部程序回退；
4. 混淆“输出槽内存”与“底层编解码器内部堆/字典内存（如 `xz -T4` 191 MiB）”，以及误以为协作式取消可强抢占同步第三方库 CPU 调用；
5. 全局大锁把不同格式探针强行阻塞在同一临界区，缺乏并发同键 Single-Flight 合并、lock-wait 取消响应与 ZIP 专用时区锁隔离；
6. 仅用轻量 `open_memory` 写回冒充非 seekable 流式测试、或为无法靠微型样本验证的特性（`LARGE_FILE` 等）虚标 `SUPPORTED`；
7. `P0-07`（`OPEN-02`）实证 ZIP `mktime`/`localtime_r` 存在未插桩 `libc` TSan 竞态，必须在模块边界中防止错误解锁多 Context ZIP 并发。

---

## 2. 核心决策（Rev.1 修订定案）

### 决策 A：静态只读后端注册表与唯一命名空间（遵循 `ADR-0004`）
1. 首版 `Backend Manager` 仅采用编译期静态注册表 `static const arcx_backend_descriptor *`，不允许运行期扫描 `.so`/`.dll` 插件目录或调用 `dlopen`/`LoadLibrary` 加载第三方后端插件。
2. 静态注册表中明确列出两类条目：
   - **`libarchive`**（主候选内置流编解码后端，状态随 L1–L4 实探得出）；
   - **`external_process`**（占位元数据条目，固定状态 **`DEFERRED`**，不可被选择或实例化，仅用于架构边界一致性与 `backends` 诊断可见性）。
3. **严格区分不可变元数据与运行时状态：** 注册表描述元数据 `arcx_backend_descriptor` 为静态常量（`const`）；各后端的可用性、运行时指纹、L2/L4 探针缓存与单飞调度表统一保存在独立的运行态对象中。

### 决策 B：版本受限四层探测、逐特性 L4 证明标准与诚实 `UNKNOWN`
1. 实现 L1（编译期宏/CMake 检测）、L2（运行期 `archive_*_version()` 非空与结构化指纹）、L3（**标注规则类型 `POLICY_INVARIANT` / `FORMAT_ARCH` / `LIBARCHIVE_IMPL` 与精确适用区间 `[3008000, 3008011]` 的规则表**）与 L4（五域预算隔离的纯内存 Micro-Probes）。
2. **铁律：**
   - 只有在 L4 按对应特性证明标准实测通过（如 `STREAM_READ` 必须走 `seek_cb == NULL` 非可寻址回调、`ENCRYPTION_READ` 必须读穿至 `archive_read_data_block()` 且错密码必拒）且无 L3 降级时，才可赋予 **`SUPPORTED` + `HIGH`**；
   - `MULTITHREAD` L4 仅用低内存参数（`threads=2, level=1`）验证 API 接受度；`xz MT` 因 `P0-03` 实测 `>2x` RSS 膨胀及分块流差异降格为 **`LIMITED`**；
   - `LARGE_FILE`、未配专属内存探针的 `SPARSE_FILES`/`SYMLINK`/`HARDLINK`/`RANDOM_ACCESS`（非顺序容器），以及 `L2` 超出 `3.8.11` 且 L4 无法自证的高风险机制，**必须诚实保留为 `UNKNOWN`（`LOW`）**，严禁靠版本推测或空探针伪报 `SUPPORTED`；
   - 任一原生依赖未在当前构建中链接时，L2 必将该能力标为 **`UNAVAILABLE`**。

### 决策 C：五域 L4 内存预算、非抢占取消边界与 `ARCHIVE_WARN` 双锁守卫（延续 `ADR-0006`）
1. **五域分离预算：** 严禁拿 `64 KiB` / `1 MiB` 的 Probe Output Buffer 充当 Codec Internal Memory 上限；对超 `max_codec_memory_bytes` 或无法提供硬编码内存界限的高消耗探针（如超限 `xz MT`）拒绝执行或维持 `UNSUPPORTED`/`UNKNOWN`。
2. **明确同步调用不可强中断：** 协作式取消仅在入锁前、Single-Flight wait 唤醒/超时边界与连续探针间隙生效，绝不宣称能抢占同步 `libarchive`/编码器内部 CPU 调用。
3. **绝对禁止 API 与 `ARCHIVE_WARN` 分因处置：**
   - 零使用 `archive_write_disk_*`、`archive_read_disk_*`、`archive_read_extract*`、`archive_read_support_format_all()`、`archive_read_support_filter_all()`、`archive_*_by_name()`、`archive_*_by_ext()`、`archive_*_program()`、`lrzip`、`grzip`；
   - 任何注册/选项接口返回 **`ARCHIVE_WARN`** 时**一律视为失败并立即 `archive_*_free()`**，但须根据 `archive_error_string()` 与上下文准确区分为 **外部回退阻断（`UNAVAILABLE`）** 或 **不支持/部分选项告警（`UNSUPPORTED`/`LIMITED`）**，不得把全部 `ARCHIVE_WARN` 笼统描述为已触发子进程回退；
   - Windows 除静态导入表审计外，测试运行期增加 **Win32 Job Object (`ActiveProcessLimit = 1`) + Canary `PATH`** 实测证明 0 外部进程启动。

### 决策 D：细粒度两级锁、Single-Flight、`OPEN-02` 隔离与收敛的 8 符号公开 ABI
1. **两级锁 + Single-Flight：**
   - `cache_mutex` + `platform/` 条件变量仅微秒级保护热缓存指纹校对、快照拷贝与 `in_flight` 调度表，**绝不跨阻塞 L4 探针持续持锁**；同能力键并发请求合并为 1 次 L4 探测，其余等待线程响应 `ctx` 取消标志（可随时返回 `ARCX_STATUS_CANCELLED`）；
   - **`arcx_zip_tz_mutex`** 单独串行化全部 `ARCX_FMT_ZIP` 探针，非 ZIP 探针（如 `tar+zstd`）无须与 ZIP 互斥；**`0.1` 仍严禁开放多 `arcx_context` 并发 ZIP 头部操作**，`OPEN-02` 保持 `TO_VALIDATE` 且禁用一切 TSan suppression。
2. **精确结构化指纹与 8 符号收敛 ABI：**
   - 统一仅用 **`ARCX_CAP_PROBE_*`**（淘汰 `ARCX_CAP_QUERY_*`）；
   - 修复枚举冲突：`*_ANY = 0`（仅查询过滤）、`*_NONE = 1`（裸流/无过滤具体值）、`2..999` 现行条目、`1000..1999` 预留扩展、`0x7FFFFFFF` 为无效哨兵，配 C11 `_Static_assert` 证明；
   - 将原 12 个拟议公开符号收敛至 **8 个**（将 `arcx_backend_info` 访问器迁入调用方独占、只读不可变的 `arcx_capability_report` 内以彻底根绝可变缓存悬空指针；将 `runtime_fingerprint` 合入 `arcx_backend_info`；用单个 `arcx_capability_enum_name()` 统一枚举字符串化），当前全部维持 **`PROPOSED_NOT_IN_WHITELIST`** 与 **`ARCX_API_FROZEN == 0`**。

---

## 3. 与已有 ADR 一致性核对

| 已有 ADR | 一致性核对结果 | 说明 |
|---|---|---|
| `ADR-0001` (C11 & Strict Warnings) | **完全一致** | 采用标准 C11 `_Static_assert`、避免超过 `INT_MAX` 的枚举常量；跨平台线程同步使用 `platform/` mutex + condvar（禁止 `pthread_barrier`）。 |
| `ADR-0002` (`libarchive` 首选后端) | **完全一致** | `libarchive` 作为唯一首版内置候选后端，不暴露 `<archive.h>` 至 `include/arcx/`。 |
| `ADR-0003` (`SYSTEM` vs `PORTABLE`) | **完全一致** | 通过 [`DEPENDENCY_FEASIBILITY.md`](../../tests/phase1/p1_03_design/DEPENDENCY_FEASIBILITY.md) 落地 `libarchive 3.8.11` 校验哈希、Windows `SYSTEM = UNSUPPORTED`、未编译库必报 `UNAVAILABLE`。 |
| `ADR-0004` (推迟动态插件) | **完全一致** | 仅采用编译期静态后端注册表，`external_process` 与动态插件维持 `DEFERRED`。 |
| `ADR-0005` (`Auto Policy` 规则定位) | **完全一致** | `Backend Manager` 仅提供经核准的客观事实能力矩阵，不代替 Policy Engine 选型。 |
| `ADR-0006` (`libarchive` 职责边界) | **完全一致** | 严格保留全部禁止 API 列表、双锁守卫、`5` 域内存分离与 Phase 0 `max_codec_memory_bytes` A+C 策略边界。 |
| `ADR-0007` (`Stream Processing`) | **完全一致** | 明确 `STREAM_READ` 必用 `seek_cb == NULL` 流回调而非 `open_memory` 冒充。 |
| `ADR-0008` (`Secure Extraction`) | **完全一致** | `P1-03` 零磁盘写入；链接元数据探针仅测编解码记录能力，不代表允许不安全解包写盘。 |
| `ADR-0009` (`Unicode & Path`) | **完全一致** | `Backend Manager` 与 `src/libarcx/path/` 保持正交解耦。 |
| `ADR-0010` (`Deterministic Policy`) | **完全一致** | `UNKNOWN`/`LIMITED` 与未测扩展特性决不伪报 `SUPPORTED`。 |
| `ADR-0011` (`Native Codec` 提案) | **保留暂缓** | `P1-03` 不引入独立原生解码适配器。 |

---

## 4. 退出与冻结条件（`P1-03-00-R1` -> `P1-03-01`）

只有满足以下全部条件，才允许批准本 ADR 并启动 `P1-03-01` 编码：
1. 外部独立审查批准 `P1_03_BACKEND_MANAGER_DESIGN.md`、`docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md`、本 `ADR-0012 Rev.1`、[`DECISION_LOG.md`](../../tests/phase1/p1_03_design/DECISION_LOG.md)、[`DEPENDENCY_FEASIBILITY.md`](../../tests/phase1/p1_03_design/DEPENDENCY_FEASIBILITY.md) 及 [`TEST_MATRIX.md`](../../tests/phase1/p1_03_design/TEST_MATRIX.md)；
2. 确认收敛后的 **8 个** `include/arcx/capability.h` 拟议公共导出符号扩容方案（`ARCX_API_FROZEN` 继续保持 **`0`**）；
3. 保留 `OPEN-01`–`OPEN-04` 与 `OPEN-CI-01` 的真实未解决状态。
