# Changelog — ARCX Design Pack

## [0.1.0-pre / Phase 1 P1-03-02 Prerequisites Audit & Sync Design] - 2026-12-18

在基线提交 `8c31ba0f149af95a0e9c70a95876fb1e12f4f240`（Run [`50282925401`](https://github.com/xiaokanchengyang/arcx/actions/runs/50282925401) `8/8 PASS`）创建前置分支 `phase1-p1-03-02-prerequisites`，严格维持 `ARCX_API_FROZEN == 0`、**30/30** 导出符号及零未批 C 编码：
- **Context Checkpoint 源码级审计：** 完成 `context.c` / `platform_posix.c` / `platform_win32.c` 审查并定为 `ACCEPTED WITH CONDITIONS`（含 `CTX-C1` 禁 `start_ns == 0` 隐式禁用 deadline 守卫与 `CTX-C2`/`C3` 约束），交付 [`P1_03_02_CONTEXT_CHECKPOINT_AUDIT.md`](P1_03_02_CONTEXT_CHECKPOINT_AUDIT.md)。
- **跨平台同步原语设计：** 定义仅限 `src/libarcx/platform/` 的 `arcx_plat_mutex_*` / `arcx_plat_cond_*` / `timedwait_ms`（POSIX `PTHREAD_MUTEX_NORMAL + CLOCK_MONOTONIC` vs Windows `SRWLOCK + CONDITION_VARIABLE`）、`<= 5 ms` 可取消时间片策略与零嵌套叶锁拓扑，交付 [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md)。
- **前置测试计划与开工判断：** 新增隔离编号 `T-CTX-01`–`T-CTX-12` 与 `T-SYNC-01`–`T-SYNC-12`（全量 `PLANNED`），完成 15 点一致性复核与两项独立开工判断（判断 A：待审查确认进入 Sync 原语编码；判断 B：严禁开启 Backend Manager），交付 [`P1_03_02_PREREQUISITE_TEST_PLAN.md`](P1_03_02_PREREQUISITE_TEST_PLAN.md) 与 [`P1_03_02_PREREQUISITE_REVIEW.md`](P1_03_02_PREREQUISITE_REVIEW.md)。

## [0.1.0-pre / Phase 1 Review Prep] - 2026-12-18

在历史 `v1.0.5` Phase 0 设计基线之上推进 Phase 1（`0.1 Core Skeleton`），严格保持 **`ARCX_API_FROZEN == 0`**、精确 **30/30** 导出符号白名单与“未获正式批准前绝不启动 `P1-03-02` C 业务编码”红线：

### 已验收 Phase 1 工程模块（`ACCEPTED / PASS`）
- **`P1-01A`（Run `47485478667`）：** `CMake + Ninja` 静态/动态库与 CLI 骨架、`4` 符号初始白名单及 C11/C++17 消费者构建验证。
- **`P1-02A` / `P1-02A-R1`（Run `47509815775`）：** `arcx_context`、`arcx_error`、跨线程 `arcx_context_request_cancel()` 及 `platform_posix.c` / `platform_win32.c` 基础原语，导出符号扩展为精确 `30/30`。
- **`P1-02B` / `P1-02B-R2`（`f87a0c4`，Run `48932776888` / `48933248657`）：** `utf8proc 2.12.0` 离线接入、13 步路径解析、SipHash-2-4 + Robin Hood Collision Trie、11/11 CTest、ASan/UBSan、零 suppression TSan 与 `LibFuzzer -runs=1000`。
- **`P1-03-01` / `R4-C3-F2`（R3 `6335db8` Run `49280825916` & R4 `433459f` Run `49726913464` 全 `8/8 PASS`）：** `zlib 1.4`、`zstd 1.5.7`、`xz 5.8.5`、`lz4 1.10.0`、`bzip2 1.0.8`（官方 `SHA-512`）与 `libarchive 3.8.11` 离线静态集成、官方 `LLVM 23.1.7` 全矩阵统一（关闭 `OPEN-CI-01`）、依赖隔离（关闭 `OPEN-P103-01`）、13/13 CTest 与 `C2-03 bytes_per_block=0` 四平台实测。
- **`P1-05`（最终源码 `c5e8cb7` Run `49996390293` & 收口 `660a7bd` Run `49998876647` 全 `8/8 PASS`）：** 零第三方依赖流式严格 RFC 8259 JSON Writer 及 Linux/Windows 实机 `12/12` 验收。

### 待批准设计收口（`P1-03-02`：Backend Manager API，状态 `READY_FOR_INDEPENDENT_REVIEW` / `PENDING_APPROVAL`）
- 收敛 **`D-BM-01`–`D-BM-21`** 与 **`COND-01`–`COND-04`**：确立 8 个拟议公共函数原型、`48B / 56B / 80B` 固定宽度 `int32_t` ABI 布局、`capability_state != execution_eligibility`、`SHALLOW`/`LAZY`/`FULL`/`FORCE_REPROBE` 四模式契约、`FORCE_REPROBE` 不可逆 `probe_epoch` 提交点、Query 原子性 vs 单个固有 L4 独立缓存提交、全局失效 vs 局部探测边界、同代 `(cache_key, epoch)` Single-Flight、ZIP/非 ZIP 共享 `<= 32 MiB` 非 OS 硬 RSS 协作预留池与零嵌套 `arcx_zip_probe_gate`。
- 明确全部 **`T-BM-01`–`T-BM-15`（含 `T-BM-14A/B/C`）当前执行状态为 `PLANNED`**；同步消除 `README.md`、`AGENTS.md`、`.agents/skills/arcx-development/SKILL.md`、`docs/PROJECT_STATUS.md`、`docs/ROADMAP.md` 与 `CHANGELOG.md` 的文档版本漂移，并交付 [`P1_03_02_PRE_REVIEW_PACKAGE.md`](P1_03_02_PRE_REVIEW_PACKAGE.md)。

## [1.0.5] - 2026-12-05

依据对 v1.0.4 的外部独立审查意见执行专项修订（`TASK-01`～`TASK-05`），当前仍**未冻结正式公共 C API、未实施 `ADR-0011`、未进入 `0.1` 正式业务开发**，macOS APFS 实卷验证保持 `DEFERRED`，停止等待外部复审。

### 审查问题逐项修订
- **`TASK-01`（修复 `P0-12` `clang-tidy` 错误传播缺陷）：** 在 `tests/phase0/p0_12_quality_pipeline/run.sh` 中修复 `run_clang_tidy()` 仅检查 `actionable_warn` 而忽略 `tidy_tool_err` 的缺陷，改为工具预检（缺失工具 / 无效 `.clang-tidy` / CMake 失败）+ 单文件执行状态 `CLANG_TIDY_TOOL_EXEC_EXIT` 与诊断分类 `ACTIONABLE_NON_ANNEX_K_WARNINGS` **双重门禁缺一不可**，完整保留全部原始诊断输出零屏蔽，并新增缺失工具/坏配置/单文件静默非零退出的自动化故障注入自检（`./run.sh selftest`）。
- **`TASK-02`（明确 TSan 与全量流水线退出码语义）：** 修正 `v1.0.4` `./run.sh all` 在 `TSAN_CTEST_RAW_EXIT=8` 下仍返回 `0` 的歧义；明确定义 `./run.sh base`（5 项基础门禁全绿 `exit 0`）与 `./run.sh all` 三态语义（`ALL_GREEN` `exit 0` / `PARTIAL_KNOWN_TSAN_RISK` 严格校验仅 `#10 P0_07` 触发已知 `archive_time.c`/`libc` 竞态后返回 **`exit 20`** / `FAIL` **`exit 1`**），并附 7 项自动化语义自检（`p0_12_selftest.log`）。
- **`TASK-03`（统一 `P0-07` 与 `0.1` 并发契约）：** 同步消除 `P0_07_RISK_CLOSURE_REPORT.md`、`CORE_SKELETON_DESIGN.md`、`RESOURCE_AND_CONCURRENCY.md` 与 `BACKEND_SYSTEM.md` 之间的并发口径冲突：明确 **`0.1` 不支持也不承诺多 `arcx_context` 并发 ZIP 头部操作**，明确 **`tzset()` 预热不等于消除 `libc` 竞态（保持 `TO_VALIDATE`）**，明确 `0.2+` 解锁并发的 **`arcx_zip_tz_mutex` 归属（`Backend Manager` / `libarchive` 适配器单例）**、保护范围（仅 ZIP `next_header`/`write_header`）与双 TSan 零告警升级门禁（`TO_VALIDATE`），重申宿主进程禁止并发修改 `TZ` 与 `LC_CTYPE`。
- **`TASK-04` & `TASK-05`（全量回归与交付收口）：** 在 Linux 端重跑 GCC、Clang、ASan+UBSan、TSan、`clang-tidy`、Exit propagation 与 `selftest` 全通道并留存原始日志（Windows `P0-09`/`P0-11` 代码与 `.ps1` 本轮零修改，沿用 v1.0.3 实测证据）；保留历史报告 `PHASE0_CLOSURE_V1_0_4.md` 不覆盖，新增 [`PHASE0_CLOSURE_V1_0_5.md`](PHASE0_CLOSURE_V1_0_5.md)，更新 `README.md`、`docs/PROJECT_STATUS.md`、`docs/ROADMAP.md`、`docs/05-quality/PHASE0_RESULTS.md`、`QUALITY_PIPELINE_REPORT.md`、`MANIFEST.md` 与 `SHA256SUMS.txt`。
- **复审整改与 Phase 1 开工准备（基于 `phase0-v1.0.5`）：** 清理并统一 `docs/README.md`、`API_DESIGN.md`、`ARCHITECTURE.md`、`BUILD_AND_ABI_EXPORTS.md`、`CORE_SKELETON_DESIGN.md`、`BACKEND_SYSTEM.md`、`COMPATIBILITY_MATRIX.md` 与 `CROSS_PLATFORM.md` 的 `v1.0.5` 版本与状态口径（消除 `P0-11 PARTIAL` 等过期描述）；新增 [`PHASE0_OPEN_ISSUES.md`](PHASE0_OPEN_ISSUES.md)（`OPEN-01`–`OPEN-04`）与 [`PHASE1_IMPLEMENTATION_PLAN.md`](PHASE1_IMPLEMENTATION_PLAN.md)（`P1-01`–`P1-06` 及 11 条并发/安全红线），仍未编写正式 `0.1` 业务实现代码。

## [1.0.4] - 2026-12-05

基于 v1.0.3（GitHub `main`）执行 Phase 0 收口与 `0.1 Core Skeleton` 前置准备，等待外部独立审查；macOS APFS 实机验证正式延期（`DEFERRED`），**仍未冻结正式公共 C API，未进入 `0.1` 正式实现**。

### 核心收口任务（`TASK-01`～`TASK-05`）
- **`TASK-01`（文档状态统一）：** 统一 `README.md`、`docs/PROJECT_STATUS.md`、`docs/ROADMAP.md` 与 `docs/05-quality/PHASE0_RESULTS.md` 间的 `P0-01`～`P0-12` 状态及五态枚举（`PASS`/`PARTIAL`/`FAIL`/`NOT_TESTED`/`DEFERRED`），并为全部历史批次报告补充阶段快照头注（保留原始实验历史，不删除记录）；新增总收口报告 [`PHASE0_CLOSURE_V1_0_4.md`](PHASE0_CLOSURE_V1_0_4.md)。
- **`TASK-02`（`P0-07` 风险收口）：** 新增 [`tests/phase0/reports/P0_07_RISK_CLOSURE_REPORT.md`](tests/phase0/reports/P0_07_RISK_CLOSURE_REPORT.md)，完成 `libarchive 3.8.11` ZIP `mktime`/`localtime_r`（`archive_time.c:80,102`）引发 `libc.so.6` `__tzstring` 竞争的根因分析与三方案对比，明确推荐策略（不可变 `LC_CTYPE`/`TZ` + `tzset()` 预热 + `0.2+` ZIP 头部 `tz_mutex` 隔离）及验证计划，不擅改 `libarchive` 且完整保留原始 `p0_07_locale_tsan.log`。
- **`TASK-03`（`P0-10` Linux+Windows 收口）：** 扩展 `p0_10_path_normalization` 至 `20` 组用例 × `4` FS 策略（新增 `/` 折叠重复目标、混合尾空格点、大小写折叠目录/文件碰撞），在 [`PATH_NORMALIZATION_REPORT.md`](tests/phase0/reports/PATH_NORMALIZATION_REPORT.md) 中严格拆分“模拟策略（Linux `utf8proc`）”与“真实 OS 文件系统（Linux `ext4` + Windows 11 `NTFS`）”，macOS APFS 实卷明确标 **`DEFERRED`**，`P0-10` 总体诚实维持 **`PARTIAL`**。
- **`TASK-04`（`P0-12` 可复现流水线加固）：** 新增 [`tests/phase0/p0_12_quality_pipeline/prepare_libarchive.sh`](tests/phase0/p0_12_quality_pipeline/prepare_libarchive.sh)（强制 `3.8.11` 版本与 SHA-256 校验，消除 `/tmp/libarchive-3.8.11` 隐式依赖）；修复原有 Phase 0 测试源码中 `clang-tidy` 检出的非 Annex-K 真实隐患，新增不隐藏 Annex-K 诊断的规则分类统计门禁与全通道退出码汇总 `p0_12_pipeline_summary.log`。
- **`TASK-05`（`0.1 Core Skeleton` 模块预设计）：** 新增 [`docs/01-architecture/CORE_SKELETON_DESIGN.md`](docs/01-architecture/CORE_SKELETON_DESIGN.md)（仅设计未实现），完整定义 10 个核心模块的职责、无环依赖 DAG、线程安全边界、资源所有权、错误/取消/超时传播与声明能力 vs 运行时非降级执行契约。

## [1.0.3] - 2026-12-05

在 v1.0.2 基础上，于真实 Windows 11 NTFS（`Microsoft Windows NT 10.0.26300.0`）完成 `P0-09`（Windows 文件安全、长路径、Junction、文件锁与真实 NTFS 卷语义）及 `P0-11` Windows DLL 导出验证（LLVM `clang 23.1.4` + 原生 MSVC `cl 19.52.37029` 全数 `RC=0`），仍**未冻结正式公共 C API**，未进入 `0.1` 业务开发。

### 新增 Windows 原型与实测报告
- `tests/phase0/p0_09_windows_safety/` & `tests/phase0/run_windows_checks.ps1`：包含纯 C11 Win32 安全与 NTFS 原型及 Windows 一键编译审计脚本。
- `PHASE0_WINDOWS_REPORT.md` & `tests/phase0/reports/WINDOWS_SAFETY_AND_NTFS_VALIDATION.md`：完整分析报告与 4 份原始日志（`p0_09_windows_env_summary.log`、`p0_09_windows_safety_clang.log`、`p0_09_windows_safety_msvc_cl.log`、`p0_11_windows_dll.log`）。

### 实测状态更新与关键工程发现
- **`P0-09` 正式更新为 `PASS`：** 严格 UTF-8→UTF-16LE（`MB_ERR_INVALID_CHARS`、`win_err=1113`）、12 条保留名/尾点空格/UNC/盘符规则、`\\?\` `357 wchar` 深路径非递归清理、无特权 `FSCTL_SET_REPARSE_POINT` NTFS Junction 创建与 `FILE_FLAG_OPEN_REPARSE_POINT` 拦截（`ERR_REPARSE_POINT`, `outside_file_exists=0`）在 Clang 与原生 MSVC `cl` 下均全部通过。
- **`P0-11` 正式更新为 `PASS`：** Linux ELF `.so` + Windows `arcx_proto.dll`/`arcx_proto_cpp.dll`（C11/C++17 双向调用、`sizeof(opts)=24`、`llvm-readobj --coff-exports` 严格 9 符号导出）全部通过（仍不冻结正式公共 ABI）。
- **`P0-10` 补充真实 NTFS 卷实测：** 确认当前 NTFS 上 `Readme.md` vs `README.MD` 碰撞（`win_err=80`），而 `café` NFC 与 NFD 保持 `DISTINCT`（`win_err=0`），与 `NTFS_WIN32` 碰撞策略一致；仍标注 `PARTIAL` 待 macOS APFS 真卷测试。
- **重要真机发现回写：** 实测证实以 `GENERIC_READ, FILE_SHARE_READ` 占用目标文件时，`CreateFileW(..., GENERIC_WRITE, 0, ...)` 返回 `ERROR_SHARING_VIOLATION (32)`，但 **`MoveFileExW(..., MOVEFILE_REPLACE_EXISTING)` 返回 `ERROR_ACCESS_DENIED (5)`**；已同步更新 `STAGING_AND_RECOVERY.md`、`CROSS_PLATFORM.md` 与 `ADR-0008`，要求 Windows 替换冲突诊断同时识别错误码 `32` 与 `5`。

## [1.0.2] - 2026-12-04

基于 v1.0.1 设计基线，完成 Phase 0 第一至三批 Linux 侧可执行验证、第二批风险收口与设计文档同步（严格未冻结正式公共 C API，未进入 `0.1` 业务开发，`P0-09` Windows 保持 `NOT_TESTED`）。

### 新增可执行原型与质量流水线（`tests/phase0/`）
- `p0_01_environment` .. `p0_04_external_fallback`：第一批环境探测、TAR/PAX/ZIP/7Z 矩阵、过滤器与多线程/内存限制、双锁外部回退与 `strace` 验证（全 `PASS`，`max_codec_memory_bytes` 定策 **A + C**）。
- `p0_05_encryption`：ZIP 存储/压缩 × ZipCrypto/AES-128/AES-256 矩阵与 `7z 26.06`/`zip 3.0`/`unzip 6.00` 双向交叉校验（`PASS`）。
- `p0_06_cancellation`（含 `TASK-01`）：C11 原子取消/超时/128 MiB 炸弹延迟、错误粒度矩阵及 `.tar.gz` 单遍 `zlib(15+16)` 旁路校验 + 物理排空验证（`PASS`）。
- `p0_07_locale`（含 `TASK-02` / `TASK-03`）：多 locale 路径解码、PAX `"C"` locale `SIGSEGV` 只读 `CODESET` 分层守卫回归、8 线程 × 2,000 次往返与插桩 `libarchive` TSan 验证（`PARTIAL`：宿主缺 `en_US.UTF-8`，且不掩盖地保留 ZIP `mktime` `libc` 时区缓存 3 条 TSan 告警）。
- `p0_08_posix_safety`：全 `dirfd` 相对安全写盘原型（`openat`/`mkdirat`/`fstatat`/`renameat2`/`O_NOFOLLOW`/`O_EXCL`）、非递归深度防护、10 类解压攻击、Mode A/B 提交回滚与 3 类压缩输入防护（`PASS`）。
- `p0_10_path_normalization`：`utf8proc 2.12.0`（MIT，`358 KB`）与 `POSIX_BYTES`/`NTFS_WIN32`/`MACOS_APFS`/`CROSS_STRICT` 17 组碰撞矩阵（`PARTIAL`：待真实 NTFS/APFS 卷端验证）。
- `p0_11_abi_prototype`：最小 ABI 导出原型（不冻结正式 API）、C11↔C++17 双向调用、`struct_size` 与 ELF `.map` 9 符号严格导出检查（`PARTIAL`：待 Windows DLL 验证）。
- `p0_12_quality_pipeline`：统一 CMake + Ninja + CTest + GCC 16.2.1 / Clang 23.1.5 / ASan+UBSan / TSan / `clang-tidy 23.1.5` / 失败退出码传播流水线（`PARTIAL`：GCC/Clang/ASan+UBSan 16/16 全绿，TSan 保留 `P0-07` 已知问题 15/16）。

### 新增专题与阶段报告
- `PHASE0_ROUND1_REPORT.md`、`PHASE0_CLOSURE_REPORT.md`、`PHASE0_BATCH2_REPORT.md`、`PHASE0_BATCH3_REPORT.md`
- `tests/phase0/reports/` 下 11 份技术分析/专项报告及全套 GCC/Clang/ASan/TSan/`strace`/`clang-tidy`/CTest 原始日志。

### 同步修订的设计与决策文档（`docs/`）
- 同步 `CAPABILITY_MODEL.md`、`FORMAT_SUPPORT.md`、`RESOURCE_AND_CONCURRENCY.md`、`ERROR_MODEL.md`、`ENCRYPTION_DESIGN.md`、`UNICODE_AND_PATHS.md`、`BUILD_AND_ABI_EXPORTS.md`、`DEPENDENCY_POLICY.md`、`ADR-0006`、`ADR-0009`、`PHASE0_RESULTS.md`、`PROJECT_STATUS.md`、`ROADMAP.md`。
- 如实记录 `libarchive 3.8.11` 的 3 项关键边界：1) `gzip` 跳过 CRC32/ISIZE（`archive_read_support_filter_gzip.c:365,426`）；2) 非 UTF-8 locale 下 PAX `update_pathname_utf8()` 触发 `SIGSEGV`（`archive_write_set_format_pax.c:338,1172`）；3) ZIP `mktime()`/`localtime_r()` 依赖进程全局 `TZ`。

## [1.0.1] - 2026-12-04

基于对 v1.0.0 设计基线的独立架构审查（`ARCHITECTURE_REVIEW.md`），对全套架构、安全、接口、策略与验证文档进行系统性修订，消除内部冲突并补齐工程落地前必需的关键设计。

### 新增设计文档
- `REVIEW_RESOLUTION.md`：架构审查意见逐项处理表（含采纳/不采纳/待实验验证结论与文档映射）。
- `CHANGELOG.md`：设计基线版本演进记录。
- `docs/01-architecture/BUILD_AND_ABI_EXPORTS.md`：CMake target、导出宏（`ARCX_API`）、符号可见性、版本脚本、`soversion` 与 `pkg-config`/CMake package 规范。
- `docs/03-security/COMPRESSION_SECURITY.md`：压缩侧安全模型（符号链接策略、扫描-读取 TOCTOU、设备号/inode 防自归档递归、硬链接/稀疏文件/特殊文件、深度与数量限制、写入期文件突变处理）。
- `docs/03-security/STAGING_AND_RECOVERY.md`：完整 Staging、提交与恢复机制（区分新建目录整树原子提交与已有非空目录文件级安全合并、`PARTIAL_SUCCESS`、`SIGKILL`/断电孤儿清理、跨平台 FS 差异）。
- `docs/03-security/UNICODE_AND_PATHS.md`：统一路径模型 `arcx_path`（原始字节+长度、编码标记、安全 UTF-8 展示、非 UTF-8 保留、Windows UTF-16 与保留名、macOS APFS NFC/NFD 与大小写碰撞、禁止破坏性全局规范化）。
- `docs/03-security/ENCRYPTION_DESIGN.md`：密码回调、密码内存清零、重试限制、弱加密（ZipCrypto）警示 vs AES-256、7z 头部加密列表行为。
- `docs/03-security/RESOURCE_AND_CONCURRENCY.md`：多维资源预算（条目数、单文件/总解压大小、路径长/深、元数据/PAX 头大小、稀疏逻辑大小、内存上限、CPU/墙钟超时、多线程内存乘数）与阻塞编解码取消边界、线程安全与 `locale` 隔离规则。
- `docs/05-quality/PHASE0_VALIDATION.md`：12 项可执行 Phase 0 技术验证计划（含环境、方法、预期、失败降级与前置门禁标记）。
- `docs/06-interface/JSON_OUTPUT_SPEC.md`：版本化 JSON Schema 规范、各子命令输出结构、路径编码表达与零依赖严格转义输出规则。

### 新增架构决策记录（ADR）
- `docs/decisions/ADR-0006-libarchive-boundary.md`：`libarchive` 仅作编解码器边界（禁用 `archive_write_disk`、禁用 `format_all`、屏蔽外部程序过滤器）。
- `docs/decisions/ADR-0007-stream-processing-model.md`：可随机访问文件 vs `stdin`/pipe 单遍流式处理双状态机模型。
- `docs/decisions/ADR-0008-secure-extraction-commit.md`：新建目录 Staging 原子提交 vs 已有目录安全合并提交。
- `docs/decisions/ADR-0009-unicode-and-path-model.md`：原始字节保真 + 按目标文件系统分域碰撞检测的 `arcx_path` 模型。
- `docs/decisions/ADR-0010-deterministic-policy-engine.md`：首版取消五维线性加权公式，采用硬约束过滤 + 确定性规则决策树（修订 `ADR-0005`）。

### 修订的现有文档
- 全面引入设计状态标签体系：`DECIDED`、`PLANNED`、`TO_VALIDATE`、`DEFERRED`、`NON_GOAL`。
- **架构与接口：** 修订 `ARCHITECTURE.md`、`DATA_FLOW.md`、`API_DESIGN.md`、`ERROR_MODEL.md`、`ABI_STABILITY.md`，明确 `PARTIAL_SUCCESS` 为操作结果状态而非单一错误类别，明确 `out_error` 与 `warnings` 边界，并声明 Phase 0 通过前不冻结公共 ABI。
- **引擎与策略：** 修订 `BACKEND_SYSTEM.md`、`CAPABILITY_MODEL.md`、`DECISION_ENGINE.md`、`FORMAT_SUPPORT.md`，区分编译期/运行期/版本映射/实际探针及可信度等级，消除空心评分模型。
- **安全、平台与质量：** 修订 `THREAT_MODEL.md`、`SECURITY_DESIGN.md`、`CROSS_PLATFORM.md`、`DEPENDENCY_POLICY.md`、`COMPATIBILITY_MATRIX.md`、`TESTING.md`、`BENCHMARK_METHODOLOGY.md`、`ROADMAP.md`、`PROJECT_STATUS.md`、`docs/README.md`。
- **CLI 与规范：** 修订 `CLI_SPEC.md` 与 `REQUIREMENTS.md`、`USE_CASES.md`，明确 `--stream` 仅指裸压缩流、`--stdin`/`--stdout` 为 I/O 端点，`-o` 扩展名与 `--format` 冲突直接报错，补齐 `PARTIAL_SUCCESS` 退出码。
- **治理与代理规则：** 修订 `README.md`、`AGENTS.md`、`.agents/skills/arcx-development/SKILL.md`、`CONTRIBUTING.md`、`SECURITY.md`、`MANIFEST.md`、`VERSION`、`SHA256SUMS.txt`。

## [1.0.0] - 2026-12-04

- 初始 ARCX 设计文档基线。
