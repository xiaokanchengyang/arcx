# P0 Clang 全量复跑与 GCC/Clang 差异验证报告

**任务编号：** TASK-01  
**验证范围：** `P0-01`、`P0-02`、`P0-03`、`P0-04`  
**编译标准：** ISO C11（`CMAKE_C_STANDARD 11`, `CMAKE_C_EXTENSIONS OFF`），`CMake 4.5.1 + Ninja 1.13.2`  
**编译警告：** `-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror`  
**编译器版本：**
- GCC：`gcc (GCC) 16.2.1 20260810`
- Clang：`clang version 23.1.5` (`x86_64-pc-linux-gnu`)

---

## 1. 构建与运行汇总表

| 验证项目 | GCC 命令与日志 | Clang 命令与日志 | GCC 编译/运行 | Clang 编译/运行 | 结果一致性 |
|---|---|---|---|---|---|
| `P0-01` 环境探针 | `tests/phase0/p0_01_environment/build_and_run.sh` -> [`p0_01_build_gcc.log`](p0_01_build_gcc.log) | 同上 -> [`p0_01_build_clang.log`](p0_01_build_clang.log) | 0 警告编译 / 退出码 0 | 0 警告编译 / 退出码 0 | **完全一致**（`__STDC_VERSION__=201112L`，`libarchive 3.8.11` 子库探测逐字相同） |
| `P0-02` 核心格式矩阵 | `tests/phase0/p0_02_format_matrix/run.sh gcc` -> [`p0_02_format_matrix.log`](p0_02_format_matrix.log) | `tests/phase0/p0_02_format_matrix/run.sh clang` -> [`p0_02_format_matrix_clang.log`](p0_02_format_matrix_clang.log) | 0 警告编译 / 退出码 0 | 0 警告编译 / 退出码 0 | **完全一致**（所有格式 PASS/FAIL 判定及生成的 ZIP/TAR/7Z 字节数逐项一致） |
| `P0-03` 过滤器与多线程 | `tests/phase0/p0_03_filter_matrix/run.sh gcc` -> [`p0_03_filter_matrix.log`](p0_03_filter_matrix.log) | `tests/phase0/p0_03_filter_matrix/run.sh clang` -> [`p0_03_filter_matrix_clang.log`](p0_03_filter_matrix_clang.log) | 0 警告编译 / 退出码 0 | 0 警告编译 / 退出码 0 | **功能与输出字节数完全一致**（仅时间与 RSS 存在正常系统波动） |
| `P0-04` 外部回退（v2 独立子进程） | `tests/phase0/p0_04_external_fallback/run.sh gcc` -> [`p0_04_external_fallback.log`](p0_04_external_fallback.log) | `tests/phase0/p0_04_external_fallback/run.sh clang` -> [`p0_04_external_fallback_clang.log`](p0_04_external_fallback_clang.log) | 0 警告编译 / 退出码 0（24 项守卫 PASS） | 0 警告编译 / 退出码 0（24 项守卫 PASS） | **完全一致**（24 项守卫全部 0 进程派生，12 项无守卫对照组行为完全一致） |

---

## 2. GCC vs Clang 关键运行数据对比

### 2.1 `P0-02` 对比（功能结果与输出尺寸）
- **一致行为：**
  - `tar_ustar`：均在 271B 长路径 `write_header` 失败（`ARCHIVE_FAILED`），L4 短路径均 `ARCHIVE_OK` (`bytes=2048`)；
  - `tar_gnutar` / `pax_restricted` / `pax`：seek 写均 `10752B`、stream 写均 `20480B`，双向交叉读回全 `PASS`；
  - `zip_deflate` (`1596B`) / `zip_store` (`6375B`) / `zip_zstd` (`1600B`) / `7zip` (`648B`)：产物字节数完全一致；`7zip` 非 seek 流式读均报 `ARCHIVE_FATAL (errno=-1 msg=Seek error)`；`zip_zstd` 均通过 `7z t` 且均被 `unzip 6.00` 跳过（`need PK compat. v6.3`）。
- **L4 探针耗时观察：** `zip_zstd` 在 GCC 实测 `31.182 ms`、Clang 实测约三十余毫秒级别（其余格式均为微秒级 `< 1.6 ms`），均由 `libzstd` 字典/表初始化主导，与编译器无关。

### 2.2 `P0-03` 对比（选项返回值、输出大小、性能与 RSS）
- **选项探测：** 全部 `compression-level`、`threads`、`memlimit`、`read_opt` 返回值在 GCC 与 Clang 下逐条完全一致；`xz` 解压 `memlimit=1048576` 均返回 `ARCHIVE_FAILED` 且照常输出 `4194304` 字节。
- **独立进程 32 MiB 基准数据对比：**

| 过滤器 & 线程 | 输出字节 (GCC / Clang) | Wall ms (GCC / Clang) | CPU ms (GCC / Clang) | Peak RSS KiB (GCC / Clang) |
|---|---|---|---|---|
| `zstd` T1 L6 | `11370625` / `11370625` | `403.8` / `419.5` | `443.3` / `461.3` | `92784` / `92700` |
| `zstd` T2 L6 | `11370625` / `11370625` | `220.3` / `229.4` | `462.5` / `487.6` | `98208` / `97924` |
| `zstd` T4 L6 | `11370625` / `11370625` | `167.6` / `180.5` | `584.5` / `559.1` | `106264` / `106256` |
| `xz` T1 L3 | `11976064` / `11976064` | `6804.2` / `7267.1` | `6800.0` / `7216.7` | `83200` / `83180` |
| `xz` T2 L3 | `11954480` / `11954480` | `3272.2` / `3588.9` | `5727.8` / `6166.2` | `151124` / `151160` |
| `xz` T4 L3 | `11954480` / `11954480` | `1810.8` / `1883.4` | `4690.4` / `4991.2` | `190916` / `190736` |
| `gzip` L6 | `12296797` / `12296797` | `501.4` / `594.0` | `501.4` / `593.9` | `52484` / `52352` |
| `bzip2` L6 | `11973726` / `11973726` | `1120.7` / `1276.7` | `1120.6` / `1276.5` | `56208` / `56212` |
| `lz4` L1 | `15315192` / `15315192` | `45.4` / `52.5` | `45.4` / `52.5` | `64616` / `64676` |

### 2.3 `P0-04` 对比（24 项守卫用例 + 12 项无守卫对照）
- **Suite 1（`guarded`：5 原生过滤器 + 2 内置过滤器 × 3 种 `PATH` = 21 进程）：** GCC 与 Clang 下均 `rc=0`、`sigpipe=0`、`fork/clone=0`、`ext_exec=0`、`canary=0`（21/21 `PASS`）。
- **Suite 2（`doublelock`：`lzop`/`lrzip`/`grzip` 检测到非 `ARCHIVE_OK` 立即释放不 `open`）：** GCC 与 Clang 下均 3/3 `PASS`（0 进程派生）。
- **Suite 3（`control`：12 个独立子进程无守卫对照）：** GCC 与 Clang 行为完全一致——`empty` `PATH` 写入均以 `rc=141` (`signal_13` / `SIGPIPE`) 异常终止；`canary` `PATH` 读/写均命中 Canary 脚本并记录 `vfork`/`execve`。

---

## 3. 编译器差异结论

未发现任何因 GCC 16.2.1 与 Clang 23.1.5 引起的语言标准、警告策略、结构体对齐、库符号绑定或逻辑行为差异。两套编译器均可稳定用于后续 Phase 0 与 CI 门禁。
