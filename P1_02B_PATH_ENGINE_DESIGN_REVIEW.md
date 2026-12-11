# ARCX `P1-02B-00` Path Engine 设计审查报告与实现契约规范

- **文档状态：** `PROPOSED_FOR_REVIEW`（设计审查完成，待外部批准冻结后进入 `P1-02B-01` 编码）
- **仓库与基线：** [`xiaokanchengyang/arcx`](https://github.com/xiaokanchengyang/arcx) 分支 `phase1-p1-02a-context-error-cancel` (`24d9cc7cedd94e78527c96cc09d7a49804b6c40d`)
- **前置基线：** `P1-02A`（`arcx_context` / `arcx_error` / 跨线程取消 / 平台原语，`ARCX_API_FROZEN == 0`，7/7 CTest、30/30 ELF/PE 导出、ASan+UBSan 与零 suppression TSan 全绿 `PASS`）
- **本轮约束：** 仅执行设计审查、冲突消解、契约统一与测试矩阵映射；**未**编写 `src/libarcx/path/`、`utf8proc` 接入或修改任何 `P1-02A` 源码与公共头文件。

---

## 1. 当前架构与阶段边界

1. **已验收边界（`P1-01A` + `P1-02A`）：**
   - 仅交付公共基础头文件 [`export.h`](include/arcx/export.h)、[`version.h`](include/arcx/version.h)、[`arcx.h`](include/arcx/arcx.h)、[`types.h`](include/arcx/types.h)、[`error.h`](include/arcx/error.h)、[`context.h`](include/arcx/context.h)（`ARCX_API_FROZEN == 0`），实现错误模型（12 个非零错误分类 + 3 个 OS 错误域）、单线程 Context 约束、跨线程原子取消及平台原语；[`ArcxDependencies.cmake`](cmake/ArcxDependencies.cmake) 保持所有第三方库开关默认 `OFF` 且严禁静默联网。
2. **`P1-02B` 唯一职责域（后续编码阶段）：**
   - 交付纯内存路径解析、RFC-3629 严格 UTF-8 校验、安全展示转义、Win32/POSIX/APFS/Cross-Strict 路径合法性与碰撞键计算，以及基于目录树 Trie 的冲突索引引擎；
   - **不**在本阶段实现磁盘安全写入（`openat`/`CreateFileW` 写盘属 Phase 2+ 文件系统执行层）、**不**引入 `libarchive` / Backend Manager / JSON Writer / CLI `doctor`（分属 `P1-03`–`P1-05`）。
3. **公共 API 状态：** 继续保持 `ARCX_API_FROZEN == 0`（`0.1.0-dev`）；先前 `P1-02A` 标记为 `UNFROZEN / TO_REVIEW` 的 `arcx_context_check_checkpoint()` 与 `arcx_context_monotonic_now_ns()` 维持原样不受本轮影响。

---

## 2. 现有文档冲突清单与裁决

| 编号 | 冲突来源 | 当前矛盾表现 | 最终裁决与理由 |
|---|---|---|---|
| **C-01** | [`UNICODE_AND_PATHS.md`](docs/03-security/UNICODE_AND_PATHS.md) §4 表 vs [`ADR-0009`](docs/decisions/ADR-0009-unicode-and-path-model.md)、[`PATH_NORMALIZATION_REPORT.md`](tests/phase0/reports/PATH_NORMALIZATION_REPORT.md) | §4 表使用 `STRICT_POSIX_BYTES`、`CASE_INSENSITIVE`、`CROSS_PLATFORM_STRICT`，而同一文件第 85–86 行与 ADR/P0-10 使用 `POSIX_BYTES`、`NTFS_WIN32`、`MACOS_APFS`、`CROSS_STRICT`；且原表误将通用 `CASE_INSENSITIVE` 与 `NTFS_WIN32` 混同 | **统一策略名为 `POSIX_BYTES`、`NTFS_WIN32`、`MACOS_APFS`、`CROSS_STRICT`；并在内部模型中拆分“路径语法合法性策略”与“碰撞键折叠规则”双正交轴**。理由：NTFS 除了 1:1 `$UpCase` 大小写折叠且不合并 NFC/NFD 外，还包含保留设备名/非法字符/尾随点空格拦截，不能简并成单纯的 `CASE_INSENSITIVE` |
| **C-02** | [`ADR-0009`](docs/decisions/ADR-0009-unicode-and-path-model.md) §1 & [`UNICODE_AND_PATHS.md`](docs/03-security/UNICODE_AND_PATHS.md) §2 vs [`PHASE1_IMPLEMENTATION_PLAN.md`](PHASE1_IMPLEMENTATION_PLAN.md) 第 88 行 | ADR-0009 与路径规范的 `arcx_path_view` 仅含 `raw_bytes`/`raw_len`/`encoding`/`display_utf8`（无 `collision_key`）；但 `PHASE1_IMPLEMENTATION_PLAN.md` 将 `collision_key` 写进 `arcx_path_view` | **将 `collision_key` 从 `arcx_path_view` 中彻底剥离，仅归属内部准备结果 `arcx_prepared_path` 与目录 Trie 索引**。理由：碰撞键按组件与目标策略计算且需堆分配，而 `arcx_path_view` 是策略无关的只读借用视图（见第 4 节） |
| **C-03** | [`UNICODE_AND_PATHS.md`](docs/03-security/UNICODE_AND_PATHS.md) §3.1 vs `P0-10` 用例 `10_backslash_sep` ([`main.c`](tests/phase0/p0_10_path_normalization/src/main.c)) | §3.1 称 POSIX 文件名允许除 `/` 与 `\0` 外任意字节（含 `\`）；但 `P0-10` 用例 `10_backslash_sep` (`sub\evil.txt`) 在含 `POSIX_BYTES` 在内的 4 种策略下全部返回 `ERR_BACKSLASH_SEP` | **区分“POSIX 本地宿主机文件名”与“ARCX 归档内部相对路径语法”：归档条目路径统一以 `/` 为唯一分隔符，4 种策略均默认拒绝未转义 `\`**（防 ZipSlip/混用分隔符穿越歧义并保持 `P0-10` `10_backslash_sep` 实测语义一致） |
| **C-04** | [`P0-10`](tests/phase0/p0_10_path_normalization/src/main.c) 线性数组索引 vs [`RESOURCE_AND_CONCURRENCY.md`](docs/03-security/RESOURCE_AND_CONCURRENCY.md) `max_entries=1,000,000` | `P0-10` 原型采用全数组线性前缀扫描（$O(N^2)$）；面对 100k–1M 条目大型归档会产生严重性能退化（$10^{12}$ 次比较） | **`P1-02B` 碰撞索引改为按组件逐层建树的目录树 Trie + 开放寻址/链式哈希子节点表（均摊 $O(L)$，$L$ 为路径总长）**，配合显式迭代释放防止深目录栈溢出 |
| **C-05** | [`P0-10`](tests/phase0/p0_10_path_normalization/src/main.c) 细粒度 `arcx_path_err` 枚举 vs [`types.h`](include/arcx/types.h) / [`ERROR_MODEL.md`](docs/01-architecture/ERROR_MODEL.md) | `P0-10` 输出 `ERR_WIN_RESERVED`、`ERR_COLLISION_CASE` 等 11 个私有枚举；`P1-02A` 已定型 `arcx_error_category`（如 `SECURITY_REJECTED`、`CONFLICT`、`INVALID_ARGUMENT`、`RESOURCE_LIMIT`） | **不增改 `arcx_error_category` 主分类枚举**；将所有语法/安全拦截映射到 `ARCX_ERR_SECURITY_REJECTED`（空输入/非法参数映射 `ARCX_ERR_INVALID_ARGUMENT`，超长/超深映射 `ARCX_ERR_RESOURCE_LIMIT`），所有碰撞映射到 `ARCX_ERR_CONFLICT`，细粒度原因通过 `arcx_error_get_code()` 与 `source`/`detail` 无损透传 |
| **C-06** | [`ArcxDependencies.cmake`](cmake/ArcxDependencies.cmake) vs [`DEPENDENCY_POLICY.md`](docs/04-platform/DEPENDENCY_POLICY.md) & `OPEN-CI-01` | `ArcxDependencies.cmake` 对 `WIN32` 硬拒绝所有第三方依赖，且未实现 `utf8proc` 的 `PORTABLE` 离线模式；Windows 静态内嵌 `utf8proc.c` 若遗漏 `UTF8PROC_STATIC` 会触发 `__declspec(dllexport)` 污染 `arcx.dll` 导出白名单 | **明确双模式离线获取方案**：Linux `SYSTEM` 仅离线查找系统 `libutf8proc` 并隐藏传递符号；`PORTABLE`/Windows 采用经 SHA-256 校验后离线落盘的 `utf8proc 2.12.0` 源码编译并强制定义 **`UTF8PROC_STATIC`**，确保 0 联网下载且 `arcx.dll` / `libarcx.so` 零 `utf8proc_*` 导出泄漏 |

---

## 3. 统一后的路径策略定义（`TASK-01`）

### 3.1 规范策略枚举

`P1-02B` 公共策略枚举统一为四个规范标识符（废弃旧称 `STRICT_POSIX_BYTES`、`CASE_INSENSITIVE`、`CROSS_PLATFORM_STRICT`）：

| 规范枚举值 | 目标场景 | Axis A：语法/编码合法性规则 | Axis B：碰撞键规则（每组件独立计算） |
|---|---|---|---|
| **`POSIX_BYTES`** | 标准区分大小写 POSIX 挂载点（ext4/xfs/btrfs，未开 `casefold`） | 执行归档通用安全语法（禁空、禁 `\0`、禁绝对 `/`、禁 `X:`/UNC/设备、禁 `\`、禁 `.`/`..`、深度/长度上限）；**允许合法非 UTF-8 原始字节（`RAW_POSIX`）**；不拦截 Windows 保留名/非法符号/尾随空格点 | **`RAW_BYTES`**：精确原始字节比较（无大小写折叠，无 NFC/NFD 折叠） |
| **`NTFS_WIN32`** | Windows NTFS / Win32 挂载点 | 通用安全语法 + **严格要求 RFC-3629 UTF-8** + 禁 `< > : " \| ? *` 及 ASCII `0x00`–`0x1F` + 禁 Win32 保留设备名（含带扩展名）+ 禁组件尾随 `' '` / `'.'` | **`WIN32_NTFS_1TO1_LOWER`**：`utf8proc_tolower()` 逐码点 1:1 映射（匹配 NTFS `$UpCase`：`straße != STRASSE`，NFC `café != NFD cafe\u0301`，Windows 11 NTFS 实测 `win_err=80`/`0`） |
| **`MACOS_APFS`** | macOS 默认 APFS / HFS+（大小写不敏感 + 规范等价） | 通用安全语法 + **严格要求 RFC-3629 UTF-8**；允许普通 POSIX 符号与保留名（如 `CON`、`a:b`、`name ` 维持 `raw=INTACT`） | **`UNICODE_NFD_CASEFOLD`**：`utf8proc_map(UTF8PROC_STABLE \| UTF8PROC_DECOMPOSE \| UTF8PROC_CASEFOLD)`，同时捕获大小写与 NFC/NFD 碰撞（含 `straße == STRASSE`） |
| **`CROSS_STRICT`** | 跨平台安全默认/严格基线（确保任意主流 OS 均不碰撞/不失真） | 取最严格合集：通用安全语法 + **严格 UTF-8** + 全部 Win32 非法字符/保留设备名/尾随空格点约束 | **`UNICODE_NFD_CASEFOLD`**：全 Unicode 大小写折叠 + NFD 规范分解 |

> **关键设计澄清：**
> 1. 后续阶段若需支持 Linux `ext4-casefold` / exFAT / FAT32 等目标，应新增独立配置（组合不同的 Axis A 与 Axis B），**绝不能**把 `CASE_INSENSITIVE` 直接等同于 `NTFS_WIN32`（因 Linux `ext4-casefold` 并不拦截 `CON.txt` 或 `:`）。
> 2. **三类判断严格正交：**
>    - **路径合法性：** 单条路径本身是否违反通用或目标策略语法/编码边界；
>    - **碰撞判定：** 两条**各自合法**的路径在目标文件系统上是否指向同一物理对象（含文件/目录前缀冲突）；
>    - **目标无损表示性：** 如非 UTF-8 原始 POSIX 字节在 Windows/APFS 下无法无损表示为 Unicode 路径，直接在语法/编码层拒绝，绝不替换为 `?` 或 `_`。

---

## 4. 路径数据结构与内存所有权（`TASK-02`）

建立严格的三层隔离模型，确保原始字节不可变（`raw=INTACT`）且所有权清晰：

### 4.1 `arcx_path_view`（公共只读借用视图，**不含 `collision_key`**）
```c
typedef enum arcx_path_encoding {
    ARCX_PATH_ENC_UNKNOWN    = 0,
    ARCX_PATH_ENC_UTF8       = 1, /* 经严格 RFC-3629 验证的 UTF-8（含纯 ASCII） */
    ARCX_PATH_ENC_RAW_POSIX  = 2, /* 含合法 POSIX 非 UTF-8 原始字节 */
    ARCX_PATH_ENC_UTF16_ORIG = 3  /* 源自 Windows UTF-16 严格转换 */
} arcx_path_encoding;

typedef struct arcx_path_view {
    const uint8_t     *raw_bytes;    /* 不可变原始路径字节切片；严禁修改；不一定 NUL 结尾 */
    size_t             raw_len;      /* 精确字节长度，不可用 strlen() 替代 */
    arcx_path_encoding encoding;     /* 编码状态标记 */
    const char        *display_utf8; /* 保证 NUL 结尾的合法 UTF-8 安全展示串（不可用于 OS open()） */
} arcx_path_view;
```
- **所有权与有效期：** `arcx_path_view` **永远不拥有内存**（pure non-owning borrowed view）。其 `raw_bytes` 与 `display_utf8` 由生成它的 `arcx_prepared_path` / 错误诊断对象 / 操作回调上下文托管；调用方**严禁**对视图字段执行 `free()`，且不得在回调或拥有对象释放后保存悬垂指针。

### 4.2 `arcx_prepared_path`（内部路径准备对象，完全拥有堆内存）
```c
typedef struct arcx_path_component {
    const uint8_t *raw_comp;     /* 指向 owned raw_bytes 内部组件切片（无额外拷贝，不可改） */
    size_t         raw_comp_len;
    char          *coll_key;     /* 堆分配的策略碰撞键（NUL 结尾，仅用于 Trie 比较/索引） */
    size_t         coll_key_len;
} arcx_path_component;

typedef struct arcx_prepared_path {
    uint8_t             *raw_bytes;    /* 堆拷贝的原始输入（末尾附加保护 NUL，长度恒为 raw_len） */
    size_t               raw_len;
    arcx_path_encoding   encoding;
    char                *display_utf8; /* 内部生成的安全展示串（0x00..0x1F/0x7F/非UTF8 转 \xHH） */
    arcx_path_policy     policy;
    uint8_t              is_dir;       /* 1 = 目录条目（含显式尾随 '/' 或后端目录类型） */
    size_t               comp_count;
    arcx_path_component *comps;        /* 逐组件切片与独立碰撞键 */
} arcx_prepared_path;
```
- **所有权与释放：** 统一通过内部函数 `arcx_prepared_path_create(...)` 构造，并经唯一释放入口 `arcx_prepared_path_destroy(arcx_prepared_path *p)` 释放（支持任意中途 OOM 局部回滚；可通过内部 `arcx_prepared_path_as_view(const arcx_prepared_path *p)` 生成只读 `arcx_path_view`）。
- **`display_utf8` 可信边界：** 仅由 `libarcx` 路径模块内部按 `raw_bytes` + `raw_len` 生成（保证严格合法 UTF-8、无 `\0` 截断与终端控制序列注入），仅供日志、JSON `display_utf8`、错误信息展示；**绝不允许传入 POSIX `openat()` 或 Win32 `CreateFileW()`**。

---

## 5. 路径解析与安全检查完整流程（`TASK-03`）

对每一条归档输入 `(raw, raw_len, is_dir, policy, limits)` 按严格固定顺序执行以下 **13 步**：

1. **输入参数与长度预检：** 检查 `raw != NULL`、`raw_len > 0`（拒绝空路径），且 `raw_len <= limits->max_path_length`（超限报 `ARCX_ERR_RESOURCE_LIMIT`）。
2. **内嵌 NUL 检查：** `memchr(raw, '\0', raw_len) != NULL` 一律拒绝（`ARCX_ERR_SECURITY_REJECTED`，`ERR_PATH_EMBEDDED_NUL`）。*(注：对被拒绝路径如需在外部错误对象返回诊断视图，可由诊断辅助构造含 `\x00` 转义的 `display_utf8`)*。
3. **严格 RFC-3629 UTF-8 校验：** 全扫描确定编码：
   - 拒绝过长编码（overlong：`0xC0`/`0xC1`、`<0xE0 0xA0`、`<0xF0 0x90`）；
   - 拒绝 UTF-16 代理对码点（`U+D800`–`U+DFFF`，即 `0xED 0xA0..BF`）；
   - 拒绝超范围码点（`> U+10FFFF`，即 `0xF4 > 0x8F` 或 `>= 0xF5`）；
   - 拒绝截断序列与非法续字节（`(b & 0xC0) != 0x80`）。
   - 全合法记录 `ARCX_PATH_ENC_UTF8`，任一非法字节序列标为 `ARCX_PATH_ENC_RAW_POSIX`（绝不替换为 `?`/`_`）。
4. **`display_utf8` 生成：** 将 `< 0x20`、`0x7F` 及非 UTF-8 原始字节（若为 `RAW_POSIX`）转义为 `\xHH` 写入独立展示缓冲；原 `raw_bytes` 保持逐字节不变。
5. **绝对路径、盘符、UNC 与设备前缀检查：**
   - `raw[0] == '/'` -> 拒绝绝对路径（`ARCX_ERR_SECURITY_REJECTED`）；
   - `raw_len >= 2 && is_ascii_alpha(raw[0]) && raw[1] == ':'` -> 拒绝 Win32 盘符（`ARCX_ERR_SECURITY_REJECTED`）。
6. **反斜杠 `\` 规则裁决（§5.1）：**
   - **最终规则：** ARCX 归档条目路径语法以 `/` 为唯一分隔符，**4 种策略统一拒绝 `memchr(raw, '\\', raw_len) != NULL`**（统一返回 `ARCX_ERR_SECURITY_REJECTED` / `ERR_BACKSLASH_SEP`）。此规则同时封堵 `sub\evil.txt`、UNC（`\\host\share`）、设备前缀（`\\?\`、`\\.\`）与混用 `a\..\b` 穿越，且 100% 保持 `P0-10` `10_backslash_sep` 在四策略下的既有结果。宿主机本地含 `\` 的普通文件名（`host_input_path`）不混同于归档提取相对路径规则。
7. **策略 UTF-8 门禁：** 若 `policy != POSIX_BYTES` 且 `encoding == ARCX_PATH_ENC_RAW_POSIX`，立即拒绝（`ARCX_ERR_SECURITY_REJECTED` / `ERR_INVALID_UTF8`）。
8. **组件切分与重复分隔符折叠：** 按 `/` 切分组件，折叠连续 `/`（如 `sub//file.bin` -> `["sub", "file.bin"]`，记录原始末尾含 `/` 或入参 `is_dir` 为目录属性）；若切分后 `comp_count == 0`（如 `"///"`）报空路径拒绝（`ARCX_ERR_INVALID_ARGUMENT`）；若 `comp_count > limits->max_directory_depth` 报 `ARCX_ERR_RESOURCE_LIMIT`。
9. **`.` 与 `..` 穿越检查：** 逐组件严格比较 `clen == 1 && comp[0] == '.'` 与 `clen == 2 && comp[0] == '.' && comp[1] == '.'`，命中即拒绝（`ARCX_ERR_SECURITY_REJECTED`）。
10. **Windows 特殊字符、保留设备名与尾随点空格检查（`NTFS_WIN32` 与 `CROSS_STRICT`，逐组件）：**
    - **尾随空格/句点：** `comp[clen - 1] == ' ' || comp[clen - 1] == '.'` 立即拒绝（防 Win32 静默剥离绕过扩展名或覆写）。
    - **非法字符：** 拒绝 `< > : " / \ | ? *` 及 ASCII `0x00`–`0x1F`。
    - **保留设备名：** 截取首 `.` 前缀主干 `stem`（再剥离 `stem` 尾随空格以防御 `"CON .txt"` 变体），ASCII 大小写无关比对 `CON`、`PRN`、`AUX`、`NUL`、`COM1`–`COM9`、`LPT1`–`LPT9`（自动覆盖 `NUL.txt`、`con.tar.gz`、`COM1.bin` 等带扩展名变体），命中即拒绝（`ARCX_ERR_SECURITY_REJECTED`）。
11. **不可变深拷贝固化 `raw_bytes`：** 拷贝原始输入字节并记录各组件相对偏移与长度。
12. **每组件计算 `collision_key`（第 6 节）：** 按策略计算每个组件的 `coll_key`。
13. **写入 Collision Engine Trie 并检查文件/目录前缀冲突（第 7 节）：** 检查精确重复、大小写碰撞、NFC/NFD 碰撞及文件-目录前缀冲突。

---

## 6. Unicode 规范边界（`TASK-03 §5.2`）

1. **校验与写盘零替换：** 严格使用自主 RFC-3629 字节态校验器 + `utf8proc`（仅用于比较键）；遇到非法 UTF-8 时，在支持原始字节的 `POSIX_BYTES` 保留原始字节（或以 `raw_hex` 导出 JSON），在其他策略下直接拒收条目，**严禁替换成 `?` 或 `_` 后继续写盘**。
2. **`utf8proc` API 最小安全子集：**
   - **`NTFS_WIN32`：** 循环调用 `utf8proc_iterate(p, rem, &cp)` -> `utf8proc_tolower(cp)` -> `utf8proc_encode_char(...)`（1:1 映射，不展开 `ß -> ss`，不折叠 NFC/NFD）；
   - **`MACOS_APFS` / `CROSS_STRICT`：** 调用 `utf8proc_map(comp, len, &mapped, UTF8PROC_STABLE | UTF8PROC_DECOMPOSE | UTF8PROC_CASEFOLD)`（显式不传递 `COMPAT` / `IGNORE` / `STRIPCC` / `LUMP` 等会消除语义差异的标志），计算后立刻深拷贝至引擎可控缓冲并调用 `utf8proc_free(mapped)` 释放。
   - **全局 `locale` 隔离：** 全程 `0` `setlocale()` 调用。

---

## 7. Collision Engine 算法与目录树 Trie 设计（`TASK-04`）

1. **为何选用目录树 Trie（替代 $O(N^2)$ 扁平列表）：**
   - 扁平前缀循环在 10 万+ 条目时会发生平方级性能崩溃；**目录树 Trie** 使单条目插入/冲突检测复杂度固定为 $O(\sum_{k=0}^{d-1} |key_k|)$，与已归档总数无关。
2. **数据结构定义：**
   - 每个 `arcx_trie_node` 代表一个目录或普通文件，持有：
     - `char *key` / `size_t key_len`（当前层组件规范化碰撞键）
     - `uint8_t *raw_comp` / `size_t raw_comp_len`（首个胜出条目的该层原始组件字节，用于事后细分报错：`EXACT` vs `UNICODE_NORM` vs `CASE`）
     - `uint8_t node_type`（`DIR` vs `FILE`）与 `uint8_t implicit_dir`（由父级路径隐式补齐还是归档显式条目）
     - `children` 哈希表（开放寻址或拉链桶，FNV-1a/Wyhash 64-bit 散列 `(key, key_len)`，负载因子超 `0.7` 自动倍增扩容）
3. **冲突裁决表：**
   - **祖先组件遍历（`i = 0 .. comp_count - 2`）：**
     - 子节点不存在 -> 创建隐式 `DIR` 节点并继续向下；
     - 子节点存在且为 `FILE` -> **`ARCX_ERR_CONFLICT`**（`COLLISION_FILE_DIR`：文件阻止创建同名子目录，涵盖 `08_file_then_subfile` 与 `20_case_file_vs_subdir`）；
     - 子节点存在且为 `DIR` -> 继续向下。
   - **末级组件落地（`i = comp_count - 1`）：**
     - 子节点不存在 -> 插入 `FILE` 或 `DIR` 节点；
     - 已有 `DIR` vs 新来 `FILE` 或 已有 `FILE` vs 新来 `DIR` -> **`ARCX_ERR_CONFLICT`**（`COLLISION_FILE_DIR`，涵盖 `09_dir_then_samefile`）；
     - 已有 `DIR` vs 新来 `DIR` -> 允许合并（同目录多次出现属合法 TAR/ZIP 常规情况；若首条为显式且本次亦重复可按需记录非致命提示，绝不产生文件覆写）；
     - 已有 `FILE` vs 新来 `FILE` -> **`ARCX_ERR_CONFLICT`**。进一步按祖先至末级每组件 `raw_comp` 比对：全相同为 **`COLLISION_EXACT`**（涵盖 `07_duplicate_exact` 与折叠 `//` 后的 `18_dup_slash_collapse`）；若差异组件经 `UTF8PROC_STABLE | UTF8PROC_DECOMPOSE` 分解后字节相等则为 **`COLLISION_UNICODE_NORM`**（涵盖 `01_nfc_vs_nfd_cafe`）；否则为 **`COLLISION_CASE`**（涵盖 `02`/`03`/`04`/`05`/`06`）。
4. **安全与内存边界：**
   - Trie 插入计数受 `limits->max_entries` 约束，最大深度受 `limits->max_directory_depth` 约束；
   - Trie 销毁与清理严格采用**显式堆栈迭代遍历**（严禁递归释放以规避深树爆栈风险）；
   - 查找/比对只读取 `coll_key`，**零路径回写或篡改 `raw_bytes`**。

---

## 8. `utf8proc 2.12.0` 双平台依赖策略（`TASK-05`）

| 维度 | 规范要求 |
|---|---|
| **固定版本与许可** | 上游组件：`utf8proc` **`2.12.0`**（Unicode **`18.0.0`**），许可证：**`MIT / Expat`** |
| **Linux `SYSTEM` 模式** | `ARCX_DEPENDENCY_MODE=SYSTEM` 下仅离线检索系统开发包（`find_package(utf8proc CONFIG QUIET)` -> `pkg_check_modules(libutf8proc)` -> `find_path`/`find_library`），找不到直接 `FATAL_ERROR`；私有链接并依赖 `--exclude-libs,ALL` + `libarcx.map` 防止符号渗漏 |
| **Windows 与 `PORTABLE` 模式（离线自包含）** | 通过独立准备脚本（`scripts/prepare_utf8proc.{sh,ps1}`，不在 CMake configure 期执行）从官方发布包 `https://github.com/JuliaStrings/utf8proc/archive/refs/tags/v2.12.0.tar.gz` 下载，强制比对硬编码官方 **`SHA-256`** 后解压至离线厂商目录 `third_party/utf8proc/`（或经 `-DARCX_UTF8PROC_SOURCE_DIR=` 传入离线源路径）；CMake 全程强制 `FETCHCONTENT_FULLY_DISCONNECTED=ON` 禁止静默联网 |
| **Windows DLL 符号零泄漏红线** | 静态编译内嵌 `utf8proc.c` + `utf8proc_data.c` 时**必须定义 `-DUTF8PROC_STATIC` 且保持 `C_VISIBILITY_PRESET hidden`**，阻止 `utf8proc.h` 默认添加 `__declspec(dllexport)`，确保 Windows `arcx.dll` 仍保持严格精确的公共符号白名单 |
| **许可证归档与 SBOM** | 随库归档上游 `LICENSE.md` 至 `third_party/licenses/utf8proc-2.12.0-LICENSE.md`，并在 `PORTABLE`/发布清单及 SPDX/CycloneDX SBOM 中记录组件名、版本 `2.12.0`、Unicode `18.0.0`、校验和与 `MIT` SPDX 标识 |
| **升级与漏洞响应流程** | 任何版本升级或安全补丁必须：1) 重新核对官方源码哈希；2) 全量重跑 `P1-02B` 20×4 矩阵 + 13 项边界集 + Windows NTFS 实卷测试 + ASan/UBSan + LibFuzzer/OSS-Fuzz 回归集；3) 更新 SBOM 与文档记录 |

---

## 9. 完整测试矩阵映射（`TASK-06`：保留 `P0-10` 20 组用例 + 13 项增补边界）

### 9.1 映射原则（公共模型误差码对应）
- `OK` -> `ARCX_STATUS_OK`
- `ERR_BACKSLASH_SEP` / `ERR_INVALID_UTF8` / `ERR_WIN_RESERVED` / `ERR_WIN_ILLEGAL_CHAR` / `ERR_TRAILING_SPACE_DOT` / `ERR_TRAVERSAL` / `ERR_PATH_NUL` -> `ARCX_STATUS_ERROR` (`ARCX_ERR_SECURITY_REJECTED` + 细粒度 `code`)
- `ERR_EMPTY_PATH` / `ERR_INVALID_ARG` -> `ARCX_STATUS_ERROR` (`ARCX_ERR_INVALID_ARGUMENT`)
- `ERR_PATH_TOO_LONG` / `ERR_DEPTH_EXCEEDED` -> `ARCX_STATUS_ERROR` (`ARCX_ERR_RESOURCE_LIMIT`)
- `ERR_COLLISION_*` -> `ARCX_STATUS_ERROR` (`ARCX_ERR_CONFLICT` + 细粒度 `code`)

### 9.2 原 `P0-10` 20 组路径案例 × 4 策略完整映射表

| 原案例编号 | 输入路径（`e1` / `e2`） | 验证目标 | `POSIX_BYTES` | `NTFS_WIN32` | `MACOS_APFS` | `CROSS_STRICT` | 映射 `arcx_error_category` | `P1-02B` 新单测函数/用例名 |
|---|---|---|---|---|---|---|---|---|
| `01_nfc_vs_nfd_cafe` | `dir/café.txt` vs `dir/cafe\u0301.txt` | NFC vs NFD 等价碰撞 | `OK / OK` | `OK / OK` | `COLLISION_UNICODE_NORM` | `COLLISION_UNICODE_NORM` | `CONFLICT` | `test_path_collision::nfc_vs_nfd` |
| `02_ascii_case` | `Readme.md` vs `README.MD` | ASCII 大小写碰撞 | `OK / OK` | `COLLISION_CASE` | `COLLISION_CASE` | `COLLISION_CASE` | `CONFLICT` | `test_path_collision::ascii_case` |
| `03_unicode_case_eacute` | `cafÉ.txt` vs `café.txt` | Unicode 拉丁重音大小写 | `OK / OK` | `COLLISION_CASE` | `COLLISION_CASE` | `COLLISION_CASE` | `CONFLICT` | `test_path_collision::unicode_case_eacute` |
| `04_unicode_case_greek` | `Ω.txt` vs `ω.txt` | Unicode 希腊字母大小写 | `OK / OK` | `COLLISION_CASE` | `COLLISION_CASE` | `COLLISION_CASE` | `CONFLICT` | `test_path_collision::unicode_case_greek` |
| `05_german_sharp_s` | `straße.txt` vs `STRASSE.txt` | `1:1 tolower` vs 全 `CASEFOLD` 差异 | `OK / OK` | `OK / OK` | `COLLISION_CASE` | `COLLISION_CASE` | `CONFLICT` | `test_path_collision::german_sharp_s` |
| `06_nfc_plus_case` | `CAFÉ.txt` vs `cafe\u0301.txt` | NFC+大写 vs NFD+小写 | `OK / OK` | `OK / OK` | `COLLISION_CASE` *(或 NFD+Case 组合冲突)* | `COLLISION_CASE` | `CONFLICT` | `test_path_collision::nfc_plus_case` |
| `07_duplicate_exact` | `sub/file.bin` ×2 | 精确路径重复 | `COLLISION_EXACT` | `COLLISION_EXACT` | `COLLISION_EXACT` | `COLLISION_EXACT` | `CONFLICT` | `test_path_collision::duplicate_exact` |
| `08_file_then_subfile` | `pkg/item` vs `pkg/item/sub.txt` | 先文件后同名目录子文件 | `COLLISION_FILE_DIR` | `COLLISION_FILE_DIR` | `COLLISION_FILE_DIR` | `COLLISION_FILE_DIR` | `CONFLICT` | `test_path_collision::file_then_subfile` |
| `09_dir_then_samefile` | `pkg/obj` (dir) vs `pkg/OBJ` (file) | 先目录后大小写碰撞文件 | `OK / OK` | `COLLISION_FILE_DIR` | `COLLISION_FILE_DIR` | `COLLISION_FILE_DIR` | `CONFLICT` | `test_path_collision::dir_then_samefile` |
| `10_backslash_sep` | `sub\evil.txt` | 反斜杠分隔符统一拒收 | `ERR_BACKSLASH_SEP` | `ERR_BACKSLASH_SEP` | `ERR_BACKSLASH_SEP` | `ERR_BACKSLASH_SEP` | `SECURITY_REJECTED` | `test_path_parser::backslash_sep` |
| `11_win_reserved_con` | `CON` | Windows 保留设备名 | `OK` | `ERR_WIN_RESERVED` | `OK` | `ERR_WIN_RESERVED` | `SECURITY_REJECTED` | `test_path_parser::win_reserved_con` |
| `12_win_reserved_nul_ext` | `sub/nul.tar.gz` | 保留主干带多扩展名 | `OK` | `ERR_WIN_RESERVED` | `OK` | `ERR_WIN_RESERVED` | `SECURITY_REJECTED` | `test_path_parser::win_reserved_nul_ext` |
| `13_win_illegal_colon` | `sub/a:b.txt` | Windows 非法字符（ADS/冒号） | `OK` | `ERR_WIN_ILLEGAL_CHAR` | `OK` | `ERR_WIN_ILLEGAL_CHAR` | `SECURITY_REJECTED` | `test_path_parser::win_illegal_colon` |
| `14_trailing_space` | `sub/name ` | 组件尾随空格 | `OK` | `ERR_TRAILING_SPACE_DOT` | `OK` | `ERR_TRAILING_SPACE_DOT` | `SECURITY_REJECTED` | `test_path_parser::trailing_space` |
| `15_trailing_dot` | `sub/name.` | 组件尾随句点 | `OK` | `ERR_TRAILING_SPACE_DOT` | `OK` | `ERR_TRAILING_SPACE_DOT` | `SECURITY_REJECTED` | `test_path_parser::trailing_dot` |
| `16_raw_non_utf8_posix` | `bin/\xFF\xFE.dat` ×2 | 非 UTF-8 原始字节保真 vs 拒绝 | `OK / COLLISION_EXACT` | `ERR_INVALID_UTF8` | `ERR_INVALID_UTF8` | `ERR_INVALID_UTF8` | `CONFLICT` / `SECURITY_REJECTED` | `test_path_collision::raw_non_utf8` |
| `17_valid_emoji_zh` | `dir/中文_🚀.txt` | 多字节 UTF-8 与 4 字节 Emoji 保真 | `OK` | `OK` | `OK` | `OK` | `ARCX_STATUS_OK` | `test_path_parser::valid_emoji_zh` |
| `18_dup_slash_collapse` | `sub//file.bin` vs `sub/file.bin` | 重复 `/` 折叠后精确碰撞 | `COLLISION_EXACT` | `COLLISION_EXACT` | `COLLISION_EXACT` | `COLLISION_EXACT` | `CONFLICT` | `test_path_collision::dup_slash_collapse` |
| `19_trailing_space_dot_mix` | `sub/evil . ` | 混合尾随空格+句点 | `OK` | `ERR_TRAILING_SPACE_DOT` | `OK` | `ERR_TRAILING_SPACE_DOT` | `SECURITY_REJECTED` | `test_path_parser::trailing_space_dot_mix` |
| `20_case_file_vs_subdir` | `pkg/sub` vs `PKG/SUB/leaf.txt` | 大小写碰撞父文件与子目录 | `OK / OK` | `COLLISION_FILE_DIR` | `COLLISION_FILE_DIR` | `COLLISION_FILE_DIR` | `CONFLICT` | `test_path_collision::case_file_vs_subdir` |

> *(注：第 06 组 `CAFÉ.txt` vs `cafe\u0301.txt` 在 `P0-10` 原型 `classify_diff_cause` 中先经纯 `DECOMPOSE` 检测未相等，故归入 `ERR_COLLISION_CASE`；无论是按规范碰撞还是大小写碰撞，均返回 `ARCX_ERR_CONFLICT`，且单测可保留此精确子码或细分组合子码。)*

### 9.3 新增 13 项必须覆盖的补充单元测试映射（均为新增测试 `NEED_NEW=YES`）

| 补充编号 | 场景 | 全策略预期结果与分类 | 新增测试名 |
|---|---|---|---|
| `S-01` | 空路径 `""` | 拒绝：`ARCX_ERR_INVALID_ARGUMENT` | `test_path_parser::empty_path` |
| `S-02` | 内嵌 NUL (`"dir/a\0b.txt"`) | 拒绝：`ARCX_ERR_SECURITY_REJECTED` | `test_path_parser::embedded_nul` |
| `S-03` | 全斜杠/空组件（`"///"`） | 拒绝：`ARCX_ERR_INVALID_ARGUMENT`（区别于 `sub//file.bin` 折叠后仍具非空组件） | `test_path_parser::slash_only_empty_comps` |
| `S-04` | 多重连续分隔符（`"a///b//c.txt"` vs `"a/b/c.txt"`） | 折叠为 `["a","b","c.txt"]` 并检出 `COLLISION_EXACT`（`ARCX_ERR_CONFLICT`）；`"dir///"` 折叠为目录 `["dir"]` | `test_path_collision::multi_slash_collapse` |
| `S-05` | 绝对路径（`"/etc/passwd"`、`"//root"`） | 拒绝：`ARCX_ERR_SECURITY_REJECTED` | `test_path_parser::absolute_leading_slash` |
| `S-06` | UNC 与 Win32 设备/盘符路径（`\\server\s`、`\\?\C:\x`、`\\.\NUL`、`C:rel`、`C:\abs`） | 全 4 策略一律拒绝：`ARCX_ERR_SECURITY_REJECTED` | `test_path_parser::win_prefixes_unc_device` |
| `S-07` | 深层组件（129 层超默认 `max_directory_depth=128`；及放宽限制下 1,000 层迭代清理） | 超限报 `ARCX_ERR_RESOURCE_LIMIT`；1,000 层清理零栈溢出（ASan 验证） | `test_path_collision::deep_tree_and_limit` |
| `S-08` | 超长路径（4097B 超默认 `max_path_length=4096`） | 超限报 `ARCX_ERR_RESOURCE_LIMIT` | `test_path_parser::oversized_path_limit` |
| `S-09` | UTF-8 边界与畸形序列（`U+0080`/`U+07FF`/`U+0800`/`U+D7FF`/`U+E000`/`U+10FFFF`；过长 `\xC0\xAF`/`\xE0\x80\xAF`/`\xF0\x80\x80\xAF`；代理对 `\xED\xA0\x80`；超上限 `\xF4\x90\x80\x80`；截断与孤立续字节） | 合法极值均接受；非法字节在 `POSIX_BYTES` 标 `RAW_POSIX` 且可无损构造 `display_utf8` `\xHH`，其余 3 策略全拒绝 `ARCX_ERR_SECURITY_REJECTED` | `test_path_utf8::rfc3629_boundaries_and_malformed` |
| `S-10` | Unicode 大小写映射差异（`İ`/`i\u0307`、`Σ`/`σ`/`ς`、`CON .txt` 空间主干） | 按对应策略正确折叠且不修改 `raw_bytes`；`"CON .txt"` 等全覆盖 Win32 保留名拦截 | `test_path_collision::unicode_case_edge_and_win_stem` |
| `S-11` | 文件/目录双向前缀冲突（同目录 `a` dir 后 `a/b` 合法合并、`a` file 后 `a/b` 拒收、`a/b` 后 `a` file 拒收、大小写折叠父目录碰撞） | 冲突均报 `ARCX_ERR_CONFLICT` (`COLLISION_FILE_DIR`) | `test_path_collision::file_dir_bidirectional` |
| `S-12` | `raw_bytes` 全路径不可变验证（含 accepted 路径与被拒路径的诊断视图） | 断言 `memcmp(raw, view.raw_bytes, raw_len) == 0` 恒成立，且 `display_utf8` 为合法 UTF-8 | `test_path_parser::raw_bytes_immutable_invariant` |
| `S-13` | OOM 注入分配失败回滚与 ASan 清理路径 | 模拟第 $k$ 次堆分配失败后，零部分内存泄漏、Trie 保持一致状态、`detect_leaks=1` `PASS` | `test_path_oom::oom_rollback_and_leak_free` |

> **macOS 实卷重申：** 本表 `MACOS_APFS` 单元测试验证内存规范计算与碰撞键逻辑，**macOS APFS 真实内核卷验证继续保持 `DEFERRED`**，严禁冒充实机验证通过。

---

## 10. 安全威胁与失败处理设计

1. **ZipSlip / 混合分隔符穿越：** 由前置 `.`/`..`/前导 `/` / `\` 全局拒收与盘符/UNC/设备检查阻断，不经过字符串拼接回退。
2. **Win32 保留名/ADS/尾点绕过：** 逐组件校验 `< > : " | ? *`（含 NTFS Alternate Data Stream 冒号）、保留名 + `.扩展名` + 主干尾部空格，以及组件末尾 `' '` / `'.'`。
3. **非 UTF-8 替换碰撞与终端注入：** 绝不将非法字节替换成 `?`/`_`；`display_utf8` 对全部控制字符 `0x00`–`0x1F`、`0x7F` 及非 UTF-8 字节进行 `\xHH` 转义。
4. **OOM 与算法复杂度 DoS 防御：** 目录树 Trie 按条目哈希均摊 $O(1)$ 查找每层子项；受 `max_entries`、`max_path_length`、`max_directory_depth` 预算约束；失败返回明确 `ARCX_ERR_CONFLICT` / `ARCX_ERR_SECURITY_REJECTED` / `ARCX_ERR_RESOURCE_LIMIT` / `ARCX_ERR_INVALID_ARGUMENT` / `ARCX_ERR_INTERNAL` 并完整清理局部堆分配。

---

## 11. `P1-02B-01` ～ `P1-02B-05` 后续实施任务拆分

| 子任务 | 职责范围与交付物 | 前置依赖 | 验收标准 |
|---|---|---|---|
| **`P1-02B-01`** | **CMake `utf8proc 2.12.0` 双模式接入与许可证/SBOM 归档**：新增离线校验脚本 `scripts/prepare_utf8proc.{sh,ps1}`（官方 SHA-256 校验）、更新 `ArcxDependencies.cmake` 支持 Linux `SYSTEM` 与离线 `PORTABLE`/Windows `UTF8PROC_STATIC` 静态内嵌、归档 MIT `LICENSE.md`；验证 `libarcx.so` & `arcx.dll` **零 `utf8proc_*` 导出符号** | 本设计审查冻结批准 | Linux GCC/Clang & Windows MSVC/Clang 离线构建 `RC=0`；ELF/PE 精确导出审计零泄漏 |
| **`P1-02B-02`** | **数据结构、RFC-3629 UTF-8 校验、`display_utf8` 与组件解析器**：交付 `include/arcx/` 路径草案视图（如需公开）与内部 `arcx_prepared_path`、13 步解析与合法性检查、不可变 `raw_bytes` 断言 | `P1-02B-01` | 全部语法/UTF-8/Windows/安全单测（`10–15`, `17`, `19`, `S-01..S-12` 合法性部分）PASS |
| **`P1-02B-03`** | **Collision Engine（目录树 Trie + `utf8proc` 键生成 + 文件/目录前缀检查）**：实现 `arcx_collision_index`、`POSIX_BYTES` / `NTFS_WIN32` / `MACOS_APFS` / `CROSS_STRICT` 键生成与原因细分、显式迭代销毁 | `P1-02B-02` | 完整 20×4 矩阵 + `S-04`/`S-07`/`S-10`/`S-11` 全量 PASS，ASan/UBSan 零泄漏 |
| **`P1-02B-04`** | **OOM 回滚验证、Fuzz Target / 压测、ABI 导出与文档更新**：实现 `S-13` 分配失败回滚测试、更新精确符号白名单与 C11/C++17 消费者测试 | `P1-02B-03` | Linux GCC/Clang + ASan+UBSan + TSan + C11/C++17 + `pkg-config --static` 全 PASS |
| **`P1-02B-05`** | **Windows 独立验证包、GitHub Actions 四平台验收与最终归档**：导出独立 Windows `P1-02B` 测试包实测（`MSVC` + `Clang`）、核验四平台 CI PASS、更新 `MANIFEST.md`/`SHA256SUMS.txt` | `P1-02B-04` | 四平台实机 + 云端 CI 全绿，提交外部独立复审 |

---

## 12. 尚未解决的风险及其验收门槛

| 风险项 | 当前状态 | 进入下一阶段或后续阶段的验收门槛 |
|---|---|---|
| **macOS APFS 实卷验证 (`OPEN-03`)** | **`DEFERRED`** | 本阶段继续只运行 `utf8proc` 规则模拟；必须在独立 macOS 实机阶段实测 APFS 大小写 + NFC/NFD 碰撞与 `.dylib` 导出后才允许去除 `PARTIAL`/`DEFERRED` 标记 |
| **Unicode 表版本偏移（NTFS `$UpCase` vs `utf8proc 2.12.0` Unicode `18.0.0`）** | `KNOWN_LIMITATION` | 在 `COMPATIBILITY_MATRIX` 与 `CROSS_STRICT` 文档中明确提示旧版格式化 NTFS 卷 `$UpCase` 对极生僻新字符的潜在差异，推荐默认严格基线选用 `CROSS_STRICT` |
| **Linux `ext4-casefold` / FUSE 策略扩展** | `PLANNED` (Deferred beyond `P1-02B`) | 不在 `P1-02B` 强行把 `CASE_INSENSITIVE` 塞入 `NTFS_WIN32`；留待未来按正交轴补充独立语法/折叠策略 |
| **Windows CI `utf8proc 2.12.0` 离线厂商包 SHA-256 落盘 (`OPEN-CI-01` 关联)** | `TO_IMPLEMENT (P1-02B-01)` | 在 `P1-02B-01` 接入前必须取得官方 `v2.12.0.tar.gz` 真实 SHA-256 并强制脚本校验；同时保留现有 LLVM CI 下载缺失 SHA-256 风险 `OPEN-CI-01` |
| **公共 C API 边界 (`arcx_path_view` 是否在 `P1-02B` 纳入 `include/arcx/types.h` 及 `check_checkpoint` `TO_REVIEW`)** | `UNFROZEN / TO_REVIEW` | 若 `P1-02B-02` 在 `include/arcx/types.h` 定义 `arcx_path_view`，须保持 `ARCX_API_FROZEN == 0` 且同步更新精确符号白名单与 C11/C++17 消费者；`P1-03`/`0.2` 前统一复核 `check_checkpoint` 去留 |
