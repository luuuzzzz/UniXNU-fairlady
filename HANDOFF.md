# HANDOFF — fairlady (OnePlus 15T / PLZ110 / SM8850) v66 停点

更新时间：2026-12-22 20:35 CST · 最新 commit `3153c6f`（`bringup/m0-build-chain`，fork `luuuzzzz/UniXNU-fairlady`）

## 1. 当前停点（v66 已完成，实机一次 RAM-only）

- 内核：`xnu-12377.121.6 + annibale / iOS 26.6.2 23G90`；`kernel-v66.macho` 138,784,424 B SHA-256 `fc41298ba334032e9404184abe8d750d8bd6ced76bfd97b653bb21586bc1d200`（= v65，本轮内核源码未改）。
- payload：`Mu-fairlady-payload-v66.img` 167,772,160 B SHA-256 `ea9e413d5179ebfe7db3d561e4c455113ad35aab039a6e23fa9ffe89189bd302`；`payload-v66.json` SHA-256 `713fce1d7cb22f5aa25f44328e808b314add0aa0a096d420f63eafa9777b8ff4`（verify true）。
  - ADT 16,644 B SHA-256 `20392a5a5fdbee54afca4cdc95a81f8a9cce22298b5e8b76313611d84d269f7d`：annibale v57 `iPhone18,3` 身份（root/product/haptics/audio/buttons）+ `platform-name=t8150` + `artwork-scale-factor=3` + `display-scale=3` / `display-rotation=0`。
  - kernel_args：`… native-ufs-diagnostics=1 fbwidth=1206 fbheight=2622 fbpitch=460`（来自 board.toml `payload.kernel_args` → unixnu.toml `args` → DarwinBoot `Request->BootArgs`，**不是** ADT `/chosen/boot-args`）。
- 固件：`Mu-fairlady-v66.img` 3,313,664 B SHA-256 `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`（同 v65）。
- 实机（单次 RAM-only，Windows 2026-12-22）：
  - `run-v66.ps1` 首次运行 20:20:45 开始，**56.1 s 被外部中断**（44 live-log + 4 张 BMP 已写；0–56.1 s 输出在 `run-v66.out.txt`；`fastboot_v66.log` 被脚本首行清空只剩后一次 abort 记录 725 B）。
  - 设备留在 `fairlady-uefi` fastboot 常驻 loader；以只读 `oem live-log`/`oem screenshot`/`oem get_staged` 续采 `elapsed=110.992 s`、`123.078 s`、`162.415 s`（`v66_screen_after.bmp`），`oem reboot` 成功，**15.2 s** 后 Android ADB 回连。
  - `panic=0`；`heartbeat=11364 stage=663 stage_count=1191 fault=3390 banner=0`（三帧完全一致；stage ring 末 `#1382 t=+29.239s CommCenter`），`screen_ready=1 fb=1216x2640 row=4864`。
  - **断言仍在**：`FBSDisplayMode cannot be configured as requested : <FBSDisplayMode: 0x10194c8c0; infxinf@0x (1206x2622/0) 60Hz sRGB SDR>`（SpringBoard pid=a4 esr=f2000000 pc=lr=1bf36ed60）—— 分辨率已由 1125×2436 → **1206×2622**，**preferredScale 仍 0**。
  - 遥测：`V65 yT=2 yS=0 rT=0 rS=0 cT=63 cS=0 cR=1 pC=61 pN=0 nL=176 kT=46 kE=chosen kC=19 kS=1 kR=1 kI=14 kJ=13 kD=dram-base` → `display-scale` 仍未从 `/chosen` 读取；新增：backboardd/MSUEarlyBoot/mobileactivationd/audiomxd/remoted 对 `/chosen` 枚举 19-key 数组（含 display-scale idx14、display-rotation idx13）但随后不读 display-scale。
  - 屏幕：5 张 1216×2640 BMP 均仍为 **V31 LOGO MODE** 占位（`S6.45 S6.27 SIGS_OK`），非正式 UI，触控未验证。`device_runtime_tested` 不得写 true。

## 2. 硬约束（继续有效）

1. 不写 UFS/GPT、不重分区、不重写 unixnu/NVRAM、不 flash/erase、不持久化 set_active（除非用户明确批准回滚）。
2. 不改厂商 PE32；不手改 `kernel.json`/`payload.json` 资格；不跳过/弱化任何 fail-closed 门禁；失败日志原样归档。
3. 每轮先静态核对/反汇编 + CI 成功，最多一次 RAM-only 实机；不反复盲跑。
4. 未实机观察前不得写"已进锁屏/桌面可操作/触控可用"。
5. VM 是唯一 Git 真源（只推 fork `https://github.com/luuuzzzz/UniXNU-fairlady.git`，`origin` 是 gh-proxy 上游，不要推）；大文件（img/macho/zip/bmp/evidence）不入 Git；双端同步必须逐文件 SHA-256 MATCH。
6. 自动暂停：需用户物理强重启/插机/进 bootloader/拍屏；需改 GPT/写 UFS/set_active；需改 PE32/绕门禁；已进真实锁屏需目视确认。

## 3. CI 状态（v66）

| run | workflow | 结果 |
| --- | --- | --- |
| `51055166810` | firmware.yml / push `9315c4f` | **success** 3m44s（`sudo apt-get update` 修复 51032211780 的 18 条 apt 404） |
| `51055180869` | xnu.yml / workflow_dispatch `9315c4f` | **success** 20:36:52 CST（~20 min，artifact `fairlady-xnu-94`；内核未改，复用 v65 二进制） |
| `51032211780` | firmware.yml / v65 | failure 1h27m54s（apt 404），日志归档 `v66/ci-failures/`（zip 未入 git） |
| `51032240189` | xnu.yml / v65 | success 21m41s（artifact fairlady-xnu-93） |

## 4. 路径索引

- 文档：`docs/2026-12-22-v66-mg-screen-class-identity.zh.md`（SHA-256 `d9ddab3ead118a7436c5ef727d09a807f02da2884a5775c5421d970ee8fd4289`，20,829 B）
- 记录：`porting.toml`（SHA-256 `a391b83b7e979c51a35b3bd5622e9246414a93ef8997bbb9aabed611b42112a8`；device.summary / firmware findings / completion / limits / next_action / 2 条 evidence 已更新）
- 证据（VM）：`v66/evidence-v66/{raw/v66,runtime,windows/v66}`；zips：`v66-raw.zip` `9aa28b25…c67`、`v66-windows.zip` `61525c35…78e`、`v66-runtime.zip` `b030c21f…9ee2`；`runtime/runtime_result.json` `6f41c71a…42f3`；`runtime/v66-runtime-manifest.csv` `dfc4c858…b255`（69 行）；`v66/ci-failures/`（firmware 失败日志）。
- 证据（Windows）：`C:\Users\Administrator\Doubao\chats\2026-12-22\new-chat-4\v66\`；`sync\` 下为 doc/porting/runtime zip/runtime_result/manifest（双端 MATCH）。
- 实机脚本：`v66/run-v66.ps1`（SHA `ed81feed…4e9c95`）。
- 参考：`/tmp/annibale-kernel/xnu/files/iokit/Kernel/MiniIOMobileFramebuffer.cpp`、`MiniFramebufferUserClient.inc`、`xnuloader/identity_v57.h`；DSC 23G90 `/home/user/build/dyld-23G90/`；分析 `/tmp/{dsc,dis,scanrefs,blscan}.py`。

## 5. v67 下一步（先静态后实机，最多一次 RAM-only）

1. 在 23G90 DSC 定位 `FBSDisplayMode` 断言调用方，确认 `scale` 输入是 MG `main-screen-scale`（混淆 key `SNfDJgQFV2Xj7+WnozcJPw` → `screen-parameters` CFData float@0xc）还是 IOMobileFramebuffer userclient 直接返回的数值（`gFBScale=0` 时是否被当作 0）。
2. 核对 MG `screen-parameters`/`main-screen-scale` 缓存或回退是否直接给 0（Data 卷 MG cache plist、memory Data seed），及 v66 中 `/chosen` keys 枚举（`Kcn19 s1 r1`）后不读 display-scale 的分支。
3. 核对 `IOMobileFramebuffer` userclient 对外发布的 scale 与 `fbscale=3` boot-arg（annibale 仅 `gFBScale!=0 && !=3` 时改 `/chosen/display-scale` 与 `/product/artwork-scale-factor`）。
4. 修复前保持全部门禁；CI 成功后再做至多一次 RAM-only 实机，观察 preferredScale 0→3、分辨率、断言是否消失。