# ARCX `P1-02B-00-R2` Path Engine 最终实现契约与设计冻结报告

- **文档状态：** **`ACCEPTED / DESIGN_FROZEN`**（已完成 R2 编码前细节冻结，批准进入 `P1-02B-01` 实施）
- **开发分支与历史基线：**
  - `P1-02A` 收口提交：`24d9cc7cedd94e78527c96cc09d7a49804b6c40d`（代码基线 `5acca86`，Run [`47509815775`](https://github.com/xiaokanchengyang/arcx-/actions/runs/47509815775) 四平台 `PASS`）
  - `P1-02B-00` 审查初稿：`2c7ffe7a197d503c6da91de7dd7d2987cab7bd32`（Run [`48742016258`](https://github.com/xiaokanchengyang/arcx-/actions/runs/48742016258) 四平台 `PASS`）
  - `P1-02B-00-R1` 修订基线：`042dc08ea62a1d0ee45982dac90c52cac9febf17`（分支 `phase1-p1-02a-context-error-cancel`）
  - 当前编码分支：`phase1-p1-02b-path-engine`（自 `042dc08ea62a1d0ee45982dac90c52cac9febf17` 拉出）
- **R2 冻结批准记录：** 2026-12-11 `TASK-00-R2` 针对快照时序、三类资源计数器独立性、唯一 Robin Hood SipHash 方案、目录合并语义、编码字段去歧义、公开/内部子码边界与 SipHash 官方向量测试全部闭环后正式冻结。

---

## 1. 当前架构与阶段边界

1. **已验收基线（`P1-01A` + `P1-02A`）：**
   - 公共头文件仅包含 [`export.h`](include/arcx/export.h)、[`version.h`](include/arcx/version.h)、[`arcx.h`](include/arcx/arcx.h)、[`types.h`](include/arcx/types.h)、[`error.h`](include/arcx/error.h)、[`context.h`](include/arcx/context.h)（`ARCX_API_FROZEN == 0`），导出表严格为 30 个公开符号；[`ArcxDependencies.cmake`](cmake/ArcxDependencies.cmake) 禁用静默联网且第三方开关默认 `OFF`。
2. **`P1-02B` 唯一职责域（后续子阶段）：**
   - 交付纯内存路径解析、RFC-3629 严格 UTF-8 校验、安全展示转义、基于双正交策略轴的合法性与碰撞键计算、抗哈希洪水与事务性目录树 Trie 碰撞索引，以及 `utf8proc 2.12.0` 离线接入；
   - **不**实现真实文件系统写盘（属 Phase 2+ `Filesystem Adapter`），**不**引入 `libarchive` / Backend Manager / JSON Writer / CLI `doctor`（分属 `P1-03`–`P1-05`）。
3. **未冻结状态重申：** `ARCX_API_FROZEN == 0` 维持不变；`arcx_context_check_checkpoint()` 与 `arcx_context_monotonic_now_ns()` 继续保持 `UNFROZEN / TO_REVIEW`。

---

## 2. 完整冲突与设计缺陷解决对照表（`C-01` ～ `C-11`）

| 编号 | 来源 / 审查发现 | 矛盾或安全/兼容性缺口 | R1 最终裁决与理由 |
|---|---|---|---|
| **C-01** | [`UNICODE_AND_PATHS.md`](docs/03-security/UNICODE_AND_PATHS.md) §4 vs [`ADR-0009`](docs/decisions/ADR-0009-unicode-and-path-model.md) / `P0-10` | `STRICT_POSIX_BYTES`、`CASE_INSENSITIVE`、`CROSS_PLATFORM_STRICT` 与 `POSIX_BYTES`、`NTFS_WIN32`、`MACOS_APFS`、`CROSS_STRICT` 混用 | 统一为 **`POSIX_BYTES`、`NTFS_WIN32`、`MACOS_APFS`、`CROSS_STRICT`**；内部落地为双正交策略枚举，拒绝将 `CASE_INSENSITIVE` 等同于 `NTFS_WIN32` |
| **C-02** | [`ADR-0009`](docs/decisions/ADR-0009-unicode-and-path-model.md) §1 vs [`PHASE1_IMPLEMENTATION_PLAN.md`](PHASE1_IMPLEMENTATION_PLAN.md) | 原实施计划误将 `collision_key` 放入 `arcx_path_view` | **剥离出 `arcx_path_view`**，仅由内部 `arcx_prepared_path` 与 Trie 索引持有 |
| **C-03** | [`UNICODE_AND_PATHS.md`](docs/03-security/UNICODE_AND_PATHS.md) §3.1 vs `P0-10` `10_backslash_sep` | 原文称 POSIX 原生文件名允许 `\`，但 `10_backslash_sep` 在 4 策略下全部拒收 | 明确区分宿主机 POSIX 本地文件名与 ARCX 归档条目相对路径；**归档路径以 `/` 为唯一分隔符，4 策略统一拒收 `\`** |
| **C-04** | `P0-10` 原型线性表 vs `max_entries=1,000,000` | 原型 $O(N^2)$ 扫描在大归档下退化 | 改为**目录树 Trie + 每目录 Keyed Hash 桶表**，销毁采用显式堆栈迭代遍历 |
| **C-05** | `P0-10` 11 个私有枚举 vs [`types.h`](include/arcx/types.h) `arcx_error_category` | 细粒度原因缺少稳定数值码，只靠字符串无法机器判别 | 保留 `arcx_error_category` 数值不变，补充 **`1101`–`1502` 稳定内部错误子码注册表**（见第 7 节） |
| **C-06** | `UNICODE_AND_PATHS.md` §3.2 vs Microsoft Naming Spec | 保留设备名遗漏 **`COM¹`–`COM³`、`LPT¹`–`LPT³`** 与主干尾空格（如 `"CON .txt"`） | 补齐 ASCII `1–9` + ISO-8859-1/UTF-8 上标 `¹²³` + 剥离主干尾空格 + 全扩展名 + 文件/目录双检（`TASK-01`） |
| **C-07** | 初版设计报告第 3 节对 NTFS 的过强断言 | 初版宣称 `utf8proc_tolower()` “精确对齐 NTFS `$UpCase`”，缺少跨 Windows 版本与目录级大小写敏感实证依据 | 正式修正为**“保守近似兼容的 1:1 Unicode 模型”**（见第 3 节），严禁宣称与内核 `$UpCase` 100% 等价 |
| **C-08** | 初版报告第 7 节无密钥 FNV-1a/Wyhash 与非事务插入 | 确定性哈希易遭恶意 Hash-Flooding DoS；深路径失败时新建的隐式祖先目录可能污染既有索引 | 强制采用**每实例 CSPRNG 128-bit 密钥 SipHash-2-4 + 硬探针上限 `64` + 节点预算 + 两阶段“预分配-单点提交”事务性插入**（见第 6 节） |
| **C-09** | `arcx_path_view` 输入态与输出态混淆 | 外部输入能否传 `display_utf8`、`ARCX_PATH_ENC_UTF16_ORIG` 存的是 UTF-16 还是 UTF-8 未明确 | 拆分 **`arcx_path_input`**（纯输入）与 **`arcx_path_view`**（库输出/回调借用视图），严格规定不可信展示串隔离与 `UTF16_ORIG` 真实字节含义（见第 4 节） |
| **C-10** | 第 5 步前导 `/` 检查与 `S-03` (`"///"`) 矛盾 | 若先判断 `raw[0] == '/'` 为 `SECURITY_REJECTED`，则 `"///"` 无法触发预期的 `INVALID_ARGUMENT` | 调整**Step 5 全分隔符零组件检测优先于 Step 6 前导 `/` 绝对路径拦截**，并明确普通文件 `is_dir=0` 带尾随 `/` 拒绝规则（见第 5 节） |
| **C-11** | 初版未核实官方 Release tarball 哈希 & `.github/workflows/ci.yml` 标题陈旧 | GitHub Release 资产 `utf8proc-2.12.0.tar.gz` 与标签源码快照字节流哈希不同；Windows CI 步骤名仍写 `4-Symbol`（实测 30 符号） | 实测锁定官方 Release 资产哈希 **`a393fbef...`**（commit `79cdd5a`），明确 Windows `SYSTEM = UNSUPPORTED`，同步更新 `ci.yml` 为 `30-Symbol` |

---

## 3. 双正交策略轴与 NTFS 兼容性安全决策（`TASK-02` & `TASK-05`）

### 3.1 真正落实双正交策略枚举（替代单枚举混用）

公开 Profile 维持 4 个规范标识符（不新增多余公开枚举），并在引擎内部显式拆分为**两条正交枚举**与**统一映射函数**：

```c
/* Axis A：路径语法与编码合法性策略（内部枚举） */
typedef enum arcx_path_syntax_policy {
    ARCX_SYNTAX_POSIX_BYTES  = 1, /* 通用归档语法 + 允许 RAW_POSIX + 允许 Win32 符号/保留名 */
    ARCX_SYNTAX_POSIX_UTF8   = 2, /* 通用归档语法 + 严格 RFC-3629 UTF-8 + 允许 POSIX 符号/保留名 */
    ARCX_SYNTAX_WIN32_STRICT = 3  /* 通用归档语法 + 严格 RFC-3629 UTF-8 + 全部 Win32 非法字符/保留名/尾随点空格拦截 */
} arcx_path_syntax_policy;

/* Axis B：组件碰撞键计算规则（内部枚举） */
typedef enum arcx_path_collision_policy {
    ARCX_COLL_RAW_BYTES         = 1, /* 原始字节精确比对 */
    ARCX_COLL_WIN32_1TO1_LOWER  = 2, /* utf8proc_tolower() 1:1 映射（保守近似 NTFS $UpCase） */
    ARCX_COLL_UNICODE_NFD_CFOLD = 3  /* UTF8PROC_STABLE | UTF8PROC_DECOMPOSE | UTF8PROC_CASEFOLD */
} arcx_path_collision_policy;
```

**公开 Profile 到双正交轴固定映射表：**

| 公开 Profile (`arcx_path_policy`) | Axis A (`syntax_policy`) | Axis B (`collision_policy`) | 扩展性说明 |
|---|---|---|---|
| **`POSIX_BYTES`** | `ARCX_SYNTAX_POSIX_BYTES` | `ARCX_COLL_RAW_BYTES` | 区分大小写 POSIX 挂载点 |
| **`NTFS_WIN32`** | `ARCX_SYNTAX_WIN32_STRICT` | `ARCX_COLL_WIN32_1TO1_LOWER` | 保守近似兼容 NTFS / Win32 |
| **`MACOS_APFS`** | `ARCX_SYNTAX_POSIX_UTF8` | `ARCX_COLL_UNICODE_NFD_CFOLD` | APFS/HFS+（实卷仍 `DEFERRED`） |
| **`CROSS_STRICT`** | `ARCX_SYNTAX_WIN32_STRICT` | `ARCX_COLL_UNICODE_NFD_CFOLD` | **推荐默认/跨平台最严基线** |

- **未来扩展示例（`ext4-casefold` / exFAT）：** 未来支持 Linux `ext4-casefold` 时，只需映射 `ARCX_SYNTAX_POSIX_UTF8` + 对应字符折叠 Axis B，无需复制解析器或 Trie 引擎，也绝不错误绑定 Win32 设备名约束。

### 3.2 NTFS `$UpCase` 核对分析与安全决策（`TASK-02`）

1. **Microsoft NTFS `$UpCase` 机制：** 每个 NTFS 卷在格式化时将 128 KiB（65,536 个 `wchar_t` 条目）的 `$UpCase` 元数据表写入卷根目录；内核在 `$I30` 目录 B 树中按该卷固定表执行 1:1 码元大写映射并按二进制排序对比，不做 NFC/NFD 规范折叠，也不做 `ß -> SS` 1:多展开。
2. **`utf8proc_tolower()` 语义差异：** `utf8proc 2.12.0` 的 `utf8proc_tolower()` 基于 **Unicode `18.0.0`** 的单码点 `lowercase_seqindex` 执行 1:1 映射。其与实际 NTFS 卷存在两类不可忽视的偏差：
   - **映射方向与版本漂移：** `$UpCase` 为卷格式化时期固化的大写映射（如旧版 Windows 10/Server 卷可能缺少 Unicode 15–18 新增字符对），且罕见多对一字符的正向大写与 `utf8proc_tolower()` 反向小写未必全同（如 `İ`/`I`、`ς`/`σ`/`Σ` 类多形映射）；
   - **OS API 与跨平台边界：** Windows 用户态 **`CompareStringOrdinal(..., bIgnoreCase=TRUE)`** 遵循当前宿主机 OS 字符表，在异机移动硬盘、历史卷与 Linux 预打包场景下均无法充当全卷通用 Oracle。
3. **NTFS 目录级大小写敏感模式（`FILE_CS_FLAG_CASE_SENSITIVE_DIR` / `fsutil`）：** 现代 Windows 允许对个别目录启用大小写敏感以服务 WSL；但由于归档可在默认非敏感卷、跨目录重放或被一般 Win32 应用读取，**启用 `NTFS_WIN32` 策略时绝不因某目录可能处于 case-sensitive 模式而放宽大小写碰撞检查**；若调用方明确把特定目录树视为纯粹区分大小写目录（且仅关心语义），只能显式选择支持敏感目录的独立组合策略，而不能暗中弱化 `NTFS_WIN32`。
4. **最终安全决策：**
   - **明确弃用“精确匹配 / 精确对齐 NTFS `$UpCase`”表述**；将 `NTFS_WIN32` 正式定性为 **保守近似兼容模型（Conservative Approximate Compatibility Model）**：允许极少数历史/多对一边缘字符发生保守误拒（例如将个别在旧版卷不折叠而在 Unicode 18.0.0 折叠的大小写对判为 `COLLISION_CASE`），严禁出现常规可预见碰撞的静默覆盖；
   - **通用推荐：** 对跨平台归档制作与安全默认校验，优先推荐 **`CROSS_STRICT`**；
   - **Phase 2 落盘兜底：** 真实 Windows 宿主机写入阶段仍须依赖 OS 原生存在性检查与互斥打开标志（`CREATE_NEW` / `FILE_FLAG_OPEN_REPARSE_POINT` / `CompareStringOrdinal` 辅助核验），不把内存碰撞键当成替代内核写盘检查的唯一保障。

---

## 4. Path View 输入/输出生命周期与编码元数据去歧义契约（`TASK-04` & `TASK-00-R2 §2.5`）

采用**纯输入结构与库生成只读输出视图严格分离**的三层模型（保证原始字节 `raw=INTACT`、零信任外部展示串、消除 `UTF8`/`UTF16` 字段歧义）：

### 4.1 结构体边界定义

```c
/* raw_bytes 缓冲自身的当前实际编码（绝不标为 UTF16 以免误导下游！） */
typedef enum arcx_path_encoding {
    ARCX_PATH_ENC_UNKNOWN   = 0, /* 未知/未校验 */
    ARCX_PATH_ENC_UTF8      = 1, /* raw_bytes 已通过严格 RFC-3629 UTF-8 校验 */
    ARCX_PATH_ENC_RAW_POSIX = 2  /* raw_bytes 含非 UTF-8 合法原始 POSIX 字节 */
} arcx_path_encoding;

/* 可选：输入来源溯源编码（与 raw_bytes 实际存储编码严格分离） */
typedef enum arcx_path_source_encoding {
    ARCX_PATH_SRC_BYTES       = 0, /* 归档/字节流原生输入 */
    ARCX_PATH_SRC_WIN32_UTF16 = 1  /* 宿主机 Win32 UTF-16LE 经严格无损转入的 UTF-8 */
} arcx_path_source_encoding;

/* 1. 纯输入描述符（调用方填充；完全不含 display_utf8 与 encoding） */
typedef struct arcx_path_input {
    uint32_t                  struct_size;
    uint32_t                  version;
    const uint8_t            *raw_bytes;       /* 借用缓冲：调用期须有效且不可并发修改 */
    size_t                    raw_len;
    uint8_t                   is_dir;          /* 1 = 目录条目，0 = 普通条目 */
    uint8_t                   source_encoding; /* arcx_path_source_encoding 值 */
    uint8_t                   reserved[6];     /* 必须全 0 */
} arcx_path_input;

/* 2. 公共只读输出/回调借用视图（仅由 libarcx 内部构造输出，不含 collision_key） */
typedef struct arcx_path_view {
    const uint8_t     *raw_bytes;    /* 指向 owned 私有快照缓冲（当前实际编码见 encoding） */
    size_t             raw_len;
    arcx_path_encoding encoding;     /* 仅描述 raw_bytes 实际字节编码（UTF8 / RAW_POSIX） */
    const char        *display_utf8; /* 严格由 libarcx 生成的安全 UTF-8 展示串，严禁用于 open() */
} arcx_path_view;
```

*(附注：`arcx_prepared_path` 内部对象同步保存 `arcx_path_policy profile`、`arcx_path_syntax_policy syntax_policy`、`arcx_path_collision_policy collision_policy`、`arcx_path_source_encoding source_encoding`、私有快照 `raw_bytes`、`display_utf8` 及逐组件 `comps[i].raw_comp` / `comps[i].coll_key`，仅经 `arcx_prepared_path_create()` / `arcx_prepared_path_destroy()` 管理。)*

### 4.2 生命周期、快照与 Windows 宿主隔离强制规则

1. **禁止外部伪造展示串：** `arcx_path_input` 不含 `display_utf8`；即便未来某便捷接口按 `arcx_path_view` 接收值，调用方须设 `display_utf8 = NULL` 且库实现 100% 忽略输入 `display_utf8` 与 `encoding`。
2. **展示串唯一责任主体：** 所有 `display_utf8` 均由 `libarcx` 路径模块按私有快照生成（`0x00`–`0x1F`、`0x7F` 与非 UTF-8 字节统一 `\xHH` 转义），绝不反过来参与解析与碰撞。
3. **`arcx_prepared_path_as_view()` 失效规则：** 视图内指针生命周期严格绑定所属 `arcx_prepared_path`；一旦调用 `arcx_prepared_path_destroy(p)`，所有已取得视图立即失效，调用方绝不可 `free()` 或保留悬垂指针。
4. **编码元数据去歧义 & Windows 宿主隔离（`TASK-00-R2 §2.5`）：**
   - 当 Win32 宿主机路径经严格无损 UTF-16LE -> UTF-8 转换后，其 `raw_bytes` 中存放的已经是合法 **UTF-8** 字节，因此 `view.encoding` **必须标记为 `ARCX_PATH_ENC_UTF8`**，源特征仅留存于可选 `source_encoding = ARCX_PATH_SRC_WIN32_UTF16`，**绝不**把表示 UTF-8 的缓冲区标记为 `UTF16`，彻底避免下游误用 UTF-16 解析函数读取 UTF-8；
   - Windows 宿主机宽字符路径转换属于独立宿主 I/O 边界，与归档条目原始字节路径引擎保持隔离。

---

## 5. 冻结的 13 步“早快照后解析”流程与 Win32 完整规则（`TASK-01`/`TASK-06`/`TASK-00-R2 §2.1`）

**快照与时序原则：** 入口校验结构体、指针、长度与上限后，**立即深拷贝 `raw_bytes` 至内部私有快照（Step 2）**；后续 Step 3–Step 13 全程只读取内部私有快照，**不再反复读取外部 `input->raw_bytes` 缓冲**（消除 TOCTOU 风险；所有失败分支确定性释放该快照且外部数据不变）：

1. **入口与参数/长度上限预检（读取调用方元数据，尚未读取长内容）：**
   - `input == NULL` 或 `input->struct_size != sizeof(*input)` 或 `input->version != ARCX_API_DRAFT_VERSION` 或 `input->reserved[0..5]` 非全零或非法 `source_encoding` -> `ARCX_ERR_INVALID_ARGUMENT` (`1103`)；
   - `input->raw_bytes == NULL` -> `ARCX_ERR_INVALID_ARGUMENT` (`1103`)；
   - `input->raw_len == 0`（空路径 `""`）-> `ARCX_ERR_INVALID_ARGUMENT` (`1101`)；
   - `input->raw_len > limits->max_path_length` -> `ARCX_ERR_RESOURCE_LIMIT` (`1301`)。
2. **输入缓冲区立即私有快照（Early Deep-Copy Snapshot）：**
   - 在合法长度范围内一次性将 `input->raw_bytes[0 .. raw_len - 1]` 深拷贝到私有堆缓冲 `pp->raw_bytes`（末尾附加保护 NUL 字节，失败报 `ARCX_ERR_INTERNAL` / `1501`）；此后 Step 3–13 **仅读取 `pp->raw_bytes`**。
3. **内嵌 NUL 检查（读快照）：** `memchr(pp->raw_bytes, '\0', raw_len) != NULL` -> 构造含 `\x00` 转义的诊断后释放快照并报 **`ARCX_ERR_SECURITY_REJECTED`** (`1201`)。
4. **严格 RFC-3629 UTF-8 扫描 & `display_utf8` 生成（读快照）：**
   - 校验过长编码、代理对、`> U+10FFFF`、截断与非法续字节；合法标 `ARCX_PATH_ENC_UTF8`，任一非法字节标 `ARCX_PATH_ENC_RAW_POSIX`（绝不替换为 `?`/`_`）并生成可信 `\xHH` `display_utf8`。
5. **反斜杠 `\` 与 Win32 盘符检查（读快照，全策略生效）：**
   - `memchr(pp->raw_bytes, '\\', raw_len) != NULL` -> **`ARCX_ERR_SECURITY_REJECTED`** (`1202`)；
   - `raw_len >= 2 && is_ascii_alpha(pp->raw_bytes[0]) && pp->raw_bytes[1] == ':'` -> **`ARCX_ERR_SECURITY_REJECTED`** (`1203`)。
6. **全分隔符 / 零有效组件检测（读快照，先于前导 `/` 绝对路径拦截）：**
   - 全串均 `'/'`（`"/"`、`"///"`）无有效组件 -> **`ARCX_ERR_INVALID_ARGUMENT`** (`1102`)。
7. **前导 `/` 绝对路径拦截（读快照）：**
   - 含非 `'/'` 组件且 `pp->raw_bytes[0] == '/'`（`"/etc/passwd"`、`"//root"`）-> **`ARCX_ERR_SECURITY_REJECTED`** (`1204`)。
8. **策略 UTF-8 门禁：** `syntax_policy != ARCX_SYNTAX_POSIX_BYTES && encoding == ARCX_PATH_ENC_RAW_POSIX` -> **`ARCX_ERR_SECURITY_REJECTED`** (`1206`)。
9. **重复 `/` 折叠、尾随 `/` 与深度检查：** 连续 `/` 折叠使所有组件 `clen >= 1`；若 `has_trailing_slash && input->is_dir == 0` -> **`ARCX_ERR_INVALID_ARGUMENT`** (`1104`)；`comp_count > limits->max_directory_depth` -> **`ARCX_ERR_RESOURCE_LIMIT`** (`1302`)。
10. **`.` / `..` 与 Win32 组件安全检查（`syntax_policy == ARCX_SYNTAX_WIN32_STRICT`，目录/文件同等执行）：**
    - `.` / `..` -> `1205`；尾随 `' '` / `'.'` -> `1209`；非法字符 `< > : " / \ | ? *` / `0x00..0x1F` -> `1207`；
    - 完整保留设备名：截首个 `.` 前主干并剥离主干尾空格，匹配 `CON`/`PRN`/`AUX`/`NUL`/`COM1`–`COM9`/`LPT1`–`LPT9`/**`COM¹`–`COM³`/`LPT¹`–`LPT³`** -> **`ARCX_ERR_SECURITY_REJECTED`** (`1208`)。
11. **绑定组件只读切片：** 各 `comps[i].raw_comp` 直接指向内部快照 `pp->raw_bytes`（零二次外读）。
12. **按 Axis B 逐组件计算 `coll_key`：** `RAW_BYTES` / `WIN32_1TO1_LOWER`（保守近似）/ `UNICODE_NFD_CASEFOLD`。
13. **Trie 事务性插入与目录/文件语义裁决（见第 6 节）。**

---

## 6. Trie 唯一哈希方案、独立资源计数与事务性目录语义（`TASK-03` & `TASK-00-R2 §2.2–§2.4`）

### 6.1 唯一哈希实现方案与安全参数（R2 ADR 裁决）

- **唯一选定方案：** **Robin Hood Open Addressing 哈希表 + SipHash-2-4 + 每实例 128-bit OS CSPRNG 随机密钥**（移除所有备选链式/普通线性实现表述，代码中只保留单一实现）。
- **固定参数：** 负载因子上限 **`0.70`**（超阈值倍增扩容）；硬探测步数上限 **`ARCX_TRIE_MAX_PROBE_STEPS = 64`**；OS CSPRNG 获取失败严格 **Fail-Closed**（`ARCX_ERR_INTERNAL` / `1502`），**禁止退回无密钥哈希**；测试密钥注入仅允许编译期/内部白盒夹具（生产强依赖 `arcx_plat_random_bytes` 处理 POSIX `EINTR`/短读/`close` 校验及 Win32 `BCryptGenRandom`）。

### 6.2 三类严格分离的资源计数模型（`TASK-00-R2 §2.2`）

| 计数器 | 含义与边界 | 对应上限配置 |
|---|---|---|
| **`archive_entry_count`** | 实际提交并接纳的归档条目数（如插入 `a/b/c.txt` **只加 `1`**，不把 2 个隐式祖先算为条目！） | `limits->max_entries`（超限报 `1303`） |
| **`trie_node_count`** | Trie 当前总节点数（含隐式祖先目录 + 显式目录 + 文件，如插入 `a/b/c.txt` **加 `3`**） | 独立 `max_trie_nodes`（默认 `4,000,000` 或内部配置；超限报 `1306` `ARCX_PERR_TRIE_NODES_EXCEEDED`） |
| **`child_count`** | 单个父目录节点下的直接子节点数 | `max_children_per_dir`（默认 `min(max_entries, 262144)`；超限报 `1304`） |

### 6.3 同一碰撞键下的目录/文件语义裁决（`TASK-00-R2 §2.4`）

| 已有节点 vs 新来条目 | 策略处理结果 | 计数器变化 |
|---|---|---|
| **隐式 `DIR` + 显式 `DIR`（同原始名或仅折叠斜杠）** | **`ARCX_STATUS_OK`（幂等合并并升级为 `explicit_dir = 1`）** | `archive_entry_count += 1`，`trie_node_count += 0` |
| **已有 `DIR` + 重复显式 `DIR`（同原始名）** | **`ARCX_STATUS_OK`（幂等合并）** | `archive_entry_count += 1`，`trie_node_count += 0` |
| **已有 `DIR` + 不同原始大小写/NFD 但同 `coll_key` 的 `DIR`（如 `pkg/` + `PKG/` 或 `pkg/a.txt` + `PKG/b.txt`）** | **`ARCX_STATUS_OK`（允许目录级合并到同一物理目录节点；不覆写任何文件，保留首次胜出组件名并各自保持 `raw_bytes` 不变）** | 新建目录子条目正常计数，合并层 `trie_node_count += 0` |
| **已有 `DIR`（隐式或显式）+ 同键 `FILE`** | **`ARCX_ERR_CONFLICT` (`1404`, `COLLISION_FILE_DIR`)** | 全 0 变化（事务中止） |
| **已有 `FILE` + 同键子路径（`FILE -> sub`）或同名 `DIR`** | **`ARCX_ERR_CONFLICT` (`1404`, `COLLISION_FILE_DIR`)** | 全 0 变化（事务中止） |
| **已有 `FILE` + 同键 `FILE`** | **`ARCX_ERR_CONFLICT`**（细分 `1401` `EXACT` / `1403` `UNICODE_NORM` / `1402` `CASE`） | 全 0 变化（事务中止） |

### 6.4 两阶段“预分配-单点提交”事务性插入（Zero-Mutation on Conflict / OOM）

1. **Phase 1（只读探路 + 预校验 + 暂存新分支）：** 只读沿树查找到待挂接 `attach_parent` 与新节点数量 `k`；提前校验 `archive_entry_count + 1 <= max_entries`、`trie_node_count + k <= max_trie_nodes` 与 `attach_parent->child_count + 1 <= max_children_per_dir`；若需 `rehash` 提前构建 `pending_buckets` 并在内存中构建单链 `new_branch`（校验 `Robin Hood` 探测步数 `<= 64`）。此阶段任何冲突、超限或 OOM 均只释放局部变量 `new_branch`/`pending_buckets` 后返回，**既有索引语义、节点计数、旧桶表一字节未改**。
2. **Phase 2（单点不可失败提交）：** 在零新增堆分配前提下替换 `pending_buckets`（若有）、放入 `new_branch` 根节点，更新 `archive_entry_count` 与 `trie_node_count`；显式非递归堆栈释放 `arcx_collision_index_destroy()` 清零回收全部计数。

---

## 7. 统一错误子码契约与公开/内部边界（`TASK-07` & `TASK-00-R2 §2.6`）

- **公开边界：** `1101`–`1404` 为稳定可机读路径/碰撞错误子码（常量定义于公共类型头 [types.h](include/arcx/types.h)，无新增导出函数，`ARCX_API_FROZEN == 0`），调用方经公共 [`arcx_error_get_code()`](include/arcx/error.h#L62) 与 [`arcx_error_get_category()`](include/arcx/error.h#L61) 一一对应识别，严禁依赖 `message` 字符串解析；
- **内部边界：** `1501`–`1502`（及 `>= 1500`）属于内部运行时故障码（映射 `ARCX_ERR_INTERNAL = 70`）；若分配 `arcx_error` 对象自身发生 OOM，`*out_err` 依法保持 `NULL`，绝不泄漏内存或伪造静态虚假 `arcx_error` 对象！

| 数值 (`int32_t`) | 常量名 (`arcx_path_error_code`) | 对应 `arcx_error_category` | 边界归属 | 适用阶段 |
|---:|---|---|---|---|
| `1101` | `ARCX_PERR_EMPTY_PATH` | `ARCX_ERR_INVALID_ARGUMENT` (`2`) | Public Subcode | `path_precheck` |
| `1102` | `ARCX_PERR_EMPTY_COMPONENTS` | `ARCX_ERR_INVALID_ARGUMENT` (`2`) | Public Subcode | `path_syntax` |
| `1103` | `ARCX_PERR_INVALID_ARG` | `ARCX_ERR_INVALID_ARGUMENT` (`2`) | Public Subcode | `path_precheck` |
| `1104` | `ARCX_PERR_FILE_TRAILING_SLASH` | `ARCX_ERR_INVALID_ARGUMENT` (`2`) | Public Subcode | `path_syntax` |
| `1201` | `ARCX_PERR_EMBEDDED_NUL` | `ARCX_ERR_SECURITY_REJECTED` (`6`) | Public Subcode | `path_precheck` |
| `1202` | `ARCX_PERR_BACKSLASH_SEP` | `ARCX_ERR_SECURITY_REJECTED` (`6`) | Public Subcode | `path_syntax` |
| `1203` | `ARCX_PERR_WIN_DRIVE_PREFIX` | `ARCX_ERR_SECURITY_REJECTED` (`6`) | Public Subcode | `path_syntax` |
| `1204` | `ARCX_PERR_ABSOLUTE_PATH` | `ARCX_ERR_SECURITY_REJECTED` (`6`) | Public Subcode | `path_syntax` |
| `1205` | `ARCX_PERR_TRAVERSAL_DOT` | `ARCX_ERR_SECURITY_REJECTED` (`6`) | Public Subcode | `path_syntax` |
| `1206` | `ARCX_PERR_INVALID_UTF8` | `ARCX_ERR_SECURITY_REJECTED` (`6`) | Public Subcode | `path_utf8` |
| `1207` | `ARCX_PERR_WIN_ILLEGAL_CHAR` | `ARCX_ERR_SECURITY_REJECTED` (`6`) | Public Subcode | `path_syntax` |
| `1208` | `ARCX_PERR_WIN_RESERVED` | `ARCX_ERR_SECURITY_REJECTED` (`6`) | Public Subcode | `path_syntax` |
| `1209` | `ARCX_PERR_TRAILING_SPACE_DOT` | `ARCX_ERR_SECURITY_REJECTED` (`6`) | Public Subcode | `path_syntax` |
| `1301` | `ARCX_PERR_PATH_TOO_LONG` | `ARCX_ERR_RESOURCE_LIMIT` (`7`) | Public Subcode | `path_precheck` |
| `1302` | `ARCX_PERR_DEPTH_EXCEEDED` | `ARCX_ERR_RESOURCE_LIMIT` (`7`) | Public Subcode | `path_syntax` |
| `1303` | `ARCX_PERR_ENTRIES_EXCEEDED` | `ARCX_ERR_RESOURCE_LIMIT` (`7`) | Public Subcode | `collision_index` |
| `1304` | `ARCX_PERR_DIR_CHILDREN_LIMIT` | `ARCX_ERR_RESOURCE_LIMIT` (`7`) | Public Subcode | `collision_index` |
| `1305` | `ARCX_PERR_HASH_PROBE_BUDGET` | `ARCX_ERR_RESOURCE_LIMIT` (`7`) | Public Subcode | `collision_hash` |
| `1306` | `ARCX_PERR_TRIE_NODES_EXCEEDED` | `ARCX_ERR_RESOURCE_LIMIT` (`7`) | Public Subcode | `collision_index` |
| `1401` | `ARCX_PERR_COLLISION_EXACT` | `ARCX_ERR_CONFLICT` (`10`) | Public Subcode | `collision_index` |
| `1402` | `ARCX_PERR_COLLISION_CASE` | `ARCX_ERR_CONFLICT` (`10`) | Public Subcode | `collision_index` |
| `1403` | `ARCX_PERR_COLLISION_UNICODE_NORM` | `ARCX_ERR_CONFLICT` (`10`) | Public Subcode | `collision_index` |
| `1404` | `ARCX_PERR_COLLISION_FILE_DIR` | `ARCX_ERR_CONFLICT` (`10`) | Public Subcode | `collision_index` |
| `1501` | `ARCX_PERR_OOM` | `ARCX_ERR_INTERNAL` (`70`) | Internal Diagnostic | `path_alloc` / `collision_index` |
| `1502` | `ARCX_PERR_RNG_FAILED` | `ARCX_ERR_INTERNAL` (`70`) | Internal Diagnostic | `collision_hash` |

---

## 8. `utf8proc 2.12.0` 可信来源、校验与双平台接入策略（`TASK-08`）

| 规范维度 | R1 实证核验结论与强制要求 |
|---|---|
| **精确版本与上游提交** | 上游仓库：`https://github.com/JuliaStrings/utf8proc`；版本 **`2.12.0`**（Unicode **`18.0.0`**）；发布标签 `refs/tags/v2.12.0` 为轻量标签，指向 commit **`79cdd5ab40c79afa559f689ffc13b76812dee1ac`**（GitHub web-flow GPG 签名密钥 `B5690EEEBB952194`，PR `#358`，Git tree OID `c690084ec566926a10000e00ee49d90fe48cc441`） |
| **实际源码包 URL 与 SHA-256** | **唯一官方 Release 发布压缩包：** `https://github.com/JuliaStrings/utf8proc/releases/download/v2.12.0/utf8proc-2.12.0.tar.gz`（大小 `204,791` B），直接实测 **`SHA-256` = `a393fbef160835fb315bc3e91ba8d86f7a73a7cec9e6198b6c60b848b498bfeb`** *(注意区分 GitHub 自动 tag 快照 `archive/refs/tags/v2.12.0.tar.gz`（`207,976` B，哈希 `f564011d38b2888d583d510b08e69ffa15aa117155db1b9b49ef1dfe1fa25111`）；实测解压源码树与 commit `79cdd5a` git tree **逐字节一致**)* |
| **上游校验发布与可信策略** | 上游 GitHub Release 页面未提供官方 `.sha256` 或 `.asc` 签名资产；**严禁直接把第三方镜像站点提供的哈希当成官方签名**。ARCX 可信链采用：**硬编码官方 Release 下载 URL + 脚本/构建双重校验上述实测 `SHA-256` + 保留上游 GPG 签名 commit `79cdd5a`（tree `c690084e...`）核验记录** |
| **Linux `SYSTEM` 模式** | 支持：仅离线查找系统开发包（`find_package` -> `pkg_check_modules` -> `find_path`/`find_library`），私有链接配合 `--exclude-libs,ALL` + `libarcx.map` |
| **Linux `PORTABLE` 模式** | 支持：通过前置离线脚本 `scripts/prepare_utf8proc.sh` 校对上述 SHA-256 后解压至 `third_party/utf8proc/`（或传 `-DARCX_UTF8PROC_SOURCE_DIR=`），配合 `UTF8PROC_STATIC` + `-fvisibility=hidden` 静态编译内嵌 |
| **Windows `SYSTEM` 模式** | **明确标记为 `UNSUPPORTED`**（如在 Windows 强行指定 `ARCX_DEPENDENCY_MODE=SYSTEM` + `ARCX_ENABLE_UTF8PROC=ON`，CMake `FATAL_ERROR` 直接拒绝并提示改用 `PORTABLE` 离线模式） |
| **Windows `PORTABLE` 与导出防泄漏** | 通过 `scripts/prepare_utf8proc.ps1` 下载/校对离线解压 `utf8proc.c` + `utf8proc_data.c`，编译目标**强制定义 `UTF8PROC_STATIC` 且保持 `C_VISIBILITY_PRESET hidden`**（阻止 `utf8proc.h` 添加 `__declspec(dllexport)`），严保 `arcx.dll` / `libarcx.so` 零 `utf8proc_*` 导出符号 |
| **准备脚本 vs CMake 边界** | 下载与 SHA-256 校验**只允许**在独立前置准备脚本 `scripts/prepare_utf8proc.{sh,ps1}` 执行；CMake configure/build 期恒定锁定 `FETCHCONTENT_FULLY_DISCONNECTED=ON` 绝不静默联网 |
| **许可与 SBOM 归档** | 上游 `LICENSE.md` 同时包含 **`MIT / Expat`**（代码许可）与 **`Unicode Data License`**（`utf8proc_data.c`，Unicode `18.0.0`），须完整归档至 `third_party/licenses/utf8proc-2.12.0-LICENSE.md` 并双项登记入 SBOM |

---

## 9. 修订后的完整测试矩阵映射（`TASK-01`/`03`/`06`/`09`）

### 9.1 原 `P0-10` 20 组路径案例 × 4 策略映射表（全量需在 `P1-02B` 生产套件新增单测：`NEED_NEW=YES`）

| 原案例编号 | 输入路径（`e1` / `e2`） | 验证目标 | `POSIX_BYTES` | `NTFS_WIN32` | `MACOS_APFS` | `CROSS_STRICT` | 映射 Category / Subcode | `P1-02B` 新单测函数/用例名 | 新增 |
|---|---|---|---|---|---|---|---|---|---|
| `01_nfc_vs_nfd_cafe` | `dir/café.txt` vs `dir/cafe\u0301.txt` | NFC vs NFD 等价碰撞 | `OK / OK` | `OK / OK` *(保守模型不折叠 NFC/NFD)* | `COLLISION_UNICODE_NORM` | `COLLISION_UNICODE_NORM` | `CONFLICT` / `1403` | `test_path_collision::nfc_vs_nfd` | `YES` |
| `02_ascii_case` | `Readme.md` vs `README.MD` | ASCII 大小写碰撞 | `OK / OK` | `COLLISION_CASE` | `COLLISION_CASE` | `COLLISION_CASE` | `CONFLICT` / `1402` | `test_path_collision::ascii_case` | `YES` |
| `03_unicode_case_eacute` | `cafÉ.txt` vs `café.txt` | Unicode 拉丁重音大小写 | `OK / OK` | `COLLISION_CASE` | `COLLISION_CASE` | `COLLISION_CASE` | `CONFLICT` / `1402` | `test_path_collision::unicode_case_eacute` | `YES` |
| `04_unicode_case_greek` | `Ω.txt` vs `ω.txt` | Unicode 希腊字母大小写 | `OK / OK` | `COLLISION_CASE` | `COLLISION_CASE` | `COLLISION_CASE` | `CONFLICT` / `1402` | `test_path_collision::unicode_case_greek` | `YES` |
| `05_german_sharp_s` | `straße.txt` vs `STRASSE.txt` | 1:1 tolower vs Casefold 差异 | `OK / OK` | `OK / OK` | `COLLISION_CASE` | `COLLISION_CASE` | `CONFLICT` / `1402` | `test_path_collision::german_sharp_s` | `YES` |
| `06_nfc_plus_case` | `CAFÉ.txt` vs `cafe\u0301.txt` | NFC+大写 vs NFD+小写 | `OK / OK` | `OK / OK` | `COLLISION_CASE` | `COLLISION_CASE` | `CONFLICT` / `1402` | `test_path_collision::nfc_plus_case` | `YES` |
| `07_duplicate_exact` | `sub/file.bin` ×2 | 精确重复 | `COLLISION_EXACT` | `COLLISION_EXACT` | `COLLISION_EXACT` | `COLLISION_EXACT` | `CONFLICT` / `1401` | `test_path_collision::duplicate_exact` | `YES` |
| `08_file_then_subfile` | `pkg/item` vs `pkg/item/sub.txt` | 先文件后同名子目录 | `COLLISION_FILE_DIR` | `COLLISION_FILE_DIR` | `COLLISION_FILE_DIR` | `COLLISION_FILE_DIR` | `CONFLICT` / `1404` | `test_path_collision::file_then_subfile` | `YES` |
| `09_dir_then_samefile` | `pkg/obj` (dir) vs `pkg/OBJ` (file) | 先目录后大小写文件 | `OK / OK` | `COLLISION_FILE_DIR` | `COLLISION_FILE_DIR` | `COLLISION_FILE_DIR` | `CONFLICT` / `1404` | `test_path_collision::dir_then_samefile` | `YES` |
| `10_backslash_sep` | `sub\evil.txt` | 反斜杠统一拒收 | `REJECT` (`1202`) | `REJECT` (`1202`) | `REJECT` (`1202`) | `REJECT` (`1202`) | `SECURITY_REJECTED` / `1202` | `test_path_parser::backslash_sep` | `YES` |
| `11_win_reserved_con` | `CON` | Windows 保留设备名 | `OK` | `REJECT` (`1208`) | `OK` | `REJECT` (`1208`) | `SECURITY_REJECTED` / `1208` | `test_path_parser::win_reserved_con` | `YES` |
| `12_win_reserved_nul_ext` | `sub/nul.tar.gz` | 保留主干多扩展名 | `OK` | `REJECT` (`1208`) | `OK` | `REJECT` (`1208`) | `SECURITY_REJECTED` / `1208` | `test_path_parser::win_reserved_nul_ext` | `YES` |
| `13_win_illegal_colon` | `sub/a:b.txt` | Windows 非法字符 `:` | `OK` | `REJECT` (`1207`) | `OK` | `REJECT` (`1207`) | `SECURITY_REJECTED` / `1207` | `test_path_parser::win_illegal_colon` | `YES` |
| `14_trailing_space` | `sub/name ` | 组件尾随空格 | `OK` | `REJECT` (`1209`) | `OK` | `REJECT` (`1209`) | `SECURITY_REJECTED` / `1209` | `test_path_parser::trailing_space` | `YES` |
| `15_trailing_dot` | `sub/name.` | 组件尾随句点 | `OK` | `REJECT` (`1209`) | `OK` | `REJECT` (`1209`) | `SECURITY_REJECTED` / `1209` | `test_path_parser::trailing_dot` | `YES` |
| `16_raw_non_utf8_posix` | `bin/\xFF\xFE.dat` ×2 | 非 UTF-8 保真 vs 拒收 | `OK / COLLISION_EXACT` | `REJECT` (`1206`) | `REJECT` (`1206`) | `REJECT` (`1206`) | `CONFLICT` (`1401`) / `SECURITY_REJECTED` (`1206`) | `test_path_collision::raw_non_utf8` | `YES` |
| `17_valid_emoji_zh` | `dir/中文_🚀.txt` | 多字节 UTF-8 保真 | `OK` | `OK` | `OK` | `OK` | `ARCX_STATUS_OK` | `test_path_parser::valid_emoji_zh` | `YES` |
| `18_dup_slash_collapse` | `sub//file.bin` vs `sub/file.bin` | 重复 `/` 折叠碰撞 | `COLLISION_EXACT` | `COLLISION_EXACT` | `COLLISION_EXACT` | `COLLISION_EXACT` | `CONFLICT` / `1401` | `test_path_collision::dup_slash_collapse` | `YES` |
| `19_trailing_space_dot_mix` | `sub/evil . ` | 尾随空格+句点混合 | `OK` | `REJECT` (`1209`) | `OK` | `REJECT` (`1209`) | `SECURITY_REJECTED` / `1209` | `test_path_parser::trailing_space_dot_mix` | `YES` |
| `20_case_file_vs_subdir` | `pkg/sub` vs `PKG/SUB/leaf.txt` | 大小写父文件 vs 子目录 | `OK / OK` | `COLLISION_FILE_DIR` | `COLLISION_FILE_DIR` | `COLLISION_FILE_DIR` | `CONFLICT` / `1404` | `test_path_collision::case_file_vs_subdir` | `YES` |

### 9.2 扩充补充单元测试矩阵（原 13 项 + R1 新增安全/事务/边界测试，均 `NEED_NEW=YES`）

| 编号 | 测试场景 | 预期结果、错误分类与子码 | `P1-02B` 新单测函数/用例名 |
|---|---|---|---|
| `S-01` | 空路径 `""` 与 `raw_bytes == NULL` | `ARCX_ERR_INVALID_ARGUMENT` (`1101` / `1103`) | `test_path_parser::empty_path` |
| `S-02` | 内嵌 NUL (`"dir/a\0b.txt"`) | `ARCX_ERR_SECURITY_REJECTED` (`1201`) + `\x00` 安全展示 | `test_path_parser::embedded_nul` |
| `S-03` | 全分隔符（`"/"`、`"///"`）与普通文件尾随 `/`（`"f/"`, `is_dir=0`） | Step 5/8 先行拒绝为 `ARCX_ERR_INVALID_ARGUMENT` (`1102` / `1104`) | `test_path_parser::slash_only_empty_comps` |
| `S-04` | 多重 `///` 折叠与目录尾随 `/`（`"a///b//c.txt"`、`"dir///"` `is_dir=1`） | `"dir///"` 合法合并；重复目标检出 `ARCX_ERR_CONFLICT` (`1401`) | `test_path_collision::multi_slash_collapse` |
| `S-05` | 带非空组件的绝对前导 `/`（`"/etc/passwd"`、`"//root"`） | Step 6 拒为 `ARCX_ERR_SECURITY_REJECTED` (`1204`) | `test_path_parser::absolute_leading_slash` |
| `S-06` | UNC、`\\?\`、`\\.\` 与盘符（`\\s\x`、`\\?\C:\a`、`\\.\NUL`、`C:rel`） | Step 4 全 4 策略拒为 `ARCX_ERR_SECURITY_REJECTED` (`1202`/`1203`) | `test_path_parser::win_prefixes_unc_device` |
| `S-07` | 深层组件（129 层超限与 1,000 层迭代清理） | 129 层 `ARCX_ERR_RESOURCE_LIMIT` (`1302`)；1,000 层零栈溢出 | `test_path_collision::deep_tree_and_limit` |
| `S-08` | 超长路径（4097B 超 `max_path_length=4096`） | `ARCX_ERR_RESOURCE_LIMIT` (`1301`) | `test_path_parser::oversized_path_limit` |
| `S-09` | RFC-3629 UTF-8 极限与畸形字节（overlong/代理对/超 `U+10FFFF`/截断/续字节） | 仅 `POSIX_BYTES` 标 `RAW_POSIX`；其余拒收 `1206` | `test_path_utf8::rfc3629_boundaries_and_malformed` |
| `S-10` | Unicode 大小写特例 & 主干空格（`İ`/`i\u0307`、`Σ`/`σ`/`ς`、`"CON .txt"`） | 按轴规则折叠；`"CON .txt"` 稳定拦为 `1208` | `test_path_collision::unicode_case_edge_and_win_stem` |
| `S-11` | 文件/目录双向前缀冲突（目录合并 vs 文件/目录双向互拦） | 同名双目录允许合并；跨类型均 `1404` (`ARCX_ERR_CONFLICT`) | `test_path_collision::file_dir_bidirectional` |
| `S-12` | `raw_bytes` 全路径不可变不变量断言 | `memcmp(raw, view.raw_bytes, raw_len) == 0` 恒成立 | `test_path_parser::raw_bytes_immutable_invariant` |
| `S-13` | `arcx_prepared_path` OOM 注入与 ASan 零泄漏回滚 | `detect_leaks=1` `PASS`；返回 `1501` (`ARCX_ERR_INTERNAL`) | `test_path_oom::oom_rollback_and_leak_free` |
| `S-14` | **R1 新增：** `COM¹`/`COM²`/`COM³` 上标设备名（大小写/扩展名/目录/`COM¹ .txt`） | `NTFS_WIN32` / `CROSS_STRICT` 拒为 `1208`（`P1-02B-02`） | `test_path_parser::win_reserved_superscript_com` |
| `S-15` | **R1 新增：** `LPT¹`/`LPT²`/`LPT³` 上标设备名（大小写/扩展名/目录/`lpt² .log`） | `NTFS_WIN32` / `CROSS_STRICT` 拒为 `1208`（`P1-02B-02`） | `test_path_parser::win_reserved_superscript_lpt` |
| `S-16` | **R1 新增：** 全保留设备名单/多扩展名与主干空格全排列校验 | 全部 ASCII + 上标变体稳定拒为 `1208`（`P1-02B-02`） | `test_path_parser::win_reserved_all_extensions` |
| `S-17` | **R1 新增：** 哈希碰撞压力、硬探测上限 `64` 与大量同目录子节点预算 | 大量同层键稳健扩容；超 `max_children` 或探针超限报 `1304`/`1305` | `test_path_collision::hash_flooding_budget` |
| `S-18` | **R1 新增：** `insert` 节点/`rehash` 扩容逐点 OOM 原子性 | 失败不修改旧树、旧键查询不受损、`children` 旧桶表完好，ASan 0 泄漏 | `test_path_collision::insert_atomicity_on_oom` |
| `S-19` | **R1 新增：** 深路径末层或中间层冲突后隐式祖先目录回滚 | 失败后 `a/b/c` 等未提交隐式目录全部撤销，后续正常查询/建树零污染 | `test_path_collision::rollback_after_conflict` |
| `S-20` | **R1/R2 新增：** Path View 输入/输出与编码去歧义验证 | `arcx_path_input` 忽略任何伪造视图；`destroy()` 后契约；`source_encoding = WIN32_UTF16` 且 `view.encoding == UTF8`；快照与外缓冲隔离 | `test_path_parser::view_borrowing_lifecycle_and_untrusted_display` |
| `S-21` | **R1 新增：** 错误子码稳定性 & NTFS 保守策略对照（含目录级大小写敏感说明边界） | `arcx_error_get_code()` 精确返 `1101`–`1502`；`NTFS_WIN32` 不对大小写碰撞松口 | `test_path_error::subcode_stability_and_ntfs_policy` |
| `S-22` | **R2 新增：** SipHash-2-4 官方参考向量 + 哈希碰撞同摘要不同键检验 + CSPRNG 失败注入 | 对齐官方 64B 参考测试向量；校验 `k0/k1` 大小端与测试钩子失效闭环 | `test_path_collision::siphash24_vectors_and_rng_failure` |
| `S-23` | **R2 新增：** 独立资源计数器分离（`archive_entry_count` / `trie_node_count` / `child_count`）与 `DIR+DIR` 合并 | `a/b/c.txt` 只计 `1` entry 与 `3` trie nodes；同/异大小写 `DIR+DIR`、隐式->显式升级全覆盖 | `test_path_collision::resource_counters_and_dir_merge` |

> **macOS 实卷重申：** `MACOS_APFS` 单元测试仅覆盖内存规范键逻辑，**macOS APFS 真实内核卷验证继续标记 `DEFERRED`**。

---

## 10. 安全威胁与失败处理设计

1. **ZipSlip / 混用分隔符 / Win32 设备陷阱：** 前置 NUL、`\`（含 UNC/`\\?\`/`\\.\`）、`X:`、前导 `/`、`.`/`..` 与保留名（ASCII + `¹²³` 上标 + 主干空格 + 全扩展名）均在组件级完成拒收。
2. **非 UTF-8 替换碰撞 & 展示注入：** 绝不以 `?`/`_` 替换写入；`display_utf8` 仅由库内自主构造并对控制字符与非 UTF-8 字节统一转义 `\xHH`。
3. **算法 DoS 与 OOM 状态破坏防御：** 128-bit CSPRNG 每实例随机密钥 SipHash-2-4、探针硬上限 `64`、单目录子节点预算及“两阶段预分配-单点提交”事务性插入，根除哈希洪水与半残余隐式目录污染。

---

## 11. `P1-02B-01` ～ `P1-02B-05` 后续实施拆分

| 子任务 | 职责与交付物 | 前置 | 验收门槛 |
|---|---|---|---|
| **`P1-02B-01`** | `utf8proc 2.12.0` 离线接入：`scripts/prepare_utf8proc.{sh,ps1}`（官方 Release 包 `SHA-256 = a393fbef...` 校验）、`ArcxDependencies.cmake`（Linux `SYSTEM` / `PORTABLE`；Windows **`SYSTEM=UNSUPPORTED`** + `PORTABLE` `-DUTF8PROC_STATIC` 隐藏符号）、MIT + Unicode 双许可与 SBOM 归档 | 本 R1 批准冻结 | 双平台离线配置构建 `RC=0`；ELF/PE 导出审计零 `utf8proc_*` 泄漏 |
| **`P1-02B-02`** | `arcx_path_input`、`arcx_path_view`、`arcx_prepared_path`、双正交枚举、13 步解析、RFC-3629、Win32 全保留名（含 `COM¹²³`/`LPT¹²³`）、`S-01..S-03`/`S-05..S-06`/`S-08..S-09`/`S-12`/`S-14..S-16`/`S-20` 与解析用例 `10–15`/`17`/`19` | `P1-02B-01` | 解析合法性与生命周期测试 100% `PASS`，`raw_bytes` 不变式成立 |
| **`P1-02B-03`** | CSPRNG + SipHash-2-4 目录树 Trie、`arcx_collision_index`、两阶段事务插入、显式迭代销毁、错误子码注册表；覆盖 `20×4` 全矩阵 + `S-04`/`S-07`/`S-10`/`S-11`/`S-17..S-19`/`S-21` | `P1-02B-02` | 全量碰撞/并发预算/冲突回滚/深树/子码单测 `PASS` |
| **`P1-02B-04`** | `S-13` OOM 注入回滚、Fuzz 回归集、精确导出白名单审计、C11/C++17/`pkg-config --static`/ASan+UBSan/零 suppression TSan | `P1-02B-03` | Linux GCC/Clang + Sanitizers + 消费者全绿 |
| **`P1-02B-05`** | 独立 Windows `P1-02B` 测试包实测（MSVC + LLVM Clang）、GitHub Actions 四平台 CI 全绿与 `MANIFEST.md`/`SHA256SUMS.txt` 最终归档 | `P1-02B-04` | 四平台真机 + 云端 CI 全 `PASS` |

---

## 12. 尚未解决的问题及其准入/后续门槛

| 风险项 | 当前状态 | 解决 / 准入门槛 |
|---|---|---|
| **macOS APFS 实卷与 `.dylib` 验证 (`OPEN-03`)** | **`DEFERRED`** | 本阶段不冒充实测；须在独立 macOS 实机阶段完成 NFC/NFD + 大小写 + `.dylib` 实测后关闭 |
| **NTFS `$UpCase` 跨版本差异** | `KNOWN_LIMITATION` (保守近似模型) | `NTFS_WIN32` 保守策略下允许边缘生僻字误拒；Phase 2 写盘须结合 OS 存在检查与重解析点防御 |
| **Linux `ext4-casefold` / exFAT 策略组合** | `PLANNED` (Deferred beyond `P1-02B`) | 基于双正交轴扩展，严禁复用到 `NTFS_WIN32` |
| **Windows CI 外部 LLVM 安装包缺失 SHA-256 (`OPEN-CI-01`)** | `OPEN` | 留存为独立 CI 供应链风险（注意不误标为已关闭） |
| **公共 C API 冻结边界 (`ARCX_API_FROZEN == 0`)** | `UNFROZEN / TO_REVIEW` | `arcx_context_check_checkpoint()` / `monotonic_now_ns()` 与新增公共 `arcx_path_view` / `arcx_path_input` 接口须协同白名单一并复审 |

---

## 13. 设计冻结批准结论（R2）

**“P1-02B-00-R2 是否已达到设计冻结条件？”**

**答：`ACCEPTED / DESIGN_FROZEN`。** 经 `P1-02B-00` (`2c7ffe7`) -> `P1-02B-00-R1` (`042dc08`) -> `P1-02B-00-R2`（`TASK-00-R2` 2.1–2.8 修订），早快照防 TOCTOU、三类资源计数独立性、唯一 Robin Hood + SipHash-2-4 哈希表选型、目录合并语义、`raw_bytes` 编码字段去歧义、公开/内部子码边界与 SipHash 官方向量测试全部冻结定型，正式启动 `phase1-p1-02b-path-engine` 编码。
