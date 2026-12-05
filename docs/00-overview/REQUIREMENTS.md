# 需求规格（v1.0.1 基线）

**状态：** Revised Design Baseline（所有依赖未实测假设的条目均需先通过 `PHASE0_VALIDATION.md`）。

## P0：首版必须具备

| ID | 需求 | 验收标准 | 状态 |
|---|---|---|---|
| `CORE-001` | 提供独立 `libarcx` C API | 不依赖 CLI；兼容 C11/C++17；Phase 0 验证前不冻结 ABI | `DECIDED` / `TO_VALIDATE` |
| `CORE-002` | 提供独立操作上下文 | 独立状态、原子取消请求、`arcx_path_view`、回调与资源预算 | `DECIDED` |
| `CORE-003` | 支持压缩、解压、列表、完整性测试 | 区分 Mode S1（随机访问/Staging）与 Mode S2（单遍流式）状态机 | `DECIDED` |
| `CORE-004` | 完整结果状态语义 | 区分 `OK`、`PARTIAL_SUCCESS`、`CANCELLED`、`ERROR`，`warnings` 归入结果对象 | `DECIDED` |
| `FMT-001` | 区分容器、压缩过滤器与裸流 | 明确 `--stream`（裸流）与 `--stdin`/`--stdout`（I/O 端点）边界 | `DECIDED` |
| `FMT-002` | 四层能力探测与可信度报告 | 区分编译期/运行期/版本映射/微型探针及 `UNKNOWN`，禁用版本号直接背书 | `DECIDED` / `TO_VALIDATE` |
| `BACK-001` | 静态后端边界隔离 | `libarchive` 仅作流编解码器；禁用 `archive_write_disk`、`format_all` 与外部回退 | `DECIDED` / `TO_VALIDATE` |
| `BACK-002` | 后端诊断 | `doctor` 输出缺失库、禁用原因、可信度与孤儿 staging 检查 | `PLANNED` |
| `SEC-001` | 解压路径与碰撞防御 | 拒绝绝对路径、盘符、UNC、`..`；保持原始字节同时按目标 FS 检出大小写/NFC-NFD/保留名碰撞 | `DECIDED` |
| `SEC-002` | 链接与目标预存链接防御 | 默认拒绝归档链接及特殊文件；`openat`+`O_NOFOLLOW` / Win32 句柄防御目标预存链接 | `DECIDED` / `TO_VALIDATE` |
| `SEC-003` | 多维资源限制 | 覆盖条目数、单文件/总大小、稀疏逻辑大小、PAX 元数据、路径长/深、算法内存、超时与取消边界 | `DECIDED` |
| `SEC-004` | 安全覆盖与分级提交策略 | 默认不覆盖；区分 Mode A（新建原子切换）与 Mode B（已有目录安全合并），支持孤儿识别 | `DECIDED` |
| `SEC-005` | 压缩过程安全 | 物理遍历默认不跟随外部链接；文件 ID 排除自身；fd `fstat` 防 TOCTOU 与大小突变 | `DECIDED` |
| `CLI-001` | 核心 CLI 命令与冲突校验 | `compress`/`extract`/`list`/`test`/`detect`/`doctor`/`formats`/`backends`/`explain`；`-o` 与 `--format` 冲突报错 | `DECIDED` |
| `CLI-002` | 版本化 JSON 输出 | 零依赖流式严格 JSON writer；stdout 仅 JSON，支持非 UTF-8 `raw_hex` | `PLANNED` |
| `CLI-003` | 稳定退出码 | 覆盖 `0`、`2`–`13`（含 `PARTIAL_SUCCESS=12`, `AUTH_REQUIRED=13`）与 `70` | `DECIDED` |
| `PLAT-001` | 平台抽象 | 路径编码、句柄相对操作、原子替换、进程启动、安全清零、时钟与线程/原子原语集中封装 | `DECIDED` |
| `TEST-001` | 自动化与 Phase 0 门禁 | 单元、契约、集成、跨平台安全攻击集、ASan/UBSan、Fuzz 纳入 CI | `PLANNED` |

## P1：首个稳定版（`1.0`）应具备（`PLANNED` / `TO_VALIDATE`）

- 多线程过滤器压缩（在总内存预算乘数约束下，需 `P0-03` 验证透传）。
- 密码处理回调与密码安全清零，拒绝生成弱加密 ZipCrypto（需 `P0-05` 验证）。
- 跨平台（Linux x86_64/ARM64、Windows x64、macOS ARM64）CI 矩阵全覆盖与 `P0-09`/`P0-10` 实测。
- 压缩/解压可复现性能基准与内存峰值报告（`BENCHMARK_METHODOLOGY.md`）。
- CMake `find_package`、`pkg-config`、符号版本脚本与 ABI 兼容回归测试（`BUILD_AND_ABI_EXPORTS.md`）。

## P2：后续能力（`DEFERRED`）

- 受控外部后端适配器（通过 `platform/` 进程层）。
- 后端动态插件 ABI（`ADR-0004`）。
- 历史基准校准评分器（`ADR-0010`）。
- 更丰富元数据（ACL、xattr、稀疏编码写盘）与安全链接迟延创建策略。
- 进程外沙箱隔离探索、GUI、文件管理器扩展、MCP 服务。

## 不可违反的语义红线（`DECIDED`）

1. 显式格式始终高于自动策略；`-o` 后缀与显式 `--format` 冲突时直接报 `INVALID_ARGUMENT`。
2. `--stream` 仅指裸压缩流（多文件/目录禁用）；`--stdin`/`--stdout` 为流式 I/O 端点，不得靠全包缓冲伪造流式支持。
3. 默认不删除源文件；不默认覆盖目标；不自动删除未知来源的 `.arcx-stage-*` 目录。
4. 任何发生部分落地且伴随失败的操作，必须返回 `PARTIAL_SUCCESS` 及非零退出码（`12`），绝不可返回 `0`。
5. 不支持的格式、损坏归档与缺少密码需尽力区分，无法可靠区分时诚实降级为 `BACKEND_FAILURE` 并不断言虚假原因。
