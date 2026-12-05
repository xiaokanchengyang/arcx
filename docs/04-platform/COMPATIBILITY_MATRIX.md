# 兼容性矩阵（v1.0.5）

## 1. 矩阵维度（`DECIDED`）

发布测试至少交叉覆盖：操作系统与版本范围、CPU 架构、编译器与 C runtime、系统动态/便携模式（`ADR-0003`）、后端及真实链接子库版本、各四层探针结果（`CAPABILITY_MODEL.md`）、文件系统语义（大小写敏感性、Unicode NFD/NFC、NFS/FUSE）及字符编码边界。

## 2. 目标矩阵（`PLANNED` / 均待 CI 与 Phase 0 验证）

| 组合 | 目标阶段 | 前置验证关联 | 当前状态 |
|---|---|---|---|
| Arch Linux x86_64 + GCC/Clang | 开发首发 / Phase 0 | `P0-01`..`P0-08`, `P0-10`–`P0-12` | Linux 验证闭环已完成：`P0-01`–`P0-06`/`P0-08`/`P0-11` **`PASS`**；`P0-07`/`P0-10`/`P0-12` 诚实标 **`PARTIAL`**（见 `PHASE0_RESULTS.md`） |
| Ubuntu LTS x86_64 | 首版 CI | `P0-01`..`P0-08` | 待 CI 验证 |
| Linux ARM64 | 首个稳定版 | `P0-01`..`P0-08` | 待 CI 验证 |
| Windows 10/11 x64 + MSVC/LLVM | 首个稳定版 | `P0-09`, `P0-11` | `P0-09` & `P0-11` DLL 已在 Win11 NTFS (`clang 23.1.4` + `cl 19.52.37029`) 实测 `PASS`；全量产品 CI Runner 待 `0.1`+ 接入 |
| macOS ARM64 + Apple Clang | 首个稳定版 | `P0-10`, `P0-11` | `DEFERRED`（APFS 实卷与 dylib 验证正式延期至后续独立 macOS 阶段） |
| macOS x86_64 | 尽力支持 | `P0-10`, `P0-11` | `DEFERRED`（按后续独立 macOS 阶段与 CI 配额推进） |

## 3. 每个构建发布生成物（`PLANNED`）

- `arcx doctor --json` 与 `arcx formats --capabilities --json`（含四层探测来源与可信度）；
- 编译器、CMake 选项、依赖清单与 SPDX SBOM；
- 自动化安全/兼容测试报告；
- 发行包 SHA256 校验和与签名。

## 4. 支持声明铁律（`DECIDED`）

只能声明在对应 CI 上实际通过测试的组合为正式支持；尚未部署实跑测试的平台/文件系统只能标注为 `TO_VALIDATE` 或实验性，绝不允许无证据背书。
