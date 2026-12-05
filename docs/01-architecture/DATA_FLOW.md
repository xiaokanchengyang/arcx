# 数据流与双模式状态机（v1.0.1）

本文档解决 v1.0.0 中“单一预扫描状态机与真正流式处理冲突”的问题（见 `ADR-0007`）。

## 1. 模式划分原则（`DECIDED`）

不能对所有输入强制“先扫描完整归档再处理”。ARCX 将数据处理按**输入/输出是否可随机访问（Seekable）以及操作语义**划分为两类管线：

| 管线模式 | 适用场景 | 预扫描策略 | 提交/输出策略 | 状态 |
|---|---|---|---|---|
| **Mode S1：可寻址/分阶段安全模式** | 本地常规归档文件解压、磁盘目录压缩、策略 `dry-run` 规划 | 压缩前可枚举输入摘要；解压前可按格式能力或两阶段方式检验中央目录/写入 Staging | 压缩写临时输出后原子发布；解压先 Staging 再按 Mode A/B 提交 | `DECIDED` |
| **Mode S2：单遍流式管道模式** | `--stdin` 输入、`--stdout` 输出、管道流式 `list`/`test`/解压、裸压缩流（`--stream`） | **严禁全包读入内存或全包强制预落盘再开始！** 边读入边进行格式白名单识别、条目头校验与流式处理 | 向 `--stdout` 实时吐出流；若流式解压到磁盘目录，必须逐条目实时执行安全路径/资源/no-follow 校验并写入受限目标或条目级临时文件后立即 rename | `DECIDED` |

> **关键边界：** 当用户以 `--stdin` 解压一个普通 TAR 流到已存在目录时，不能等流读到结尾才写文件（若输入是 100GB 流会失去流式意义），但依然**绝不妥协路径安全**：每个条目在 `archive_read_next_header()` 后立即做路径组件、冲突、配额检验；文件本体先写入同目录隐蔽临时文件 `.arcx.tmp.*`，确认该条目完整读完且未超限后再原子 `renameat` 到正式文件名。若流在中途损坏，此前已校验落盘的完整文件如何处理由 `PARTIAL_SUCCESS` 与恢复策略明确报告（绝不声称完全成功）。

---

## 2. Mode S1 状态机（常规文件压缩与安全解压，`DECIDED`）

### 2.1 压缩（磁盘输入 -> 归档文件）
`CREATED -> INPUT_ENUMERATED -> PLAN_READY -> OUTPUT_STAGED -> WRITING -> FINALIZING -> COMMITTED`

- **INPUT_ENUMERATED：** 物理遍历目录（不跟随外部链接），收集摘要与策略所需结构特征；记录输出排除标识（防止打入自身）。
- **WRITING：** 通过打开的目录句柄 + `O_NOFOLLOW` + `fstat` 核对文件类型与大小，防范扫描到读取间的 TOCTOU 与大小突变（[`COMPRESSION_SECURITY.md`](../03-security/COMPRESSION_SECURITY.md)）。
- **COMMITTED：** 关闭并刷新临时归档，原子 `rename` 到目标输出路径。

### 2.2 解压（归档文件 -> 目标目录）
`CREATED -> INPUT_DETECTED -> PLAN_READY -> STAGING_PREPARED -> EXTRACTING_TO_STAGE -> PRE_COMMIT_VALIDATED -> COMMITTING -> COMMITTED`

- **说明：** 对于如 ZIP 等带中央目录的可寻址格式，可在 `INPUT_DETECTED` 后先做一轮廉价的目录结构与资源上限预检（快速拒绝明显恶意路径或超限总大小）；对于如 `.tar.zst` 等流式封装的本地文件，不强制要求预扫两遍，而是在 `EXTRACTING_TO_STAGE` 中边解码边校验所有安全不变量并写入 Staging。
- **COMMITTING：** 根据目标目录状态执行 [`STAGING_AND_RECOVERY.md`](../03-security/STAGING_AND_RECOVERY.md) 的 **Mode A（新建目录整树切换）** 或 **Mode B（已有目录文件级安全合并）**。

---

## 3. Mode S2 状态机（单遍流式处理，`DECIDED`）

### 3.1 流式读取 / 列表 / 测试 / 解压（`--stdin` 或不可寻址流）
`CREATED -> STREAM_DETECTING -> STREAM_PROCESSING -> STREAM_EOF -> FINALIZED`

- `STREAM_DETECTING`：仅读取少量前导字节（如有限预读缓冲）做白名单格式嗅探；若遇到需要 seek 才能读取末尾中央目录的格式（如某些含尾部修正的非流式 ZIP），若格式不支持流式读（`stream_read == UNSUPPORTED/LIMITED`），立即报错 **`UNSUPPORTED_FORMAT` / `INVALID_ARGUMENT`** 并提示改用文件输入，**不静默将无限 stdin 缓存到磁盘**。
- `STREAM_PROCESSING`：边拉取块边更新资源预算（总字节、条目数、单文件上限、稀疏跨度、时间）；解压写出时使用条目级临时文件 + 校验完成即 `renameat`，避免写出半截受损文件。

### 3.2 流式压缩（`--stdin` 或 `--stdout` 或 `--stream` 裸流）
`CREATED -> STREAM_PLAN_READY -> STREAM_WRITING -> STREAM_FINALIZING -> COMMITTED`

- 若输出到 `--stdout` 且请求容器不支持流式写入（`stream_write != SUPPORTED`，如传统需要回头回填中央目录的后端 ZIP 写实现），在 `STREAM_PLAN_READY` 阶段即刻拒绝并给出解释及备选（如 `tar+zstd` 或裸流 `--stream`），不得生成损坏的 stdout 流。

---

## 4. 终态与中止收敛（`DECIDED`）

任意非终态阶段在遇到错误、安全拒绝、资源超限或取消时，均进入 `ABORTING -> CLEANUP`，最终收敛到以下四个互斥终态之一：

1. `COMMITTED`（对应结果 `SUCCESS`）：全部预期条目成功完成且无未提交残留。
2. `PARTIAL_SUCCESS`：仅当至少部分预期产物已落地最终目标（例如 Mode B 合并中途失败、流式解压中途损坏但前段条目已落盘、或批量操作部分成功）时使用；必须详细报告已落地、失败、跳过和残留路径。
3. `CANCELLED`：由调用方取消且未有部分结果落地（或部分结果已全部安全回滚清理）。
4. `FAILED`：操作失败且无未预期产物残留（或已报告清理失败信息）。

## 5. 关键不变量（`DECIDED`）

- 尚未完成安全路径验证和完整写入校验的文件，绝不能出现在最终目标文件名上。
- 任何写操作都必须受 [`RESOURCE_AND_CONCURRENCY.md`](../03-security/RESOURCE_AND_CONCURRENCY.md) 默认安全限额约束。
- Mode S2 严禁以“先缓存整个 stdin 到临时文件”冒充原生流式支持。
- `PARTIAL_SUCCESS` 绝不允许返回 CLI 退出码 `0`。
