# v61 持久 V61BRK note 抓取完整 FBSDisplayMode 断言文本

## 结论

v61 通过无进程名过滤、无一次性原子门的 `fairlady_v61_trace_brk`，把用户 BRK#0 现场的寄存器与 x0 指向 C 字符串清洗后写入 live mailbox 1024B `panic_reason`，并由每份 UEFI live-log 打印。实机一次 RAM-only 运行确认：

- 120s 观察窗口内 `panic=0`，launchd/用户态服务链保持运行，`substage=1`（`/private/var` OwnerData 仍挂载）。
- 所有 `V61BRK` note 均为 ESR `f2000000`、PC=LR=`1c431ad60`（静态 VA `0x1a473ed60`，FrontBoardServices `FBSDisplayMode` validityCheck==1 断言路径）。
- 19 个唯一进程现场：14 个 SpringBoard pid、5 个 contextstored pid；断言文本完整读出（`len=120`）：
  `FBSDisplayMode cannot be configured as requested : <FBSDisplayMode: 0x...; infxinf@0x (1125x2436/0) 60Hz sRGB SDR>`。
- 首次 BRK 在 5.465s 由 SpringBoard pid `0x1c`(28) 触发，同事务内写出 stage 667 `H0/X0..X7/S0`、stage 668 `M0..M2` 与 `V61` marker；随后 SpringBoard 以约 5s 间隔重试（14 次均 exit status 5），contextstored 5 个 pid 同样 exit status 5。
- ring 去重观察到 23 对 B1/B2：18 对 `f2000000` PC `1c431ad60`（首个 pid 1c 的 B1/B2 已滚出最早 48 条窗口，但其 stage667/668 详情已捕获）+ 5 对 `f2000001` PC `19ffc0878`（MessagesBlast，exit status 5）。
- 8 张 1216×2640 截屏已转 JPG 并目视确认：首张为 ULTRA-EARLY SCREEN MARKER，最终仍为黑底白苹果标 + 进度条 `V31 LOGO MODE S6.45 S6.27 SIGS_OK`、`PAN=0`；**不是锁屏/桌面，触控未验证**。

## 修改文件

- `xnu12377/patches/0024-fairlady-v61-brk-note.patch`：`bsd/kern/kern_exec.c` 新增无进程名过滤、无 static 一次性门的 `fairlady_v61_trace_brk(p, esr, pc, lr, regs)`；仅 ESR `0xf2000000` 时 `copyinstr(regs[0], 384B)`、清洗后 `snprintf` 生成 `V61BRK v60done=%d name=%s pid=%x esr=%x pc=%llx lr=%llx x0..x7 err=%d len=%u msg=%s`，调用 `fairlady_live_set_diag_note` 写入 mailbox `panic_reason` 1024B；同时写 stage 667 `V61 %x %x %llx d%d` 与首现场 `H0/X0..X7/S0`、stage 668 `M0..M2` 切片。`osfmk/arm64/sleh.c` 在 `handle_user_breakpoint` 调用 v59→v60→v61 helper（`x0=proc,x1=esr,x2=pc,x3=lr,x4=regs`）。`bsd/dev/fairlady/fairlady_early_screen.c` 新增 `fairlady_live_set_diag_note` 复用 `fairlady_live_copy_reason` + commit。
- `tools/build-fairlady-xnu12377.sh`、`.github/workflows/xnu.yml`：加入 0024 apply、静态门禁与 built-tree 标记检查。
- 修复提交：`27b90ff` 实现后首次 CI run `50964647690` 因 0024 的 kern_exec.c hunk 上下文错位在 `git apply` 失败；`85b89cc` 修 `copyinstr` 长度变量类型；`df7e8eb` 修正 hunk 为 `@@ -9711,4 +9711,83 @@` 和真实四行 EOF 上下文，本地合成树 apply 验证通过后 push。

## 静态核对

- `v61/kernel-v61.macho`：`_fairlady_v61_trace_brk` `fffffff00e95ba98`、`_fairlady_v60_trace_brk` `fffffff00e95b620`、`_handle_user_breakpoint` `fffffff00e57c4c0`、`_fairlady_live_set_diag_note` `fffffff00e563c98`、`_fairlady_v60_detail_done` `fffffff0102f1c18`。
- `handle_user_breakpoint` 反汇编确认调用顺序 v59→v60→v61（`x0=proc,x1=esr,x2=pc,x3=lr,x4=regs`）；v61 helper 用 `cmp w1,-0xe000000`（`0xf2000000`）判断 ESR，不等即跳过；匹配时 `copyinstr`→`snprintf`→`fairlady_live_set_diag_note`→stage667。
- `__cstring`：`0xfffffff00711504c` = `V61BRK v60done=%d name=%s pid=%x esr=%x pc=%llx lr=%llx x0=%llx x1=%llx x2=%llx `；`0xfffffff0071150d9` = `V61 %x %x %llx d%d`。`fairlady_live_set_diag_note` disasm 确认检查 live mailbox 后写 offset `0xb0` 并 commit。
- 构建日志仅有 `-Wmissing-prototypes` 警告；CI 成功产物 kernel SHA-256 与 payload 内 kernel SHA 一致。

## 构建

- commit `df7e8ebba99bfe36190822c954a846a33aa2f93f`，CI run `50966134811`（`xnu.yml`，head `df7e8eb`，2026-12-22 完成）success，artifact `fairlady-xnu-87` id `17510530103`，235,906,127 B，digest `sha256:daec628b7ffa898c07136ab3be516b9791885650188c165d507df6f1041d4351`。
- `v61/kernel-v61.macho` 138,767,224 B SHA-256 `5def4b2c0f2ac5ede2987236334de32bcb6775ef86e112c708822385a2dc7ed6`；`v61/Mu-fairlady-payload-v61.img` 167,772,160 B SHA-256 `4ce262a17adf3070592260e946b72e184d934394d6634cc295563d4395f9a3d2`；`v61/payload-v61.json` SHA-256 `a3fee9096ebf46265672e76b1124ecf636430a076085ffb4bbb4d26ebef88fdb`；ADT 11,604 B SHA-256 `cf559671aa8ff9523dc0aac430bca420bc7f0fc21cbd6b760222ccbbabe95f76`；`verify-v61.log` `verified:true`；固件 `v61/Mu-fairlady-v61.img` 3,313,664 B SHA-256 `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`。

## 实机结果（RAM-only）

- 2026-12-22 12:08:36.521–12:11:36.991 Asia/Shanghai，Windows `run-v61.ps1` 执行：ADB serial `3B164G01TZH00000` → bootloader 8.6s → `fastboot boot Mu-fairlady-v61.img` 0.260s → `fairlady-uefi` 27.3s → `fastboot stage payload` 4.769s → `oem ramdisk` 0.035s；未 flash/erase/GPT/UFS 写入。120.04s `oem reboot`，132.7387412s 观测 Flyme ADB 恢复（transport_id=4，`rebootSent=True resetSeen=True`）。
- 120s 窗口捕获 100 项：92 份 live-log（2.0s–119.3s，另 8 张 1216×2640 BMP）；最终 `v61_live_log_092_119p3s.txt`：`owner=1 heartbeat=36593 stage=645 stage_count=1554 panic=0 fault=11679 banner=0`、`screen_ready=1 fb=1216x2640 row=4864 elapsed=118.246s`、`stage_label=S6.30 EX 287 0 com.apple.da`、`substage=1`、`panic_reason=V61BRK ... name=contextstored pid=132 esr=f2000000 pc=1c431ad60 ... msg=FBSDisplayMode cannot be configured as requested : <FBSDisplayMode: 0x101d5f110; infxinf@0x (1125x2436/0) 60Hz sRGB SDR>`；fault `kind=0 result=0 esr=0 elr=0 far=0 spsr=0 hk=11679 vf_ok=8201 vf_fail=17 fast_ok=3461 recover_ok=0`。
- **BRK/断言现场**：88 份日志含 `panic_reason=V61BRK`，19 条唯一 note（SpringBoard 14 pid、contextstored 5 pid），全部 `esr=f2000000 pc=1c431ad60 lr=1c431ad60 err=0 len=120`。首个现场（`v61_live_log_005_7p4s.txt`）：
  `panic_reason=V61BRK v60done=1 name=SpringBoard pid=1c esr=f2000000 pc=1c431ad60 lr=1c431ad60 x0=101488291 x1=8000100 x2=1 x3=0 x4=20a778110 x5=2 x6=0 x7=20c88a2a0 err=0 len=120 msg=FBSDisplayMode cannot be configured as requested : <FBSDisplayMode: 0x10153c9b0; infxinf@0x (1125x2436/0) 60Hz sRGB SDR>`
  同日志 stage667：`H0 1c f2000000 1c431ad60`、`X0 101488291 8000100`、`X1 1 0`、`X2 20a778110 2`、`X3 0 20c88a2a0`、`X4 10153c9b0 21abec7cb`、`X5 101488280 0`、`X6 1 16f63a820`、`X7 16f63a7a0 0`、`S0 101488291 e=0 n=121`、`V61 1c f2000000 1c431ad60 d1`；stage668：`M0 FBSDisplayMode cannot be con`、`M1 equested : <FBSDisplayMode:`、`M2  infxinf@0x (1125x2436/0) 60`；紧接 `S6.30 EX 28 5 SpringBoard` / `S6.30 XR 28 2 5`。
- 去重 ring 共 1021 条观测条目（最大 seq 1554），stage 计数：660=541、662=344、667=29（1 组 H0/X0..X7/S0 + 19 条 V61）、668=3、665=23、666=23。23 对唯一 B1/B2：18 对 `f2000000` PC `1c431ad60` + 5 对 `f2000001` PC `19ffc0878`（MessagesBlast）；首个 pid 1c 的 B1/B2 已滚出最早 48 条窗口，但 stage667/668 完整保留。
- 进程遥测：ring 保留 305 个唯一 spawn pid（最大 324，235 个服务名）、344 条唯一 exit 事件（status0=300，多为 xpcproxy exec 交接；status5=24 = SpringBoard 14 + contextstored 5 + MessagesBlast 5；status100=14；status9=4；status1=2）。`backboardd`/`amfid`/`lockdownd`/`IOMFB_FDR_Loader` 均有 spawn 记录（`IOMFB_FDR_Loader` 以 status100 退出）。
- **截屏**：8 对 BMP/JPG（1216×2640）；已目视首张与最终 JPG，仍为 `V31 LOGO MODE` 苹果标+进度条占位，`PAN=0`；非真实锁屏/SpringBoard，触控未验证。

## 静态根因分析（v62 依据，尚未实机验证）

- 断言对象 `FBSDisplayMode` 的 `_initWithWidth:height:preferredScale:scaleOverride:refreshRate:gamut:hdr:rotation:virtual:validityCheck:`（0x1a473eb0c）布局：`[+8]` width、`[+0x10]` height、`[+0x18]` preferredScale、`[+0x20]` scaleOverride、`[+0x28]` refreshRate、`[+0x30]` gamut、`[+0x38]` hdr、`[+0x40]` rotation、`[+0x48]` virtual。校验要求 width/height 非 0/-1；若 preferredScale==0，必须 refreshRate>0 且 scaleOverride≥0 且非 nearly-zero；validityCheck==1 失败时经 `stringWithFormat:`→`__assert_rtn`→`brk #0`（0x1a473ed60）。
- `description` 反汇编确认格式 `%zux%zu/%zu%@%@` 的第三段输出 preferredScale（x26=[+0x18]），`pointScale` 在 `[+0x20]` nearly-zero 时回退 `(double)[+0x18]`，因此 `size=1125/0,2436/0=inf,inf`、`pointScale=0` → `_referenceSizeDescription` 得 `infxinf@0x`。实机文本 `(1125x2436/0) 60Hz sRGB SDR` 直接证明：width=1125、height=2436、**preferredScale=0**、refreshRate=60、rotation=0、scaleOverride≈0。
- annibale `MiniIOMobileFramebuffer.cpp`（pinned `8ef044f266931565e7a7141e94f18a365c89554e`）：默认发布 `1125×2436@60`（`kFBDefaultWidth/Height`），`publishModes` 仅写 Timing/Color 与 `disp0` 属性；gFBScale 默认 0 时不写 `/chosen/display-scale`、`/product/artwork-scale-factor`，完全依赖 loader DT。
- MobileGestalt `MGIOMFBSupport.c` 从 `IODeviceTree:/chosen` 读取 `display-scale`/`display-rotation` 生成 main-screen-scale；HackiOS-Ace5-lab loader.c:3413 明确写 `display-scale=3`、`display-rotation=0`，其 identity.h 的 `/product` 身份含 `artwork-scale-factor`。
- 当前 fairlady ADT（`scripts/make-fairlady-adt.py`）`/chosen` 仅有 random-seed、empty_nvram_proxy、dram-base/dram-size、darwinboot-memory-size、crypto-hash-method、boot-args、amfi-*、kernel-ctrr-to-be-enabled、ephemeral-storage 等键，**缺 `display-scale`/`display-rotation`**；`/product` 仅写 product-name/model/board-id，**缺 `artwork-scale-factor`**。推断导致 MobileGestalt main-screen-scale=0 / FBSDisplayMode preferredScale=0 触发断言；v62 将只在 ADT 增加这些属性并在实机一轮后验证，不弱化 FBSDisplayMode 断言、不改厂商 PE32、不改门禁，暂不需要改内核（可复用 v61 kernel）。

## 归档

- 原始 103 文件（92 live-log + 8 BMP + console/fastboot/run）位于 `v61/evidence-v61/raw/v61/`；补转 8 JPG 后共 111 个 raw 文件。`v61/run-v61.ps1` 与 raw 内脚本 SHA-256 一致 `6b85dd73caa3b74b0b1bb5852c0000bbae7c53cf679351bbcb72b6f7de7d4461`；`v61-raw-evidence.zip` 351,749 B SHA-256 `665bd9ba0f74b082ffece51a9e3c6ca5833f88b8a99f62eb8180fa0b22dacfdf`。
- `runtime_result.json` SHA-256 `ff7408cbab288eea82240d85da4c2907beef8292f70e6aeaba842420abe02ca7`；`v61-runtime-manifest.csv` SHA-256 `28bfd559cf95fd8a94e78b24c93d7eeba107e98348c367e8ce1fda6962335a79`；`v61-evidence-runtime.zip` 727,297 B SHA-256 `1de79effd4699290b95111718767be8bc0b3a4f4cf953c3da1be0217ec9a79e1`。
- `console-v61.log` SHA-256 `f49677312cb553c86491f7ea5749663da1de8feeee0a4fcdfed0dad03c1814c1`；`fastboot_v61.log` SHA-256 `9e59f0788824e1dd1bf970b614574cc9cc7e812d1cfc86f3701029c2c08ebd25`。

## 边界与下一步

- v61 只是诊断取证：已拿到完整断言文本/参数并定位到 ADT 显示元数据缺失假设；尚未修复 SpringBoard，未完成正式显示交接，未进入锁屏/桌面，触控未验证。
- v62 最小改动：`board.toml [payload.adt.chosen.u32]` 增加 `display-scale=3`、`display-rotation=0`；`scripts/make-fairlady-adt.py` `/product` 增加 `artwork-scale-factor=3`；`scripts/test-adt.py` 增加对应断言；重建 payload（复用 v61 kernel）并跑全部门禁/verify 后做一轮 RAM-only 实机，观察 SpringBoard/contextstored 是否越过 FBSDisplayMode 断言并出现新阻塞。不重复改 GPT/写 UFS、不绕过门禁。