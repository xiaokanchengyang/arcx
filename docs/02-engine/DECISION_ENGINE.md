# 智能决策引擎（v1.0.1）

**重要变更（`ADR-0010`）：** 根据架构审查意见，**正式取消 v1.0.0 中缺乏真实基准支撑的“五维线性加权打分公式”作为首版决策机制**。首版（`0.4`–`1.0`）全面采用**硬约束过滤 + 确定性优先级规则树**；待未来积累足够可复现机器基准数据后，再另行评估是否引入校准评分器（`DEFERRED`）。

## 1. 目标与边界（`DECIDED`）

自动模式不是“猜扩展名”，也不依赖黑箱统计公式，而是依据**用户明确意图、输入抽象特征与当前构建经过验证的能力清单**，通过确定性规则选出最优合法方案，并生成人类及机器可读的决策解释（`DecisionPlan`）。

- **显式优先原则：** 用户显式指定 `--format` 或有效的 `-o <ext>` 时，策略引擎只负责验证约束可行性并选择合理默认级别/后端，**绝不擅自改写用户选择的格式**。
- **不满足即明确报错：** 若用户要求同时满足“需要加密”和“可流式写入 stdout”，或要求当前构建不可用的能力，引擎必须返回明确错误（如 `UNSUPPORTED_FORMAT` / `INVALID_ARGUMENT`）并列出不满足原因与可用替代建议，**严禁静默降级后假装满足请求**。

---

## 2. 输入与输出模型（`DECIDED`）

### 输入
- **输入端点与形态：** 单文件、多文件、目录、`--stdin` 流式输入。
- **输入摘要（不读文件内容猜测业务）：** 文件数量、总字节、符号链接/硬链接/特殊文件存在性（`--stdin` 时无提前目录摘要）。
- **用户策略档位（Profile）：** `portable`、`balanced`、`fast`、`small`、`explicit`。
- **硬约束：** 显式格式、是否要求流式输出（`--stdout`）、是否要求裸流（`--stream`）、是否需要加密（`--encrypt`）、内存/时间/线程上限、允许格式白名单。
- **环境事实：** `Backend Manager` 提供的能力矩阵（仅限 `SUPPORTED` 且高可信度，或明确允许的 `LIMITED` 候选）。

### 输出（`DecisionPlan`）
至少包含：
- `container_format`（容器，无容器裸流时为 `NONE`）与 `compression_filter`；
- `compression_level`、`effective_threads`、`estimated_codec_memory_bytes`；
- `suggested_extension` 与选定 `backend_id`；
- `rule_path`（命中的确定性规则 ID 与判断依据链）；
- `rejected_candidates`（被硬约束或优先级淘汰的候选及明确原因）；
- `assumptions` 与 `warnings`（例如接收方兼容前提、链接元数据丢失提示）。

---

## 3. 首版确定性决策流程（`DECIDED`）

1. **步骤 1 — 硬约束检查与冲突检验：**
   - 检查 `-o` 后缀与 `--format` 是否冲突（冲突即报错 `INVALID_ARGUMENT`）。
   - 检查 `--stream` 仅适用于单一数据流输入（多文件/目录输入不允许直接打成无容器元数据裸流，必须报错提示使用容器）。
   - 检查若启用 `--stdout`，候选组合必须具备 `stream_write == SUPPORTED`。
   - 检查若启用 `--encrypt`，候选组合必须具备安全的 `encryption_write == SUPPORTED`（禁止 ZipCrypto）。
2. **步骤 2 — 候选过滤：**
   - 过滤掉能力状态为 `UNSUPPORTED`、`DISABLED`、`UNAVAILABLE` 或 `UNKNOWN` 的候选组合。
3. **步骤 3 — 确定性优先级规则树（按 Profile）：**
   按输入类型与 Profile 查表，从首选项向备选项依次匹配第一个通过步骤 2 过滤的候选：
   - **`explicit`：** 严格按用户指定容器+过滤器验证；不可用则直接报错。
   - **`portable`（跨桌面生态兼容性优先）：**
     - 多文件/目录/单文件容器：`zip` (Deflate) -> `tar+gzip` -> 报错（说明接收方假定：传统系统自带解压支持 ZIP Deflate）。
     - 若用户强制 `--stream` 单流：`gzip` -> 报错。
   - **`balanced`（现代默认平衡，效率与目录元数据优先）：**
     - 目录/多文件（且无强制老旧桌面兼容要求）：`tar+zstd`（默认中等压缩级别）-> `tar+gzip` -> `zip` (Deflate)。
     - 单文件（未加 `--stream` 保持归档元数据语义）：`tar+zstd` -> `zip` -> `tar+gzip`。
     - 单流（显式 `--stream`）：`zstd` -> `gzip`。
   - **`fast`（吞吐优先，优先支持已验证多线程的现代算法）：**
     - 容器模式：`tar+zstd`（在内存预算允许下启用 `effective_threads > 1`，否则单线程 zstd）-> `tar+lz4` -> `tar+gzip`（低压缩级）-> `zip` (Store/快速 Deflate)。
     - 若用户明确要求高速并行而当前构建均不支持多线程压缩：**明确标注无法并行并在结果/计划中警告，绝不伪称启用了并行**。
   - **`small`（高压缩率优先，受内存/超时预算制约）：**
     - 容器模式：`tar+xz`（受 `max_codec_memory_bytes` 约束）-> `tar+zstd`（高压缩级别）-> `7z`（若读写写能力经验证且符合约束）-> `tar+gzip` (level 9)。
     - 单流（`--stream`）：`xz` -> `zstd`（高压缩级别）-> `gzip`。
4. **步骤 4 — 若所有候选均被硬约束淘汰：**
   - 返回明确的策略不可满足错误（`UNSUPPORTED_FORMAT` 或 `RESOURCE_LIMIT`），输出所有候选被淘汰的具体原因列表。

---

## 4. 未来加权评分模型演进条件（`DEFERRED`）

只有同时满足以下条件时，才考虑通过新 ADR 引入带权重的启发式或基准校准评分：
1. 拥有按 `BENCHMARK_METHODOLOGY.md` 在目标平台上采集的可复现公开数据集测试报告；
2. 用户确实存在跨格式多目标折中诉求且固定规则树无法表达；
3. 评分模型保持 100% 离线确定性，仍完全服从硬约束与可解释输出要求。
