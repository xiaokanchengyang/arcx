# 开发路线图（v1.0.5）

路线图按风险和基础设施依赖排序，而不是按“看起来有多少功能”排序。版本号仅是规划占位。**Phase 0 外部独立复审批准前，不得冻结公共 C API 或进入 `0.1` 正式业务代码开发。**

## Phase 0 — 设计验证与可行性原型（当前等待外部复审，`v1.0.5` 修订完成）

详细可执行计划与实测结果见 [`docs/05-quality/PHASE0_VALIDATION.md`](05-quality/PHASE0_VALIDATION.md)、[`docs/05-quality/PHASE0_RESULTS.md`](05-quality/PHASE0_RESULTS.md) 与 [`PHASE0_CLOSURE_V1_0_5.md`](../PHASE0_CLOSURE_V1_0_5.md)（历史 `v1.0.4` 快照保留于 [`PHASE0_CLOSURE_V1_0_4.md`](../PHASE0_CLOSURE_V1_0_4.md)）。

- [x] `P0-01`：Arch Linux 构建环境与 `CMake` + `Ninja` + `GCC`/`Clang` 依赖就位验证。（*`PASS`*）
- [x] `P0-02`：`libarchive 3.8.11` 核心格式（`tar`、`pax`、`zip`、`7z` 候选）读写对称性与能力边界验证。（*`PASS`*）
- [x] `P0-03`：`gzip`、`zstd`、`xz` 等过滤器及多线程/内存限制参数透传验证。（*`PASS`*）
- [x] `P0-04`：`libarchive` 外部程序调用行为（`*_program` 与缺少库时回退）源码核查与实测验证。（*`PASS`：完成 `3.8.11` 源码全量审计与 GCC/Clang 独立子进程 `strace` 验证*）
- [x] `P0-05`：ZIP 加密（ZipCrypto vs WinZip AES-128/256）及压缩方法能力验证。（*`PASS` — 见 [`ZIP_COMPRESSION_ENCRYPTION_MATRIX.md`](../tests/phase0/reports/ZIP_COMPRESSION_ENCRYPTION_MATRIX.md)*）
- [x] `P0-06`：I/O 回调取消、阻塞延迟、`archive_errno` 错误粒度映射、超时及 `.tar.gz` 完整性验证。（*`PASS` — 见 [`CANCELLATION_AND_ERROR_VALIDATION.md`](../tests/phase0/reports/CANCELLATION_AND_ERROR_VALIDATION.md)*）
- [~] `P0-07`：默认 `"C"` locale 与多 locale 下 `libarchive` 路径解码与线程安全验证。（*`PARTIAL`：PAX 防护已 `PASS`；宿主缺 `en_US.UTF-8` 且 TSan 如实保留 ZIP `mktime` `libc` 竞态告警，风险收口方案见 [`P0_07_RISK_CLOSURE_REPORT.md`](../tests/phase0/reports/P0_07_RISK_CLOSURE_REPORT.md)*）
- [x] `P0-08`：POSIX 安全文件操作原型（`openat`/`mkdirat`/`O_NOFOLLOW`/`O_EXCL`/`renameat2`、非递归深度防护、10 类攻击与压缩竞态校验）。（*`PASS` — 见 [`POSIX_SAFE_EXTRACTION_VALIDATION.md`](../tests/phase0/reports/POSIX_SAFE_EXTRACTION_VALIDATION.md)*）
- [x] `P0-09`：Windows 文件操作、UTF-16、`\\?\` 长路径、保留名、reparse point 与文件占用锁原型。（*`PASS`：Windows 11 NTFS + LLVM `clang 23.1.4` + 原生 MSVC `cl 19.52.37029` 双通 — 见 [`WINDOWS_SAFETY_AND_NTFS_VALIDATION.md`](../tests/phase0/reports/WINDOWS_SAFETY_AND_NTFS_VALIDATION.md)*）
- [~] `P0-10`：NFC/NFD、大小写碰撞及统一 `arcx_path` 碰撞检测原型。（*`PARTIAL`：Linux `20×4` 模拟 + Linux `ext4` + Windows 11 `NTFS` 实卷 **`PASS`**；macOS `APFS` 实卷 **`DEFERRED`** — 见 [`PATH_NORMALIZATION_REPORT.md`](../tests/phase0/reports/PATH_NORMALIZATION_REPORT.md)*）
- [x] `P0-11`：独立 C11 / C++17 调用者 ABI 与导出宏最小原型（不冻结正式 API）。（*`PASS`：Linux ELF `.so`/`.a` 与 Windows `arcx_proto.dll`/`arcx_proto_cpp.dll` 全通过，macOS `.dylib` `DEFERRED` — 见 [`ABI_PROTOTYPE_REPORT.md`](../tests/phase0/reports/ABI_PROTOTYPE_REPORT.md)*）
- [~] `P0-12`：ASan / UBSan / TSan / `clang-tidy` / CTest 统一质量验证流水线。（*`PARTIAL`：`prepare_libarchive.sh` SHA-256 校验、GCC/Clang/ASan+UBSan `16/16`、`clang-tidy` 工具+分类双门禁、7 项故障注入与退出码语义 `selftest` 全过，Windows `.ps1` `12/12` `RC=0`；`./run.sh all` 如实保留 `P0-07` 已知 TSan `libc` 告警并返回 `exit 20` `PARTIAL_KNOWN_TSAN_RISK`，见 [`QUALITY_PIPELINE_REPORT.md`](../tests/phase0/reports/QUALITY_PIPELINE_REPORT.md)*）

**退出条件与当前进展：** Linux + Windows 核心原型、`P0-07` 风险方案与 [`0.1 Core Skeleton` 模块预设计](01-architecture/CORE_SKELETON_DESIGN.md)（`0.1` 不支持多 Context 并发 ZIP 头部操作）均已对齐 v1.0.5，macOS APFS 实卷正式延期（`DEFERRED`）。Phase 0 未解决事项追踪见 [`PHASE0_OPEN_ISSUES.md`](../PHASE0_OPEN_ISSUES.md)（`OPEN-01`–`OPEN-04`），Phase 1 详细任务拆分见 [`PHASE1_IMPLEMENTATION_PLAN.md`](../PHASE1_IMPLEMENTATION_PLAN.md)（`P1-01`–`P1-06`），等待外部独立复审确认是否准许进入 Phase 1（`0.1`）。

## Phase 1 — `0.1` Core Skeleton（`P1-01A` / `P1-02A` / `P1-02B` / `P1-03-01` / `P1-05` 已验收 `PASS`，`P1-03-02` `READY_FOR_INDEPENDENT_REVIEW` [待批准]，`P1-04`/`P1-06` `PLANNED`，详见 [`PHASE1_IMPLEMENTATION_PLAN.md`](../PHASE1_IMPLEMENTATION_PLAN.md)）

- [x] `P1-01`：`CMake + Ninja` 构建体系、静态/动态库、符号隐藏与版本导出模型。（*`P1-01A` `PASS` — Run `47485478667`*）
- [x] `P1-02`：`arcx_context` 生命周期（单线程使用，仅 `request_cancel` 跨线程；禁止多 Context 并发 ZIP 头部）、`arcx_path` / `collision_key` 路径碰撞引擎（`utf8proc 2.12.0`）、错误模型与未冻结 C11 公共 API 草案。（*`P1-02A` `PASS` — Run `47509815775`；`P1-02B` `ACCEPTED / PASS` — Run `48932776888` & `48933248657`，macOS `APFS`/`.dylib` 继续 `DEFERRED`*）
- [~] `P1-03`：`Backend Manager` 静态注册表与四层能力探测框架（含可信度、`UNKNOWN`/`LIMITED`/`UNSUPPORTED`，禁止 `archive_write_disk`/`format_all`/`*_program`）。（*`P1-03-01` 已于 `6335db8`/`433459f` 验收 `8/8 ACCEPTED / PASS` 并关闭 `OPEN-CI-01` 及 **`OPEN-P103-01`（依赖静态构建/链接 `RESOLVED`）**，**`OPEN-P103-02` 严守“Dependency Build Verified ≠ Runtime Capability Proven”（`ENABLE_CNG=ON` 已建，`AES` 运行时能力仍 `TO_VALIDATE`）**；**`P1-03-02` 已完成 `COND-01`–`COND-04` 与 **`D-BM-20`–`D-BM-21`** 收敛（`8c31ba0` Run [`50282925401`](https://github.com/xiaokanchengyang/arcx/actions/runs/50282925401) `8/8 PASS`），并在前置分支 `phase1-p1-03-02-prerequisites`（`85a4a29`/`0379717`/`15e1231`/`5f0d230`/`81636eb`/`1c9bf13`）经 4 个并行独立审查 Subagents（`Agent A/B/C/D`）对第六轮 `1c9bf13` 一致裁定 **`REJECTED`** 后完成 **第七轮 Permit & Shutdown 最终修订**（方案 A 私有 Permit + `kind` + 12 路径、`ARCX_COORD_FINALIZING = 7u` + 内部 Option B1 / 外部 Option A、5 字段谓词、部分原生 `destroy` 失败隔离、Win7+/ARM64/macOS 修正、`T-SYNC-13 A–I` + `13J-1..9` + 场景 `J–O` 均 **`PLANNED`**，并完成 **7.1 对抗性复审（基线 `3442f1f`：Agent A/B/C `APPROVED WITH CONDITIONS`、Agent D `REJECTED`）与最小修订**（[`P1_03_02_ROUND7_1_ADVERSARIAL_REVIEW.md`](../P1_03_02_ROUND7_1_ADVERSARIAL_REVIEW.md)，`13-SD-STEP0`/`13-SD-J..O` 全 **`PLANNED`**，及 **7.2/7.2.1 `QUARANTINED` 方案 A、`Reset` 事务性与 7.3 外部复核准备**（[`P1_03_02_ROUND7_2_QUARANTINE_RESET_REVIEW.md`](../P1_03_02_ROUND7_2_QUARANTINE_RESET_REVIEW.md) 与 [`P1_03_02_ROUND7_2_1_REVIEW.md`](../P1_03_02_ROUND7_2_1_REVIEW.md)，`13-SD-Q1..Q6`/`R1..R9` 全 **`PLANNED`**，非最终开工批准）；`T-CTX-01`–`12`、`T-SYNC-01`–`14` 与 `T-BM-01`–`15` 全数标 `PLANNED`，**已完成 Round 7.3 终审与 `Platform Sync 8.1` 低阶原语实现（Linux `GCC 16.2.1`/`Clang 23.1.7` `13/13`、`ASan+UBSan` `13/13`、零 suppression `TSan` `2/2`、`30/30` ELF；Windows/ARM64/macOS `NOT_RUN` / `DEFERRED`），`8.2`/Coordinator `8.3`/`8.4` 尚未启动**，正式审批仍为 **`API APPROVAL = PENDING_APPROVAL`**、`ARCX_API_FROZEN == 0`、`EXPORT SYMBOLS = 30`、`BACKEND MANAGER C = NOT STARTED`**，见 [`P1_03_02_ROUND7_3_REVIEW.md`](../P1_03_02_ROUND7_3_REVIEW.md)、[`P1_03_02_API_APPROVAL.md`](../P1_03_02_API_APPROVAL.md)、[`P1_03_02_PRE_REVIEW_PACKAGE.md`](../P1_03_02_PRE_REVIEW_PACKAGE.md) 与 [`P1_03_02_PREREQUISITE_REVIEW.md`](../P1_03_02_PREREQUISITE_REVIEW.md)*）
- [ ] `P1-04`：`doctor`、`backends`、`formats` 基础诊断接口实现。
- [x] `P1-05`：零第三方依赖流式严格转义 JSON writer。（*`ACCEPTED / PASS`：最终源码 `c5e8cb7` Run [`49996390293`](https://github.com/xiaokanchengyang/arcx/actions/runs/49996390293) & 收口 `660a7bd` Run [`49998876647`](https://github.com/xiaokanchengyang/arcx/actions/runs/49998876647) 均 `8/8 PASS`，Linux GCC/Clang/ASan+UBSan/TSan 与 Windows MSVC/Clang 实机 `12/12` 全通过并获独立技术批准 — 见 [`P1_05_COMPLETION_REPORT.md`](../P1_05_COMPLETION_REPORT.md)*）
- [ ] `P1-06`：单元测试、C11/C++17 消费者示例、ASan/UBSan 与 CI。

**退出条件：** 能可靠构建、准确报告真实能力、通过 API/ABI smoke test，严格未包含正式压缩/解压/写盘业务实现。

## Phase 2 — `0.2` Read Path & Streaming（`PLANNED`）

- [ ] 白名单格式 `detect` / `list` / `test`（禁用 `format_all`）。
- [ ] 归档条目元数据模型（`arcx_path` 原样保留）。
- [ ] 双状态机读路径（可寻址预扫描 vs 不可寻址 `--stdin` 单遍流式）。
- [ ] 资源限制（条目数、元数据/PAX 头、时间/内存配额）和损坏输入处理。
- [ ] 路径解析器单元测试与攻击样例回归。

**退出条件：** 不可信归档只读与流式检测/列表/测试可控，错误分类与真实输入一致。

## Phase 3 — `0.3` Safe Extraction & Recovery（`PLANNED`）

- [ ] 新建目录 Staging 原子提交与已有目录文件级安全合并。
- [ ] 孤儿 Staging 标记、中断清理与 `PARTIAL_SUCCESS` 结果报告。
- [ ] `no-follow` 安全写盘、符号链接/硬链接默认拒绝与碰撞检测。
- [ ] 多维资源限制与密码回调安全处理。
- [ ] Linux / Windows / macOS 跨平台安全解压回归测试。

**退出条件：** P0 安全测试全通过，所有失败清理与合并语义有实测证据。

## Phase 4 — `0.4` Compression Security & Deterministic Policy（`PLANNED`）

- [ ] 压缩安全流水线（防自递归打包、输入扫描-读取 TOCTOU 校验、符号链接/特殊文件策略）。
- [ ] 裸压缩流（`--stream`）与容器+过滤器创建路径。
- [ ] 确定性规则策略引擎（硬约束过滤 + 规则树 + `explain` / `--dry-run`）。
- [ ] 输出文件安全暂存与原子发布。

**退出条件：** 压缩安全测试全通过，策略严格可解释且相同输入产生相同计划。

## Phase 5 — `0.5` CLI & Packaging Preview（`PLANNED`）

- [ ] 完整 CLI 命令集（`compress`/`extract`/`list`/`test`/`detect`/`doctor`/`formats`/`backends`/`explain`）。
- [ ] `JSON_OUTPUT_SPEC.md` 完整 schema 校验、稳定退出码与 shell completion。
- [ ] 系统依赖模式与便携打包（Linux/Windows/macOS 最小安装包）、SBOM 与校验和。

## Phase 6 — `1.0` Stability（`PLANNED`）

- [ ] 公共 API/ABI 冻结并保留跨版本 consumer 兼容测试。
- [ ] 目标平台 CI 矩阵全绿通过。
- [ ] 安全审计、Fuzz corpus 长期回归与可复现基准报告公开。
- [ ] 安全响应渠道、迁移指南与文档同步就绪。

## 1.0 之后（`DEFERRED`）

- 受控外部后端适配器（通过 `platform/` 进程层）；
- 可选动态插件 ABI（需先有独立 RFC 与两个以上稳定后端经验）；
- 基于实测数据的历史性能校准与评分策略评估；
- 进程外沙箱隔离探索、MCP/GUI/文件管理器集成。

## 明确的停止条件（`DECIDED`）

若 Phase 0 实测证明 `libarchive` 无法关闭隐式外部命令回退、在默认 locale 下存在不可控的编码破坏，或与安全写盘边界的适配成本远超预期，应立即暂停并改用独立解码库组合或调整后端架构（更新 `ADR-0002`/`ADR-0006`），而不是靠脆弱补丁强行推进。
