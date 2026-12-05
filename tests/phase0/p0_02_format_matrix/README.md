# P0-02：`libarchive 3.8.11` 核心格式能力验证结果

## 测试内容
- 构建工具：`CMake 4.5.1 + Ninja 1.13.2 + GCC 16.2.1`（`-std=c11 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror`）
- 源码与脚本：[`CMakeLists.txt`](CMakeLists.txt)、[`src/main.c`](src/main.c)、[`run.sh`](run.sh)
- 原始日志：[`../reports/p0_02_format_matrix.log`](../reports/p0_02_format_matrix.log)
- 测试样本：多文件、0 字节空文件、`271` 字节深层长路径、二进制与文本内容逐字节校验；明确禁止 `archive_read_support_format_all()`。

## 实测能力矩阵（基于 `libarchive 3.8.11-2`）

| 格式 | `read` (seek) | `stream_read` (非 seek) | `write` (seek) | `stream_write` (非 seek) | L4 探针耗时 | 真实限制与外部交叉校验结论 |
|---|---|---|---|---|---|---|
| `tar_ustar` | `SUPPORTED` | `SUPPORTED` | `LIMITED` | `LIMITED` | `0.027 ms` | 271 字节长路径 `write_header` 报 `ARCHIVE_FAILED`；`tar -tf` 仅见前 4 条短路径；不宜作通用默认写入容器 |
| `tar_gnutar` | `SUPPORTED` | `SUPPORTED` | `SUPPORTED` | `SUPPORTED` | `0.003 ms` | 5 项全通过；`tar -tf` 与反向读取全通过 |
| `pax_restricted` | `SUPPORTED` | `SUPPORTED` | `SUPPORTED` | `SUPPORTED` | `0.004 ms` | 5 项全通过（含 271B 长路径与空文件）；`tar -tf` 全通过 |
| `pax` | `SUPPORTED` | `SUPPORTED` | `SUPPORTED` | `SUPPORTED` | `0.008 ms` | 5 项全通过；`tar -tf` 全通过 |
| `zip_deflate` | `SUPPORTED` | `LIMITED` | `SUPPORTED` | `SUPPORTED` | `0.011 ms` | `zip_streamable` 在流式读取使用 Data Descriptor 的 ZIP 时 `archive_entry_size_is_set()==0`（`size` 未知直到读完实体），不可依赖头声明大小做事前配额拒绝；`unzip -t`、`7z t` 与反向 `zip` 读取全通过 |
| `zip_store` | `SUPPORTED` | `LIMITED` | `SUPPORTED` | `SUPPORTED` | `0.008 ms` | 同 `zip_deflate`；`unzip -t`、`7z t` 全通过 |
| `zip_zstd` | `SUPPORTED` | `LIMITED` | `SUPPORTED` | `SUPPORTED` | `31.182 ms` | `libarchive` 内部自写自读与 `7z t` (26.06) 通过，但 **Info-ZIP `unzip 6.00` 拒绝（`need PK compat. v6.3`）**；且 L4 探针耗时明显偏高（~31–44ms），严禁纳入 `portable` 默认选型 |
| `7zip` | `SUPPORTED` | **`UNSUPPORTED`** | `SUPPORTED` | `SUPPORTED` | `1.430 ms` | 非 seek 读取报 `ARCHIVE_FATAL (errno=-1, msg="Seek error")`，`stream_read` 不可用；seek 读/写及 `7z t` 交叉验证通过 |

## 状态：`PASS`（全项已取得可复现真实构建与运行证据）
