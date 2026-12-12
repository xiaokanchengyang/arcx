# ADR-0012：Backend Manager、静态注册与四层能力探测架构

- **状态：** `Proposed`（`P1-03-00 DESIGN REVIEW REQUIRED` — 冻结并批准前不得启动 `P1-03` C 代码实现）
- **日期：** 2026-12-12
- **基线：** `phase1-p1-02b-path-engine` (`f87a0c4` / Run `48932776888`, `08fdff4` / Run `48933248657`)
- **关联 ADR：** `ADR-0001`、`ADR-0002`、`ADR-0003`、`ADR-0004`、`ADR-0006`、`ADR-0007`、`ADR-0010`（及保留暂缓的 `ADR-0011` 研究提案）

---

## 1. 背景

`P1-01A`、`P1-02A` 与 `P1-02B` 已完成构建系统、Core Context/Error/Cancellation 以及 Path Engine 的设计与实现验收。下一步 `P1-03` 需要落地 `Backend Manager` 与四层能力探测框架（L1–L4），用于支撑后续 `P1-04`（`doctor`/`backends`/`formats`）和未来 `Policy Engine`。

根据 Phase 0（`P0-02`–`P0-07`）实测与 `libarchive 3.8.11` 源码审计，若不明确 `Backend Manager` 的结构化契约，将面临四类工程风险：
1. 系统模式下运行时动态库（`.so`/`.dll`）与编译期头文件版本不一致，仅凭宏或 `archive_version_number()` 误报 `SUPPORTED`；
2. 注册过滤器时未严格校验 `ARCHIVE_WARN` 或缺少 `archive_*_version()` 前置守卫，引发隐式 `__archive_create_child()` 外部程序回退；
3. 每次创建 `arcx_context` 或查询能力都重复运行 `zip_zstd`（约 `31 ms`）等昂贵内存探针，造成冷启动放大，或多线程并发探测引发竞态；
4. `P0-07`（`OPEN-02`）实证 ZIP `mktime`/`localtime_r` 存在未插桩 `libc` TSan 竞态，必须在模块边界中防止错误解锁多 Context ZIP 并发。

---

## 2. 核心决策

### 决策 A：静态只读后端注册表（遵循 `ADR-0004`）
1. 首版 `Backend Manager` 仅采用编译期静态注册表 `static const arcx_backend_descriptor *`，不允许运行期扫描 `.so`/`.dll` 插件目录或调用 `dlopen`/`LoadLibrary` 加载第三方后端插件。
2. 静态注册表中明确列出两类条目：
   - **`libarchive`**（主候选内置流编解码后端，状态随 L1–L4 实探得出）；
   - **`external_process`**（占位元数据条目，固定状态 **`DEFERRED`**，不可被选择或实例化，仅用于架构边界一致性与 `backends` 诊断可见性）。
3. **严格区分不可变元数据与运行时状态：** 注册表描述元数据 `arcx_backend_descriptor` 为静态常量（`const`）；各后端的可用性、运行时库版本字符串、L2/L4 探针缓存及互斥状态统一保存在独立的运行态对象中。

### 决策 B：严格四层探测与置信度不可越级晋升
1. 实现 L1（编译期宏/CMake 检测）、L2（运行期 `archive_*_version()` 非空与动态库详情）、L3（经 Phase 0 实证的版本/已知约束规则表）与 L4（零磁盘副作用纯内存 Micro-Probes）。
2. **铁律：**
   - 只有在 L4 微型探针返回 `ARCHIVE_OK`（且非 `ARCHIVE_WARN`）并伴随对应核心契约已验证时，组合能力才可标记为 `SUPPORTED` + `HIGH`；
   - 仅依赖 L1/L2/L3 推理而未执行 L4 实探的能力，**最高仅允许标为 `UNKNOWN`（或已知受限项标为 `LIMITED`）**；
   - 任何未通过双锁守卫（`archive_*_version() != NULL` + 返回 `== ARCHIVE_OK`）的过滤/格式能力必须标为 **`UNAVAILABLE`** 或 **`DISABLED`**。

### 决策 C：纯内存 L4 Micro-Probes 禁令与双锁守卫（延续 `ADR-0006`）
1. L4 探针仅允许使用 `libarchive` 内存缓冲区回调（如 `archive_write_open_memory` / `archive_read_open_memory` / 自管内存流回调），禁止写入临时文件、禁止访问当前工作目录、禁止 `fork`/`execve`/`CreateProcess`、禁止调用 `setlocale()`。
2. 严禁在 `Backend Manager` 与适配器中使用：
   - `archive_write_disk_*` / `archive_read_disk_*` / `archive_read_extract*`
   - `archive_read_support_format_all()` / `archive_read_support_filter_all()`
   - `archive_*_by_name()` / `archive_*_by_ext()`
   - 任何 `archive_*_program()` 及纯外部命令 `lrzip` / `grzip`
3. 一旦 `archive_write_add_filter_*`、`archive_read_support_filter_*`、`archive_write_set_options` 等接口返回 **`ARCHIVE_WARN`**（无论是否包含文本提示），必须视作危险/未就绪回退，立即调用 `archive_*_free()` 销毁探针句柄并降级状态（`UNAVAILABLE` / `UNSUPPORTED`），绝不降格放行。

### 决策 D：并发控制、惰性缓存与运行时指纹失效
1. **L4 探测串行化与进程级缓存：** 由 `Backend Manager` 全局单例通过 `platform/` 互斥原语保护内部能力缓存。默认采用 **核心基础项首次按需探测 + 高耗时项（如 `zip_zstd` ~`31 ms`、`xz_mt`、`zip_aes`）按需惰性探测（Lazy On-Demand）并写入进程内只读缓存**，避免多个线程/Context 重复运行高开销或涉及 `libarchive` 内部初始化的探针。
2. **快照不可变返回契约：** 对外能力查询通过构建只读不可变快照 `arcx_capability_report *` 返回调用方；调用方持有自身报告对象并在结束时调用专属 `arcx_capability_report_free()`，绝不直接暴露内部可变缓存指针或标准库 `free()`。
3. **动态库升级与环境变量变更感知（`TO_VALIDATE`）：** 缓存键绑定运行时指纹 `(abi_magic, archive_version_number(), archive_version_details(), probe_epoch)`；同一进程运行期间若宿主主动替换/重载动态库或诊断需要复检，提供内部及受控只读诊断路径强制重跑（`ARCX_CAP_QUERY_FORCE_REPROBE`），消除静默陈旧缓存；跨进程启动天然重建 L2–L4 状态。
4. **`OPEN-02` 并发红线：** 在 `P1-03` 中不解锁多 `arcx_context` 并发 ZIP 头部操作；适配层架构为 `0.2+` 预留 `arcx_zip_tz_mutex` 单例锁位（当前标 `TO_VALIDATE`，不得宣称已通过或添加 TSan suppression）。

---

## 3. 与已有 ADR 一致性核对

| 已有 ADR | 一致性核对结果 | 说明 |
|---|---|---|
| `ADR-0001` (C11 & Strict Warnings) | **完全一致** | `src/libarcx/backend/` 与 `capability/` 采用 `ISO C11`（`CMAKE_C_EXTENSIONS OFF`），满足 GCC/Clang `-Werror` 与 MSVC `/W4 /WX`；不假设 `<threads.h>` 存在。 |
| `ADR-0002` (`libarchive` 首选后端) | **完全一致** | `libarchive` 作为唯一首版内置候选后端，但不暴露 `<archive.h>` 至 `include/arcx/`。 |
| `ADR-0003` (`SYSTEM` vs `PORTABLE`) | **完全一致** | 强调 `SYSTEM` 模式下运行期 `.so`/`.dll` 可能偏离编译期头文件，故强制以 L2 运行时版本号和 L4 内存实探为准，并缓存带运行时指纹的探测结果。 |
| `ADR-0004` (推迟动态插件) | **完全一致** | 仅采用编译期静态后端注册表，`external_process` 与动态插件维持 `DEFERRED`。 |
| `ADR-0005` (`Auto Policy` 规则定位) | **完全一致** | `Backend Manager` 仅提供经核准的客观事实能力矩阵，不越权代替用户或 Policy Engine 擅自选择格式。 |
| `ADR-0006` (`libarchive` 职责边界) | **完全一致** | 严格保留全部禁止 API 列表、双锁守卫与 Phase 0 `max_codec_memory_bytes` A+C 策略边界。 |
| `ADR-0007` (`Stream Processing`) | **完全一致** | 能力模型独立区分 `read`/`write` 与 `stream_read`/`stream_write`（如实反映 `zip stream_read = LIMITED`、`7zip stream_read = UNSUPPORTED`）。 |
| `ADR-0008` (`Secure Extraction`) | **完全一致** | 写盘与 Staging 仍完全隔离于 `Backend Manager` 之外（`P1-03` 绝不接触磁盘写入）。 |
| `ADR-0009` (`Unicode & Path`) | **完全一致** | `Backend Manager` 与 `src/libarcx/path/` 保持单向解耦；后续读取路径规范仍全部走 `arcx_prepared_path` / `arcx_collision_index`。 |
| `ADR-0010` (`Deterministic Policy`) | **完全一致** | 明确向后续 Policy Engine 暴露过滤规则：禁止将 `UNKNOWN` 当成 `SUPPORTED` 候选。 |
| `ADR-0011` (`Native Codec` 提案) | **保留暂缓** | `P1-03` 不引入独立原生解码适配器（`libzstd`/`liblzma` 直连仅作未来 `0.1+` 占位，不实现）。 |

---

## 4. 退出与冻结条件（`P1-03-00` -> `P1-03-01`）

只有满足以下全部条件，才允许批准本 ADR 并启动 `P1-03-01` 编码：
1. 外部独立审查批准 `P1_03_BACKEND_MANAGER_DESIGN.md`、`docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md` 及本 `ADR-0012`；
2. 明确批复 `include/arcx/capability.h` 草案符号清单是否纳入 `P1-03` 导出白名单扩容计划（当前 `ARCX_API_FROZEN == 0`，白名单变更需先获准）；
3. 保留 `OPEN-01`–`OPEN-04` 与 `OPEN-CI-01` 的真实未解决状态。
