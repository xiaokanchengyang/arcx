# 后端系统与 `libarchive` 职责边界（v1.0.1）

本文档明确后端适配层的工程职责，重点解决 v1.0.0 中 `libarchive` 写盘职责重叠与隐式外部程序回退风险（见 `ADR-0006`）。

## 1. 角色定位（`DECIDED`）

后端（Backend）是具体归档容器与压缩流编解码器的适配层。**后端只负责格式解析与字节流编解码，绝不决定产品级安全策略，绝不直接向目标目录执行不可信解压写盘，绝不绕过平台层启动外部命令。**

## 2. `libarchive` 职责边界（`DECIDED` / 行为细节 `TO_VALIDATE`）

| 能力领域 | 由谁负责 | 是否使用 `libarchive` 对应模块 | 说明与状态 |
|---|---|---|---|
| **归档格式读取与解码** | `libarchive` (`archive_read_*`) | **是（仅流解码）** | 通过自定义 `open/read/seek/skip/close` 回调读取；通过 `archive_read_next_header` 与 `archive_read_data_block` 向上层吐出条目元数据和字节块 (`DECIDED`) |
| **归档格式封装与压缩流写入** | `libarchive` (`archive_write_*`) | **是（仅流编码）** | 通过自定义 `write` 回调将编解码后的字节流写入 ARCX 管理的临时输出/stdout (`DECIDED`) |
| **解压磁盘写入（文件/目录/链接/权限）** | **ARCX `Security Layer + Platform Layer`** | **严禁使用 `archive_write_disk` / `archive_read_extract*`** | `archive_write_disk` 无法满足 ARCX 的 Staging、全局配额、跨条目碰撞及双平台安全句柄约束 (`DECIDED`) |
| **压缩输入目录遍历与元数据采集** | **ARCX `Compression Security + Platform Layer`** | **禁用 `archive_read_disk` 隐式目录遍历** | 压缩目录必须由 ARCX 自己做物理遍历、文件身份排除（防自递归）与 TOCTOU `fstat` 校验，再手工构造 `archive_entry` 送入 `archive_write_header` (`DECIDED`) |
| **格式嗅探范围** | ARCX 白名单控制 | **禁止调用 `archive_read_support_format_all()`** | 默认仅注册经审计的 P0/Tier-1 格式，避免冷门格式解析器暴露于不可信输入 (`DECIDED`) |
| **外部程序过滤器（`*_program`）** | ARCX `Platform Layer`（若未来启用） | **严禁在 `libarchive` 中启用或触发** | 禁止调用 `archive_read_support_filter_program()` / `archive_write_add_filter_program()`；必须核实缺失原生库时 `libarchive` 是否会通过 `ARCHIVE_WARN` 静默回退到外部命令 (`TO_VALIDATE`, `P0-04`) |

> **关键严谨性声明：** 当前在检查 `/usr/include/archive.h` (v3.8.11) 时确认了 `*_program` 函数与 `ARCHIVE_WARN` 接口的存在，但**不同过滤器（如 `xz`、`zstd`、`lrzip`、`grzip`）在编译期缺失原生依赖时是否自动回退派生外部进程，必须通过 Phase 0 `P0-04` 源码审查与实测确认，不作未验证的绝对假定**（`TO_VALIDATE`）。若确有过滤器存在静默外部回退，引擎适配器必须在探测到缺失原生库且仅剩外部命令回退时，主动禁用该过滤器并将其能力标为 `UNAVAILABLE`。

## 3. 后端类型与演进路线

1. **原生库后端（`DECIDED` 首版核心）：** `libarchive` 为首选候选，按上述严格编解码边界集成。
2. **专用算法直连适配器（`PLANNED` / 视 Phase 0 评估）：** 若 `P0-02`/`P0-03` 发现 `libarchive` 对单流 `zstd` 多线程、内存上限或 ZIP AES 写入存在严重缺失，可增加直接链接 `libzstd` 等轻量原生库的内置适配器。
3. **受控外部进程适配器（`DEFERRED`）：** 首版不作为默认路径；若后续引入（如 7z CLI 扩展支持），必须严格遵守：
   - 禁用 `system()`、`popen()` 与 shell 拼接；
   - 通过 `platform/` 进程适配层以 `argv` 数组 + 独立工作目录 + 环境变量白名单启动；
   - 用 `--` 隔离选项注入，配置 stdout/stderr 内存上限、超时与进程树强杀；
   - 外部工具不可信解压时不得替代 ARCX 的目标路径安全验证。

## 4. 静态注册与后端选择（`DECIDED`）

首版采用静态注册表（见 `ADR-0004`）。后端选择必须位于 Policy Engine 完成硬约束与规则过滤之后——**先确定所需容器/过滤器/流式/加密要求，再选择能真实满足全部条件的后端**，不得先定死默认后端再盲假定支持。
