# 加密与密码处理设计（v1.0.1）

本文档补齐 v1.0.0 中关于加密归档读写、密码回调、算法安全性评估与敏感信息保护的设计空白。

## 1. 设计定位与范围（`DECIDED` / `PLANNED`）

- ARCX 不是密码保险库（`NON_GOAL`）；加密能力仅用于兼容主流归档容器（主要是加密 ZIP 与加密 7z）的受控读写。
- 首版（`0.x`）优先保证**不因密码处理引入安全漏洞与密钥泄露**；加密写入能力取决于后端经过实测验证的能力状态（`TO_VALIDATE`）。

## 2. 密码输入契约（`PLANNED`）

1. **禁止在 CLI 命令行参数或环境变量中鼓励明文传密码：**  
   虽然部分自动化场景可能需要回调或文件描述符传入（如 `--passphrase-fd`），但公开文档与默认 CLI 严禁把密码作为普通命令行参数（防止 `ps`/`/proc/<pid>/cmdline` 泄露），绝对禁止把密码写入调试日志、JSON 结果或 `arcx_error`。
2. **C API 回调机制：**
   ```c
   typedef enum arcx_passphrase_purpose {
       ARCX_PASSPHRASE_DECRYPT = 1,
       ARCX_PASSPHRASE_ENCRYPT = 2
   } arcx_passphrase_purpose;

   typedef int (*arcx_passphrase_callback)(
       void *user_data,
       arcx_passphrase_purpose purpose,
       const arcx_path_view *entry_path, /* 头部加密未知条目时可为 NULL */
       char *out_buf,
       size_t buf_cap,
       size_t *out_len);
   ```
   - 引擎提供缓冲区，回调写入后由引擎在使用完毕时**使用防编译器优化消除的安全清零函数**（`explicit_bzero` / `SecureZeroMemory` / `memset_s` 或等价 volatile 清零）立即抹除内存中密码。
3. **重试上限：**  
   单次操作对密码回调的最大重试次数设限（如默认 3 次），避免错误密码在自动化环境下陷入无限重试死循环。

## 3. 算法安全边界（`DECIDED` / `P0-05 VERIFIED`）

| 加密方式 | 读取（解密） | 写入（加密） | 安全策略 |
|---|---|---|---|
| **ZIP Traditional Encryption (ZipCrypto)** | **`LIMITED`**（`P0-05` 已验证：可解密 `libarchive`/`7z`/`zip 3.0` 样本；须发出强安全警告，且错密码有 1/256 概率误过校验字节直到解压失败） | **默认拒绝生成（`DISABLED` / `DECIDED`）**；仅在未来明确需兼容极旧工具且显式允许弱加密标志时才可放开 | 已知极易受明文攻击，不得让用户误以为安全 |
| **ZIP WinZip AES-128 / AES-256** | **`SUPPORTED`**（`P0-05` 已验证：`libarchive 3.8.11` + `OpenSSL 4.1.0` 对 Store/Deflate/Zstd/LZMA/XZ 及 `7z 26.06` 样本解密正常，seek/stream 与回调均可用） | **`DISABLED`（0.x 首版策略保守禁用） / `TO_FINALIZE`**（实测 `libarchive` AES-128/256 写入可通过自身及 `7z 26.06` 校验，但 `unzip 6.00` 全拒，且在密钥回调/清零/AEAD 兼容契约冻结前暂不在首版开放加密写入） | 推荐的 ZIP 加密读取方案；开放写入前须有完整密钥内存安全测试 |
| **7z AES-256（含可选头部加密）** | `TO_VALIDATE`（需 Windows/P1 扩展探针实测） | `TO_VALIDATE` | 头部加密时 `list`/`detect` 无法在不提供密码的前提下枚举条目，必须返回明确的 `ENCRYPTION_REQUIRED` / `AUTH_REQUIRED` 语义而非误报损坏 `INVALID_ARCHIVE` |

## 4. 加密对状态机与探测的影响（`DECIDED` / `P0-05 VERIFIED`）

1. **探测与列表（`P0-05` 实测API行为）：**  
   - **检测时机：** `archive_read_has_encrypted_entries()` 在 `archive_read_next_header()` **之前始终返回 `-1`（`DONT_KNOW`）**；调用 `next_header()` 后对加密条目返回 `1`、未加密返回 `0`；`archive_entry_is_data_encrypted()` 返回 `1`，ZIP 元数据加密标志 `archive_entry_is_metadata_encrypted()` 返回 `0`。
   - 当归档仅数据加密、目录头未加密（如常规 ZIP）：`list` 可在不提供密码时列出元数据，同时标明条目 `is_encrypted = true` 和加密类型；无密码时 `archive_read_next_header()` 返回 `ARCHIVE_OK`，而首次 `archive_read_data_block()` 返回 `ARCHIVE_FAILED` (`errno=-1`)。**缺失密码与错误密码均为 `ARCHIVE_FAILED` 且 `errno=-1`**，适配器必须配合外部状态与尝试计数将其准确归入 `ARCX_ERR_AUTH_REQUIRED`，严禁归为损坏或声称 `test` 通过！
   - 当归档连同元数据/头部一并加密（如启用头部加密的 7z）：未提供密码时，`list` / `test` / `extract` 应识别为 `AUTH_REQUIRED`，不得误报为“格式不支持”或“文件损坏”（`libarchive` 下 `7z` 头部加密细粒度行为待后续验证）。
2. **自动策略中的加密约束：**  
   若用户请求对新归档加密，Policy Engine 必须把 `encryption_write` 作为**硬约束**过滤候选容器；若当前构建没有任何后端支持安全强度的加密写入，**必须明确报错 `UNSUPPORTED_FORMAT` / `BACKEND_UNAVAILABLE`**，严禁悄悄降级生成未加密归档或使用 ZipCrypto！
