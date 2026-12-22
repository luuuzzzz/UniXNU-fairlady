# v64：IOKit bin_buf/plain handler CHECK 前入口遥测（`display-scale` 请求从未到达内核）

日期：2026-12-22（Asia/Shanghai）
基线：v63（`/chosen/display-scale` 内核可读 `kO=1 kP=1 kD=1 kL=4 kV=3`，但 `display-scale` 的 bin_buf trace 从未命中，`qM=1 qP=display-rotation`，plain 路径 `uT=0`），SpringBoard/contextstored 仍以 `FBSDisplayMode cannot be configured as requested : <FBSDisplayMode: ...; infxinf@0x (1125x2436/0) 60Hz sRGB SDR>` 断言退出。

## 1. 假设与修改
- 假设：v63 唯一未埋点的内核出口是 `is_io_registry_entry_get_property_bin_buf` / `is_io_registry_entry_get_property` 开头 `CHECK(IORegistryEntry, registry_entry, entry)` 直接返回 `kIOReturnBadArgument`；也可能用户态 MobileGestalt 根本没有发出 `display-scale` 请求（或走了缓存/回退分支）。v64 在两个 handler 的 `CHECK` **之前**加无侵入入口遥测，把“是否到达内核 handler”与“是否被 CHECK 拦下”彻底分开。
- 修改（patch 0026 `xnu12377/patches/0026-fairlady-v64-io-entry-telemetry.patch`，commit `34bc544`）：
  - `FairladyV64State` 记录 bin_buf 入口总数 `bT`、`display-scale` 精确名计数 `bS`、`display-rotation` 精确名计数 `bR`、含 "scale" 名字计数 `bA`、`OSDynamicCast` 成功/失败 `bC`/`bF`、空名称 `b0`、最后 scale-ish 名长度/指针/截断名 `bL`/`bP`/`bN`、最后任意属性名长度/指针/名称 `bLL`/`bLP`/`bLN`；
  - plain handler 同样入口字段 `pT/pS/pR/pA/pC/pF/p0/pL/pP/pN`；
  - `kern_exec.c` 追加 `fairlady_v64_extra[448]`，V61BRK note 追加 `V64 ...` 字段；
  - 遥测只统计，不改变 IOKit/LAUNCHD/MACF 任何返回语义，不改 `kernel.json`/`payload.json` 资格。
- 构建门禁：`tools/build-fairlady-xnu12377.sh` 与 `.github/workflows/xnu.yml` 同步加入 0026 应用与 marker 门禁（static build_script marker `fairlady_v64_extra`，built-tree marker `fairlady_v64_extra[448]`/`fairlady_v64_len`）。
- 约束遵守：不修改厂商 PE32，不手改资格，不跳过/弱化门禁，不写 UFS/GPT，不重写 unixnu，不持久化 set_active；本轮只做一次 RAM-only 实机。

## 2. 构建与静态核对
- 补丁：过程中删除一个未使用变量 `name_len` 后重新生成，隔离 apply 测试 `PATCH_APPLY_OK`；最终补丁 SHA-256 `b0426d1425e5eb3a7f7b10bcea62fd55dfe2931c65dca377ce42afdbb9291644`。
- CI：workflow_dispatch run `51014819517`（job `157499859210`）success，artifact `fairlady-xnu-91`（id `17530197314`，235,917,747 B）。
- kernel：`v64/kernel-v64.macho` 138,784,064 B SHA-256 `d5efe70c457a8ef892fa5bd6b9a58b7660142882f3799b62fa809044dede29c9`；`strings -a` 命中完整格式串 ` V64 bT=%u bS=%u bR=%u bA=%u bC=%u bF=%u b0=%u bL=%u bP=%llx bN=%s bLL=%u bLP=%llx bLN=%s pT=%u ... pN=%s`。
- payload：`v64/Mu-fairlady-payload-v64.img` 167,772,160 B SHA-256 `b08f3d734727472dcdbbea52db9d7a86ce94591871302ca4a8e24b3ec726914b`；`payload-v64.json` SHA `1def032d4d5e0004e46c73d2e7c9d907cc2ee3879fa06f3046e08902871e62b3`；`verify-v64.log`（`verified:true`）SHA `5c4e42299e43f0931b4ede2d389e6d9230af2aab59d338873f93744440f923c3`；`payload-root/EFI/UniXNU/Payloads/kernel.macho.adt` 11,724 B SHA `ce786ce2c898c8f0cafdd9e0e33a9e5d7d746f975a0e5f7c4126b5c70e9bf210`。
- 固件：`v64/Mu-fairlady-v64.img` 3,313,664 B SHA `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`（与 v63 相同副本）。
- payload 组装首次失败（`payload-root is incomplete: .../EFI/UniXNU/UniXNU.efi missing`），从 `v63/payload-root` 复制 `UniXNU.efi`、`Payloads/DarwinBoot.efi`、`unixnu.toml` 后成功。

## 3. 实机结果（v64，单轮 RAM-only）
- 准备：设备起初停在 `fairlady-uefi fastboot`、adb 为空，先手工 `fastboot -s fairlady-uefi oem reboot`（rc=0）回到 Android ADB。
- 第一次 `run-v64.ps1` 失败：脚本为无 BOM UTF-8，PowerShell 将 `沙漏验机` 路径解码错误导致 adb/fastboot “not recognized”，最终 `ABORT: bootloader fastboot device not seen`（该次未进入 RAM-only，未产生内核遥测）；改写为带 UTF-8 BOM 后第二次成功（Windows 侧 11,887 B，VM 版 11,884 B SHA `0961acb65d9ec2cee255c9b43939fb47a7527144b7fc5fc942be713f6bd89c2c`，两版哈希不同，均保留记录）。
- 时间线（`fastboot_v64.log`）：脚本 17:25:58.320 起、17:30:11.958 止；bootloader device seen after 8.3s；`fastboot boot` 17:27:25.638 OK（0.261s）；`fairlady-uefi` 27.3s 出现；`stage` 17:27:58.423 OK（4.778s）；`oem ramdisk` 17:27:58.498 OK（0.035s）；94 份 live log（2.0s–119.70s）+ 8 张 BMP（各 9,630,774 B）；120.43s 发送 `oem reboot`；133.35s 观察到 Android ADB（`rebootSent=True resetSeen=True captures=102`）。
- 末帧 `v64_live_log_094_119p7s.txt`：`owner=1 heartbeat=48691 stage=645 stage_count=1594 panic=0 fault=15698 banner=0`；`screen_ready=1 fb=1216x2640 row=4864 elapsed=118.622s`；`stage_label=S6.30 EX 332 0 xpcproxy`；`substage=1 label=S6.28 AMFI Q6 launchd_cache_loader 1`；`fault kind=0x1 result=0 esr=0 elr=0 far=0 spsr=0 hk=15698 vf_ok=11529 vf_fail=12 fast_ok=4157 recover_ok=0`。
- 崩溃现场：SpringBoard pid 140 仍以 `pc=lr=1b6462d60`、`esr=f2000000` 触发同一 FBSDisplayMode 断言 `infxinf@0x (1125x2436/0) 60Hz sRGB SDR`；全程 94 份 live log 无 `panic=1`。
- v63 遥测（末帧）：`pT=1048 pM=387 pB=0 p0=0 pF=0 pE=387 pO=0 mp=e796e200 md=e796e200 pe=fffffff54deccf40 qT=1391 qM=1 qX=0 q0=0 qD=1 qN=0 qS=0 qL=4 qV=0 qE=0 qP=display-rotation uT=0 ... kO=1 kP=1 kD=1 kV=3`。
- **v64 遥测（末帧）**：`bT=1391 bS=0 bR=1 bA=3 bC=0 bF=0 b0=0 bL=16 bP=fffffff54dece2a0 bN=pab-scaler-index bLL=27 bLP=fffffff54decd940 bLN=IORegistryEntryProperty pT=0 pS=0 pR=0 pA=0 pC=0 pF=0 p0=0 pL=0 pP=0 pN=-`
  - bin_buf handler 入口共 1391 次；`display-rotation` 精确名到达 **1 次**；`display-scale` 精确名到达 **0 次**（`bS=0`，且 `bC=0`/`bF=0`，说明**不是被 CHECK/OSDynamicCast 拦下**）；
  - plain handler 入口全程 **0 次**（`pT=0`）；
  - 含 "scale" 的名字共 3 次，最后一个是 `pab-scaler-index`（长度 16）；
  - 最后一次任意属性请求名长度 27，截断记录为 `IORegistryEntryProperty`（`bLN`，指针 `fffffff54decd940`），与 MobileGestalt 先取 `IORegistryEntryPropertyKeys` 数组的路径吻合。
- 屏幕：8 张 BMP 转 JPG 后首张（2.0s）与末张（108.2s）目视——黑底苹果标 + 白色进度条，底部 `V31 LOGO MODE`；末张 `HK=15681 VFOK=11515 VFFL=12 FAST=4154 REC=0 FE=15681 PAN=0`。**不是锁屏/SpringBoard，触控未验证。**

## 4. 本轮新增静态取证（供 v65 使用）
- MobileGestalt `screen-parameters` getter `0x1b22ba89c`：x20=`0x1b23194c9`（`"IODeviceTree:/chosen"`），先以 x1=`0x1f1ead700`（CFString `display-scale`）、w2=0、w3=0、w4=1 调 helper `0x1b22abebc`，再以 x1=`0x1f1ead720`（CFString `display-rotation`）、w3=-1 调同一 helper，随后 `cmn w0,#1`。全 libMobileGestalt 中引用这两个 CFString 对象的位置只有这两处（adrp/add 于 `0x1b22ba8dc/0x1b22ba8e0` 与 `0x1b22ba8fc/0x1b22ba900`），helper `0x1b22abebc`/`0x1b22aaf3c` 共 34 个调用点。
- helper `0x1b22abebc`：保存 x4→x23、x3→x19、x1(key)→x21、x0(path)→x22，先调 `0x1b22aaf3c`；返回非空时做 CFType 校验（`0x1b25a2a00` CFGetTypeID 与 `0x1b25a2a70` 比较、`0x1b25a2a80` w1=9），失败回退到 x3（scale 回 0、rotation 回 -1）；x0 为空时走 `0x1b22abf38` 分支（`strrchr 0x2f`、调 `0x1b22aa9a0` 与 `0x1b25a3160` 日志路径）。
- `0x1b22aaf3c` 关键点：**x2≠0 分支先用 CFString `0x1f1eb66a0`（data 为 `"IORegistryEntryPropertyKeys"`）调 `0x1b25a2e80`→`0x197ebabdc`（`IORegistryEntryCreateCFProperty` wrapper）取回属性名数组**，再调 `0x1b22b017c(entry, cfarray, key, x3)` 遍历数组（`0x1b25a2800` count、`0x1b25a2820` 取值、`0x1b25a2810` 类型），对每个元素调 `0x1b22acdbc(element, key, x3)`，命中则 tail-call `0x1b25a2e80` 用**数组中匹配到的 key 字符串**再取属性；x2==0 分支才直接 `IORegistryEntryCreateCFProperty(entry, key, NULL, 0)`。
- `0x1b22acdbc`：校验 CFString 类型、长度非 0、`CFStringGetCharacterAtIndex(str,0)` 与 w21 比较，再取 C 串并 `snprintf(buf,0x5e,"%s%s","MGCopyAnswer",cstr)`（`0x1b23194b7`/`0x1b23194c4`）后调 `0x1b25a2770`。
- libIOKit：`SearchCFProperty 0x197ebabf0` 读全局标志字节 `0x1ea361550`（初值 bit0=1），bit0=1→bin_buf stub `0x197ecc1e0`（msgh_id 0xb49），否则 options bit0→递归 `0x197f3cbb8`，否则 plain stub `0x197f3a53c`（msgh_id 0xaf5）；标志在 `0x197ebf3f8`（函数 `0x197ebf3b0`，比较全局 `0x1eccf878` 与 `0x1335184`）被清 bit0。
- 内核侧：`gIORegistryEntryPropertyKeysKey` 在 `IOUserClient.cpp` 约 4019 行分支 `obj = entry->copyPropertyKeys()`（`IORegistryEntry::copyPropertyKeys()` → `getPropertyTable()->copyKeys()`，返回 OSSymbol 的 OSArray）；`CHECK` 宏为 `OSDynamicCast` 失败即 `return kIOReturnBadArgument`。
- `1125x2436` 来源：annibale `MiniIOMobileFramebuffer.cpp`（pinned `8ef044f266931565e7a7141e94f18a365c89554e`）默认发布 `1125×2436@60`（`kFBDefaultWidth/Height`），且**仅当 `gFBScale` 非 0 才写 `/chosen/display-scale`、`/product/artwork-scale-factor`**（见 `docs/2026-12-22-v61-persistent-v61brk-note.zh.md` 第 48 行）。
- Data seed 复核：`owner-data-44gib.dbr` 非零页只有 `MobileGestaltHelper`/`_mobilegestalthelper` 等字符串，无 `oBbtJ8x`/`mobilegestaltcache`/`screen-parameters`/`com.apple.mobilegestalt`，即 seed 不含 MG 缓存。

## 5. 结论与下一步
- 结论：
  1. `display-scale` 的属性请求**根本没有到达内核 bin_buf/plain handler 入口**（`bS=0`、`pS=0`），因此 v63 遗留的“CHECK 拦截”假设被排除；阻塞点前移到**用户态 MobileGestalt/IOKit 发出请求之前**。
  2. `display-rotation` 到达 bin_buf 入口 1 次，说明 `/chosen` 路径解析与 key 传递链路本身可用；两者在同一次 getter 中先后调用，差异必须来自 key 名/keys 数组匹配、CFString→C 串转换、CFType 校验回退或 MG 运行期缓存分支。
  3. plain 路径全程 0 次，`SearchCFProperty` 标志字节 bit0 未被清除（本轮无 `0x197ebf3f8` 触发迹象）。
  4. 断言文本未变（仍 `1125x2436/0`），屏幕仍 V31 LOGO MODE，未进入锁屏/桌面，触控未验证。
- 下一步（v65，最多一次 RAM-only 实机）：
  1. 在内核 MIG getter 入口增加**最近 key 名字环形遥测**，抓取 MobileGestalt 实际请求的 key 序列，判定是 key 名不同、CFString 转换失败、缓存/回退分支还是未走到请求；
  2. 对 `gIORegistryEntryPropertyKeysKey` 返回的 OSArray 做内省（是否包含 `display-scale`/`display-rotation`、索引、序列化长度）；
  3. 静态核对 `display-rotation` 与 `display-scale` 在 MG 侧的分支差异，对照同版本 iOS 26 真机/参考实现确认正确 key/节点；
  4. 最小修复后构建 v65，实机记录请求键、`preferredScale`、分辨率及 FBSDisplayMode 断言是否消失。

## 6. 归档清单（SHA-256）
- `v64/kernel-v64.macho` `d5efe70c457a8ef892fa5bd6b9a58b7660142882f3799b62fa809044dede29c9`
- `v64/kernel-v64.json` `ab8f31f93bd4137bd09dad7dee3d9979e8552ed9b3259437fbafd55755b1a7aa`
- `v64/Mu-fairlady-payload-v64.img` `b08f3d734727472dcdbbea52db9d7a86ce94591871302ca4a8e24b3ec726914b`
- `v64/payload-v64.json` `1def032d4d5e0004e46c73d2e7c9d907cc2ee3879fa06f3046e08902871e62b3`
- `v64/verify-v64.log` `5c4e42299e43f0931b4ede2d389e6d9230af2aab59d338873f93744440f923c3`
- `xnu12377/patches/0026-fairlady-v64-io-entry-telemetry.patch` `b0426d1425e5eb3a7f7b10bcea62fd55dfe2931c65dca377ce42afdbb9291644`
- `v64/evidence-v64/runtime_result.json` `b6cdd5e02dbe2ae431ff0203140e54cac65de435840f233404009bfcf3370036`
- `v64/evidence-v64/v64-runtime-manifest.csv` `56dabfebda02342678b6d9a5aff3f88bcb387c22c7cc8f0bdaf83fc6bfb1cad2`
- `v64/evidence-v64/v64-evidence-runtime.zip` `00bb8ba2b33db531eaad12070fd22cbad642fd012662bb50ee4a27bee291c2c7`
- `v64/evidence-v64/v64-raw-evidence.zip` `9d24ed14ea2159281a119499703be4f891fee498addc8d8ea4d532373c40fa55`
- `v64/evidence-v64/v64-windows-evidence.zip` `44e80422568d0f0a1849a8d648233a512e7759fa3c59d11c7a98a43d2a9e426e`
