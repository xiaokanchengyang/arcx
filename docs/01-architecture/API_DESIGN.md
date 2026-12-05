# 公共 C API 设计（v1.0.1）

**当前状态：** `TO_VALIDATE`（概念接口与契约基线）。**在 `docs/05-quality/PHASE0_VALIDATION.md` 全部前置门禁通过并完成 `P0-11` 原型前，不得冻结最终公共 C API 或发布 1.0 ABI。**

## 1. 设计目标与边界（`DECIDED`）

- **C11 ABI：** 头文件兼容 C11 与 C++（`extern "C"`），不包含 `libarchive`、`zstd`、`zlib` 或任何 OS 私有句柄（`HANDLE`、`FILE *`、`int fd` 不得作为公共核心必选字段，仅可通过受控可选辅助层隔离）。
- **全面 Opaque：** `arcx_context`、`arcx_plan`、`arcx_operation_result`、`arcx_error`、`arcx_entry` 均为不透明指针，内存完全由库管理并经专属 `*_free()` / `*_destroy()` 释放。
- **可扩展结构体：** 公共配置输入结构体必须首置 `uint32_t struct_size` 与 `uint32_t version`（并约定清零初始化 `= {0}` 语义）。
- **明确内存与生命周期：** 调用方不得对 ARCX 返回对象调用 `free()`；回调期间借用的指针仅在回调内有效。

## 2. 头文件分组（`PLANNED`）

```text
include/arcx/export.h      # ARCX_API 导出宏（见 BUILD_AND_ABI_EXPORTS.md）
include/arcx/arcx.h        # 统一总入口、版本查询、状态码
include/arcx/types.h       # arcx_path_view、格式/过滤器枚举、资源限制结构
include/arcx/error.h       # 结构化错误、错误类别与恢复性
include/arcx/context.h     # arcx_context 生命周期、取消控制、回调注册
include/arcx/capability.h  # 后端/格式/操作/可信度能力查询
include/arcx/policy.h      # 策略计划与解释
include/arcx/archive.h     # detect / list / test / compress / extract
```

## 3. 操作模型：`Plan -> Execute` 与直调接口边界（`DECIDED`）

为解决 v1.0.0 中“是否所有操作都走两段式 `plan -> execute`”的模糊问题，明确如下区分：

1. **两段式规划执行（`compress` / `extract` / `explain`）：**  
   支持 `arcx_plan_compress()` / `arcx_plan_extract()` 生成只读只决策的 `arcx_plan`（可在执行前查看选择的格式、后端、限制、警告或做 `--dry-run`），再交由 `arcx_execute_plan()` 执行。同时也允许提供便捷单步包装函数（内部先 plan 再 execute）。
2. **直调型只读/诊断接口（`detect` / `list` / `test` / `doctor` / `query_capabilities`）：**  
   不需要强制预先生成 `arcx_plan`，直接通过 `arcx_context` 发起操作并返回结果或迭代器，减少无意义的样板代码（尤其适配流式 `--stdin` `list`/`test`）。

## 4. 错误与 `PARTIAL_SUCCESS` / Warnings 归属契约（`DECIDED`）

消除 v1.0.0 中 `out_error` 与 `warnings` 边界不清的问题：

- **返回值区分“结果状态”与“错误类别”：**
  - 函数返回 `arcx_result_status`（主状态）：
    - `ARCX_STATUS_OK = 0`（完全成功，可能有警告）
    - `ARCX_STATUS_PARTIAL_SUCCESS = 1`（部分成功：至少部分产物已生效/成功，但存在失败或被拒条目）
    - `ARCX_STATUS_CANCELLED = 2`（已取消）
    - `ARCX_STATUS_ERROR = 3`（整体失败）
- **警告归属：** 操作成功（`ARCX_STATUS_OK`）或部分成功（`ARCX_STATUS_PARTIAL_SUCCESS`）时产生的所有非致命警告（如“跳过 FIFO”、“采用文件级合并”），统一存放在 **`arcx_operation_result` 的 warnings 列表中**，此时顶层 `out_error` 为 `NULL`（除非整体失败 `ARCX_STATUS_ERROR` 或需要顶层摘要错误）。
- **部分成功明细：** 在 `ARCX_STATUS_PARTIAL_SUCCESS` 时，`arcx_operation_result` 必须可供查询：
  - 成功/已提交条目数及清单；
  - 失败条目数及每条对应的 `arcx_error_category` / `arcx_path_view` / 原因；
  - 安全跳过条目数及原因；
  - 残留 staging 路径（如有）。

## 5. 统一路径与回调接口草案（`TO_VALIDATE`）

> 以下仅为设计形态草案，非冻结声明：

```c
/* 路径视图见 UNICODE_AND_PATHS.md */
typedef struct arcx_path_view arcx_path_view;

typedef enum arcx_result_status {
    ARCX_STATUS_OK = 0,
    ARCX_STATUS_PARTIAL_SUCCESS = 1,
    ARCX_STATUS_CANCELLED = 2,
    ARCX_STATUS_ERROR = 3
} arcx_result_status;

typedef struct arcx_resource_limits {
    uint32_t struct_size;
    uint32_t version;
    uint64_t max_entries;
    uint64_t max_file_size_bytes;
    uint64_t max_total_size_bytes;
    uint64_t max_sparse_logical_bytes;
    uint64_t max_metadata_bytes;
    uint64_t max_codec_memory_bytes;
    uint32_t max_path_length;
    uint32_t max_directory_depth;
    uint32_t max_compression_ratio;
    uint64_t max_elapsed_ms;
    uint32_t max_threads;
} arcx_resource_limits;

/* 线程安全的外部取消触发接口（可用于另一线程或信号安全标志触发） */
ARCX_API void arcx_context_request_cancel(arcx_context *context);
```

## 6. 线程与取消语义边界（`DECIDED`）

- 同一 `arcx_context` 不可多线程并发使用，**唯一例外**是 `arcx_context_request_cancel(ctx)` 必须支持从另一线程安全地向正在运行的 `ctx` 发出原子取消信号。
- 取消检查仅在安全检查点与自定义 I/O 回调边界生效，**不保证能抢占阻塞在第三方压缩库内部纯 CPU 运算中的单次调用**（见 [`RESOURCE_AND_CONCURRENCY.md`](../03-security/RESOURCE_AND_CONCURRENCY.md)）。
- 不同 `arcx_context` 在不同线程并行执行的可行性取决于 `P0-07` 对 `libarchive` 与依赖库线程安全性的实测验证（`TO_VALIDATE`）。
