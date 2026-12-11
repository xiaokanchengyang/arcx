# 依赖与分发策略（v1.0.1）

## 1. 双模式分发架构（`DECIDED`，`ADR-0003`）

1. **系统依赖模式（`SYSTEM`）：** 动态链接发行版提供的共享库（适合 Linux 发行版安全更新）。**注意：** 在此模式下，运行期实际加载的 `.so` 版本可能与编译期不同，因此能力探测绝不能只靠编译期宏，必须结合运行时 L2–L4 探测！
2. **便携分发模式（`PORTABLE`）：** 将许可兼容的必要依赖静态链接或随包分发。构建时必须显式禁用依赖内部的隐式外部命令回退（如 `libarchive` 的外部工具调用），生成依赖清单与 SPDX SBOM。
3. 两种模式均不得在运行期联网静默下载任何组件。

---

## 2. 依赖评估总表（`DECIDED` / `TO_VALIDATE`）

| 组件 | 用途 | 本机实测版本 | 许可证 | 评估与工程要求 |
|---|---|---|---|---|
| **libarchive** | 核心容器/流编解码后端候选 | `3.8.11` | BSD-2-Clause | 仅限流编解码（`ADR-0006`）；需验证禁用外部程序回退及默认 locale 影响（`P0-04`/`P0-07`） |
| **zlib** | DEFLATE/gzip/ZIP 底层 | `1.4` | zlib License | 需注意静态/便携模式下与宿主进程已有 zlib 的符号隔离（`-Wl,--exclude-libs,ALL`） |
| **libzstd** | Zstandard 核心过滤器 | `1.6.0` | BSD-3-Clause / GPLv2 双许可 | 按 BSD-3-Clause 选择；需验证多线程与窗口内存控制透传（`P0-03`） |
| **liblzma** | xz/lzma 过滤器 | `5.8.4` | 0BSD / 公有领域为主 | 需验证解码内存上限控制，防范 LZMA Bomb（`P0-03`） |
| **bzip2 / lz4** | P1 候选压缩算法 | 未在当前机全核 | BSD-like / BSD-2-Clause | 按构建开关可选启用 |
| **加密后端（间接依赖）** | ZIP AES / 7z 解密/加密（通过 libarchive 链接如 OpenSSL / mbedTLS / WinCNG / CommonCrypto） | `OpenSSL 4.1.0` (`P0-05` 已核) | OpenSSL 3+/4.x (Apache-2.0) / mbedTLS (Apache-2.0) | 便携打包须纳入 OpenSSL/替代后端许可证与包体积清单；7z 头部加密及 Win32 CNG 尚待后续验证 |
| **Unicode 碰撞辅助** | NFC/NFD 与 Case Folding 碰撞键计算 | **`utf8proc 2.12.0`** (`79cdd5a`, `P0-10` 已验证) | **MIT / Expat + Unicode Data License** | 实测 `libutf8proc.so` 仅 `358 KB`（Unicode `18.0.0`），远轻于 `libicuuc.so`；决定采用 `utf8proc` 用于内存碰撞键计算（不修改写盘原始字节）。`P1-02B-00-R1` 确立双平台权威接入契约：1) 上游发布提交 `79cdd5ab40c79afa559f689ffc13b76812dee1ac`（GitHub GPG `B5690EEEBB952194`），官方 Release 资产 `utf8proc-2.12.0.tar.gz`（`204,791` B）实测 **`SHA-256 = a393fbef160835fb315bc3e91ba8d86f7a73a7cec9e6198b6c60b848b498bfeb`**（严禁轻信第三方镜像哈希或混同自动 tag 快照 `archive/refs/tags/v2.12.0.tar.gz`）；2) Linux `SYSTEM` 与 `PORTABLE` 均支持；3) Windows **`SYSTEM` 模式标记为 `UNSUPPORTED`**，Windows `PORTABLE` 经前置独立脚本校对 SHA-256 离线解压并使用 **`-DUTF8PROC_STATIC`** + `C_VISIBILITY_PRESET hidden` 静态编入，零静默联网、零导出污染，并将 `MIT` + `Unicode Data License` 完整归档入 `LICENSE.md` 与 SBOM |
| **JSON 序列化** | `--json` 结构化输出 | **零外部依赖** | 自研（归属项目许可） | 决定采用自研流式严格转义 JSON Writer，不引入 cJSON/jansson |

## 3. 许可证与安全维护红线（`DECIDED`）

- 每次引入新直接或传递依赖，必须归档完整许可证文本、SPDX 标识、静态链接传播影响及 CVE 响应流程。
- 对来源不明、专有闭源或存在 GPL 传染冲突的实现（如部分专有 RAR 编码代码），默认禁止启用。
- 安全补丁优先级高于功能扩展；所有依赖版本升级必须回归安全攻击集与 Fuzz corpus。
