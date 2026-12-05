# 用户场景与验收故事（v1.0.1）

## UC-01：开发者在 C 程序中安全解压（`DECIDED`）
**作为** C/C++ 应用开发者，**我希望**传入归档路径、目标目录与安全/资源配额，**以便**嵌入安全解压能力。  
**验收：** 无需启动 CLI；使用 `arcx_path_view` 与 `struct_size` 配置；支持线程安全的外部取消信号；返回 `arcx_result_status`（含 `PARTIAL_SUCCESS`）与结构化结果；绝不泄露 `libarchive` 类型。

## UC-02：用户自动压缩项目目录（`DECIDED`）
```bash
arcx compress ./my-project -o my-project.tar.zst --profile balanced
# 或先预览由策略规则推导出容器与输出建议
arcx explain ./my-project --profile balanced
```
**验收：** 采用物理遍历不跟随目录外符号链接；基于设备号/inode 排除输出文件自身；若扫描与写入期间某文件被截断，立即中止防生成静默坏包；由确定性规则树选出方案并打印命中规则与警告。

## UC-03：显式冲突校验与裸流分离（`DECIDED`）
```bash
arcx compress ./reports -o reports.zip --format tar+zstd   # 必须报参数冲突 (exit 2)
arcx compress ./dir --stream -o out.zst                    # 多文件/目录禁用裸流 (exit 2)
arcx compress ./single.log --stream --stdout --format zstd > single.log.zst
```
**验收：** 不静默猜测冲突参数；清晰区分裸压缩流（`--stream`）与流式 I/O 端点（`--stdin`/`--stdout`）。

## UC-04：解压不可信归档到新建 vs 已有目录（`DECIDED`）
```bash
arcx extract suspicious.zip -C ./new-dir
arcx extract patch.tar.zst -C ./existing-dir --overwrite never
```
**验收：**
- 对新建目录走 Mode A：先写同挂载点 Staging 并校验全部条目，完成后原子切换；任何失败全清 Staging，目标不出现。
- 对已有非空目录走 Mode B：先写 Staging，再做整包碰撞预检（若任意冲突直接中止且原目录零改动），通过后文件级安全 `renameat` 合并；途中出错诚实报告 `PARTIAL_SUCCESS`（退出码 `12`）与明细，不伪称整包原子。
- 拦截 `../`、盘符/UNC、目标目录内预存符号链接、NFC/NFD 与大小写碰撞、10TB 稀疏炸弹与超大 PAX 头。

## UC-05：流式管道检查与处理（`DECIDED`）
```bash
cat data.tar.zst | arcx list --stdin --json
cat data.tar.zst | arcx extract --stdin -C ./out
```
**验收：** 采用 Mode S2 单遍流式读取，不将整个 `stdin` 落盘缓冲；若流式传入不支持流式读的格式，立即以 `UNSUPPORTED_FORMAT` 报错提示。

## UC-06：诊断当前主机与四层能力报告（`PLANNED`）
```bash
arcx doctor --json
arcx formats --capabilities --json
arcx backends --verbose
```
**验收：** 展示每个 `(format, filter, operation)` 的状态（含 `LIMITED`/`UNKNOWN`）、探测来源（编译期/运行期/版本映射/微型探针）与可信度，并报告任何孤儿 `.arcx-stage-*` 残留目录（绝不盲目自动删除）。

## UC-07：加密归档与策略不可满足处理（`DECIDED`）
- 遇到头部加密 7z 且无密码时返回 `AUTH_REQUIRED`（退出码 `13`）而非误报损坏（`TO_VALIDATE`）；
- 用户请求 `--encrypt --profile fast` 但当前构建无安全加密写能力时，直接报错说明缺失原因，绝不降级成未加密或弱 ZipCrypto。

## UC-08：操作取消与边界说明（`DECIDED`）
外部线程调用 `arcx_context_request_cancel()` 或超过 `max_elapsed_ms` 后，引擎在下一 I/O 回调或检查点中断操作、清理临时 Staging 并返回 `CANCELLED`（退出码 `11`）；若处于 Mode B 合并阶段后半段已落地部分文件，按实际状态准确报告与清理。

## UC-09：脚本消费 JSON 输出（`DECIDED`）
`--json` 仅向 `stdout` 输出单根合法 JSON（带 `schema_version`、`status`、`exit_code`、`warnings`、`errors`），非 UTF-8 路径提供 `display_utf8` + `raw_hex` 供无损还原；所有进度和人类日志仅写 `stderr`。
