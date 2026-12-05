# 公共 C API 设计（v1.0.5）

**当前状态：** `TO_VALIDATE`（`ARCX_API_FROZEN == 0`，**未冻结**）。`P1-01A`（`export.h`、`version.h`）已完成验收；`P1-02A` 草案头文件（`arcx.h`、`types.h`、`error.h`、`context.h`，严格 Opaque + `ARCX_API` + `extern "C"` + `struct_size`/`version`）已在 `fc6be22` 通过本地四工具链与 GitHub Actions Run [`47488443231`](https://github.com/xiaokanchengyang/arcx-/actions/runs/47488443231)（CI Windows Clang 为 `22.1.8`，本地 Windows Clang 为 `23.1.4`）。`P1-02A-R1` 已强化时钟失败保护、`flags`/`reserved0` 严格为零、`max_threads == 0` 归一化为 `1` 与 `arcx_context_get_limits()` 输出尺寸/版本契约，本地 Linux（`GCC`/`Clang`）与本地 Windows 11（`MSVC 19.52`/`Clang 23.1.4`）`C11`/`C++17` 消费者全量 **`PASS`**，云端 `R1` 重跑 **`PENDING_RE_RUN`**，macOS `.dylib`/`APFS` **`DEFERRED`**。在 `1.0` 发布（Phase 6）前**不冻结最终公共 C API / ABI**。

## 1. 设计目标与边界（`DECIDED`）

- **C11 ABI：** 头文件兼容 C11 与 C++（`extern "C"`），不包含 `libarchive`、`zstd`、`zlib` 或任何 OS 私有句柄（`HANDLE`、`FILE *`、`int fd` 不得作为公共核心必选字段，仅可通过受控可选辅助层隔离）。
- **全面 Opaque：** `arcx_context`、`arcx_plan`、`arcx_operation_result`、`arcx_error`、`arcx_entry` 均为不透明指针，内存完全由库管理并经专属 `*_free()` / `*_destroy()` 释放。
- **可扩展结构体：** 公共配置输入结构体必须首置 `uint32_t struct_size` 与 `uint32_t version`（并约定清零初始化 `= {0}` 语义）。
- **明确内存与生命周期：** 调用方不得对 ARCX 返回对象调用 `free()`；回调期间借用的指针仅在回调内有效。

## 2. 头文件分组（`P1-01A` / `P1-02A` 已实现基础草案，其余 `PLANNED`）

```text
include/arcx/export.h      # [P1-01A] ARCX_API / ARCX_CALL 导出宏
include/arcx/version.h     # [P1-01A] 语义版本与 ARCX_API_FROZEN == 0 查询
include/arcx/arcx.h        # [P1-02A] 统一总入口（含 export/version/types/error/context）
include/arcx/types.h       # [P1-02A] 状态码、错误类别、OS 错误域、arcx_resource_limits（arcx_path_view 留待 P1-02B）
include/arcx/error.h       # [P1-02A] 不透明 arcx_error 生命周期、因果链与查询接口
include/arcx/context.h     # [P1-02A] arcx_global_init、arcx_context 生命周期、检查点与跨线程取消
include/arcx/capability.h  # [PLANNED P1-03] 后端/格式/操作/可信度能力查询
include/arcx/policy.h      # [PLANNED P1-03+] 策略计划与解释
include/arcx/archive.h     # [PLANNED 0.2+] detect / list / test / compress / extract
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
    uint64_t max_output_buffer_bytes;
    uint32_t max_path_length;
    uint32_t max_directory_depth;
    uint32_t max_compression_ratio;
    uint32_t max_threads;
    uint64_t max_elapsed_ms;
} arcx_resource_limits;

/* 跨线程安全的外部取消触发接口（非异步信号安全；信号处理程序仅可写 sig_atomic_t 后由线程转发） */
ARCX_API void ARCX_CALL arcx_context_request_cancel(arcx_context *context);
```

## 6. 线程与取消语义边界（`DECIDED` / `P1-02A` 已落地）

- 同一 `arcx_context` 不可多线程并发使用，回调亦严禁重入同一 `context`，**唯一例外**是 `arcx_context_request_cancel(ctx)` 支持从另一线程安全地向**存活中的** `ctx` 发出原子释放（`release`）取消信号（工作线程以 `acquire` 在安全检查点读取）；调用方须在 `arcx_context_destroy(ctx)` 前停止并同步所有取消线程。`arcx_context_request_cancel()` **不是**异步信号安全（async-signal-safe）接口。
- 取消检查仅在安全检查点与自定义 I/O 回调边界生效，**不保证能抢占阻塞在第三方压缩库内部纯 CPU 运算中的单次调用**（见 [`RESOURCE_AND_CONCURRENCY.md`](../03-security/RESOURCE_AND_CONCURRENCY.md)）。
- **多 Context 并发边界（`v1.0.5` 与 `OPEN-02` 对齐）：** 鉴于 `P0-07` (`PARTIAL`) 实测 `libarchive 3.8.11` ZIP 时间转换在未插桩 `libc` 引发 TSan 竞态告警，**`0.1` 明确不支持多个 `arcx_context` 并发执行 ZIP 头部操作**（且不得以 `tzset()` 预热宣称消除竞态）；`0.2+` 开放并发 ZIP 支持须先经 `Backend Manager` `arcx_zip_tz_mutex` 加锁并在零 suppression 下通过双 TSan `exit=0` 验证（`TO_VALIDATE`，见 [`RESOURCE_AND_CONCURRENCY.md`](../03-security/RESOURCE_AND_CONCURRENCY.md) §3.1）。
