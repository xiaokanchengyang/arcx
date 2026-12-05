# 开发路线图（v1.0.3）

路线图按风险和基础设施依赖排序，而不是按“看起来有多少功能”排序。版本号仅是规划占位。**Phase 0 所有前置门禁未通过前，不得冻结公共 C API 或进入 `0.1` 业务代码开发。**

## Phase 0 — 设计验证与可行性原型（当前准入门禁，`TO_VALIDATE`）

详细可执行计划见 [`docs/05-quality/PHASE0_VALIDATION.md`](05-quality/PHASE0_VALIDATION.md)。

- [x] `P0-01`：Arch Linux 构建环境与 `CMake` + `Ninja` + `GCC`/`Clang` 依赖就位验证。
- [x] `P0-02`：`libarchive 3.8.11` 核心格式（`tar`、`pax`、`zip`、`7z` 候选）读写对称性与能力边界验证。
- [x] `P0-03`：`gzip`、`zstd`、`xz` 等过滤器及多线程/内存限制参数透传验证。
- [x] `P0-04`：`libarchive` 外部程序调用行为（`*_program` 与缺少库时回退）源码核查与实测验证。（*已完成 `3.8.11` 源码全量审计与 GCC/Clang 独立子进程 `strace` 验证*）
- [x] `P0-05`：ZIP 加密（ZipCrypto vs WinZip AES-128/256）及压缩方法能力验证。（*`PASS` — 见 [`ZIP_COMPRESSION_ENCRYPTION_MATRIX.md`](../tests/phase0/reports/ZIP_COMPRESSION_ENCRYPTION_MATRIX.md)*）
- [x] `P0-06`：I/O 回调取消、阻塞延迟、`archive_errno` 错误粒度映射、超时及 `.tar.gz` 完整性验证。（*`PASS` 含 `TASK-01` 收口 — 见 [`CANCELLATION_AND_ERROR_VALIDATION.md`](../tests/phase0/reports/CANCELLATION_AND_ERROR_VALIDATION.md)*）
- [~] `P0-07`：默认 `"C"` locale 与多 locale 下 `libarchive` 路径解码与线程安全验证。（*`PARTIAL` 含 `TASK-02`/`TASK-03` 收口：PAX 防护已验证，宿主缺 `en_US.UTF-8` 且 TSan 如实保留 ZIP `mktime` `libc` 竞态告警，见 [`LOCALE_AND_PATH_ENCODING.md`](../tests/phase0/reports/LOCALE_AND_PATH_ENCODING.md)*）
- [x] `P0-08`：POSIX 安全文件操作原型（`openat`/`mkdirat`/`O_NOFOLLOW`/`O_EXCL`/`renameat2`、非递归深度防护、10 类攻击与压缩竞态校验）。（*`PASS` — 见 [`POSIX_SAFE_EXTRACTION_VALIDATION.md`](../tests/phase0/reports/POSIX_SAFE_EXTRACTION_VALIDATION.md)*）
- [x] `P0-09`：Windows 文件操作、UTF-16、`\\?\` 长路径、保留名、reparse point 与文件占用锁原型。（*`PASS`：Windows 11 NTFS + LLVM `clang 23.1.4` + 原生 MSVC `cl 19.52.37029` 双通 — 见 [`WINDOWS_SAFETY_AND_NTFS_VALIDATION.md`](../tests/phase0/reports/WINDOWS_SAFETY_AND_NTFS_VALIDATION.md)*）
- [~] `P0-10`：NFC/NFD、大小写碰撞及统一 `arcx_path` 碰撞检测原型。（*`PARTIAL`：`utf8proc 2.12.0` 与 Linux 17 组 × 4 FS 策略 + 真实 Windows NTFS 卷验证通过，待 macOS APFS 实卷验证，见 [`PATH_NORMALIZATION_REPORT.md`](../tests/phase0/reports/PATH_NORMALIZATION_REPORT.md)*）
- [x] `P0-11`：独立 C11 / C++17 调用者 ABI 与导出宏最小原型（不冻结正式 API）。（*`PASS`：Linux ELF `.so`/`.a` 与 Windows `arcx_proto.dll`/`arcx_proto_cpp.dll` 全通过，见 [`ABI_PROTOTYPE_REPORT.md`](../tests/phase0/reports/ABI_PROTOTYPE_REPORT.md) 与 [`p0_11_windows_dll.log`](../tests/phase0/reports/p0_11_windows_dll.log)*）
- [~] `P0-12`：ASan / UBSan / TSan / `clang-tidy` / CTest 统一质量验证流水线。（*`PARTIAL`：GCC/Clang/ASan+UBSan 16/16 通过，TSan 保留 `P0-07` `libc` 告警，见 [`QUALITY_PIPELINE_REPORT.md`](../tests/phase0/reports/QUALITY_PIPELINE_REPORT.md)*）

**退出条件：** 所有标注“开发前置条件 = 是”的 Phase 0 项产出可复现验证报告，并据此更新 `PROJECT_STATUS.md` 与受影响 ADR；确认技术路径无高危阻塞。

## Phase 1 — `0.1` Core Skeleton（`PLANNED`）

- [ ] 构建体系（`CMake + Ninja`、符号导出、静态/动态目标）、版本、日志与错误模型。
- [ ] `arcx_context` 生命周期、`arcx_path` 基础模型与 C/C++ 示例。
- [ ] 静态 backend registry 与四层能力探测框架（含可信度与 `UNKNOWN`）。
- [ ] `doctor`、`backends`、`formats` 初始实现与零依赖流式 JSON writer。
- [ ] 单元测试、CI 与 ASan/UBSan 流水线。

**退出条件：** 能可靠构建、准确报告真实能力、通过 API smoke test。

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
