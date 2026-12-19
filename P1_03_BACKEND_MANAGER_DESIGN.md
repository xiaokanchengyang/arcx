# ARCX `P1-03-00-R2` Backend Manager 设计终审最终交付包

- **文档状态：** **`READY_FOR_INDEPENDENT_REVIEW`**（已完成 `COND-01`–`COND-04` 与 **`D-BM-20`–`D-BM-21`** 四模式/提交点/双层缓存/同代 Single-Flight 设计收敛，等待独立技术审查 — **`API APPROVAL = PENDING_APPROVAL`**，**未生成任何 `src/libarcx/backend/`、`src/libarcx/capability/` 或 `include/arcx/capability.h` 代码**）
- **仓库：** `https://github.com/xiaokanchengyang/arcx`
- **基线：** 分支 `phase1-p1-02b-path-engine`
  - **R1 历史基线：** `7e11d34` · GitHub Actions Run [`48936765730`](https://github.com/xiaokanchengyang/arcx/actions/runs/48936765730)（4/4 PASS）
  - **R2 初审基线：** `0f8debb` · GitHub Actions Run [`48938921392`](https://github.com/xiaokanchengyang/arcx/actions/runs/48938921392)（4/4 PASS）
  - **R2-C1 提交：** `df91476f8462844b246a5db754d5c205cdfbee48` · Run [`48944499124`](https://github.com/xiaokanchengyang/arcx/actions/runs/48944499124)（仅验证既有 `P1-01A`/`P1-02A`/`P1-02B`）
  - **`P1-03-01` 依赖工程实建验收：** R3 `6335db885342f61d570752d106c549170ed0eaf0` · Run [`49280825916`](https://github.com/xiaokanchengyang/arcx/actions/runs/49280825916)（`8/8 ACCEPTED / PASS`）；**R4 `433459f3aabb139f19404639c5b9df2e088deef8` · Run [`49726913464`](https://github.com/xiaokanchengyang/arcx/actions/runs/49726913464)（`8/8 PASS`，[`P1-03-01-R4-CLOSE.md`](P1-03-01-R4-CLOSE.md) 关闭 `OPEN-CI-01`）**；`P1-05` 最终源码 `c5e8cb7`（Run [`49996390293`](https://github.com/xiaokanchengyang/arcx/actions/runs/49996390293) `8/8 PASS`）/ 收口 `660a7bd`（Run [`49998876647`](https://github.com/xiaokanchengyang/arcx/actions/runs/49998876647) `8/8 PASS`）；`D-BM-20` 审查基线 `a832494f0e5de17638be8046c50fdba7906ef7ec`（Run [`50194513357`](https://github.com/xiaokanchengyang/arcx/actions/runs/50194513357) `8/8 PASS`）
  - **当前门禁阶段：** **`P1-03-02` 设计收敛就绪（`PENDING_APPROVAL`，[`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md) 与 [`P1-03-02-EXTERNAL-REVIEW.md`](P1-03-02-EXTERNAL-REVIEW.md)；未获外部正式批准前绝不创建 `include/arcx/capability.h`、`src/libarcx/capability/` 或 `src/libarcx/backend/`）**
- **公共 C API 状态：** **`ARCX_API_FROZEN == 0`**，当前保持 **30/30** 精确公开导出符号不变
- **关联设计与决策：** [`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md)、[`BACKEND_MANAGER_ARCHITECTURE.md`](docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md)、[`ADR-0012`](docs/decisions/ADR-0012-backend-manager.md) (`Rev.2`)、[`DECISION_LOG.md`](tests/phase1/p1_03_design/DECISION_LOG.md)（`D-BM-01`–`D-BM-21`）、[`DEPENDENCY_FEASIBILITY.md`](tests/phase1/p1_03_design/DEPENDENCY_FEASIBILITY.md)、[`TEST_MATRIX.md`](tests/phase1/p1_03_design/TEST_MATRIX.md)

---

## 1. Backend Manager 总体设计概要

详细模块化拓扑、缓存键与三分资源解耦状态机及可取消 ZIP 执行门时序见 [`docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md`](docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md)。核心架构铁律：
1. **静态只读注册表：** `static const arcx_backend_descriptor * const k_static_backends[]` 永驻只读区，仅登记 `"libarchive"`（内置候选）与 `"external_process"`（`DEFERRED` 占位）。
2. **三分模型、`execution_eligibility` 与进程级固有缓存（`D-BM-10` & `D-BM-14` & `D-BM-15`）：** `Backend Intrinsic Capability`（共享只读缓存，`entry.state`）与 `Context Execution Constraints`（独立 `entry.eligibility` + `eligibility_reason`，**绝不篡改固有 `state` 为 `UNKNOWN`**）和 `Probe Resource Budget`（独立全局并发预留池 `<= 32 MiB`，**非 OS 硬 RSS 沙箱**）彻底解耦；对呼叫方只交付独占不可变 `arcx_capability_report *`。
3. **两级锁、Single-Flight 与可取消 ZIP 执行门（`D-BM-11` / 第五轮协调器收敛）：** `cache_mutex` 仅微秒级读写缓存；非 ZIP 探针可并行（受全局 `32 MiB` 预算预留约束）；所有 `ARCX_FMT_ZIP` 探针受基于 `platform/` Poison-Aware `trylock` + 无锁代际 `zip_gate_seq` + `<= 5 ms` 切片休眠 `wait_slice_ms`（彻底废弃 `cond_timedwait`，零 CondVar 重取阻塞）的可取消 **`arcx_zip_probe_gate`** 串行保护，等待时随时响应 `arcx_context_request_cancel(ctx)` 并干净清理 `in_flight`；**绝不将同步第三方 CPU 调用宣称为可强行中断**。

---

## 2. 四层能力探测矩阵（L1 – L4）

| 维度 | **L1（编译期检测）** | **L2（运行时符号与指纹）** | **L3（版本受限规则表）** | **L4（纯内存 Micro-Probes）** |
|---|---|---|---|---|
| **输入** | CMake 模式、头文件宏 `ARCHIVE_VERSION_NUMBER` | `archive_version_number()`、`archive_version_details()`、全量 `archive_*_version()` | L2 版本号、原生依赖掩码、规则类型与适用边界 | `(format_id, filter_id, op, feature)`、内存样本/自定义流回调、`Probe Resource Budget` |
| **输出** | `compile_version_num`、编译开关基线 | 结构化 `arcx_runtime_fingerprint`、缺失库掩码 | `POLICY_INVARIANT` / `FORMAT_ARCH` / `LIBARCHIVE_IMPL` 限制 | **仅代表后端固有能力**；按 §3.3 证据分层赋予 `SUPPORTED` / `LIMITED` / `UNSUPPORTED` / `UNAVAILABLE` / `UNKNOWN` |
| **降级规则** | 不可独自晋升 `SUPPORTED` | `*_version()==NULL` -> **`UNAVAILABLE`** | `LIBARCHIVE_IMPL` 仅限 `[3008000, 3008011]`；超界无法自证机制收敛为 **`UNKNOWN (LOW)`** | 仅满足 `THREAD_OPTION_ACCEPTED` / `OPTION_ACCEPTED` 者最高仅标 **`LIMITED`**；任一 `ARCHIVE_WARN` 立即清理句柄；探针失败/取消/B1 跳过/deadline 中止/旧 `epoch`/指纹变化**禁止写入全局缓存**（干净完成的同代 L4 允许独立缓存） |
| **`confidence`** | `LOW` | `MEDIUM` | `MEDIUM` / 对政策否定与 `[3.8.11]` 实证否定为 `HIGH` | **`HIGH`**（仅当完整实证对应物理/协议行为，而非仅参数接受） |
| **`evidence_source`** | `L1:compile_macro(v<n>)` | `L2:runtime_sym(<lib>=<ver>)` | `L3:rule(<id>,ver<=3008011)` / `L3:policy(<id>)` | `L4:mem_probe(<fmt>+<flt>,<op>,<feat>,<proof_tier>,us=<t>)` |

---

## 3. L4 纯内存探针：三分预算隔离、证据分层与 `STREAM_WRITE` 契约

### 3.1 `ARCHIVE_WARN` 分因处置与禁用 API
- **零调用禁止列表：** `archive_write_disk_*`、`archive_read_disk_*`、`archive_read_extract*`、`archive_read_support_format_all`、`archive_read_support_filter_all`、`*_by_name`、`*_by_ext`、`*_program`、`lrzip`、`grzip`、`setlocale`。
- 任何注册/选项返回 **`ARCHIVE_WARN` (`!= ARCHIVE_OK`)** 立即 `archive_*_free()` 销毁句柄，**保留真实 `archive_error_string()`**，并严格按统一规则分类（绝不把所有 `ARCHIVE_WARN` 一律标为 `UNAVAILABLE`）：
  - 缺失原生依赖或确认发生外部程序回退警告 -> **`UNAVAILABLE`**；
  - 选项不支持、配置告警或其他功能警告 -> 依原因映射为 **`UNSUPPORTED`** 或 **`LIMITED`**。

### 3.2 三分资源模型、独立 Probe Resource Budget 真实边界与 `execution_eligibility`（`D-BM-10`, `D-BM-14`, `D-BM-15`）

1. **`Backend Intrinsic Capability` vs `Context Execution Constraints`（`capability_state != execution_eligibility`，`COND-01` 已收敛）：**
   - **缓存键：** `(backend_id, format_id, filter_id, operation, feature, runtime_fingerprint_digest, probe_protocol_version)`，并按 **`(cache_key, epoch)`** 管理 `in_flight` 槽位（`COND-02`：旧代过时探针仅清理自己旧 `(cache_key, start_epoch)` 槽位，绝不误删新 `epoch` 槽位）。**`ctx->limits.max_codec_memory_bytes` 与 `max_threads` 绝不入缓存键！**
   - Low-budget Context（如 `Context A: 256 KiB`）与 High-budget Context（`Context B: 512 MiB`）读取到的固有 **`entry.state` 始终客观一致（如 `xz MT` 保持 `LIMITED`，绝不因 `Context A` 或 `max_threads == 1` 改写成 `UNKNOWN`）**；在 `0.1` 仅探测能力阶段，`MULTITHREAD` (`THREAD_OPTION_ACCEPTED`) 的 **`entry.eligibility`** 仅检验编解码估算内存与硬内存限制兼容性（不因 `0.1` `ctx->limits.max_threads == 1` 判为 `REJECTED_RESOURCE_LIMIT`，真实线程数规划留待 `0.2+` 执行期），结果写入私有 `report` 的 `entry.eligibility` 与 `eligibility_reason`！
2. **五域分离的 Probe Resource Budget（明确非 OS 硬 RSS 限制）：**
   - **1) Probe Output Buffer：** 初始 `64 KiB`，硬上限 `<= 1 MiB`；
   - **2) Codec Internal Memory & 可追溯 `est_probe_bytes`：** 单探针编码估算上限 **`<= 16 MiB`**，**禁止任意拍脑袋估算**，各算法须具明确来源（保守估算 = 算法理论/默认工作状态上界 × 安全余量）：
     - `gzip`：`512 KiB`（RFC 1951 32 KiB 窗口 + zlib deflate 状态 `P0-03`）；
     - `lz4`：`4 MiB`（level=1 微块 `<= 8 MiB` `P0-03`）；
     - `bzip2`：`8 MiB`（900 KiB 块编码态 `P0-03`）；
     - `zstd -T2 level=1`：`8 MiB`（`ZSTD_WINDOWLOG` + 2 线程低预设保守乘数 `P0-03`）；
     - `xz -T1 level=1`：`12 MiB`（**`C2-04` 可追溯来源，仅为 API 编码器内存估算而非实测 RSS：** `libarchive 3.8.11 archive_write_add_filter_xz.c:341` 调用 `lzma_lzma_preset(&opt, 1)` [dict = `1 MiB` (`1 << 20`), `LZMA_MODE_FAST`, `LZMA_MF_HC4`]；实测 `liblzma 5.8.5` `lzma_easy_encoder_memusage(1) == 9,015,815 B` [~`8.60 MiB`] + `64 KiB` `xz->compressed` 缓冲 [`302-312` 行] + `~128 KiB` `archive` 状态 + 约 `3.2 MiB` [`~1.37x`] 分配器/库余量 ≈ `12 MiB <= 16 MiB` 准入上限；**若目标版本 `liblzma` 无法证明 `<= 16 MiB`，必须拒跑该 L4 探针并保留 `UNKNOWN`**）；
     - **高内存或不可事前估算的编解码器（如 `xz -T4` 实测 `~191 MiB`，以及 `libarchive` 不暴露内部 `lzma_mt` 块分配的任意不可估界/超限配置）：直接拒绝运行 L4 探针并保留 `UNKNOWN`（`xz MT` 在 `[3.8.11]` 依赖 L3 `P0-03` 实证保持 `LIMITED`，不跑 `xz -T4` 探针！）**；
   - **3) Global Concurrent Probe Budget Pool（ZIP 与非 ZIP 共享 `<= 32 MiB` 预留上限）：** **ZIP 探针与非 ZIP 探针共享同一全局预留总额 `active_probe_budget_bytes <= 32 MiB`**（因 ZIP 与非 ZIP 可并行同时运行，必须共同计入）。**明确声明：该 `32 MiB` 仅为内部协作预留准入限额，不提供 OS 级 `RLIMIT`/Job 硬 RSS 上限保证，不得宣称进程总 RSS 必定不超过 `32 MiB`！**
   - **4) Backend Internal State：** 单句柄 ~16–128 KiB，同步作用域结束前释放；
   - **5) Probe Cache Memory：** `<= 512` 条 / `<= 256 KiB`；
   - **6) 两类预算失败处置 & 四种 `Probe Mode`（`D-BM-20`, `D-BM-21`）：** **B1 单探针无法安全准入**（`est_probe_bytes > 16 MiB` 或无可靠追溯估值）-> 不执行 L4、保留固有 `state = UNKNOWN`（写明跳过原因，禁标 `UNSUPPORTED`，禁入缓存，`eligibility = NOT_EVALUATED`）；**B2 全局 `32 MiB` 池暂满**（单探针本身 `<= 16 MiB`）-> 通过无锁 `sf_budget_seq` + 可取消 `<= 5 ms` `wait_slice_ms` 等待（零忙等、零 CondVar 重取锁挂死），取消返 `ARCX_STATUS_CANCELLED`、整体 deadline 耗尽返 `ARCX_ERR_RESOURCE_LIMIT`，全退出路径严格成对归还 `active_probe_budget_bytes` 与 `in_flight` 槽位；**严格保持 `entry.state`、`entry.eligibility` 与 `Probe Resource Budget` 三者正交，绝不因共享预算池暂满而将 `entry.eligibility` 误设为 `REJECTED_RESOURCE_LIMIT`**。四种 `Probe Mode`（`SHALLOW`/`LAZY`/`FULL`/`FORCE_REPROBE`）、`FORCE_REPROBE` 不可逆 `epoch` 提交点、全局失效 vs 局部探测范围、同代 `(cache_key, epoch)` Single-Flight 与双层缓存提交语义见 [`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md) §1.2(2)/§5 & [`DECISION_LOG.md`](tests/phase1/p1_03_design/DECISION_LOG.md) `D-BM-20`–`D-BM-21`。

### 3.3 R2 修订版：能力证据分层与逐特性证明标准（重点修订 `MULTITHREAD`、`COMPRESSION_LEVEL`、`STREAM_WRITE`）

| 特性（`feature` / `op`） | 能力证据分层与 `SUPPORTED + HIGH` / `LIMITED` 判定铁律 | 何时必须保留 **`LIMITED`** / **`UNSUPPORTED`** / **`UNKNOWN` (`LOW`)** |
|---|---|---|
| **`MULTITHREAD`** *(WRITE/STREAM_WRITE)* **`[D-BM-09]`** | 必须严格区分三层：<br>1) **`THREAD_OPTION_ACCEPTED`**：`set_options("threads=2") == ARCHIVE_OK` + 小样本读写闭环；**仅证明参数接受与初始化未报错，绝不证明实际启动了 >=2 个 OS 工作线程！**<br>2) **`MULTITHREAD_EXECUTION`**：具有真实多线程执行观测证据（如 OS 线程活动/独立核心观测；16B 微样本无法可靠证明）；<br>3) **`MULTITHREAD_PERFORMANCE`**：特定环境实测加速基准（归离线基准如 `P0-03`，非基础能力等同物）。 | - **全仓铁律：** L4 微探针仅可证明第 1 层 `THREAD_OPTION_ACCEPTED`，**一律禁止标记 `SUPPORTED + HIGH`**！<br>- **`zstd`**：**`LIMITED` (`HIGH` / `reason: THREAD_OPTION_ACCEPTED; actual OS thread concurrency unverified in L4 micro-probe`)**；<br>- **`xz`**：**`LIMITED` (`HIGH` / `reason: THREAD_OPTION_ACCEPTED + HIGH_MEMORY_MULTIPLIER (~191 MiB @ -T4) & stream differs from -T1`)**；<br>- **`gzip`/`bzip2`/`lz4`**：报错 `Undefined option` -> **`UNSUPPORTED` (`HIGH`)**。 |
| **`COMPRESSION_LEVEL`** **`[D-BM-09]`** | 必须区分三层：<br>1) **`OPTION_ACCEPTED`**：`set_options("compression-level=...") == ARCHIVE_OK` + 闭环无错；<br>2) **`EFFECTIVE_COMPRESSION_PARAMETER`**：在不引入外部进程的前提下，能实际观测流头标志或可压缩样本压缩比随等级变化而改变；<br>3) **`UNABLE_TO_VERIFY`**：`libarchive` **无**通用只读参数回读接口（不存在 `archive_write_get_compression_level`），微样本也无法分辨各等级编码差别。 | - 若仅运行参数接受 + 微样本闭环（`0.1` 默认模式）：**一律标为 `LIMITED`（`reason: OPTION_ACCEPTED; libarchive provides no generic verification API for effective compression level`）**，**绝不靠 `ARCHIVE_OK` 标 `SUPPORTED + HIGH`**！ |
| **`CORE_OP`: `READ` / `WRITE`** | `WRITE`：显式开关 + `16B` 样本写入 `== ARCHIVE_OK`（零 `WARN`）；`READ`：使用 `.rodata` 内置独立微样本（及闭环对照样本）调 `archive_read_open_memory` 逐字节校验读回 | `tar_ustar` -> **`LIMITED`**（L3 100/155B 限制）；任一步错 -> **`UNSUPPORTED`** / 缺库 -> **`UNAVAILABLE`** |
| **`CORE_OP`: `STREAM_READ`** | 必走 `archive_read_open()` 自定义分块读回调，**`seek_cb = NULL` 且 `skip_cb = NULL`**（严禁 `open_memory` 替代） | `zip` 必验 `size_is_set()==0` -> **`LIMITED`**；`7zip` 报 `Seek error` -> **`UNSUPPORTED`** |
| **`CORE_OP`: `STREAM_WRITE`** **`[D-BM-13, D-BM-16]`** | 严禁仅靠 `archive_write_open_memory()` 替代非可寻址流写入契约！必须使用 **`archive_write_open(a, &sink, open_cb, write_cb, close_cb)`（无 seek/skip 回调）**，覆盖 `libarchive 3.8.11` `archive_write.c` 全部 4 条写入分支：<br>1) **Branch 1 (`buffer_size == 0`, `archive_write_client_open() 389-399` 调用 `malloc(0)`, `write 430-440`)** 与 **Branch 3 (直接整块写, `475-483`)**：均无上游 overrun 检查，且 **`C2-03` 注意：C 标准不保证 `malloc(0)` 恒非空**，必须在 Linux GCC/Clang 与 Windows MSVC/Clang 实测 `bytes_per_block=0` 能否稳定进入，未覆盖工具链标 `TO_VALIDATE` 且不得篡改上游源码；<br>2) **Branch 2 (缓冲刷出, `443-473`)** 与 **Branch 4 (`archive_write_client_close()`, `522-581`)**：含上游 `bytes_written > to_write` overrun 检查；<br>3) **`C2-02` 严格失败关闭回调契约：** `0 < ret <= len` 正常短写继续提交；`ret == 0` 立即失败禁止无限循环；`ret < 0` 置错失败；**内部返回 `ret > len` 视为内部适配器契约违规，立刻设错拒绝继续写入并传播失败销毁句柄（严禁把非法 overrun 截断成合法短写！）**。 | 四分支正常写还原通过（且无 L3 路径限制如 `tar_ustar`）-> **`SUPPORTED + HIGH`**（若某平台 `malloc(0)==NULL` 无法稳入 Branch 1，仅能保守按实际可测路径报告，不虚宣全平台覆盖 Branch 1）；回调违规/故障精准传播且 0 泄漏 |
| **`ENCRYPTION_READ` / `WRITE`** | `READ`：必用内置加密微样本跑通 `add_passphrase` + **`archive_read_data_block()` 解密比对** + 错密/无密拒读 | **Linux `PORTABLE`** (`OPENSSL=OFF`) -> **`UNAVAILABLE`**；**Windows `PORTABLE`** (`CNG=ON`) -> 禁直接套用 Linux 预期亦禁只凭编译开关报 `SUPPORTED`，须依 L2 CNG 检测 + 真实加密微样本解密实证判定（证据不足保守返 **`UNKNOWN` / `UNAVAILABLE`**）；`ZipCrypto` & `0.1 AES WRITE` -> **`DISABLED`** |
| **`CODEC_MEMORY_LIMIT`** | 算法自身天然有界 `<= 8 MiB`（`gzip`/`bzip2`/`lz4`）-> **`SUPPORTED`** | `zstd` -> **`LIMITED (128 MiB)`**；`xz`/`lzma`/`lzip`/`7z`/`zipx` (`[3008000, 3008011]`) -> **`UNSUPPORTED`**（超 `3.8.11` 无超限拒绝证据 -> **`UNKNOWN`**） |
| **`LARGE_FILE` / 未测扩展** | 未运行对应内存往返探针的 `SPARSE_FILES`/`SYMLINK`/`HARDLINK`/`RANDOM_ACCESS`（非 `tar`），或不可靠微测的 **`LARGE_FILE`** | 一律诚实保留 **`UNKNOWN` (`LOW`)**；`tar` 顺序容器 `RANDOM_ACCESS` -> **`UNSUPPORTED`** |

---

## 4. Phase 0 能力边界映射与 L3 版本范围表（全致一致版）

所有条目显式标注规则类型与 `[3008000, 3008011]` 适用界限；超 `3.8.11` 时 **`POLICY_INVARIANT` 恒强制有效**，`LIBARCHIVE_IMPL` 规则不得假定问题仍在也不得假定已修，无法由 L4 自证者降为 **`UNKNOWN (LOW)`**：

| 格式 / 特性 | `op` / `feature` | 规则类型 & 适用区间 | 预期状态 (`<=3.8.11`) | 可信度 | 依据与原因 |
|---|---|---|---|---:|---|
| **`tar_ustar`** | `WRITE` / `STREAM_WRITE` | `FORMAT_ARCH`（全版本） | **`LIMITED`** | `HIGH` | `P0-02`：USTAR 100/155B 路径限制 |
| **`tar_pax`** | `READ`/`WRITE`/`STREAM_READ`/`STREAM_WRITE` | `LIBARCHIVE_IMPL` `[3008000, 3008011]` | **`SUPPORTED`** | `HIGH` | `P0-02`/`P0-07`：271B 长路径与流回调全通 |
| **`zip`** (store/deflate) | `READ`/`WRITE`/`STREAM_WRITE` | `LIBARCHIVE_IMPL` `[3008000, 3008011]` | **`SUPPORTED`** | `HIGH` | `OPEN-02`：`0.1` 禁用多 Context 并发头部 |
| **`zip`** | `STREAM_READ` | `LIBARCHIVE_IMPL` `[3008000, 3008011]` | **`LIMITED`** | `HIGH` | `P0-02`：Data Descriptor `size_is_set()==0`，不支持 SFX |
| **`zip_zstd`** | `WRITE`/`READ`/`STREAM_WRITE` | `LIBARCHIVE_IMPL` `[3008000, 3008011]` | **`SUPPORTED`** *(禁用作 `portable`)* | `HIGH` | `P0-02`/`P0-05`：L4 ~31ms；不兼容 `unzip 6.00` |
| **`7zip`** | seekable `READ`/`WRITE` vs `STREAM_READ` | `FORMAT_ARCH` / `[3008000, 3008011]` | 寻址 **`SUPPORTED`** / 流读 **`UNSUPPORTED`** | `HIGH` | `P0-02`：非 seek `Seek error`（超 3.8.11 交 L4 `seek_cb==NULL`） |
| **`zstd`** | `CORE_OP` / **`MULTITHREAD`** | `LIBARCHIVE_IMPL` `[3008000, 3008011]` | 基础 **`SUPPORTED`** / **MT `LIMITED`** | `HIGH` | **`D-BM-09`**：L4 仅证 **`THREAD_OPTION_ACCEPTED`**，绝不标 `SUPPORTED` |
| **`xz`** | `WRITE (-T1)` / **`MULTITHREAD`** | `LIBARCHIVE_IMPL` `[3008000, 3008011]` | 基础 **`SUPPORTED`** / **MT `LIMITED`** | `HIGH` | **`D-BM-09`**：`THREAD_OPTION_ACCEPTED` + `P0-03` ~191 MiB & 分块流差异 |
| **`gzip`/`bzip2`/`lz4`** | `CORE_OP` / `MULTITHREAD` | `LIBARCHIVE_IMPL` `[3008000, 3008011]` | 基础 **`SUPPORTED`** / MT **`UNSUPPORTED`** | `HIGH` | `P0-03`：`threads` 报 `Undefined option` |
| **所有支持的写滤波器** | **`COMPRESSION_LEVEL`** | `LIBARCHIVE_IMPL` `[3008000, 3008011]` | **`LIMITED`** *(除非实测有效压缩比分化)* | `HIGH` | **`D-BM-09`**：仅证 **`OPTION_ACCEPTED`**（无通用回读 API） |
| **`ZipCrypto`** | `ENCRYPTION_WRITE` | **`POLICY_INVARIANT`**（全版本） | **`DISABLED`** | `HIGH` | 已知明文攻击弱密码，策略永久禁写 |
| **`AES`** (`128`/`256`) | `ENCRYPTION_WRITE` / `READ` | 写 `POLICY_INVARIANT` (`0.1`)；读 L2 依赖 | 写 **`DISABLED`** / 读 **`SUPPORTED` 或 `UNAVAILABLE`** | `HIGH` | `0.1` 禁加密写；无 OpenSSL/CNG 时 AES 读必报 **`UNAVAILABLE`** |
| **`codec_memory_limit`** | `xz`/`lzma`/`lzip`/`7z`/`zipx` vs `zstd` vs `gzip`/`bzip2`/`lz4` | `[3008000, 3008011]` / `FORMAT_ARCH` | `UNSUPPORTED` / `LIMITED (128 MiB)` / `SUPPORTED` | `HIGH` | `P0-03` 源码实证；超 3.8.11 对 `xz` 等降为 **`UNKNOWN`** |
| **`LARGE_FILE` / 未测项** | 任意未跑专项 L4 项 | — | **`UNKNOWN`** | `LOW` | 严禁无依据晋升 |

---

## 5. 可取消 ZIP 门控、缓存指纹与完整枚举契约

1. **`arcx_zip_probe_gate` 与零死锁取消：** 见 [`BACKEND_MANAGER_ARCHITECTURE.md`](docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md) §4。`zip_gate_mutex` 与 `cache_mutex` 永不嵌套且均仅通过 `lock_or_poison` 获取；等待 `zip_gate_busy` 期间先解锁并走无锁 `zip_gate_seq + wait_slice_ms(<= 5 ms)` 切片（零 CondVar 锁重取挂死、零忙等），收到 `arcx_context_request_cancel(ctx)` 后及时清理 `in_flight` 及 `BudgetPool` 预留并返回 `ARCX_STATUS_CANCELLED`；**`OPEN-02`（`0.1` 禁用多 Context 并发 ZIP 头部操作）继续原样保留**。
2. **结构化指纹、`probe_epoch` 不可逆提交点与双层缓存语义（`D-BM-21`）：** `abi_magic + probe_protocol_version + dependency_mode + compile_version_num + runtime_version_num + details_siphash + probe_epoch`；包管理器升级通过新进程重建堆缓存，同进程重载由 L2 差异或有效 `FORCE_REPROBE`（通过入参校验与初始检查点后于 `cache_mutex` + `ACTIVE` 提交许可内单增 `probe_epoch` 1 次，构成不可逆提交点，后续 OOM/取消/超时绝不回滚 `epoch`）驱动；`epoch` 递增使**全局全部**旧 `epoch` 缓存（含未筛选候选项）失效，而 `FORCE_REPROBE` 仅探测当前筛选候选子集；旧 `epoch` 并发结果严禁写入新缓存，仅按 `CLEANUP` (`ACTIVE|DRAINING`) 许可删己槽 `(cache_key, start_epoch)` 并执行 `unlock -> inc_seq -> end_commit`（`Shutdown` 经 5 字段独立谓词、`ARCX_COORD_FINALIZING (7u)` 与外部 Option A join 保护，详情见 [`P1_03_02_ROUND7_FINAL_REVIEW.md`](P1_03_02_ROUND7_FINAL_REVIEW.md)（后续 7.1/7.2 修订见 [`P1_03_02_ROUND7_2_QUARANTINE_RESET_REVIEW.md`](P1_03_02_ROUND7_2_QUARANTINE_RESET_REVIEW.md)））。报告交付采纳 **方案 B（`publish_gate()` 按状态掩码判等，为唯一逻辑线性化点）**，详见 [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md) §4。`LAZY`/`FULL` 遇同代 `(cache_key, epoch)` 已有 `in_flight` 时走锁外 `sf_budget_seq + wait_slice_ms(<= 5 ms)` 请求切片完成 **Single-Flight**（禁启动重复 L4，禁持锁跑 L4，非无条件实时 SLA）。
3. **公共 ABI（`include/arcx/capability.h` — 维持收敛后的 **8 个** 拟议符号，`PROPOSED_NOT_IN_WHITELIST`，零新增导出函数）：**
   - **完整接口审批契约已独立成卷：** [`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md)（逐一冻结拟议 C11 原型、失败关闭输出规则、全部 10 组枚举、4 结构体 `struct_size`/`version`/`reserved` ABI 布局与 8 项生命周期/所有权解答）；
   - 8 个拟议符号保持不变：`arcx_capability_query_init`、`arcx_capability_query_run`、`arcx_capability_report_free`、`arcx_capability_report_get_backend_count`、`arcx_capability_report_get_backend_info`、`arcx_capability_report_get_entry_count`、`arcx_capability_report_get_entry`、`arcx_capability_enum_name`；
   - **`arcx_capability_entry` 新增正交资格字段（`D-BM-15`）：** 在结构体内携带 `arcx_cap_state state`（纯固有能力，永不被 Context 预算篡改）以及独立的 `arcx_cap_eligibility eligibility`（`NOT_EVALUATED=0`、`ELIGIBLE=1`、`REJECTED_RESOURCE_LIMIT=2`）与 `const char *eligibility_reason`，同时将 `ARCX_CAP_ENUM_ELIGIBILITY=9` 纳入 `arcx_capability_enum_name`；
   - 统一仅用 `ARCX_CAP_PROBE_*`；`SHALLOW` 严格只走静态注册表+L1–L3（即便有热 L4 缓存也不返回 L4 结果）；`(NONE, NONE)` 返 `OK` 与 `0` 条目，`*_ANY` 仅枚举显式候选矩阵；`query.backend_id` 采用有界扫描（上限 **`64` B**、仅 `[a-z0-9_]`、`""`/超长/非 ASCII/未注册均拒 `ARCX_ERR_INVALID_ARGUMENT`）；`arcx_capability_enum_name()` 返 `"UNKNOWN"` 不唯一代表具体状态，调用方必读数值字段（`COND-03`/`COND-04`）；
   - **完整枚举无冲突与固定宽度 ABI（`D-BM-18` / `D-BM-19`）：** 公开结构体枚举字段与 `arcx_capability_enum_name(int32_t kind, int32_t value)` 均统一使用固定宽度 `int32_t`（结构体 `48B` / `56B` / `80B` @ 64-bit，0 隐藏填充，附 C11 `_Static_assert` + C++17 `static_assert` 核验 `sizeof`/`offsetof`/`_Alignof` 及 `-fshort-enums` 消费者链接验证），`0.1` 采用 `struct_size` 严格精确匹配策略，明确 `arcx_cap_enum_kind` 为 9 枚举域选择器而非第 10 域，详细审计表见 [`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md) §2；`*_ANY (0)` 严禁出现在输出 `entry`；`ARCX_CAP_PROBE_UNSPECIFIED (0)` 与 `*_INVALID (0x7FFFFFFF)` 严禁作为合法输入或输出。

---

## 6. 依赖状态与未决风险清单（诚实保留）

1. **`OPEN-P103-01`（`RESOLVED / PASS @ P1-03-01`）与 `OPEN-P103-02`（`DEPENDENCY_BUILD_LINK = VERIFIED @ P1-03-01`；`RUNTIME_AES_CAPABILITY = TO_VALIDATE @ P1-03-02`）：**
   - **严守 `Dependency Build Verified ≠ Runtime Capability Proven`：** `P1-03-01`（R3 `6335db8` Run [`49280825916`](https://github.com/xiaokanchengyang/arcx/actions/runs/49280825916) & R4 `433459f` Run [`49726913464`](https://github.com/xiaokanchengyang/arcx/actions/runs/49726913464) 全 `8/8 PASS`）已完成四平台离线依赖制备、静态编译、`archive.lib`/`libarchive.a` 及 `zlib 1.4` (`libzs.lib`/`zs.lib`/`libz.a`) 实证、`Arcx::*` 导入、`ENABLE_BZip2=ON/OFF`、`bytes_per_block=0` 及 30/30 零泄漏隔离，故 **`OPEN-P103-01` 已正式解决（`RESOLVED / PASS`）**（`bzip2 1.0.8` 官方 `SHA-256` 仍诚实标注 `UNRESOLVED`，统一采用官方 `SHA-512`）。
   - Windows `PORTABLE` 虽已实际编译并链接 `ENABLE_CNG=ON` (`bcrypt`)，但不代表 WinZip AES-128/256 的真实运行时加解密能力已在 `Backend Manager` 中实证通过；因此 **`OPEN-P103-02` 的运行时 AES 能力继续保持 `TO_VALIDATE @ P1-03-02`**（须待 `T-BM-03`/`06d` 真实解密微样本验证）。
2. **既有开放项原样保留：**
   - `OPEN-01` (`PARTIAL`)：Linux 缺 `en_US.UTF-8` locale；
   - `OPEN-02` (`PARTIAL` / `TO_VALIDATE`)：`libarchive 3.8.11` ZIP `mktime`/`localtime_r` `libc` TSan 竞态；
   - `OPEN-03` (`DEFERRED`)：macOS `APFS` 与 `.dylib` 实机验证延期；
   - `OPEN-04` (`NOT_TESTED` / `PLANNED`)：`ARCX` 命名与安全响应渠道未建；
   - `OPEN-CI-01`：**`CLOSED / RESOLVED`**（Run `49726913464` 8/8 PASS 全矩阵已统一官方 `LLVM 23.1.7` + SHA-256 校验，移除 `22.1.8` 回退，见 [`P1-03-01-R4-CLOSE.md`](P1-03-01-R4-CLOSE.md)）；
   - `OPEN-P103-03`–`OPEN-P103-05` (`TO_VALIDATE`)：待 `P1-03-02` 编码完成后实测的 L4 耗时基准、并发 TSan（含 `T-BM-13d`）及 L2 指纹变动热失效。

---

> **最终结论：**
> **`READY_FOR_INDEPENDENT_REVIEW`**（`COND-01`–`COND-04` 与 **`D-BM-20`–`D-BM-21`** 已全部收敛落地；在取得正式独立批准前，仍严格保持 `API APPROVAL = PENDING_APPROVAL`、`ARCX_API_FROZEN == 0`、`EXPORT SYMBOLS = 30`、零 `src/libarcx/backend/`、`src/libarcx/capability/` 与 `include/arcx/capability.h` 代码。）
