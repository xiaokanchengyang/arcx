# ARCX Agent / Contributor Rules (v0.1.0-pre / Phase 1 Review Prep)

本文件是 AI 编程代理（包括 Antigravity CLI）和人类贡献者共同遵守的仓库级规则。它不授权代理自行扩大需求、绕过独立审批门禁、提前扩展公共 API 或修改已验收基线代码。

## 1. 项目目标与基线

ARCX 是 C11 归档处理引擎。`libarcx` 是产品核心，`arcx` CLI 是消费者。不得把项目简化成对 `tar`、`zip`、`7z` 命令的薄包装。

- **当前基线（`ARCX_API_FROZEN == 0`，精确导出 `30/30` 符号）：**
  - **已验收模块（`ACCEPTED / PASS`，禁止顺手重构）：** `P1-01A`（CMake/Ninja/导出骨架）、`P1-02A`（Context/Error/Cancel/`platform/`）、`P1-02B`（`utf8proc 2.12.0` Path Engine）、`P1-03-01`（`libarchive 3.8.11` 静态依赖集成）、`P1-05`（内部流式 JSON Writer）；
  - **当前门禁（`READY_FOR_INDEPENDENT_REVIEW` / `API APPROVAL = PENDING_APPROVAL`）：** `P1-03-02`（Backend Manager API 与 L1–L4 探测设计）已完成 `D-BM-01`–`D-BM-21` 与 `COND-01`–`COND-04` 收敛，**未获正式批准前严禁创建 `include/arcx/capability.h`、`src/libarcx/backend/`、`src/libarcx/capability/` 或修改 `libarcx.map`（30 符号）/ `ARCX_API_FROZEN`（0）**；
  - **尚未启动：** `P1-04` CLI、`P1-06` 集成收口，以及 `0.2+` 实际归档读写/压缩/解压/安全写盘业务。

## 2. 开发前必须做的事

1. 阅读 `README.md`、`AGENTS.md`、`docs/PROJECT_STATUS.md`、`PHASE1_IMPLEMENTATION_PLAN.md`、`docs/README.md` 与对应模块设计文档。
2. 检查所涉设计条款的状态标签（`DECIDED` / `PLANNED` / `TO_VALIDATE` / `DEFERRED` / `NON_GOAL` / `ACCEPTED / PASS` / `PENDING_APPROVAL`）；尚未执行的测试必须标为 **`PLANNED`**，严禁未测标 `PASS`。
3. 确认改动属于哪个任务（`P1-01`–`P1-06`）、需求编号及对应 ADR（`ADR-0001` 至 `ADR-0012`）。
4. 涉及公共 ABI、导出符号、安全默认值、后端职责边界、路径模型或依赖许可的改动，必须先更新设计文档/审批包或追加 ADR 并获得批准，严禁私自改写 `libarcx.map` 或 `ARCX_API_FROZEN`。
5. 先写或对齐测试矩阵，再实现核心逻辑；`1.0` 发布与 Phase 6 前严禁冻结公共 C API（`ARCX_API_FROZEN == 0`）。

## 3. 不可违反的工程规则

- **语言与核心边界：** 使用 C11；不得无理由引入 C++、Rust 或运行时脚本语言作为核心实现。
- **严禁隐式外部进程：** 不得在库代码中调用 `system()`、`popen()` 或拼接 shell 命令；必须显式屏蔽或验证阻止 `libarchive` 的 `*_program` 外部过滤器及外部命令回退；所有受控外部程序只能通过 `platform/` 进程适配层以 `argv` 数组启动，具备环境白名单、超时与进程树终止能力。
- **libarchive 职责隔离：** `libarchive` 仅作为格式与数据流编解码器使用；**禁止**使用 `archive_write_disk` 执行不可信归档写盘，**禁止**调用 `archive_read_support_format_all()` 对不可信输入开放全格式解析面。
- **格式与能力诚实：** 不得把文件名后缀当作可信格式证明；不得只用“格式 supported”表示能力，必须按操作拆分并记录探测来源与可信度，不得将 `UNKNOWN` 当成 `SUPPORTED`。
- **流式与预扫描隔离：** 不得为了全量预扫描而将不可寻址的 `stdin`/pipe 流整包读入内存或破坏真正的单遍流式处理；同时不得把 `--stream`（裸压缩流）与 `--stdin`/`--stdout`（I/O 端点）混为一谈。
- **统一路径与安全读写：** 解压与压缩路径必须使用统一 `arcx_path` 模型，保留原始字节与长度，禁止全局破坏性 Unicode 规范化；禁止直接拼接目标目录与归档路径后写入；解压必须使用基于已打开目录句柄的相对安全操作与 `no-follow` 检查。
- **诚实的提交语义：** 新建/空目录可使用 staging 目录原子提交；已有非空目录只能执行明确的文件级安全合并，严禁宣称已有非空目录可通过单次 `rename` 完成整包原子提交。
- **压缩侧安全：** 压缩时必须防自身输出递归（基于文件唯一标识如 `st_dev`+`st_ino`）、防遍历期间 TOCTOU、受控处理符号链接与特殊文件。
- **ABI 与内存安全：** 不得在公共头文件暴露 `libarchive` 等第三方类型、编译器私有扩展或平台句柄；不得向调用方返回内部临时缓冲区指针；所有错误、警告与 `PARTIAL_SUCCESS` 结果必须显式报告，不得静默吞掉。
- **证据驱动：** 不得在没有基准或实测前宣称“更快”“更安全”“全格式支持”。

## 4. 代码风格

- 使用明确的类型、短函数、单一职责和可追踪的错误路径。
- 所有资源采用单一清理出口（`goto cleanup`）或等价的结构化清理方式。
- 输入长度、整数转换、缓冲区大小、路径深度与字节累加必须使用防溢出检查。
- 避免隐式全局状态（特别注意避免依赖或修改进程全局 `locale`）；每个操作持有独立 `arcx_context`。
- 公共函数必须有文档注释；复杂安全逻辑必须说明不变量与 TOCTOU 防护假设。
- 代码注释解释“为什么”，不要复述代码做什么。

## 5. 测试门槛

- 新增行为必须有单元测试；跨模块行为必须有集成测试。
- 解压安全测试必须覆盖路径穿越、绝对路径、盘符/UNC、预设外部 symlink、归档内符号链接/硬链接、重复路径、大小写碰撞、NFC/NFD 碰撞、保留名、特殊文件与多维资源炸弹。
- 压缩安全测试必须覆盖符号链接防逃逸、自我归档排除、文件扫描与读取间修改/截断/类型突变。
- 后端能力改动必须更新能力探测逻辑、可信度标记与环境探针测试。
- 修复 bug 时必须先添加最小复现回归用例。

## 6. 依赖与构建管理

- 构建基线为 `CMake + Ninja`；导出符号与可见性需遵循 `docs/01-architecture/BUILD_AND_ABI_EXPORTS.md`。
- 新依赖必须说明用途、许可证、维护状态、平台覆盖、静态/动态链接影响和替代方案；不得在运行时静默下载依赖。

## 7. 提交前检查与代理行为

- 至少运行格式化、静态检查、CTest、导出符号审计与消费者烟雾测试（`-std=c11`/`-std=c++17`，含 `-Werror`/`/WX`、ASan+UBSan 及 **零 suppression TSan**）；未执行的平台或测试用例必须明确标为 `PLANNED`/`DEFERRED`/`TO_VALIDATE`。
- 代理严禁绕过 `P1-03-02` 审批门禁提前实现 Backend Manager、扩充公共导出符号、改动已验收 `P1-02B`/`P1-03-01`/`P1-05` 源码、通过弱化断言或 TSan suppression 制造 `PASS`，或未经确认执行破坏性操作。
