# JSON 输出规范（v1.0.1）

**状态：** `PLANNED`（Schema 轮廓已确定；细节字段在 Phase 1 `0.1` 启动时随公共接口落地并受 schema 测试保护）。

## 1. 序列化实现原则（`DECIDED`）

- **零第三方依赖实现：** 在 `libarcx` / `arcx` 内实现一个专用的**流式严格转义 JSON Writer**（仅负责结构化写出，不需通用 JSON 解析器）。避免为打印命令结果引入外部 JSON 库带来的许可证与包体积负担。
- **严格 UTF-8 与控制字符转义：** 所有字符串输出前必须验证合法 UTF-8，按 RFC 8259 转义 `"`、`\` 与控制字符 `U+0000`–`U+001F`（`\u00XX`）。
- **流隔离：** 启用 `--json` 时，仅允许向 `stdout` 输出**单个合法 JSON 对象**；所有实时进度条、调试日志和人类提示只能输出到 `stderr` 或静默。

---

## 2. 顶层统一信封（Top-Level Envelope，`DECIDED`）

所有支持 `--json` 的命令统一输出以下顶层结构：

```json
{
  "schema_version": 1,
  "arcx_version": "0.1.0-dev",
  "command": "extract",
  "status": "PARTIAL_SUCCESS",
  "exit_code": 12,
  "data": { },
  "warnings": [
    {
      "code": "WARN_FILE_SKIPPED",
      "message": "Skipped FIFO special file",
      "path": {
        "display_utf8": "pipe0",
        "encoding": "UTF8",
        "raw_hex": null
      }
    }
  ],
  "errors": [
    {
      "category": "SECURITY_REJECTED",
      "code": "ERR_PATH_TRAVERSAL",
      "message": "Rejected entry escaping destination root",
      "stage": "EXTRACTING_TO_STAGE",
      "backend_id": "libarchive",
      "format_id": "zip",
      "os_code": 0,
      "path": {
        "display_utf8": "../../evil.txt",
        "encoding": "UTF8",
        "raw_hex": null
      }
    }
  ]
}
```

### 关键枚举与规则
- **`status` 枚举：** `"OK"` | `"PARTIAL_SUCCESS"` | `"CANCELLED"` | `"ERROR"`（新增值允许消费端按未知值兼容）。
- **`schema_version`：** 整数主版本（向后兼容新增字段时不递增；破坏性删除或修改类型时递增）。

---

## 3. 路径对象在 JSON 中的表达（`DECIDED`）

对齐 [`UNICODE_AND_PATHS.md`](../03-security/UNICODE_AND_PATHS.md) 的 `arcx_path` 模型，JSON 中任何涉及归档条目路径或宿主路径的字段使用统一 `JsonPath` 结构：

```json
{
  "display_utf8": "dir/file\\xFFname.txt",
  "encoding": "RAW_POSIX",
  "raw_hex": "6469722f66696c65ff6e616d652e747874"
}
```
- 当 `encoding == "UTF8"` 时，`raw_hex` 可省略或为 `null`，以减少常规场景体积；
- 当存在非 UTF-8 原始字节（`encoding == "RAW_POSIX"`）时，**必须同时提供** `display_utf8`（安全转义供人阅读）与 `raw_hex`（或 base64，选定 hex 避免边界字符问题）供机器脚本无损还原原始字节，绝不静默丢弃字节信息。

---

## 4. 各命令 `data` 核心字段规划（`PLANNED`）

1. **`compress` / `extract`：**
   - `operation_mode` (`"S1_STAGED"` | `"S2_STREAM"`), `commit_mode` (`"MODE_A_ATOMIC_DIR"` | `"MODE_B_SAFE_MERGE"` | `"N/A"`)
   - `output_path` / `dest_root`, `staging_residual_path` (仅清理失败或异常中断留存时非空)
   - `summary`: `entries_total`, `entries_succeeded`, `entries_failed`, `entries_skipped`, `bytes_written`, `elapsed_ms`
   - `committed_items` / `failed_items` / `skipped_items`（`extract` 发生 `PARTIAL_SUCCESS` 或显式请求明细时完整列出）
2. **`list`：**
   - `detected_format`, `detected_filter`, `is_encrypted_header`
   - `entries`: 数组，含 `path` (`JsonPath`), `entry_type` (`"file"`|`"dir"`|`"symlink"`|`"hardlink"`|`"special"`), `size_bytes` (可空), `is_encrypted`, `link_target` (`JsonPath` 或 null)
3. **`test` / `detect`：**
   - `test`: `verified_entries`, `verified_bytes`, `integrity_ok`
   - `detect`: `candidates`（含魔数/白名单探测器名称、容器、过滤器、是否需要密码、置信度）
4. **`formats` / `backends` / `doctor`：**
   - 完整反映 [`CAPABILITY_MODEL.md`](../02-engine/CAPABILITY_MODEL.md) 的三元组、四层探测 `source`、`confidence`、`state` 与构建配置/孤儿 staging 检查结果。
5. **`explain`：**
   - 完整输出 `DecisionPlan`：`selected`（容器/过滤器/级别/有效线程数/估算算法内存）、`rule_path`、`rejected_candidates`（及淘汰理由）、`assumptions`。
