# HANDOFF — fairlady (OnePlus 15T / PLZ110 / SM8850) v67 停点

更新时间：2026-12-22 23:30 CST · 实现 commit `35ed556`，文档/记录 commit `5bb9ef2`（`bringup/m0-build-chain`，fork `luuuzzzz/UniXNU-fairlady`）

## 1. 当前停点（v67 已完成，实机一次 RAM-only）

- 内核：`xnu-12377.121.6 + annibale / iOS 26.6.2 23G90`；`kernel-v67.macho` 138,784,488 B SHA-256 `d043c207df89ff2795665689e19ff0a4113b9659dcb409b4f2d342e3928f8371`（CI run `51074449097` attempt 2 success，artifact `fairlady-xnu-95`）。
  - 新增补丁 `xnu12377/patches/0028-fairlady-v67-getproperties-and-rotation-telemetry.patch` 330 行 / 10,887 B，SHA-256 `a903c170ffcfce21cac6bac960c962ad8a51bfd6b5abd7b4a939935292f3011d`：在 `IOUserClient.cpp` 整字典 `get_properties_bin_buf` 路径加 `FairladyV67State`（`ZT/ZC/ZS/ZR/ZF/ZL/ZE/ZP/ZN/ZB/ZQ/ZX/ZG`），单键 `display-rotation` 独立槽位（`D/dP/dN/dR/dK/dL/dV/dE/dS`，routine 3=`io_registry_entry_get_property_bin_buf`，kind 1=OSData 2=OSNumber），`kern_exec.c` 追加 `fairlady_v67_extra[512]`（最坏 782 B < 1024 B）。
- payload：`Mu-fairlady-payload-v67.img` 167,772,160 B SHA-256 `d22fe56da7e2a1575639e7d17345461906a0294509ba1b8a72d4ddb435ee5f1f`；`payload-v67.json` 2,093 B SHA-256 `5fdf1e14717aeb8bf60a9a0dca88505991e22de70e9c37388ad9e1ea2b296180`（`verify-v38-final-payload.py` `"verified": true`）。
  - `kernel.macho.adt` 16,644 B SHA-256 `9d04ca9c1276c242e0c46f24a86c6a50d81cbf27ab0df0c35898295252719545`；`unixnu.toml` SHA-256 `3822814301049ad3453a08fe82218706695c9e8989aa7e29b10bf94e6b43e171`。
  - kernel_args：`-v serial=0 debug=0x14e cpus=1 kt_fixed_zones=240 sheng-data-persist=2 -no_slto_panic native-ufs-root=1 native-ufs-diagnostics=1 fbwidth=1206 fbheight=2622 fbpitch=460`。
- 固件：`Mu-fairlady-v67.img` 3,313,664 B SHA-256 `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`（固件源码未改，复用 v66 boot image；本轮 `firmware.yml` run `51074394903` success，裸 FD `SILICIUM_UEFI.fd` 3,145,728 B SHA-256 `d42da812a9637af461408b6b5b15d94d41437ba20b40bd2a5361dafb9ee5e6c3`）。
- 实机（单次 RAM-only，Windows 2026-12-22）：
  - `run-v67.ps1` 完整结束（22:48:19 开始；`adb reboot bootloader` → 10.8 s 见 bootloader → `fastboot boot` 0.264 s → 27.2 s 见 `fairlady-uefi` → `fastboot stage payload` 4.811 s → `oem ramdisk`；120 s 观察窗收 92 份 live-log + 8 张 1216×2640 BMP；120.22 s `oem reboot` 退出 0；**132.98 s** 观察到 Android ADB `3B164G01TZH00000` 回连）。
  - `panic=0`；末帧 `heartbeat=12350 stage=645 stage_count=1205 fault=3714 banner=0`、`screen_ready=1 fb=1216x2640 row=4864 elapsed=118.428s`、`stage_label=S6.30 XR 38 2 9`、substage `S6.28 AMFI Q6 launchd_cache_loader 1`、stage ring 末 #1389 `S6.30 XR 38 2 9`。
  - **v67 遥测（88/92 份 live-log 含 V67，仅首帧 `ZT=1` 与 12.158 s 起 `ZT=2` 两态）**：`V67 ZT=2 ZC=0 ZS=0 ZR=0 ZF=0 ZL=0 ZE=0 ZP=- ZN=- ZB=0 ZQ=0 ZX=0 ZG=0 D=1 dP=MobileGesta dN=chosen dR=3 dK=1 dL=4 dV=0 dE=0 dS=1`。
    - `ZT=2` 证明整字典 `get_properties_bin_buf` 路径确实被调用，但 `ZC=0` 全部非 `/chosen`；`ZS/ZR/ZF/ZB/ZQ/ZX/ZG` 全 0 → SpringBoard 未整字典查询 `/chosen`，`display-scale` 不是被整字典接口漏计。
    - 唯一 `display-rotation` 单键读取：`MobileGestaltHelper`（5.480 s spawn）经 routine 3 `io_registry_entry_get_property_bin_buf` 成功取 `/chosen` 的 OSData len=4 value=0（`D=1 dK=1 dL=4 dV=0 dE=0 dS=1`）；`display-scale` 仍从未请求（V65 `yS=0 rS=0 cS=0`、V67 `ZS=0`）。
  - **4 个独立 BRK 断言现场**（全部 `(1206x2622/0)`、`esr=f2000000 pc=lr=1b4e1ad60 len=120`）：
    1. 5.74 s SpringBoard pid `0x1b`（27）`<FBSDisplayMode: 0x1015389b0; infxinf@0x (1206x2622/0) 60Hz sRGB SDR>`（`SP 27` 5.438 s / `EX 27` 5.438 s）。
    2. 7.98 s SpringBoard pid `0x7a`（122）`<FBSDisplayMode: 0x101d388c0; …>`（`SP 122` 8.614 s / `EX 122` 8.676 s）。
    3. 12.158 s SpringBoard pid `0xa7`（167）`<FBSDisplayMode: 0x101d38960; …>`（`SP 167` 14.022 s / `EX 167` 14.034 s）。
    4. 13.17 s **chronod pid `0x66`（102）**`<FBSDisplayMode: 0x101120320; …>`（`SP 102` 6.998 s / `EX 102` 15.764 s）。
    - 新发现：断言不止 SpringBoard，chronod 也走同一路径退出；所有调用 CADisplayMode 的进程都拿到 scale=0，问题在更上游的显示模式/scale 来源。
  - 屏幕：VM 取 5 张 BMP 转 JPG（`v67_screen_001_2p0s.jpg` 324,173 B `5bf35e25…ad63`；`013_17p0s` 80,227 B；`025_32p5s` 80,113 B；`037_48p0s` 80,165 B；`085_110p0s` 79,952 B）并目视：全部仍为 **V31 LOGO MODE S6.45 S6.27 SIGS_OK** 黑底白苹果标+进度条占位（底栏 `HK=3714 VFOK=2794 VFFL=79 VFR=0x00000001 FAST=841 REC=0 FE=3714 PAN=0`），**不是锁屏/桌面，触控未验证**；`kernel-v67.json` `device_runtime_tested=false` 由 CI 生成、未手改。
- 静态结论（v67）：
  1. `IOUserClient.cpp` `is_io_registry_entry_get_properties` 原生 `kIOReturnUnsupported`；`get_properties_bin_buf`（L3894-3975）才 serialize 整个 dict（compatProperties 合并或 `entry->serializeProperties`），`get_properties_bin` 以 `buf=0` 转调；旧 0027 未埋，v67 补齐后实机 `ZT=2/ZC=0` 闭合盲区。
  2. MG helper `0x1b22abebc`→`0x1b22aaf3c(path,key,w2)` 找不到返回 0，helper 返回默认 `w3`（scale 0、rotation -1）；`screen-parameters` getter `0x1b22ba89c` 先 `helper(IODeviceTree:/chosen,"display-scale",0,0,1)` 再读 rotation，最终构造 0x18 CFData：w23@0/w22@4/w21@8、`scvtf w19` float@0xc、s8 float@0x10、w8@0x14；getter 内 scale/rotation 之间无条件分支，rotation 已成功走通同一 helper/CFString 路径，故后续必须解释“为何 getter 不执行或未发 IOKit 请求”，而非 key 名或 CFString 转换问题。
  3. 参考：annibale `loader_05_layout_run_kernel.inc:761-762` 直接写 `/chosen/display-scale=3`、`display-rotation=0`；`MiniIOMobileFramebuffer.cpp:114` `gFBScale` TUNABLE 默认 0，仅 `!=0 && !=3` 时改写 `/chosen/display-scale` 与 `/product/artwork-scale-factor`，`kFBDefaultScale=3`；`MiniFramebufferUserClient.inc` 无 GetScale selector；Data seed 仅 42 文件，无预置 `com.apple.MobileGestalt.plist`。
  4. `FBSDisplayMode _initWithCADisplayMode:scale:rotation:` `0x1a473e230` 调 CADisplayMode width/height/scale（`0x1a481dfa0`/`0x1a48180e0`/`0x1a481aa20`）→ x2/x3/x4 传 `_initWithWidth:height:scale:...` `0x1a473eb0c`，x4 存 preferredScale `+0x18`，validityCheck 失败走 cold/断言打印 `FBSDisplayMode cannot be configured as requested`。

## 2. 硬约束（继续有效）

1. 不写 UFS/GPT、不重分区、不重写 unixnu/NVRAM、不 flash/erase、不持久化 set_active（除非用户明确批准回滚）。
2. 不改厂商 PE32；不手改 `kernel.json`/`payload.json` 资格；不跳过/弱化任何 fail-closed 门禁；失败日志原样归档。
3. 每轮先静态核对/反汇编 + CI 成功，最多一次 RAM-only 实机；不反复盲跑。
4. 未实机观察前不得写"已进锁屏/桌面可操作/触控可用"。
5. VM 是唯一 Git 真源（只推 fork `https://github.com/luuuzzzz/UniXNU-fairlady.git`，`origin` 是 gh-proxy 上游，不要推）；大文件（img/macho/zip/bmp/evidence）不入 Git；双端同步必须逐文件 SHA-256 MATCH。
6. 自动暂停：需用户物理强重启/插机/进 bootloader/拍屏；需改 GPT/写 UFS/set_active；需改 PE32/绕门禁；已进真实锁屏需目视确认。

## 3. CI 状态（v67）

| run | workflow | 结果 |
| --- | --- | --- |
| `51074394903` | firmware.yml / push `35ed556` | **success** 13:51:35→13:55:50 UTC（4m15s；artifact `fairlady-uefi-66` 1,492,782 B；固件源码未改，boot image 复用 v66） |
| `51074449097`（attempt 1） | xnu.yml / workflow_dispatch `35ed556` | **failure** 13:51:50→14:06:54 UTC；`build` job `steps=[]` / `cancelled`，annotation `The job was not acquired by Runner of type hosted even after multiple attempts`（runner 基础设施，非代码/门禁）→ `gh run rerun 51074449097` |
| `51074449097`（attempt 2） | 同上 | **success** 14:12:39→14:30:47 UTC（~18 min；artifact `fairlady-xnu-95` 235,933,766 B） |

- 元数据：`v67/ci/{xnu-51074449097.json,firmware-51074394903.json,xnu-51074449097-attempt1.json,xnu-51074449097-attempt1-jobs.json}`；构建/verify 日志 `v67/payload-build.log`、`v67/verify-v38-payload.log`。
- 静态门禁：`tools/validate_fairlady_config.py` PASS（11 资源、v38 VerifiedRoot 等）；`scripts/test-adt.py` 6 tests OK；`scripts/test-upstream.py` 6 tests OK（输出 `error: unrecognized input` 为 fixture 预期日志）；tomllib/PyYAML OK；`git diff --check` OK。

## 4. 路径索引

- 文档：`docs/2026-12-22-v67-getproperties-and-rotation-telemetry.zh.md` 18,777 B SHA-256 `739eea82ad6c32be5354c3f45528628cc864fa9aa7d06b6bb2047b18f263ba21`。
- 记录：`porting.toml` 1,146,877 B SHA-256 `ec66f71ed6461c3294d7c510451d4415e656fc26d6abc5c51529785c512b8844`（device.summary / findings / limits / next_action（v68 计划）/ 2 条 evidence 已更新）。
- 证据（VM）：`v67/evidence-v67/{raw/v67,runtime,windows/v67}`；raw 103 文件（92 live-log + `v67_live_log_final.txt` + 5 BMP + `fastboot_v67.log` + `run-v67.out.txt` + `run-v67.ps1` + `payload-v67.json` + `SHA256SUMS-v67.txt`）；runtime 5 JPG + `runtime_result.json` 7,838 B SHA `49e252798b7a13c7d6d5a2dc71320feac6d862b46dfc5c5a28d26aa67843e8f6` + `v67-runtime-manifest.csv` 11,903 B SHA `d12b21f9b0ab66f62c8cf7e4c75ee6e129c34f318a33e647bae8d17055a60b73`（115 行 = header+114 entries）；windows/v67 5 文件。
  - zips：`v67/evidence-v67/v67-raw.zip` 351,316 B SHA `9a1a2df9a51cf7f70041a026e350c374bfa2cfc107ae7e8be0b833bf5a9944b1`；`v67-runtime.zip` 269,265 B SHA `32a794d255d447de85c15fb70627ffe73307ee577d0c391022eb2f7e77352c4d`；`v67-windows.zip` 24,983 B SHA `bfb86b473516d8d4dd28e1da3b31dedf42a85607d11ff1cf102f91d8f505b28a`；`v67-text.zip` 245,693 B SHA `20b9d9a79d9e1dddd545c7023d511bb5d20edda7637b278a42e1a80c78a63c4a`。
- 证据（Windows）：实机目录 `C:\Users\Administrator\Doubao\chats\2026-12-22\new-chat-5\v67\`；全量 `C:\Users\Administrator\Doubao\chats\2026-12-22\new-chat-5\v67-windows.zip` 238,639,440 B SHA `2191182e02addfda52e2eec063e017a6fd37a632b7ae3e3b922ebed76f83ab2a`（CDN `https://aka.doubaocdn.com/s/MsYnfVaF46`）。同步目录 `C:\Users\Administrator\Doubao\chats\2026-12-22\new-chat-5\v67\sync\`，逐文件 SHA-256 清单见 `v67\sync\v67-sync-sha256.txt`（Windows `Get-FileHash` 生成；含 doc/porting/HANDOFF/runtime_result/manifest/v67-raw.zip/v67-runtime.zip/v67-windows.zip/5 张 JPG，不含清单自身）。
- 产物（VM）：`v67/kernel-v67.macho`、`v67/kernel-v67.json`、`v67/Mu-fairlady-v67.img`、`v67/Mu-fairlady-payload-v67.img`、`v67/payload-v67.json`、`v67/run-v67.ps1` SHA `0b92a57d18ddff4c440efb4c2b83b61edea59995d55a678d16114b1193b4dddb`、`v67/SHA256SUMS-v67.txt` SHA `6e0bc5ab426e8a266aac26e33914a562a8e7f5f2879de0c714c54a71eb31395b`、`v67/payload-root/EFI/UniXNU/unixnu.toml`、`v67/payload-root/Payloads/kernel.macho.adt`。
- CDN 上传（已存在）：`run-v67.ps1` https://aka.doubaocdn.com/s/qijzNTUToR ；`payload-v67.json` https://aka.doubaocdn.com/s/xaknS0AOez ；`SHA256SUMS-v67.txt` https://aka.doubaocdn.com/s/fHmLPLGN3F ；`kernel-v67.json` https://aka.doubaocdn.com/s/C2lcfsaIDn ；`Mu-fairlady-v67.img` https://aka.doubaocdn.com/s/FT3wHDtw8V ；`kernel-v67.macho` https://aka.doubaocdn.com/s/iyoxFRtLV1 ；`Mu-fairlady-payload-v67.img` https://aka.doubaocdn.com/s/cxP6cLpAK7 ；`v67-text.zip` https://aka.doubaocdn.com/s/O4zc7XY5kF ；BMP 001 https://aka.doubaocdn.com/s/dOCfHqVLY6、013 https://aka.doubaocdn.com/s/gVUyW3rd1m、025 https://aka.doubaocdn.com/s/mTWFckKaR9、037 https://aka.doubaocdn.com/s/98T6TO9sKO、085 https://aka.doubaocdn.com/s/9VVH4EimyY ；final log https://aka.doubaocdn.com/s/fWehUvkmKo 。
- 参考：`/tmp/annibale-kernel/xnu/files/iokit/Kernel/MiniIOMobileFramebuffer.cpp`、`MiniFramebufferUserClient.inc`、`xnuloader/loader_05_layout_run_kernel.inc`；DSC 23G90 `/home/user/build/dyld-23G90/`（`.symbols` nlist 基址 0x14dd0 / str 基址 0xd96fd80，每项 16 B：strx u4,pad u4,val u8）；分析 `/tmp/{dsc,dis,cfstr,refscan2}.py`、`/tmp/mg_descriptors.txt`、`/tmp/IOUserClient.cpp`、`/tmp/iouc.cpp`。

## 5. v68 下一步（先静态后实机，最多一次 RAM-only）

1. 从 23G90 DSC/OS 根核对用户态 `MobileGestalt`、`SpringBoard`、`chronod`、`BackBoard` 的 `screen-parameters` / `main-screen-scale` / `CADisplayMode` 调用链，定位 `CADisplayMode` 的 preferredScale 由谁写入（`IOMobileFramebuffer` display mode、MG `main-screen-scale`、还是 BackBoard 传入 0）。
2. 核对 MG 是否在 IOKit 前用进程内内存缓存/回退返回 scale=0（Data seed 无 MG plist 已排除跨 boot 固化），以及为何 `MobileGestaltHelper` 仅读 `display-rotation` 未读 `display-scale`；定位 `screen-parameters` getter 调用与否。
3. 核对 `IOMobileFramebuffer`/`IOMobileFramebufferUserClient` 是否向用户态发布 scale/display mode，以及 `fbscale=3` boot-arg 是否可达内核（annibale `gFBScale=0` 默认值）。
4. 保持全部门禁；若需用户态日志探针，不得修改厂商 PE32、不得伪造资格；CI 成功后才做至多一次 RAM-only 实机，观察 preferredScale 0→3、分辨率、断言是否消失及屏幕是否从 V31 LOGO MODE 切到真实 SpringBoard。