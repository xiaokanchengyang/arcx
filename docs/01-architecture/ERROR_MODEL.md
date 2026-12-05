# 错误模型与退出码映射（v1.0.1）

## 1. 核心原则（`DECIDED`）

错误必须机器可读、可定位、可恢复判断；人类可读文案仅辅助展示，**严禁要求调用方或脚本通过解析文本判断错误类型**。

## 2. 操作结果状态 vs 错误类别（重要分离，`DECIDED`）

根据架构审查意见，明确分离两个正交概念：
1. **操作结果状态（`arcx_result_status`）：** 描述整个调用的终局状态：
   - `ARCX_STATUS_OK`：完全成功（允许伴随警告）。
   - `ARCX_STATUS_PARTIAL_SUCCESS`：部分成功（部分条目/子任务成功落地，但至少有一项失败、被安全策略拒绝或恢复未完全回滚）。**它是一种复合结果状态，不等同于某单一错误类型。**
   - `ARCX_STATUS_CANCELLED`：被取消且无未说明的半成品暴露。
   - `ARCX_STATUS_ERROR`：操作整体失败。
2. **具体错误类别（`arcx_error_category`）：** 描述导致失败或某一条目被拒的根因（既可用于顶层 `arcx_error`，也可用于 `PARTIAL_SUCCESS` 下每一条失败记录的分类）。

## 3. 错误类别表与 CLI 退出码映射（`DECIDED` / 部分映射 `TO_VALIDATE`）

| 触发条件（结果状态 / 错误类别） | 含义与示例 | CLI 退出码 | 状态 |
|---|---|---:|---|
| `ARCX_STATUS_OK` | 操作全部完成 | `0` | `DECIDED` |
| `ARCX_ERR_INVALID_ARGUMENT` | 参数错误、`-o` 扩展名与 `--format` 冲突、不可行选项组合 | `2` | `DECIDED` |
| `ARCX_ERR_UNSUPPORTED_FORMAT` | 格式/过滤器/加密方式不在当前构建或流式能力中 | `3` | `DECIDED` |
| `ARCX_ERR_INVALID_ARCHIVE` | 归档损坏、校验失败、截断或结构非法 | `4` | `DECIDED` |
| `ARCX_ERR_IO` | 文件系统读写失败、权限不足、磁盘满、`ERROR_SHARING_VIOLATION` | `5` | `DECIDED` |
| `ARCX_ERR_SECURITY_REJECTED` | 路径穿越、盘符/UNC、预存符号链接、特殊文件、保留名、非安全编码碰撞 | `6` | `DECIDED` |
| `ARCX_ERR_RESOURCE_LIMIT` | 超出条目数、总字节、稀疏跨度、元数据、内存或时间预算 | `7` | `DECIDED` |
| `ARCX_ERR_BACKEND_UNAVAILABLE` | 后端缺失、依赖未启用或初始化失败 | `8` | `DECIDED` |
| `ARCX_ERR_BACKEND_FAILURE` | 后端内部错误且无法归入具体业务分类 | `9` | `DECIDED` |
| `ARCX_ERR_CONFLICT` | 目标文件存在、归档内路径/大小写/NFC-NFD 碰撞（默认不覆盖） | `10` | `DECIDED` |
| `ARCX_STATUS_CANCELLED` / `ARCX_ERR_CANCELLED` | 用户或调用方触发取消 | `11` | `DECIDED` |
| `ARCX_STATUS_PARTIAL_SUCCESS` | **部分成功**（如多归档批处理部分失败，或 Mode B/流式中途失败但部分条目已落地） | `12` | `DECIDED` |
| `ARCX_ERR_AUTH_REQUIRED` | 加密归档缺失密码或密码错误/重试超限 | `13` | `DECIDED` |
| `ARCX_ERR_INTERNAL` | 内部不变量被破坏或断言失败 | `70` | `DECIDED` |

> **`P0-05` / `P0-06`（含 `TASK-01`）实测边界结论：**
> 1. **`errno=-1` 与 `134` 严重过载（已证实）：** 在 `libarchive 3.8.11` 中，ZIP 缺失密码（`"Passphrase required for this entry"`）、错误密码（`"Incorrect passphrase"`）、CRC 校验失败、截断输入、`gzip`/`zstd`/`xz` 损坏均返回 **`archive_errno(a) == -1`**；未知格式、不支持 ZIP 压缩方法（method 99）及部分 ZIP 截断均返回 `134` (`ARCHIVE_ERRNO_FILE_FORMAT`)。因此**禁止仅凭 `archive_errno(a)` 数值区分 `AUTH_REQUIRED`、`INVALID_ARCHIVE` 与 `UNSUPPORTED_FORMAT`**。
> 2. **取消/超时优先于后端 errno：** 若 I/O 回调以 `ECANCELED` / `ETIMEDOUT` 中止，上层解析器常将其覆写为 `-1` / `134`（`"Truncated ..."`）；适配器必须先判上下文取消/超时标志。
> 3. **`.tar.gz` 逻辑结束 vs 物理压缩流验证（`TASK-01` 源码与双编译器实证）：**  
>    `libarchive 3.8.11` 存在双重缺口：a) `tar` 读到首个 512B 全零块即返回 `ARCHIVE_EOF`（需 `read_concatenated_archives=1` 才强制耗尽外层流）；b) `gzip` 过滤器采用原始 DEFLATE（`inflateInit2(..., -15)`）且 `consume_trailer()` 行 426 遗留 `/* XXX TODO: Verify the length and CRC. */`，导致**破坏 CRC32、破坏 ISIZE 与尾部追加垃圾即使启用 `read_concatenated_archives=1` 仍返回 `ARCHIVE_EOF`（`errno=0`）**！因此在 `test` / `verify` / 严格解压模式下，必须明确区分**归档逻辑结束**与**物理压缩流完整校验**：对 gzip 包装流必须附加单遍 `zlib(15+16)` 旁路校验并排空至物理 EOF，发现 CRC/ISIZE/截断/尾部垃圾一律报 `ARCX_ERR_INVALID_ARCHIVE`。
> 4. 无法可靠区分根因时一律保守映射到 `BACKEND_FAILURE` 或带明确保守标注的错误，**不得误报虚假分类**。

## 4. 错误对象与结果明细字段（`DECIDED`）

- `category`：稳定 `arcx_error_category` 枚举（`P1-02A` 已实现：`ARCX_ERR_NONE=0`、`ARCX_ERR_INVALID_ARGUMENT=2`、`ARCX_ERR_UNSUPPORTED_FORMAT=3`、`ARCX_ERR_INVALID_ARCHIVE=4`、`ARCX_ERR_IO=5`、`ARCX_ERR_SECURITY_REJECTED=6`、`ARCX_ERR_RESOURCE_LIMIT=7`、`ARCX_ERR_BACKEND_UNAVAILABLE=8`、`ARCX_ERR_BACKEND_FAILURE=9`、`ARCX_ERR_CONFLICT=10`、`ARCX_ERR_CANCELLED=11`、`ARCX_ERR_AUTH_REQUIRED=13`、`ARCX_ERR_INTERNAL=70`）。
- `code`：更细粒度的内部错误码（`int32_t`，不冻结）。
- `message` / `detail`：人类可读描述与补充细节（仅用于展示，非 ABI 契约；调用方通过 `arcx_error_get_*` 查询并经 `arcx_error_free()` 释放）。
- `stage` / `source`（以及 `0.2+` `operation`、`backend_id`、`format_id`、`path`）：阶段与来源标识（`P1-02A` 通过 `stage`/`source` 提供核心基础载体）。
- `os_code` & `os_domain`（`arcx_os_error_domain`：`ARCX_OS_ERR_DOMAIN_NONE=0`、`ARCX_OS_ERR_DOMAIN_POSIX_ERRNO=1`、`ARCX_OS_ERR_DOMAIN_WIN32_ERROR=2`）：平台原生错误码及其错误域。
- `cause`：受控深度（`P1-02A` 强制上限 **4 层**，`arcx_error_attach_cause()` 校验空指针与自循环并拒绝超过 4 层）的底层原因链。
- `out_err` 统一约定（`P1-02A` 已实现）：凡接受 `arcx_error **out_err` 的接口，只要 `out_err != NULL`，进入函数即先置 `*out_err = NULL`；成功/非致命 warning（`OK`/`PARTIAL_SUCCESS` 无顶层失败）时保持 `NULL`；失败时分配调用方所有权的 `arcx_error *`（若 OOM 导致错误对象自身分配失败，`*out_err` 仍保持 `NULL` 而函数仍返回明确失败状态）。
- `recoverability`：是否可重试、是否存在残留 staging 路径及是否破坏原目标（`PLANNED`，留待后续批次与 `arcx_operation_result` 一并实现）。

## 5. 日志与流分离（`DECIDED`）

- `stdout` 仅用于主数据输出（如 `--stdout` 原始字节流或 `--json` 完整单根 JSON）；
- `stderr` 仅用于进度、警告和人类诊断信息；
- 密码、密钥、敏感环境变量严禁写入任何日志、JSON 或错误消息。
