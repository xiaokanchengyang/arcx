# 测试策略（v1.0.1）

## 1. 测试层次（`DECIDED` / `PLANNED`）

1. **Phase 0 可行性原型与门禁测试：** 见 [`PHASE0_VALIDATION.md`](PHASE0_VALIDATION.md)（`P0-01`..`P0-12`），在正式编码前先行消除高危架构不确定性。
2. **单元测试：** `arcx_path` 组件解析、碰撞键计算、魔数/白名单识别、确定性策略规则树、防溢出资源计数、错误映射、JSON 严格转义输出。
3. **后端契约测试：** 逐个验证 `(format, filter, operation)` 的实际读/写/列表/校验/流式读写、取消延迟、`archive_*_program` 零 `execve` 阻断，并交叉对比四层能力探测报告。
4. **安全回归测试（P0 发布阻断门）：**
   - **解压侧：** `../` 逃逸、绝对路径、盘符/UNC、`CON.txt`/尾随空格点、**目标目录预存符号链接/Junction**、归档内符号链接/硬链接、重复路径、大小写与 NFC/NFD 碰撞、128+ 层超深目录、设备节点/FIFO、10TB 稀疏全零炸弹、超大 PAX 扩展头、Mode A/B 中途失败及孤儿 `.arcx-stage-*` 验证；
   - **压缩侧：** 外部符号链接防跟随、目录环检测、自身输出文件递归排除（`st_dev`+`st_ino`）、扫描与读取间文件截断/追加/类型突变（TOCTOU）。
5. **流式管线测试：** `--stdin` / `--stdout` / `--stream` 对大流、截断流及不支持流式格式（如非流式 ZIP）的拒绝行为。
6. **兼容性交叉测试：** 使用外部工具（`tar`、`zip`、`unzip`、`7z`、`zstd` 等，**仅作为测试期工具依赖**）交叉生成和校验样本。
7. **Fuzz 测试：** 针对 `libarchive` 白名单封装入口、`arcx_path` 解析器、魔数探测器与 JSON writer 长期运行 libFuzzer/AFL++。
8. **ABI 与 Consumer 测试：** 独立 C11 与 C++17 编译链接测试、动态符号表隐藏验证、`abidiff` 与跨版本兼容测试。
9. **性能基准测试：** 见 [`BENCHMARK_METHODOLOGY.md`](BENCHMARK_METHODOLOGY.md)。

## 2. CI 分层与质量门槛（`PLANNED`）

- **PR 门禁：** 格式化检查、编译器严厉警告（`-Werror` 关键域）、静态分析（`clang-tidy`/`cppcheck`）、单元测试、核心安全回归与最小集成测试。
- **Nightly：** 完整交叉格式测试、Fuzz corpus 回归、ASan / UBSan / TSan（验证跨 context 并发无竞态）。
- **Release Candidate：** 全平台矩阵（Linux x86_64/ARM64、Windows x64、macOS ARM64）、ABI diff、SBOM 与安装验证。

## 3. 诚实报告规则（`DECIDED`）

任何 P0 安全测试失败都一票否决发布。未在某个平台或文件系统中运行通过的能力，严禁在能力矩阵或发行说明中标为正式支持。
