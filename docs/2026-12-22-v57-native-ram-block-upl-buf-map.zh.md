# v57 NativeRamBlock cluster/UPL 缓冲 buf_map 修复与后续实机观察

## 结论

v57 针对 v56 实机 `S6.27 RWB ... re00002c2 p0` 的根因做最小修复：`NativeRamBlock` 块策略此前把 `buf_dataptr(bp)` 直接传给同步 `readWriteRaw()`；对于 APFS 通过 `cluster_io()` 提交的 `B_CLUSTER`/UPL 缓冲，`b_datap` 按 XNU 设计为 0，必须先 `buf_map()` 取得 UPL 临时映射，I/O 后再 `buf_unmap()`。本修复与 annibale UFS 驱动同步回退路径一致，不改 GPT/UFS 布局、不改 trust/AMFI 门禁、不改厂商 PE32。

## 修改文件

- `xnu12377/files/bsd/dev/fairlady/NativeRamBlock.cpp`：
  - `fairladyRamBlockStrategy()` 在 `buf_dataptr(bp)==0` 时调用 `buf_map(bp, &map)`；映射失败记录 `IOLog` 与 `S6.27 RBM %c b%llx n%u e%d u%u`（传入 `buf_flags`/`buf_upl` 状态），返回 `ENOMEM`；成功则用映射地址调用 `readWriteRaw()`，无论成功/失败都在 `buf_biodone` 前 `buf_unmap(bp)`。
  - RWB 失败标签缩短为 `S6.27 RWB %c b%llx n%u r%x p%u m%u`（在 48 B mailbox 字段内，不再因 `c...` 截断吃掉尾部标志），并新增 `mapped` 字段区分“已映射后 `readWriteRaw` 失败”与“映射失败”。
- `.github/workflows/xnu.yml`：v54/v56 静态门禁更新为核对 `buf_map(bp, &map)`、`buf_unmap(bp)`、`S6.27 RBM ...` 与新版 `S6.27 RWB ... p%u m%u`，原 v56 标记不再要求。
- `tools/build-fairlady-xnu12377.sh`：构建前检查同步更新为上述 v57 标记。

## 静态核对

- XNU `xnu-12377.121.6` `bsd/vfs/vfs_bio.c`：`buf_map()` 对 `B_CLUSTER` 且非 `b_real_bp->b_datap` 的缓冲调用 `ubc_upl_map(bp->b_upl)` 并加 `b_uploffset` 返回地址；`buf_unmap()` 调 `ubc_upl_unmap()`。对普通非 cluster 缓冲 `buf_map()` 只回填 `b_datap` 且不改状态。
- XNU `bsd/vfs/vfs_cluster.c`：`cluster_io()` 通过 `alloc_io_buf()` + `buf_setupl()` 构造 `B_CLUSTER` 缓冲，不设置 `b_datap`，证明 `p0` 为正常 UPL 缓冲形态。
- annibale UFS 参考：`xnu/files/bsd/dev/annibale/annibale_ufs_rw.inc:258`（同步回退路径）与 `annibale_ufshc_rw.inc:516`（SG fallback）均在 `data==NULL` 时 `buf_map()`，用完 `buf_unmap()`；v57 采用同一语义。
- 方向/生命周期：`readWriteRaw()` 在 `gate` 锁内完成全部拷贝/sync，然后返回，之后才 `buf_unmap()`；映射不跨 `buf_biodone()` 存活。读写方向由原有 `B_READ` 判断与 `readWriteRaw(write)` 保持；`buf_map()` 默认 `VM_PROT_DEFAULT`，读/写均可访问。
- 能力边界：当前 macOS 主机无法本地编译 C++ 内核源码，依赖 GitHub Actions macOS 构建与 CI 内置静态检查；本地先通过 YAML/TOML 语法、脚本 `bash -n`、`validate_fairlady_config.py`、`test-adt.py`、`test-upstream.py`。

## 构建

- 待提交并推送触发 `xnu.yml`；构建结果、artifact/内核/payload SHA-256 在实机前补录。

## 实机结果

- 待构建与静态门禁通过后执行一轮 RAM-only 实机；遵守约束：不写 GPT/UFS、不重写 unixnu、不 flash/erase、不持久化 set_active。重点观察：RWB 错误是否消失、`S6.28 AMFI READY/Q6` 是否可见、Data 挂载/用户态服务是否推进、是否出现新 panic_reason 与屏幕是否仍为 LOGO MODE。

## 边界

尚未实机；不得据构建或静态检查声称已修复 Data 写入、已越过 AMFI、已进入正式显示或桌面。若实机仍失败，原始 live-log/panic/寄存器/截图按原样归档，不改门禁。