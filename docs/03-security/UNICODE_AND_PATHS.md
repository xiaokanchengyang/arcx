# 统一路径与 Unicode 处理模型（v1.0.1）

本文档解决 v1.0.0 缺失跨平台非 UTF-8 路径表示、Unicode 规范化破坏风险以及不同文件系统路径碰撞规则的问题。

## 1. 核心原则（`DECIDED`）

1. **禁止全局破坏性 Unicode 规范化：**  
   **不得**把归档内的所有路径统一转换为 NFC 或 NFD 后再写出或存入新归档！Linux/POSIX 传统文件名及某些历史项目依赖原始字节序列（例如同时兼容既有构造或精确校验和），盲目规范化会破坏原始文件名语义、导致校验工具找不到文件或产生隐蔽覆盖。
2. **分离“存储/传输表示”与“碰撞检测键”：**
   - **原始路径（Raw Identity）：** 尽可能无损保留原始字节序列及编码属性；
   - **碰撞归一化键（Collision Key）：** 仅在内存索引中计算，用于判断“在目标平台上，两个条目是否会映射到同一个物理文件”。
3. **路径不是普通 C 字符串：**  
   必须严格区分四种路径语义：`host_input_path`（宿主机输入路径）、`archive_entry_path`（归档内部相对路径）、`dest_root_path`（目标根目录）和 `display_utf8`（人类日志/JSON 展示文本）。

---

## 2. 统一路径数据结构 `arcx_path`（`DECIDED` / API 形态 `TO_VALIDATE`）

在核心引擎与公共 C API 中，路径通过结构化视图/不透明句柄表达（草案形态，Phase 0 后定型）：

```c
typedef enum arcx_path_encoding {
    ARCX_PATH_ENC_UNKNOWN = 0,   /* 未知/未校验 */
    ARCX_PATH_ENC_UTF8 = 1,      /* raw_bytes 为严格 RFC-3629 合法 UTF-8 */
    ARCX_PATH_ENC_RAW_POSIX = 2  /* raw_bytes 含合法非 UTF-8 字节的 POSIX 路径 */
} arcx_path_encoding;

typedef enum arcx_path_source_encoding {
    ARCX_PATH_SRC_BYTES = 0,       /* 归档字节流原生输入 */
    ARCX_PATH_SRC_WIN32_UTF16 = 1  /* 宿主机 Win32 UTF-16LE 严格转入的 UTF-8 */
} arcx_path_source_encoding;

/* 纯输入描述符（调用方传入；不含 display_utf8 与 encoding，消除外部展示串信任面） */
typedef struct arcx_path_input {
    uint32_t struct_size;
    uint32_t version;
    const uint8_t *raw_bytes;    /* 调用期有效且不可并发修改；引擎入口尽早深拷贝私有快照 */
    size_t raw_len;
    uint8_t is_dir;
    uint8_t source_encoding;     /* arcx_path_source_encoding */
    uint8_t reserved[6];
} arcx_path_input;

/* 只读输出/回调借用视图（仅由 libarcx 内部构造输出，严禁作为外部可信输入源） */
typedef struct arcx_path_view {
    const uint8_t *raw_bytes;    /* 内部快照原始路径字节，实际编码严格由 encoding 指定 */
    size_t raw_len;
    arcx_path_encoding encoding;
    const char *display_utf8;    /* 仅由 libarcx 生成的 NUL 结尾合法 UTF-8 安全展示串（\xHH 转义） */
} arcx_path_view;
```

**关键约束：**
- **输入与输出及早快照隔离：** 外部传入路径使用纯输入 `arcx_path_input`，入口检毕头部与 `max_path_length` 即深拷贝至内部私有快照（此后全程仅读私有快照）；若未来便利接口以 `arcx_path_view` 接收值，调用方应设 `display_utf8 = NULL`，且库内 **100% 忽略传入的 `display_utf8` 与 `encoding`**。
- `arcx_path_view` 为**只读借用视图（non-owning borrowed view）**，严格**不包含 `collision_key`**；由 `arcx_prepared_path_as_view()` 取得的视图指针仅在所属内部 `arcx_prepared_path` / 错误诊断对象 / 回调期间有效，`destroy()` / `free()` 后立即失效，调用方绝不可对其执行 `free()`。按组件与策略计算的 `collision_key` 仅归属内部 `arcx_prepared_path` 与目录树 Trie 碰撞索引。
- **编码去歧义与 Win32 宿主隔离：** `view.encoding` 只描述 `raw_bytes` 当前实际字节编码（当 Win32 UTF-16LE 严格转为 UTF-8 后，`view.encoding` 必须为 `ARCX_PATH_ENC_UTF8`，源编码单独记录在 `source_encoding`），绝不将 UTF-8 缓冲标为 UTF-16。
- 不依赖 `NUL` 结尾截断来判断长度，明确记录 `raw_len`，在组件解析器前部拒绝内嵌 `\0` 字节，并在检查前导 `/` 绝对路径之前优先将全 `'/'` 零组件路径（如 `"/"`、`"///"`）及非目录声明尾随 `/` 拒绝为 `ARCX_ERR_INVALID_ARGUMENT`。
- `display_utf8` **仅用于日志、错误信息、进度显示和人类列表**（按 `\xHH` 转义控制字符 `0x00`–`0x1F`、`0x7F` 及非 UTF-8 原始字节），严禁拿 `display_utf8` 直接作为文件系统 `open()` 参数，也不得影响任何安全校验！
- 序列化到 JSON 时，若 `encoding == ARCX_PATH_ENC_UTF8` 直接输出标准字段；若含非 UTF-8 字节，见 [`JSON_OUTPUT_SPEC.md`](../06-interface/JSON_OUTPUT_SPEC.md) 的原始字节编码补充字段（如 base64/hex + 安全展示串）。

---

## 3. 各平台与文件系统路径规则

### 3.1 Linux / POSIX（`DECIDED`）
- 宿主机 POSIX 文件系统原生文件名为除 `/` 和 `\0` 外的任意字节序列；**但 ARCX 归档条目内部相对路径语法统一以 `/` 为唯一分隔符**，为防范反斜杠与正斜杠混用穿越（ZipSlip），4 种路径策略下均默认拒绝归档相对路径中未转义的 `\`（与 `P0-10` `10_backslash_sep` 一致）。
- **压缩时：** 直接保留原始字节写入 TAR/PAX 等支持原始字节的容器，不因宿主机 `LC_CTYPE` 为 `"C"` 而破坏非 ASCII 文件名；对于要求 UTF-8 的格式（如标注 UTF-8 标志的 ZIP），若遇到非 UTF-8 字节，必须按策略报错或明确剥离 UTF-8 标志并告警，不得静默改写成 `?`。
- **解压时：** 如果目标文件系统为典型区分大小写、支持任意字节的 POSIX 挂载点（如常规 ext4/xfs），合法非 UTF-8 路径可按原始字节写出（除非调用方显式开启 `--require-utf8` 安全策略）；若路径包含 `\0`、前导 `/`、反斜杠 `\`、组件 `.` 或 `..`，一律拒绝。
- **特殊情况：** Linux ext4/f2fs 目录若启用了内核 `casefold` 属性，后续应独立扩充语法与折叠组合策略，不得与 `NTFS_WIN32` 混为一谈（`PLANNED`）。

### 3.2 Windows（`DECIDED` / `P0-09 PASS`）
- Win32 原生文件系统路径基于 **UTF-16LE**。
- **边界转换：** 引擎内部 UTF-8 ↔ UTF-16 转换必须使用严格校验（禁止替换非法代理对 `U+D800`–`U+DFFF` 后静默继续！遇到无法无损映射到 UTF-16 的非 UTF-8 POSIX 路径，在 Windows 上必须直接以 `SECURITY_REJECTED` / `UNSUPPORTED_FORMAT` 或明确编码错误拒绝该条目，**绝不替换成 `?` 或 `_` 写盘造成碰撞**）。
- **Windows 特有安全校验清单（逐组件检查）：**
  1. 拒绝盘符（`C:`）、UNC（`\\host\share`）、设备路径（`\\.\`、`\\?\`）；
  2. 拒绝反斜杠与正斜杠混用带来的穿越歧义（归档路径规范中按 `/` 切分，若组件内部出现 `\` 在严格跨平台/安全模式下默认拒绝或按平台策略明确拒绝）；
  3. 拒绝非法字符 `< > : " / \ | ? *` 及 ASCII 控制字符 `0x00`–`0x1F`；
  4. **拒绝 Windows 保留设备名：** `CON`、`PRN`、`AUX`、`NUL`、`COM1`–`COM9`、`LPT1`–`LPT9` 以及 Unicode/ISO-8859-1 上标变体 **`COM¹`、`COM²`、`COM³`、`LPT¹`、`LPT²`、`LPT³`**（大小写不敏感，取首 `.` 前主干并剥离主干末尾空格后比对，自动覆盖 `"CON .txt"`、`"NUL.txt"`、`"com¹.tar.gz"` 等单/多扩展名及目录/文件所有组件）；
  5. **拒绝组件尾部空格与尾部句点：** Win32 普通路径 API 会静默剥离文件名末尾的 `.` 和 `' '`（例如 `"evil. "` 变成 `"evil"`），这会绕过后缀检查或覆盖同名文件，因此组件末尾含 `' '` 或 `'.'`（除去已被禁止的 `.` 与 `..`）在安全解压中必须拒绝！
  6. **长路径处理：** 平台层在调用 Win32 宽字符 API 时通过受控方式规范化并使用 `\\?\` 绝对前缀突破 260 字符限制（仅在引擎路径解析验证完毕后于 `platform/win32` 内部拼接，绝不信任归档输入自带 `\\?\`）。

### 3.3 macOS APFS / HFS+（`DECIDED` / `P0-10 TO_VALIDATE`）
- **大小写不敏感 + 大小写保留：** 默认 APFS 卷对 `"Readme"` 与 `"readme"` 视为同一物理文件。
- **NFC / NFD Unicode 行为：**
  - HFS+ 强制将文件名转为近似 NFD 存储；APFS 默认保留创建时的字节形式，但对规范等价（Canonical Equivalence，NFC vs NFD）的字符串执行**规范化不敏感比较**（即同一目录下不能同时存在 NFC 的 `café` 与 NFD 的 `café`，后者会覆盖前者或冲突）。
  - 某些跨平台归档（如 Linux 打包的 NFC 文件与 macOS 打包的 NFD 文件混合，或恶意构造同时含 NFC 和 NFD 同名条目的归档）会在 macOS 上触发隐蔽覆盖！

---

## 4. 跨文件系统碰撞检测矩阵（`DECIDED`，名称按 `P1-02B-00` 统一）

为了在不修改原始文件名的前提下阻止碰撞攻击，ARCX 在内存条目目录树 Trie 中为每个组件计算**碰撞键（Collision Key）**（区分“路径合法性检查”与“碰撞等价比较”双正交轴）：

| 规范策略名 | 语法与编码校验（Axis A） | 碰撞键规则（Axis B） | 说明 |
|---|---|---|---|
| `POSIX_BYTES` | `SYNTAX_POSIX_BYTES`（禁空/`\0`/前导`/`/`\`/`.`/`..`；允许 `RAW_POSIX`） | `COLL_RAW_BYTES`（原始合法字节精确比对） | 仅检测完全字节重复及文件/目录碰撞（废弃旧称 `STRICT_POSIX_BYTES`） |
| `NTFS_WIN32` | `SYNTAX_WIN32_STRICT`（严格 UTF-8 + Win32 非法字符/全保留名含 `¹²³`/尾随空格点） | `COLL_WIN32_1TO1_LOWER`（`utf8proc_tolower()` 1:1 映射，不折叠 NFC/NFD 与 `ß`） | **保守近似兼容 NTFS 模型**（不宣称与全版本 `$UpCase` 100% 等价；不可简并为通用 `CASE_INSENSITIVE`；已由 Windows 11 NTFS 实卷补充验证） |
| `MACOS_APFS` | `SYNTAX_POSIX_UTF8`（严格 UTF-8，允许普通 POSIX 符号与保留名） | `COLL_UNICODE_NFD_CFOLD`（`UTF8PROC_STABLE \| UTF8PROC_DECOMPOSE \| UTF8PROC_CASEFOLD`） | 同时检测大小写碰撞与 NFC/NFD 碰撞；macOS 实卷 `DEFERRED` |
| `CROSS_STRICT` | `SYNTAX_WIN32_STRICT`（最严语法合集） | `COLL_UNICODE_NFD_CFOLD`（全 Unicode 大小写折叠 + NFD 分解） | **推荐默认最严安全基线**（废弃旧称 `CROSS_PLATFORM_STRICT`） |

**选型与分层验证结论（`P0-10 PARTIAL` —— Linux 20×4 模拟 + Windows 11 NTFS 实卷已 `PASS`，macOS APFS 实卷 `DEFERRED`）：**  
1. 已在 Linux GCC / Clang / ASan+UBSan 下基于 `utf8proc 2.12.0`（MIT + Unicode Data License，`358 KB` 动态库，支持 Unicode `18.0.0`，无 C++ 运行时依赖）验证 **20 组路径规则 × 4 种文件系统策略**（含斜杠折叠重复目标、混合尾空格点、大小写折叠目录/文件冲突）：
   - 严格隔离 `raw_bytes`（实测 Accepted 条目 `raw=INTACT`）、`display_utf8` 与内部按组件计算的 `collision_key`；
   - `NTFS_WIN32` 采用 `utf8proc_tolower()` 1:1 映射作为**保守近似兼容策略**（允许极生僻字符的保守误拒，绝不放行常规覆盖碰撞，且不对可能启用的目录级大小写敏感模式松口；Phase 2 落盘仍须依靠 OS 原生存在检查兜底）并拦截完整 Win32 保留名/非法字符/尾随空格点；
   - `MACOS_APFS` 与 `CROSS_STRICT` 采用 `UTF8PROC_STABLE | UTF8PROC_DECOMPOSE | UTF8PROC_CASEFOLD` 同时检出 NFC/NFD 碰撞与 Unicode 大小写折叠碰撞及文件/目录前缀碰撞；
2. 决定首版采用轻量 MIT 许可 **`utf8proc`** 计算内存碰撞键（不用于篡改原始路径）。

---

## 5. `libarchive` 与全局 `locale` 陷阱（`DECIDED` / `P0-07 + TASK-02 PARTIAL`）

C 程序作为库被宿主应用嵌入时，**严禁调用 `setlocale()` 修改进程全局状态**（非线程安全，且破坏宿主程序）。`P0-07` 与 `TASK-02` 已实测证实：
- 在 `"C"`/`"POSIX"` locale（`CODESET=ANSI_X3.4-1968`）下调用 `archive_entry_update_pathname_utf8()` 写入非 ASCII PAX 路径（及在 `C.utf8` + `hdrcharset=BINARY` 下写入非 UTF-8 字节）会触发 `libarchive 3.8.11` **`SIGSEGV`**（`archive_write_set_format_pax.c:338,1172`）。
- 适配器必须只读检查 `nl_langinfo(CODESET)` 并预先执行严格 RFC-3629 UTF-8 校验：在非 UTF-8 locale 下严禁调用 `update_pathname_utf8()`；按策略区分 `REQUIRE_UTF8`（直接拒绝 `REJECT_NON_UTF8_LOCALE`/`REJECT_INVALID_BYTES`）与 `ALLOW_RAW_FALLBACK`（仅在明确允许保留 POSIX 原始字节时显式切为 `hdrcharset=BINARY` + `set_pathname()`），**绝不拿 `BINARY` 充当所有编码问题的通用掩盖手段**。
- 读取侧优先读取 `archive_entry_pathname_utf8()`；若返回 `NULL`（如 `BINARY` 或老式无标志字节），回退 `archive_entry_pathname()` 并经 `validate_utf8_strict` 标注为 `ARCX_PATH_ENC_RAW_POSIX`。
