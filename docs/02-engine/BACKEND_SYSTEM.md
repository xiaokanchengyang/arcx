# 后端系统与 `libarchive` 职责边界（v1.0.5）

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
| **外部程序过滤器（`*_program`）** | ARCX `Platform Layer`（若未来启用） | **严禁在 `libarchive` 中启用或触发** | 禁止调用 `archive_*_program()`；`P0-04` 已通过 `3.8.11` 源码审计与 `strace` 验证双锁守卫阻断隐式回退（**`PASS`**） |

> **Phase 0 `P0-04` 实测验证说明：** 源码全路径确认 `libarchive 3.8.11` 仅通过 `__archive_create_child()` 派生外部进程；引擎适配器必须严格遵循双锁守卫（禁用 `filter_all`/`by_name`/`by_ext`/`*_program`/`lrzip`/`grzip` + 前置检查 `archive_*_version() != NULL` + 注册非 `ARCHIVE_OK` 立即销毁句柄），并将缺失原生库的过滤器标为 `UNAVAILABLE`。

## 2.1 `libarchive` 线程安全与 `0.1` / `0.2+` ZIP 并发契约

- **宿主前置约束（`DECIDED`）：** `libarchive` 适配器不得调用 `setlocale()`；宿主进程在任意 `libarcx` 运行期间严禁并发修改 `TZ` 或 `LC_CTYPE`（[`RESOURCE_AND_CONCURRENCY.md`](../03-security/RESOURCE_AND_CONCURRENCY.md)）。
- **`0.1 Core Skeleton` 契约（`DECIDED` 范围边界）：** `0.1` 不支持也不宣称支持多 `arcx_context` 并发执行 ZIP 头部操作（`archive_read_next_header()` / `archive_write_header()` 调用 `archive_time.c:80,102` `mktime()`/`localtime_r()` 触发 `P0-07` `libc` TSan 竞态）；初始 `tzset()` 预热处于 **`TO_VALIDATE`**，不得视为已消除竞态或标为 `PASS`。
- **`0.2+` 并发升级门禁（`PLANNED` / `TO_VALIDATE`）：** 仅在 `Backend Manager` 通过 `platform/` 原语为 `libarchive` 适配器单例加装 **`arcx_zip_tz_mutex`**（仅包裹 ZIP 头部 `read_next_header` / `write_header`，不阻塞 `data_block` 流与 `tar`/`pax`），并在零 suppression 下通过 Clang TSan + 插桩 `libarchive` 全绿回归（`exit=0`）后，才允许在 `0.2+` 开放并发 ZIP 支持。

## 3. 后端类型与演进路线

1. **原生库后端（`DECIDED` 首版核心）：** `libarchive` 为首选候选，按上述严格编解码边界集成。
2. **专用算法直连适配器（`PLANNED` / `0.1+` 演进候选）：** `P0-02`/`P0-03`/`P0-05` 已实测确认 `archive_read_set_filter_option()` 为空桩（`XZ`/`LZMA` 硬编码 `LZMA_MEMLIMIT = UINT64_MAX`、`Zstd` 固定 `128 MiB` 解压窗口不可下调）且 `0.1` 加密写入保守禁用（`DISABLED`）；后续若需硬性 `max_codec_memory_bytes` 下限控制或专属多线程控制，可增加直接链接 `libzstd` 等轻量原生库的内置适配器。
3. **受控外部进程适配器（`DEFERRED`）：** 首版不作为默认路径；若后续引入（如 7z CLI 扩展支持），必须严格遵守：
   - 禁用 `system()`、`popen()` 与 shell 拼接；
   - 通过 `platform/` 进程适配层以 `argv` 数组 + 独立工作目录 + 环境变量白名单启动；
   - 用 `--` 隔离选项注入，配置 stdout/stderr 内存上限、超时与进程树强杀；
   - 外部工具不可信解压时不得替代 ARCX 的目标路径安全验证。

## 4. 静态注册与后端选择（`DECIDED`）

首版采用静态注册表（见 `ADR-0004`）。后端选择必须位于 Policy Engine 完成硬约束与规则过滤之后——**先确定所需容器/过滤器/流式/加密要求，再选择能真实满足全部条件的后端**，不得先定死默认后端再盲假定支持。
