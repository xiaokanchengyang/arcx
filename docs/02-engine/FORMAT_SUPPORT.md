# 格式支持与分层策略（v1.0.1）

## 1. 三层模型（`DECIDED`）

必须严格区分以下三个概念，API、策略引擎与 CLI 均不得混为一谈：
1. **容器格式（Container）：** 组织多个条目、目录结构与元数据，如 `tar`、`pax`、`zip`、`7z`。
2. **压缩过滤器（Filter）：** 对完整字节流做无损编码，如 `gzip`、`zstd`、`xz`、`bzip2`、`lz4`。
3. **裸压缩流（Raw Compressed Stream）：** 仅编码单一未分包数据流，**不含目录树或条目文件名/权限元数据**（如单独的 `.zst`、`.gz`、`.xz`）。

## 2. `--stream` 与 `--stdin`/`--stdout` 的边界统一（`DECIDED`）

消除 v1.0.0 中关于“stream”的双义性：
- **`--stream`（格式语义）：** 显式指示生成或解析**裸压缩流**（不套 TAR/ZIP 等容器）。仅对单一输入文件或 `--stdin` 数据流有效；若对多文件或目录传入 `--stream`，立即报错 `INVALID_ARGUMENT`。
- **`--stdin` / `--stdout`（I/O 端点语义）：** 指示从标准输入读取或向标准输出写出字节流（见 `CLI_SPEC.md` 与 `ADR-0007`）。`--stdin`/`--stdout` 默认仍可承载完整容器流（如 `tar+zstd`），配合 `--stream` 则为裸压缩流（如纯 `zstd`）。

## 3. 格式安全分级与候选范围（`DECIDED` 策略 / `TO_VALIDATE` 能力）

为避免默认开启 `archive_read_support_format_all()` 与 `archive_read_support_filter_all()` 导致冷门格式或外部程序回退成为攻击面，ARCX 将格式按安全审计与工程优先级分级：

| 分级 | 候选容器 / 过滤器 | 用途与定位 | 自动嗅探与实测边界 | 状态 |
|---|---|---|---|---|
| **Tier-1（P0 核心）** | 容器：`tar` / `pax`、`zip`；过滤器：`gzip`、`zstd`、`xz`（读/写逐一验证） | 覆盖绝大多数日常跨平台打包与分发需求 | **允许进入默认安全探测白名单**（注：`P0-02`–`P0-12` 含 `TASK-01`..`03` 已实证：`tar_ustar` 不适合作默认写入，`pax_restricted` 在 `"C"` locale 下禁调 `update_pathname_utf8`（须用只读 `CODESET` + 分层守卫防 `SIGSEGV`）；`zip_streamable` Data Descriptor 下头部无尺寸属 `LIMITED`；`zip_zstd`/AES 不兼容 `unzip 6.00`；经 `libarchive` 路径 `xz` 解压内存限额为 `UNSUPPORTED`、`zstd` 为固定 128 MiB `LIMITED`、`gzip` 跳过 CRC32/ISIZE（`archive_read_support_filter_gzip.c:365,426`），严格校验模式须走 ARCX `zlib(15+16)` 旁路+排空） | `PLANNED` / Linux 端 Phase 0 验证完成 |
| **Tier-2（P1 兼容）** | 过滤器：`bzip2`、`lz4`；容器：`7z` | 兼容已有历史包与高压缩生态 | 需经 Phase 0/P1 安全与许可核验后再纳入探测；`P0-02`/`P0-03` 已实证 `7z` `stream_read` 为 `UNSUPPORTED`（必须 seek）且内部 LZMA2 无内存限制；`bzip2`/`lz4` 解压内存天然有界 | `PLANNED` / 部分 Phase 0 已验证 |
| **Tier-3（P2 扩展/高风险）** | `rar`/`rar5`（仅只读候选）、`cpio`、`cab`、`iso9660`、`ar`、`lha`、`mtree`、`lzop` | 特殊场景兼容 | **默认禁用自动嗅探（`DISABLED`）**；仅在调用方显式指定格式或显式开启扩展格式标志且通过双锁检查时启用（纯外部程序 `lrzip`/`grzip` 在 `libarchive` 后端永久禁用） | `DEFERRED` |

> **关键原则：** 上表是分层与安全隔离候选规划，不是支持承诺。每项格式在每个构建产物上的真实可用性，完全由 `CAPABILITY_MODEL.md` 的四层探测结果（及 `arcx formats --capabilities`）决定。

## 4. 单文件压缩默认行为（`DECIDED`）

即使输入是单个普通文件，默认策略依然优先保持容器语义（如 `tar+zstd` 或 `zip`），以保留原始文件名、修改时间与安全边界；**仅当用户显式使用 `--stream` 或指定裸流格式（如 `--format zstd` / `-o file.zst`）时才输出裸压缩流**。

## 5. 许可证与编码器边界（`DECIDED`）

- 某格式存在“可读实现”绝不代表允许重新分发其“编码器”（典型如 RAR）。
- 来源不明或许可证不兼容的实现严禁默认启用。
