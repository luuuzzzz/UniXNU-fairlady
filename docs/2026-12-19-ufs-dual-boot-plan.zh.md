# fairlady（OnePlus 15T / PLZ110）UFS 双系统写入方案（待批，不执行）

日期：2026-12-19（VM + Windows 只读核查；**未写任何内置存储、未改 GPT、未 flash/erase**）
设备状态：最新更新见 **§10（Flyme 12.7 adb 只读采集、fastboot getvar all、v20 RAM-only 到 S4）**。§1–§9 保留此前静态/受限采集历史；本文所有分区方案仍为待批、未执行，真实 GPT LBA/UUID 仍未取得。

## 1. 已确认的 15T/PLZ110 存储事实（仅静态）

来源：`BoardConfig.mk` / `fstab.qcom` / PLZ110 OTA payload 清单 / 既有 porting.toml；不是本次 live GPT 读取。

| 项 | 数值 | 备注 |
| --- | --- | --- |
| 型号/代号 | PLZ110 / fairlady（Kaanapali / SM8850） | `adb devices` 本次空 |
| 物理 UFS 总容量 | **待只读采集** | 未拿到 `/proc/partitions`、`lsblk` 或 `sda` 容量；不得按网上规格猜 |
| `userdata` 配置大小 | 232,843,702,272 B ≈ 216.85 GiB | BoardConfig `USERDATA` |
| `super` | 18,136,170,496 B ≈ 16.89 GiB | 动态分区 system/system_ext/product/vendor/vendor_dlkm/system_dlkm/odm 所在 |
| `boot_a` / `boot_b` | 各 100,663,296 B | `fastboot getvar partition-size:boot_a = 0x6000000`；当前 `current-slot=a`、`slot-count=2` |
| `vendor_boot` / `dtbo` / `init_boot` / `recovery` | 100,663,296 B / 25,165,824 B / 8,388,608 B / 104,857,600 B | BoardConfig 与 PLZ110 OTA 成员对应 |
| 文件系统 | `userdata` F2FS；`metadata` F2FS；动态分区 ext4/erofs；boot 等为 raw emmc | 参考 K90 的 `/data` 经 dm-default-key 加密，裸分区读不到 f2fs 超级块；fairlady 是否加密待只读核对 |
| 当前 GPT 全表 | **未采集** | `board.toml [userdata]` 已删除 sheng 占位并标 unresolved；不得写入 |

只读采集命令（设备连上后执行；**不写设备**）：`adb shell lsblk -b -o NAME,SIZE,TYPE,FSTYPE,PARTN,START`、`adb shell cat /proc/partitions`、`adb shell 'ls -l /dev/block/by-name /dev/block/platform/*/*/by-name 2>/dev/null'`、必要时只读 `dd` 主/备 GPT 头（512 B×34 + 末尾 33 扇区）存到 PC 供解析；不执行 `dd` 写分区。

## 2. 参考方案里的 darwin 卷是“重新分区”，不是稀疏文件

参考报告 §7（K90/warsaw）：`userdata-dual-carve.py --root-gib 16 --var-gib 104` 在 Android `/data`（F2FS）末尾缩容，腾出 16 GiB + 104 GiB，然后重写 GPT，最终：

- `darwin`：16 GiB（参考 `sda35`）
- `darwin_var`：103.969 GiB（参考 `sda36`）
- `darwin_nvram`：32 MiB（参考 `sda37`）

要点：这是**真实 GPT 新分区 + F2FS 缩容**，不是 sparse file；F2FS 缩容单向、GPT 主备表写入中途断电会造成不一致。参考设备 K90 的 userdata 切片 512.4 GB，fairlady 的 `USERDATA` 只有约 216.8 GiB，三个新分区合计约 119.999 GiB，账面上还剩约 96.8 GiB 给 Android `/data`（实际还可分配量需扣除 F2FS 元数据/对齐/`super` 等；必须只读解析真实 GPT/free space 后才能定 LBA）。

## 3. 对 Android、双启动的影响

- **影响**：缩小并重写 `userdata`/GPT；F2FS 原地缩容及新分区格式化会影响 Android 数据（缩容本身可能保留现有数据，但任何 GPT/分区改动都属于高风险，必须先做完整备份和回滚演练）。`super`、boot、modem、persist 等不在参考缩容范围内，但 GPT 重写会影响整盘分区表，所以 GPT 头尾必须双份备份。
- **能否双启动**：参考路线支持双系统：Android 留在 slot a；iOS loader 封到 `boot_b`，`fastboot set_active b` 进 iOS，`fastboot set_active a` 回 Android；也可用 `misc.img` 修复槽位控制块。fairlady 有 `slot-count=2`、`boot_b` 大小与 `boot_a` 相同，**具备槽位条件**；但 fairlady 自己的 iOS loader/根/APFS 尚未构建或实机验证，所以只能说“参考路线可行、fairlady 尚待实机验证”，不推断当前可启动。
- **注意**：参考报告明确记录过切槽/`oem android` 把 `misc` 控制块弄坏后刷原厂 `misc.img` 恢复的案例；操作前保留 `misc` 和两个槽位 boot/vbmeta 的原厂备份。

## 4. 备份清单（执行任何写操作前必须全部完成）

按“不可重生优先、双份异地 + SHA-256”的原则：

1. **GPT 头尾**：主 GPT（LBA 1–33，含主头+主表）和备份 GPT（盘尾 33 扇区），各自 `dd` 回读并比对 CRC/表项一致。
2. **完整分区表导出**：只读 `sgdisk --print`/`parted unit s print` 文本+二进制，与 GPT 表逐项校验；记录每分区起始 LBA、结束 LBA、类型 GUID、唯一 GUID、名字、flags。
3. **九个关键小分区**（参考清单，fairlady 按实际 by-name 核对）：`boot_a`、`boot_b`、`init_boot_a/b`、`vendor_boot_a/b`、`dtbo_a/b`、`vbmeta_a/b`、`vbmeta_system_a/b`、`misc`、`metadata`（参考报告为 `init_boot_ab`、`vm-bootsys_ab`、`vendor_boot_ab`、`dtbo_ab`、`vbmeta_ab`、`vbmeta_system_ab`、`misc`、`metadata`、`boot_ab`；fairlady 是否也有 `vm-bootsys`、A/B 命名需读 by-name）。
4. **额外 fairlady 关键分区**：`persist`、`oplus_sec`、`modem_a/b`、`vendor_boot` 实际槽位、`xbl_config`、`uefi`（如可由 fastboot/OTA 恢复则记录来源与哈希）；`userdata` 若不能整盘备份，至少备份 GPT/关键分区并确认 PLZ110 OTA 可全量重装，最好对 `/data` 做用户数据备份（应用/媒体）到 PC。
5. **原厂固件包**：ColorOS PLZ110 OTA zip（`D:\1a2b7724aaf24cc4a49f4cf0096ad6dd.zip`，9,588,647,825 B）与 `D:\images` 已解包分区镜像；**目前不是已核验的完整恢复包**（没有 EDL/firehose/rawprogram 或完整 fastboot ROM 清单；需另行下载/校验 PLZ110 完整 fastboot/EDL 恢复包并确认 `misc/super/userdata` 等可恢复）。报告记录参考用同版本官方 fastboot ROM 做最小恢复（只刷 9 个关键分区，不动 super/userdata）。
6. **校验与双份**：备份清单逐文件 SHA-256，本机 + VM/移动盘两份；恢复步骤先在纸面/副本演练，写入前二次确认。

## 5. 回滚步骤（仅在已获批准、且备份全部校验通过后执行）

1. **未写之前中止**：不做任何操作，设备保持 Android。
2. **仅 GPT 写坏、尚未动分区数据**：用备份的主 GPT（LBA 1–33）和备份 GPT（盘尾）回写，`sync`/`fsync`，三处回读 CRC 一致；重启进 Android；若槽位异常，刷回备份 `misc.img`，`fastboot set_active a`。
3. **F2FS 缩容已完成、未写 iOS**：先回写原 GPT（主备）并恢复 userdata 备份/原厂 userdata 镜像；若无法恢复原 userdata，按官方 PLZ110 fastboot ROM/OTA 刷回 `userdata`、`metadata`、关键小分区并格式化 userdata（会清数据，需事先确认）。恢复后 `fastboot set_active a`。
4. **已写 darwin 后想回 Android**：`fastboot set_active a` + 刷回原厂 `boot_a`/`misc`；若要彻底抹除 iOS，回写原始 GPT 并恢复原 `userdata` 大小/内容（或使用原厂 ROM 重刷 userdata），删除三卷。
5. **最坏情况**：进入 EDL/fastboot 官方恢复包流程（本机当前仅有 OTA zip + 解包镜像，需先补齐并验证完整恢复包）；不能只靠口头确认，需记录每步回读哈希。

## 6. 当前结论

- **未执行任何内置存储写入或分区修改**；设备本次未连接，GPT 物理容量/全表仍待只读采集。
- 参考三卷是重新分区（F2FS 缩容 + GPT 重写），不是稀疏文件；fairlady 的 userdata 约 216.8 GiB 在容量上可容纳约 120 GiB 新卷，但 LBA/UUID/剩余空间必须只读解析 GPT 后才能定。
- Android 会受影响，存在双启动路线（boot_b + slot 切换），但 fairlady loader/iOS 根未完成、完整 PLZ110 恢复包未核验，所以当前状态是**“方案与前置条件已列出，禁止执行，等待备份与二次确认”**。

## 7. 2026-12-19 本地恢复包核验更新（仍无设备连接，未写任何分区）

对 Windows 本地现有包逐项检查（仅读取目录/zip 清单/包内 manifest，不执行恢复）：

| 文件/目录 | 结论 |
|---|---|
| `D:\OnePlus15T_Flyme12.7_V3-ByAcceChen_1213.zip` | 第三方移植 Flyme ROM；包内 manifest 明确 `firmware_included=false`，只有系统/product/vendor/odm/boot/init_boot/vbmeta 等镜像，不含 XBL/modem 等底层固件；**不是完整恢复包/官方回滚包** |
| `D:\OnePlus15T-Flyme12.7-V2-1204.zip` | 同上，第三方移植 Flyme ROM，无完整底层固件；**不是完整恢复包** |
| `D:\1a2b7724aaf24cc4a49f4cf0096ad6dd.zip` | 官方 ColorOS 17 / PLZ110 11.C.18 / Android 17 OTA 包，OTA payload 形态；**不是 EDL/firehose/完整 fastboot ROM** |
| `D:\ColorOSData\10010111_25821_PLZ110_11_A_OTA_0330_all_GxJF1n_online.ozip` | 约 10.55 GB 官方 ColorOS/OnePlus OTA payload 包（ota-type=AB、wipe=1、ota-downgrade=yes 类元数据）；仍是 OTA 形态，**不是完整 EDL/fastboot 回滚包** |
| `D:\images` | OTA 解包得到的镜像目录；不能当作已验证的完整恢复方案 |
| `F:\beifen\Image` | 163 个 `.img`（约 8.22 GB，日期 2026-10-24）与 `fastboot.bat`；本地旧分区备份，但无 SHA-256 清单、未见完整校验/全分区覆盖证据，**不能当作已验证完整恢复包** |
| `D:\备份` | 应用备份，不是 ROM/恢复包 |
| PLZ110 官方 EDL/firehose/完整 fastboot 回滚包 | **在已搜索目录中未找到，状态：未就绪** |

结论：**Flyme 12.7 现有包均非完整恢复包，PLZ110 官方完整回滚包未就绪**。完整备份清单/回滚步骤仍以上文 §4/§5 为准；在补齐并校验官方恢复包、完成 GPT/关键分区/userdata 备份且获得用户二次确认前，禁止任何内置存储写入、重分区、格式化、`flash/erase` 或 `set_active` 持久化。

### 7.1 设备连接后的只读采集工具

- `tools/read_live_gpt_readonly.py`：只通过 adb 只读命令读取 `getprop`（model/build/slot）、`/proc/partitions`、`/dev/block/by-name`、`userdata` symlink、`/sys/block/*/size`、`df -k /data`、`lsblk`、`blockdev --getsize64`，并尝试只读 `dd if=<block> bs=512 count=34` 解析主 GPT（含 CRC32/GUID/分区名/LBA/字节数）。不调用 fastboot、不运行任何写命令；若权限不足在 JSON 记录限制，不伪造 LBA/UUID。成功并人工复核前，`board.toml [userdata]` 保持 sheng 占位值并继续禁止用于写入。
- `tools/analyze_v19_capture.py`：只读本地捕获目录，解析 `v19_oem_log_*.txt` 的最后非空行、panic/寄存器/启动 marker、`fastboot_v19.log` 与 BMP 截图统计，输出 JSON；不会推断设备已运行。`oem screenshot` 只是 UEFI GOP 缓冲快照，XNU 苹果标/panic 必须以实体屏照片为准。

### 7.2 当时未执行项（历史；设备已于 §10 重新枚举并只读执行）

- 设备当时未连接，未读取 live GPT/分区表/容量/剩余空间/slot；`board.toml [userdata]` 未改为真实 LBA/UUID。
- 未运行 `v19/run-v19.ps1` 或任何 fastboot/adb 设备命令；未写 UFS。


## 8. 2026-12-19 12:15Z Flyme 12.7 live 只读采集结果（受限，仍禁止写）

- 设备 `3B164G01TZH00000`（PLZ110 / OP64DDL1）已回到 Flyme 12.7.0.0A（Android 16，slot `_a`，shell uid 2000，`ro.debuggable=0`），adb 只读采集脚本已执行，结果保存在 Windows repo `v19/live-gpt-readonly.json`（15,974 B）；该 JSON 尚未同步到 VM。
- 可读：`/dev/block/by-name/userdata -> /dev/block/sda15`、完整 by-name 列表（`uefi_a->sde1`、`boot_a->sde12`、`dtbo_a->sde16`、`init_boot_a->sde31`、`recovery_a->sde28`、`super->sda14`、`userdata->sda15` 等）、`df -k /data` 1K-blocks=477,027,372（约 454.9 GiB）、Used=271,613,828、Available=205,282,472（57% used）、`ro.boot.slot_suffix=_a`、`ro.crypto.state=encrypted`、`ro.boot.verifiedbootstate=green`；cmdline 还确认 `AA616_P_7_A0020` 与 `synaptics-s3910`。
- 权限拒绝：`blockdev --getsize64 /dev/block/sda15`、`/sys/block/sda/size`、`/sys/class/block/sda15/size`、`/proc/partitions`、`/proc/device-tree/memory/reg`、`/sys/firmware/devicetree/base/memory/reg`；`/dev/block/sda15` 为 `brw------- root root`；`su` 与只读 `dd` 尝试全部权限错误，`gpt_entries=0`、`raw-gpt` 未生成。**真实 GPT LBA/UUID 仍未取得。**
- `board.toml ["userdata"]` 已删除 sheng 的 `first_lba=3094592/last_lba=64007162` 占位，改为 `status="unresolved-live-gpt-permission-denied"` + 上述可读事实（by-name、df 计数、lba_bytes=4096），不再包含伪造 LBA/UUID。后续需 root 或可读主 GPT 的只读方式；在取得并校验真实 LBA/UUID、完成备份与二次确认前，禁止 UFS 写入/重分区/`set_active` 持久化。
- 恢复包核验仍维持 §7：Flyme 12.7 两个 zip 是第三方移植 ROM（非完整恢复包），PLZ110 官方完整 EDL/fastboot 回滚包未就绪；未写任何内置存储。

## 9. 2026-12-19 只读 payload manifest 分区大小补充（设备未枚举；仍禁止写）

§9 记录当时（设备一度停在 v19 画面）的只读 payload manifest 补充；随后设备重新枚举，`fastboot getvar all` 与第二次 live GPT 只读采集见 §10。真实 LBA/UUID 仍未知，`board.toml [userdata]` 保持 `status="unresolved-live-gpt-permission-denied"`，无 first_lba/last_lba/uuid。

- 新增只读工具 `tools/read_plz110_ota_manifests_readonly.py` 与快照 `resources/fairlady-plz110-ota-manifests-20261219.json`（25,554 B，SHA-256 `507a2d004c163cc6979fa0e4c9ba896dc86fed8e16a43cbfe534bf1cb3fea0a5`），只读 zip 内 `payload.bin` 的 CrAU 头/manifest protobuf（不提取镜像、不碰设备）。
- 两份 ColorOS OTA manifest 的分区镜像字节大小（完整含 SHA-256 清单见 JSON）：ColorOS 17 `PLZ110_17.0.1.200(CN01)`（67 分区，zip 9,588,647,825 B）system 1,048,903,680 / system_ext 934,305,792 / product 168,960,000 / vendor 463,626,240 / odm 3,113,709,568 / boot 100,663,296 / init_boot 8,388,608 / vendor_boot 100,663,296 / recovery 104,857,600 / dtbo 25,165,824 / vbmeta 8,192 / vbmeta_system 4,096 / vbmeta_vendor 4,096 / xbl 1,183,744 / xbl_config 409,600 / uefi 2,797,568 / modem 367,001,600 / system_dlkm 14,503,936 / vendor_dlkm 52,613,120 / my_product 1,298,513,920 / my_stock 4,765,442,048 / my_region 7,258,112 / my_manifest 667,648 / vm-bootsys 284,999,680 / qtvm_dtbo 5,242,880；ColorOS 16 `PLZ110_16.0.9.400(CN01)`（69 分区，ozip 11,331,157,142 B，wipe=1）system 991,662,080 / system_ext 862,744,576 / product 9,207,808 / vendor 467,705,856 / odm 2,978,332,672 / boot 100,663,296 / init_boot 8,388,608 / vendor_boot 100,663,296 / recovery 104,857,600 / dtbo 25,165,824 / vbmeta 12,288 / vbmeta_system 4,096 / vbmeta_vendor 4,096 / xbl 1,183,744 / xbl_config 393,216 / uefi 2,797,568 / modem 367,001,600 / system_dlkm 14,221,312 / vendor_dlkm 146,305,024 / my_product 1,432,023,040 / my_stock 4,454,256,640 / my_region 7,053,312 / my_manifest 700,416 / vm-bootsys 284,999,680 / qtvm_dtbo 5,242,880。
- Flyme ROM manifest（只读 zip 内 manifest）：V3-1213（11,647,148,085 B，firmware_included=false）逻辑镜像 system 5,377,110,016 / system_ext 709,824,512 / product 1,870,835,712 / vendor 506,511,360 / odm 3,136,290,816，非逻辑/引导 vendor_boot 27,557,888 / init_boot 8,388,608 / vbmeta 65,536；V2-1204（11,640,911,437 B，firmware_included=false）system 5,381,292,032 / system_ext 709,885,952 / product 1,870,835,712 / vendor 506,511,360 / odm 3,136,290,816 / vendor_boot 27,557,888 / init_boot 8,388,608 / vbmeta 65,536，并引用 base firmware 的 boot 100,663,296 / dtbo 25,165,824 / system_dlkm 14,503,936 / vendor_dlkm 52,613,120 等保留分区。
- 注意：这些是 payload/manifest 中镜像文件大小与哈希，**不是 block 设备物理分区容量**，不给出 GPT LBA/UUID 或 userdata 物理几何；仅用于补全备份/回滚清单的最小镜像尺寸依据。两份 Flyme 包仍非完整恢复包（无底层固件），PLZ110 官方完整 EDL/firehose/fastboot 回滚包仍未找到/未核验；在完整备份+二次确认前禁止任何 UFS 写入/重分区/`set_active` 持久化。


## 10. 2026-12-19 13:19Z Flyme 只读采集、fastboot getvar all 与 v20 RAM-only S4 结果（仍禁止写）

- 设备重新枚举回 Flyme 12.7.0.0A（Android 16，slot `_a`，`3B164G01TZH00000`，PLZ110）；第二次只读采集 `v20/live-gpt-readonly-20261219-2.json`（16,244 B，SHA-256 `386f90e11856b668d10b04e10b40e07793742f064f2c57b2e9c6653c2a99e1ab`）仍为 `gpt_error=GPT read unavailable/permission denied`、`gpt_entries=0`、`userdata=null`、`slot_suffix=_a`；可读 `/dev/block/by-name/userdata -> /dev/block/sda15`，`df -k /data` 为 1K-blocks=477,027,372、Used=272,246,564、Available=204,649,736（58%）。**无真实 GPT LBA/UUID**。
- `adb reboot bootloader` 后 `fastboot getvar all` 成功（只读，359 行，16,162 B，SHA-256 `7678249a9ff534f600287eefec2f64caabc4dc4ce27e3f9dbc8fb3566aa97d19`，归档 `v20/fastboot-getvar-all.txt`）：`current-slot:a`、`slot-successful:a:yes`、`slot-unbootable:a:no`、`slot-retry-count:a:7`、`slot-successful:b:no`、`slot-unbootable:b:no`、`slot-retry-count:b:7`、`slot-count:2`、`product:canoe`、`variant:SM8 UFS`、`unlocked:yes`、`erase-block-size:0x1000`、`logical-block-size:0x1000`、`partition-size:userdata:0x71BB90F000`、`partition-type:userdata:f2fs`、`partition-size:super:0x439000000`、`partition-size:boot_a:0x6000000`、`partition-size:boot_b:0x6000000`。`fastboot getvar` 不返回 GPT 起始/结束 LBA、分区 UUID 或物理盘总容量；这些字段不得猜测/伪造。
- 同一 bootloader 会话完成一次 v20 RAM-only 诊断（`v20/fastboot_v20.log`，3,128 B，SHA-256 `dcfc33b580698d1da34b88587548d55672241d1fe59b437160e77b76e9ddf2bb`）：校验 v11 `Mu-fairlady.img` SHA-256 `91974f65...c494` 后 `fastboot boot` OKAY，30.6 s 见 `fairlady-uefi`；`fastboot stage` Windows 打包的 v20 payload 188,743,680 B SHA-256 `b4a49bc4...1156`（184,320 KB OKAY [5.090 s]），`fastboot oem ramdisk` OKAY [0.035 s]；随后 USB 消失，所有定时 `oem log`/`oem screenshot` 均 skipped，最终 fastboot/adb 空。**全程无 flash/erase/format/写 UFS/重分区/`set_active` 持久化**。
- 用户实机照片归档 `v20/v20_photo_real_device_20261219.webp`（SHA-256 `81058422...06123`）显示上半屏深蓝清屏、橙线、黑色 footer `LAST STAGE S4` / `S4 PRE_VM_INIT`，下半屏仍为旧 UniXNU 帧；无 S5/S6/S7、无苹果标、无 XNU panic。几何反推 `g_fb_height≈1536` 与静态 boot_args 2640 不一致为未解释观察（详见 `docs/2026-12-19-v20-early-screen-static-audit.zh.md` §2.6）。
- 设备运行后 USB 消失，需用户物理重启回 Flyme/fastboot；不重复跑 v19。`board.toml [userdata]` 继续保持 `status="unresolved-live-gpt-permission-denied"`，不含 first_lba/last_lba/uuid；恢复包/备份结论仍按 §7–§9，PLZ110 官方完整 EDL/fastboot 回滚包仍未就绪；在完整备份与用户二次确认前继续禁止任何 UFS 写入/重分区/`set_active` 持久化。
