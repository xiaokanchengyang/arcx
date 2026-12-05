# `max_codec_memory_bytes` 架构决策专项分析报告

**任务编号：** TASK-02  
**源码审计基准：**
- 上游源码：`/tmp/libarchive-3.8.11/libarchive/`（SHA256 `a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2`）
- Arch 打包脚本：`/tmp/libarchive_arch_PKGBUILD`（`pkgver=3.8.11`, `pkgrel=2`, `_backports=()`, `_reverts=()`, `--without-nettle --disable-static`，无发行版源码补丁）
- 系统头文件：`/usr/include/lzma/*.h`（`xz 5.8.4`）、`/usr/include/zstd.h`（`zstd 1.6.0`）

---

## 1. `archive_read_set_filter_option` 源码级核查

在 `/tmp/libarchive-3.8.11/libarchive/archive_read_set_options.c:48-54, 110-123` 查明：

```c
static int
archive_set_filter_option(struct archive *_a, const char *m, const char *o,
    const char *v)
{
    (void)_a; /* UNUSED */
    (void)o; /* UNUSED */
    (void)v; /* UNUSED */

    if (m != NULL)
        return ARCHIVE_WARN - 1;
    return ARCHIVE_WARN;
}
```

- **结论：** `archive_read_set_filter_option()` 在 `libarchive 3.8.11` 中是一个**空桩函数（No-op Stub）**，不遍历任何过滤器链表，也不存在任何读过滤器模块名或选项解析器。当传入非空模块名 `m`（如 `"xz"`、`"zstd"`）时，外层 `_archive_set_option()` 将 `ARCHIVE_WARN - 1` 转为 `ARCHIVE_FAILED` 并报错 `"Unknown module name: '<m>'"`；传入 `m == NULL` 则仅返回 `ARCHIVE_WARN`。
- 由此解释了 `P0-03` 实测全部失败的原因。

---

## 2. `libarchive 3.8.11` 各解码路径内部内存上限盘点

### 2.1 外层流过滤器（Filter Layer）

| 过滤器 | 源码位置 | 解码初始化调用 | 实际内存上限行为 | 风险评估 |
|---|---|---|---|---|
| **XZ** | `archive_read_support_filter_xz.c:67-73, 508-510` | `lzma_stream_decoder(&(xz->stream), LZMA_MEMLIMIT, LZMA_CONCATENATED)` | 当 `LZMA_VERSION_MAJOR >= 5` 时宏定义为 **`UINT64_MAX`**（注释：`"Effectively disable the limiter."`） | **极高风险**：恶意构造大字典 XZ 流可申请数 GiB 内存导致 OOM |
| **LZMA (alone)** | `archive_read_support_filter_xz.c:512-513` | `lzma_alone_decoder(&(xz->stream), LZMA_MEMLIMIT)` | 同样传入 **`UINT64_MAX`** | **极高风险** |
| **Lzip** | `archive_read_support_filter_xz.c:551-573` | 校验 `log2dic <= 29` 后调用 `lzma_raw_decoder(&(xz->stream), filters)` | 协议硬上限 **`512 MiB`** 字典（`1U << 29`），不支持调用方收紧 | **高风险**（512 MiB 对嵌入式/低配机依然过高） |
| **Zstd** | `archive_read_support_filter_zstd.c:242, 281` | `ZSTD_createDStream()` + `ZSTD_initDStream()` | 未调用 `ZSTD_DCtx_setParameter(..., ZSTD_d_windowLogMax, ...)`；受 `libzstd` 默认宏 `ZSTD_WINDOWLOG_LIMIT_DEFAULT=27`（`/usr/include/zstd.h:1387`）限制，单帧最大窗口 **`128 MiB`** | **中高风险**：128 MiB 默认对多数场景可控，但**无法通过 `libarchive` 进一步下调（如限制为 16 MiB）** |
| **gzip** | `archive_read_support_filter_gzip.c:300+` | `inflateInit2` (zlib) | DEFLATE 协议固定 **32 KiB 滑动窗口**，输出块 `64 KiB` | **低风险（天然有界）** |
| **bzip2** | `archive_read_support_filter_bzip2.c:187+` | `BZ2_bzDecompressInit(..., small=0)` | 最高 level 9 块尺寸 900 KiB，解码器内存约 **3.7 MiB** | **低风险（天然有界）** |
| **lz4** | `archive_read_support_filter_lz4.c:87, 300+` | 直接块解压 + `LEGACY_BLOCK_SIZE = 8 MiB` | 单块上限 4 MiB / Legacy 8 MiB | **低风险（天然有界）** |

### 2.2 容器内部编码器（Container-Internal Codecs）

| 容器内算法 | 源码位置 | 内部调用 | 内存上限行为 |
|---|---|---|---|
| **ZIPX XZ** | `archive_read_support_format_zip.c:2086` | `lzma_stream_decoder(&zip->zipx_lzma_stream, UINT64_MAX, 0)` | **`UINT64_MAX`（完全不限）** |
| **ZIPX LZMA** | `archive_read_support_format_zip.c:2138` | `lzma_alone_decoder(&zip->zipx_lzma_stream, 576 * ((uint64_t)1 << 20))` | **硬编码 `576 MiB`** |
| **ZIPX Zstd** | `archive_read_support_format_zip.c:2894-2896` | `ZSTD_createDStream()` + `ZSTD_initDStream()` | `libzstd` 默认 **`128 MiB`** |
| **7z LZMA1/LZMA2** | `archive_read_support_format_7zip.c:1558` | `lzma_raw_decoder(&(zip->lzstream), filters)`（未先查 `lzma_raw_decoder_memusage`） | **无内存检查**，受格式自身字典尺寸约束（可达 GiB 级） |
| **7z Zstd** | `archive_read_support_format_7zip.c:1622` | `ZSTD_createDStream()` | `libzstd` 默认 **`128 MiB`** |
| **XAR XZ/LZMA** | `archive_read_support_format_xar.c:1560-1565` | `lzma_stream_decoder` / `lzma_alone_decoder(..., LZMA_MEMLIMIT)` | **`UINT64_MAX`（完全不限）** |

---

## 3. 原生解码器（`liblzma` / `libzstd`）内存控制能力核查

1. **`liblzma`（`/usr/include/lzma/base.h` & `container.h` & `filter.h`）：**
   - `lzma_stream_decoder(&strm, uint64_t memlimit, flags)` 与 `lzma_alone_decoder(&strm, uint64_t memlimit)` 原生接受精确字节级 `memlimit`；超限时直接返回 `LZMA_MEMLIMIT_ERROR`；
   - `lzma_memlimit_set(&strm, uint64_t memlimit)` 支持运行时调整限制；
   - `lzma_raw_decoder_memusage(const lzma_filter *filters)` 可在创建 `lzma_raw_decoder()` 前提前计算精确解码内存。
2. **`libzstd`（`/usr/include/zstd.h:668, 712, 1387`）：**
   - `ZSTD_DCtx_setParameter(dctx, ZSTD_d_windowLogMax, int windowLog)` 可在帧解码开始前把最大窗口从默认 `27`（128 MiB）收紧为任意更小值（例如 `24` -> 16 MiB，`25` -> 32 MiB）；超出即报 `ZSTD_error_frameParameter_windowTooLarge`。

---

## 4. 裸压缩流 vs 容器内部压缩的实现难度区分

1. **裸压缩流（`--stream`：`xz`、`lzma`、`zstd`）及“外层套容器的流”（如 `tar+xz`、`tar+zstd`）：**
   - **实现难度：低到中。**
   - 在 `tar+xz` / `tar+zstd` 中，压缩流处于 TAR 容器**外层**。ARCX 可以在自定义 `archive_read` I/O 回调与外层字节流之间插入一层薄的原生 `liblzma` / `libzstd` 解码适配器（仅对 TAR 层调用 `archive_read_support_format_tar()`，不启用 `libarchive` 的 `xz`/`zstd` 过滤器），即可用极小代码同时解决裸流和 `.tar.xz`/`.tar.zst` 的硬性 `max_codec_memory_bytes` 控制！
2. **容器内部压缩（ZIPX XZ/LZMA/Zstd、7z LZMA1/LZMA2/Zstd、XAR XZ/LZMA）：**
   - **实现难度：高。**
   - 解压算法嵌入在归档条目块内部，必须先解析复杂的 ZIP 中央目录/数据描述符或 7z Solid Block 头才能定位压缩子流。除非重写整套 7z/ZIP 格式解析器或打补丁自行维护 `libarchive` 分支，否则无法从库外拦截其内部 `lzma_stream_decoder` 调用。

---

## 5. 三种备选架构方案对比

| 方案 | 描述 | 优点 | 缺点与风险 | 适用评估 |
|---|---|---|---|---|
| **方案 A：在 `libarchive` 后端诚实报告不支持** | 保持 `libarchive` 唯一解码后端，能力矩阵明确将 `max_codec_memory_bytes` 标为 `UNSUPPORTED`（Zstd 仅附带注记“受库默认 128 MiB 限制”），不欺骗调用方 | 零额外编码器维护量；最快推进 Phase 1 | 对 `.tar.xz`、`.xz`、`.7z` 无法提供严格内部内存配额，暴露高字典 OOM 隐患 | 可作为 `0.2` 起步过渡事实陈述，但不宜作为长期安全终态 |
| **方案 B：增加原生 Codec Backend / 外层流解码包装** | 保留 `libarchive` 解析容器（`tar`/`zip`/`7z`），对**外层过滤器及裸流**（`.xz`/`.lzma`/`.zst` 与 `tar+xz`/`tar+zstd`）在后续阶段增加直连 `liblzma` (`memlimit`) + `libzstd` (`ZSTD_d_windowLogMax`) 原生流适配器；容器内部（`7z`/`zipx`）仍诚实标 `UNSUPPORTED` | **用最小代价覆盖最主流的 `.tar.xz`/`.tar.zst`/裸流安全场景**，且可同时解耦未来的单流多线程与取消延迟控制；无需从零写 TAR/ZIP 解析器 | 仍需维护两套薄包装，且 7z/ZIPX 内嵌 XZ/LZMA2 仍无硬限制 | **最务实的折中方案（推荐作为阶段化演进目标）** |
| **方案 C：对无法提供硬性资源保证的操作实施拒绝或隔离** | 当调用方显式设置严格 `max_codec_memory_bytes`（要求硬保证）而选定格式/后端无法强执行（如 `7z` 或未配原生解码器的 `xz`）时，**直接拒绝执行（返回 `UNSUPPORTED_FORMAT` / `RESOURCE_LIMIT` 策略不满足）**，绝不静默忽略限额继续解压；普通默认配置（未开启硬保证）可由进程级 `RLIMIT_AS`/警告运行 | **100% 遵守“不具备硬性限制能力时绝不静默降级”红线** | 如果默认策略把 `max_codec_memory_bytes` 设成必须硬保证，在没有方案 B 时会直接导致 `.tar.xz`/`.7z` 不可解压 | **必须与方案 A/B 配合作为硬红线机制！** |

---

## 6. 结论与 ADR 修改建议（待架构确认）

1. **三类内存概念必须在规范中严格隔离（见同步修订的 `RESOURCE_AND_CONCURRENCY.md`）：**
   - **`max_codec_memory_bytes` (Codec Memory Limit)：** 编解码算法自身状态/字典/窗口内部堆内存；
   - **`output_buffer_limit` (Output Memory Limit)：** ARCX 写入缓冲/Staging 内存缓存上限（绝不能冒充 Codec Limit）；
   - **`total_resource_budget` (Total Resource Budget)：** `max_entries` + `max_total_size_bytes` + `max_sparse_logical_bytes` + `max_metadata_bytes` + `max_elapsed_ms` 等总配额。
2. **推荐组合路线（建议提交架构确认后写入新 ADR-0011 或更新 `ADR-0006`）：**
   - **立即执行（`DECIDED` 诚实防线 = A + C 组合）：** 在 `libarchive` 后端诚实标记 `codec_memory_limit` 对 `xz`/`lzma`/`lzip`/`7z`/`zipx` 为 `UNSUPPORTED`（`zstd` 为 `LIMITED: fixed_default_128MiB`；`gzip`/`bzip2`/`lz4` 为 `SUPPORTED: format_bounded`）。当调用方显式要求 `require_strict_codec_memory_limit = true`（或配置了低于格式天然上限的硬限制）而当前后端无法执行时，**直接拒绝操作并返回明确的错误（绝不静默忽略限额）**。
   - **近期架构演进（`PLANNED` 方案 B，待独立 ADR 确认）：** 在 `0.2`/`0.3` 或 `P1` 阶段引入针对裸流及 TAR 外层过滤器的轻量原生 **`liblzma` + `libzstd` 流解码适配器**，使 `tar+xz`/`tar+zstd` 与 `--stream` 获得真实的 `max_codec_memory_bytes` 硬限制能力（同时对 `7z`/`zipx` 容器内部编码维持 `UNSUPPORTED` + 显式拒绝语义）。
