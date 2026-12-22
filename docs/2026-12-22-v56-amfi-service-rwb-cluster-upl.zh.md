# v56 只读 AMFI 服务 + Data RWB 遥测：长驻 120s 无 panic，Data cluster/UPL 写路径阻塞

## 结论

v56 完成只读 IOKit `AppleMobileFileIntegrity` 服务与 NativeRamBlock 遥测增强，经 CI 成功构建后在设备上做了一轮 RAM-only 实机（2026-12-22 05:27:44–05:30:45 Asia/Shanghai）。结果：

- **v55 的 `Unable to find AMFI` critical-exit panic 未再出现**；单次 RAM-only 运行满 120s 无 panic，`owner=1` 全程保持，92 份 live-log 均无 `panic=1`/`owner=2`。
- Data store `attachStore` 成功进入 direct read-write：`S6.27 DST st2 h0 g0/0`。
- 新关键阻塞：APFS 对 `/private/var` 的 4096/8192/20480/131072/475136/524288/53248 字节读写均返回 `kIOReturnBadArgument (0xe00002c2)`，live mailbox substage 持续被 `S6.27 RWB ... p0` 覆写，掩盖了 AMFI 的 substage 标记。
- 屏幕仍是黑底苹果标+进度条与 `V31 LOGO MODE ... SIGS_OK` 诊断条（早期 GOP/LOGO MODE 占位），**未进真实锁屏/桌面，未验证触控**。

## 实现（commit `497e91e` + `0dd812f`）

- 新增 `fairlady_trust_catalog.h`：只读校验 v2 trustcache bundle（3 modules / 3708 entries），不追加、不放宽。
- 新增 `FairladyAMFI.cpp`：`AppleMobileFileIntegrity : IOService`，从 `/chosen/memory-map` 的 `TrustCache` 读取 16 B pair 并拷贝校验 v33 bundle，发布 `AppleMobileFileIntegrityUserClient`；selector 6 接受 20 B cdhash 做精确成员查询。首次 CI 因缺 `IOUserClient::exportObjectToClient` 链接失败（run `50894733830`），commit `0dd812f` 覆写该函数返回 `kIOReturnUnsupported` 后 run `50898037578` success。
- `NativeRamBlock.cpp`：RWB 失败标签补充 capacity/raw；`native_ufs_store_fail_op` 非零时仍优先保留 STF 标记。
- 本地静态单测：host trustcache 校验 `ok=1 modules=3 entries=3708`，首条 found=1，absent=0；TOML/YAML、`validate_fairlady_config.py`、`test-adt.py`（6）、`test-upstream.py`（6）全部通过。

## 构建与静态核对

- CI run `50898037578` success：<https://github.com/luuuzzzz/UniXNU-fairlady/actions/runs/50898037578>；artifact `fairlady-xnu-80` id `17481890650`，235,900,566 B，SHA-256 `7803ab7347c528020c6a9554a83657da3709f54d5e5d62c170f82f18d9a90413`。
- 内核 `v56/kernel-v56.macho`：138,766,712 B，SHA-256 `e3680df3351e34698e317743ec404a12f0431e26bf57a788bd9d004fb63e6db9`；`kernel-v56.json` 记载 `loadable/runtime_qualified/instruction_relocation_complete=true`、`device_runtime_tested=false`（未手改）。
- 固件 `Mu-fairlady-v56.img`：3,313,664 B，SHA-256 `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`。
- payload `Mu-fairlady-payload-v56.img`：188,743,680 B，SHA-256 `d3711c3130b731f0c0cc9ce43491f55153020637518395e11fb4b76c43d34297`；`verify-v56.log` 通过。
- 静态核对确认 `AppleMobileFileIntegrity` personality 与 NativeRamBlock 都进入 built tree；`payload-v56.json` 的 ADT 保持 `RAMDisk=false, PackedRAMDisk=true, TrustCache=true`，厂商 PE32 与资格字段未改。

## 实机结果

- RAM-only 流程：`fastboot boot` 0.259s → `fairlady-uefi` 27.1s → stage 5.378s → `oem ramdisk` 0.035s；2.01s 首份 live-log，共 92 份（覆盖 2.01s–119.39s）和 8 对 BMP/JPG 截屏；120.08s 通过 resident loader 发 `oem reboot` OK，132.85s ADB 恢复 Flyme，captures=100。
- 最终 live-log 092（119.39s）：`owner=1 heartbeat=108411 stage=645 stage_count=477 panic=0 fault=35977 banner=0`，`hk=35977 vf_ok=34239 vf_fail=94 fast_ok=1644 recover_ok=0`，`fault kind=0x1 result=0 ESR/ELR/FAR/SPSR 全 0`；`stage_label=last_label=S6.27 SIGS_OK`；`panic_reason` 为空。
- 全程 92 份 live-log 无 `panic=1`、无 `owner=2`；v55 的 `Unable to find AMFI` 未出现。
- Data store：live-log 002 `label=S6.27 DST st2 h0 g0/0`；随后所有 RWB 失败点显示 `re00002c2 c5800000 p0`（capacity 0x5800000 sectors=44 GiB，raw=0）。因 RWB 标签持续覆写 substage，v56 未直接采到 `S6.28 AMFI READY` 或 selector 6 命中，**不能声称 selector 6 已验证成功**。
- 截屏目视：001 为 ULTRA-EARLY SCREEN MARKER/阶段列表；013 与 085 为苹果标+进度条，底部 `V31 LOGO MODE S6.45 S6.27 SIGS_OK`，不是正式显示/锁屏/桌面。

## 根因静态取证（v57 方向）

- 浅克隆 Apple `apple-oss-distributions/xnu` tag `xnu-12377.121.6`（`/tmp/xnu-src`）：`bsd/vfs/vfs_cluster.c` 的 `cluster_io()` 用 `alloc_io_buf()` + `buf_setupl()` 创建 cluster 缓冲；`buf_setupl()` 只设置 `B_CLUSTER`/`b_upl`/`b_uploffset`，不设置 `b_datap`，所以 `buf_dataptr(bp)==0` 是设计行为。`buf_map()` 会映射 UPL 并加上 `b_uploffset`，`buf_unmap()` 解除映射（`bsd/vfs/vfs_bio.c`）。
- 浅克隆 annibale 内核 `iola1999/hackios-xnu-kernel` @ `8ef044f`（`/tmp/annibale-kernel`）：`annibale_ufs_rw.inc:258` 与 `annibale_ufshc_rw.inc:516` 都在 `buf_dataptr(bp)==NULL` 时调用 `buf_map()`，I/O 完成后 `buf_unmap()`。
- `fairladyRamBlockStrategy()` 直接把 `buf_dataptr(bp)` 传给同步 `readWriteRaw()`，入口 `if (!raw || ...) return kIOReturnBadArgument`，与实机 `re00002c2 p0` 完全一致。

## 证据归档

- `v56/evidence-v56/`：console/fastboot、payload/kernel JSON、run 脚本、verify/validate/build 日志、92 份 live-log、8 份 JPG、`v56-runtime-raw.zip`（116 项原始证据，718,202 B，SHA-256 `e88acef1912a26a9f7e0c69fe0ce9887fe22faed5cf3a1406879c729936d98b4`）。
- `runtime_result.json`：23,307 B，SHA-256 `890c1c1d9b7e7a6a0bd5abe9d49aa3285b9997903e5e4a6ee2f1291cd01fd3ef`。
- `v56-runtime-manifest.csv`：10,599 B，SHA-256 `b54c66db8a59696333970d17d10bc465946498ec2b25b7a2fbb745568a415fbc`。
- `v56-evidence-runtime.zip`：1,117,389 B，SHA-256 `7e3cdc84c16ece9ecddb7b99af9f2b7ee3fa7e4412753bf3227c4d9688656c9c`（110 项）。

## 下一步（v57）

- 在 `fairladyRamBlockStrategy()` 中对 `buf_dataptr(bp)==0` 调用 `buf_map(bp, &map)`，用映射后的地址执行 `readWriteRaw()`，结束后 `buf_unmap(bp)`；增加 map 失败标签 `S6.27 RBM ...` 与 RWB `p/m` 遥测。
- 更新 CI 静态门禁标记，推送重新构建；完成静态核对与一轮 RAM-only 实机，观察 Data 读写是否恢复、launchd/基础用户态是否继续推进以及新的阻塞点。

## 边界

全程 RAM-only；未改 GPT、未重写 unixnu、未 flash/erase、未持久化 set_active；未改厂商 PE32、未手改 kernel.json/payload.json 资格；未进桌面，未验证正式显示交接或触控；数据持久化窗口仍由 `sheng-data-persist=2` 路径触发，不涉及分区改写。