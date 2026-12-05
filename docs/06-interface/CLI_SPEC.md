# CLI 规范（v1.0.1）

## 1. 全局规则（`DECIDED`）

- 核心动词：`compress`、`extract`、`list`、`test`、`detect`、`doctor`、`formats`、`backends`、`explain`（及显式孤儿 staging 清理子命令如 `doctor --clean-orphans` 或独立子命令，待 `0.5` 细化 `PLANNED`）。
- **流分离：** `--json` 时 `stdout` 只输出单根结构化 JSON；进度、警告与诊断日志写到 `stderr`。若启用 `--stdout` 输出归档数据流，则诊断与日志同样只写 `stderr`，`--stdout` 与 `--json` 同时指定属于参数冲突（`INVALID_ARGUMENT`）。
- **安全默认值：** 默认不覆盖目标文件、不删除源文件、不跟随输入外部符号链接、不恢复高危权限、不打开冷门高危格式嗅探。
- `--dry-run` 只生成并展示计划或冲突预检，不修改目标磁盘数据。
- `--yes` 仅跳过交互确认提示，**绝不能绕过安全策略、路径约束或资源限制**。
- 禁止设计一个“关闭全部安全保护”的 `--unsafe` 总开关。

---

## 2. 关键参数语义统一（`DECIDED`）

消除 v1.0.0 遗留的三项核心语义歧义：

### 2.1 `-o <output>` 扩展名与 `--format` 冲突
- 若仅指定 `-o archive.tar.zst`：推断格式意为 `tar+zstd`；
- 若仅指定 `--format tar+zstd`（且自动推导文件名或输出到 `--stdout`）：按 `--format` 执行；
- **若同时指定 `-o archive.zip` 与 `--format tar+zstd`（两者语义冲突）：** 直接报错 **`INVALID_ARGUMENT`（退出码 `2`）**，明确指出路径扩展名与显式格式参数冲突，拒绝静默偏向其中任何一方。

### 2.2 `--stream` 与 `--stdin` / `--stdout` 的明确边界
- **`--stream`（格式层级，裸压缩流）：** 仅表示输入或输出为**无容器元数据的裸压缩流**（如单独 `.zst`、`.gz`、`.xz`）。仅允许单文件或 `--stdin` 数据源；对多文件或目录使用 `--stream` 直接报 `INVALID_ARGUMENT`（退出码 `2`）。
- **`--stdin` / `--stdout`（I/O 端点层级）：** 表示从标准输入读取归档或向标准输出写入归档（采用 `DATA_FLOW.md` Mode S2 单遍流式管线）。`--stdin`/`--stdout` 默认仍可处理完整容器归档（如 `tar+zstd`）；若要输出裸流到标准输出，必须组合 `--stdout --stream --format zstd`。

### 2.3 密码传参红线
- 禁止提供明文命令行 `--password <secret>` 参数（防止进程列表泄露）；支持交互式 TTY 隐藏输入或 `--passphrase-fd <fd>`（POSIX）/ 受控标准输入提示，详情见 `ENCRYPTION_DESIGN.md`。

---

## 3. 命令草案（`PLANNED`）

### 压缩
```bash
arcx compress <input...> (-o <output> | --stdout)
                   [--format <container[+filter]|raw_filter>]
                   [--profile portable|balanced|fast|small|explicit]
                   [--level N] [--threads N]
                   [--stream] [--follow-symlinks]
                   [--encrypt] [--passphrase-fd N]
                   [--dry-run] [--json]
```

### 解压
```bash
arcx extract (<archive> | --stdin) [-C <directory>]
                  [--format <container[+filter]|raw_filter>]
                  [--stream]
                  [--overwrite never|prompt|replace]
                  [--allow-extended-formats]
                  [--limit-files N] [--limit-bytes N] [--limit-total-bytes N]
                  [--partial-ok] [--dry-run] [--yes] [--json]
```
*(注：安全保护始终默认启用；`--partial-ok` 仅决定批量或可恢复场景下遇到单条错误是否继续处理后续条目，但只要发生任何条目失败，最终结果仍为 `PARTIAL_SUCCESS` 并返回退出码 `12`，绝不返回 `0`。)*

### 只读与诊断
```bash
arcx list (<archive> | --stdin) [--format ...] [--tree] [--show-size] [--json]
arcx test (<archive> | --stdin) [--format ...] [--json]
arcx detect (<file> | --stdin) [--allow-extended-formats] [--json]
arcx explain <input...> [--profile <profile>] [--stream] [--stdout] [--json]
arcx doctor [--verbose] [--json]
arcx formats [--capabilities] [--json]
arcx backends [--verbose] [--json]
```

---

## 4. 退出码与输出约定（`DECIDED`）

完全对齐 [`ERROR_MODEL.md`](../01-architecture/ERROR_MODEL.md)：
- `0`：`ARCX_STATUS_OK`（允许 stderr 或 JSON `warnings` 非空）
- `2`：`INVALID_ARGUMENT`（含 `-o` 与 `--format` 冲突、对目录使用 `--stream`、`--stdout` 与 `--json` 冲突等）
- `3`：`UNSUPPORTED_FORMAT`
- `4`：`INVALID_ARCHIVE`
- `5`：`IO_ERROR`
- `6`：`SECURITY_REJECTED`
- `7`：`RESOURCE_LIMIT`
- `8`：`BACKEND_UNAVAILABLE`
- `9`：`BACKEND_FAILURE`
- `10`：`CONFLICT`
- `11`：`CANCELLED`
- `12`：**`PARTIAL_SUCCESS`**（复合操作结果状态：部分成功，但存在失败/被拒/未完全回滚项）
- `13`：`AUTH_REQUIRED`（缺失密码或密码验证失败）
- `70`：`INTERNAL_ERROR`

## 5. CLI 不应承担的职责（`DECIDED`）

CLI 严禁自行实现路径安全过滤、格式白名单嗅探、策略规则树或底层进程调用；CLI 仅负责命令行解析、交互确认（TTY）、通过 `libarcx` 执行并按 [`JSON_OUTPUT_SPEC.md`](JSON_OUTPUT_SPEC.md) 或人类表格渲染输出。
