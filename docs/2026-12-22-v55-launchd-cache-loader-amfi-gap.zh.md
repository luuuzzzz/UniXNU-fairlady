# v55 launchd 存活、launchd_cache_loader 缺 AMFI 与 Data 写路径新阻塞

## 结论

v55 修复了 v54 的 IOLog data abort，并扩大 store 遥测。完成一次 RAM-only 实机，**未进桌面**，但取得关键新证据：

- v54 的 `NativeRamBlock` data abort 已消失；`v55_live_log_002` 证明 Data store `attachStore` 成功进入 direct read-write 模式：`label=S6.27 DST st2 h0 g0/0`。
- launchd 已存活并拉起用户态 `launchd_cache_loader[23]`。
- 当前新停点：`launchd_cache_loader[23] exited -- exit reason namespace 7 subcode 0x1 description: Unable to find AMFI`，触发 launchd critical-exit panic。
- 独立新问题：`substage label=S6.27 RWB W b35c8 n4096 re00002c2`（`kIOReturnBadArgument`）；`native_ufs_store_fail_op` 为 0（无 `STF` 后缀），说明失败发生在 `NativeRamBlock::readWriteRaw` 入口参数检查，还没走到 `NativeUfs` store 写路径，具体哪一项需 v56 补字段确认。

## 根因取证（静态）

- 从 OS 卷提取的 `/usr/libexec/launchd_cache_loader` 是 APFS decmpfs 压缩 Mach-O arm64e（72,368 B，已解压至 `/tmp/launchd_cache_loader`）。
- `strings` 含 `AppleMobileFileIntegrity`、`AppleMobileFileIntegrityUserClient`、`Unable to find AMFI`、`Unable to connect to AMFI`、`cdhash: %s is trusted`，import `_IOServiceMatching`、`_IOServiceGetMatchingService`、`_IOServiceOpen`、`_IOConnectCallMethod`。
- capstone 反汇编确认：0x100000cf8 附近取字符串 `0x10000234a "AppleMobileFileIntegrity"` → `IOServiceMatching` → `IOServiceGetMatchingService`；失败打印 `0x100002363 "Unable to find AMFI"`；成功则 `IOServiceOpen(type=0)`，再 `IOConnectCallMethod(selector=6, scalarInputCount=1, scalarInput[0]=1, structureInput=20-byte cdhash, no output)`。
- annibale xnu-12377.121.6 只有 `xnu/files/libkern/amfi/miniamfi.c` 注册 in-kernel `amfi_interface_register(&miniamfi)`，没有发布 IOKit `AppleMobileFileIntegrity` IOService，因此 `IOServiceGetMatchingService` 返回 NULL，进程退出并触发 launchd panic。
- 参考 `refs/UniXNU-OnePlus-Ace5-349942/ios16/trust/GiuliaAMFI.cpp`：只读 AMFI IOKit 服务，从 `/chosen/memory-map` 的 `TrustCache` 读取物理地址/长度并拷贝校验，`AppleMobileFileIntegrityUserClient` selector 6 校验 20B cdhash 是否命中 v2 trust catalog。fairlady 的 `v33/fairlady-trustcache.bundle` 格式（89,080 B，modules=3，entries=3708）与 `giulia_trust_catalog.h` 一致。

## 构建与产物

- 代码提交：`16be842` + `66589f3`（HEAD `66589f33376c10064ddff681a34b9869636046fb`，父 `117ae2b`）。
- CI：首次 run `50881145051` 因 workflow 门禁仍要求 `FAIRLADY XNU V54 DATA_STORE` 而 v55 改为 V55 失败；修复为保留 `FAIRLADY XNU V54 DATA_STORE v55` 后 run `50882962747` success，artifact `fairlady-xnu-78` id `17473084010` size 235,893,277 B。
- kernel.macho：138,759,984 B，SHA-256 `14086a5beb9c77998c0d1c754df1fc81c4dc935e3c39584c2c89b86a7843199d`；`kernel.json` loadable/runtime_qualified/instruction_relocation_complete=true，`device_runtime_tested=false`。
- firmware `Mu-fairlady-v55.img`：3,313,664 B，SHA-256 `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`。
- payload `Mu-fairlady-payload-v55.img`：188,743,680 B，SHA-256 `a05e467b26dd68e84bf12bbd0f37831e008dde812ecc7b2726837157b5314879`；`verify-v55.log` `verified=true`。
- 静态门禁：TOML/YAML OK，`validate_fairlady_config.py` 全 PASS，`test-adt.py` 6 tests OK，`test-upstream.py` 6 tests OK。

## 实机结果（2026-12-22 04:22:26–04:23:35 Asia/Shanghai）

- 仅 RAM-only：v11/v55 固件 `fastboot boot` 0.260s → `fairlady-uefi` 27.2s → stage 5.310s → `oem ramdisk` 0.035s。
- 2.01s 首份 live-log（1633 B）；3.79s store attach 状态（4257 B）；4.98s 检测 PANIC（4372 B）；8.69s resident loader `oem reboot` 成功；21.44s ADB 回到 Flyme；captures=7。
- live-log 002（panic 前）：`owner=1 heartbeat=659 stage=645 stage_count=477 panic=0 fault=60`，`label=S6.27 DST st2 h0 g0/0`，无 store failure 后缀。
- live-log 003（panic）：`owner=2 heartbeat=825 stage=645 stage_count=477 panic=1 fault=115 banner=1`；`stage_label=last_label=S6.27 SIGS_OK`；`substage=0 sub_count=0 label=S6.27 RWB W b35c8 n4096 re00002c2`；`panic_reason= launchd_cache_loader[23] exited -- exit reason namespace 7 subcode 0x1 description: Unable to find AMFI`；fault kind=1 result=0，ESR/ELR/FAR/SPSR 全 0；`hk=115 vf_ok=79 vf_fail=0 fast_ok=36 recover_ok=0`；stage ring 末 #478 `PANIC CONFIRMED`。
- 截屏 JPG 目视确认 003 底部红条 `PANIC CONFIRMED`、`STG=S6.45 S6.27 SIGS_OK`，屏幕文本 `REASON LAUNCHD_CACHE_LOADER 23 EXITED -- EXIT REASON NAMESPACE 7 SUBCODE 0X1 DESCRI`（屏幕截断）；仍为苹果标/进度条占位 LOGO MODE。
- 未进锁屏/桌面，未完成正式显示交接/触控验收。

## 证据归档

- `v55/evidence-v55/console-v55.log`（SHA-256 `a0ce0a96...`）、`fastboot_v55.log`（`550766a1...`）、`payload-v55.json`、`run-v55.ps1`（`c5280b91...`）、`build-payload-v55.log`、`verify-v55.log`、`validate-v55.log`。
- 5 份 live-log `v55_live_log_001_2p0s.txt` … `v55_live_log_005_7p9s.txt`。
- 2 份截屏 JPG 及 raw BMP：`v55_screen_001_2p0s.jpg`（358,836 B）、`v55_screen_003_5p0s.jpg`（160,886 B）；raw 原始 BMP 在 `raw/v55/`（001 SHA `4ba27a21...`、003 `2106856e...`）。
- `v55-runtime-raw.zip` 94,978 B SHA `48972104...`；`runtime_result.json` 10,943 B SHA `69e6826b...`；`v55-runtime-manifest.csv` 17 行 SHA `65abcdb2...`；`v55-evidence-runtime.zip` SHA `887c5c39...`。

## 下一步（v56）

- 新增最小只读 IOKit `AppleMobileFileIntegrity` IOService（IOResources personality）与 `AppleMobileFileIntegrityUserClient`：启动时从 `/chosen/memory-map` 读 `TrustCache` 物理地址/长度，校验边界并拷贝现有 v33 v2 trustcache bundle，selector 6 校验 20B cdhash；不弱化或跳过任何信任/门禁检查。
- 在 `NativeRamBlock::readWriteRaw` 入口失败时补充 raw/capacity/online/count/block 遥测（并保留 STF 优先不被 RWB 覆盖），定位 `0xe00002c2` 触发条件；若为可修复的参数问题做最小修复。
- 构建 v56，静态门禁/反汇编核对后只做一轮 RAM-only 实机，观察 launchd_cache_loader 是否越过 AMFI 及下一阻塞。

## 边界

全程 RAM-only；未改 GPT、未重写 unixnu、未 flash/erase、未持久化 set_active；未改厂商 PE32、未手改 kernel.json/payload.json 资格；失败日志原样归档。数据持久化窗口由 `sheng-data-persist=2` 路径触发，不涉及分区改写。