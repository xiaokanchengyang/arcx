# ARCX `P1-03-02` 独立审查前收口与正式 API 批准申请包

- **当前阶段与状态：** **`READY_FOR_INDEPENDENT_REVIEW`**（**`API APPROVAL = PENDING_APPROVAL`**）
- **仓库与分支：** `https://github.com/xiaokanchengyang/arcx` · 当前审查分支 **`phase1-p1-03-02-prerequisites`**（切自 `phase1-p1-02b-path-engine` 基线 `8c31ba0f149af95a0e9c70a95876fb1e12f4f240`）
- **前序已验收工程基线（严格保持未改动、未重构）：**
  - `P1-01A` (`858f6921` · Run `47485478667`)：`PASS`（CMake/Ninja/静态+动态库/CLI 骨架与 `4` 符号初始白名单）
  - `P1-02A` / `P1-02A-R1` (`5acca86` · Run `47509815775`)：`PASS`（`arcx_context`、`arcx_error`、跨线程取消与 `platform/` 原语，`30` 符号白名单）
  - `P1-02B` / `P1-02B-R2` (`f87a0c4` · Run [`48932776888`](https://github.com/xiaokanchengyang/arcx/actions/runs/48932776888) / [`48933248657`](https://github.com/xiaokanchengyang/arcx/actions/runs/48933248657))：`ACCEPTED / PASS`（`utf8proc 2.12.0` + 13 步 Path Engine，4 平台全绿 + ASan/UBSan + 零 suppression TSan + LibFuzzer）
  - `P1-03-01` / `R4-C3-F2`（R3 `6335db8` Run [`49280825916`](https://github.com/xiaokanchengyang/arcx/actions/runs/49280825916) & R4 `433459f` Run [`49726913464`](https://github.com/xiaokanchengyang/arcx/actions/runs/49726913464) `8/8 PASS`）：`ACCEPTED / PASS`（`libarchive 3.8.11` 与 5 个压缩依赖离线静态集成、官方 `LLVM 23.1.7` 统一关闭 `OPEN-CI-01`、依赖隔离关闭 `OPEN-P103-01`）
  - `P1-05`（最终源码 `c5e8cb7` Run [`49996390293`](https://github.com/xiaokanchengyang/arcx/actions/runs/49996390293) & 收口 `660a7bd` Run [`49998876647`](https://github.com/xiaokanchengyang/arcx/actions/runs/49998876647) `8/8 PASS`）：`ACCEPTED / PASS`（零第三方依赖流式严格 RFC 8259 JSON Writer）
  - `P1-03-02` 设计收敛基线：`a832494`（Run [`50194513357`](https://github.com/xiaokanchengyang/arcx/actions/runs/50194513357) `8/8 PASS`）-> `f94177d4fd4880aac00495c51d7dfea99bd228da`（Run [`50206968201`](https://github.com/xiaokanchengyang/arcx/actions/runs/50206968201) `8/8 PASS`）
- **不可越界门禁核验（本包提交时刻实测一致）：**
  - `ARCX_API_FROZEN == 0`（[`include/arcx/version.h`](include/arcx/version.h#L26)）
  - 精确导出符号：**`30/30`**（[`src/libarcx/libarcx.map`](src/libarcx/libarcx.map) 与 Windows PE 白名单未修改）
  - 未创建 `include/arcx/capability.h`、`src/libarcx/backend/` 与 `src/libarcx/capability/`；未启动 `P1-04` CLI 或 `0.2+` 归档读写/压缩解压/写盘

---

## 产物 1：`D-BM-21` 最终设计审查报告（TASK-01 逐项核对）

经逐文件核查 [`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md)、[`P1_03_BACKEND_MANAGER_DESIGN.md`](P1_03_BACKEND_MANAGER_DESIGN.md)、[`BACKEND_MANAGER_ARCHITECTURE.md`](docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md)、[`ADR-0012-backend-manager.md`](docs/decisions/ADR-0012-backend-manager.md)、[`DECISION_LOG.md`](tests/phase1/p1_03_design/DECISION_LOG.md) 与 [`TEST_MATRIX.md`](tests/phase1/p1_03_design/TEST_MATRIX.md)，`D-BM-21` 七项核心架构不变量核对结论全部为 **一致 / 无矛盾（`VERIFIED_IN_DOCS`）**：

| 审查序号 | 核对要点 | 规范落点 | 一致性审查结论 |
|---:|---|---|---|
| **1** | **`FORCE_REPROBE` 的不可逆 `epoch` 提交点** | `API_APPROVAL.md` §1.2(2)(4) & 失败清理；`ADR-0012` 决策 C；`DECISION_LOG.md` `D-BM-21` | 入参校验或初始 `arcx_context_check_checkpoint()` 失败**绝不**递增 `probe_epoch`；通过初始检查点后在统一 `cache_mutex` 内单调唯一递增 `probe_epoch` 1 次即构成**不可逆提交点**，并发多次 `FORCE_REPROBE` 按序单增，递增后任何 OOM/取消/deadline 超时**严禁回滚 `probe_epoch`**。旧表述中引起“提交后还须 `probe_epoch` 零污染”歧义的文本已全库清除。 |
| **2** | **全局缓存失效与局部候选集探测边界** | `API_APPROVAL.md` §1.2(2)(4)；`BACKEND_MANAGER_ARCHITECTURE.md` §2.2；`TEST_MATRIX.md` `T-BM-12d-1` | `probe_epoch` 递增使**全局全部**格式/过滤器的旧代缓存整体失效（包含未被当前 Query 选中的候选项——旧缓存永不重激活，后续 `LAZY` 查询未选项必 cache miss），而本次 `FORCE_REPROBE` 实际执行的 L4 实探严格限于当前 Query 筛选出的候选子集，绝不主动探测未选项；既已交付的旧 `arcx_capability_report` 快照不受影响继续可读。 |
| **3** | **`in_flight` 使用 `(cache_key, epoch)` 的所有权规则** | `API_APPROVAL.md` §5；`BACKEND_MANAGER_ARCHITECTURE.md` §2.2 & §4.2；`DECISION_LOG.md` `COND-02` / `D-BM-21` | 所有 `in_flight` 槽位以 **`(cache_key, epoch)`** 唯一标识；新代（`epoch=2`）冷探针在 `FORCE_REPROBE` 后无需等待旧代完成即可建槽运行；旧代（`start_epoch = 1`）返回后发现 `start_epoch != current_epoch` 时**严禁写入新代缓存**，且**仅允许清理自身 `(cache_key, start_epoch)` 槽位与自身预留预算**并解锁后递增 `sf_budget_seq` 通知旧代等待者，绝不删改、覆盖新代同键槽位。 |
| **4** | **Query 报告原子性与单条固有能力缓存独立提交** | `API_APPROVAL.md` §1.2 失败清理；`ADR-0012` 决策 C；`BACKEND_MANAGER_ARCHITECTURE.md` §2.2；`TEST_MATRIX.md` `T-BM-14A/B/C` | **Query 报告原子性：** 任一 OOM/取消/deadline/内部错必返非 `OK`、`*out_report == NULL`（零半有效快照）、精准释放 Query 预算与自有 `in_flight` 槽位。**固有缓存独立提交：** 仅同时满足“探针自身完整成功、未取消、无资源错、`start_epoch == current_epoch`、指纹未变且 `(cache_key, epoch)` 槽位仍归己所有”的单个 L4 结果允许独立留存缓存（不因随后报告分配 OOM 推翻已证固有事实）；**明确六禁入：** 探针失败、被取消、`B1` 跳过、deadline/资源错中止、旧 `epoch`、指纹变化。 |
| **5** | **`SHALLOW` / `LAZY` / `FULL` / `FORCE_REPROBE` 四模式完整语义** | `API_APPROVAL.md` §1.2(2) & §2.4；`BACKEND_MANAGER_ARCHITECTURE.md` §2.2；`DECISION_LOG.md` `D-BM-20` / `D-BM-21` | `SHALLOW`（仅注册表+L1–L3，禁读/返热 L4 缓存，零历史依赖）；`LAZY`（按 `k_libarchive_candidates[]` 展开 5 元组，禁 wildcard 合成不存在组合；遇同代 `in_flight` 走 Single-Flight 等待复用；**仅恰好 `1` 个合格冷候选项时运行冷 L4**，多冷候选项禁启矩阵冷探）；`FULL`（严格限定当前筛选候选集，复用热缓存/同代 Single-Flight 并在约束下实探合格冷项，受限项 `UNKNOWN`）；`FORCE_REPROBE`（初始过检后 `epoch++` 不可逆全局失效，筛选集按 `FULL` 实探）。 |
| **6** | **`32 MiB` 全局协作预算与 `16 MiB` 单探针准入上限** | `API_APPROVAL.md` §5.3；`P1_03_BACKEND_MANAGER_DESIGN.md` §3.2；`DECISION_LOG.md` `D-BM-14` / `D-BM-20` | `Probe Output <= 1 MiB`（初 `64 KiB`）；单探针编码估算上限 `<= 16 MiB`（逐项有源码/理论出处）；**ZIP 与非 ZIP 共用全局协作预留池 `<= 32 MiB`**。明确区分 **`B1` 单探针拒入**（`> 16 MiB` 或如 `xz -T4` 不可事前估界 -> 不跑 L4、保留 `UNKNOWN`、禁入缓存、`eligibility = NOT_EVALUATED`）与 **`B2` 全局池暂满**（无锁 `sf_budget_seq + wait_slice_ms <= 5 ms` 零忙等、零 CondVar 重取阻塞）；严正声明 **此 `32 MiB` 为协作预留池而非 OS 级硬 RSS 上限**；严格正交 `entry.state`、`entry.eligibility` 与 `Probe Resource Budget`。 |
| **7** | **ZIP 探针锁与 `cache_mutex` 零嵌套锁规则** | `API_APPROVAL.md` §5.2；`BACKEND_MANAGER_ARCHITECTURE.md` §4 & 图；`DECISION_LOG.md` `D-BM-11` | `cache_mutex` 与 `zip_gate_mutex` **严格无环零嵌套**：Coordinator 全路径废弃阻塞 `mutex_lock()` 与 CondVar，采用 **内部 Option B1（`commit_permit` 全程包裹 `arcx_coord_mutex_lock_or_poison()` 与 Waiter `load_seq`）+ 无锁代际 `zip_gate_seq` + `arcx_plat_wait_slice_ms(<= 5 ms)` 请求切片**（非实时 SLA），销毁经 `ARCX_COORD_FINALIZING (7u)` 与 5 字段谓词门禁，宿主 `free(c)`/重初始化要求外部 Option A 串行化，严格执行 **`unlock -> inc_seq -> end_commit`**，报告发布采纳 **方案 B（`publish_gate()` 按状态掩码判等）**，详见 [`P1_03_02_ROUND7_FINAL_REVIEW.md`](P1_03_02_ROUND7_FINAL_REVIEW.md)。 |

---

## 产物 2：`T-BM-01` 至 `T-BM-15` 测试覆盖审计表（全量当前状态：`PLANNED`）

以下全量测试用例均归属待批准实现阶段 `P1-03-02`，**当前全部标记为 `PLANNED`（尚未创建 C 业务测试源码与执行，严禁标为 `PASS`）**。逐项初始状态、线程时序、故障注入点、期望返回值与资源清理断言完整审计如下（详情见 [`TEST_MATRIX.md`](tests/phase1/p1_03_design/TEST_MATRIX.md)）：

| 测试 ID | 当前执行状态 | 初始状态 & 线程时序 | 故障注入点 / 负向输入 | 期望返回值 & 行为 | 资源清理断言 |
|---|---|---|---|---|---|
| **`T-BM-01`** | **`PLANNED`** | 进程静态区就绪；单线程顺序调用 `query_init` / `query_run` / getter / `enum_name` | `query_init` 错 `struct_size`/`NULL`；`backend_id=""`/`65B`/非 ASCII/大写/未注册；`flags!=0`/`reserved!=0`/`mode=0`/`*_INVALID`；`(NONE,NONE)`；错 getter `index`/`struct_size` | 合法 `(NONE,NONE)`/非候选返 `OK + 0 条目`；9 域无重、输出零哨兵；非法全返 `ARCX_ERR_INVALID_ARGUMENT`（输出缓冲未改）；`enum_name` 越界返 `"UNKNOWN"` | 无半成品分配、`report_free`/`error_free` 0 泄漏；C11/C++17 静态断言编译通过 |
| **`T-BM-02`** | **`PLANNED`** | 冷缓存；单线程调用 `query_run(FULL)` | 测试钩子置 L2 `archive_version_number()==0` | 返 `ARCX_STATUS_OK`，`libarchive` 与全条目报 `UNAVAILABLE`，零空指针解引用 | 无句柄/内存泄漏、`budget == 0`、`in_flight == 0` |
| **`T-BM-03`** | **`PLANNED`** | 冷缓存；单线程在 Linux `PORTABLE (OPENSSL=OFF)` 与 Windows `PORTABLE (CNG=ON)` 运行 | 测试桩置 `archive_zstd_version()` / `openssl_version()` / `cng_version()` 返 `NULL` | 缺库项返 `UNAVAILABLE` 且禁入外部回退；Linux `AES READ = UNAVAILABLE`；Windows `CNG=ON` 依实证判定（绝不空凭开关标 `SUPPORTED`）；返 `ARCX_STATUS_OK` | 临时句柄全销毁、`budget == 0`、`0` 泄漏 |
| **`T-BM-04`** | **`PLANNED`** | 先建默认指纹热缓存；单线程二段查询 | 钩子模拟 L2 `3.7.x` 与 `3.9.x (> 3008011)` 指纹变化 | 返 `ARCX_STATUS_OK`；`L2 != L1` 刷新指纹；超 `3.8.11` 保留 `POLICY_INVARIANT`，高风险不可自证项收敛 `UNKNOWN (LOW)` | 旧指纹缓存回收无悬空、`0` 泄漏、`budget == 0` |
| **`T-BM-05`** | **`PLANNED`** | 冷缓存；`Context A (256 KiB, max_threads=1)` 与 `B (512 MiB, max_threads=1)` 顺序/反向/交错 | 预算边界与 `max_threads == 1` 叠加查询 `xz MT` / `tar+zstd` / `xz -T4` / `LARGE_FILE` | 返 `ARCX_STATUS_OK`；`xz MT` 在 A/B 均保持客观 `state=LIMITED`，`0.1` 不因 `max_threads==1` 误拒，`A` 得 `REJECTED_RESOURCE_LIMIT`、`B` 得 `ELIGIBLE`；`xz -T4`/`LARGE_FILE` 为 `UNKNOWN + NOT_EVALUATED` | 缓存键零 `limits`/`max_threads` 污染；全 `report` 释放 `0` 泄漏、`budget == 0` |
| **`T-BM-06`** | **`PLANNED`** | 冷缓存 `epoch=1`；单线程执行 `06a..06e` L4 探针 | `seek_cb=NULL`/`skip_cb=NULL`；`STREAM_WRITE` 四写分支+短写；`threads=2`/`compression-level=3`；AES 错密；`LARGE_FILE` *(仅 `bytes_per_block=0` 建连已于 P1-03-01 验通)* | 返 `ARCX_STATUS_OK`；4 写分支短写回读逐字节一致；`MT`/`LEVEL` 严格标 `LIMITED`；Linux `AES READ = UNAVAILABLE`、Windows 依实证；`ZipCrypto/AES WRITE = DISABLED`；`LARGE_FILE = UNKNOWN` | 全 `struct archive *` 分支前 `archive_*_free()`；`ASan+LSan` 0 泄漏、`budget == 0` |
| **`T-BM-07`** | **`PLANNED`** | 冷缓存；单线程执行 L4 初始化 | `07a` 缺原生库/外部回退 WARN vs `07b` 选项/配置 WARN | 返 `ARCX_STATUS_OK`；立即 `archive_*_free()` 禁入 `open` 并保留真实 `archive_error_string()`；`07a`=`UNAVAILABLE`、`07b`=`UNSUPPORTED`/`LIMITED` | 全句柄销毁、`0` 子进程、`0` 泄漏、`budget == 0` |
| **`T-BM-08`** | **`PLANNED`** | 批后构建含 `capability.h` 之产物；构建期静态符号审计 | 检索禁用 `system`/`popen`/`archive_*_disk`/`*_program`/`format_all`/`filter_all`/`setlocale` | 零禁用符号引用；导出精确 **`38/38`**，零 `archive_*`/`utf8proc_*`/内部符号泄漏 | 审计脚本退出 `0`（仅 `P1-03-02` 获批后从 `30` 扩至 `38`） |
| **`T-BM-09`** | **`PLANNED`** | 投毒 Canary `PATH`；全量探针运行于进程监视器下 | Linux `strace -f -e trace=process`；Windows `Win32 Job Object (ActiveProcessLimit=1)` | 返 `ARCX_STATUS_OK`；Linux `fork/vfork/child execve == 0`；Windows `TotalProcesses == 1`；Canary 命中 `== 0` | 进程与内存统计清零、无外部子进程残余 |
| **`T-BM-10`** | **`PLANNED`** | 空 CWD + 私有 `TMPDIR`；单线程全量探针 | 前后目录对比 + Linux `strace -e trace=%file` | 返 `ARCX_STATUS_OK`；CWD 与 `TMPDIR` 新建文件 `== 0` | 目录 diff 为空、`report` 全释放、`budget == 0` |
| **`T-BM-11`** | **`PLANNED`** | 冷缓存；单线程 100 步故障注入 | 四写分支 `write_cb` 返 `0`/`-1`、`close_cb` 返错、适配器 `ret > len` 越界注入 | `0`/`-1` 立即 `ARCHIVE_FATAL`（0 死循环）；`ret > len` 设错拒续（禁截断）；失败探针禁入缓存 | 全 `struct archive *` 销毁、`ASan+UBSan+LSan` 0 泄漏、`budget == 0`、`in_flight == 0` |
| **`T-BM-12`** | **`PLANNED`** | 冷缓存（`epoch=1`）+ 白盒 `probe_counter`；包含 `12a..12c` 单线程与 `12d-1`/`12d-2` 多线程时序 | `SHALLOW` 热后重查；`LAZY` 单冷 vs 多冷/`ANY`/热/0 候选；`FULL` 边界+`B1` (`xz -T4`)；`12d-1` 缓 A+B -> `FORCE_REPROBE(仅A)` -> `LAZY(仅B)`；`12d-2` Thread A (`epoch=1` 慢) -> B (`FORCE_REPROBE` `epoch=2`) -> C (`epoch=2`) -> A 返锁 | 均返 `ARCX_STATUS_OK`：`SHALLOW` `0` 次 L4；`LAZY` 单冷 `1` 次、多冷 `0` 次；`B1` `UNKNOWN` (`NOT_EVALUATED`, 禁入缓存)；`12d-1` 只探 A、全局失效使 `LAZY(B)` 必 miss、旧 `report_1` 有效；`12d-2` A 禁写新缓存且只删 `(key, 1)`，绝不干扰 C `(key, 2)` | 全 `report` 释放后 **`budget == 0`**、**`in_flight == 0`**、0 泄漏 |
| **`T-BM-13`** | **`PLANNED`** | 冷缓存 + `platform/` `commit_permit` + `lock_or_poison` + 无锁 `notify_seq + wait_slice_ms`（禁 `pthread_barrier_t`）；`13a..13e` 并发 | `13a` 同代 `(key, epoch)` 8 线程 `LAZY`/`FULL` Single-Flight + 等待取消/超时；`13b` ZIP+非 ZIP 占满 `32 MiB` 等待取消/超时；`13c` 并发读+`FORCE_REPROBE`；`13d` B 等待慢 ZIP Gate 取消+C 非 ZIP；`13e` `DRAINING -> FINALIZING -> DESTROYED (6)` 退出、Permit `13J-1..9` 与 Shutdown `13-SD-STEP0` / `13-SD-J..O`（详见 `P1_03_02_PREREQUISITE_TEST_PLAN.md` §2.1） | `13a` 同代同键仅实探 `1` 次、取消/超时返 `CANCELLED`/`RESOURCE_LIMIT` 且不扰首探针；`13b` 峰值 `<=32 MiB`、取消返 `CANCELLED` 且 `eligibility != REJECTED_RESOURCE_LIMIT`；`13d` C 先返 `OK`、B 退出返 `CANCELLED` 并实测记录延迟分布（非 Windows 无条件 `<=30 ms` 保证）、A/D 正常 `OK` | 全部线程 `join` 后 **`budget == 0`**、**`in_flight == 0`**、**`zip_gate_busy == 0`**、**`zip_gate_waiters == 0`**；零 suppression **TSan `exit=0`** |
| **`T-BM-14A`** | **`PLANNED`** | 干净 `epoch=E0`（预设部分热缓存+冷项）；`LAZY`/`FULL` 单线程或伴随取消 | 定制分配器故障注入第 `0..N` 次 `malloc`/`realloc`（覆盖 `in_flight`/预算/`report`）+ `request_cancel()` / `max_elapsed_ms` | 返 `ARCX_STATUS_ERROR` / `CANCELLED`、**`*out_report == NULL`**、`out_err==NULL` 不崩；**`probe_epoch == E0` 不变**；失败/取消/`B1`/deadline 结果禁入缓存，先于报告 OOM 完整干净成功的同代单条固有 L4 可独立留存 | 全 `struct archive *` 销毁、**`budget == 0`**、**`in_flight == 0`**、`LSan` 0 泄漏 |
| **`T-BM-14B`** | **`PLANNED`** | 已建 `E0` 热缓存与旧 `report_0`；`FORCE_REPROBE` 调用前 | 分别传非法参数（`struct_size`/`version`/`flags`/`reserved`/`mode=0`/`backend_id`/非法枚举）及入口前 `request_cancel(ctx)` / 时钟故障 | 参数错误返 `ARCX_ERR_INVALID_ARGUMENT`、预置取消返 `CANCELLED`、时钟错返 `INTERNAL`；**`*out_report == NULL`**；**`probe_epoch == E0` 严格 0 增量**；旧缓存与 `report_0` 无损 | 零缓存修改、**`budget == 0`**、**`in_flight == 0`**、`0` 泄漏 |
| **`T-BM-14C`** | **`PLANNED`** | 已缓存 A+B（`E0`）并保 `report_0`；`FORCE_REPROBE` 通过初始检查点并提交 `epoch = E0+1` 后 | 于新代探测阶段或 `report` 构造阶段注入第 `0..N` 次 `malloc`/`realloc` OOM、`request_cancel()` 或 `max_elapsed_ms` 超时 | 返 `ERROR` / `CANCELLED`、**`*out_report == NULL`**；**`probe_epoch == E0 + 1`（不可逆提交点，严禁回滚）**；`E0` 旧缓存继续失效永不重激活（后续 `LAZY(B)` 必 miss）；`report_0` 仍可读；未完成/取消/中止项禁入缓存，完整干净的新代单条 L4 可独立留存 | 本 Query `struct archive *`、预留预算与自有 `(key, E0+1)` `in_flight` 归零（**`budget == 0`**、**`in_flight == 0`**）、`LSan` 0 泄漏 |
| **`T-BM-15`** | **`PLANNED`** | 干净安装前缀；Linux GCC/Clang 23.1.7 + Windows MSVC/Clang 23.1.7 四工具链 | `PORTABLE`/`SYSTEM`、`ASan+UBSan`、零 suppression `TSan`、C11/C++17 常规与 **`-fshort-enums`** 消费者链接正常构建库；`LibFuzzer` 畸形输入 | 四平台 `-Werror` / `/WX` 零警告、消费者返回 `0`、`ARCX_API_FROZEN == 0`、`38/38` 白名单零泄漏、`int32_t` ABI 零偏移；`LibFuzzer >= 1000` 次稳定 *(注：当前仅 30 符号基线已于 `P1-03-01` 实测，扩展后本项仍 `PLANNED`)* | 清理安装/构建残留、`0` 泄漏、`0` 三方符号泄漏、`budget == 0` |

---

## 产物 3：八个拟议公共函数的 ABI 检查表（TASK-03 核对清单）

- **头文件归属（未创建）：** `include/arcx/capability.h`（`<cplusplus>` `extern "C"`，零 `<archive.h>`/`<utf8proc.h>`/OS 句柄暴露）
- **当前约束核对：** 未创建 `include/arcx/capability.h`、未修改 `src/libarcx/libarcx.map` 与 PE 白名单（精确维持 **30** 个导出符号）、`ARCX_API_FROZEN == 0`、零 Backend Manager C 代码。

| # | 拟议函数原型 | 入/出参及生命周期与所有权 | 错误处理 & 失败不变式 | 跨平台 / `-fshort-enums` / 线程边界 |
|---:|---|---|---|---|
| **1** | `ARCX_API arcx_result_status ARCX_CALL arcx_capability_query_init(arcx_capability_query *query, uint32_t struct_size, arcx_error **out_err)` | 调用方提供栈/堆 `query`（`48 B`）；合法时全清零并置默认值（`version=1`, `mode=LAZY`, 四维 `ANY=0`）；零堆分配 | 入口 `out_err != NULL -> *out_err = NULL`；`query==NULL` 或 `struct_size!=48` 返 `ERROR` (`INVALID_ARGUMENT`) 且 **一字节不改 `*query`** | 纯同步、无全局状态；`arcx_capability_query` 成员固定为 `uint32_t`/`int32_t`/`uint8_t`/`const char *`（0 隐藏填充） |
| **2** | `ARCX_API arcx_result_status ARCX_CALL arcx_capability_query_run(arcx_context *ctx, const arcx_capability_query *query, arcx_capability_report **out_report, arcx_error **out_err)` | `ctx!=NULL`、`out_report!=NULL`；`query==NULL` 等效默认 `LAZY`；`query->backend_id` 借用至多 `64 B` `[a-z0-9_]`（禁无界 `strlen`）；成功交付库分配之独立不可变 `*out_report` | 入口立即 `*out_report = NULL`, `*out_err = NULL`；任一入参/OOM/取消/超时退出必保 `*out_report == NULL` 并回滚 Query 预算与 owned `in_flight` 槽位（遵守 `D-BM-21`） | 同一 `ctx` 严禁并发或回调重入；仅 `arcx_context_request_cancel(ctx)` 允许他线程并发调用；64-bit LP64/LLP64 布局完全一致 |
| **3** | `ARCX_API void ARCX_CALL arcx_capability_report_free(arcx_capability_report *report)` | 释放快照及内部只读字符串池；`report == NULL` 安全无操作；调用方**严禁**对 `report` 调 `free()` | 无返回值，不可失败；调用后从该 `report` 获取的 `const char *` 立即失效 | 仅释放调用方独占快照 |
| **4** | `ARCX_API size_t ARCX_CALL arcx_capability_report_get_backend_count(const arcx_capability_report *report)` | 只读返回 `report` 中后端个数（全选 `2`，按 `backend_id` 过滤 `1`）；零堆分配 | `report == NULL` 返 `0`，绝不失败 | `O(1)` 只读 |
| **5** | `ARCX_API arcx_result_status ARCX_CALL arcx_capability_report_get_backend_info(const arcx_capability_report *report, size_t index, arcx_backend_info *out_info, arcx_error **out_err)` | 调用方置 `out_info->struct_size == 56`, `version in {0,1}`；拷入元数据（`reserved[3]` 清零、`version=1`）；内含字符串绑定 `report` 寿命 | `report==NULL`/`out_info==NULL`/`index>=count`/`struct_size!=56`/`version` 非法返 `INVALID_ARGUMENT` 且 **不写入 `*out_info` 任何字节** | 零堆分配；支持多次重复读取；`56 B` @ 64-bit 零隐藏填充 |
| **6** | `ARCX_API size_t ARCX_CALL arcx_capability_report_get_entry_count(const arcx_capability_report *report)` | 只读返回能力条目数；零堆分配 | `report == NULL` 返 `0`，绝不失败 | `O(1)` 只读 |
| **7** | `ARCX_API arcx_result_status ARCX_CALL arcx_capability_report_get_entry(const arcx_capability_report *report, size_t index, arcx_capability_entry *out_entry, arcx_error **out_err)` | 调用方置 `out_entry->struct_size == 80`, `version in {0,1}`；输出 `format/filter/op/feature` **绝不含 `*_ANY`/`*_INVALID`**，`state` 与 `eligibility` 正交，`reserved0`/`reserved[8]` 清零 | 校验失败返 `INVALID_ARGUMENT` 且 **不写入 `*out_entry` 任何字节**；`evidence_source`/`reason`/`eligibility_reason` 保证非 `NULL` | 零堆分配；支持多次重复读取；`80 B` @ 64-bit 零隐藏填充 |
| **8** | `ARCX_API const char * ARCX_CALL arcx_capability_enum_name(int32_t kind, int32_t value)` | 固定宽度 `int32_t` 参数；`kind in [1..9]` 为 9 枚举域选择器（非第 10 域）；返回静态 `.rodata` 字面量 | `kind` 越界或 `value` 未映射一律返回 `"UNKNOWN"`（**永不返 `NULL`**）；调用方逻辑分支**必读结构体数值字段** | **无状态线程安全**、零堆分配；免疫 `-fshort-enums` 调用方传参差异 |

---

## 产物 4：剩余风险及处理边界清单

| 风险 / 开放项编号 | 真实当前状态 | 技术事实与不可越界处理边界 |
|---|---|---|
| **`OPEN-01`** | `PARTIAL`（历史保留） | Linux 宿主环境缺 `en_US.UTF-8` locale（历史 `P0-07` 记录），已于 `0.1` 严禁 `setlocale()`；保持实录，不虚假标记已解决。 |
| **`OPEN-02`** | `PARTIAL / TO_VALIDATE`（`0.1` 强红线） | `libarchive 3.8.11` ZIP `mktime()`/`localtime_r()` 依赖 `libc` 全局时区状态，TSan 可检出竞态（严禁使用 `TSAN_OPTIONS` suppression）。**处理边界：** `arcx_zip_probe_gate` 仅串行化内部 ZIP L4 探针；**`0.1` 严格禁止多 `arcx_context` 并发执行用户态 ZIP 头部读写**，`tzset()` 预热不宣称为已解决，解锁并发留待 `0.2+` 与实测验证。 |
| **`OPEN-03`** | `DEFERRED` | macOS `APFS` 实卷路径碰撞与 `.dylib` 导出符号验证继续保持延期，不虚报支持。 |
| **`OPEN-04`** | `NOT_TESTED / PLANNED` | `ARCX` 商标/包名/域名查重及正式私密安全响应通道（`SECURITY.md` Advisory）尚未建立。 |
| **`OPEN-CI-01`** | **`CLOSED (R4)`** | 曾因 Windows Clang CI 回退 `LLVM 22.1.8` 开启；自 R4 (`433459f` Run `49726913464`) 至本轮 `f94177d` Run `50206968201` 全矩阵已统一官方 `LLVM 23.1.7` + SHA-256 校验，正式关闭。 |
| **`OPEN-P103-01`** | **`RESOLVED (@ P1-03-01)`** | `libarchive 3.8.11` 及 5 项压缩依赖的离线准备、静态库构建与 `30/30` 符号零泄漏隔离已完成四平台实证；其中 `bzip2 1.0.8` 上游仅发 `SHA-512`，其官方 **`SHA-256` 继续诚实保持 `UNRESOLVED`**。 |
| **`OPEN-P103-02`** | **`BUILD_VERIFIED / RUNTIME TO_VALIDATE`** | **严守 `Dependency Build Verified ≠ Runtime Capability Proven`：** Windows `ENABLE_CNG=ON` (`bcrypt`) 编译链接已在 `P1-03-01` 验证；但 WinZip AES-128/256 真实运行时解密能力须待 `P1-03-02` 获批实现后的 `T-BM-03`/`06d` 实测方能定论（Linux `PORTABLE` `ENABLE_OPENSSL=OFF` 必报 `UNAVAILABLE`）。 |
| **`OPEN-P103-03`–`05`** | **`TO_VALIDATE`** | 待 `P1-03-02` 编码并实跑验证：L4 冷启动与全量探针耗时基准、`T-BM-13a..13e` 并发压力下零 suppression TSan `exit=0`、以及 L2 运行时指纹变化触发缓存热失效。 |
| **预算与取消物理边界** | `DECIDED`（设计红线） | 1) 全局 `32 MiB` 探针预留池**不是 OS 级强制作业/RSS 硬上限**，禁宣称限制进程全部 RSS；2) 已进入 `libarchive` 同步 C 编解码调用的 CPU 阶段无法被普通协作式取消强行抢占（禁止 `pthread_cancel`）；3) `bytes_per_block=0` 在 `P1-03-01` 已验证四平台 `open` 无空指针故障，完整 `STREAM_WRITE` 四分支数据往返仍待 `T-BM-06b` 验证。 |
| **`P1-02A` 遗留评估项** | `UNFROZEN / TO_REVIEW` | `arcx_context_check_checkpoint()` 与 `arcx_context_monotonic_now_ns()` 继续留在当前 30 符号中，待 `0.2+` 操作层落地前复评去留。 |

---

## 产物 5：`P1-03-02` 正式 API 批准申请材料

- **申请事项：** 申请外部独立审查批准 [`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md) 所载 `Backend Manager` 公共 C11 API 方案，以授权开启 **`P1-03-02`（仅限只读能力探测层）** 实现工作。
- **审批签署前状态：** **`API APPROVAL = PENDING_APPROVAL`**，当前严格保持 `ARCX_API_FROZEN == 0`、`EXPORT SYMBOLS = 30`、零 `include/arcx/capability.h` 与零 `Backend Manager` C 代码。
- **如获批准后的严格授权边界（仅限）：**
  1. 创建 `include/arcx/capability.h`，准确实现本文审查的 **8 个公共函数**、`48B / 56B / 80B` 布局与 9 语义枚举域 + `arcx_cap_enum_kind`；
  2. 更新 `src/libarcx/libarcx.map` 与 PE 导出白名单，将正式未冻结白名单从 **`30` 扩展至 `38`**（继续维持 `ARCX_API_FROZEN == 0`）；
  3. 在 `src/libarcx/capability/` 与 `src/libarcx/backend/` 下实现静态注册、L1–L4 探测、`(cache_key, epoch)` Single-Flight、`<= 32 MiB` 协作预算池、可取消 `arcx_zip_probe_gate`（**Coordinator 内仅用 `notify_seq + wait_slice_ms`，绝不使用 CondVar**；低阶 `platform/` CondVar 仅作通用底层原语）；
  4. 完整编码并在 Linux/Windows 四工具链（含 ASan+UBSan、零 suppression TSan、LibFuzzer 与 `-fshort-enums`）通过全部 **`T-BM-01`–`T-BM-15`（含 `T-BM-14A/B/C`）**。
- **明确不授权（仍严禁）：** 不得修改结构体尺寸或增设第 9 个导出函数；不得修改或重构已验收的 `P1-02B` / `P1-03-01` / `P1-05`；不得冻结 `ARCX_API_FROZEN`；不得开启 `P1-04` CLI 或任何归档解压写盘/压缩/恢复业务。

---

## 产物 6：文档版本与完整性索引

- **全量受控文件清单：** 见 [`MANIFEST.md`](MANIFEST.md)（共记录全部受控工程与文档文件）与 [`SHA256SUMS.txt`](SHA256SUMS.txt)（对应全量受控文件及 `MANIFEST.md` 自身之逐文件 SHA-256 校验值；提交前已由 `sha256sum -c SHA256SUMS.txt --quiet` 全量核验）。
- **核心治理与设计文档版本状态：**

| 文档路径 | 当前角色与状态 | 版本 / 对齐基线 |
|---|---|---|
| [`README.md`](README.md) | 仓库总览与复现入口（已同步 Phase 1 实态） | `0.1.0-pre / Phase 1 Review Prep` |
| [`AGENTS.md`](AGENTS.md) | 仓库级工程规则与审批门禁 | `v0.1.0-pre / Phase 1 Review Prep` |
| [`.agents/skills/arcx-development/SKILL.md`](.agents/skills/arcx-development/SKILL.md) | ARCX 开发工作流与安全红线 Skill | `v0.1.0-pre / Phase 1` |
| [`CHANGELOG.md`](CHANGELOG.md) | 版本与设计演进记录（完整保留 `1.0.0`–`1.0.5` 历史） | `0.1.0-pre / Phase 1 Review Prep` |
| [`docs/PROJECT_STATUS.md`](docs/PROJECT_STATUS.md) | 全项目阶段、模块验收状态与风险总表 | `v1.0.5 + Phase 1 Review Prep` |
| [`docs/ROADMAP.md`](docs/ROADMAP.md) | Phase 0–3 演进路线图 | `v1.0.5 + Phase 1 Review Prep` |
| [`PHASE1_IMPLEMENTATION_PLAN.md`](PHASE1_IMPLEMENTATION_PLAN.md) | Phase 1 任务拆分矩阵与 11 条刚性约束 | `P1-03-02 READY_FOR_INDEPENDENT_REVIEW` |
| [`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md) | `P1-03-02` 8 符号公共 API 完整审批契约 | `READY_FOR_INDEPENDENT_REVIEW` (`PENDING_APPROVAL`) |
| [`P1_03_BACKEND_MANAGER_DESIGN.md`](P1_03_BACKEND_MANAGER_DESIGN.md) | Backend Manager 总体设计终审交付包 | `READY_FOR_INDEPENDENT_REVIEW` (`D-BM-20`/`21`) |
| [`P1-03-02-EXTERNAL-REVIEW.md`](P1-03-02-EXTERNAL-REVIEW.md) | 外部审查条件收敛记录（`COND-01`–`COND-04`） | `READY_FOR_INDEPENDENT_REVIEW` (`PENDING_APPROVAL`) |
| [`docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md`](docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md) | Backend Manager 状态机、锁序与可取消 ZIP 门架构 | `Rev.2-C1 + D-BM-20/21` |
| [`docs/decisions/ADR-0012-backend-manager.md`](docs/decisions/ADR-0012-backend-manager.md) | Backend Manager 架构决策记录（`Proposed`） | `Rev.2-C1 + D-BM-21` |
| [`tests/phase1/p1_03_design/DECISION_LOG.md`](tests/phase1/p1_03_design/DECISION_LOG.md) | `D-BM-01`–`D-BM-21` 与 `COND-01`–`COND-04` 全量决策台账 | `READY_FOR_INDEPENDENT_REVIEW` |
| [`tests/phase1/p1_03_design/TEST_MATRIX.md`](tests/phase1/p1_03_design/TEST_MATRIX.md) | `T-BM-01`–`T-BM-15`（含 `T-BM-14A/B/C`）测试矩阵（全 `PLANNED`） | `PROPOSED_FOR_REVIEW` |
| [`tests/phase1/p1_03_design/DEPENDENCY_FEASIBILITY.md`](tests/phase1/p1_03_design/DEPENDENCY_FEASIBILITY.md) | `libarchive 3.8.11` 与传递依赖静态集成可行性与实证追踪 | `P1-03-01 ACCEPTED / PASS` |
| [`P1_03_02_ROUND7_FINAL_REVIEW.md`](P1_03_02_ROUND7_FINAL_REVIEW.md) | 第七轮 Permit & Shutdown 最终审查与四路 `REJECTED` 修订报告 | `APPROVED WITH CONDITIONS`（待外部复核） |
| [`P1_03_02_ROUND7_1_ADVERSARIAL_REVIEW.md`](P1_03_02_ROUND7_1_ADVERSARIAL_REVIEW.md) | 7.1 对抗性复审报告（基线 `3442f1f`） | `APPROVED WITH CONDITIONS` |
| [`P1_03_02_ROUND7_2_QUARANTINE_RESET_REVIEW.md`](P1_03_02_ROUND7_2_QUARANTINE_RESET_REVIEW.md) | 7.2 `QUARANTINED` 方案 A & `Reset` 事务性终审报告（基线 `e954199`） | `APPROVED WITH CONDITIONS` |
| [`P1_03_02_ROUND7_2_1_REVIEW.md`](P1_03_02_ROUND7_2_1_REVIEW.md) | 7.2.1 最小修订与 7.3 外部复核准备报告 | `READY FOR EXTERNAL INDEPENDENT REVIEW` |
| [`MANIFEST.md`](MANIFEST.md) & [`SHA256SUMS.txt`](SHA256SUMS.txt) | 受控文件清单与全量 SHA-256 完整性校验值 | 与本批次提交完全同步 |
