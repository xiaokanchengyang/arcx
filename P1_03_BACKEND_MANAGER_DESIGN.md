# ARCX `P1-03-00` Backend Manager 设计审查交付包

- **文档状态：** **`P1-03-00 DESIGN REVIEW REQUIRED`**（仅设计阶段，**未生成任何 `src/libarcx/backend/`、`src/libarcx/capability/` 或 `include/arcx/capability.h` 代码**）
- **仓库：** `https://github.com/xiaokanchengyang/arcx`
- **当前开发基线：** 分支 `phase1-p1-02b-path-engine`，Commit `08fdff4ece5c9918d0c3441a9fb95fb0bf6e51ee`（代码基线 `f87a0c4`，Run `48932776888` & Run `48933248657` 四平台全绿，`P1-02B` `ACCEPTED / PASS`，[`P1_02B_COMPLETION_REPORT.md`](P1_02B_COMPLETION_REPORT.md)）
- **公共 C API 状态：** **`ARCX_API_FROZEN == 0`**，当前保持 **30/30** 精确公开导出符号不变
- **设计依据：** [`CAPABILITY_MODEL.md`](docs/02-engine/CAPABILITY_MODEL.md)、[`BACKEND_SYSTEM.md`](docs/02-engine/BACKEND_SYSTEM.md)、[`ADR-0002`](docs/decisions/ADR-0002-archive-backend.md)、[`ADR-0004`](docs/decisions/ADR-0004-plugin-system.md)、[`ADR-0006`](docs/decisions/ADR-0006-libarchive-boundary.md)、[`RESOURCE_AND_CONCURRENCY.md`](docs/03-security/RESOURCE_AND_CONCURRENCY.md)、[`PHASE1_IMPLEMENTATION_PLAN.md`](PHASE1_IMPLEMENTATION_PLAN.md)、[`PHASE0_OPEN_ISSUES.md`](PHASE0_OPEN_ISSUES.md)

---

## 1. Backend Manager 总体设计概要

详细架构、模块依赖 Mermaid 图、状态机生命周期图及四层探测时序图见：
- [`docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md`](docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md)
- [`docs/decisions/ADR-0012-backend-manager.md`](docs/decisions/ADR-0012-backend-manager.md)

核心设计原则：
1. **静态注册表（Static Registry）：** `static const arcx_backend_descriptor * const k_static_backends[]`，首版仅包含：
   - `"libarchive"`（内置流编解码后端候选，`kind = ARCX_BACKEND_KIND_NATIVE_LIB`）
   - `"external_process"`（`DEFERRED` 占位，`enabled_in_build = 0`, `is_deferred = 1`, `vtable = NULL`）
   动态插件加载保持 `DEFERRED`（`ADR-0004`）。
2. **元数据与运行态严格隔离：** `const` 静态描述符永不修改；运行态信息（L2 实际动态库版本号、详情文本、依赖库就位状态、L4 缓存和 `platform/` 互斥锁）归属进程级单例 `arcx_backend_manager_state`。
3. **初始化与销毁生命周期：** `arcx_backend_manager_init()` 幂等一次性引导静态槽位与互斥锁（不急切执行 `zip_zstd` 等昂贵 L4 探针）；失败时保持干净回滚并允许重试；受控销毁（进程退出清理或内部测试重置）释放所有缓存条目与同步原语，绝不在热路径中泄漏探测句柄。
4. **单 Context 与全局探测并发边界：** `arcx_context` 继续恪守单线程顺序使用（唯一跨线程接口仍仅 `arcx_context_request_cancel()`）；全局能力缓存写入与 L4 微型探针通过 `platform/` 互斥锁串行执行，每次返回调用方深拷贝的不可变不透明快照 `arcx_capability_report *`（由调用方独占并通过 `arcx_capability_report_free()` 释放）。

---

## 2. 四层能力探测矩阵（L1 – L4）

| 维度 | **L1（编译期特征检测）** | **L2（运行时库/版本/符号探测）** | **L3（已验证规则推导表）** | **L4（纯内存 Micro-Probes）** |
|---|---|---|---|---|
| **输入** | CMake 依赖模式 (`SYSTEM`/`PORTABLE`)、`ARCHIVE_VERSION_NUMBER`、头文件符号宏 | `archive_version_number()`、`archive_version_details()`、`archive_*_version()` 运行时符号 | L2 版本号、已链接原生压缩/加密库存在性、Phase 0 源码/实测规则表 | 探测目标 `(format_id, filter_id, operation, feature)`、内存沙箱缓冲区、可选选项串 |
| **输出** | `compile_version_num`、编译期可选开关基线 | `runtime_version_num`、库详情文本、原生依赖可用/缺失掩码 | 先验限制标签（如 `LIMITED`/`UNSUPPORTED`/`DISABLED`）、不可绕过约束原因 | 真实状态（`SUPPORTED`/`LIMITED`/`UNAVAILABLE`/`UNSUPPORTED`）、耗时（`us`）、`evidence_source` |
| **检测条件** | 编译/配置阶段执行一次 | 管理器启动或检测到动态库指纹变更时运行 | L2 已获取合法版本号与依附库情况 | 缓存未命中且查询模式允许 L4（非 `SHALLOW_ONLY`），且受策略允许（非 `DISABLED`） |
| **可证明能力** | 编译头文件版本基线与特性宏存在 | **运行期实际加载的动态库确实存在并链接了目标底层算法库**（阻断把 `*_program()` 算成原生可用） | 已知设计缺失（如 `7zip` `stream_read=UNSUPPORTED`、`tar_ustar write=LIMITED`、`libarchive` 对 XZ/LZMA 无解码内存上限）与策略禁用（`ZipCrypto write=DISABLED`） | **真实组合编解码路径可用性**：如 `tar_pax + zstd + threads=2`、`zip + aes256`、`zip + zstd` 是否无 `ARCHIVE_WARN` 且可正常读写样本字节 |
| **不可证明边界** | 不能证明运行期 `.so`/`.dll` 一致（`SYSTEM` 模式可能漂移），不能证明组合选项生效 | 不能证明特定组合编码器未在发行版构建时被裁剪、或 `set_options` 选项真实生效 | **不能独立背书具体编码器组合为 `SUPPORTED`**；未经 L4 实证的候选选项最高标 `UNKNOWN` | 不能代替目标文件系统路径冲突（归 `P1-02B`）或大型归档性能压测（只证明逻辑与内存编码路径成立） |
| **失败语义** | 缺少头文件或版本不兼容直接阻断编译或置 `enabled_in_build=0` | `archive_version_number()==0` 或关键入口缺失 -> 后端标 `UNAVAILABLE`；单个 `archive_*_version()==NULL` -> 该过滤器标 `UNAVAILABLE` | 命中 L3 硬限制（如 `7zip` `stream_read`、`ZipCrypto` write）直接强制标注，跳过 L4 | 任一步骤返回 `!= ARCHIVE_OK`（包括 **`ARCHIVE_WARN`**、`ARCHIVE_FAILED`、`ARCHIVE_FATAL`）立即清理句柄并降级 |
| **状态降级规则** | 未独立生成 `SUPPORTED`；若未过 L2–L4 最高 `UNKNOWN` | `*_version()==NULL` 直接 `UNAVAILABLE`；若仅有 L2 无 L4，正交操作只允许 `UNKNOWN` | L3 否定/限制（`DISABLED`/`UNSUPPORTED`/`LIMITED`）**强覆盖**：即使 L4 能写入，如 `tar_ustar` / `zip_streamable` / `zstd codec_mem` 仍维持 `LIMITED` | L4 返回 `ARCHIVE_OK` 且无 L3 降级约束 -> `SUPPORTED`；L4 返回 `ARCHIVE_OK` 但有 L3 限制 -> `LIMITED`；L4 返 `ARCHIVE_WARN` / 错误 -> `UNAVAILABLE` 或 `UNSUPPORTED` |
| **`confidence`** | `LOW` | `MEDIUM`（针对“库是否存在/版本几何”） | `MEDIUM`（仅对 L3 已知硬否定约束为 `HIGH`） | **`HIGH`**（唯一可赋予 `SUPPORTED` + `HIGH` 组合的证据层） |
| **`evidence_source` 格式** | `L1:compile_macro(v<num>)` | `L2:runtime_sym(<lib>=<ver>)` | `L3:verified_rule(<rule_id>)` | `L4:in_memory_probe(<format>+<filter>,<op>,us=<elapsed>)` |

---

## 3. L4 纯内存 Micro-Probes 详细规范

### 3.1 样本与执行流规范
1. **写探针（`WRITE` / `STREAM_WRITE` / `MULTITHREAD` / `COMPRESSION_LEVEL` / `ENCRYPTION_WRITE`）：**
   - 分配进程私有内存输出槽（固定 `size_t cap = 64 KiB`，硬上限 `<= 1 MiB`）；
   - 调用 `archive_write_new()`；
   - 通过白名单 `switch` **显式**调用单一目标格式与单一目标过滤器（例如 `archive_write_set_format_pax_restricted(a)` + `archive_write_add_filter_zstd(a)`）；
   - 若探针携带选项（如 `threads=2`、`compression-level=3`、`encryption=aes256`），调用 `archive_write_set_options(a, opt)` 并严格检验返回值 `== ARCHIVE_OK`（**任何非 `ARCHIVE_OK`，含 `ARCHIVE_WARN`，视为失败并立即终止**）；
   - 通过 `archive_write_open_memory(a, mem_buf, cap, &used_len)` 打开内存接收器（不碰磁盘）；
   - 构造仅含 1 条极小相对路径条目 `"probe/sample.bin"`（`size = 16`, payload `"arcx-l4-probe\0\x01\x02"`）写入 `header` + `data` + `archive_write_close(a)` + `archive_write_free(a)`；
   - 若同时需验证读对称（如读探针样本复用或读探测），紧接着使用内存缓冲区调用 `archive_read_new()` + 白名单格式/过滤器 + `archive_read_open_memory()` 读取并逐字节比对 `"arcx-l4-probe\0\x01\x02"`，最后 `archive_read_free()`。
2. **读探针（`READ` / `STREAM_READ` / `TEST` / `ENCRYPTION_READ`）：**
   - 对已知最小内存归档字节常量（编译期内置合法微型样本，如 64–512 B 极简 PAX/ZIP/7z 样本，或由刚生成的内存样本闭环验证），使用 `archive_read_open_memory()` 验证；
   - 对于 `stream_read`（例如 `zip` Data Descriptor vs `7zip`）：使用自定义不可寻址（`seek_cb = NULL`）内存流回调 `open/read/close` 验证非 seek 读取能力，实证 `7zip` 报 `Seek error` -> `UNSUPPORTED`、`zip` Data Descriptor 条目头无事前体积 -> `LIMITED`。
3. **`ARCHIVE_WARN` 与外部回退阻断：**
   - 在任何 `support_*`、`add_filter_*`、`set_options` 返回 **`ARCHIVE_WARN`** 时：**禁止继续写/读**，必须立即调用 `archive_*_free()`，记入安全诊断 `reason` 并降级为 `UNAVAILABLE` / `UNSUPPORTED`。
   - **绝对禁止列表（链接审计 + 代码门禁强制零出现）：** `archive_write_disk_*`、`archive_read_disk_*`、`archive_read_extract*`、`archive_read_support_format_all`、`archive_read_support_filter_all`、`*_by_name`、`*_by_ext`、`*_program`、`lrzip`、`grzip`。
4. **内存与时间预算：**
   - 单次 L4 探针工作内存：`<= 1 MiB`（计入或独立受控于安全默认沙箱阈值，避免 OOM 污染过程）；
   - 单次探针墙钟预期：常规 `< 2 ms`，`zip_zstd` 约 `31 ms`（实测基线）；设单探针诊断告警阈值 `50 ms`（若进程内 `max_elapsed_ms` 取消或超时先触发，及时中断并返回 `ARCX_STATUS_CANCELLED` / 保留未完成项为 `UNKNOWN`）。
5. **惰性（Lazy On-Demand）与缓存设计：**
   - **基础项 vs 昂贵项分类：**
     - 基础容器与轻过滤（`tar_pax`、`zip_deflate`、`gzip`、`bzip2`、`lz4`、`7zip` L2/L3）可在 `ARCX_CAP_QUERY_ALL` 或按格式初次查询时探测一次并长期缓存；
     - **高耗时项（如 `zip_zstd` ~31 ms、`xz threads=4` 高内存编码、`zip aes256`）禁止在 `arcx_context_create()` 时盲目预跑**，必须仅在查询显式请求对应组合（或 `ARCX_CAP_PROBE_FULL` 完整自检如 `arcx doctor`/`formats --capabilities`）时按需触发并缓存。
   - **缓存键与失效：** 键含 `(abi_version, archive_version_number(), runtime_details_hash, probe_epoch)`；支持 `ARCX_CAP_QUERY_SHALLOW`（仅查已缓存 + L1–L3，未测标 `UNKNOWN`）、`ARCX_CAP_QUERY_LAZY`（命中缓存返回，未命中运行 L4 并入库）与 `ARCX_CAP_QUERY_FORCE_REPROBE`（递增 `probe_epoch` 清除缓存并实时复测）。

---

## 4. Phase 0 已知能力边界映射表（`P1-03` 初始 L3 基线与预期结论）

所有条目均严格追溯 Phase 0 真实验证日志与 `libarchive 3.8.11` 源码审计，禁止虚构 `SUPPORTED`：

| 格式 / 特性 | `operation` / `feature` | 预期状态 | 可信度（经 L4 后） | Phase 0 证据与硬约束原因（`reason`） |
|---|---|---|---:|---|
| **`tar_ustar`** | `write` / `stream_write` (`CORE_OP`) | **`LIMITED`** | `HIGH` | `P0-02`：路径/链接名受经典 USTAR 100/155B 上限制约，超长报 `ARCHIVE_FAILED`，不可作默认写入容器 |
| **`tar_pax` (`pax_restricted`)** | `read` / `write` / `stream_read` / `stream_write` | **`SUPPORTED`** | `HIGH` | `P0-02`, `P0-07`：支持 271B 长路径与空文件；写入须避开 `"C"` locale 下 `update_pathname_utf8`（走只读 `CODESET` + `hdrcharset` 守卫） |
| **`zip` (store / deflate)** | `read` / `write` / `stream_write` | **`SUPPORTED`** | `HIGH` | `P0-02`, `P0-07`：`OPEN-02` 约定 `0.1` 严禁多 Context 并发 ZIP 头部；不支持 `hdrcharset=BINARY`（`opt=-30`） |
| **`zip`** | `stream_read` (`CORE_OP`) | **`LIMITED`** | `HIGH` | `P0-02`：Data Descriptor 下局部头 `size_is_set()==0`，且不支持 seek-required / 原地修改 / SFX ZIP |
| **`zip_zstd`** | `write` / `read` / `stream_write` | **`SUPPORTED`** *(受 `stream_read=LIMITED` & `portable` 策略排除)* | `HIGH` | `P0-02`, `P0-05`：L4 探针耗时 ~31 ms（必须惰性缓存）；`PK compat v6.3` 不兼容传统 `unzip 6.00`，禁止作为 `portable` 预设 |
| **`7zip`** | `read` / `write` (seekable) | **`SUPPORTED`** | `HIGH` | `P0-02`：须可寻址流（`SEEK_REQUIRED`） |
| **`7zip`** | `stream_read` (`CORE_OP`) | **`UNSUPPORTED`** | `HIGH` | `P0-02`：`libarchive 3.8.11` 非 seek 读取 7z 直接报 `Seek error` |
| **`gzip`** | `read` / `write` / `stream_read` / `stream_write` | **`SUPPORTED`** *(受 `threads=UNSUPPORTED` 约束)* | `HIGH` | `P0-03`, `P0-06`：`threads` 报错 `Undefined option`；注意 `libarchive` gzip 解码跳过 CRC32/ISIZE（`archive_read_support_filter_gzip.c:365,426`），严格校验须走 ARCX `zlib(15+16)` 旁路 |
| **`zstd`** | `read` / `write` / `stream_read` / `stream_write` / `multithread` | **`SUPPORTED`** | `HIGH` | `P0-03`：`threads=1/2/4` 实测有效；需串联多核窗口总内存乘数预算 |
| **`xz`** | `read` / `write` / `stream_read` / `stream_write` / `multithread` | **`SUPPORTED`** | `HIGH` | `P0-03`：`threads!=1` 切换为 `lzma_stream_encoder_mt()`，`-T4` RSS 约 `191 MiB`，受内存乘数上限制约 |
| **`lzma`** | `read` / `write` / `stream_read` / `stream_write` | **`SUPPORTED`** *(受 `codec_memory_limit=UNSUPPORTED` 约束)* | `HIGH` | `P0-03`：`threads` 选项按单链或受限实探，解码内存限额无硬边界 |
| **`bzip2`** | `read` / `write` / `stream_read` / `stream_write` | **`SUPPORTED`** *(受 `threads=UNSUPPORTED` 约束)* | `HIGH` | `P0-03`：天然块内存有界（`<= 8 MiB`），不支持多线程选项 |
| **`lz4`** | `read` / `write` / `stream_read` / `stream_write` | **`SUPPORTED`** *(受 `threads=UNSUPPORTED` 约束)* | `HIGH` | `P0-03`：原生库链接且块内存天然有界（`<= 8 MiB`），不支持多线程选项 |
| **`ZipCrypto`** | `ENCRYPTION_WRITE` | **`DISABLED`** | `HIGH` | `P0-05` / `BACKEND_SYSTEM.md`：存在已知明文攻击弱密码缺陷，ARCX 策略永久禁用写入（解密读取可按兼容开关控制或默认限制） |
| **`AES` (`aes128`/`aes256`)** | `ENCRYPTION_READ` / `ENCRYPTION_WRITE` | **`DISABLED`** *(`0.1` 首版写入口默认关闭；底层 L4 若链 OpenSSL 可单独验证读/写能力)* | `HIGH` / `MEDIUM` | `P0-05`：在 `libarchive + OpenSSL` 链接下 `ARCHIVE_OK`；按既定路线图 `0.x` 首版默认加密写入保持 `DISABLED`，仅可在显式战略开关解锁后启用 |
| **`codec_memory_limit`** (`max_codec_memory_bytes`) | `xz`/`lzma`/`lzip`/`7zip`/`zipx` (`READ`/`TEST`) | **`UNSUPPORTED`** | `HIGH` | `P0-03` + `3.8.11` 源码审计：`archive_read_set_filter_option` 为空桩、`XZ/LZMA` 硬编码 `UINT64_MAX`，要求硬保证时直接拒绝 |
| **`codec_memory_limit`** (`max_codec_memory_bytes`) | `zstd` (`READ`/`TEST`) | **`LIMITED`** *(固定 `128 MiB`)* | `HIGH` | `P0-03`：`ZSTD_WINDOWLOG_LIMIT_DEFAULT=27`（128 MiB），无法通过 `libarchive` 向下调整 |
| **`codec_memory_limit`** (`max_codec_memory_bytes`) | `gzip` / `bzip2` / `lz4` (`READ`/`TEST`) | **`SUPPORTED`** | `HIGH` | `P0-03`：算法协议窗口天然有界（`<= 8 MiB`） |
| **未实测组合**（如 `tar+lzop`、`zip+xz` 未开或 `rar` 写入） | 任意未在当前构建执行 L4 的组合 | **`UNKNOWN`** / `UNAVAILABLE` / `UNSUPPORTED` | `LOW` | 严禁凭 `archive_version_number()` 自动晋升为 `SUPPORTED` |

---

## 5. 并发与 `OPEN-02` 风险控制

1. **严格维持既有并发模型：**
   - 单一 `arcx_context *` 同一时刻只允许一个拥有者线程调用（包括回调中严禁重入同一 `ctx`）；
   - 唯一允许跨线程调用的仍是 `arcx_context_request_cancel(ctx)`（非异步信号安全）；
   - 库内部严禁调用 `setlocale()`；宿主严禁在 `libarcx` 调用期间并发修改 `TZ` 或 `LC_CTYPE`；
   - 不使用任何 TSan suppression，不宣称 `tzset()` 预热解决了 `libc` 竞态。
2. **L4 探测与全局缓存串行化：**
   - 在 `Backend Manager` 单例中通过 `platform/` 互斥锁串行执行 L2 指纹校验、L4 探针与缓存更新。
   - **收益：** 多线程创建各自独立 `arcx_context` 时不会同时跑出多份重复 `zip_zstd` 31ms 探针，也不会触发外部库全局懒初始化竞争（如 OpenSSL 一次性加载或 zlib 表初始化）。
   - **取消响应：** 若等待全局锁前或探针序列间 `arcx_context_is_cancelled(ctx)` 已置位，立即提前返回 `ARCX_STATUS_CANCELLED`，不阻塞等待队列中剩余几十毫秒探针。
3. **`OPEN-02`（ZIP 时间转换 `libc` 竞态）的隔离位：**
   - `P1-03` 中不宣称、不开放多 `arcx_context` 并发 ZIP 读写；L4 若执行 ZIP 读/写微型探针，完全在**全局 `Backend Manager` 探测互斥锁内**串行完成，确保即便是并发多个线程首次触发 `arcx_capability_query()`，对 ZIP L4 探针也不会形成并发 `mktime`/`localtime_r` 竞态（仍需 TSan 实测确认零告警！）。
   - 为后续 `0.2+` 保留架构插槽 `arcx_zip_tz_mutex`（当前状态 **`TO_VALIDATE`**）。

---

## 6. 公共 C API 草案（`include/arcx/capability.h`）与 ABI 边界

> **状态声明：** 本节**仅作 `P1-03-00` 架构草案**，在批准进入 `P1-03-01` 前**不得创建 `include/arcx/capability.h` 或改动现有的 30 个精确导出符号白名单**。`ARCX_API_FROZEN` 继续保持 **`0`**。

### 6.1 拟定公共接口清单（全部处于 `PROPOSED_NOT_IN_WHITELIST`）

1. **枚举与状态值：**
   - `arcx_format_id`（`ARCX_FMT_NONE`, `TAR_USTAR`, `TAR_PAX_RESTRICTED`, `TAR_PAX`, `TAR_GNUTAR`, `ZIP`, `SEVENZIP`, ...）
   - `arcx_filter_id`（`ARCX_FLT_NONE`, `GZIP`, `ZSTD`, `XZ`, `LZMA`, `BZIP2`, `LZ4`, `ZIPCRYPT`, `AES128`, `AES256`）
   - `arcx_cap_operation`（`READ`, `WRITE`, `LIST`, `TEST`, `STREAM_READ`, `STREAM_WRITE`）
   - `arcx_cap_feature`（`CORE_OP`, `COMPRESSION_LEVEL`, `MULTITHREAD`, `ENCRYPTION_READ`, `ENCRYPTION_WRITE`, `ENCRYPTION_METADATA`, `SOLID_ARCHIVE`, `UNICODE_NAMES`, `LARGE_FILE`, `SPARSE_FILES`, `SYMLINK_METADATA`, `HARDLINK_METADATA`, `SEEK_REQUIRED`, `RANDOM_ACCESS`, `CODEC_MEMORY_LIMIT`）
   - `arcx_cap_state`（`SUPPORTED`, `LIMITED`, `UNSUPPORTED`, `DISABLED`, `UNAVAILABLE`, `UNKNOWN`）
   - `arcx_cap_confidence`（`LOW`, `MEDIUM`, `HIGH`）
   - `arcx_cap_probe_mode`（`ARCX_CAP_PROBE_SHALLOW`, `ARCX_CAP_PROBE_LAZY`, `ARCX_CAP_PROBE_FULL`, `ARCX_CAP_PROBE_FORCE_REPROBE`）
   - `arcx_backend_status`（`READY`, `UNAVAILABLE`, `DEFERRED`）

2. **版本化输入结构体 & Opaque 输出对象：**
   ```c
   typedef struct arcx_capability_query {
       uint32_t struct_size;
       uint32_t version;
       uint32_t flags;             /* reserved/0 in 0.1 */
       arcx_cap_probe_mode mode;   /* SHALLOW / LAZY / FULL / FORCE_REPROBE */
       const char *backend_id;     /* NULL = all backends */
       arcx_format_id format_id;   /* ARCX_FMT_ANY = 0 for all */
       arcx_filter_id filter_id;   /* ARCX_FLT_ANY = 0 for all */
       arcx_cap_operation operation; /* ARCX_CAP_OP_ANY = 0 for all */
       arcx_cap_feature feature;   /* ARCX_FEAT_ANY = 0 for all */
       uint8_t reserved[8];
   } arcx_capability_query;

   typedef struct arcx_backend_info {
       uint32_t struct_size;
       uint32_t version;
       const char *backend_id;
       const char *display_name;
       const char *runtime_version;
       const char *compile_version;
       arcx_backend_status status;
       uint8_t is_builtin;
   } arcx_backend_info;

   typedef struct arcx_capability_entry {
       uint32_t struct_size;
       uint32_t version;
       const char *backend_id;
       arcx_format_id format_id;
       arcx_filter_id filter_id;
       arcx_cap_operation operation;
       arcx_cap_feature feature;
       arcx_cap_state state;
       arcx_cap_confidence confidence;
       const char *evidence_source;
       const char *reason;
   } arcx_capability_entry;

   typedef struct arcx_capability_report arcx_capability_report; /* Opaque */
   ```

3. **拟在 `P1-03-01+` 新增的公共导出符号（共 12 个，`PROPOSED_NOT_IN_WHITELIST`）：**

| 拟新增符号 | 用途 | 所有权 / ABI 影响 |
|---|---|---|
| `arcx_capability_query_init` | 初始化 `arcx_capability_query` 的 `struct_size` / `version` 与默认 `LAZY` 模式 | 零内部分配；校验结构体扩展安全性 |
| `arcx_backend_get_count` | 查询静态注册后端总数（含 `DEFERRED` 条目） | 只读整数查询，需 `arcx_context *` 或仅依赖已初始化管理器 |
| `arcx_backend_get_info` | 按索引读取静态及运行态合并信息 `arcx_backend_info`（含 `out_info->struct_size` 守卫） | 字段字符串指针指向静态常量或报告内部字符串池 |
| `arcx_capability_query_run` | 在指定 `arcx_context *` 下执行能力探测/缓存读取并输出不透明 `arcx_capability_report **` | 调用方独占 `*out_report`，结束必调 `arcx_capability_report_free()` |
| `arcx_capability_report_free` | 释放不透明能力报告及其内联字符串池（`NULL`-safe） | 杜绝调用方误用 stdlib `free()` |
| `arcx_capability_report_get_count` | 查询报告中的能力条目数量 | O(1) 只读访问 |
| `arcx_capability_report_get_entry` | 拷贝第 `idx` 条目至调用方版本化 `arcx_capability_entry`（校验 `struct_size`） | 内含字符串指针有效期与 `report` 一致 |
| `arcx_capability_report_get_runtime_fingerprint` | 获取本次报告匹配的运行时库版本指纹文本 | 供 `doctor` 与诊断排查版本漂移使用 |
| `arcx_cap_state_name` | 将 `arcx_cap_state` 映射为稳定只读 ASCII 名称 | 静态字面量 |
| `arcx_cap_confidence_name` | 将 `arcx_cap_confidence` 映射为 `LOW`/`MEDIUM`/`HIGH` | 静态字面量 |
| `arcx_format_id_name` | 将 `arcx_format_id` 映射为规范标识文本 | 静态字面量 |
| `arcx_filter_id_name` | 将 `arcx_filter_id` 映射为规范标识文本 | 静态字面量 |

### 6.2 严格留在 `src/libarcx/` 内部的接口（禁止导出）
- `arcx_backend_vtable`、`arcx_backend_descriptor`、`arcx_backend_slot_state`
- `arcx_libarchive_probe_*` 与所有引用 `<archive.h>` / `struct archive *` 的函数与结构体
- `arcx_cap_cache_*`、探针故障注入钩子（例如模拟 `L2` 版本漂移或 `ARCHIVE_WARN` 注入的内部测试钩子）

---

## 7. 八项特别问题工程分析（含显式 `TO_VALIDATE` 标记）

1. **`archive_*_version()` 与运行时动态库真实能力的边界：**
   - `archive_version_number()` 仅表明主库版本，`archive_*_version()` 非 `NULL`（如 `archive_zstd_version()`）仅能说明该算法依赖库已在运行时动态符号解析就位（区别于外部命令回退），**依然无法证明**：(a) 发行版打包构建 `libarchive` 时未禁用某格式（如裁剪 `7z`、裁剪 `MT`）；(b) 多线程 / `aes256` / `zip64` 等 `set_options` 组合可工作。因此 L2 最多赋 `MEDIUM`（存在性）或 `UNKNOWN`（功能组合），不能越级替代 L4。
2. **L4 探针能否对所有 `format/filter/feature` 组合提供可靠证明：**
   - **否。** 内存往返探针能高置信证明基础格式读写、过滤选项合法性与非外部命令回退；但对于**架构/协议上限型约束**（如 `libarchive` 无 XZ 解码内存限制、`tar_ustar` 大路径边界、`zip_streamable` Data Descriptor 对齐差异、高并发 `libc` TZ 竞态）或平台强依赖特权加密/特殊条目语义，L4 样本无法覆盖，必须由 **L3 Verified Rules 强加约束**（覆盖降级为 `LIMITED` / `UNSUPPORTED`），且对未写 L4 探针的派生标志明确保持 `UNKNOWN`（`TO_VALIDATE`）。
3. **探针产生 `ARCHIVE_WARN` 时如何保证绝无外部程序回退：**
   - 依 `P0-04` 源码审计：`__archive_create_child()` 仅在读取/写入启动阶段由已挂载的外部命令 bidder/filter 调用，而外部 bidder 注册函数（及未链原生库的过滤器回退函数）**必返回 `ARCHIVE_WARN`**；通过 `archive_read_support_filter_*()` 单个白名单注册时一旦捕获 `!= ARCHIVE_OK`（含 `ARCHIVE_WARN`）**立即销毁 `archive` 句柄并终止探针**（绝不调用 `archive_read_open_*` 或 `archive_read_next_header()`），并配合静态链接审查禁用 `filter_all`/`*_program`/`lrzip`/`grzip`，即可从根本上阻断到达 `__archive_create_child()`。
4. **如何避免每次初始化重复执行昂贵探针（如 `zip_zstd` ~31 ms）：**
   - `arcx_global_init()` / `arcx_context_create()` **不预跑 L4**；采用进程内互斥保护的 **按需惰性缓存（Lazy On-Demand Cache）**。常规启动或路径校验耗时 `0 ms`；首次查询特定能力时探测并缓存；`ARCX_CAP_QUERY_SHALLOW` 允许 Policy Engine 仅读取既有结果而不触发冷启动慢探针（待 `P1-03-01` 实测冷启动延迟，`TO_VALIDATE`）。
5. **系统动态库升级后如何避免旧缓存导致能力判断过期：**
   - **跨进程升级（常见包管理器 `pacman`/`apt` 升级后重启进程）：** 缓存在进程堆中随进程新建自动清零重建，不存在跨进程过期缓存。
   - **同进程运行时动态更新/热重载边界（`TO_VALIDATE`）：** 每次能力查询先轻量读取当前 L2 指纹 `(archive_version_number(), archive_version_details())`，与缓存 `runtime_fingerprint` 比对，若变化自动递增 `probe_epoch` 并失效旧缓存；同时暴露 `ARCX_CAP_PROBE_FORCE_REPROBE` 显式模式允许诊断指令强制全量重测；注意若 POSIX `dlopen` 缓存了已映射到同一地址空间的旧 `.so` 页，`libc` 自身不会替换正在运行进程的 `.so` 映像，只有进程重启或显式 `dlclose`/`dlopen` 插件场景才发生库版本漂移。
6. **Backend Manager 与后续 Policy Engine 的依赖关系：**
   - **严格单向依赖：** `Policy Engine` -> `Backend Manager`（通过只读 `arcx_capability_report` / `arcx_capability_entry`）。
   - `Backend Manager` **不得**反向依赖 `Policy Engine`，也不持有 `portable`/`balanced`/`fast`/`small` 规则树逻辑；`Policy Engine` 按 `ADR-0010` 规则树筛选候选时必须遵守 `DISABLED`/`UNAVAILABLE`/`UNSUPPORTED`/`UNKNOWN` 一律剔除、`LIMITED` 必带警告的前提，且在所有候选不满足时直接返回不可满足错误（拒绝静默降级）。
7. **如何在不冻结公共 API 的情况下逐步增加能力查询接口：**
   - 利用已确立的 `ARCX_API_FROZEN == 0`、`ARCX_API_DRAFT_VERSION == 1u`、`struct_size`/`version` 自描述结构体、纯 Opaque 报告句柄以及严格版本脚本白名单（`libarcx.map` & `verify_pe_exports.ps1`）机制：每个里程碑评审通过后仅以最小递增方式把经审定的函数名加入精准白名单（而非通配 `arcx_*`），并将所有头文件注明 `UNFROZEN` 直到 `1.0` Phase 6。
8. **`OPEN-02` 的 ZIP 头部并发问题在 Backend Manager 内部的隔离方案：**
   - `0.1` 保持**“多 `arcx_context` 并发 ZIP 头部操作 UNSUPPORTED”**；
   - `Backend Manager` 内由 `platform/` 互斥锁串行保护所有 L4 探针（含 ZIP 探针），避免多初始化线程并发跑探针撞到 `mktime`/`localtime_r`；
   - 在架构接口中为 `0.2+` 预留 **`arcx_zip_tz_mutex`**（仅包裹 ZIP 头部读写函数 `read_next_header`/`write_header`，不锁定 payload 解码或 tar/pax）；**该并发解锁方案当前保持 `TO_VALIDATE`，仅当 `P0-07` Experiment 1/2 在零 TSan suppression 下 `exit=0` 后才可开启**。

---

## 8. 保留未决问题与新增 P1-03 风险清单

1. **继承自 Phase 0 / CI 的开放项（原样保留）：**
   - `OPEN-01` (`PARTIAL`)：Linux 验证机缺 `en_US.UTF-8` locale。
   - `OPEN-02` (`PARTIAL` / `TO_VALIDATE`)：`libarchive 3.8.11` ZIP `mktime`/`localtime_r` `libc` TSan 竞态。
   - `OPEN-03` (`DEFERRED`)：macOS `APFS` 与 `.dylib` 实机验证延期。
   - `OPEN-04` (`NOT_TESTED` / `PLANNED`)：`ARCX` 命名合规与正式安全响应渠道未建。
   - `OPEN-CI-01`：Windows CI 外部 `LLVM-$ver-win64.exe` 安装包缺乏官方 SHA-256 校验。
2. **P1-03 新增设计待验证项（`TO_VALIDATE`）：**
   - **`OPEN-P103-01` (`TO_VALIDATE`)：** Windows PORTABLE 模式下随同工程编译集成静态裁剪版 `libarchive`（如 `ENABLE_OPENSSL` / `ENABLE_ZSTD` / `ENABLE_LZMA` / `ZLIB` 等上游依赖矩阵及二进制许可证/SBOM 归档策略）将在 `P1-03` 依赖子评审前与 `ArcxDependencies.cmake` 对接核准。
   - **`OPEN-P103-02` (`TO_VALIDATE`)：** Windows MSVC + Clang 在无 `libarchive` 系统包环境中同样走 `PORTABLE` 离线归档 + SHA-256 逐文件校验模式（类似 `P1-02B utf8proc`）。
   - **`OPEN-P103-03` (`TO_VALIDATE`)：** L4 微型探针在冷启动与 `ARCX_CAP_PROBE_FULL` 下对真实 `3.8.11` 的总耗时分布（`zip_zstd` ~31 ms 等）实测基准采集。
   - **`OPEN-P103-04` (`TO_VALIDATE`)：** 多线程同时调用 `arcx_capability_query()`（各持独立 `arcx_context`）触发 ZIP L4 探针时，经全局探测锁串行化后在 Clang 零 suppression TSan 下是否为 `0` 告警。
   - **`OPEN-P103-05` (`TO_VALIDATE`)：** 运行时动态库版本号/详情变化模拟注入测试（`LD_PRELOAD` / 内部测试桩）下缓存自动失效与 `probe_epoch` 切换验证。

---

> **最终结论：**
> **`P1-03-00 DESIGN REVIEW REQUIRED`**
> 以上架构、L1–L4 矩阵、Phase 0 能力边界、并发缓存、`include/arcx/capability.h` 草案、测试矩阵及 ADR-0012 已交付审查。在外部独立审查明确批准前，**不开始 `P1-03-01`（CMake `libarchive` 依赖接入与 Backend Manager C 代码实现）**。
