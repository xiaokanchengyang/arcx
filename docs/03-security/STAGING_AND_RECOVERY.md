# 安全解压 Staging、提交与恢复机制（v1.0.1）

本文档解决 v1.0.0 中“已有非空目录难以整包原子切换”以及“进程异常终止后残留文件清理”的架构缺口。

## 1. 核心原则（`DECIDED`）

- **诚实面对操作系统原子性边界：** 跨平台的单个 `rename()` 无法将一个包含文件的目录“原子合并覆盖”到另一个已存在的非空目录中。**严禁在文档或 API 承诺中宣称已有非空目录的整个解压过程可以通过一次 `rename` 实现原子提交。**
- **两种模式严格区分：** 根据目标目录的初始状态，明确采用 **Mode A（新建/空目录原子 Staging 提交）** 或 **Mode B（已有非空目录文件级安全合并提交）**。
- **未验不露：** 无论哪种模式，正在写入且尚未完成全部字节校验的文件绝不能以最终目标文件名提前暴露给外部使用者。

---

## 2. Staging 目录选址与命名规则（`DECIDED`）

1. **同文件系统优先（Mandatory for Atomic Rename）：**  
   为了避免跨文件系统拷贝失去原子重命名语义，Staging 临时区必须位于目标路径所在的**同一个挂载点/文件系统**内：
   - **Mode A（目标目录不存在或确认空目录）：** 在目标目录的父目录下创建同级受限临时目录：`.arcx-stage-<pid>-<rand8>`。若父目录不可写（例如只对目标空目录本身有写权限），则退回在目标目录内部创建临时子目录并降级为 Mode B 合并。
   - **Mode B（目标目录已存在且非空）：** 在已打开的目标根目录内部按需使用受限临时 staging 目录 `.arcx-stage-<pid>-<rand8>`（或文件级临时后缀），严禁将 staging 建在公共 `/tmp` 再跨盘搬运。
2. **权限隔离与锁标记：**  
   - Staging 目录创建时必须使用最严格权限：POSIX `0700`（仅属主可访问），Windows 使用当前用户受限 DACL。
   - 防止归档内自身包含名为 `.arcx-stage-*` 的恶意或冲突条目：解析阶段禁止归档条目与本会话 Staging 保留前缀冲突（或提前检测冲突）。
3. **元数据标记文件（`.arcx-stage.meta`）：**  
   在 Staging 目录根下写入一个仅内部使用的简短元数据文件，记录：
   - `arcx_stage_version`、创建进程 PID、启动时间戳（单调/墙钟）、目标路径哈希摘要、当前状态（`WRITING` / `COMMITTING`）。
   - 该文件用于诊断与崩溃后孤儿识别。

---

## 3. 两种提交流程详细设计

### Mode A：新建/空目标目录 — 全目录原子切换（`DECIDED`）

适用条件：`-C <dest>` 指向的目录不存在，或存在但确认完全为空（且其父目录可写，同本地文件系统）。

1. **Staging 写入：** 解压全部条目到 `<parent>/.arcx-stage-<pid>-<rand>`。此阶段任何安全拒绝、资源超限、CRC/流损坏或用户取消，均只污染临时目录。
2. **Pre-Commit 校验：** 所有条目读写完成且资源预算未超限；必要时刷新文件数据（`fsync`/平台策略可配）。
3. **原子切换：**
   - 若 `<dest>` 原来不存在：直接 `renameat(parent_fd, stage_name, parent_fd, dest_name)`。若另一并发进程此时抢先创建了 `<dest>`，切换将返回 `EEXIST`/`ENOTEMPTY`，立即转为冲突失败并清理 Staging，绝不覆盖！
   - 若 `<dest>` 原来是一个刚检查过的空目录：先尝试确认其仍为空并用 staging 替换（POSIX 可在安全检查下先移除空占位或直接降级为 Mode B 移入，Windows 通常需先 `RemoveDirectoryW` 空目录再 `MoveFileExW` 或降级 Mode B）。为防止并发竞争，**推荐当 `<dest>` 已存在（哪怕当时为空）时优先安全移入内部条目（Mode B）或仅在 `<dest>` 不存在时做单次目录 `rename`**。
4. **失败回滚：** 若在 `rename` 前任何阶段失败，直接递归删除 Staging 目录，目标位置保持“从未出现过”。

### Mode B：已有非空目标目录 — 文件级安全合并（`DECIDED` / `TO_VALIDATE`）

适用条件：目标目录已存在且非空（如向 `./project` 或当前目录 `.` 解压）。

1. **Staging 暂存与全包预检：**
   - 将所有解压条目先安全写入 Staging 目录树 `<dest>/.arcx-stage-<pid>-<rand>/...`，完成数据读取、校验与预算统计。
   - 此阶段失败（如归档损坏、触发路径穿越、超出总字节限制）：直接清理 Staging 目录，**原有目标目录一字节都不动**。
2. **提交前目标冲突扫描（Pre-Commit Conflict Scan）：**
   - 在实际移入任何文件前，遍历 Staging 中的条目与 `<dest>` 中的现有路径比对（含平台大小写与 Unicode 碰撞检查）：
   - 默认策略（`overwrite = never`）：只要发现任意一个与 `<dest>` 现有文件/符号链接冲突（或把已有目录与文件互换类型），**整批中止提交并报错 `CONFLICT`**，清理 Staging，**原有目录零改动**。
   - 允许覆盖策略（`overwrite = replace`）：仅在显式配置替换时允许覆盖现有普通文件（**依然默认拒绝通过已有符号链接覆写目标外文件，且不支持用普通文件静默抹除已有非空子目录**）。
3. **文件级安全提交（逐条目移入）：**
   - 使用目录句柄相对操作，自顶向下创建缺少的目标子目录（全程带 `O_NOFOLLOW`），然后对每个普通文件执行 `renameat(stage_dir_fd, name, dest_dir_fd, name)`（文件已完整落盘校验，因此单文件是原子出现的，外部不会读到写到一半的文件）。
   - 对于需要覆盖的文件（`overwrite = replace`）：可选记录“被替换前文件备份”（如重命名为 `.arcx-bak.*` 直到整批提交完成再删，以支持可恢复回滚，`PLANNED`）或明确提示非整包原子。
4. **合并过程中发生错误的处理：**
   - 若在第 $k$ 个文件移入时发生 `EACCES`、`ENOSPC`、并发文件冲突或 Windows `ERROR_ACCESS_DENIED` (`5`) / `ERROR_SHARING_VIOLATION` (`32`)：
   - 立即停止后续移入，保留已收集的已提交清单（`committed_paths`）、失败条目及原因、以及尚未移出的 Staging 残留路径；
   - 若本次操作配置允许部分结果（例如显式批量恢复模式），返回 **`PARTIAL_SUCCESS`**；若要求全部成功（默认严格模式），尝试尽最大努力撤回本次新创建的空目录/新移入文件（如果启用了撤回日志且可安全撤回），若无法完全恢复原状，**如实报告哪些文件已落地、哪些已回滚、哪些保留在 Staging 中**，绝不静默伪装成功或静默吞错。

---

## 4. `PARTIAL_SUCCESS` 允许边界（`DECIDED`）

- **默认严格解压（单归档默认）：** **不允许**部分成功被当成“成功”；只要发生错误、取消或安全拒绝，结果状态绝不能是 `SUCCESS`。如果在 Staging 阶段失败且目标目录未受任何改动，返回 `FAILED`/`CANCELLED`；只有当实际已经有部分条目成功写入最终目标（如 Mode B 提交中途报错，或调用方显式配置了 `skip_rejected_entries` / 批量多归档任务部分成功），结果状态才标记为 **`PARTIAL_SUCCESS`**。
- **行为约束：** 无论是否允许部分成功，最终返回结构（`arcx_operation_result`）和 JSON 报告必须精确列出：已提交列表、失败列表、跳过列表和残留 Staging 路径，且 CLI 必须以专门的非零退出码返回（见 `ERROR_MODEL.md` 与 `CLI_SPEC.md`）。

---

## 5. 进程异常退出、`SIGKILL` 与断电后的残留处理（`DECIDED`）

当进程收到 `SIGKILL`、断言崩溃或主机断电时，进程无法执行 `cleanup`：
1. **绝不盲目自动删除未知目录：** 引擎在启动新任务时，**不得**擅自扫描并静默删除目标目录下匹配 `.arcx-stage-*` 的历史目录（可能属于另一个正在运行中的并发 ARCX 实例！）。
2. **安全的残留探测与清理机制：**
   - `arcx doctor` 或用户显式执行清理检查时，读取 `.arcx-stage.meta` 中的 PID 与创建时间：
     - 若对应 PID 仍存活（同主机同一进程运行中且启动时间吻合），标记为 `ACTIVE_STAGING`，禁止清理；
     - 若确认进程已不存在（僵死孤儿），报告为 `ORPHAN_STAGING` 及其路径与占用空间，由用户显式确认或通过专门清理命令/参数安全移除。
3. **断电崩溃后文件一致性：** 由于 Mode A 先完备写入再目录切换、Mode B 单文件先写全再 `renameat`，断电后残留仅停留在 `.arcx-stage-*` 内部，最大程度避免用户原目录出现半截损坏文件。

---

## 6. Linux / Windows / macOS 文件系统差异应对（`DECIDED` / `TO_VALIDATE`）

| 维度 | Linux (POSIX) | macOS (APFS / HFS+) | Windows (NTFS / ReFS) |
|---|---|---|---|
| **句柄相对安全写盘** | `openat` + `mkdirat` + `O_NOFOLLOW` + `O_EXCL` | 同 POSIX，需额外警惕大小写不敏感卷与 NFD 碰撞 | `CreateFileW` + `FILE_FLAG_OPEN_REPARSE_POINT` 逐级验证 + 长路径 `\\?\`（`P0-09 PASS`） |
| **同盘原子替换** | `renameat()` 覆盖文件通常原子 | 同 POSIX | `MoveFileExW(MOVEFILE_REPLACE_EXISTING)` 在目标被只读句柄打开时实测返 `ERROR_ACCESS_DENIED (5)`，并发写返 `ERROR_SHARING_VIOLATION (32)`（`P0-09 PASS`） |
| **网络/特殊 FS** | NFS/FUSE 下 `O_EXCL`/原子性可能弱化，需在能力/警告中标明 | SMB/网络卷同右 | SMB 共享下重命名与锁语义不同，必须检测并报告失败原因 |
| **Staging 目录隐藏性** | `.arcx-stage-*` 点开头天然隐藏 | 同 Linux | 额外设置 `FILE_ATTRIBUTE_HIDDEN`（不作为安全机制，仅减少用户误触） |
