# P0-01：Arch Linux 构建环境验证

## 测试内容
- 最小 CMake C11 工程（[`CMakeLists.txt`](CMakeLists.txt) + [`src/main.c`](src/main.c)），验证 `-std=c11`（无扩展）、严格编译警告（`-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror`）、`CMake + Ninja` 构建以及 `libarchive 3.8.11` 链接与运行期子库版本探测。
- 只读环境检测脚本：[`check_env.sh`](check_env.sh)
- CMake + Ninja（GCC 与 Clang 双编译器）构建运行脚本：[`build_and_run.sh`](build_and_run.sh)

## 实际检查与日志
- 环境检查日志：[`../reports/p0_01_env_check.log`](../reports/p0_01_env_check.log)
- GCC 构建与运行日志：[`../reports/p0_01_build_gcc.log`](../reports/p0_01_build_gcc.log)
- Clang 构建与运行日志：[`../reports/p0_01_build_clang.log`](../reports/p0_01_build_clang.log)

## 当前状态：`PASS`
- **构建工具：** `cmake 4.5.1`、`ninja 1.13.2`、`pkg-config 3.0.11`
- **双编译器验证：** `gcc 16.2.1` 与 `clang 23.1.5` 均 0 警告完成 CMake + Ninja 构建，编译期宏 `__STDC_VERSION__ = 201112L`。
- **库链接与运行探测：** 头文件版本与运行时版本均为 `libarchive 3.8.11 (3008011)`；已链接 `zlib/1.4`、`liblzma/5.8.4`、`bz2lib/1.0.8`、`liblz4/1.11.1`、`libzstd/1.6.0`、`libxml2/2.15.4`、`openssl/4.1.0`、`libb2/bundled`、`libacl/2.4.0`；`liblzo2` 未链接（`(none/not linked)`）。
- **辅助观察：** `compiler-rt 23.1.5-1`、`llvm 23.1.5-1`、`clang-tidy`、`strace 7.3`、`gdb 18.1` 已就位。
