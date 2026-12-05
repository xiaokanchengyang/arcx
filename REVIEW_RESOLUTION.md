# 架构审查意见逐项处理表（REVIEW RESOLUTION）

**依据：** `ARCHITECTURE_REVIEW.md`（对 ARCX Design Pack v1.0.0 的独立工程审查）  
**处理状态说明：**
- **采纳**：已在 v1.0.1 设计文档与 ADR 中落地修订。
- **部分采纳**：采纳核心目标，结合架构边界调整实现口径。
- **需实验验证（`TO_VALIDATE`）**：保留设计约束并列入 `PHASE0_VALIDATION.md`，以实验结果为准。
- **不采纳**：经权衡保持原设计或明确替代理由。

---

## 一、设计冲突与口径不一致处理

| 编号 | 审查发现的问题 | 处理结论 | 理由与修订方案 | 落地文档 |
|---|---|---|---|---|
| C-01 | 流式输入（`stdin`/pipe）与 `DATA_FLOW` 要求全量 `INPUT_SCANNED` / `ENTRIES_SCANNED` 冲突 | **采纳** | 不可寻址流无法两遍扫描，强行全量缓存会破坏流式语义。拆分为“可随机访问/预扫描安全模式”与“不可随机访问/单遍流式管道模式”双状态机。 | `DATA_FLOW.md`, `ADR-0007` |
| C-02 | `libarchive` 外部程序回退与禁止库内非受控外部进程红线冲突 | **采纳 + 需实验验证** | 不假定所有过滤器必然回退，但必须在源码检查与 Phase 0 实测确认所有外部回退路径；引擎层显式禁止调用 `*_program` 并禁用未链接原生库的回退过滤器。 | `BACKEND_SYSTEM.md`, `ADR-0006`, `PHASE0_VALIDATION.md` (P0-04) |
| C-03 | `libarchive` `archive_write_disk` 与自研 `Security Layer` 职责重叠冲突 | **采纳** | 明确 `libarchive` 仅作容器与流编解码器，禁止使用 `archive_write_disk` 处理不可信归档写盘；磁盘安全操作全部由 ARCX `Security Layer + Platform Layer` 承担。 | `ARCHITECTURE.md`, `BACKEND_SYSTEM.md`, `SECURITY_DESIGN.md`, `ADR-0006` |
| C-04 | 显式 `-o` 扩展名与显式 `--format` 冲突处理口径不一致 | **采纳** | 统一口径：两者冲突属于参数语义矛盾，默认直接报错（`INVALID_ARGUMENT`），不静默猜测覆盖；仅当不指定 `-o` 或扩展名与 `--format` 一致（或显式启用 `--force-format-extension` 预留策略前严格报错）才执行。首版统一报参数冲突。 | `CLI_SPEC.md`, `REQUIREMENTS.md` |
| C-05 | `--stream` 在裸压缩流与 `stdin`/`stdout` 间双义 | **采纳** | 将 `--stream` 严格限定为“裸压缩流（raw compressed stream，无容器条目元数据）”，引入独立的 `--stdin` 与 `--stdout` 指定 I/O 端点。 | `CLI_SPEC.md`, `FORMAT_SUPPORT.md`, `ADR-0007` |
| C-06 | `DATA_FLOW` 允许 `PARTIAL`，但 `ERROR_MODEL` 退出码表缺失 | **部分采纳** | 将 `PARTIAL_SUCCESS` 定义为**操作结果状态（`arcx_result_status`）**而非单一底层错误类别，同时在 CLI 退出码映射表中为其分配独立非零退出码（建议 `12`），保留各失败项的具体错误类别列表。 | `ERROR_MODEL.md`, `API_DESIGN.md`, `CLI_SPEC.md` |
| C-07 | `API_DESIGN` 中成功态 `warnings` 归属与两段式 `plan` 适用范围不清 | **采纳** | 明确：仅 `compress`/`extract` 等需要策略规划或预览的操作支持 `plan -> execute`，`list`/`test`/`detect`/`doctor` 可直调单步接口；`SUCCESS` / `PARTIAL_SUCCESS` 的 warnings 统一归入 `arcx_operation_result`，`out_error` 仅在操作整体失败或部分失败需要顶层错误摘要时返回（或在 result 内附带条目级错误列表）。 | `API_DESIGN.md`, `ERROR_MODEL.md` |
| C-08 | 文档假定 `CMake + Ninja + Clang`，但本机实测缺省 | **采纳** | 在 `PROJECT_STATUS.md` 如实记录本机缺口，并将 `CMake + Ninja + GCC/Clang` 环境准备作为 `PHASE0_VALIDATION.md` 第一项前置门禁。 | `PROJECT_STATUS.md`, `PHASE0_VALIDATION.md` (P0-01) |
| C-09 | `MANIFEST.md` 未说明自身与 `SHA256SUMS.txt` 范围 | **采纳** | 更新 `MANIFEST.md` 纳入全部新增文件，并显式标注 `MANIFEST.md` 自身与 `SHA256SUMS.txt` 的校验口径。 | `MANIFEST.md` |

---

## 二、技术风险、跨平台风险与依赖可行性处理

| 编号 | 审查发现的问题 | 处理结论 | 理由与修订方案 | 落地文档 |
|---|---|---|---|---|
| T-01 | `libarchive` 缺乏通用运行时能力自省 API | **采纳 + 需实验验证** | 重新设计 `CAPABILITY_MODEL.md`，将能力探测拆分为编译期宏、运行时接口/版本字符串、版本映射表、受控微型实测探针四层来源，并新增“可信度等级”与 `UNKNOWN` 降级原则。 | `CAPABILITY_MODEL.md`, `PHASE0_VALIDATION.md` (P0-02, P0-03, P0-05) |
| T-02 | `libarchive` 错误码过粗，难区分 `INVALID_ARCHIVE` 与 `UNSUPPORTED_FORMAT` | **需实验验证** | 不提前做出虚假保证；在 `ERROR_MODEL.md` 标记该映射为 `TO_VALIDATE`，并安排 P0-02/P0-06 采集常见损坏与未支持算法的真实返回码与文本模式。 | `ERROR_MODEL.md`, `PHASE0_VALIDATION.md` |
| T-03 | 阻塞式编解码调用下协作取消与超时无法及时中断 | **采纳** | 诚实修正取消边界承诺：通过自定义 I/O 回调与检查点中断 I/O 驱动型等待，但明确**不承诺能即时打断底层压缩算法内部不可中断的纯 CPU 运算循环**（超时监控需区分协同检查点与外部进程强杀）。 | `RESOURCE_AND_CONCURRENCY.md`, `API_DESIGN.md`, `PHASE0_VALIDATION.md` (P0-06) |
| T-04 | 已有非空目录无法通过一次 `rename` 原子提交 | **采纳** | 撤销模糊的整包原子替代暗示。明确区分：1) 新建/空目标目录可走同文件系统 Staging + 单次 `rename` 原子提交；2) 已有非空目录采用安全文件级临时文件 + `rename` 合并，明确声明中途失败非全目录原子并给出恢复/报告规则。 | `STAGING_AND_RECOVERY.md`, `SECURITY_DESIGN.md`, `ADR-0008` |
| T-05 | 策略引擎五维线性打分无真实数据支撑 | **采纳** | 取消首版五维线性加权打分公式，改为硬约束过滤 + 确定性优先级规则树 + 显式格式优先；未满足条件则明确报错。保留未来在充足实测基准后评估评分模型的扩展口。 | `DECISION_ENGINE.md`, `ADR-0010` |
| T-06 | `libarchive` 默认 `format_all` 扩大攻击面 & `locale` 依赖隐患 | **采纳 + 需实验验证** | 禁止对不可信归档调用 `archive_read_support_format_all()`，改为分等级格式白名单；禁止库内调用 `setlocale()`，并在 P0-07 专门验证默认 `"C"` locale 下多语言路径与线程安全性。 | `BACKEND_SYSTEM.md`, `SECURITY_DESIGN.md`, `RESOURCE_AND_CONCURRENCY.md`, `PHASE0_VALIDATION.md` (P0-07) |
| T-07 | 公共 C API 在验证前冻结风险 | **采纳** | 在 `API_DESIGN.md`、`ABI_STABILITY.md` 与 `BUILD_AND_ABI_EXPORTS.md` 中显式标记：`PHASE0_VALIDATION.md` 全部通过前，公共头文件仍属草案，严禁冻结 ABI。 | `API_DESIGN.md`, `ABI_STABILITY.md` |
| T-08 | Windows 长路径/保留名/重解析点/文件占用锁 & macOS APFS NFD/NFC 碰撞 | **采纳 + 需实验验证** | 新增 `UNICODE_AND_PATHS.md` 与 `STAGING_AND_RECOVERY.md` 系统化建模，并设计 P0-08、P0-09、P0-10 原型验证 POSIX、Windows、APFS 差异。 | `UNICODE_AND_PATHS.md`, `CROSS_PLATFORM.md`, `PHASE0_VALIDATION.md` |
| T-09 | C11 `<threads.h>`/`<stdatomic.h>` 在 MSVC/跨平台上的可选性风险 | **采纳** | 明确并发原语与原子统计封装进入 `platform/` 适配层，不让核心业务直接强依赖 C11 `<threads.h>`。 | `CROSS_PLATFORM.md`, `RESOURCE_AND_CONCURRENCY.md` |

---

## 三、缺失关键设计补充处理

| 编号 | 缺失项 | 处理结论 | 修订方案 | 落地文档 |
|---|---|---|---|---|
| M-01 | 统一路径数据结构与非 UTF-8 / Unicode 模型 | **采纳** | 设计 `arcx_path`（原始字节+长度、编码标签、安全展示 UTF-8），严禁破坏性全局 NFC/NFD 改写，碰撞检测与存储语义解耦。 | `UNICODE_AND_PATHS.md`, `API_DESIGN.md`, `ADR-0009` |
| M-02 | 压缩过程安全模型 | **采纳** | 补全符号链接跟随策略、扫描-读取 TOCTOU 防护（基于打开后的 fd/句柄 `fstat` 校验）、防自我递归打包（`st_dev`+`st_ino`/文件 ID）、硬链接/稀疏/特殊文件处理、深度与数量限额、读取中文件长度变动处理。 | `COMPRESSION_SECURITY.md`, `THREAT_MODEL.md` |
| M-03 | Staging 选址、`SIGKILL`/断电残留清理 | **采纳** | 定义同挂载点 `.arcx-staging-<pid>-<rand>` 命名、元数据标记文件、只读父目录回退提示、以及显式与受控孤儿清理策略。 | `STAGING_AND_RECOVERY.md` |
| M-04 | 加密与密码模型 | **采纳** | 补全 `arcx_passphrase_callback` 契约、密码内存安全清零、错误重试上限、ZipCrypto 弱加密拒绝/警示策略、7z 头部加密行为定义。 | `ENCRYPTION_DESIGN.md`, `API_DESIGN.md` |
| M-05 | 完整资源限制与并发内存预算 | **采纳** | 覆盖条目数、单文件/总大小、路径长/深、PAX 元数据大小、稀疏逻辑大小、算法内存、CPU/墙钟超时、并发线程内存预算乘数。 | `RESOURCE_AND_CONCURRENCY.md` |
| M-06 | JSON Schema 与序列化方案 | **采纳** | 补齐全部子命令 JSON Schema 规范，决定自研零依赖流式严格转义 JSON writer，暂不引入外部 JSON 解析/生成库。 | `JSON_OUTPUT_SPEC.md`, `DEPENDENCY_POLICY.md` |
| M-07 | 构建系统导出宏、符号版本与包导出 | **采纳** | 新增 CMake 目标、导出宏 `ARCX_API`、符号可见性、Linux version script、Windows DLL import lib 与 `pkg-config` 规范。 | `BUILD_AND_ABI_EXPORTS.md`, `ABI_STABILITY.md` |
| M-08 | Unicode 库与间接加密依赖评估 | **采纳** | 在 `DEPENDENCY_POLICY.md` 补充 Unicode 规范化方案选型（待评估轻量表/OS API/`utf8proc`）与间接加密库（OpenSSL/mbedTLS/WinCNG）许可与体积审查。 | `DEPENDENCY_POLICY.md`, `UNICODE_AND_PATHS.md` |

---

## 四、不采纳或延后的审查延伸项说明

| 审查点/潜在建议 | 处理结论 | 理由 |
|---|---|---|
| 是否在首版引入独立进程沙箱（如 seccomp/sandbox）运行 `libarchive` 解析器？ | **暂缓 (`DEFERRED`)** | 在跨平台 C11 库（需被第三方程序直接链接嵌入）内由库擅自创建隔离工作进程或安装 `seccomp` 过滤器极易破坏宿主程序运行模型（如信号、线程、内存模型与权限）。首版先通过**关闭 `format_all` 白名单探测 + 严格资源限额 + Fuzzing** 降低风险；跨进程沙箱列为后续可选安全增强。 |
| 是否用 Rust/其他内存安全语言替代 C11 核心？ | **不采纳 (`NON_GOAL` / 维持 `ADR-0001`)** | 保持 `ADR-0001` 决定：项目定位即为纯 C11 可嵌入核心引擎，通过严格模块化、静态分析、Fuzz 与 ASan/UBSan 保障安全。 |
| 是否在首版即实现历史性能数据库与自适应校准？ | **暂缓 (`DEFERRED`)** | 保持 v1.0.0 边界与 `ADR-0010`，先确保可解释确定性规则与 Phase 0 稳定，待后续有真实可复现基准数据集后再评估。 |
