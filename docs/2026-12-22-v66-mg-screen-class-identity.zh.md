# v66：annibale v57（iPhone18,3）身份 + `fbwidth/fbheight/fbpitch` 内核命令行最小修复（fairlady / SM8850）

- 日期：2026-12-22
- 设备：OnePlus 15T fairlady（PLZ110 / SM8850，16GB RAM，AA616_P_7_A0020 1216×2640，synaptics-s3910，Flyme 12.7 基线）
- 模式：**仅 RAM-only**（`fastboot boot Mu-fairlady-v66.img` → `fairlady-uefi` → `fastboot stage payload` → `oem ramdisk`；CPU0 常驻 loader + CPU4 跑 XNU）
- 约束遵守：未写 UFS/GPT、未重写 unixnu/NVRAM、未 flash/erase、未持久化 set_active、未改厂商 PE32、未手改 kernel.json/payload.json 资格、未跳过或弱化任何门禁；本轮**仅一次** RAM-only 实机；内核二进制未改（沿用 v65，`kernel-v66.macho SHA-256` 与 v65 完全一致）。

## 1. 本轮目标与 CI 失败结论

用户 v66 口径：v65 已确认 `display-rotation` 到内核 1 次、`display-scale` 0 次、MG getter 120 s 未执行；阻塞点在用户态 MobileGestalt/IOKit 发出请求之前。本轮要求：

1. 先归档 v65 文档/porting/证据 zip/runtime_result/manifest 并完成双端同步校验（v65 轮已完成，见 `docs/2026-12-22-v65-mig-getter-key-telemetry.zh.md`、commit `16ad3d2`）。
2. 静态解码 `SNfDJgQFV2Xj7+WnozcJPw`（`fn=0x1b22b1c24 type=7 f98=0xc`），核对 `screen-parameters` getter 分支与 `1125x2436/0` 来源，对照同版本参考实现（annibale `identity_v57.h` / `MiniIOMobileFramebuffer.cpp` / `MiniFramebufferUserClient.inc`）。
3. 做最小修复并构建 v66，最多一次 RAM-only 实机，观察 preferredScale、分辨率与 FBSDisplayMode 断言。

**CI 失败结论（本轮先查后修，保留全部门禁）**

| run | workflow / commit | 结果 | 根因与处理 |
| --- | --- | --- | --- |
| `51032211780` | `firmware.yml` / `v65` | **failure**（1h27m54s，18 条 404） | EDK2 工具链安装步骤 `sudo apt-get install` 时 runner apt 索引过期：`Err:21/22/24/25/26/28/29 … noble-updates/main … 404 Not Found`；Mu-Silicium `setup_env.sh -p apt` 仅在 `CI_BUILD=true` 时自己 `apt update`，工作流未更新索引。**修复**：`.github/workflows/firmware.yml` 在 EDK2 工具链步骤前加 `sudo apt-get update`。失败日志原始 zip 归档 `/tmp/fw51032211780.zip`、`/tmp/fw51032211780_rerun.zip` 及解压 `v66/ci-failures/fw51032211780/`（未入 git）。 |
| `51055166810` | `firmware.yml` / `9315c4f`（v66） | **success**（3m44s） | 上述 apt 修复生效。 |
| `51055180869` | `xnu.yml`（`workflow_dispatch`，`9315c4f`） | **success**（20:16:45 → 20:36:52 CST，~20 min，artifact `fairlady-xnu-94`） | `xnu.yml` 仅 `workflow_dispatch`，`b576294`（board.toml kernel_args）不触发新 run；内核源码/二进制未改，v66 内核直接复用 v65 `kernel-v66.macho`（SHA 与 `51032240189`/artifact `fairlady-xnu-93` 相同）。 |
| `51032240189` | `xnu.yml` / `eaf93bb`（v65） | success（21m41s） | 上一轮已通过；v65 首次 `51029082160` 门禁 BRE 字符类失败已在 v65 文档归档（`grep -qF` 修复）。 |

## 2. 构建与产物

| 项 | 值 |
| --- | --- |
| 分支 / fork | `bringup/m0-build-chain` / `luuuzzzz/UniXNU-fairlady`（`origin` 仍为 gh-proxy 上游，未推） |
| commit 序列 | `16ad3d2`(v65 归档) → `9315c4f`(v66 身份+ADT+fb args+workflow apt update) → `b576294`(board.toml/ unixnu.toml kernel_args) |
| 修改文件（`9315c4f`，5 files +361/−12） | `.github/workflows/firmware.yml`、`board.toml`、`scripts/fairlady_identity_v57.py`（新，258 行）、`scripts/make-fairlady-adt.py`、`scripts/test-adt.py` |
| 修改文件（`b576294`，2 files +24/−1） | `board.toml`、`payload-root/EFI/UniXNU/unixnu.toml` |
| 内核 | `kernel-v66.macho` 138,784,424 B，SHA-256 `fc41298ba334032e9404184abe8d750d8bd6ced76bfd97b653bb21586bc1d200`（与 v65 相同，源码未改） |
| `kernel-v66.json` | SHA-256 `20e8c98fe578f911be65f07286cf29d6f41777484ac1df8f6d47b007a7fac63c`（同 v65，未手改） |
| payload | `Mu-fairlady-payload-v66.img` 167,772,160 B，SHA-256 `ea9e413d5179ebfe7db3d561e4c455113ad35aab039a6e23fa9ffe89189bd302` |
| payload manifest | `payload-v66.json` 2,093 B，SHA-256 `713fce1d7cb22f5aa25f44328e808b314add0aa0a096d420f63eafa9777b8ff4` |
| payload 内 ADT | 16,644 B，SHA-256 `20392a5a5fdbee54afca4cdc95a81f8a9cce22298b5e8b76313611d84d269f7d` |
| payload 内 `unixnu.toml` | SHA-256 `3822814301049ad3453a08fe82218706695c9e8989aa7e29b10bf94e6b43e171` |
| kernel_args | `-v serial=0 debug=0x14e cpus=1 kt_fixed_zones=240 sheng-data-persist=2 -no_slto_panic native-ufs-root=1 native-ufs-diagnostics=1 fbwidth=1206 fbheight=2622 fbpitch=460` |
| 固件 | `Mu-fairlady-v66.img` 3,313,664 B，SHA-256 `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`（同 v65） |
| run 脚本 | `run-v66.ps1` 11,887 B，SHA-256 `ed81feeda629a0692bd2332fa8e720b038272dfa7186d9fdc9bfe5c8ef4e9c95` |
| `SHA256SUMS-v66.txt` | 424 B，SHA-256 `9eee4adc765dae60256f782d022cf19e31df2398f59336fe23cafc2a87a3a665` |
| verify | `tools/verify-v38-final-payload.py --payload … --manifest … --board board.toml --kernel …` → `"verified": true`（`/tmp/verify_v66.txt`） |
| 门禁 | `scripts/test-adt.py` 6 tests OK（新增 v66 断言）、`scripts/test-upstream.py` 6 tests OK、`tools/validate_fairlady_config.py` PASS、tomllib/YAML OK |

## 3. 静态核对结论（v66 依据）

### 3.1 解码 `SNfDJgQFV2Xj7+WnozcJPw` → main-screen-scale（static screen info 字段 4）

- 该混淆 key 对应 MG descriptor `fn=0x1b22b1c24`（`type=7`，`f98=0xc`，`f9a=0x1ca`）；`0x1b22b1c24` 是 thunk：`mov w0,#4; b 0x1b22ad59c`。
- getter `0x1b22ad59c`：取 MG key `oBbtJ8x+s1q0OkaiocPuog` 的 **CFData**（即 `screen-parameters`，CFString `0x1f1ead7c0`），校验 class/长度 **0x18**；字段布局：1=int32@0、2=int32@4、3=int32@8、**4=float@0xc（display-scale 值）**、5=float@0x10（display-rotation）、6=int32@0x14。失败路径打 `failed to get static screen info`（`0x1f1ead7e0`）。
- 即：**main-screen-scale = screen-parameters CFData 偏移 0xc 的 float**，不是直接读 `/chosen/display-scale` 的 u32。

### 3.2 MG `screen-parameters` getter `0x1b22ba89c` 为何 120 s 未执行

- 该 getter **无提前退出**：先 `helper 0x1b22abebc("IODeviceTree:/chosen", CFSTR "display-scale", w2=0, w3=0, w4=1)`，再同样方式读 `display-rotation`，然后 `bl 0x1b22abd20` 设备表比对，最后 `CFDataCreate(0, sp+0x60, 0x18)` 返回。
- 因此只要 getter 执行，**必然先出现一次 `/chosen` 的 `display-scale` 属性读取**；v65 实机 `cS=0 / yS=0 / rS=0 / qS=0 / bS=0 / kS=0`，矛盾 → getter 未运行。
- 可能原因（v66 之前列出、本轮实机部分回答）：① v65 计数器非原子丢更新；② MG 缓存 plist 短路（`/private/var/containers/Shared/SystemGroup/systemgroup.com.apple.mobilegestaltcache/Library/Caches/com.apple.MobileGestalt.plist`、`/var/mobile/Library/Caches/com.apple.MobileGestalt.plist`）；③ getter 未被调用到（调用方路径不同）。相关字符串 `IOMobileFramebufferGetDisplaySize failed: %d`、`request for unknown screen param %d`、`Failed to get main screen scale from MobileGestalt (error = %d)` 在 MG 的 MGIOMFBSupport.c / MGIOKitSupport.c / device_map.c 中。
- v66 实机（见 §5）给出：**cS 仍 0（64 位无丢失）且 yS=rS=0**，同时新增观察到多个进程（backboardd/MSUEarlyBoot/mobileactivationd/audiomxd/remoted）对 `/chosen` 做 keys 数组枚举得到 **19 个 key，含 display-scale(idx 14)/display-rotation(idx 13)（kS=1 kR=1）** 但从未读取 display-scale → getter 仍未运行、缓存短路/分支差异仍未解。

### 3.3 参考实现（annibale，pinned）交叉核对

- `xnu/files/iokit/Kernel/MiniIOMobileFramebuffer.cpp`：默认 `kFBDefaultWidth=1125`、`kFBDefaultHeight=2436`（D22）、`kFBDotsPerInch=458`、`kFBDefaultScale=3`；TUNABLE boot-args `fbwidth`(1125)/`fbheight`(2436)/`fbpitch`(0)/`fbscale`(0)/`fbtrace`(3)；**只有 `gFBScale!=0 && !=3` 才改写 `/chosen/display-scale` 与 `/product/artwork-scale-factor`**。
- `MiniFramebufferUserClient.inc`：`kFBMethodGetDisplaySize(8)` 返回 `fWidth/fHeight`；`GetDotPitch(28)=gFBPitch?gFBPitch:kFBDotsPerInch*fWidth/kFBDefaultWidth`；`GetID(7)=1`、`IsMainDisplay(18)=1`。
- `xnuloader/identity_v57.h`（前缀 `v57_`）：root 7 props（target-type V57、manufacturer Apple Inc.、target-sub-type V57AP、compatible `V57AP\0iPhone18,3\0AppleARM\0`、model iPhone18,3、device-tree-tag `EmbeddedDeviceTrees-11156.160.23`、device_type bootrom）；product 102 props（artwork-scale-factor=3、product-id `17af4e7fd5db10aeff272d7e6f43e9e8cb96c1ad`、product-name `iPhone 17`、artwork-device-idiom phone、unique-model V57AP、sub-product-type iPhone18,3 等）；haptics 3、buttons 1（home-button-type=2）、audio 1（acoustic-id 0x1f57）、camera 63；annibale 对 gamut→`sRGB`、front-cam-rotation-isp→0。
- `mkstandalone.py:27` 默认 `"bt=4 cam=5 torch=1 fbwidth=1206 fbheight=2622 fbpitch=460"`；Ace5-lab 注释：系统须载真机身份 iOS 才知道屏幕尺寸，否则 MG 报 unknown screen class。
- **boot_args 来源**：DarwinBoot 的 `boot_args.commandLine` 取自 `Request->BootArgs`（= board.toml `payload.kernel_args` / unixnu.toml `args`），**不是** ADT `/chosen/boot-args`；故 `fbwidth/fbheight/fbpitch` 必须写在 kernel_args。

### 3.4 `1125x2436/0` 的来源

v65 结论不变：`1125x2436` 来自 MiniIOMobileFramebuffer 默认几何；`/0` 即 preferredScale=0。v66 把 FB 几何改为 1206×2622 并换 iPhone18,3 身份后，分辨率随之改变，说明几何/身份链路生效，但 scale 仍 0。

## 4. v66 实现（最小修复）

1. 新增 `scripts/fairlady_identity_v57.py`：由 `identity_v57.h` 机械转换的纯数据表（root/product/haptics/camera/buttons/audio；`table(kind)` 返回 `[(name, bytes)]`）。
2. `scripts/make-fairlady-adt.py`：
   - 载入 identity 模块；新增 `FB_BOOT_ARGS = 'fbwidth=1206 fbheight=2622 fbpitch=460'` 与 `identity_properties(kind)`（gamut→`b'sRGB\0'`、front-cam-rotation-isp→u32 0）；
   - `/device-tree` 改为 identity root + `platform-name=t8150`（删除旧 model/compatible）；
   - `/product` 改为 identity product + 子节点 haptics、audio；新增 root `/buttons`；
   - `/chosen` boot-args 追加 `FB_BOOT_ARGS`。
3. `scripts/test-adt.py`：新增 v66 断言（root model/compatible/target-type/platform-name；product product-name/product-id/idiom/unique-model/sub-product-type/gamut sRGB/front-cam-rot 0/scale 3/len==103；haptics closed-loop=1；audio acoustic-id；buttons home-button-type=2；boot-args 全串；FB_BOOT_ARGS 值）。
4. `board.toml`：`payload.kernel_args` 末尾追加 `"fbwidth=1206", "fbheight=2622", "fbpitch=460"`；`payload-root/EFI/UniXNU/unixnu.toml` 同步加入（`b576294`）。
5. `.github/workflows/firmware.yml`：EDK2 工具链步骤前加 `sudo apt-get update`（修 firmware 404）。
6. 内核源码/补丁**未改**；`kernel-v66.macho` 直接复用 v65。

## 5. 实机结果（单次 RAM-only）

- 时间线（Windows，2026-12-22）：
  - 20:20:45 启动 `run-v66.ps1`（输出见 `run-v66.out.txt`）；**56.1 s** 处脚本被外部中断退出（未走完 120 s 观察窗），此时已采 44 份 live-log（`001_2p0s`…`044_56p1s`）+ 4 张 OEM 截屏（2.0/17.0/32.1/47.1 s）。
  - 设备仍留在 `fairlady-uefi` fastboot 常驻 loader；本会话以 `fastboot oem live-log` / `oem screenshot` / `oem get_staged` 只读续采：`v66_live_log_after.txt`（elapsed 110.992 s）、`v66_live_log_after2.txt`（123.078 s）、`v66_screen_after.bmp`、`v66_live_log_final.txt`（**elapsed 162.415 s**）。
  - `fastboot oem reboot` 成功；`15.2 s` 后 Android ADB 回连（20:24:33，`3B164G01TZH00000 device`）。
- 稳定性：**panic=0**；末帧 `owner=1 heartbeat=11364 stage=663 stage_count=1191 panic=0 fault=3390 banner=0`、`screen_ready=1 fb=1216x2640 row=4864 elapsed=162.415s`；`stage_label=last_label=S6.30 XR 93 2 9`；`substage=1 sub_count=0 label=S6.28 AMFI Q6 launchd_cache_loader 1` —— 162 s 无 panic，oem reboot 回 Flyme 成功。
  - 末段 `heartbeat=11364 / stage_count=1191 / fault=3390` 在 110.992 s、123.078 s、162.415 s 三帧完全一致（stage ring 最后事件 `#1382 t=+29.239s CommCenter`）→ SpringBoard 写入 BRK note 后系统停滞；XNU 未 panic、常驻 loader 正常应答。
- 断言（v66）：`panic_reason=V61BRK v60done=1 name=SpringBoard pid=a4 esr=f2000000 pc=1bf36ed60 lr=1bf36ed60 x0=1018d4151 x1=8000100 x2=1 x3=0 x4=2057cc110 x5=12 x6=0 x7=2078de2a0 err=0 len=120 msg=FBSDisplayMode cannot be configured as requested : <FBSDisplayMode: 0x10194c8c0; infxinf@0x (1206x2622/0) 60Hz sRGB SDR>`。
  - **分辨率已由 1125×2436 变为 1206×2622**（fbwidth/fbheight + iPhone18,3 身份生效）；**preferredScale 仍为 0**；**FBSDisplayMode 断言未消失**。
- 截屏（5 张，均 1216×2640×24bpp BMP 9,630,774 B）：黑底苹果标 + 进度条，底部 `V31 LOGO MODE S6.45 S6.27 SIGS_OK`、`HK=3390 VFOK=2493 VFFL=90 VFR=0X00000001 FAST=807 REC=0 FE=3390 PAN=0` —— **仍是早期 LOGO MODE 占位，非正式 UI；触控未验证**。
- UEFI console tail：`fairlady v43: command line: -v serial=0 … native-ufs-root=1 native-ufs-diagnostics=1 fbwidth=1206 fbheight=2622 fbpitch=460 …`、`fairlady v43: kernel va=0xFFFFFFF007004000 pa=0x8C0004000 video=0xFC800000 1216x2640 row=4864`、`payload volume published (167772160 bytes) after 4090 ms` —— kernel_args 确实送达 XNU。

### 5.1 遥测（v66 末帧 note，对比 v65）

```
V63 pT=198 pM=62 pB=0 p0=0 pF=0 pE=62 pO=0 mp=96beaac0 md=96beaac0 pe=fffffff296c876a0
    qT=418 qM=1 qX=0 q0=0 qD=1 qN=0 qS=0 qL=4 qV=0 qE=0 qP=display-rotation
    uT=0 uM=0 uX=0 u0=0 uD=0 uN=0 uS=0 uL=0 uV=0 uE=0 uP=- kO=1 kP=1 kD=1 kL=4 kV=3
V64 bT=418 bS=0 bR=1 bA=3 bC=0 bF=0 b0=0 bL=16 bP=fffffff296c84ae0 bN=pab-scaler-index
    bLL=10 bLP=fffffff296c84180 bLN=product-id pT=0 pS=0 pR=0 pA=0 pC=0 pF=0 p0=0 pL=0 pP=0 pN=-
V65 yT=2 yS=0 rT=0 rS=0 cT=63 cS=0 cR=1 pC=61 pN=0 nL=176
    kT=46 kE=chosen kC=19 kS=1 kR=1 kI=14 kJ=13 kD=dram-base lK=IORegistryEntryProp lP=remoted lD=46
```

| 指标 | v65 | v66 | 说明 |
| --- | --- | --- | --- |
| `yS/rS/cS`（display-scale 请求） | 0/0/0 | **0/0/0** | 仍未请求 `/chosen/display-scale` |
| `cR`（display-rotation on chosen） | 1 | 1 | 唯一一次 rotation 读取不变 |
| `cT`（chosen 属性读取总数） | 470 | **63** | 换身份后用户态对 `/chosen` 访问模式显著变化 |
| `pC/pN`（chosen from_path） | 408/0 | 61/0 | 同上 |
| `nL`（ring 事件数） | 980 | 176 | 同上 |
| `kT/kE`（keys 数组请求/entry） | 75/product | 46/chosen | v66 末帧 keys 请求主体变为 `/chosen` |
| `kC/kS/kR/kI/kJ/kD` | 5/0/0/-1/-1/- | **19/1/1/14/13/dram-base** | **v66 多个进程对 `/chosen` 枚举 keys，看到 display-scale(14)/display-rotation(13) 但从未读取 display-scale** |
| `lK/lP/lD` | IORegistryEntryProp/aonsensed/313 | IORegistryEntryProp/remoted/46 | |

- v66 ring（跨全部日志去重后）显著事件：`Kcn19 s1 r1` 共 27 次（backboardd 多次、MSUEarlyBoot、mobileactivationd、audiomxd、remoted 多次），全部命中同一 19-key `/chosen` 数组（s1 r1）；`6503 Bc` 读取集中在 `osenvironment`×41、`software-behavior`×37、`IORegistryEntryPropertyKeys`×27、`security-mode-chan`×3、`mac-address-ethern`×2 等；**`scale|display|rot|artwork` 键属性读取（除 keys 数组）仍为 0 条**；`B.pab-scaler-index backboardd` 1 次。
- 对照 v65：`kT=75 kE=product kC=5 kS=0 kR=0`；v66 `kT=46 kE=chosen kC=19 kS=1 kR=1` 说明 iPhone18,3 身份/product 属性补全后，backboardd/MSUEarlyBoot 等走到的 MG/IOKit 分支发生了变化（keys 枚举里已经“看见” display-scale），但未发出对 display-scale 的属性读取。

## 6. 结论

1. **身份 + FB 几何最小修复部分生效**：`(1125x2436/0)` → **`(1206x2622/0)`**，说明 iPhone18,3（annibale v57）身份与 `fbwidth/fbheight/fbpitch` kernel_args 已进入 MG/FB 链路（MiniIOMobileFramebuffer `GetDisplaySize` 返回 1206×2622）。
2. **preferredScale 仍为 0，FBSDisplayMode 断言未消失**：SpringBoard 仍在同一断言点 BRK（v66 `pc=lr=1bf36ed60`，esr f2000000）。
3. **display-scale 仍未从 `/chosen` 读取**：`cS=0`、`yS=0`、`rS=0`、`qS=0`、`bS=0`（v63/v64/v65/v66 四轮一致）；MG `screen-parameters` getter（静态无提前退出、执行必读 display-scale）在 162 s 内仍未执行。
4. **新线索**：v66 起 backboardd/MSUEarlyBoot/mobileactivationd/audiomxd/remoted 对 `/chosen` 做 keys 数组枚举得到 19 key 且 `kS=1 kR=1 kI=14 kJ=13`（display-scale 已在 keys 中），但随后没有读取 display-scale；同时 `cT` 470→63、`nL` 980→176、`kT` 75→46，说明身份/product 属性改变后用户态分支已改变。
5. **稳定性**：162.4 s 无 panic，oem reboot 成功，15.2 s 后 Android ADB 回连；屏幕仍 V31 LOGO MODE 占位（非正式 UI），触控未验证。`device_runtime_tested` 仍不得写 true（未进入锁屏/桌面，仅断言文本与遥测）。

## 7. 阻塞点与 v67 方向

- 阻塞点：`preferredScale=0`（`FBSDisplayMode` validityCheck 断言）——`main-screen-scale`（screen-parameters @0xc float）未走 IOKit `/chosen/display-scale` 或返回 0。
- 待查（v67 最小动作，先静态后实机）：
  1. 在 23G90 DSC 里定位 `FBSDisplayMode` 断言的构造调用方，确认 `scale` 输入究竟是 MG `main-screen-scale`（`SNfDJgQFV2Xj7+WnozcJPw`）还是 `IOMobileFramebuffer` userclient 直接返回的数值（`gFBScale=0` 时是否被当作 0）。
  2. 追查 MG `main-screen-scale`/`screen-parameters` 的内部缓存/回退：若 `screen-parameters` 从 MG cache plist 或 memory 里的 Data seed 取值（含全 0 的 0x18 CFData），则 getter 不会运行而 scale 直接得 0；需在 23G90 DSC 里核对 MG answer 缓存与 `screen-parameters` 的 `f98/f9a` 元数据，确认是否需要向 Data 卷 cache plist 或 MG 数据源注入正确 CFData（0x18、float@0xc=3.0）。
  3. 核对 `IOMobileFramebuffer` userclient 对外发布的 scale（`gFBScale`/`GetScale` selector）与 `fbscale=3` boot-arg 是否应加入 kernel_args（annibale 仅在 `gFBScale!=0&&!=3` 时改 `/chosen/display-scale`；当前 FB 是否向用户态报 scale=0 需确认）。
  4. 维持约束：不写盘；修改前先静态确认 + CI；最多一次 RAM-only。
- 本轮未改 `porting`/`board` 以外任何内核代码，未写盘。

## 8. 归档清单

- VM：`v66/evidence-v66/{raw/v66,runtime,windows/v66}`（raw 59 文件 / runtime 5 张 JPG + runtime_result.json + manifest）。
- 证据 zip（SHA-256）：`v66-raw.zip` `9aa28b253116e3b04d03db3b3884bfa9ac6110dc22bd341905baa7523c5dcc67`（222,605 B）、`v66-windows.zip` `61525c35646713a5fc5b08097964d91d92f17bb9959e326f72109397074f078e`（10,814 B）、`v66-runtime.zip` `b030c21fdecbc53e1b5eb2a41b6a11e4273474b1694c657c658a320795599ee2`（286,589 B）。
- `runtime/runtime_result.json`（6,826 B，SHA-256 `6f41c71a0bc1a8e24470cefd4b1dfd2d590d108527f6dbc3f424000be32742f3`）、`runtime/v66-runtime-manifest.csv`（7,200 B，69 行，SHA-256 `dfc4c85807f0ebbbd45560e906c80769b7128f833a46d8c6c8a8db264d9ab255`）、5 张 BMP→JPG 预览（`v66_screen_001_2p0s.jpg`、`v66_screen_013_17p0s.jpg`、`v66_screen_025_32p1s.jpg`、`v66_screen_037_47p1s.jpg`、`v66_screen_after.jpg`）。
- firmware 失败日志归档：`v66/ci-failures/fw51032211780.zip`（29,261 B）、`fw51032211780_rerun.zip`（61,090 B）、解压 `v66/ci-failures/fw51032211780/`（含 `0_build.txt` 与 `build/8_Install the EDK2 toolchain.txt`）。
- Windows 侧：`C:\Users\Administrator\Doubao\chats\2026-12-22\new-chat-4\v66\`（raw 日志、BMP、run-v66.out.txt、run-v66.ps1、payload/firmware/json/SHA256SUMS）。
- 同步 CDN：v66-raw.zip `https://aka.doubaocdn.com/s/yTpoU3G5UI`、v66-windows.zip `https://aka.doubaocdn.com/s/95iezbeURn`、v66_live_log_after2 `https://aka.doubaocdn.com/s/KibYBI6Pv1`、v66_live_log_final `https://aka.doubaocdn.com/s/HudXLkCyhV`、v66_screen_after.bmp `https://aka.doubaocdn.com/s/S1I9H8N8vY`、run-v66.out.txt `https://aka.doubaocdn.com/s/oJncXOZSIn`；v66 payload `https://aka.doubaocdn.com/s/f0MBwz5a5q`、payload json `https://aka.doubaocdn.com/s/G8kahSdUCA`、firmware `https://aka.doubaocdn.com/s/s1tJGNuxjk`、run-v66.ps1 `https://aka.doubaocdn.com/s/tfU2BMu2gR`、SHA256SUMS `https://aka.doubaocdn.com/s/DJ1qWFm9ta`。
- 注：`run-v66.ps1` 首次运行被外部中断时，`fastboot_v66.log` 被脚本首行 `Remove-Item` 清过，当前 725 B 只含后被 abort 的第二次调用；首次 0–56.1 s 的完整输出在 `run-v66.out.txt`（22,705 B）。