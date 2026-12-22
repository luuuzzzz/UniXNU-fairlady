# v65：MIG getter 最近 key 环形遥测与 MG keys 数组内省（fairlady / SM8850）

- 日期：2026-12-22
- 设备：OnePlus 15T fairlady（PLZ110 / SM8850，16GB RAM，AA616_P_7_A0020 1216×2640，synaptics-s3910，Flyme 12.7 基线）
- 模式：**仅 RAM-only**（`fastboot boot Mu-fairlady-v65.img` → `fairlady-uefi` → `fastboot stage payload` → `oem ramdisk`；CPU0 常驻 loader + CPU4 跑 XNU）
- 约束遵守：未写 UFS/GPT、未重写 unixnu、未 flash/erase、未持久化 set_active、未改厂商 PE32、未跳过或弱化任何门禁；本轮**仅一次** RAM-only 实机。

## 1. 本轮目标（用户 v65 口径）

1. v64 归档与双端同步校验（已完成，见 `docs/2026-12-22-v64-io-entry-telemetry.zh.md`）。
2. 在内核 MIG getter 入口增加"最近 key 名字环形遥测"，抓 MobileGestalt 实际请求的 key。
3. 静态核对 MG `screen-parameters` getter 的 `display-rotation` / `display-scale` 分支差异，并查清 `1125x2436/0` 来源。
4. 对照 iOS 26 真机/参考实现确认正确 key/节点，做最小修复后构建 v65，最多一次 RAM-only 实机，记录请求键、preferredScale、分辨率及 FBSDisplayMode 断言是否消失。

## 2. 构建与产物

| 项 | 值 |
| --- | --- |
| 分支 / fork | `bringup/m0-build-chain` / `luuuzzzz/UniXNU-fairlady` |
| commit 序列 | `1d20abe`(v64 归档) → `d7f21cb`(v65 patch 0027 + 门禁) → `eaf93bb`(门禁 `grep -qF` 修复) |
| Actions run（失败） | `51029082160`（`d7f21cb`）：步骤 13 `BLOCKED: v65 MIG getter key telemetry missing`，根因门禁 `grep -q 'fairlady_v65_extra[512]'` 中 `[512]` 被当作 BRE 字符类；改为 `grep -qF` |
| Actions run（成功） | `51032240189`（`eaf93bb`），artifact `fairlady-xnu-93`（id `17537417050`） |
| 内核补丁 | `xnu12377/patches/0027-fairlady-v65-mig-getter-key-telemetry.patch`（344 行，SHA-256 `70e897cbfacaf9f30d2b44c03313eaf1a3ea8eaed6c8df8b6cfedd75256936c6`） |
| overlay | `xnu12377/files/osfmk/console/fairlady_early_screen.c` 新增导出 `fairlady_early_log_event()`（只写 48 条 log ring + commit，不动 stage/stage_count/stage_label/last_label/heartbeat） |
| kernel-v65.macho | 138,784,424 B，SHA-256 `fc41298ba334032e9404184abe8d750d8bd6ced76bfd97b653bb21586bc1d200`，`loadable=true`、`instruction_relocation_complete=true`、`runtime_qualified=true`、`device_runtime_tested=false` |
| Mu-fairlady-payload-v65.img | 167,772,160 B，SHA-256 `1fe379bf19d2c1d7e8e14139d68a3e43ecfaa39f95221c328bcc48fa5d6befd9` |
| payload-v65.json | 2,054 B，SHA-256 `395b45bde0e8f8aa12d9a28554947f2adcc53b7cd0042631e1c9d8ae64514428`，`verify-v38-final-payload.py` → `"verified": true` |
| ADT（payload 内） | 11,724 B，SHA-256 `cf3e9f11f047f7324a913e94a193173391614d677a24126b365772703326c3e3`；board.toml `chosen.display-scale=3`、`chosen.display-rotation=0`，payload 内含 `artwork-scale-factor` |
| 固件 Mu-fairlady-v65.img | 3,313,664 B，SHA-256 `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`（与 v64 相同，固件未变） |
| run-v65.ps1 | 11,887 B（UTF-8 BOM），SHA-256 `a9ad5e79b9907b0265165797d75c4f6a54b5616266b50b12617d8011f0382225`（由 v64 脚本改名而来，本轮修正了 payload 期望哈希：原为 v64 的 `b08f3d73…`） |
| 内核二进制标记核验 | `V65 yT=%u yS=%u`、`fairlady_v65_trace_entry`、`fairlady_v65_trace_from_path`、`fairlady_early_log_event` 均在 `kernel-v65.macho` 中命中 |

## 3. 静态核对结论（决定性）

### 3.1 MG `screen-parameters` getter 的结构

反汇编 `0x1b22ba89c`（DSC 23G90 内 MobileGestalt）：

```
1b22ba89c: pacibsp / sub sp / 保存寄存器 / 栈保护
1b22ba8d4: adrp/add x20, #0x1b23194c9      ; x20 = "IODeviceTree:/chosen"
1b22ba8dc: adrp/add x1,  #0x1f1ead700      ; CFString "display-scale"
1b22ba8e8: mov w2, #0   mov w3, #0   mov w4, #1
1b22ba8f4: bl  #0x1b22abebc                ; 第一次调用 helper（fallback = 0）
1b22ba8fc: adrp/add x1,  #0x1f1ead720      ; CFString "display-rotation"
1b22ba908: mov w2, #0   mov w3, #-1  mov w4, #1
1b22ba914: bl  #0x1b22abebc                ; 第二次调用 helper（fallback = -1）
1b22ba918: cmn w0, #1
1b22ba91c: b.eq #0x1b22ba960               ; 第一次条件分支出现在两次调用之后
```

- **两次 helper 调用之间没有任何条件分支**：函数序言到 `0x1b22ba8f4` 之间也没有 `cbz/cbnz/tbz/b.cond`。
- 因此**只要该 getter 执行，`display-scale` 与 `display-rotation` 两个内核属性读取都必须成对出现**。
- helper `0x1b22abebc`：返回 NULL → 记录 `missing value for property %@`(`0x1f1eb6720`) 并返回 fallback（scale=0、rotation=-1）；非空则 `CFGetTypeID`/`CFNumberGetTypeID` 比较后 `CFNumberGetValue(obj, kCFNumberIntType=9, &v)`，否则 `CFDataGetTypeID` 且要求 `CFDataGetLength==4` 再取 `*(int*)CFDataGetBytePtr` —— **ADT 写入的 4 字节 OSData(3) 类型完全兼容**。
- inner `0x1b22aaf3c` 仅当 `w21(x2)≠0` 才走 `IORegistryEntryPropertyKeys` 数组路径；`x2==0` 直接 `IORegistryEntryCreateCFProperty`，**screen-parameters 两个 key 都走直接取属性**。
- MG 映像内按 BL 扫描 + 寄存器回溯共 34 个调用点，只有 `1b22ba8f4`(display-scale) 与 `1b22ba914`(display-rotation) 请求这两个 key 且 `w2=0`；其余为 product-id/udid-version/supports-apt/itunes-min-ver/chip-role/… 及混淆 key。

### 3.2 参考实现交叉核对

`.cache/upstream-d9460ebbbf43-*/scripts/probe-darwinboot-xnu.py` 提供 `--legacy-display-unit-scale`，help 文本为 "Explicit actual GOP one-logical-pixel-per-pixel policy via original chosen display-scale metadata"，并有 `native-owner-legacy-display-scale-candidate` 探针 —— **确认 `/chosen` + `display-scale` 是参考实现采用的规范机制**，与 MG 反汇编结论一致。

### 3.3 `1125x2436/0` 来源

来自 annibale `MiniIOMobileFramebuffer.cpp`（pinned `8ef044f266931565e7a7141e94f18a365c89554e`）默认 `1125×2436@60`（`kFBDefaultWidth/Height`），且仅当 `gFBScale` 非 0 才写 `/chosen/display-scale`、`/product/artwork-scale-factor`；`/0` 即 preferredScale=0（见 `docs/2026-12-22-v61-persistent-v61brk-note.zh.md` 第 48 行）。

## 4. v65 遥测实现（patch 0027 概要）

- 四个属性读取 getter 入口（`is_io_registry_entry_get_property_bytes` 3684 / `_get_property` 3758 / `_get_property_recursively` 3803 / `_get_property_bin_buf` 3990）在 `CHECK` 之前调用 `fairlady_v65_trace_entry(routine, property_name, registry_entry)`。
- `fairlady_v65_trace_keys(entry, obj)` 内省 OSArray：元素数、是否含 display-scale/rotation 及其索引、首个 `'d'` 开头元素、entry 名。
- `fairlady_v65_trace_from_path(path, is_ool, was_null, entry)` 仅对 `/chosen` 结尾路径计数 + ring。
- ring 事件 stage：6500(Y bytes)/6501(P plain)/6502(R recursive)/6503(B bin_buf)/6510(F from_path)/6520(K keys)；label 形如 `<kind><flag><key≤18> <proc≤10>`，flag `c`=entry 名为 `chosen`。
- note 块（`kern_exec.c` `fairlady_v65_extra[512]`）：` V65 yT=%u yS=%u rT=%u rS=%u cT=%u cS=%u cR=%u pC=%u pN=%u nL=%u kT=%u kE=%s kC=%u kS=%u kR=%u kI=%d kJ=%d kD=%s lK=%s lP=%s lD=%u`（典型 160 字符，base note 726+160≈886/1024）。
- 语义：`yT/yS`=bytes 例程总数/精确 display-scale 命中；`rT/rS`=recursively；`cT/cS/cR`=entry 名为 `chosen` 的属性读取总数/其中 scale/rotation；`pC/pN`=`/chosen` from_path 次数/其中 entry 为 NULL；`nL`=已发 ring 事件数；`kT/kE/kC/kS/kR/kI/kJ/kD`=keys 数组请求数/entry 名/元素数/含 scale/含 rotation/scale 索引/rotation 索引/首个 `'d'` 开头元素；`lK/lP/lD`=最近记录 key/进程名/pid。
- 门禁：构建脚本 v65 条件 apply（幂等 + partial-state BLOCKED）+ fail-closed marker；`xnu.yml` 增加 patch27 静态 marker、build_script marker、early-screen overlay marker 门禁与构建树断言（built_iouser / built_exec / built_early_screen）。本地 `bash -n`、`yaml.safe_load`、TOML 解析、`tools/validate_fairlady_config.py`、`scripts/test-adt.py`、`scripts/test-upstream.py` 均通过。

## 5. 实机结果（单次 RAM-only）

- 运行：`run-v65.ps1`，观察窗口 120.0 s，实际 120.63 s；`panic=0`；`oem reboot`（常驻 loader）成功；Android ADB 在 133.46 s 重新枚举（`3B164G01TZH00000 device product:PLZ110`）。
- 采集：103 次 capture（95 份 live-log + 8 张 OEM 截屏，均 9,630,774 B）。
- 屏幕：黑底苹果标 + 进度条，底部诊断条 `V31 LOGO MODE S6.45 S6.27 SIGS_OK`、`HK=14320 VFOK=10419 VFFL=14 VFR=0X00000000 FAST=3887 REC=0 FE=14321 PAN=0` —— **仍是早期 LOGO MODE 占位，非正式 UI**。
- 末帧 live-log 头部：`owner=1 heartbeat=44582 stage=645 stage_count=1571 panic=0 fault=14336 banner=0`，`screen_ready=1 fb=1216x2640 row=4864 elapsed=118.834s`，`stage_label=S6.30 EX 326 0 xpcproxy`。

### 5.1 note（末帧 panic_reason 全文，V61BRK + V63 + V64 + V65）

```
panic_reason=V61BRK v60done=1 name=SpringBoard pid=13d esr=f2000000 pc=1a641ed60 lr=1a641ed60
x0=12c080331 x1=8000100 x2=1 x3=0 x4=1ec87c110 x5=1a x6=0 x7=1ee98e2a0 err=0 len=120
msg=FBSDisplayMode cannot be configured as requested : <FBSDisplayMode: 0x12c140910; infxinf@0x (1125x2436/0) 60Hz sRGB SDR>
V63 pT=1089 pM=412 pB=0 p0=0 pF=0 pE=412 pO=0 mp=7456a200 md=7456a200 pe=fffffff60df9eb60
    qT=1439 qM=1 qX=0 q0=0 qD=1 qN=0 qS=0 qL=4 qV=0 qE=0 qP=display-rotation
    uT=0 uM=0 uX=0 u0=0 uD=0 uN=0 uS=0 uL=0 uV=0 uE=0 uP=- kO=1 kP=1 kD=1 kL=4 kV=3
V64 bT=1439 bS=0 bR=1 bA=3 bC=0 bF=0 b0=0 bL=16 bP=fffffff60df9c900 bN=pab-scaler-index
    bLL=11 bLP=fffffff60df9d800 bLN=region-info pT=0 pS=0 pR=0 pA=0 pC=0 pF=0 p0=0 pL=0 pP=0 pN=-
V65 yT=2 yS=0 rT=0 rS=0 cT=470 cS=0 cR=1 pC=408 pN=0 nL=980
    kT=75 kE=product kC=5 kS=0 kR=0 kI=-1 kJ=-1 kD=- lK=IORegistryEntryProp lP=aonsensed lD=313
```

### 5.2 ring 统计（跨全部 95 份 live-log，共捕获 1359 条 v65 事件）

- `6510 F`（`/chosen` from_path）：458 条，进程分布 mobileassetd 309、akd 21、backboardd 17、mobileactivationd 16、HostInference 14、PerfPowerServices 12、remoted 9、mobilerepaird 8、healthd 6、imagent 6、ScreenTime 5、atc 4、cloudd 4、corerepair 3、locationd 2、identityservicesd 2、ACCHWComponent 2、containermanagerd 2、contactsd 2、symptomsd 2 等。
- `6503 Bc`（entry 名为 `chosen` 的属性读取）：`osenvironment`×317 mobileassetd、`IORegistryEntryPro…`×17 backboardd、`cover-glass-materi…`×12 PerfPowerServices、`IORegistryEntryPro…`×11 akd、`osenvironment`×8 mobilerepaird、`mac-address-blueto…`×7 akd、`chip-id`×7 cryptexd、`mac-address-wifi0`×7 HostInference、`mac-address-blueto…`×7 HostInference、`software-behavior`×6 imagent / ×6 healthd、`factory-prerelease`×6 cryptexd、`research-enabled`×5 cryptexd、`esdm-fuses`×5 cryptexd、`engineering-use-on…`×5 cryptexd、`IORegistryEntryPro…`×5 remoted、`internal-use-only-…`×5 cryptexd 等。
- `6520 K`（keys 数组请求）：164 条 `K.n5 …` + 37 条 `Kcn19 …`（entry 名非 chosen / chosen）。
- **筛选 `scale|display|rot|artwork`（排除 from_path 的 `IODeviceTree:/chosen`）→ 命中 0 条**：捕获到的 ring 中没有任何针对 scale/display/rotation/artwork 键的属性读取。

## 6. 决定性结论

1. **`display-scale` 从未被请求**：`yS=0`、`rS=0`、`cS=0`，且 v63 `qS=0`、v64 `bS=0`、v63 `uS=0` —— 五个属性读取例程（bytes/plain/recursive/bin_buf/bin 转发）+ from_path + keys 数组全部已埋点，三轮实机（v63/v64/v65）一致为 0。**不是 key 名不匹配、不是 CFString→C 串转换失败落到 `0x197ebade0`、也不是落到未埋点例程**。
2. **`display-rotation` 每轮恰好 1 次**（v63 `qP=display-rotation`、v64 `bR=1`、v65 `cR=1`），且 v65 的 keys 数组请求中从未包含 scale/rotation（`kT=75 kS=0 kR=0 kD=-`）。
3. **`/chosen` 节点完全正常且被大量使用**：`cT=470` 次属性读取、`pC=408` 次 from_path 且 `pN=0`（entry 从未为 NULL），服务约 30 个守护进程；`chip-id`/`board-id`/`unique-chip-id`/`security-domain`/`chip-epoch`/`esdm-fuses`/`effective-security`/`certificate-*`/`mac-address-*`/`osenvironment`/`software-behavior`/`cover-glass-material` 等 Apple 标准属性均在被读取。
4. **MG `screen-parameters` getter 在 120 s 窗口内没有执行**：静态证明两次读取无条件成对，而实机只出现 rotation 1 次、scale 0 次 → 该 getter 未运行（唯一那次 rotation 读取来自其它组件/调用点），**阻塞点在用户态发出 IOKit 请求之前**。
5. **断言未消失**：`FBSDisplayMode cannot be configured as requested : <FBSDisplayMode: 0x12c140910; infxinf@0x (1125x2436/0) 60Hz sRGB SDR>`（SpringBoard pid `0x13d`，`esr=f2000000`，`pc=lr=1a641ed60`），preferredScale 仍为 0。
6. **稳定性**：120 s 无 panic，常驻 loader `oem reboot` 成功，Android 133.46 s 回连；未进入桌面、未出现正式 UI、触控未验证（`device_runtime_tested` 仍为 false，不得声称已进桌面）。

## 7. 阻塞点与 v66 方向

- 阻塞点：MG `screen-parameters` getter 未执行 → `preferredScale=0` → SpringBoard/BackBoard 的 `FBSDisplayMode` validityCheck 断言。
- v66 候选方向（需先静态确认，再做最小修复）：
  1. 解码 MG `main-screen-scale` 一类 getter：`/tmp/mg_descriptors.txt` 第 355 行显示混淆 key `SNfDJgQFV2Xj7+WnozcJPw` 的 `fn=0x1b22b1c24 type=7 f98=0xc f9a=0x1ca` —— 该 getter 读取 **CFData 且取 offset 0xc 的 float**；需确认它读取的节点与属性名，在 ADT 中按正确类型/长度补齐（这是当前最可能"被实际调用"的 scale 来源）。
  2. 追查 `screen-parameters` getter 为何未被调用：确认调用方（BackBoard/SpringBoard/其它 MG answer 组合）与 MG 缓存（Data 卷 `com.apple.mobilegestalt` 缓存、seed 非零页已确认无相关字符串）是否短路了 IOKit 读取。
  3. 定位那唯一一次 `display-rotation` 读取的进程（v65 ring 因 aonsensed/mobileassetd 高频事件被挤出，note 仅保留最近 key/proc）；如需精确归因，可在 v66 把 chosen+rotation 命中写入独立计数/最近命中进程字段。
- 本轮**未实施**任何用户态/ADT 最小修复（v65 为遥测轮）；未改 board.toml、未改 payload 内容、未改厂商 PE32。

## 8. 归档清单

- VM：`v65/evidence-v65/{raw/v65,runtime,windows/v65}`（121 文件）、`v65/kernel-v65.macho`、`v65/kernel-v65.json`、`v65/Mu-fairlady-payload-v65.img`、`v65/payload-v65.json`、`v65/Mu-fairlady-v65.img`、`v65/run-v65.ps1`（VM 侧脚本已同步为 Windows 实跑版本）、`v65/ci-artifact/fairlady-xnu-93/`。
- 证据 zip（SHA-256）：`v65-raw.zip` `ceab8f2b0a086765a07d6304145cc09726ccc634360dc0088d14a097de8a8cd8`（372,709 B）、`v65-runtime.zip` `91f935849b3dc140e368c3fbfd87627806dd39e504ed03b471a1e6552ba827e0`（385,344 B）、`v65-windows.zip` `86c9bc37fbc6b777b895374eb93fabaae992b78abfd72bf35c0741caa3cc5a70`（14,997 B）。
- `runtime/runtime_result.json`（7,174 B，SHA-256 `d6d895be2aef3d10926c89a46747ba20332929b6567e491722691c0539787b45`）、`runtime/v65-runtime-manifest.csv`（12,774 B，114 行，SHA-256 `49bb9182c32b41ccc98dac55ebb3825e487a193a0255a26beff762abe530928b`）、8 张 BMP→JPG 预览。
- 同步 CDN：raw zip `https://aka.doubaocdn.com/s/x9agMUHuUV`、runtime zip `https://aka.doubaocdn.com/s/9WR6m6SEoC`、windows zip `https://aka.doubaocdn.com/s/us5cPP56sk`、runtime_result `https://aka.doubaocdn.com/s/zvMSo0AaVj`、manifest `https://aka.doubaocdn.com/s/SaQhFt82qG`、payload `https://aka.doubaocdn.com/s/wAZX2S1cM8`、payload json `https://aka.doubaocdn.com/s/v78RcZV5sB`、固件 `https://aka.doubaocdn.com/s/kVFEV7Rnbe`。
