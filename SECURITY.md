# Security Policy (v1.0.1)

## 安全目标

ARCX 处理的归档文件、输入目录及外部环境均可能包含恶意或损坏输入。安全优先级高于兼容性、压缩率与便利性。核心安全设计见 `docs/03-security/` 下全套文档（含 `THREAT_MODEL.md`、`SECURITY_DESIGN.md`、`STAGING_AND_RECOVERY.md`、`COMPRESSION_SECURITY.md`、`UNICODE_AND_PATHS.md`、`ENCRYPTION_DESIGN.md` 和 `RESOURCE_AND_CONCURRENCY.md`）。

## 报告漏洞

请不要在公开 issue 中直接发布可利用的漏洞细节、恶意归档样本或敏感文件路径。正式项目启用后，应配置私密安全报告渠道（例如 GitHub Security Advisories 或专用安全邮箱），并在此处填写实际联系方式。本设计包尚未配置正式接收地址。

报告建议包含：受影响版本/提交、操作系统与架构、后端库版本、复现步骤、攻击者控制的输入、预期与实际行为、影响范围，以及可安全共享的最小样本。

## 响应原则

1. 先确认影响范围和可利用条件。
2. 优先提供临时缓解措施，再准备修复。
3. 修复必须附带最小安全回归测试，并审查同类代码路径。
4. 发布说明应说明受影响版本、修复版本、CVE（如适用）和缓解方式。
5. 不在未核实前承诺 CVSS 分数或漏洞影响。

## 默认安全边界（DECIDED）

- **最小解析攻击面：** 禁止对不可信输入默认开启 `archive_read_support_format_all()`；仅启用经审计的白名单格式。
- **编解码器与写盘分离：** `libarchive` 仅用于格式与数据流编解码（`TO_VALIDATE` 细节见 `PHASE0_VALIDATION.md`），禁用 `archive_write_disk` 和库内外部程序回退。
- **解压默认防线：** 拒绝绝对路径、盘符、UNC、`..` 逃逸、特殊文件（设备节点、FIFO、socket）与不安全链接；通过目录句柄相对操作与 `O_NOFOLLOW` 防范目标目录内预存符号链接和 TOCTOU。
- **原始路径保真与碰撞检测：** 不做全局破坏性 Unicode 规范化，但按目标文件系统语义检测大小写碰撞、NFC/NFD 碰撞与 Windows 保留名。
- **诚实提交与防覆盖：** 新建目录采用 staging 原子提交；已有非空目录采用安全文件级合并；默认不覆盖已有文件，不恢复 owner/setuid/setgid/ACL/xattr。
- **压缩侧防线：** 禁止无限递归打包输出文件自身（设备号+inode/文件 ID 排除），受控处理符号链接与遍历期间的文件变更。
- **多维资源配额：** 限制条目数、单文件字节、总输出字节、路径长度与深度、元数据大小、稀疏逻辑大小、内存上限及处理时间；密码不得出现在日志、命令行参数或错误文案中。
