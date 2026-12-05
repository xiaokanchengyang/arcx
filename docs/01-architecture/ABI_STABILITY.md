# ABI 稳定性策略（v1.0.1）

**当前状态：** `DECIDED` 策略框架（**Phase 0 门禁通过前不冻结具体 1.0 ABI**）。构建导出宏、符号版本脚本与包导出细则见 [`BUILD_AND_ABI_EXPORTS.md`](BUILD_AND_ABI_EXPORTS.md)。

## 1. 版本方案（`DECIDED`）

采用语义版本号（`MAJOR.MINOR.PATCH`），但在 `1.0.0` 正式发布前（`0.x` 阶段）允许在次版本间做有记录的调整；一旦进入 `1.0` 稳定期：
- **Patch：** 不改变公共 ABI 与结构体布局的缺陷修复。
- **Minor：** 仅向后兼容地新增导出函数、追加枚举末尾值或通过 `struct_size` 兼容扩展配置结构。
- **Major：** 允许移除符号或修改既有布局，必须递增 `SOVERSION` 并附带迁移指南。

## 2. ABI 设计铁律（`DECIDED`）

1. **核心对象全 Opaque：** 调用方仅持有指针，绝不直接 `sizeof()` 或访问内部成员。
2. **版本化选项结构：** 所有调用方栈上分配的选项结构首两个字段固定为 `uint32_t struct_size` 与 `uint32_t version`；库内部通过 `struct_size` 安全读取调用方编译期版本支持的字段并零填充缺失尾部字段。
3. **未知枚举安全处理：** 新增枚举值时，文档明确要求调用方使用 `default:` 处理未知值；JSON schema 与能力查询同样支持向后兼容字段扩展。
4. **平台与第三方类型零泄漏：** 公共头文件严禁包含 `<archive.h>`、`<zlib.h>`、`<zstd.h>`、`<windows.h>` 或导出 `FILE *` / `stat` 等易随 libc/编译器选项改变布局的类型。
5. **所有权成对匹配：** 所有 ARCX 分配返回的对象必须且只能通过对应 `arcx_*_free()` / `arcx_*_destroy()` 销毁。
6. **默认隐藏内部符号：** 通过编译器可见性与版本脚本仅导出 `ARCX_API` 标记的公共符号。

## 3. 发布检查门槛（`PLANNED`）

- **Linux：** 检查动态符号表、`.map` 版本脚本匹配与 `abidiff` 检查。
- **Windows：** 检查 DLL 导出表（`dumpbin /EXPORTS`）、`__cdecl` 调用约定一致性和 import library。
- **macOS：** 检查 dylib 导出表与 `@rpath` / `install_name`。
- **Consumer Tests：** CI 必须用独立的 C11 与 C++17 consumer 工程编译链接动态库与静态库目标（验证基础原型 `P0-11` 在 Phase 0 跑通）。
