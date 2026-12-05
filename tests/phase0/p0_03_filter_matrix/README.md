# P0-03：`libarchive 3.8.11` 过滤器、多线程与内存限制验证结果

## 测试内容
- 构建工具：`CMake 4.5.1 + Ninja 1.13.2 + GCC 16.2.1`（`-std=c11 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror`）
- 源码与脚本：[`CMakeLists.txt`](CMakeLists.txt)、[`src/main.c`](src/main.c)、[`run.sh`](run.sh)
- 原始日志：[`../reports/p0_03_filter_matrix.log`](../reports/p0_03_filter_matrix.log)
- 测试对象：`gzip`、`zstd`、`xz`、`bzip2`、`lz4`（结合 `pax_restricted` 容器；每个线程配置使用独立进程跑 `32 MiB` 样本以隔离测量 `ru_maxrss`）。

## 1. 选项与参数能力实测

| 过滤器 | `compression-level` (写入) | `threads` (写入) | 写入 `memlimit` / `windowLog` | 解压 `archive_read_set_filter_option` | 非法参数返回值 |
|---|---|---|---|---|---|
| `gzip` | `SUPPORTED` (`6` -> `ARCHIVE_OK`) | `UNSUPPORTED` (`Undefined option`) | `UNSUPPORTED` | `UNSUPPORTED` (`Unknown module name: 'gzip'`) | `ARCHIVE_FAILED` |
| `zstd` | `SUPPORTED` (`6` -> `ARCHIVE_OK`) | **`SUPPORTED`** (`1`/`4`/`0` -> `ARCHIVE_OK`) | `UNSUPPORTED` (`Undefined option`) | **`UNSUPPORTED`** (`Unknown module name: 'zstd'`) | `ARCHIVE_FAILED` |
| `xz` | `SUPPORTED` (`6` -> `ARCHIVE_OK`) | **`SUPPORTED`** (`1`/`4`/`0` -> `ARCHIVE_OK`) | `UNSUPPORTED` (`Undefined option`) | **`UNSUPPORTED`** (`Unknown module name: 'xz'`) | `ARCHIVE_FAILED` |
| `bzip2` | `SUPPORTED` (`6` -> `ARCHIVE_OK`) | `UNSUPPORTED` (`Undefined option`) | `UNSUPPORTED` | `UNSUPPORTED` (`Unknown module name: 'bzip2'`) | `ARCHIVE_FAILED` |
| `lz4` | `SUPPORTED` (`1` -> `ARCHIVE_OK`) | `UNSUPPORTED` (`Undefined option`) | `UNSUPPORTED` | `UNSUPPORTED` (`Unknown module name: 'lz4'`) | `ARCHIVE_FAILED` |

## 2. 重大安全发现：解压侧内存限制实测失效（`libarchive 3.8.11`）
- 创建 `XZ level=9`（默认约 64 MiB 字典）4 MiB 归档样本后，分别尝试 `archive_read_set_filter_option(ar, "xz", "memlimit", "1048576")`（1 MiB）、`"8388608"`、`"0"` 等，**全部在 `set_opt` 阶段返回 `ARCHIVE_FAILED (Unknown module name: 'xz')`**，且随后仍正常解压出了全部 `4194304` 字节！
- 对 `zstd` 测试 `memlimit`/`windowLog`/`max-window-size` 同样返回 `ARCHIVE_FAILED (Unknown module name: 'zstd')`。
- **架构影响：** **不能指望 `libarchive` 的 `archive_read_set_filter_option` 限制底层 `liblzma`/`libzstd` 解压内存（`max_codec_memory_bytes` 在当前 `libarchive` 后端不可执行，必须标记为 `UNSUPPORTED` / 需评估自定义解码适配器或 `RLIMIT`）。**

## 3. 多线程压缩性能与内存实测（32 MiB 半可压缩样本，独立进程测量）

| 过滤器 | 线程数 | 级别 | 墙钟耗时 (ms) | CPU 耗时 (ms) | 输出大小 (bytes) | 峰值 RSS (KiB) |
|---|---:|---:|---:|---:|---:|---:|
| `zstd` | `1` | `6` | `403.8` | `443.3` | `11,370,625` | `92,784` |
| `zstd` | `2` | `6` | `220.3` | `462.5` | `11,370,625` | `98,208` |
| `zstd` | `4` | `6` | `167.6` | `584.5` | `11,370,625` | `106,264` |
| `xz` | `1` | `3` | `6,804.2` | `6,800.0` | `11,976,064` | `83,200` |
| `xz` | `2` | `3` | `3,272.2` | `5,727.8` | `11,954,480` | `151,124` |
| `xz` | `4` | `3` | `1,810.8` | `4,690.4` | `11,954,480` | `190,916` |
| `gzip` | `-` | `6` | `501.4` | `501.4` | `12,296,797` | `52,484` |
| `bzip2` | `-` | `6` | `1,120.7` | `1,120.6` | `11,973,726` | `56,208` |
| `lz4` | `-` | `1` | `45.4` | `45.4` | `15,315,192` | `64,616` |

- `zstd` 与 `xz` 均实证支持真正的多线程加速（`zstd` 4 线程加速约 `2.41x`，RSS 增加约 `13 MiB`；`xz` 4 线程加速约 `3.76x`，但峰值 RSS 从 `83 MiB` 飙升至 `191 MiB`，印证了 `RESOURCE_AND_CONCURRENCY.md` 中多线程内存乘数预算的必要性）。

## 状态：`PASS`（已取得全部实测数据，同时暴露出“解压侧过滤器内存限额不可通过 `libarchive` option 下发”的关键架构缺陷）
