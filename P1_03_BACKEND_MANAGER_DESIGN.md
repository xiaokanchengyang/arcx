# ARCX `P1-03-00-R1` Backend Manager 设计复审交付包

- **文档状态：** **`P1-03-00-R1 DESIGN REVIEW REQUIRED`**（设计修订阶段 — **未生成任何 `src/libarcx/backend/`、`src/libarcx/capability/` 或 `include/arcx/capability.h` 代码**）
- **仓库：** `https://github.com/xiaokanchengyang/arcx`
- **当前开发基线：** 分支 `phase1-p1-02b-path-engine`，Commit `7e11d34632d7164f8304871c1a8260c0c1cccb47`（GitHub Actions Run [`48936765730`](https://github.com/xiaokanchengyang/arcx/actions/runs/48936765730) 四平台 PASS；`P1-02B` 代码基线 `f87a0c4` / Run [`48932776888`](https://github.com/xiaokanchengyang/arcx/actions/runs/48932776888) `ACCEPTED`）
- **公共 C API 状态：** **`ARCX_API_FROZEN == 0`**，当前保持 **30/30** 精确公开导出符号不变
- **设计依据与 R1 追踪：** [`CAPABILITY_MODEL.md`](docs/02-engine/CAPABILITY_MODEL.md)、[`BACKEND_SYSTEM.md`](docs/02-engine/BACKEND_SYSTEM.md)、[`RESOURCE_AND_CONCURRENCY.md`](docs/03-security/RESOURCE_AND_CONCURRENCY.md)、[`DECISION_LOG.md`](tests/phase1/p1_03_design/DECISION_LOG.md)、[`DEPENDENCY_FEASIBILITY.md`](tests/phase1/p1_03_design/DEPENDENCY_FEASIBILITY.md)、[`PHASE0_OPEN_ISSUES.md`](PHASE0_OPEN_ISSUES.md)

---

## 1. Backend Manager 总体设计概要

详细模块化拓扑、状态机生命周期及两级锁/Single-Flight 时序见：
- [`docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md`](docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md)
- [`docs/decisions/ADR-0012-backend-manager.md`](docs/decisions/ADR-0012-backend-manager.md)

R1 修订后的核心架构原则：
1. **静态注册表（Static Registry）：** `static const arcx_backend_descriptor * const k_static_backends[]` 永驻只读区（`.rodata`），首版仅注册：
   - `"libarchive"`（内置候选，状态经 L1–L4 动态解析）；
   - `"external_process"`（`DEFERRED` 占位，固定 `enabled_in_build = 0`, `is_deferred = 1`, `vtable = NULL`）。
   动态插件加载维持 `DEFERRED`（`ADR-0004`）。
2. **元数据与运行态完全隔离：** 进程级单例 `arcx_backend_manager_state` 仅维护有界缓存（`<= 512` 槽 / `<= 256 KiB`）、单飞调度队列与互斥/条件变量；对外部消费者**永不返回指向全局可变缓存的字符串指针**，只输出呼叫方独占并自行经 `arcx_capability_report_free()` 销毁的不可变 `arcx_capability_report *` 快照。
3. **两级锁与 Single-Flight：** `cache_mutex` + `platform/` 条件变量仅微秒级持锁读写缓存与调度 `in_flight`；同键并发只运行 1 次冷 L4 探针；所有 `ARCX_FMT_ZIP` 探针另受 `arcx_zip_tz_mutex` 严格串行保护；非 ZIP 探针可与 ZIP 探针并发不互卡。
4. **单 Context 与取消边界：** `arcx_context *` 仅归单一持有者线程顺序调用（跨线程唯一仍仅 `arcx_context_request_cancel()`）；协作式取消在锁/condvar 等待与多探针循环间隙生效，但**绝不宣称能强中断同步第三方库 CPU 运算**。

---

## 2. 四层能力探测矩阵（L1 – L4，含版本受限与诚实降级）

| 维度 | **L1（编译期特征检测）** | **L2（运行时库/版本/符号探测）** | **L3（版本受限的已验证规则表）** | **L4（五域预算隔离的纯内存 Micro-Probes）** |
|---|---|---|---|---|
| **输入** | CMake 依赖模式 (`SYSTEM`/`PORTABLE`)、`ARCHIVE_VERSION_NUMBER`、头文件宏 | `archive_version_number()`、`archive_version_details()`、全量原生 `archive_*_version()` | L2 版本号、原生库可用掩码、规则类型与适用版本区间 `[min_ver, max_verified]` | 探测目标 `(format_id, filter_id, operation, feature)`、内存样本/自定义流回调、`max_codec_memory_bytes` 准入上限 |
| **输出** | `compile_version_num`、编译开关基线 | 结构化 `arcx_runtime_fingerprint`、原生依赖存在/缺失掩码 | 策略/格式/版本实现级限制、`reason`、规范 `evidence_source` | 实证状态（`SUPPORTED`/`LIMITED`/`UNAVAILABLE`/`UNSUPPORTED`/`UNKNOWN`）、耗时（`us`）、证明类型标识 |
| **适用与降级规则** | 不可单独生成 `SUPPORTED`；缺头文件编入前即置 `enabled_in_build=0` | `archive_version_number()==0` -> 后端 `UNAVAILABLE`；任一 `archive_*_version()==NULL`（含 `OpenSSL`/`CNG` 缺失）-> 该过滤器/加密能力 **`UNAVAILABLE`** | `POLICY_INVARIANT`（如 `ZipCrypto WRITE=DISABLED`）跨版本恒生效；`LIBARCHIVE_IMPL` 规则严格限定在 **`[3008000, 3008011]`**，超界时优先采信可证 L4 探测，无法自证机制（如 XZ 解码内存限制）强制收敛为 **`UNKNOWN (LOW)`** | 须严格按 §3.3 逐特性证明标准执行；任一步骤返 `!= ARCHIVE_OK`（含 **`ARCHIVE_WARN`**）立即 `archive_*_free()`；L3 限制优先降级（如 `tar_ustar` / `zip stream_read` / `xz MT` 保持 `LIMITED`） |
| **`confidence`** | `LOW` | `MEDIUM`（仅证原生库符号加载存在） | `MEDIUM` / 对政策硬否决与 `[3.8.11]` 源码实证否定项为 `HIGH` | **`HIGH`**（仅当完全满足 §3.3 实证标准且无未覆盖假设时授予） |
| **`evidence_source` 格式** | `L1:compile_macro(v<num>)` | `L2:runtime_sym(<lib>=<ver>)` | `L3:rule(<rule_id>,ver<=3008011)` / `L3:policy(<id>)` | `L4:mem_probe(<fmt>+<flt>,<op>,<feat>,<proof_kind>,us=<t>)` |

---

## 3. L4 纯内存 Micro-Probes 规范：五域预算与逐特性证明标准

### 3.1 `ARCHIVE_WARN` 精确归因与绝对禁令
- **零调用禁止列表（静态符号审计 + 代码检查硬阻断）：** `archive_write_disk_*`、`archive_read_disk_*`、`archive_read_extract*`、`archive_read_support_format_all`、`archive_read_support_filter_all`、`*_by_name`、`*_by_ext`、`*_program`、`lrzip`、`grzip`、`setlocale`。
- **`ARCHIVE_WARN` 严格中止与分因归类：** 在任何 `support_*`、`add_filter_*`、`set_options` 返回 **`ARCHIVE_WARN` (`!= ARCHIVE_OK`)** 时，**禁止进入 `open`/`read`/`write`**，立即调用 `archive_*_free()` 清理句柄，同时按错误来源与 `archive_error_string()` 如实归因：
  - 若诱因为缺失原生库/外部回退提示（如模拟未链 `zlib`/`zstd` 注册或禁止过滤器测试）：记 `UNAVAILABLE`（`"External fallback blocked on ARCHIVE_WARN"`）；
  - 若诱因为选项部分不支持、已弃用提示或非外部进程警告：记 `UNSUPPORTED` 或 `LIMITED`（保留真实 `archive_error_string()`，**禁止一律假定或标注为“发生了外部进程回退”**）。

### 3.2 五域分离的 L4 内存预算与取消边界（修正 R0 矛盾）

彻底纠正 R0 将输出缓冲容量混作底层编解码器内存限制的错误：

| 内存域 | 精确职责与来源 | 预算 / 硬约束（`R1`） | 超限 / 不可控时处置（Fail-Closed） |
|---|---|---|---|
| **1. Probe Output Buffer** | ARCX 管理的探测内存接收缓冲（`write_open_memory` / 流收集槽） | 初始 **`64 KiB`**，单次硬上限 **`<= 1 MiB`** | 写满超出 `1 MiB` 立即中止探针并返回 `UNSUPPORTED` / `RESOURCE_LIMIT` |
| **2. Codec Internal Memory** | `liblzma` / `libzstd` / `zlib` / `libbz2` / `liblz4` / 解码器内部字典、窗口及工作线程堆（**注意 `P0-03` `xz -T4` 实测 RSS 约 `191 MiB`**！） | `MULTITHREAD` L4 探针强制**最小配置**（仅测 `threads=2` 且最低可用 preset `compression-level=1`）；禁止跑无意义高阶 `threads=4 level=9`！探测前必须核对 `ctx` `limits.max_codec_memory_bytes` 准入 | 若调用方 `max_codec_memory_bytes > 0` 小于编码器保守估算需求，或读路径属 `libarchive` 不可限算法（`xz`/`lzma` `UINT64_MAX`）：**跳过对应 L4 写/MT 探针**（MT 保留 **`UNKNOWN`**；`CODEC_MEMORY_LIMIT` 报 **`UNSUPPORTED`**） |
| **3. Backend Internal State** | `struct archive *`、`struct archive_entry *` 及过滤器实例结构体 | 每探针实例约 `16–128 KiB`，同步作用域结束前必释放 | `archive_*_free()` 保证 OOM / 失败零泄漏 |
| **4. Probe Cache Memory** | `Backend Manager` 进程级缓存表、指纹摘要与只读副本池 | 总槽位 **`<= 512`**，总堆占 **`<= 256 KiB`** | 触发硬上限停止扩张或按 LRU/周期清理非关键历史缓存 |
| **5. Total Probe Process Memory** | 整个探测期间进程 OS RSS 总增量（含 Codec 内部堆与库数据页） | 库内不以系统进程 `RLIMIT` 强杀自己；由域 1–4 组合门禁控制峰值 | 无法提供 OS 级强沙箱硬断时如实文档注明边界 |

- **协作式取消边界：** 在获取锁前、`probe_cond` 等待唤醒检查与多探针循环间隙响应 `arcx_context_is_cancelled(ctx)` -> 返回 `ARCX_STATUS_CANCELLED`（不将未完成项错记 `SUPPORTED`）；一旦进入 `archive_write_data()` / `archive_read_data_block()` 等同步第三方库 CPU 调用，**不可中途中止**，须待调用返回后立即截断退出。

### 3.3 L4 逐特性（Feature-by-Feature）真实验证标准与诚实 `UNKNOWN` 表

| 特性（`feature` / `operation`） | `SUPPORTED + HIGH` 必须满足的真实证明条件 | 降级 `LIMITED` 条件 | 何时无法通用微样本自证 / 必须保留 **`UNKNOWN` (`LOW`)** 或 **`UNSUPPORTED`/`DISABLED`** |
|---|---|---|---|
| **`CORE_OP`: `READ` / `WRITE`** | `WRITE`：白名单开关 + `16B` 样本 `"arcx-l4-probe\0\x01\x02"` 写入缓冲 `== ARCHIVE_OK` 且零 `ARCHIVE_WARN`；`READ`：**必须独立使用 `.rodata` 内置合法极简样本字节常量（或刚闭环生成的已知样本）调用 `archive_read_open_memory` 读回并逐字节相等** | 微样本通，但命中 L3 格式/结构上限（如 `tar_ustar` 100/155B 路径截断、`zip_zstd` 兼容说明） | 任一步 `!= ARCHIVE_OK` -> `UNSUPPORTED`（`UNAVAILABLE` 若 L2 缺底层库）；`SHALLOW` 尚未运行探针 -> **`UNKNOWN`** |
| **`CORE_OP`: `STREAM_READ` / `STREAM_WRITE`** | **`STREAM_READ` 严禁调用 `archive_read_open_memory()`！** 必须经自定义分块流 `archive_read_open()` 且 **`seek_cb = NULL`、`skip_cb = NULL`** 验证逐字节读回；`STREAM_WRITE` 必须走 `archive_write_open()` 自定义 `write_cb`（仅证明单条目非寻址接收，不替磁盘 `ENOSPC`/`EPIPE` 测试） | 能够非 seek 读完载荷，但流中前序头缺失精确信息（如 `zip` `stream_read` 下 `archive_entry_size_is_set()==0` 且不支持改写 CD/SFX -> **`LIMITED`**） | `seek_cb == NULL` 直接报 `ARCHIVE_FATAL` `"Seek error"`（如 `7zip` `stream_read`）-> **`UNSUPPORTED + HIGH`** |
| **`COMPRESSION_LEVEL`** | 显式 `archive_write_set_options` 传入目标最小/默认等级（如 `compression-level=3`）返回 `ARCHIVE_OK` 并完成 `16B` 写出读回；可选校验越界值被拒绝 | — | 若在未知高版本上选项拒绝或行为不明确且无实探 -> **`UNKNOWN`** |
| **`MULTITHREAD`** *(WRITE/STREAM_WRITE)* | 最小开销参数 `threads=2, level=1` 被 `archive_write_set_options` 返回 `ARCHIVE_OK` 并成功写入读回；**仅证明多线程 API 选项被接受且 MT 编码器初始化无错**，不声称在 16B 样本上已复测 OS 核加速比 | **`xz` `MULTITHREAD` 固定维持 `LIMITED + HIGH`**（`P0-03` 实证 `-T4` RSS 约 `191 MiB` `>2x` 内存倍率，且分块与 `-T1` 输出流不同） | `gzip`/`bzip2`/`lz4` 对 `threads=2` 报错 -> **`UNSUPPORTED + HIGH`**；若 caller `max_codec_memory_bytes` 低于安全准入而跳过 MT 探针 -> **`UNKNOWN`** |
| **`ENCRYPTION_READ` / `ENCRYPTION_WRITE`** | **`ENCRYPTION_READ` 不能只看 `next_header() == ARCHIVE_OK`！** (`P0-05` 证实在无/错密码时 `next_header()` 仍返 `ARCHIVE_OK`！) 必须用内置加密样本执行 `add_passphrase` + **`archive_read_data_block()` 解密逐字节匹配**，同时辅以错密码读必失败验证 | — | **策略禁写：** `ZipCrypto WRITE` 永久 **`DISABLED`**；`AES WRITE` 在 `0.1` 路线基线保守 **`DISABLED`**（L2 另报底层 OpenSSL/CNG 有无）；未链接 OpenSSL/CNG 时 `AES READ` 标 **`UNAVAILABLE`** |
| **`CODEC_MEMORY_LIMIT`** | 算法自身窗口协议天然有界 `<= 8 MiB`（`gzip`/`bzip2`/`lz4`）或经实时过限样本证明解码器拒绝超大窗口 | `zstd` 固定受默认 `128 MiB` (`WINDOWLOG=27`) 制约，无法用 `libarchive` 收紧下调 -> **`LIMITED + HIGH`** | `libarchive 3.8.11` 下 `archive_read_set_filter_option` 为空桩、`xz`/`lzma`/`lzip`/`7z`/`zipx` 内部无界 -> **`UNSUPPORTED + HIGH`**；若运行时版本 `> 3.8.11` 且未有实际超大字典拒止证明 -> **`UNKNOWN`** |
| **`RANDOM_ACCESS` / `SEEK_REQUIRED`** | `SEEK_REQUIRED` 由 `seek_cb=NULL` 对比可寻址读确认（如 `7z` `SEEK_REQUIRED=SUPPORTED/TRUE`）；`RANDOM_ACCESS` 仅在执行“两条目非顺序跳读校验”探针通过后赋予 `SUPPORTED` | — | `tar_*` 顺序格式架构恒为 `RANDOM_ACCESS = UNSUPPORTED`；`zip`/`7z` 在 `0.1` 若未启用双条目偏移跳转探针 -> **`UNKNOWN (LOW)`** |
| **`LARGE_FILE` (>4 GiB / ZIP64)** | *(无法通过低内存快速微样本真实构造并流式传输 >4 GiB 实体)* | — | **微样本无法可靠证明**：`0.1` `P1-03` 一律诚实保留为 **`UNKNOWN` (`confidence = LOW`)**（待 Phase 2 稀疏/大偏移专项校验） |
| **`SPARSE_FILES`** | 若容器（`tar_pax` / `tar_gnutar`）显式运行纯内存 `archive_entry_sparse_add_entry()` 写入与 `archive_entry_sparse_count() > 0` 读回校验 -> `SUPPORTED + HIGH` | — | `zip` 恒 `UNSUPPORTED`；未启用该内存稀疏头探针的格式/组合 -> **`UNKNOWN (LOW)`** |
| **`SYMLINK_METADATA` / `HARDLINK_METADATA`** | 仅在纯内存执行 `AE_IFLNK` (`symlink = "target"`) / 硬链接条目写入并读回校验链接字符串相等（**绝不碰磁盘**）时赋予 `SUPPORTED + HIGH`；注意：容器能记录链接元数据**不等于**允许在 `Security Layer` 解压落盘 | 容器对特定链接目标有长度截断（如 `tar_ustar` linkname 100B）-> **`LIMITED`** | 未运行纯内存链接往返探针的容器/组合 -> **`UNKNOWN (LOW)`** |

---

## 4. Phase 0 已知能力边界与 L3 版本范围表（`P1-03` 基线）

以下全部可追溯规则均显式绑定 **规则类型 (`rule_kind`)**、**适用范围 (`verified_range`)**、**优先级**与**超范围降级行为**。当运行期 `runtime_version_num > 3008011` 时：**`POLICY_INVARIANT` 恒强制有效**，**`LIBARCHIVE_IMPL` 规则不得假设问题仍存在也不得假设已被修复**——可由 L4 直接测出的（如 `7zip stream_read`）以 L4 为准，L4 无法自证的高风险项（如 `xz codec_memory_limit`）一律降为 **`UNKNOWN (LOW)`**！

| 格式 / 特性 | `op` / `feature` | `rule_kind` & 适用范围 | 预期状态 (`<=3.8.11`) | 可信度 | Phase 0 依据 & 降级/优先级说明 |
|---|---|---|---|---:|---|
| **`tar_ustar`** | `WRITE`/`STREAM_WRITE` (`CORE_OP`) | `FORMAT_ARCH`（格式固有，全版本） | **`LIMITED`** | `HIGH` | `P0-02`：USTAR 格式固有 100/155B 路径限制，超长报 `ARCHIVE_FAILED`；覆盖 L4 小样本 |
| **`tar_pax` (`pax_restricted`)** | `READ`/`WRITE`/`STREAM_READ`/`STREAM_WRITE` | `LIBARCHIVE_IMPL` `[3008000, 3008011]` | **`SUPPORTED`** | `HIGH` | `P0-02`/`P0-07`：271B 长路径与空文件实证通过；`0.1` 须防 `"C"` locale `update_pathname_utf8` |
| **`zip` (store/deflate)** | `READ`/`WRITE`/`STREAM_WRITE` | `LIBARCHIVE_IMPL` `[3008000, 3008011]` | **`SUPPORTED`** | `HIGH` | `P0-02`/`P0-07`：`0.1` 禁用多 Context 并发头部（`OPEN-02`）；不支持 `hdrcharset=BINARY` |
| **`zip`** | `STREAM_READ` (`CORE_OP`) | `LIBARCHIVE_IMPL` `[3008000, 3008011]` | **`LIMITED`** | `HIGH` | `P0-02`：Data Descriptor `size_is_set()==0`，不支持需 seek SFX / 原地修改 ZIP |
| **`zip_zstd`** | `WRITE`/`READ`/`STREAM_WRITE` | `LIBARCHIVE_IMPL` `[3008000, 3008011]` | **`SUPPORTED`** *(排除 `portable`)* | `HIGH` | `P0-02`/`P0-05`：L4 约 31ms（惰性+Single-Flight）；PK v6.3 不兼容 `unzip 6.00` |
| **`7zip`** | `READ`/`WRITE` (seekable) | `FORMAT_ARCH` / L4 `[3008000, 3008011]` | **`SUPPORTED`** | `HIGH` | `P0-02`：须可寻址流 |
| **`7zip`** | `STREAM_READ` (`CORE_OP`) | `LIBARCHIVE_IMPL` `[3008000, 3008011]` | **`UNSUPPORTED`** | `HIGH` | `P0-02`：非 seek `Seek error`；超 `3.8.11` 优先交由 L4 `seek_cb==NULL` 探针判定 |
| **`gzip` / `bzip2` / `lz4`** | 基础读写 / `MULTITHREAD` | `LIBARCHIVE_IMPL` `[3008000, 3008011]` | 基础 **`SUPPORTED`** / MT **`UNSUPPORTED`** | `HIGH` | `P0-03`/`P0-06`：`threads` 报 `Undefined option`；注意 `gzip` 读绕过 CRC32/ISIZE |
| **`zstd`** | 基础读写 / `MULTITHREAD` (`-T2`) | `LIBARCHIVE_IMPL` `[3008000, 3008011]` | **`SUPPORTED`** | `HIGH` | `P0-03`：`threads=2` API 接受（实测 2.41x 加速；L4 不复跑基准） |
| **`xz`** | `WRITE` (`-T1`) vs `MULTITHREAD` (`-T2`) | `LIBARCHIVE_IMPL` `[3008000, 3008011]` | 基础 **`SUPPORTED`** / **MT `LIMITED`** | `HIGH` | `P0-03`：`-T4` RSS 约 `191 MiB` (`>2x` 膨胀) 且 `lzma_stream_encoder_mt` 分块流异于 `-T1`，不得标为无限制 `SUPPORTED` |
| **`ZipCrypto`** | `ENCRYPTION_WRITE` | **`POLICY_INVARIANT`**（永久全版本） | **`DISABLED`** | `HIGH` | 已知明文漏洞，ARCX 安全策略最高优先级永久禁写 |
| **`AES` (`aes128`/`256`)** | `ENCRYPTION_WRITE` / `ENCRYPTION_READ` | 写 **`POLICY_INVARIANT`** (`0.1`)；读 L2 依赖 | 写 **`DISABLED`** / 读 **`SUPPORTED` 或 `UNAVAILABLE`** | `HIGH` | `0.1` 默认禁用加密写；**读仅当 L2 链接 OpenSSL/CNG 且 L4 `read_data_block` 通过才 `SUPPORTED`，无原生加密库必报 `UNAVAILABLE`** |
| **`codec_memory_limit`** | `xz`/`lzma`/`lzip`/`7z`/`zipx` (`READ`/`TEST`) | `LIBARCHIVE_IMPL` `[3008000, 3008011]` | **`UNSUPPORTED`** *(超 3.8.11 降 `UNKNOWN`)* | `HIGH` | `P0-03` 源码确认空桩与 `UINT64_MAX` (`archive_read_set_options.c:110`)；超 `3.8.11` 无超限拒绝探针时保守退回 `UNKNOWN` |
| **`codec_memory_limit`** | `zstd` (`READ`/`TEST`) | `LIBARCHIVE_IMPL` `[3008000, 3008011]` | **`LIMITED`** *(固定 `128 MiB`)* | `HIGH` | `P0-03`：`ZSTD_WINDOWLOG_LIMIT_DEFAULT=27` 不可通过 `libarchive` 下调 |
| **`codec_memory_limit`** | `gzip`/`bzip2`/`lz4` (`READ`/`TEST`) | `FORMAT_ARCH`（算法天然有界 `<=8 MiB`） | **`SUPPORTED`** | `HIGH` | `P0-03`：协议块/窗口固有硬边界 |
| **`LARGE_FILE` / 未测组合** | 所有未执行对应 L4 实证项 | — | **`UNKNOWN`** | `LOW` | 严禁越级晋升 `SUPPORTED` |

---

## 5. 并发隔离、结构化缓存指纹与 `OPEN-02` 控制

1. **细粒度两级锁（`cache_mutex` + `probe_cond` + `arcx_zip_tz_mutex`）：**
   - 详见架构文档 §4–5：热缓存毫秒/微秒读拷贝瞬间释放 `cache_mutex`；同键并发通过 Single-Flight 合并，等待者在 `probe_cond` 等待可立即响应 `ctx` 取消标志（返回 `ARCX_STATUS_CANCELLED`）；非 ZIP 探针无须等待 `arcx_zip_tz_mutex`。
   - `0.1` **维持 `OPEN-02`：严禁多 `arcx_context` 并发 ZIP 头部操作**，不引入任何 TSan suppression，不以 `tzset()` 声称已消除竞态。
2. **结构化缓存指纹字段（`arcx_runtime_fingerprint`）：**
   - `abi_magic` (`uint32_t`) + `probe_protocol_version` (`uint32_t`) + `dependency_mode` (`SYSTEM`/`PORTABLE`) + `compile_version_num` (`ARCHIVE_VERSION_NUMBER`) + `runtime_version_num` (`archive_version_number()`) + `details_siphash`（覆盖 `archive_version_details()` 及所有 `archive_*_version()` 原生子库串）+ `probe_epoch` (`uint64_t`)。
   - **升级/重载边界：** OS 加载器不会在同一存活进程无显式 `dlclose`/`dlopen` 时自动热替换已映射的 `.so`/`.dll`；跨进程升级天然新建进程堆缓存；同进程测试重载由 L2 比对与 `ARCX_CAP_PROBE_FORCE_REPROBE` 递增 `probe_epoch` 失效缓存；ELF Build-ID / PE TimeDateStamp 可作为 `doctor` 可选诊断字段扩展（`TO_VALIDATE`）。

---

## 6. 公共 C API 草案（`include/arcx/capability.h` — R1 收敛至 **8 个** 符号）

> **状态声明：** 本节**仅作 `P1-03-00-R1` 架构草案**，批准进入 `P1-03-01` 前**不得创建 `include/arcx/capability.h` 或改动现有的 30 个导出符号白名单**。`ARCX_API_FROZEN` 继续保持 **`0`**。

### 6.1 统一命名与 R1 收敛说明
1. **统一探针模式命名：** 全程统一仅用 **`arcx_cap_probe_mode` (`ARCX_CAP_PROBE_*`)**，彻底废除 `ARCX_CAP_QUERY_*`。
2. **`query.backend_id` 借用契约：** 为 `NULL`（全选后端）或调用期借用非空 NUL 结尾 ASCII 标识符串（`"libarchive"` 等；空串 `""` 或非 ASCII 串直接以 `ARCX_ERR_INVALID_ARGUMENT` 拒绝；函数返回后不再访问调用方指针）。
3. **彻底消除 `arcx_backend_get_info()` 悬空字符串：** 取消直接查可变全局状态的独立 `arcx_backend_get_count` / `get_info` 及冗余的 `get_runtime_fingerprint`，**将其合入调用方独占、生命周期只读不变的 `arcx_capability_report` 内**，并将 `runtime_fingerprint` 纳入 `arcx_backend_info`。所有返出字符串指针直接由 `report` 内只读内存池持有直至 `arcx_capability_report_free()`！
4. **ABI 增量精简（12 -> 8）：** 将 4 个分散 `*_name` 整合为单一类型化的 `arcx_capability_enum_name(kind, value)`，覆盖全 8 组枚举（含 `op`/`feature`/`status`/`probe_mode`），拟议增量从 **12 缩减为 8 个**（仍全标 **`PROPOSED_NOT_IN_WHITELIST`**）。

### 6.2 无冲突枚举定义与 C11/C++17 编译期冲突证明

```c
/* 统一约定：0 专作查询通配符 ANY；1 专作具体 NONE/CORE_OP/READ；2..999 现行；1000..1999 预留；0x7FFFFFFF 无效哨兵 */
typedef enum arcx_format_id {
    ARCX_FMT_ANY = 0,               /* ONLY valid in arcx_capability_query filter */
    ARCX_FMT_NONE = 1,              /* Raw compressed stream (--stream), never wildcard */
    ARCX_FMT_TAR_USTAR = 2,
    ARCX_FMT_TAR_PAX_RESTRICTED = 3,
    ARCX_FMT_TAR_PAX = 4,
    ARCX_FMT_TAR_GNUTAR = 5,
    ARCX_FMT_ZIP = 6,
    ARCX_FMT_7ZIP = 7,
    ARCX_FMT_EXT_BASE = 1000,       /* Reserved range [1000..1999] for Phase 2+ */
    ARCX_FMT_INVALID = 0x7FFFFFFF
} arcx_format_id;

typedef enum arcx_filter_id {
    ARCX_FLT_ANY = 0,               /* ONLY valid in arcx_capability_query filter */
    ARCX_FLT_NONE = 1,              /* No outer filter / container native compression */
    ARCX_FLT_GZIP = 2,
    ARCX_FLT_ZSTD = 3,
    ARCX_FLT_XZ = 4,
    ARCX_FLT_LZMA = 5,
    ARCX_FLT_BZIP2 = 6,
    ARCX_FLT_LZ4 = 7,
    ARCX_FLT_ZIPCRYPT = 8,
    ARCX_FLT_AES128 = 9,
    ARCX_FLT_AES256 = 10,
    ARCX_FLT_EXT_BASE = 1000,
    ARCX_FLT_INVALID = 0x7FFFFFFF
} arcx_filter_id;

typedef enum arcx_cap_operation {
    ARCX_CAP_OP_ANY = 0,
    ARCX_CAP_OP_READ = 1,
    ARCX_CAP_OP_WRITE = 2,
    ARCX_CAP_OP_LIST = 3,
    ARCX_CAP_OP_TEST = 4,
    ARCX_CAP_OP_STREAM_READ = 5,
    ARCX_CAP_OP_STREAM_WRITE = 6,
    ARCX_CAP_OP_INVALID = 0x7FFFFFFF
} arcx_cap_operation;

typedef enum arcx_cap_feature {
    ARCX_CAP_FEAT_ANY = 0,
    ARCX_CAP_FEAT_CORE_OP = 1,
    ARCX_CAP_FEAT_COMPRESSION_LEVEL = 2,
    ARCX_CAP_FEAT_MULTITHREAD = 3,
    ARCX_CAP_FEAT_ENCRYPTION_READ = 4,
    ARCX_CAP_FEAT_ENCRYPTION_WRITE = 5,
    ARCX_CAP_FEAT_ENCRYPTION_METADATA = 6,
    ARCX_CAP_FEAT_SOLID_ARCHIVE = 7,
    ARCX_CAP_FEAT_UNICODE_NAMES = 8,
    ARCX_CAP_FEAT_LARGE_FILE = 9,
    ARCX_CAP_FEAT_SPARSE_FILES = 10,
    ARCX_CAP_FEAT_SYMLINK_METADATA = 11,
    ARCX_CAP_FEAT_HARDLINK_METADATA = 12,
    ARCX_CAP_FEAT_SEEK_REQUIRED = 13,
    ARCX_CAP_FEAT_RANDOM_ACCESS = 14,
    ARCX_CAP_FEAT_CODEC_MEMORY_LIMIT = 15,
    ARCX_CAP_FEAT_EXT_BASE = 1000,
    ARCX_CAP_FEAT_INVALID = 0x7FFFFFFF
} arcx_cap_feature;

typedef enum arcx_cap_state {
    ARCX_CAP_STATE_UNKNOWN = 0,     /* Zero-init safe fail-closed default */
    ARCX_CAP_STATE_SUPPORTED = 1,
    ARCX_CAP_STATE_LIMITED = 2,
    ARCX_CAP_STATE_UNSUPPORTED = 3,
    ARCX_CAP_STATE_DISABLED = 4,
    ARCX_CAP_STATE_UNAVAILABLE = 5
} arcx_cap_state;

typedef enum arcx_cap_confidence {
    ARCX_CAP_CONF_NONE = 0,
    ARCX_CAP_CONF_LOW = 1,
    ARCX_CAP_CONF_MEDIUM = 2,
    ARCX_CAP_CONF_HIGH = 3
} arcx_cap_confidence;

typedef enum arcx_cap_probe_mode {
    ARCX_CAP_PROBE_UNSPECIFIED = 0, /* Rejected unless query initialized */
    ARCX_CAP_PROBE_SHALLOW = 1,     /* Cached + L1-L3 only; cold items -> UNKNOWN */
    ARCX_CAP_PROBE_LAZY = 2,        /* Default: hit cache, probe missing items on-demand */
    ARCX_CAP_PROBE_FULL = 3,        /* Probe all requested combinations without wiping unchanged matches */
    ARCX_CAP_PROBE_FORCE_REPROBE = 4 /* Bump probe_epoch, invalidate cache & reprobe */
} arcx_cap_probe_mode;

typedef enum arcx_backend_status {
    ARCX_BACKEND_STATUS_UNAVAILABLE = 0,
    ARCX_BACKEND_STATUS_READY = 1,
    ARCX_BACKEND_STATUS_DEFERRED = 2
} arcx_backend_status;

typedef enum arcx_cap_enum_kind {
    ARCX_CAP_ENUM_FORMAT = 1,
    ARCX_CAP_ENUM_FILTER = 2,
    ARCX_CAP_ENUM_OPERATION = 3,
    ARCX_CAP_ENUM_FEATURE = 4,
    ARCX_CAP_ENUM_STATE = 5,
    ARCX_CAP_ENUM_CONFIDENCE = 6,
    ARCX_CAP_ENUM_PROBE_MODE = 7,
    ARCX_CAP_ENUM_BACKEND_STATUS = 8
} arcx_cap_enum_kind;

/* C11 & C++17 编译期零冲突断言示例（将在 P1-03 单元测试及头文件中生效） */
#if defined(__cplusplus)
#define ARCX_STATIC_ASSERT(cond, msg) static_assert(cond, msg)
#else
#define ARCX_STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)
#endif

ARCX_STATIC_ASSERT((int)ARCX_FMT_ANY == 0, "ARCX_FMT_ANY must be 0");
ARCX_STATIC_ASSERT((int)ARCX_FMT_NONE == 1, "ARCX_FMT_NONE must be 1");
ARCX_STATIC_ASSERT((int)ARCX_FMT_NONE != (int)ARCX_FMT_ANY, "NONE and ANY must never collide");
ARCX_STATIC_ASSERT((int)ARCX_FLT_ANY == 0 && (int)ARCX_FLT_NONE == 1, "Filter ANY(0)/NONE(1) distinct");
ARCX_STATIC_ASSERT((int)ARCX_CAP_OP_ANY == 0 && (int)ARCX_CAP_OP_READ == 1, "Op ANY(0)/READ(1) distinct");
ARCX_STATIC_ASSERT((int)ARCX_CAP_FEAT_ANY == 0 && (int)ARCX_CAP_FEAT_CORE_OP == 1, "Feat ANY(0)/CORE(1) distinct");
ARCX_STATIC_ASSERT((int)ARCX_CAP_STATE_UNKNOWN == 0, "Zero-init cap state fails closed to UNKNOWN");
```

### 6.3 结构体定义与收敛后的 **8 个** 拟议公开导出符号

```c
typedef struct arcx_capability_query {
    uint32_t struct_size;
    uint32_t version;
    uint32_t flags;                 /* must be 0 in 0.1 */
    arcx_cap_probe_mode mode;       /* ARCX_CAP_PROBE_LAZY default via query_init */
    const char *backend_id;         /* NULL = all backends; borrowed ASCII only */
    arcx_format_id format_id;       /* ARCX_FMT_ANY = 0 for all */
    arcx_filter_id filter_id;       /* ARCX_FLT_ANY = 0 for all */
    arcx_cap_operation operation;   /* ARCX_CAP_OP_ANY = 0 for all */
    arcx_cap_feature feature;       /* ARCX_CAP_FEAT_ANY = 0 for all */
    uint8_t reserved[8];            /* must be zero */
} arcx_capability_query;

typedef struct arcx_backend_info {
    uint32_t struct_size;
    uint32_t version;
    const char *backend_id;          /* Owned by immutable report snapshot */
    const char *display_name;        /* Owned by immutable report snapshot */
    const char *compile_version;     /* Owned by immutable report snapshot */
    const char *runtime_version;     /* Owned by immutable report snapshot */
    const char *runtime_fingerprint; /* Owned by immutable report snapshot */
    arcx_backend_status status;
    uint8_t is_builtin;
    uint8_t reserved[3];
} arcx_backend_info;

typedef struct arcx_capability_entry {
    uint32_t struct_size;
    uint32_t version;
    const char *backend_id;          /* Owned by immutable report snapshot */
    arcx_format_id format_id;
    arcx_filter_id filter_id;
    arcx_cap_operation operation;
    arcx_cap_feature feature;
    arcx_cap_state state;
    arcx_cap_confidence confidence;
    const char *evidence_source;     /* Owned by immutable report snapshot */
    const char *reason;              /* Owned by immutable report snapshot */
} arcx_capability_entry;

typedef struct arcx_capability_report arcx_capability_report; /* Opaque */
```

| # | 拟新增公开符号（共 **8** 个，`PROPOSED_NOT_IN_WHITELIST`） | 用途与生命周期契约 |
|---|---|---|
| 1 | `arcx_capability_query_init` | 清零并设置 `struct_size`/`version`/`ARCX_CAP_PROBE_LAZY` 默认查询参数 |
| 2 | `arcx_capability_query_run` | 在单一拥有者 `arcx_context *` 下执行缓存/探测查询，输出呼叫方独占的 `arcx_capability_report **` |
| 3 | `arcx_capability_report_free` | 释放不透明报告及其只读字符串池（`NULL`-safe；禁调用 `stdlib free()`） |
| 4 | `arcx_capability_report_get_backend_count` | 返回快照中静态注册后端条目数（`O(1)` 只读） |
| 5 | `arcx_capability_report_get_backend_info` | 按索引写入调用方版本化 `arcx_backend_info *`；内含 `runtime_version`/`runtime_fingerprint` 等指针生命周期严格绑定 `report`，零全局悬空风险 |
| 6 | `arcx_capability_report_get_entry_count` | 返回快照中能力条目总数（`O(1)` 只读） |
| 7 | `arcx_capability_report_get_entry` | 按索引写入调用方版本化 `arcx_capability_entry *`；内含字符串生命周期绑定 `report` |
| 8 | `arcx_capability_enum_name` | 统一将全 8 组能力枚举映射为静态 `.rodata` 只读 ASCII 标识（永不返 `NULL`） |

---

## 7. 八项特别问题工程分析（R1 修订要点）

1. **`archive_*_version()` 与真实能力边界：** 仅证动态库符号加载存在（L2 `MEDIUM`），不证未裁剪格式、选项生效及跨版本修复，不能替代 §3.3 的实证 L4。
2. **L4 微样本不可穷尽证明边界：** 已明确逐特性区分（`LARGE_FILE` 恒 `UNKNOWN`、`MULTITHREAD` 仅证 API 接受、`xz MT` 维持 `LIMITED`、`STREAM_READ` 强制 `seek_cb=NULL` 禁止 `open_memory` 替代、`ENCRYPTION_READ` 必测 `data_block()` + 错密拒绝）。
3. **`ARCHIVE_WARN` 分因处置与零外部回退：** 任一 `ARCHIVE_WARN` 立即 `archive_*_free()`，但报告原因严格按诱因区分外部回退 blocked vs 选项不支持，不误导诊断。
4. **避免重复冷启动慢探针：** `arcx_context_create()` 零预跑；使用细粒度 `cache_mutex` + `in_flight` Single-Flight 合并，确保多并发线程同时冷查 `zip_zstd` 全局只执行 `1` 次；`ARCX_CAP_PROBE_SHALLOW` 提供无慢探针只读查看。
5. **动态库升级与同进程重载缓存失效：** OS 加载器不热换已映射 `.so`/`.dll`；跨进程升级天然清零重建，同进程 `dlclose`/`dlopen` 测试由完整结构化 `arcx_runtime_fingerprint`（覆盖版本号、`archive_version_details()` 及全 `archive_*_version()` 与 `dependency_mode`）+ `ARCX_CAP_PROBE_FORCE_REPROBE` 递增 `probe_epoch` 失效。
6. **Backend Manager vs Policy Engine：** 严格单向 `Policy Engine -> Backend Manager`（只读快照）；`DISABLED`/`UNAVAILABLE`/`UNSUPPORTED`/`UNKNOWN` 一律禁入自动执行计划。
7. **未冻结状态下精简 ABI 增量：** 从 12 符号收敛至 **8 个**，全部归属 `PROPOSED_NOT_IN_WHITELIST`，批准入白名单后依然维持精确符号集合与 `ARCX_API_FROZEN == 0`。
8. **`OPEN-02` 隔离：** `0.1` 保持多 `arcx_context` 并发 ZIP 头部操作 **UNSUPPORTED**；仅 Backend Manager 内建 `arcx_zip_tz_mutex` 单独串行保护 L4 ZIP 探针（不卡住非 ZIP 探针），`0.2+` 并发槽位维持 `TO_VALIDATE`。

---

## 8. 依赖工程可行性审查及未决事项汇总（`OPEN-P103-01` & `OPEN-P103-02`）

关于 `libarchive 3.8.11`（`.tar.xz` `SHA-256 a3dc0872...`）、Linux `SYSTEM`/`PORTABLE` 与 Windows MSVC/Clang `PORTABLE`（`SYSTEM = UNSUPPORTED`）、`zlib`/`zstd`/`xz`/`lz4`/`bzip2`/`ENABLE_OPENSSL=OFF` + `ENABLE_CNG=ON`、`LIBARCHIVE_STATIC` 隐藏导出、许可证归档与 SPDX SBOM 细则，完整可行性论证已独立形成：
- **[`tests/phase1/p1_03_design/DEPENDENCY_FEASIBILITY.md`](tests/phase1/p1_03_design/DEPENDENCY_FEASIBILITY.md)**

1. **继承自 Phase 0 / CI 的开放项（原样保留）：**
   - `OPEN-01` (`PARTIAL`)：Linux 验证机缺 `en_US.UTF-8` locale。
   - `OPEN-02` (`PARTIAL` / `TO_VALIDATE`)：`libarchive 3.8.11` ZIP `mktime`/`localtime_r` `libc` TSan 竞态。
   - `OPEN-03` (`DEFERRED`)：macOS `APFS` 与 `.dylib` 实机验证延期。
   - `OPEN-04` (`NOT_TESTED` / `PLANNED`)：`ARCX` 命名合规与正式安全响应渠道未建。
   - `OPEN-CI-01`：Windows CI 外部 `LLVM-$ver-win64.exe` 安装包缺乏官方 SHA-256 校验。
2. **P1-03 待编码验证与关闭项（`TO_VALIDATE`）：**
   - **`OPEN-P103-01`（依赖清单收敛完成 — 待 `P1-03-01` 锁定小库哈希并实跑）：** 传递压缩包精确小版本 SHA-256 与离线制备脚本落地，Windows CNG 与 ZIP AES 实测判定（缺库一律报 `UNAVAILABLE`）。
   - **`OPEN-P103-02`（架构方案完成 — 待 `P1-03-01` 双工具链实跑）：** Windows MSVC + LLVM Clang 分编译器隔离静态前缀（`/MD` 一致性 + PE `lib` 零导出泄漏）CI 实跑。
   - **`OPEN-P103-03` (`TO_VALIDATE`)：** L4 微型探针在冷启动与 `ARCX_CAP_PROBE_FULL` 下的真实耗时基准。
   - **`OPEN-P103-04` (`TO_VALIDATE`)：** 并发 `arcx_capability_query_run()`（含冷 `zip_zstd` Single-Flight + `arcx_zip_tz_mutex` + lock-wait 取消）在零 TSan suppression 下 `0` 告警验证。
   - **`OPEN-P103-05` (`TO_VALIDATE`)：** 运行时动态库版本号/指纹变化注入与 `FORCE_REPROBE` 失效验证。

---

> **最终结论：**
> **`P1-03-00-R1 DESIGN REVIEW REQUIRED`**
> 所有 8 项设计与代码审查问题（枚举冲突、5 域内存预算、逐特性 L4 证明表与诚实 `UNKNOWN`、两级锁/Single-Flight/取消边界、版本受限 L3、结构化指纹、统一命名与 8 符号收敛消歧悬空指针、测试矩阵真实化与 `OPEN-P103-01`/`02` 依赖可行性）已完整修订并归档于 [`DECISION_LOG.md`](tests/phase1/p1_03_design/DECISION_LOG.md) 与 [`DEPENDENCY_FEASIBILITY.md`](tests/phase1/p1_03_design/DEPENDENCY_FEASIBILITY.md)。等待独立审查批准后，再授权进入 **`P1-03-01`** 实施。
