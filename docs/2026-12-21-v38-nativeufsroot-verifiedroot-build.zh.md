# OnePlus 15T / PLZ110（fairlady，SM8850）v38 NativeUfsRoot + VerifiedRoot 内核与最终 payload 构建报告

日期：2026-12-21
范围：OnePlus 15T / fairlady / PLZ110 / SM8850，Flyme 12.7 基线，UniXNU iOS 26.6.2 23G90（source-only XNU 12377.121.6）
本版状态：**v38 已完成独立 RSA-3072 owner key 三窗 VerifiedRoot 策略、NativeUfsRoot/VerifiedRoot 内核接线、CI 构建与静态资质（`loadable/runtime_qualified/instruction_relocation_complete = true`）、以及本地 180 MiB 最终 payload 组装与离线门禁；尚未进行 v38 实机启动，设备写入仍保持 v37 状态未重跑。**

## 1. v38 VerifiedRoot 策略（独立 owner key）

- **密钥**：独立 RSA-3072 owner key 在仓库外 `/home/user/build/v38-owner-key/owner-private.pem`（0600，2488 B）；仓库/CI 仅含公钥 `v38/verified-root/owner-public.pem`（625 B）与 VerifiedRoot `trusted-key.bin`（395 B，前缀 `VROOTKEY`）。**私钥未提交仓库、未上传 release、未进入 CI 日志/产物。**
- **公共 anchor**：`trusted-key.bin` SHA-256 `d540675df7c6ebbe5128969bf396032b6c4a5c283d355c0ced7e847e204a3dc7`；内核内 `_verified_root_key` 与 `verification.json` 匹配，前缀校验通过。
- **三窗策略**（由上游 pin 缓存 `kits/VerifiedRoot/tools/manifest.py` 生成；物理窗顺序 OS → SystemOS → AppOS）：

| 窗口 | 镜像大小 (B) | blocks | 卷 UUID | manifest (B) | manifest SHA-256 | hash_table_sha256 |
|---|---:|---:|---|---:|---|---|
| OS | 9,758,048,256 | 2,382,336 | `8B502F54-95FA-40D0-B5CC-2CEFA737DFD0` | 76,235,296 | `1eff0a5c790a0e0396ef6163a36da8cd969a4e04215baa57a0d752767778fcab` | `a113d92b9aee5cb272607d96df53231206f96ecdf9c06f977dae17e9f5e312d9` |
| SystemOS | 5,261,754,368 | 1,284,608 | `FD6A9957-3B99-47DB-952F-93A5416D29BF` | 41,108,000 | `818073cf8d70d2a58b2dd4abdd4b387bc1cf46a40243b4c5b1178026bbe232ce` | `8749467bd32d49f3d482bf77f03f4a285e6b370b777ed7d9e1716a22d198d0ab` |
| AppOS | 14,680,064 | 3,584 | `F2C65B37-30C1-45E3-90C2-C2D898AF8F36` | 115,232 | `428d970d54f4c2f94eaf76f8c16862d2a0a9acb44e798d9f143689343c8520b3` | `2ca8a9985a66531a7615651aba1dc921f9f4b98d8106567c05421114722c3e1d` |

- 三窗 image SHA-256 与 v37 SHNGROOT manifest 三窗一致；release `v38-verified-root-data`（`https://github.com/luuuzzzz/UniXNU-fairlady/releases/tag/v38-verified-root-data`）仅上传三份 `manifest-*.bin` 与 `trusted-key.bin`，匿名下载校验通过。
- `v38/verified-root/verification.json`（约 7 KB，SHA-256 `5f0be01adc6e1bb72ee9e9bfd051386ac3c040befc80eb528a5f5a272c2bd16b`）固定 owner key、三窗指针、root-matching、fairlady 匹配路径与最终 payload build contract。
- `/chosen/root-matching` XML plist 171 B（含结尾 NUL），SHA-256 `47c220290784500c25f0105884a3dd435aef40926c82d454c6721a4dae72d7ad`，选 OS 卷大写 UUID `8B502F54-95FA-40D0-B5CC-2CEFA737DFD0`；与三窗 UUID/策略一致。
- fairlady ADT 无 `/ufshc` 节点；不合成假节点。`NativeUfs` 第一条 `IOPlatformDevice` personality 匹配不到，实际匹配路径为 `KernelConfigTables` 中挂在 `IOPlatformExpertDevice` 上的 `NativeUfsRoot` personality（`IOClass=NativeUfs`、`IOMatchCategory=NativeUfsRoot`、`IOProbeScore=500:32`）。

## 2. 内核源码接线与静态资质

- 新增 `xnu12377/files/bsd/dev/fairlady/{verified_root.h,verified_root.c,verified_root_xnu_crypto.c,VerifiedBlockPolicy.h}`，更新 `NativeUfs.cpp` 与 `xnu12377/patches/0012-fairlady-v38-nativeufsroot-verifiedroot.patch`。
- `tools/gen-verified-root-inputs.py` 生成汇编输入：`.section __DATA_CONST,__const` + `.incbin` 三份 manifest/key，导出 `_verified_root_manifest_*`、`_verified_root_key`、`_verified_root_policies`（3 个 `.quad`）、`_verified_root_policy_count = 3`；`bsd/conf/files` 登记 `verified_root.c`、`verified_root_xnu_crypto.c`、`verified_root_inputs.s`。
- `tools/build-fairlady-xnu12377.sh` 注入 `-DXNU_NATIVE_UFS=1 -DNATIVE_VERIFIED_BLOCK=1 -DNATIVE_VERIFIED_BLOCK_MULTI_POLICY=1`。
- `board.toml` `kernel_args`：`-v serial=0 debug=0x14e cpus=1 kt_fixed_zones=240 sheng-data-persist=2 -no_slto_panic native-ufs-root=1 native-ufs-diagnostics=1`；最终 `unixnu.toml` 同步为同一参数（initrd `Payloads/owner-data-44gib.dbr`，无 `rd=md0`）。
- **CI run55 完整成功**（commit `0ceafca`，head `0ceafca4634343535da0f1e59eded5e7d7a06fd5`，run id `50675397840`，steps 12/13/14/15 全 success；step13 输出 `kernel=138663856 bytes, CI staging payload=188743680 bytes`、`payload ADT GIC verified: ... adt_sha256=929070b8fb50e27dbd6e97602e2ad1bff71999d4a5b9d6b16cb2c17dcfa437f3`、`v38 VerifiedRoot verify: owner RSA-3072 anchor sha256=d540... policies=3 ... /chosen/root-matching XML sha256=47c220...; fairlady ADT has no /ufshc`；artifact `fairlady-xnu-55` id `17386447325`）。`0ceafca` 仅修改 workflow 门禁脚本与归档，内核源码与 run54 相同；最终 payload 使用已下载并逐字节校验的 run54 `kernel.macho`（SHA-256 `8d3d9227...4af9`）。
- **CI run54 内核产物**（commit `371cc15`，artifact `fairlady-xnu-54` / id `17385582271`）：
  - `kernel.macho` 138,663,856 B（约 132.24 MiB），SHA-256 `8d3d9227cca08bbed1d3d5397459b2a264287acae09f74f7069ee84e87954af9`。
  - `kernel.json` SHA-256 `51c45a785db2f29f449a15202fa66d92106029fa92bdb9810dbf155748e8f5f8`：`loadable=true`、`runtime_qualified=true`、`instruction_relocation_complete=true`、`device_runtime_tested=false`；`zero_undefined_symbols=true`、无 dyld fixup/外部重定位。
  - v38 marker 全部命中（含 `FAIRLADY XNU V38 NATIVEUFS_ROOT_VERIFIEDROOT`、`NativeUfsRoot`、`'IOMatchCategory' = NativeUfsRoot;`、`policy envelope invalid`、`policy count invalid`、`duplicate capacity-matching policy`、`no capacity-matching policy`、`owner signature and hash table`、`read block integrity`、`root window service start`、`signed window identities`），`v38_missing_markers=[]`。
  - 静态 VerifiedRoot 检查：必需符号全存在，`policy_count=3`，`_verified_root_key` SHA-256 匹配 anchor，三份 embedded manifest 位于 `__DATA_CONST` 且 SHA-256/bytes/header UUID/header image_bytes 全部匹配，`policy_table_exact=true`。

### 2.1 CI 失败演进与修复（失败日志均保留）

| run | 关键失败 | 处理 |
|---|---|---|
| 50/51 | `NativeUfs.cpp` 中 `vm_map_protect` 未声明 | bsd 编译上下文显式 `extern "C"` 声明后修复 |
| 52 | 链接缺 `_boot_progress_poll`（未定义 weak 声明不受 arm64 XNU ld 接受） | 删除 weak 声明及调用；日志归档 `gh-run-52-failed/` |
| 53 | step12 qualification 仅缺 `policy selection`：`gRootDiagnostic.stage = "policy selection"` 是死存储，被 Clang 优化掉 | qualifier 与 workflow marker 改为真正在失败返回前存活的 `policy envelope invalid`；归档 `gh-run-53-failed/` |
| 54 | step12 构建/qualification/staging payload 全部成功；step13 校验脚本 `hashlib.sha256(payload)` 对 `Path` 调用导致 `TypeError: object supporting the buffer API required` | 改为 `payload.read_bytes()`；归档 `gh-run-54-failed/` |
| 55 | 使用 `0ceafca` 最终门禁修复重跑，**steps 12/13/14/15 全部 success**（run id `50675397840`，run_number 55，head `0ceafca4634343535da0f1e59eded5e7d7a06fd5`，created 2026-12-20T20:22:57Z，updated 20:40:16Z，artifact `fairlady-xnu-55` id `17386447325`）；step13 上游 payload schema、kernel_args、trustcache/Data seed pins、ADT GIC/ranges、root-matching、无 `/ufshc`、CI staging 无 sidecar 占位断言全通过 | 日志归档 `gh-run-55/`；完整成功 |

> 失败日志本地保留：`gh-run-52-failed/actions-xnu-run52.log`、`gh-run-53-failed/actions-xnu-run53.log`、`gh-run-54-failed/actions-xnu-run54.log`（`.log` 因仓库 `.gitignore` 未入库，`run.json` 已入库）。所有门禁均未绕过。

## 3. 最终 v38 payload 组装与离线门禁

- 工具：`tools/build-fairlady-payload.py`（本地离线组装；CI staging payload 是上游 `./unixnu build payload` 的无 sidecar schema，不等同于最终 payload）。
- 输入：`v38/kernel/kernel.macho`（run54 内核）、`v38/payload-root`（`UniXNU.efi`、`Payloads/DarwinBoot.efi`、v38 `unixnu.toml`）、`v37/data-seed/owner-data-44gib.dbr`、`v33/fairlady-trustcache.bundle`。
- **最终产物**：`v38/Mu-fairlady-payload-v38.img`
  - 大小 188,743,680 B = 180 MiB（`within_board_size_mib=true`、`within_180mib_limit=true`、`within_fastboot_limit=true`；绝对上限 188,743,680 B；fastboot 上限 268,435,456 B）。
  - SHA-256 `9f0df4dd89ce75062716a8e68e082020b128eb2ab3a41a8f5c1554613eda2835`。
  - content bytes 139,971,340；`kernel_macho` 138,663,856 B SHA-256 `8d3d9227...4af9`；`kernel.macho.adt` 11,604 B SHA-256 `6e1d7ea4f7d0a9f3ac71571965a0bf2f5cc1c3388581b0475e0dac7a2080640e`；`unixnu.toml` SHA-256 `833ae9bfc1b6ebeeb670390aaff6853cb603b97052652ea297939ab85ff84e73`。
- **保留 sidecar**：
  - Packed Data seed：`EFI/UniXNU/Payloads/owner-data-44gib.dbr`，1,085,568 B，SHA-256 `de31befd12830db2f712dd5a7b6ffefb4f52795bd7588ce90c16dfe04bc1f6ed`，format `packed-dbrdisk1`，logical 47,244,640,256 B（44 GiB）；ADT `PackedRAMDisk=true`（16 B 占位）、legacy `RAMDisk=false`。
  - TrustCache：`EFI/UniXNU/Payloads/kernel.macho.trustcache`，89,080 B，SHA-256 `ff0ed48a9c18276919faa745dff17f01e4874f083f460a06fdc0aec47492ee1c`，`trustcache-v2-bundle`，3 modules / 3,708 entries；ADT `TrustCache=true`（16 B 占位）。
- **离线门禁**（`tools/verify-v38-final-payload.py`，rc=0，`verified=true`；日志 `v38/verify-final-payload.log`）：内建 FAT16 只读解析器校验 payload 大小/SHA、summary 与 board `kernel_args`、ADT memory-map、trustcache/Data seed pins、`unixnu.toml`、FAT 内 7 个文件集合与逐文件 SHA：
  - `EFI/UNIXNU/UniXNU.efi`
  - `EFI/UNIXNU/unixnu.toml`
  - `EFI/UNIXNU/PAYLOADS/DarwinBoot.efi`
  - `EFI/UNIXNU/PAYLOADS/kernel.macho`
  - `EFI/UNIXNU/PAYLOADS/kernel.macho.adt`
  - `EFI/UNIXNU/PAYLOADS/kernel.macho.trustcache`
  - `EFI/UNIXNU/PAYLOADS/owner-data-44gib.dbr`
- **ADT 校验**：`/device-tree/arm-io/gic`（compatible `arm,gic-v3`、reg `<0,0x10000,0x80000,0x200000>`、redistributor-stride `0x40000`、interrupt-controller `master\0`）、`/device-tree/arm-io/ranges = <0,0x17000000,0x280000>`、`/chosen/root-matching` 与 `verification.json` XML 完全一致（SHA-256 `47c22029...d7ad`）、无 `/ufshc`、CI staging ADT 不含 RAMDisk/PackedRAMDisk/TrustCache 占位断言保留。
- 门禁脚本修正：`verify-v38-final-payload.py` 初版把 `packed_ramdisk.inspect()` 返回的**逻辑稀疏盘身份哈希** `sha256` 与 `verification.json` 中固定的**编码文件哈希** `sha256`（`de31...`）直接比较，导致误报；已改为比较 `encoded_bytes/encoded_sha256` 与 pin（并保留 `bytes == logical_bytes`、packed/dense 检查），修正后通过。该修正不放宽任何大小/哈希断言。
- 归档：`v38/kernel/kernel.macho`、`v38/kernel/kernel.json`、`v38/ci-staging-payload-54.img`、`v38/ci-staging-payload-54.json`、`v38/payload-v38.json`（SHA-256 `f129d049d213b8aa1db482469d1ff1e9eda49b904b42b133fd03d666b19c254c`）、`v38/build-payload-v38.log`、`v38/verify-final-payload.log`。

## 4. 边界与下一步

- **本轮未做**：未重跑 GptMaint / M2，未写 GPT/`userdata`/`unixnu`/NVRAM，未 flash/erase，未改 xbl/abl/引导链/厂商 PE32，未改 v11 `Mu-fairlady.img`，未持久化 `set_active`，未执行 `F:\beifen\Image\fastboot.bat`。
- v37 写盘与整根回读校验仍有效（root SHA-256 `3e3712a29478b111a36500d7c019e186a5b267626140a577fa44c80468b921ee`）；v37 RAM-only 失败照片（`S6.04 IOFINDBSD_WAIT_TIMEOUT / FAILED TO MOUNT ROOT DEVICE`）保持不变，根因由 v38 接线针对修复，但**尚未实机证明挂根**。
- 保留 v31 已确认结论：v31 曾到 `S6.20 PRE_LOAD_INIT_PROGRAM`，随后 AppOS 缺 `/sbin/launchd` 报 errno 2；XNU 缺 DWC3/eUSB2 USB 驱动列为后续外设待办，不阻塞 launchd。
- **下一步（待用户确认实机）**：先强重启回 Flyme 12.7 并只读确认 ADB/fastboot 在线；仅做 RAM-only 启动 v11 `Mu-fairlady.img` + v38 payload（`fastboot boot` → `fairlady-uefi` → `stage` → `oem ramdisk`），保存主机 fastboot 日志并拍清完整屏幕摘要（特别关注 NativeUfsRoot 是否匹配、`policy`/`owner signature` 阶段诊断、是否越过 S6.04 到挂根/S6.20/launchd）；首轮可能暴露 fairlady GCC UFS GDSCR/时钟分支偏移或 DWC3/eUSB2 外设缺口，均按屏幕诊断停点记录，不把静态资质当作实机成功。任何新的设备写盘仍需另行批准；若下次运行 GptMaint，必须拍到返回前完整屏幕摘要并保存主机 fastboot 日志。
## 5. 双端同步校验

- **同步包**：`v38/v38_docs_sync_20261221.tar.gz`，421,175 B，SHA-256 `a11477a2eaf5ef87781906ba7fe542f046b22d086faeddbb4483bbacedde9e20`；CDN `https://aka.doubaocdn.com/s/2sHMUi2eEr`。
- **包内 14 个成员**：`docs/2026-12-21-v38-nativeufsroot-verifiedroot-build.zh.md`、`board.toml`、`porting.toml`、`tools/verify-v38-final-payload.py`、`v38/verified-root/{verification.json,owner-public.pem,trusted-key.bin}`、`v38/kernel/kernel.json`、`v38/payload-v38.json`、`v38/ci-staging-payload-54.json`、`v38/payload-root/EFI/UniXNU/unixnu.toml`、`gh-run-53-failed/run.json`、`gh-run-54-failed/run.json`、`gh-run-55/run.json`。
- **VM 端校验**：解包到 `/tmp/v38-sync-check` 后 14/14 成员 SHA-256 与仓库一致，mismatches=0；`validate_fairlady_config.py` rc=0，`test-adt.py` 6 tests OK，`py_compile` OK，`porting.toml` tomllib 解析 OK。
- **Windows 端状态（如实记录）**：已切换 LULUZ 环境核验，但该环境当前没有可用 PowerShell / computer_use 工具，无法自动下载解包到 `C:\Users\Administrator\WorkBuddy\2026-11-14-09-50-03\unixnu-fairlady`；Windows 端解包与二次哈希比对**尚未执行**，需用户手工下载 CDN 同步包解压或待在 Windows 主机执行。最终 180 MiB payload 与内核镜像仅保存在 VM 仓库（`.gitignore` 的 `*.img`/`*.macho`），未随文档同步包上传；Windows 实机前需另行传输并核对 SHA-256（payload `9f0df4dd...2835`、kernel `8d3d9227...4af9`）。
