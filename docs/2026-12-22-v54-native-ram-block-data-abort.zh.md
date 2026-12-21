# v54 NativeRamBlock 可写 Data 卷与 /private/var 挂载（实机 data abort）

## 结论

v54 把 NativeRamBlock 编入内核并新增 patch 0020：在 `load_init_program()` exec launchd 前，用 `native_ram_block_volume_seed()` 发布 44 GiB packed Data seed 的 `/dev/disk5` 可写 IOMedia，再 `kernel_mount("apfs", ..., "/private/var", ...)` 挂 OwnerData 卷（UUID `84B04338-2588-44B8-BDA2-55C4059A3D60`）。

v54 完成一次 RAM-only 实机，**未通过**：4.36s 触发 kernel data abort。根因不是 Data/APFS 本身，而是 v54 新加的 `NativeRamBlock::fairladyRamBlockStrategy()` 的 IOLog 格式串有两个 `%s` 但只传一个字符串，第二个 `%s` 把 block number `0x35b8` 当指针解引用，在 `___doprnt` 的 `ldrsb [x24,x26]` 崩掉，掩盖了原始 store/Data 写错误。

## 构建与产物

- 代码提交：`117ae2b077a177e60317e25fc94b1552b4bd51d87`（父 `96979ea`）。
- CI `xnu.yml` run `50872038002` success，artifact `fairlady-xnu-76`。
- kernel.macho：138,733,008 B，SHA-256 `cba7d5220e902f3cf6c110590569751e95aec636576147a2a29f72fe67a8d3f8`。
- firmware `Mu-fairlady-v54.img`（v11 复用）：3,313,664 B，SHA-256 `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`。
- payload `Mu-fairlady-payload-v54.img`：188,743,680 B，SHA-256 `44764e42a9c68a77737980d8f67806769d72c36534764e0111d42dfb779eb14e`。
- 静态门禁：TOML/YAML OK，`test-adt.py` 6 tests OK，`test-upstream.py` 6 tests OK，`validate_fairlady_config.py` 全 PASS。

## 实机结果（2026-12-22 03:09:10–03:10:18 Asia/Shanghai）

- 仅 RAM-only：v11 固件 `fastboot boot` → `fairlady-uefi` 27.2s → stage 5.351s → `oem ramdisk` 0.035s。
- 2.02s 首份 live-log 1728 B；4.36s 检测到 PANIC，7.70s resident loader `oem reboot` 成功，19.91s ADB 回到 Flyme，captures=11。
- live-log 004：`owner=2 heartbeat=825 stage=645 stage_count=477 panic=1 fault=115 banner=1`；`stage_label=S6.27 SIGS_OK`；`substage=` 空；`panic_reason=Kernel data abort. at pc 0xfffffff00e397228, lr 0xfffffff00e3965a8`；fault kind=1 result=5 ESR `0x96000005` FAR `0x35b8` SPSR `0x82400204`；`last_label=/var/db/timezone/localtime (stale stack pointer)`。
- 屏幕：STG=S6.45、REASON KERNEL DATA ABORT AT PC...；早期苹果标/进度条仍为占位 LOGO MODE。未进锁屏/桌面，未做显示/触控验收。

## 证据归档

- `v54/evidence-v54/console-v54.log`、`fastboot_v54.log`、`payload-v54.json`、`run-v54.ps1`、`build-payload-v54.log`、`verify-v54.log`。
- 9 份 live-log `v54_live_log_001_2p0s.txt` … `v54_live_log_009_7p5s.txt`。
- 2 份截屏 BMP 与转出 JPG：`v54_screen_001_2p0s.{bmp,jpg}`、`v54_screen_004_4p4s.{bmp,jpg}`。
- `runtime_result.json`、`v54-runtime-manifest.csv`、`v54-evidence-runtime.zip`。

## 下一步（v55）

- 修复 `fairladyRamBlockStrategy()` IOLog 参数匹配（16 格式符/16 参数），保留 `FAIRLADY XNU V54 DATA_STORE` 门禁子串并追加 v55 遥测。
- 在 `NativeUfs.cpp` 记录实际 store failure op/result/ocs/scsi/sense/protocol；`NativeRamBlock` 解锁后写 `S6.27 DST ...` / `S6.27 RWB ...` 到 substage_label + 持久 label copy。
- host write FUA 失败时清 FUA 重试一次并 `hostSyncCache()`；重跑 payload/静态门禁并只做一轮 RAM-only 实机，取完整 panic_reason 与真实 Data 写错误。

## 边界

全程 RAM-only；未改 GPT、未重写 unixnu、未 flash/erase、未持久化 `set_active`；未改厂商 PE32、未手改 kernel.json/payload.json 资格；失败日志原样归档。数据持久化窗口写由 `sheng-data-persist=2` 配置触发，不涉及分区改写。