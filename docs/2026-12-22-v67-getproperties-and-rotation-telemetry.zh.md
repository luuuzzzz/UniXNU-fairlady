# v67：IOKit 整字典 `get_properties` 遥测 + `display-rotation` 调用者槽位与一次 RAM-only 实机（fairlady / SM8850）

- 日期：2026-12-22
- 设备：OnePlus 15T fairlady（PLZ110 / SM8850，16GB RAM，AA616_P_7_A0020 1216×2640，synaptics-s3910，Flyme 12.7 基线）
- 模式：**仅 RAM-only**（`fastboot boot Mu-fairlady-v67.img` → `fairlady-uefi` → `fastboot stage payload` → `oem ramdisk`；CPU0 常驻 loader + CPU4 跑 XNU）
- 约束遵守：未写 UFS/GPT、未重分区、未重写 unixnu/NVRAM、未 flash/erase、未持久化 set_active、未改厂商 PE32、未手改 `kernel.json`/`payload.json` 资格、未跳过或弱化任何门禁；本轮**仅一次** RAM-only 实机；固件沿用已验证 v66/v65 boot image（firmware 源码未改）。
- 结论先行：**v67 实机仍未让 SpringBoard 进入正式 UI**。`get_properties_bin_buf` 整字典路径 2 次、全部不在 `/chosen`（`ZC=0`）；唯一 `display-rotation` 单键读取已定位为 `MobileGestaltHelper` 成功取得 `/chosen` 的 4 字节 `OSData(0)`；`display-scale` 仍从未被请求；`FBSDisplayMode` 断言出现 4 个独立现场：SpringBoard ×3 + **chronod ×1**，均 `(1206x2622/0)`。120.22 s 观测窗口无内核 panic，自动 `oem reboot` 后 132.98 s 观察到 Android ADB 回连；屏幕仍是 V31 LOGO MODE 占位，触控未验证。

## 1. 本轮目标与 CI 失败结论

v67 目标：在 v65/v66 的 IOKit 单键属性例程埋点之外，补上旧 0027 没有埋点的 `get_properties*` 整字典三支，验证“display-scale 单键计数为 0”是否被整字典读取绕过；同时把唯一的 `display-rotation` 读取的进程/entry/routine/kind/len/value/err 固化成独立槽位；保持全部门禁，CI 成功后最多一次 RAM-only 实机。

**CI 检查与处理（先抓失败、再区分基础设施与真问题）**

| run | workflow / commit | 结果 | 根因与处理 |
| --- | --- | --- | --- |
| `51032211780` | `firmware.yml` / v65 | 上一轮 failure（已归档 `v66/ci-failures/`） | runner apt 索引过期导致 404；v66 已在 EDK2 步骤前加 `sudo apt-get update`，本轮不重复。 |
| `51074394903` | `firmware.yml` / push `35ed556` | **success** 13:51:35→13:55:50 UTC | 产出裸 FD artifact `fairlady-uefi-66`（1,492,782 B，解包 `SILICIUM_UEFI.fd` 3,145,728 B SHA-256 `d42da812a9637af461408b6b5b15d94d41437ba20b40bd2a5361dafb9ee5e6c3`）；本轮固件源码未改，实机继续用 v66 boot image。 |
| `51074449097`（attempt 1） | `xnu.yml` / workflow_dispatch `35ed556` | **failure** 13:51:50→14:06:54 UTC | `gh api .../attempts/1/jobs`：`build` job `steps=[]`、`conclusion=cancelled`，GitHub annotation `The job was not acquired by Runner of type hosted even after multiple attempts`；属 **runner 基础设施/排队失败**，非代码/配置/门禁问题。证据归档 `v67/ci/xnu-51074449097-attempt1.json`、`…-attempt1-jobs.json`。 |
| `51074449097`（attempt 2） | 同上，`gh run rerun 51074449097` | **success** 14:12:39→14:30:47 UTC（~18 min） | artifact `fairlady-xnu-95`（235,933,766 B）包含新内核/payload 参考；所有 0017–0028 门禁与 built-binary 断言原样通过。 |

## 2. 构建与产物

| 项 | 值 |
| --- | --- |
| 分支 / fork | `bringup/m0-build-chain` / `luuuzzzz/UniXNU-fairlady`（`origin` 仍为 gh-proxy 上游，未推） |
| 实现 commit | `35ed55640f46653e113d18cff0bd2608bc84a0c2`（3 files，+375：`xnu12377/patches/0028-…patch` 新文件 330 行、`tools/build-fairlady-xnu12377.sh` +21、`.github/workflows/xnu.yml` +24） |
| 补丁 | `xnu12377/patches/0028-fairlady-v67-getproperties-and-rotation-telemetry.patch` 330 行 / 10,887 B，SHA-256 `a903c170ffcfce21cac6bac960c962ad8a51bfd6b5abd7b4a939935292f3011d` |
| 门禁接线 | `build-fairlady-xnu12377.sh`：0028 partial-state guard、apply、V67 marker grep（`fairlady_v67_note_props_entry/result/lookup`、`V67 ZT=%u ZC=%u ZS=%u`、`fairlady_v67_format_extra`、kern_exec `fairlady_v67_extra[512]`）；`xnu.yml`：0028 文件/marker 与 built-binary 检查；`bash -n`、PyYAML、`git diff --check` 均 OK，原有门禁未删改 |
| 内核 | `kernel-v67.macho` 138,784,488 B，SHA-256 `d043c207df89ff2795665689e19ff0a4113b9659dcb409b4f2d342e3928f8371`（CI artifact `fairlady-xnu-95`） |
| `kernel-v67.json` | 15,342 B，SHA-256 `2368ea4bf07a8c4bb0277b97e4d8755fc6fb679cf5a6967e7a01ba762d1948fa`（CI 推导，未手改） |
| payload | `Mu-fairlady-payload-v67.img` 167,772,160 B，SHA-256 `d22fe56da7e2a1575639e7d17345461906a0294509ba1b8a72d4ddb435ee5f1f` |
| payload manifest | `payload-v67.json` 2,093 B，SHA-256 `5fdf1e14717aeb8bf60a9a0dca88505991e22de70e9c37388ad9e1ea2b296180` |
| payload 内 ADT | 16,644 B，SHA-256 `9d04ca9c1276c242e0c46f24a86c6a50d81cbf27ab0df0c35898295252719545`（显示 scale/rotation 相关属性不变） |
| payload 内 `unixnu.toml` | SHA-256 `3822814301049ad3453a08fe82218706695c9e8989aa7e29b10bf94e6b43e171` |
| kernel_args | `-v serial=0 debug=0x14e cpus=1 kt_fixed_zones=240 sheng-data-persist=2 -no_slto_panic native-ufs-root=1 native-ufs-diagnostics=1 fbwidth=1206 fbheight=2622 fbpitch=460` |
| 固件 | `Mu-fairlady-v67.img` 3,313,664 B，SHA-256 `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`（复制 v66 boot image；固件源码未改） |
| run 脚本 | `run-v67.ps1` 11,887 B，SHA-256 `0b92a57d18ddff4c440efb4c2b83b61edea59995d55a678d16114b1193b4dddb` |
| `SHA256SUMS-v67.txt` | 506 B，SHA-256 `6e0bc5ab426e8a266aac26e33914a562a8e7f5f2879de0c714c54a71eb31395b` |
| verify | `tools/verify-v38-final-payload.py --payload v67/Mu-fairlady-payload-v67.img --manifest v67/payload-v67.json --board board.toml --kernel v67/kernel-v67.macho` → `"verified": true`（`v67/verify-v38-payload.log`） |
| 门禁 | `tools/validate_fairlady_config.py` PASS（11 资源、v38 VerifiedRoot 等）、`scripts/test-adt.py` 6 tests OK、`scripts/test-upstream.py` 6 tests OK、tomllib/YAML OK |

构建命令（VM）：

```bash
python3 tools/build-fairlady-payload.py --kernel v67/kernel-v67.macho --payload-root v67/payload-root \
  --output v67/Mu-fairlady-payload-v67.img --manifest v67/payload-v67.json \
  --ramdisk v37/data-seed/owner-data-44gib.dbr --ramdisk-name owner-data-44gib.dbr \
  --trust-cache v33/fairlady-trustcache.bundle
python3 tools/verify-v38-final-payload.py --payload v67/Mu-fairlady-payload-v67.img \
  --manifest v67/payload-v67.json --board board.toml --kernel v67/kernel-v67.macho
```

注意：首次组装未传 `--ramdisk-name owner-data-44gib.dbr`，因 initrd 名称与 `unixnu.toml` 不一致而失败（日志在 `/tmp/v67_payload_build.log` 被后续覆盖）；重置 `payload-root` 后按上述正确命令 RC=0。

## 3. 静态核对结论（v67 依据）

### 3.1 0028 遥测设计

- `is_io_registry_entry_get_properties_bin_buf`（XNU `IOUserClient.cpp` 整字典读取）：在入口记录 `ZT`（总调用数）与 `ZC/ZS/ZR/ZF`（entry=chosen 次数、序列化字典含 `display-scale`/`display-rotation`、失败次数），并保留 `ZL/ZE/ZP/ZN`（最后 chosen 的长度/错误/进程/entry）；`ZB/ZQ/ZX/ZG` 记录 SpringBoard 对 chosen 的整字典调用。`fairlady_v67_note_props_result` 在序列化完成后检查实际序列化文本是否含 scale/rotation 键名，不再只依赖单键 trace。
- `fairlady_v67_note_lookup` 挂在 `fairlady_v65_trace_entry` 开头；`note_bin_result` 为 `display-rotation` 单独记录 `D`（次数）与 `dP/dN/dR/dK/dL/dV/dE/dS`：进程名（12 字节截断槽）、entry 名、routine（0..3，**3 = `is_io_registry_entry_get_property_bin_buf`**）、kind（1=OSData，2=OSNumber）、长度、首 u32、err、序列化成功位。
- extra 追加 `fairlady_v67_extra[512]`，拼在 v65 extra 后写入 `fairlady_v61_note`；最坏估算 782 B < 1024 B，不改变既有 note 结构。格式串为 `" V67 ZT=%u ZC=%u ZS=%u ZR=%u ZF=%u ZL=%u ZE=%x ZP=%s ZN=%s ZB=%u ZQ=%u ZX=%u ZG=%x D=%u dP=%s dN=%s dR=%u dK=%d dL=%u dV=%u dE=%x dS=%u"`。

### 3.2 XNU 整字典路径（v67 盲区）

- `is_io_registry_entry_get_properties` 本身在 xnu-12377.121.6 中直接 `return kIOReturnUnsupported`；`get_properties_bin_buf` 才是返回整字典的路径：256/4096 capacity，`compatProperties` 分支会把 `copyProperty(gIOUserServicePropertiesKey/gIOCompatibilityPropertiesKey)` 合并进 dict 再 serialize，否则 `entry->serializeProperties(s)`；`get_properties_bin` 以 `buf=0` 转调 bin_buf。
- 旧 0027 只埋单键 `get_property_bin_buf` / plain 等例程与 keys 数组，没有覆盖整字典路径；v67 补上后，实机 `ZT=2` 证明确有整字典调用，但 `ZC=0` 证明均非 `/chosen`，排除了“display-scale 通过整字典被读取而未计入单键”的假设。

### 3.3 MobileGestalt helper / `screen-parameters` getter

- MG helper `0x1b22abebc` 调 `0x1b22aaf3c(path,key,w2)`；后者做 CFDictionary 两层查找，找不到返回 0；helper 在 x0==0 时 `w4==0` 直接返回默认 `w3`，`w4!=0` 打 `"failed to find property %@"` 后仍返回默认 `w3`（scale 默认 0、rotation 默认 -1）。找到后接受 CFString/CFNumber/CFData，CFData 必须长度恰为 4。
- `screen-parameters` getter `0x1b22ba89c`：先 `helper("IODeviceTree:/chosen", CFSTR "display-scale", w2=0,w3=0,w4=1)` → x19；再以同路径读 `display-rotation`；随后 `bl 0x1b22abd20` 做屏幕 class 表比对（只接受 4/8/10）；最终构造 0x18 字节 CFData：w23@0、w22@4、w21@8、`scvtf s0,w19`→float@0xc、s8→float@0x10、w8@0x14，`CFDataCreate(0, sp+0x60, 0x18)`。getter 无提前退出，若被调必须出现 `/chosen` 的 `display-scale` 单键读取；因此 getter 仍未执行到 helper。
- `main-screen-scale`（混淆 key `SNfDJgQFV2Xj7+WnozcJPw`，`fn=0x1b22b1c24`）读 `screen-parameters` CFData offset 0xc 的 float；若 `screen-parameters` 取不到则报 `failed to get static screen info`，否则按 CFData 字段取值。也就是说：**要么 getter 未调，要么 MG 在 IOKit 请求之前由缓存/回退直接给缺失答案；不是 key 名不同或 CFString 转换失败**（rotation 已成功走通同一 helper/FString 路径，且同一 getter 内 scale/rotation 两次请求之间无分支）。

### 3.4 参考实现与 Data seed

- annibale `xnuloader/loader_05_layout_run_kernel.inc:761-762` 直接 `dt_prop_u32(&w,"display-scale",3); dt_prop_u32(&w,"display-rotation",0);`；`MiniIOMobileFramebuffer.cpp:114` 的 `gFBScale` TUNABLE 默认 0，仅 `gFBScale!=0 && gFBScale!=3` 时写 `/chosen/display-scale` 与 `/product/artwork-scale-factor`；`kFBDefaultScale=3`。
- `MiniFramebufferUserClient.inc` 方法列表**没有 GetScale selector**；GetDisplaySize(selector 8) 返回 fWidth/fHeight、GetDotPitch(28)、GetID(7)=1、IsMainDisplay(18)=1。DSC 中除 MobileGestalt 内部字符串 `main-screen-scale`（`0x1b2320aa0`）外无其它发布路径。
- `v37/data-seed/seed-44gib.json` 仅 42 regular files / 178 dirs / 639,247 B；Data 每轮从 packed RAM seed 重建，dbr strings 未见预置 `com.apple.MobileGestalt.plist`，跨 boot MG cache 固化基本排除。

### 3.5 `FBSDisplayMode` 输入链（23G90 DSC）

- `-[FBSDisplayMode _initWithCADisplayMode:scale:rotation:] 0x1a473e230` 依次调 CADisplayMode 的 width/height/scale 三个 getter（`0x1a481dfa0`→x2、`0x1a48180e0`→x3、`0x1a481aa20`→x4），再调 `_initWithWidth:height:scale:...`（`0x1a473eb0c`）。后者把 x4 存 +0x18 作为 preferredScale；validityCheck（stack 传入）失败时走断言/cold 路径，打印 `FBSDisplayMode cannot be configured as requested`。
- v67 实机新证据：不仅 SpringBoard，**chronod pid 0x66（102）也在同一 PC `1b4e1ad60`/ESR `f2000000` 触发相同断言**，说明输入的 scale=0 不是 SpringBoard 单独读取错误，而是所有调用 CADisplayMode 初始化的进程都拿到相同的零 scale。

## 4. v67 实现清单

1. 新增补丁 `0028-fairlady-v67-getproperties-and-rotation-telemetry.patch`（10,887 B）并接入 `tools/build-fairlady-xnu12377.sh` 与 `.github/workflows/xnu.yml` 门禁。
2. 不改 ADT、不改 identity、不改 fb 几何与 payload-root；复用 v66 payload-root 重建 v67 payload 并通过 verify。
3. 新增 `v67/run-v67.ps1`（由 run-v66 改版本号与 v67 payload/firmware SHA-256 pin），保持 ADB/fastboot 流程、120 s 观察、1 s live-log、15 s screenshot、自动 `oem reboot` 与 Android 回连检测。

## 5. 单次 RAM-only 实机结果（Windows，2026-12-22）

- 运行：`C:\Users\Administrator\Doubao\chats\2026-12-22\new-chat-5\v67\run-v67.ps1` 完整结束；`run-v67.out.txt` 47,969 B SHA-256 `7e4e94957dde184568275bde1068dedf39f94f33fa6a549272cf67685bba0228`；`fastboot_v67.log` 47,765 B SHA-256 `afa2fc3d16090eb2b60582977593a3621fade0750ba91b24aeaa5c67a27fa064`。
- 时间线：22:48:19 开始；`adb reboot bootloader` 退出 0；10.8 s 见 bootloader；`fastboot boot Mu-fairlady-v67.img` 退出 0（3,236 KB，0.264 s）；27.2 s 见 `fairlady-uefi`；`fastboot stage payload` 退出 0（163,840 KB，4.811 s）；`oem ramdisk` 退出 0；120 s 观察窗得 92 份 live-log + 8 张 BMP（captures=100）；120.22 s 发送 `oem reboot` 退出 0；**132.98 s** 观察到 Android ADB `3B164G01TZH00000` 回连。无物理强重启、无写盘、无 flash/erase。
- UEFI console：`fairlady v43: kernel va=0xFFFFFFF007004000 pa=0x8C0004000 video=0xFC800000 1216x2640 row=4864`；cmdline 含 `fairlady-live=8C9B46000`（CPU0 常驻 observer、CPU4 跑 XNU 正常）。
- 内核无 panic：末帧 `owner=1 heartbeat=12350 stage=645 stage_count=1205 panic=0 fault=3714 banner=0`；`screen_ready=1 fb=1216x2640 row=4864 elapsed=118.428s`；`stage_label=S6.30 XR 38 2 9`；`substage=1 sub_count=0 label=S6.28 AMFI Q6 launchd_cache_loader 1`；stage ring 末 #1389 `S6.30 XR 38 2 9`。
- 末帧 V67 遥测（92 份日志中 88 份含 V67；仅 2 个去重状态，5.74 s 首帧 `ZT=1`，12.158 s 起 `ZT=2`）：
  `V67 ZT=2 ZC=0 ZS=0 ZR=0 ZF=0 ZL=0 ZE=0 ZP=- ZN=- ZB=0 ZQ=0 ZX=0 ZG=0 D=1 dP=MobileGesta dN=chosen dR=3 dK=1 dL=4 dV=0 dE=0 dS=1`
- V65/V64/V63 末帧：`V65 yT=2 yS=0 rT=0 rS=0 cT=65 cS=0 cR=1 pC=63 pN=0 nL=182 kT=48 kE=chosen kC=19 kS=1 kR=1 kI=14 kJ=13 kD=dram-base`；`V64 bT=427 bS=0 bR=1 bA=3 bC=0 bF=0 b0=0 bL=16 … pT=0 pS=0 pR=0 pA=0 pC=0 pF=0 p0=0 pL=0 pP=0 pN=-`；`V63 qT=427 qM=1 … qP=display-rotation kL=4 kV=3`。
- **4 个独立 `V61BRK` FBSDisplayMode 断言**（后续快照保留最后一条 note=chronod）：
  1. 5.74 s SpringBoard pid `0x1b`（27）：`FBSDisplayMode cannot be configured as requested : <FBSDisplayMode: 0x1015389b0; infxinf@0x (1206x2622/0) 60Hz sRGB SDR>`；进程 `SP 27` 见 5.438 s、`EX 27` 见 5.438 s。
  2. 7.98 s SpringBoard pid `0x7a`（122）：`<FBSDisplayMode: 0x101d388c0; infxinf@0x (1206x2622/0) 60Hz sRGB SDR>`；`SP 122` 8.614 s / `EX 122` 8.676 s。
  3. 12.158 s SpringBoard pid `0xa7`（167）：`<FBSDisplayMode: 0x101d38960; infxinf@0x (1206x2622/0) 60Hz sRGB SDR>`；`SP 167` 14.022 s / `EX 167` 14.034 s。
  4. 13.17 s chronod pid `0x66`（102）：`<FBSDisplayMode: 0x101120320; infxinf@0x (1206x2622/0) 60Hz sRGB SDR>`；`SP 102` 6.998 s / `EX 102` 15.764 s。
  四条均 `esr=f2000000 pc=lr=1b4e1ad60 len=120`；MobileGestaltHelper pid 104 于 5.480 s spawn（`SP 104 MobileGestaltHel`），**晚于 SpringBoard 首次 BRK（5.74 s 之前已 spawn）且早于其 BRK 0.26 s**；但 v67 实测其唯一 IOKit 调用是 `display-rotation` 单键读取，未触发 scale。
- 截屏：8 张 1216×2640 BMP（9,630,774 B）中 VM 取 5 张转 JPG 并目视：001（2 s）、013（17 s）、025（32.5 s）、037（48 s）、085（110 s）全部仍是 **V31 LOGO MODE S6.45 S6.27 SIGS_OK** 黑底白苹果标+进度条占位（底部 `HK=3714 VFOK=2794 … FE=3714 PAN=0`），**不是锁屏/桌面**，触控未验证。
- 证据哈希：`runtime_result.json` 7,838 B `49e25279…e8f6`；`v67-runtime-manifest.csv` 11,903 B `d12b21f9…3964`；`v67-raw.zip` 351,316 B `9a1a2df9…44b1`；`v67-runtime.zip` 269,265 B `32a794d2…2c4d`；`v67-windows.zip` 24,983 B `bfb86b47…b28a`；5 张 JPG 与 92+1 live-log、5 BMP、fastboot/run 输出全部归档于 `v67/evidence-v67/`。

## 6. 结论、边界与下一最小动作

**结论**

1. `ZT=2` 整字典总调用存在，但 `ZC=0/ZS=0/ZR=0/ZF=0/ZB=0`：`/chosen` 与 SpringBoard 均未走整字典 get_properties 路径，display-scale 并非被整字典接口漏计。
2. v65 的“唯一一次 display-rotation 读取”已闭环：`MobileGestaltHelper`（5.480 s spawn）在 5.74 s 快照首次出现 `D=1`，早于/同窗于 SpringBoard 首次 BRK 5.74 s；其通过 `io_registry_entry_get_property_bin_buf` 成功取得 `/chosen` 的 4 字节 OSData(0)，说明 MG helper 的 `/chosen` 读取链、CFData(len=4) 类型、entry 名称都正确；rotation 可以取到，**scale 从未请求**。
3. `FBSDisplayMode` 断言不仅 SpringBoard（×3），chronod（×1）也命中同一 PC/ESR 与 `(1206x2622/0)`；所有进程都从 CADisplayMode 拿到 scale 0，问题在更上游的显示模式/scale 来源，而非 SpringBoard 独有的重试逻辑。
4. 120.22 s 观察窗内核无 panic、remote reboot 与 Android ADB 回连均正常；屏幕仍为 V31 LOGO MODE 占位。**未进入真实锁屏/桌面，触控未验证**；`kernel-v67.json` 的 `device_runtime_tested=false` 由 CI 生成、未手改。

**v67 实机边界**：只做了整字典/rotation 遥测与一次存活验证；未修改任何显示/scale 行为，未改变 `(1206x2622/0)` 或断言；无法仅凭内核遥测断言 `screen-parameters` getter 是否真的没被调用（只能证明它没有发出 `/chosen` 的 display-scale IOKit 请求）；未写盘、未改 PE32、未绕门禁。

**下一最小动作（v68 静态优先，暂不盲跑）**

1. 从 23G90 DSC / OS 根提取用户态 `MobileGestalt`、`SpringBoard`、`chronod`、`BackBoard` 的 `screen-parameters`/`main-screen-scale`/`CADisplayMode` 调用链，核对 `CADisplayMode` 的 preferredScale 由谁写入（是 `IOMobileFramebuffer` 的 display mode 属性、MG `main-screen-scale`，还是 `BackBoard` 传入的 0）。
2. 在 `MobileGestalt` 侧定位 `screen-parameters` getter 的调用/缓存分支（Data seed 无 MG plist 已排除跨 boot 固化，但启动早期 MG 进程内可能生成缺失/零值的内存缓存）；若需要运行期可见性，再评估最小用户态日志探针（不得修改厂商 PE32 / 不得伪造资格）。
3. 继续核对 `IOMobileFramebufferUserClient` 是否发布 scale/display mode、以及 `fbscale`/`display-scale` 在 `AppleDisplay` 与 `BackBoard` 间的消费路径；保持不写 UFS/GPT、不跳过门禁，CI 成功后才做至多一次 RAM-only 实机。