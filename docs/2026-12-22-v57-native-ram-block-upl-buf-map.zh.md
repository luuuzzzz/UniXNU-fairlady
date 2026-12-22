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

- Commit `f20f7f23bf3f3fcdcd4fa447bf3ba9a34eeb46aa` 已 push 到 `fork bringup/m0-build-chain`。
- XNU CI run `50934550911`（job `157235062511`）于 2026-12-22T00:23:57Z 开始、00:43:50Z success；artifact `fairlady-xnu-81` id `17495014898`，235,900,519 B，ZIP SHA-256 `415f78624c90f08bf347673b611bde239bd334c4305cc0802d91c995b05a491c`。
- 解包 `v57/kernel-v57.macho` 138,766,712 B SHA-256 `7f7b93c7802aaf390108110a366acd541b7eb63598db71dc884e3d912e9be4d6`，二进制包含 `S6.27 RBM %c b%llx n%u e%d u%u` 与 `S6.27 RWB %c b%llx n%u r%x p%u m%u`。
- payload 按 `--size-mib 180` 组装为 188,743,680 B，SHA-256 `6caf0a4a2255ca80d100e1d45a98e143e1b38055710e7e38d6fd13d794cf15e4`；manifest `v57/payload-v57.json` SHA-256 `cb07b986192067d99f69963dfc3a4a173ff40c390e57163e48bce8de35602beb`；`verify-v38-final-payload.py` PASS。
- ADT 11604 B SHA `524cd3d0b47200d5bc786720f4aa75cd4985a421e475e173b66fb9fa371aeba5`；trustcache 89080 B SHA `ff0ed48a9c18276919faa745ddf17f01e4874f083f460a06fdc0aec47492ee1c`（3 modules/3708 entries）；Data seed 1,085,568 B SHA `de31befd12830db2f712dd5a7b6ffefb4f52795bd7588ce90c16dfe04bc1f6ed`；firmware `Mu-fairlady-v57.img` SHA `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`。
- `v57/run-v57.ps1` 11887 B SHA `49373b4361344f47afa49c8ce8e8c566c847831b0418001f3e8d680a6f5c3d65`。

## 实机结果

- 2026-12-22 08:51:36–08:54:38 Asia/Shanghai 在 Windows 执行 `run-v57.ps1`，仅 RAM-only：`adb reboot bootloader` 8.7s 进入 fastboot，`fastboot boot Mu-fairlady-v57.img` OKAY 0.259s，27.2s 出现 `fairlady-uefi`，`fastboot stage` payload 5.35s（OKAY 5.299s），`oem ramdisk` 0.035s OKAY；无 flash/erase/GPT 写入/unixnu 重写。
- 2.01s–119.65s 共 93 份 live-log，全程 `panic=0`、无 `owner=2`、无 PANIC 日志。最终 log093（119.6s）：`owner=1 heartbeat=54248 stage=645 stage_count=477 panic=0 fault=17923 banner=0`，`screen_ready=1 fb=1216x2640 row=4864 elapsed=118.562s`，`stage_label=S6.27 SIGS_OK`，`substage=0 sub_count=0 label=S6.28 AMFI Q6 launchd_cache_loader 1`，`panic_reason` 空；fault `hk=17923 vf_ok=12907 vf_fail=13 fast_ok=5003 recover_ok=0`。
- 关键新证据：log001 2.01s 只有 `#0 S0 LIVE_INIT`、`#1 S1 START_ENTRY`；log002 3.79s `substage_label` 为 `S6.27 DST st2 h0 g0/0`，stage ring 最后 48 条为 dyld 探针 `OCACHE_OK_69..84`/`PREAD_OK_16384`/`SIGS_OK`，最后一条 `#477 t=822881954 (+2.036s) stage=645 S6.27 SIGS_OK`；log003 4.99s 起 `substage_label` 转为 `S6.28 AMFI Q6 launchd_cache_loader 1` 并保持到 log093。
- `FairladyAMFI.cpp` 源码在 selector 6 只读 trust-catalogue 查询后生成该 label，`found=1` 表示命中 3708 条 trustcache entries 中至少一条；这是 v56 未能直接确认的 selector6 命中首次被 runtime substage 明确记录。
- 与 v56 对比：v56 的 `S6.27 RWB ... re00002c2 p0` 从 3.8s 持续刷至 119s，最终 heartbeat=108411、fault=35977、vf_fail=94；v57 采样窗口内无 RWB substage 标签，heartbeat=54248、fault=17923、vf_fail=13，增速明显下降。
- 120.35s resident `oem reboot` OKAY，133.67s ADB 恢复 Flyme（serial `3B164G01TZH00000`，transport_id=19）。
- 实机截屏 8 张 1216×2640 BMP（各 9,630,774 B，附 JPG 预览）：001 为 `FAIRLADY XNU V31 ULTRA-EARLY SCREEN MARKER` 阶段列表；013/085 为黑底苹果标+白色进度条，底部诊断条 `V31 LOGO MODE S6.45 S6.27 SIGS_OK`。仍是早期 LOGO MODE 占位，**不是真实锁屏/SpringBoard 桌面**，触控未验证。
- 归档：`v57/evidence-v57/raw/` 112 文件（93 live logs、8 BMP、8 JPG、console/fastboot/run script），runtime_result.json SHA `c0bb6f75feda0c2cd3a4f0a566d388af8e5ed37c15009e63b75951c05e67adfb`，manifest SHA `008320962d352d4ffb308dcc3d69fb92c23a53723c43a474571b57254d1f23a6`，evidence zip SHA `30b1301a0f9cb7325159d345655c504607b09d1f47f6550ec9ba3714aa88fda2`。

## 边界

- v57 已实机确认：120s 无 panic、AMFI selector6 命中（launchd_cache_loader 1）、RWB BadArgument 刷屏消失。
- **尚未**直接证明 `/private/var` 挂载成功、launchd 已拉起后续 LaunchDaemons/基础用户态服务，或已进入正式显示/锁屏/桌面；最终 stage ring 被 252 条 dyld 探针占满，覆盖了早期 `DATA_DEV_OK`/`DATA_MOUNT_*`/`DATA_READY` 标签，mount errno 需后续持久遥测确认。
- 后续 v58 增加进程 spawn/exit 生命周期遥测与 Data 挂载持久状态码，不改 GPT/UFS、不改厂商 PE32、不绕过门禁；若实机失败，原始日志原样归档。