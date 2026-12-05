# Phase 0 可执行技术验证计划（v1.0.1）

**当前状态：** `TO_VALIDATE`（全项目最高优先级前置工作）。  
**核心原则：** 所有在设计文档中标为 `TO_VALIDATE` 的技术假设，必须由下述可执行实验给出真实日志与测试代码证据。**所有标记为“开发前置条件 = 是”的验证项未全部闭环前，不得冻结公共 C API，不得启动 `0.1` 业务开发。**

---

## P0-01：Arch Linux 构建环境与依赖基线验证

- **验证目的：** 确认主开发环境与 CI 的 `CMake + Ninja + C11 (GCC/Clang)` 工具链及基础依赖开发头文件完整可用（目前环境核查显示缺 `cmake`、`ninja`、`clang`）。
- **测试环境：** Arch Linux x86_64（当前工作站或干净容器）；对比验证包：`cmake >= 3.20`、`ninja`、`gcc`、`clang`、`pkg-config`、`libarchive`（实测已装 3.8.11）、`zlib`（1.4）、`zstd`（1.6.0）、`xz`（5.8.4）。
- **测试方法：**
  1. 安装并锁定所需构建工具（`cmake`、`ninja`、`clang`、`clang-tools-extra`）。
  2. 创建一个最小 `CMakeLists.txt`（仅含 `project(arcx_p0 LANGUAGES C)`、`set(CMAKE_C_STANDARD 11)`、`find_package(LibArchive REQUIRED)` 与一个空 `main.c`），分别用 GCC 和 Clang 以 `-G Ninja` 构建并运行 `archive_version_details()` 打印。
- **预期结果：** CMake + Ninja 在 GCC 与 Clang 下 0 警告配置并成功链接运行，准确打印本机 `libarchive 3.8.11` 及其实际链接的子库版本列表。
- **失败处理方案：** 若某些发行版缺少特定库（如 `libzstd` 开发包），记录到构建前提档并验证 `ARCX_DEPENDENCY_MODE=PORTABLE` 的 CMake 构建探测回退。
- **是否属于开发前置条件：** **是。**

---

## P0-02：`libarchive 3.8.11` 核心格式读写对称性与能力验证

- **验证目的：** 破除“版本号等于能力”假象，实测本机 `libarchive 3.8.11` 对 `tar` / `pax` / `zip` / `7z` 在只读、写出、流式写出（`open_memory` / 非 seek 回调）和列表下的真实能力及错误行为。
- **测试环境：** Arch Linux x86_64 + `libarchive 3.8.11`（不安装额外外部 CLI 工具或单独控制环境变量对比）。
- **测试方法：** 编写 C 测试矩阵程序：
  1. 逐一调用 `archive_write_set_format_pax_restricted`、`archive_write_set_format_gnutar`、`archive_write_set_format_zip`、`archive_write_set_format_7zip`；
  2. 分别使用**可寻址缓冲回调**与**不可寻址流回调（`seek_callback` 返回 `ARCHIVE_FAILED` 或不注册）**写入含多文件、长路径（>256 bytes）、空文件、大文件声明的归档；
  3. 用独立 `archive_read` 句柄（**禁止调用 `archive_read_support_format_all()`**，逐个注册白名单格式）读回并校验内容一致性；
  4. 测量每项微型探针（L4 Probe）初始化耗时。
- **预期结果：** 精确得出每对 `(format, mode)` 是否返回 `ARCHIVE_OK`，记录 `zip` 流式写入 ZIP64/`seek` 真实要求与 `7z` 读写边界；单次 L4 探针耗时在毫秒级。
- **失败处理方案：** 若某候选格式（如 `7z` 写入或非 seek `zip` 写入）在 `libarchive` 下存在严重限制，立即在 `CAPABILITY_MODEL.md` 和 `FORMAT_SUPPORT.md` 中将其写能力降级为 `LIMITED` 或 `UNSUPPORTED`，绝不向策略引擎谎报支持。
- **是否属于开发前置条件：** **是。**

---

## P0-03：`gzip`、`zstd`、`xz` 等过滤器及多线程/内存限制验证

- **验证目的：** 验证经由 `libarchive` 启用 `gzip`/`zstd`/`xz`/`bzip2`/`lz4` 时，压缩级别、多线程选项（如 `zstd:threads=N`、`xz:threads=N`）和内存限制选项是否真正透传到底层库并生效。
- **测试环境：** Arch Linux x86_64 + `libarchive 3.8.11` + `zlib 1.4` + `libzstd 1.6.0` + `liblzma 5.8.4`。
- **测试方法：**
  1. 调用 `archive_write_add_filter_{gzip,zstd,xz,bzip2,lz4}` 并用 `archive_write_set_filter_option` 分别设置合法/非法选项（如 `compression-level`、`threads`、`memlimit`）。
  2. 在大可压缩缓冲（如 64MB 文本/重复数据）上对比 `threads=1` vs `threads=4` 的 CPU 时间、墙钟时间和峰值 RSS 内存（`/usr/bin/time -v` 或 `getrusage`）。
  3. 尝试向 `liblzma`/`libzstd` 解码路径传入超高内存字典测试样本或小内存上限配置，观察是否能限制内存膨胀。
- **预期结果：** 明确记录哪些 `filter_option` 键名被 `libarchive 3.8.11` 接受、哪些选项返回 `ARCHIVE_WARN`/`ARCHIVE_FAILED`、以及多线程压缩是否实际启动多核加速并符合内存预估公式。
- **失败处理方案：** 若 `libarchive` 无法透传 `zstd` 多线程或 `xz` 严格解压内存上限，评估为：a) 在能力矩阵如实标 `multithread = UNSUPPORTED`；或 b) 对单流/特定高频路径评估直连 `libzstd`/`liblzma` 原生适配器（更新 `ADR-0002`/`ADR-0006`）。
- **是否属于开发前置条件：** **是。**

---

## P0-04：`libarchive` 外部程序调用行为验证（源码审查 + 实测）

- **验证目的：** 确认 `libarchive` 在哪些情况下会派生外部进程，验证 ARCX 能否 100% 阻断库内未经授权的外部命令执行。
- **测试环境：** Arch Linux + `libarchive` 上游对应版本源码 + `strace -f -e trace=execve,clone,vfork`。
- **测试方法：**
  1. 审查 `libarchive 3.8.11` 源码中 `archive_read_support_filter_*` 与 `archive_write_add_filter_*` 对 `ARCHIVE_WARN`（"Using external ... program"）及 `__archive_create_child` 的全部调用点。
  2. 在干净测试环境下：通过 `strace` 监控测试程序调用各类 `support_filter_*`、`add_filter_*`、以及不调用 `*_program` 函数时的系统调用，并故意构造缺少某个外部解压工具（空 `PATH`）与正常 `PATH` 的对比测试。
  3. 验证仅靠检查 `archive_*_version() != NULL` 再决定是否注册对应过滤器，是否足以 100% 杜绝外部进程回退。
- **预期结果：** 产出明确清单：哪些过滤器绝对只走原生库（无 `execve`）、哪些在缺库时会试图触发外部命令；证实“仅注册经 `archive_*_version()` 确认已链接原生库的过滤器 + 禁用 `*_program`”后，`strace` 下 `execve` 为 **0 次**。
- **失败处理方案：** 若发现存在无法关闭的隐藏外部回退，必须调整构建选项（自行静态编译禁用外部命令的 `libarchive`）或停止将该后端用于对应过滤器（触发 `ROADMAP.md` 停止条件）。
- **是否属于开发前置条件：** **是。**

---

## P0-05：ZIP 加密及压缩方法能力验证

- **验证目的：** 验证 `libarchive 3.8.11` 对 ZIP 各种压缩方法（`store`、`deflate`、`zstd`、`lzma`、`xz`、`bzip2`）以及加密模式（ZipCrypto vs WinZip AES-128/256）的真实读写支持和头部/加密状态检测能力。
- **测试环境：** Arch Linux + `libarchive 3.8.11`（核查 `archive_openssl_version()` 等加密依赖状态）；如有条件交叉对比 `7z` / `unzip` CLI 样本。
- **测试方法：**
  1. 分别用 `libarchive` 创建无加密、ZipCrypto 加密、AES-256 加密的 ZIP；
  2. 用 `archive_read_has_encrypted_entries()` 与 `archive_entry_is_data_encrypted()` / `is_metadata_encrypted()` 读取测试无加密、普通加密 ZIP、第三方生成的 AES ZIP 与头部加密 7z；
  3. 观察未提供密码与提供错误密码时，`read_next_header` 与 `read_data_block` 的精确返回值、`archive_errno()` 及 `archive_error_string()`。
- **预期结果：** 得出 ZIP 压缩方式矩阵与加密读写矩阵，明确能否稳定区分“缺密码/密码错 (`AUTH_REQUIRED`)”与“损坏文件 (`INVALID_ARCHIVE`)”。
- **失败处理方案：** 若 `libarchive` 加密写入不支持安全 AES 或无法区分错密码与损坏文件，在 `ENCRYPTION_DESIGN.md` 与能力模型中明确标为 `UNSUPPORTED`/`LIMITED`，禁止开放不安全 ZipCrypto 写入。
- **是否属于开发前置条件：** **是**（至少覆盖读取检测与密码错误区分边界；若首版推迟加密写入可标记写能力 `DISABLED`）。

---

## P0-06：回调取消、错误返回粒度及超时行为验证

- **验证目的：** 测量 `libarchive` 在自定义 I/O 回调下响应取消与超时的最大延迟，并验证其错误码映射到 ARCX `ERROR_MODEL.md` 的可行性。
- **测试环境：** Arch Linux x86_64，多线程取消触发测试程序。
- **测试方法：**
  1. 构造三类输入：a) 1GB 高压缩比全零 Zip/Zstd/XZ Bomb；b) 在第 50MB 处人工损坏 CRC 或截断的流；c) 不支持的压缩方法编号 ZIP 头。
  2. 注册自定义 `read_callback`（在回调内检测原子取消标志与单调时钟超时）；另一线程在 50ms 后置位取消标志，测量从置位到 `archive_read_data_block()` / `archive_read_next_header()` 返回的实际耗时。
  3. 收集三类错误下的 `ret`、`archive_errno()` 与 `archive_error_string()`。
- **预期结果：** 量化回调取消的真实延迟区间（例如一般 I/O 驱动场景毫秒级，但单块纯 CPU 扩张期内可能延迟数十至数百毫秒）；确定哪些错误可稳定映射为 `INVALID_ARCHIVE` vs `UNSUPPORTED_FORMAT`。
- **失败处理方案：** 若特定畸形流阻塞时间过长且无法从回调中断，在 `RESOURCE_AND_CONCURRENCY.md` 明确记录最坏延迟限制并收紧单次读取块尺寸（如 16KB–64KB）与 `max_codec_memory_bytes`；对无法稳定分类的 `archive_errno` 保守映射为 `BACKEND_FAILURE`。
- **是否属于开发前置条件：** **是。**

---

## P0-07：不同 `locale` 下的路径行为与多线程安全验证

- **验证目的：** 验证宿主程序在默认 `"C"` / `"POSIX"` locale（未调用 `setlocale(LC_ALL, "")`）以及多线程不同状态环境下，通过 `libarchive` 读写 UTF-8 与非 UTF-8 原始字节文件名是否会发生乱码、返回 `NULL` 或竞态。
- **测试环境：** Arch Linux x86_64；测试集包含 ASCII、中文 UTF-8、Emoji UTF-8、以及包含 `\xFF\xFE` 非法 UTF-8 字节序列的文件名 TAR/ZIP 样本。
- **测试方法：**
  1. 在不调用 `setlocale()`（保持默认 `"C"` locale）的进程中，用 `archive_entry_pathname()`、`archive_entry_pathname_utf8()`、`archive_entry_pathname_w()` 读取上述样本；
  2. 对比显式设置 `LC_ALL=C`、`LC_ALL=en_US.UTF-8` 后的输出差异；
  3. 启动 8 个线程各自操作独立的 `struct archive *` 并发读写非 ASCII 文件名归档，在 TSan（ThreadSanitizer）下运行 1000 次循环。
- **预期结果：** 找出完全不依赖进程全局 `locale` 即可无损提取原始字节或 UTF-8 的精确 `archive_entry` API 组合，且 TSan 0 数据竞争。
- **失败处理方案：** 若发现 `libarchive` 某接口在 `"C"` locale 下会丢失或改写非 ASCII 字节，记录必须绕开的陷阱函数（如改用 PAX raw header / `_utf8` / 自行解码）；若发现线程全局状态竞争，调整并发模型为加锁或限制同进程并发（更新 `RESOURCE_AND_CONCURRENCY.md`）。
- **是否属于开发前置条件：** **是。**

---

## P0-08：POSIX 安全文件操作原型

- **验证目的：** 验证基于 `openat`/`mkdirat`/`fstatat`/`renameat` + `O_NOFOLLOW` + `O_EXCL` 的非递归目录步进和 Mode A/B Staging 提交逻辑在对抗测试下的安全性。
- **测试环境：** Arch Linux（覆盖 ext4、tmpfs，如可行测 NFS/FUSE）。
- **测试方法：**
  1. 编写独立 C 原型实现 `arcx_posix_safe_extract_entry()`（使用堆分配路径组件栈，O(1) 调用栈深）；
  2. 执行攻击测试：目标 `./out/sub` 预存指向 `/tmp/outside` 的符号链接、归档含 `../../escape`、128 层深目录、文件/目录同名类型冲突、同目录并发替换竞态；
  3. 执行压缩侧 `fstat(fd)` + `(st_dev, st_ino)` 自我归档排除与写入期文件截断检测试验。
- **预期结果：** 所有越界写入均在 `openat(..., O_NOFOLLOW)` 阶段被拦截返回 `ELOOP`/`ENOTDIR`；128 层目录不发生栈溢出；自我文件 100% 被识别排除。
- **失败处理方案：** 若特定文件系统（如特殊 FUSE）不支持期望行为，在平台能力检测中标记告警或限制语义。
- **是否属于开发前置条件：** **是。**

---

## P0-09：Windows 文件操作与长路径原型

- **验证目的：** 验证 Windows 下宽字符 UTF-16 路径转换、保留设备名过滤、尾随空格/句点拦截、长路径 `\\?\`、reparse point 防护及 `MoveFileExW` 文件锁冲突行为。
- **测试环境：** Windows 10/11 x64 + MSVC（可利用 GitHub Actions Windows runner 或本地 VM 验证）。
- **测试方法：**
  1. 用 `MultiByteToWideChar(..., MB_ERR_INVALID_CHARS, ...)` 验证严格 UTF-8/UTF-16 无损校验；
  2. 测试向普通权限账户运行中的目录执行 `CreateFileW` + `FILE_FLAG_OPEN_REPARSE_POINT` 对抗预存 Directory Junction（不需要管理员权限即可创建！）；
  3. 验证超过 300 字符的嵌套路径在 `\\?\` 下的创建与删除清理；
  4. 模拟另一进程以只读共享打开目标文件时 `MoveFileExW` 的真实错误码（`ERROR_ACCESS_DENIED` / `ERROR_SHARING_VIOLATION`）与并发写 `CreateFileW` 的 `ERROR_SHARING_VIOLATION`。
- **预期结果：** 确认 Junction/Reparse Point 可被可靠拦截；长路径创建与清理成功；文件锁错误被准确捕获并映射为 `IO_ERROR`（不破坏原有文件）。（*已在 Windows 11 NTFS + LLVM `clang 23.1.4` + 原生 MSVC `cl 19.52.37029` 实测 `PASS`，并确认 `MoveFileExW(MOVEFILE_REPLACE_EXISTING)` 替换只读占用目标时返回 `ERROR_ACCESS_DENIED (5)` 而非仅 `32`。*）
- **失败处理方案：** 若在无独立 Win32 测试机前仅能通过交叉研究，需在 `PROJECT_STATUS.md` 明确标注 Windows 原型待 CI Runner 验证，并在 `0.3` 跨平台安全合并前完成 CI Runner 实跑。
- **是否属于开发前置条件：** **进入跨平台合并与 `0.3` 阶段的前置条件**（Linux 骨架 `0.1` 启动时可同步推进 Windows CI 环境建设）。

---

## P0-10：NFC/NFD、大小写及路径碰撞原型

- **验证目的：** 验证 macOS APFS 与 Windows NTFS 下的文件名规范化碰撞与大小写碰撞检测算法及依赖选型。
- **测试环境：** Linux（逻辑单元测试）+ macOS APFS 卷（`diskutil` 大小写不敏感默认卷，CI/测试机）+ Windows NTFS。
- **测试方法：**
  1. 评估手写受限表 vs 引入 `utf8proc`（MIT）实现 Unicode 简单大小写折叠与 NFD/NFC 规范化键的计算开销和二进制增量；
  2. 构造同时含 `caf\xC3\xA9.txt` (NFC) 与 `cafe\xCC\x81.txt` (NFD) 及 `Readme`/`README` 的测试归档，验证碰撞检测器在写盘前拦截。
- **预期结果：** 选定明确可维护的 Unicode 碰撞键实现方案，在 macOS APFS 与 Windows NTFS 语义下 100% 检出规范化与大小写碰撞，且保持原始字节写出不破坏文件名。
- **失败处理方案：** 若暂不引入外部 Unicode 库，可先评估在 `0.2`/`0.3` 阶段先用系统原生对比/轻量表 + 严格测试覆盖，再确定是否纳入 `utf8proc`（需走 `DEPENDENCY_POLICY.md` 流程）。
- **是否属于开发前置条件：** **进入 `0.3` 安全解压阶段的前置条件**（`P0` 阶段完成选型结论即可）。

---

## P0-11：C11 / C++17 调用者 ABI 与导出宏最小原型

- **验证目的：** 验证 `include/arcx/` 头文件分组、`ARCX_API` 导出宏、Linux ELF `.map` 版本脚本、opaque 句柄及 `struct_size` 版本化选项结构在真实 C11 与 C++17 consumer 工程下的编译链接体验。
- **测试环境：** Linux GCC + Clang（及后续 Windows MSVC / macOS Clang）。
- **测试方法：**
  1. 构建只含 `arcx_context_create` / `arcx_context_destroy` / `arcx_version_string` / `arcx_error_free` 的哑库 `libarcx.so` 与 `libarcx.a`；
  2. 用 `nm -D --defined-only` 验证仅导出 `arcx_*` 符号，内部符号（及静态依赖符号如 `archive_*`）绝对不可见；
  3. 编写独立 `consumer.c`（`-std=c11 -Wall -Wextra -Wpedantic -Werror`）与 `consumer.cpp`（`-std=c++17 -Wall -Wextra -Werror`）编译并运行。
- **预期结果：** 公共头文件零第三方/OS 头文件依赖、零警告通过 C/C++ 编译、动态库符号表干净无泄漏。
- **失败处理方案：** 调整导出宏或隐藏符号链接参数（`-Wl,--exclude-libs,ALL`）。
- **是否属于开发前置条件：** **是。**

---

## P0-12：ASan / UBSan 与静态检查基线验证

- **验证目的：** 确保所有 Phase 0 原型（`P0-02` 至 `P0-11`）在 AddressSanitizer + UndefinedBehaviorSanitizer 下零内存泄漏、零越界、零未定义行为，并确定静态分析规则。
- **测试环境：** Arch Linux + GCC/Clang（`-fsanitize=address,undefined -fno-omit-frame-pointer`）+ `cppcheck` / `clang-tidy`。
- **测试方法：** 在启用 ASan/UBSan 的构建配置下运行全部 P0 原型程序及初步恶意输入样本（损坏输入、超大路径、取消中断路径）。
- **预期结果：** 所有测试退出码符合预期且 ASan/UBSan 报告 `0 errors, 0 leaks`（如 `libarchive` 自身特定环境存在已知第三方 leak 需记录并核实原因）。
- **失败处理方案：** 修复原型中任何生命周期/对齐/溢出问题；若发现底层依赖本身触发 UBSan/ASan 告警，记录版本、上游 issue 及隔离方案。
- **是否属于开发前置条件：** **是。**
