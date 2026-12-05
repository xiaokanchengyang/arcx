# ARCX Phase 0 未解决事项清单（v1.0.5）

- **基线版本：** `phase0-v1.0.5`（对齐 [`PHASE0_CLOSURE_V1_0_5.md`](PHASE0_CLOSURE_V1_0_5.md) 与 [`docs/05-quality/PHASE0_RESULTS.md`](docs/05-quality/PHASE0_RESULTS.md)）
- **状态约束：** 仅使用五态枚举（`PASS` / `PARTIAL` / `FAIL` / `NOT_TESTED` / `DEFERRED`）与技术风险标签（`TO_VALIDATE`）；**严禁篡改既定风险边界，严禁将未验证事项提前标为 `PASS` 或已解决。**

---

## 总览矩阵

| 编号 | 事项名称 | 当前状态 | 是否阻塞 `0.1` | 是否阻塞 `0.2` | 关联验证项 |
|---|---|---|---:|---:|---|
| **`OPEN-01`** | Linux 验证环境缺失 `en_US.UTF-8` locale | **`PARTIAL`** | 否 | 否 *(CI 完整 `locales` 补测前对非 `C.utf8` 覆盖保留限制)* | `P0-07` |
| **`OPEN-02`** | `libarchive` ZIP `mktime`/`localtime_r` 的 `libc` TSan 竞态 | **`PARTIAL`** / **`TO_VALIDATE`** | **否** *(`0.1` 严禁多 Context 并发 ZIP 头部操作)* | **是（阻塞 `0.2+` 多 Context 并发 ZIP 支持）** | `P0-07`, `P0-12` |
| **`OPEN-03`** | macOS `APFS` 实卷与 `.dylib` 导出尚未实机验证 | **`DEFERRED`** | 否 *(`DEFERRED`，仅限 Linux + Windows 首波范围)* | 否 *(macOS 支持宣称前强阻塞)* | `P0-10`, `P0-11` |
| **`OPEN-04`** | 项目命名（`ARCX` 商标/包名/域名）及安全响应渠道尚未建立 | **`NOT_TESTED` / `PLANNED`** | 否 | 否 *(公开发布 / `1.0` 前强阻塞)* | `PROJECT_STATUS.md`, `SECURITY.md` |

---

## 逐项详细追踪

### `OPEN-01`：`en_US.UTF-8` 环境测试缺失

- **当前证据：**
  - Linux 验证机 `locale -a` 仅内置 `C`、`C.utf8`、`POSIX`（记录于 [`p0_07_locale.log`](tests/phase0/reports/p0_07_locale.log) 与 [`p0_07_locale_clang.log`](tests/phase0/reports/p0_07_locale_clang.log)），`setlocale(LC_CTYPE, "en_US.UTF-8")` 在当前环境中不可用。
  - 当前已在 `C`、`POSIX` 与 `C.utf8` 下实测验证 `nl_langinfo(CODESET)` 只读探针与 PAX `hdrcharset=BINARY` 防护（`0 SIGSEGV`）。
- **当前状态：** **`PARTIAL`**（`P0-07` 环境变量覆盖缺口之一）。
- **是否阻塞 `0.1`：** **否**。`0.1 Core Skeleton` 不涉及归档读写/PAX 编码业务，且 `P0-07` 已验证 `C`/`C.utf8`/`POSIX` 边界。
- **是否阻塞 `0.2`：** **否（条件限制）**。若 `0.2` 在仅含 `C.utf8` 的容器中开发可先推进核心只读功能；但在未于安装完整 `glibc-locales` 的机器跑通 `en_US.UTF-8` 前，不得宣称完整覆盖桌面发行版 UTF-8 locale（`COMPATIBILITY_MATRIX.md`）。
- **最终关闭条件：**
  1. 在启用 `en_US.UTF-8`（及可选非 UTF-8 如 `ISO-8859-1`）的 Linux/CI 容器中重跑 `P0-07` 与 `0.2` 路径解码测试；
  2. 记录真实 `nl_langinfo(CODESET)`、`update_pathname_utf8()` vs `hdrcharset=BINARY` 行为及 `archive_read_next_header()` 多线程回归均零失败且零非预期崩溃。
- **对应测试与报告：**
  - [`tests/phase0/p0_07_locale/`](tests/phase0/p0_07_locale/)
  - [`LOCALE_AND_PATH_ENCODING.md`](tests/phase0/reports/LOCALE_AND_PATH_ENCODING.md)
  - [`p0_07_locale.log`](tests/phase0/reports/p0_07_locale.log)、[`p0_07_locale_clang.log`](tests/phase0/reports/p0_07_locale_clang.log)

---

### `OPEN-02`：`libarchive` ZIP `mktime`/`localtime_r` 的 `libc` TSan 竞态

- **当前证据：**
  - 使用 SHA-256 校验（`a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2`）的 TSan 插桩 `libarchive 3.8.11` 进行 8 线程 × 2,000 次往返压测：`pax`/`tar`/`gzip`/`zstd` 全部 `0` 数据竞争；而 ZIP 格式读写调用 `__archive_dos_to_unix` / `dos_time`（`archive_time.c:80, 102`）经 `mktime()`/`localtime_r()` 触发未插桩 `libc.so.6` `__tzstring` (`free`/`strdup`) 数据竞争告警。
  - **原始失败日志完整保留（严禁 suppression / 严禁改写 `libarchive`）：**
    - 独立测试 [`p0_07_locale_tsan.log`](tests/phase0/reports/p0_07_locale_tsan.log)：保留 `3` 条 TSan 告警，退出码 `66`（2,000 次往返 `failures=0`）。
    - `P0-12` 统一流水线 [`p0_12_tsan_ctest.log`](tests/phase0/reports/p0_12_tsan_ctest.log)：`15/16` 测试通过，仅 `#10 P0_07_LocaleGuardAndThreads` 失败并保留 `4` 条 TSan 告警，CTest 退出码 `8`，总控 [`run.sh all`](tests/phase0/p0_12_quality_pipeline/run.sh) 返回 **`exit 20`（`PARTIAL_KNOWN_TSAN_RISK`）**。
- **当前状态：** **`PARTIAL`** / 缓解机制处于 **`TO_VALIDATE`**（已通过 [`P0_07_RISK_CLOSURE_REPORT.md`](tests/phase0/reports/P0_07_RISK_CLOSURE_REPORT.md) 完成三方案分析，**严禁将 `tzset()` 预热标为已解决或 `PASS`**）。
- **是否阻塞 `0.1`：** **否 — 附带强制并发红线。**
  - `0.1 Core Skeleton` 按 [`CORE_SKELETON_DESIGN.md`](docs/01-architecture/CORE_SKELETON_DESIGN.md) 与 [`RESOURCE_AND_CONCURRENCY.md`](docs/03-security/RESOURCE_AND_CONCURRENCY.md) §3.1 严格约束：每个 `arcx_context` 仅单线程使用（仅 `arcx_context_request_cancel()` 可跨线程），**明确不支持多个 `arcx_context` 并发执行 ZIP 头部操作**，且宿主进程禁止并发修改 `TZ` 或 `LC_CTYPE`。
- **是否阻塞 `0.2`：** **是（对多 Context 并发 ZIP 操作形成硬阻塞）。**
  - 在 `0.2`（或 `0.2+`）开放任何“多 `arcx_context` 并发调用 ZIP 读/写/列表头部操作”的 API 承诺或 CI 多线程用例之前，必须先完成并发加锁与 TSan 归零验证；若 `0.2` 初期暂未通过该门禁，则必须保持“ZIP 头部 / `libarchive` 后端多上下文并发显式不支持”。
- **最终关闭条件：**
  1. 在 `Backend Manager`（`libarchive` 适配器全局单例，底层使用 `platform/` OS 互斥原语）实现仅包裹 ZIP 头部（`archive_read_next_header()` / `archive_write_header()`）的 **`arcx_zip_tz_mutex`**（不锁 payload `data_block` 流及 `tar`/`pax`）；
  2. 执行 `P0_07_RISK_CLOSURE_REPORT.md` §6 中的 **Experiment 1**（单独 `tzset()` 启动预热）与 **Experiment 2**（`tzset()` + `arcx_zip_tz_mutex` 8 线程 × 1,000 次 ZIP 头部读写）；
  3. **在零 TSan suppression、未修改 `libarchive` 源码前提下，Clang TSan + 插桩 `libarchive` 跑出 `0` 警告、`exit=0`**，并更新状态文档。
- **对应测试与报告：**
  - [`tests/phase0/p0_07_locale/`](tests/phase0/p0_07_locale/)、[`tests/phase0/p0_12_quality_pipeline/`](tests/phase0/p0_12_quality_pipeline/)
  - [`P0_07_RISK_CLOSURE_REPORT.md`](tests/phase0/reports/P0_07_RISK_CLOSURE_REPORT.md)
  - [`p0_07_locale_tsan.log`](tests/phase0/reports/p0_07_locale_tsan.log)、[`p0_12_tsan_ctest.log`](tests/phase0/reports/p0_12_tsan_ctest.log)、[`p0_12_pipeline_summary.log`](tests/phase0/reports/p0_12_pipeline_summary.log)

---

### `OPEN-03`：macOS `APFS` 实卷和 `.dylib` 尚未验证

- **当前证据：**
  - `P0-10` 当前仅具备 Linux `utf8proc 2.12.0` `20×4` 模拟策略检查（含 `MACOS_APFS` 碰撞规则模型）、Linux `ext4` 实测与 Windows 11 `NTFS` 实卷验证（`Readme.md` vs `README.MD` 碰撞 `win_err=80`，`café` NFC/NFD `DISTINCT` `win_err=0`）。
  - `P0-11` 当前仅具备 Linux ELF `.so`/`.a` 与 Windows 11 `arcx_proto.dll`/`arcx_proto_cpp.dll`（`COFF-x86-64`, `9` 导出符号）实测。
  - macOS 真实机器上 `APFS` 大小写不敏感/敏感卷行为、`/tmp` 符号链接、`getattrlist`/`F_GETPATH` 与 Mach-O `.dylib` (`@rpath`, `-exported_symbols_list`) **尚未运行**。
- **当前状态：** **`DEFERRED`**（明确导致 `P0-10` 总体诚实标记为 **`PARTIAL`**，禁止标记为 `PASS`）。
- **是否阻塞 `0.1`：** **否**（依据项目决策，macOS 实机验证已正式延期至独立阶段，首波 `0.1` 目标聚焦 Linux + Windows；**但严禁把模拟策略写成实机验证或将 macOS 标为已支持**）。
- **是否阻塞 `0.2`：** **否（对 Linux + Windows 不阻塞；对宣称支持 macOS 强阻塞）。** 依据 `COMPATIBILITY_MATRIX.md` 铁律，未在 macOS 实机与 CI 跑通前，任何 macOS 发行宣称或 Phase 3 跨平台安全解压完成宣称均不可签发。
- **最终关闭条件：**
  1. 在真实 macOS ARM64/x86_64 宿主与真实 `APFS`（Case-Insensitive 及 Case-Sensitive 卷，如适用）完成 `p0_10_path_normalization` 实卷测试与 `P0-08` 对等符号链接/安全写入验证；
  2. 完成 Mach-O `.dylib` 符号导出控制与 C11/C++17 消费端验证，补充完整原始日志后将 `P0-10` macOS 分项与 `P0-11` `.dylib` 分项更新为实测状态。
- **对应测试与报告：**
  - [`tests/phase0/p0_10_path_normalization/`](tests/phase0/p0_10_path_normalization/)、[`tests/phase0/p0_11_abi_prototype/`](tests/phase0/p0_11_abi_prototype/)
  - [`PATH_NORMALIZATION_REPORT.md`](tests/phase0/reports/PATH_NORMALIZATION_REPORT.md)、[`ABI_PROTOTYPE_REPORT.md`](tests/phase0/reports/ABI_PROTOTYPE_REPORT.md)、[`COMPATIBILITY_MATRIX.md`](docs/04-platform/COMPATIBILITY_MATRIX.md)

---

### `OPEN-04`：项目命名及安全响应渠道尚未建立

- **当前证据：**
  - [`docs/PROJECT_STATUS.md`](docs/PROJECT_STATUS.md) 第 5 行与第 19 行明确记录：`ARCX` 仅作暂定名称，尚未检索商标、包管理器命名（apt/pacman/brew/winget/vcpkg）及域名冲突（`TO_VALIDATE`）；正式私密漏洞接收邮箱与 GitHub Security Advisory 流程尚未配置（`PLANNED`）；[`SECURITY.md`](SECURITY.md) 仍为 `v1.0.1` 草案框架。
- **当前状态：** **`NOT_TESTED`** / **`PLANNED`**（与功能代码解耦的治理与发布风险）。
- **是否阻塞 `0.1`：** **否**（`0.1` 处于内部开发与架构验证阶段，公共 API 亦未冻结）。
- **是否阻塞 `0.2`：** **否**（但若准备向外部公开二进制包或开源发布预览版，则必须在公开分发前完成）。
- **最终关闭条件：**
  1. 完成目标包管理生态（Linux 发行版包名、Homebrew、winget、crates/npm/vcpkg 常见生态避让）与商标/域名初步检索；
  2. 正式建立加密公钥 / 私密安全反馈邮箱或开启 GitHub Security Advisory，并更新 [`SECURITY.md`](SECURITY.md) 与 [`docs/PROJECT_STATUS.md`](docs/PROJECT_STATUS.md)。
- **对应测试与报告：**
  - [`docs/PROJECT_STATUS.md`](docs/PROJECT_STATUS.md)、[`SECURITY.md`](SECURITY.md)、[`docs/ROADMAP.md`](docs/ROADMAP.md) Phase 6（`1.0` 发布硬门禁）
