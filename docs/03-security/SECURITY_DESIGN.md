# 安全设计与解压防线总纲（v1.0.1）

本文档定义 ARCX 解压与通用安全红线；具体子领域规范分别由以下专题文档承接：
- 暂存、提交与恢复：[`STAGING_AND_RECOVERY.md`](STAGING_AND_RECOVERY.md)
- 压缩侧安全：[`COMPRESSION_SECURITY.md`](COMPRESSION_SECURITY.md)
- 路径与 Unicode 模型：[`UNICODE_AND_PATHS.md`](UNICODE_AND_PATHS.md)
- 加密与密码处理：[`ENCRYPTION_DESIGN.md`](ENCRYPTION_DESIGN.md)
- 资源限制与并发边界：[`RESOURCE_AND_CONCURRENCY.md`](RESOURCE_AND_CONCURRENCY.md)

## 1. 架构隔离原则（`DECIDED`）

1. **`libarchive` 仅负责格式解析与数据流编解码：** 严禁使用 `archive_write_disk` 将不可信归档直接写出到磁盘（见 `ADR-0006`）。所有条目路径解析、权限裁剪、冲突检测与磁盘写入均由 ARCX `Security Layer + Platform Layer` 自主完成。
2. **禁止全格式盲嗅探：** 严禁调用 `archive_read_support_format_all()` 打开不可信归档，避免将未充分审计的冷门格式解析器暴露给攻击者。探测与解压默认仅启用经过审计的 Tier-1（P0）格式白名单；Tier-2/Tier-3 格式必须显式请求或启用特定标志。
3. **禁止隐式外部程序调用：** 严禁 `libarchive` 在库内触发 `*_program` 外部过滤器回退；所有外部进程（未来 P2 扩展）必须经由 `platform/` 进程适配层以 `argv` 数组启动。

## 2. 默认安全策略（`DECIDED`）

- **拒绝非法路径：** 默认拒绝绝对路径（`/etc/...`）、Windows 盘符路径（`C:\...`）、UNC 路径（`\\server\share`）、设备路径（`\\?\`）、包含 NUL 字节或控制字符的路径，以及规范化后逃出目标根目录（`..`）的条目。
- **拒绝特殊文件：** 默认拒绝设备节点（块/字符设备）、FIFO、socket 及未知条目类型。
- **权限最小化：** 默认不恢复归档内的 `uid`/`gid`（owner）、`setuid`/`setgid`/`sticky` 位、ACL、xattr 及平台扩展危险标志；普通文件与目录按安全掩码裁剪权限后创建（如限制执行位/屏蔽 SUID）。
- **默认不覆盖：** 遇到目标位置已有对象或归档内部路径碰撞（含大小写与 NFC/NFD 碰撞），默认拒绝覆写并按冲突策略报告。
- **默认拒绝链接：** 首版解压默认拒绝写出符号链接（symlink）与硬链接（hardlink）。

## 3. 安全路径写入机制（`DECIDED` / `TO_VALIDATE`）

绝对禁止通过字符串拼接 `join(dest_root, entry_path)` 后直接调用 `fopen()` / `open()` 写文件。必须执行以下流程：

1. **解析归档路径：** 通过 [`UNICODE_AND_PATHS.md`](UNICODE_AND_PATHS.md) 中的 `arcx_path` 解析器将条目路径拆分为合法相对组件列表，拒绝非法组件与超深/超长路径。
2. **目标文件系统语义碰撞检测：** 按目标挂载点语义检查归档内部及与已存在文件的碰撞（大小写折叠、NFC/NFD 碰撞、Windows 保留设备名、尾随空格/句点）。
3. **打开受约束根目录句柄：** 通过 `platform/` 打开 staging 根目录及最终目标根目录句柄（确保本身不是逃逸或危险链接）。
4. **逐级步进与 `no-follow` 校验：**
   - **POSIX（`DECIDED` / `P0-08 TO_VALIDATE`）：** 逐级调用 `openat(parent_fd, comp, O_RDONLY | O_DIRECTORY | O_NOFOLLOW)` 与 `mkdirat()`，验证每一级确实为真实目录而非符号链接（防止目标目录内原本预存指向外部的符号链接，或并发进程替换中间目录）。文件创建使用 `openat(..., O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, mode)`。Linux `openat2(RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS)` 可作为可选增强优化，不得作为唯一实现。
   - **Windows（`DECIDED` / `P0-09 PASS`）：** 通过宽字符 API + `FILE_FLAG_OPEN_REPARSE_POINT` 逐级验证目录与重解析点属性（实测无特权 `FSCTL_SET_REPARSE_POINT` Directory Junction 拦截并返回 `ERR_REPARSE_POINT`），使用受控 `\\?\` 长路径封装防止 `MAX_PATH` 截断与重解析点跳转。
5. **写入与实时配额校验：** 通过 `archive_read_data_block()` 读取解码块并写入已打开的目标文件句柄，每写入一块即累加实际写出字节、稀疏逻辑跨度与时间配额。

## 4. 链接策略与未来扩展条件（`DEFERRED`）

首版（`0.x`–`1.0` 初期）最安全的基线是**默认拒绝创建符号链接与硬链接**（遇到时记录为被安全策略拒绝/跳过条目或报错，具体由冲突/安全模式控制）。  
若未来通过显式策略开关支持归档内安全链接（`DEFERRED`），必须同时满足：
- 符号链接目标必须为纯相对路径且逐组件计算绝不越出归档根；
- 符号链接创建必须**延后到全部普通文件与目录写入完成之后**（Phase-2 Link Pass），且在创建/后续操作中严禁通过已建链接穿透写盘；
- 硬链接只能指向同一个归档会话中此前由本引擎安全创建、且处于同一安全根目录下的普通文件（不得指向已存在外部文件或目录）。

## 5. 必测攻击回归集（`DECIDED`）

所有安全测试必须覆盖：
`../` 逃逸、多段隐蔽 `/a/../../etc/passwd`、绝对路径、反斜杠与混合分隔符、Windows 盘符/UNC/`CON.txt`/尾随句点、目标目录内**预存符号链接**诱导写入、归档内先建链接后写文件、硬链接指向外部文件、同包重复路径、大小写冲突（`a` vs `A`）、Unicode NFC/NFD 冲突、超深目录（如 1000 层触发栈溢出检查）、设备节点/FIFO、10TB 稀疏全零炸弹、超大 PAX 扩展头炸弹、截断或畸形二进制头部。
