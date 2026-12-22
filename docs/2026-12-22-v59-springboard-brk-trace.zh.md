# v59 SpringBoard stderr / EL0 BRK 诊断与 FBSDisplayMode 断言定位

## 结论

v58 已证明 launchd/XPC 基础链与 `/private/var` OwnerData 挂载可用，但 SpringBoard/contextstore 启动后 2–28ms 内以 SIGTRAP 退出，缺少退出前文本与 BRK 现场。v59 增加两处只读诊断：捕获 SpringBoard fd0–2 输出切片（stage 664 `W...`），并在 `handle_user_breakpoint` 记录 EL0 BRK 的 pid/ESR/PC/LR（stage 665/666 `B1/B2...`）。实机确认 W 日志 0 条，但 B1/B2 捕获到 SpringBoard/contextstore 的 BRK#0 固定点，经共享缓存静态反汇编定位到 FrontBoardServices `FBSDisplayMode` 有效性断言；未改门禁/GPT/UFS，未进入正式 UI。

## 修改文件

- `xnu12377/patches/0022-fairlady-v59-springboard-trace.patch`：`write_internal/writev_uio` 对 `proc_best_name` 前缀 SpringBoard 的 fd0–2 输出按 18 字节切片写 stage 664（`W<pid>.<fd>.<seq> ...`，单次最多 216B）；`osfmk/arm64/sleh.c` 在 `handle_user_breakpoint` 写 stage 665 `B1 <pid> <esr> <pc>` 与 stage 666 `B2 <pid> <name4> <lr>`（pid 以十六进制输出）。
- `tools/build-fairlady-xnu12377.sh`、`.github/workflows/xnu.yml`：加入 patch 0022 apply/静态检查与 built-tree markers。
- 首次 CI run `50947408652` 因构建脚本静态门禁缺少 B1/B2 文本标记在来源校验步骤失败（失败日志归档 `v59/ci-run-50947408652-failed.log`）；修复提交 `a5b16e3` 后重建成功。

## 构建

- commit `a5b16e3e6fe3207b61db84083c3f3a81126c510a`，CI run `50948747155`（xnu.yml，head `a5b16e3`）success，artifact `fairlady-xnu-84` id `17502656697`。
- `v59/kernel-v59.macho` 138,766,920 B SHA-256 `53b44ee3d877090f631b4c33567d8ec576d0208e5815e98ef68e3d998188df1f`；`v59/Mu-fairlady-payload-v59.img` 167,772,160 B SHA-256 `72f4db8cfcfd60b2dbb7a03e6137c77cf9b6363e9abf2088adbdffb22c66134f`；`v59/payload-v59.json` SHA-256 `4d56f450fa8ec815ae3e923933d72511aeea70b5ff53746ee4c9f545f62e227f`；`verify-v38-final-payload.py` PASS；固件 `v59/Mu-fairlady-v59.img` 3,313,664 B SHA-256 `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`。

## 实机结果（RAM-only）

- 2026-12-22 10:28:30.035–10:31:31.142 Asia/Shanghai，Windows `run-v59.ps1` 完成 RAM-only 启动链，94 份 live-log（2.0s–119.6s）、8 张 1216×2640 BMP 截屏，captures=102，120.32s `oem reboot`，133.0838769s 观测 Flyme ADB 恢复。
- 最终 `v59_live_log_094_119p6s.txt`：`panic=0`、`stage_count=1514`、`fault=9715`、`Banner=0`、`stage_label=S6.30`、`substage=1`、`panic_reason` 空；`/private/var` OwnerData 保持挂载，xpcproxy/基础服务链存活。
- **SpringBoard/contextstore BRK#0 点**：SpringBoard 14 次、contextstore 4 次，ESR `f2000000`，PC=LR=`1be35ad60`（运行时共享缓存 slide `+0x19c1c000`，静态 VA `0x1a473ed60`）；MessagesBlasts 6 次 ESR `f2000001` PC=`19a000878`（libswiftCore）；assetsd 1 次 ESR `f2000001` PC=`1b6fbc080`（PhotoLibraryServices）。stage 664 W 条数 0（stderr hook 未抓到断言文本）。
- **静态定位**：共享缓存 `/home/user/build/dyld-23G90` 中 `0x1a473ed60` 位于 FrontBoardServices `-[FBSDisplayMode _initWithWidth:height:preferredScale:scaleOverride:refreshRate:gamut:hdr:rotation:virtual:validityCheck:]`（基址 `0x1a473b000`，初始化 `0x1a473eb0c`，validityCheck==1 分支 `0x1a473ed08`）的 `brk #0` 断言路径；断言格式串 `0x1f0d9b998` → `FBSDisplayMode cannot be configured as requested : %@`。PC==LR 因 `bl helper` 后紧跟 `brk`。
- **显示/触控**：8 对 BMP/JPG 仍为黑底苹果标+进度条 `V31 LOGO MODE S6.45 S6.27 SIGS_OK`、`PAN=0`，非真实锁屏/SpringBoard，触控未验证。

## 归档

- `v59/evidence-v59/raw/v59/` 保存 94 份 live-log、8 张 BMP 与 8 张 JPG、console/fastboot/run 共 113 文件。
- `runtime_result.json` SHA-256 `047b860de49457e254e4983fa91aa5894b11de9eb99941f8b710bddfa57769b1`；`v59-runtime-manifest.csv` SHA-256 `c372ef563f9085bfbbc67c2c0399fcc100ce4fa059f3d331d64c0ae31798bba9`；`v59-evidence-runtime.zip` 527,598 B SHA-256 `b581cb5940e7b048d15c7700b02275f57138a068b560573080b355e920a31da5`。

## 边界

- 已定性 SpringBoard 死在 `FBSDisplayMode` 断言 `brk #0`，但断言消息正文尚未读出（stderr hook 未命中）；显示正式交接、触控、PMIC/电池均未验收。下一轮 v60 只增强 BRK 现场寄存器与 x0 C 字符串读取，不改门禁/GPT/UFS。