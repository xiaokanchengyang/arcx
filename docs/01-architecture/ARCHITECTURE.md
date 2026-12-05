# 总体架构（v1.0.5）

> `0.1 Core Skeleton` 十模块接口、依赖 DAG、线程边界与错误/取消传播详细预设计见 [`CORE_SKELETON_DESIGN.md`](CORE_SKELETON_DESIGN.md)，`0.1` 开工任务拆分见 [`PHASE1_IMPLEMENTATION_PLAN.md`](../../PHASE1_IMPLEMENTATION_PLAN.md)（当前均未正式编码，公共 C API 未冻结）。

## 1. 架构原则（`DECIDED`）

- 核心逻辑（`libarcx`）不依赖 CLI。
- 公共 API 不暴露 `libarchive` 等第三方后端类型或平台原生句柄。
- **`libarchive` 职责严格限定为格式解析与流编解码：** 禁止使用 `archive_write_disk` 写盘；所有路径安全校验、磁盘写入、Staging 与提交均由 ARCX `Security Layer + Platform Layer` 承担（`ADR-0006`）。
- 禁止调用 `archive_read_support_format_all()` 对不可信输入开放全格式解析面；禁止库内触发外部程序回退。
- 所有后端能力按操作与可信度报告，不得将 `UNKNOWN` 视为 `SUPPORTED`。
- 支持**随机访问预扫描/Staging 模式**与**真实单遍流式管道模式**，不为了预扫描而破坏流式输入输出（`ADR-0007`）。
- 平台差异集中于 `platform/` 适配层封装。

## 2. 分层架构图（`DECIDED`）

```text
Applications / arcx CLI (参数解析、TTY交互、JSON/人类输出)
        |
        v
Public C API (libarcx: Opaque Handles + arcx_path_view + Result/Error)
        |
        +-- Operation Context / Cancellation / Progress / Passphrase / Limits
        |
        +-- Policy Engine (硬约束过滤 + 确定性规则决策树 -> DecisionPlan)
        |
        +-- Format & Signature Detection (白名单魔数 + 受控解析探测)
        |
        +-- Security Layer (Compression Security / Extraction Path & Collision / Staging & Commit)
        |
        +-- Backend Manager (四层能力探测 + 可信度 + 静态适配器注册表)
                |
                +-- Codec Adapter: libarchive (仅流编解码/格式解析；0.1 单上下文基线，0.2+ ZIP 并发锁 TO_VALIDATE)
                +-- Controlled External Process Adapter (DEFERRED, 仅经 platform/)
        |
        +-- Platform Abstraction (POSIX / Windows / macOS: dirfd/Handle, 进程, 原子操作, 并发原语)
```

## 3. 模块职责（`DECIDED`）

### Public API（`include/arcx/`）
提供不透明句柄、版本化配置结构、统一路径视图 `arcx_path_view`、结果对象与错误对象。Phase 0 验证完成前不冻结 ABI（详见 [`API_DESIGN.md`](API_DESIGN.md) 与 [`BUILD_AND_ABI_EXPORTS.md`](BUILD_AND_ABI_EXPORTS.md)）。

### Operation Context
持有单次操作上下文：输入/输出描述、策略选项、资源预算（[`RESOURCE_AND_CONCURRENCY.md`](../03-security/RESOURCE_AND_CONCURRENCY.md)）、密码回调、取消状态与诊断警告列表。单个 `context` 非线程安全，不共享全局可变操作状态。

### Detection
结合白名单魔数/结构探测与用户显式格式约束。扩展名仅是提示；**严禁为探测而放开冷门高危格式解析器**。

### Policy Engine
首版采用确定性硬约束过滤与规则决策树（见 [`DECISION_ENGINE.md`](../02-engine/DECISION_ENGINE.md) 与 `ADR-0010`），不直接执行 I/O，输出可解释的 `DecisionPlan` 或明确不满足原因。

### Security Layer
统一负责：
- **解压侧：** `arcx_path` 解析、目标文件系统碰撞检测、目录句柄相对安全建文件、Staging 与分级提交/恢复（[`STAGING_AND_RECOVERY.md`](../03-security/STAGING_AND_RECOVERY.md)）。
- **压缩侧：** 物理目录遍历、防自递归打包（文件 ID 排除）、TOCTOU 句柄校验、特殊文件控制（[`COMPRESSION_SECURITY.md`](../03-security/COMPRESSION_SECURITY.md)）。

### Backend Manager & Codec Adapters
维护静态注册的后端适配器及其多维能力表与可信度标签（[`CAPABILITY_MODEL.md`](../02-engine/CAPABILITY_MODEL.md)）。适配器只负责“容器/过滤器字节流 ↔ 引擎内存缓冲/条目事件”转换，通过 ARCX 传入的自定义 I/O 回调读写，不自行操作目标目录文件系统，也不经 shell 派生外部工具。

### Platform Layer
集中封装 POSIX (`openat`/`mkdirat`/`renameat`/`O_NOFOLLOW`)、Windows (`CreateFileW`/`FILE_FLAG_OPEN_REPARSE_POINT`/UTF-16/`\\?\`)、macOS APFS 特性、受控进程启动（`DEFERRED`）、安全清零、高精度单调时钟与原子/互斥原语。

## 4. 关键数据模型（`DECIDED` / `PLANNED`）

- `arcx_path_view`：原始字节、长度、编码类型与安全展示 UTF-8。
- `ArchiveFormat` / `CompressionFilter` / `StreamKind`（区分容器、过滤器与裸压缩流）。
- `Operation`：`compress` / `extract` / `list` / `test` / `detect` / `doctor`。
- `Capability`：含操作支持状态与**可信度来源**。
- `DecisionPlan`：确定性规则方案、约束检查记录、备选方案及警告。
- `OperationResult`：终态（含 `SUCCESS` / `PARTIAL_SUCCESS` / `FAILED` / `CANCELLED`）、产物、已提交/失败/跳过清单、残留 staging 路径、警告与统计。

## 5. 建议源码目录布局（`PLANNED`）

```text
include/arcx/              # 公共 C11/C++ 兼容头文件与导出宏
src/libarcx/core/          # context、生命周期、结果、错误模型、json_writer
src/libarcx/path/          # arcx_path 组件解析、Unicode 碰撞键
src/libarcx/detect/        # 白名单签名探测
src/libarcx/policy/        # 确定性规则树与计划解释
src/libarcx/capability/    # 能力数据模型与探针框架
src/libarcx/backend/       # 后端管理器与 libarchive 编解码适配器
src/libarcx/security/      # 解压/压缩安全校验、资源计数、staging/recovery
src/libarcx/platform/      # posix / win32 / macos 平台适配
src/cli/                   # CLI 参数解析、交互与 JSON/文本渲染
tests/                     # unit / contract / integration / security / fuzz / abi
benchmarks/                # 公平基准数据集与测量脚本
packaging/                 # CMake package, pkg-config, distro, installers, SBOM
```

## 6. 首版明确不做（`NON_GOAL` / `DEFERRED`）

不实现第三方动态插件 ABI（`DEFERRED`）、不实现归档原地随机修改（`NON_GOAL`）、不做网络下载/云同步（`NON_GOAL`）、不引入进程外沙箱守护进程（`DEFERRED`）、不做黑箱性能打分（`DEFERRED`）、不内置 MCP/GUI（`DEFERRED`）。
