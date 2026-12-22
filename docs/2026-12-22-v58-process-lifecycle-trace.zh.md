# v58 进程 spawn/exit 生命周期遥测与 Data 挂载持久状态码

## 结论

v57 实机已确认 launchd_cache_loader 的 AMFI selector6 trust-catalogue 查询命中（`S6.28 AMFI Q6 launchd_cache_loader 1`）且 120s 无 panic，但最终 stage ring 被 252 条 dyld 探针占满，无法看到 `/private/var` 挂载 errno，也看不到 launchd 后续拉起/退出了哪些服务。v58 只做可观测性增强：在 `posix_spawn` 记录子进程 pid、目标 basename 与错误码，在 `proc_prepareexit` 记录退出 pid、wait status、进程名与 exit_reason namespace/code，并把 Data 挂载结果写入不随后续 substage_label 覆盖的数值字段 `substage`。不改 GPT/UFS、不改厂商 PE32、不改资格门禁。

## 修改文件

- `xnu12377/files/osfmk/console/fairlady_early_screen.c`：新增 `fairlady_live_set_substage_code()`（写 mailbox `substage` 数值并 commit）与 `fairlady_live_trace_stage()`（仅写 live mailbox stage ring/label，不重绘早期屏幕诊断层）。
- `xnu12377/patches/0021-fairlady-v58-proc-lifecycle-trace.patch`：
  - `bsd/kern/kern_exec.c`：`posix_spawn` 入口用 `copyinstr` 抓取目标路径（160B），在尾部清理前记录 `S6.29 SP <pid> <basename...>`（error=0，stage 660）或 `S6.29 SPF <pid> <errno> <basename...>`（stage 661）；`fairlady_v54_prepare_owner_data` 成功写 `substage=1`，失败写 `substage=2+errno`（早期 seed 失败分支同样写入）。
  - `bsd/kern/kern_exit.c`：`proc_prepareexit` 在 critical-exit 处理前记录 `S6.30 EX <pid> <rv_hex> <name...>`（stage 662）；若 `PROC_HAS_EXITREASON`，追加 `S6.30 XR <pid> <ns> <code_hex>`（stage 663）。
- `.github/workflows/xnu.yml`、`tools/build-fairlady-xnu12377.sh`：加入 patch 0021、early_screen 辅助函数与 built-tree 静态检查。

## 静态核对

- `posix_spawn` 尾部日志位于 `proc_rele(p)`/`kfree_type(__spawn_data)` 之前，避免使用已释放的 proc 指针；`p` 在 fork1/cloneproc 成功路径指向子进程，失败路径回退为父进程 pid。
- `copyinstr` 失败时以 NUL 截断本地路径缓冲，不向日志输出未初始化栈内容。
- `proc_prepareexit` 日志位于 `proc_handle_critical_exit()` 之前，critical-exit panic 前也能把退出原因写入 mailbox。
- mailbox ABI 未改大小/版本；仅写既有 `substage` 字段与 48-entry ring。
- 本地校验：TOML/YAML 解析、`bash -n`、`validate_fairlady_config.py`、`test-adt.py`、`test-upstream.py`。

## 构建

- 待提交推送触发 `xnu.yml` 后补录 Actions run、artifact 与 SHA-256。

## 实机结果

- 待构建/静态门禁通过后做一轮 RAM-only 实机；重点观察：`substage` 是否为 1（Data 挂载成功）或 2+errno，48-entry ring 中 `S6.29 SP/SPF`、`S6.30 EX/XR` 的 launchd 子进程链与首个失败服务/库；屏幕是否仍为 LOGO MODE，是否出现新 panic。

## 边界

- 尚未提交/构建/实机；不得据本改动声称 Data 挂载成功、launchd 后续服务存活、正式显示或锁屏/桌面。实机失败时原始日志/panic/寄存器/截图原样归档。
