# HANDOFF — fairlady (OnePlus 15T / PLZ110 / SM8850) v72 停点（云 Mac 本地构建 + payload 校验通过；设备未连接，尚未 RAM-only 实机）

更新时间：2026-12-23 · 基线 commit `f46dbae`（分支 `bringup/m0-build-chain`，fork `luuuzzzz/UniXNU-fairlady`）；v72 为云 Mac 本地构建（未 push、未触发 GitHub Actions），未执行任何 GPT/UFS/unixnu/NVRAM 写盘、未 flash/erase、未持久化 `set_active`。

## 1. 当前停点

- **一句话**：v72 阶段 A 遥测最小修复（patch 0034 + 门禁）已在云 Mac M4 16G 本地构建并通过全部门禁与 payload 校验：`kernel-v72.macho` 139,156,776 B SHA-256 `f94a8930…af438`；`Mu-fairlady-payload-v72.img` 160 MiB SHA-256 `d4e67d02…5701`，`verified: true`。**v72 实机未执行**：Windows `LULUZ` 检测不到手机 ADB/fastboot/PnP，v72 实机次数 0，等待用户重新插入 OnePlus 15T。
- **上一版真实基线仍是 v71**：v71 已实机到持久 exit journal/stderr 遥测，SpringBoard 27/260 被 RunningBoard `ns15 c0 f5` SIGKILL；SpringBoard 286 正常退出 255；runningboardd 28 SIGTERM；backboardd 62/234/281 SIGABRT（stderr 槽空）；仅中心静态 spinner，不是锁屏/桌面，触控未验证。
- **v72 预期回答（未经实机证实）**：`|TM` 还原谁以 RunningBoard ns15 SIGKILL SpringBoard 27/260 及 assertion desc/payload；`|SG` 找 runningboardd 28 SIGTERM sender；`|AB` 区分 backboardd 是普通 SIGABRT 还是 `OS_REASON_GUARD(ns23)`；`|EXS` 抓 SpringBoard 286 exit 255 的 exit syscall PC/LR；2048B stderr 捕 SIGABRT 前的 fatal/assert 文本。

## 2. v72 最小修改与门禁

- `xnu12377/patches/0034-fairlady-v72-exit-chain-telemetry.patch`：575 行，18,891 B，SHA-256 `7d25278776fcaf8998651c5353d2bd6b00f404899a78c621fc363a8bd47fdd75`：`kern_exec.c` 8 slots × 2048B 滚动 stderr（保留末 2047B，每次 write/writev 最多 copyin 512B，丢弃 `objc[` 写入）、1024B 旋转 journal；`fairlady_v72_append_reason_info` 解析 kcdata `PID(0x36)`/`PROCNAME(0x37)`/`USER_DESC(0x1002)`/`USER_PAYLOAD(0x1003)`；`TM`/`AB`/`SG` 记录 caller/target/signum/ns/code/flags/sp/sn/sd/pk/pc/lr；`EXS` 记录非 0 `exit()` syscall PC/LR；`EX` 扩展 `xh` 与 `[st<len>:<tail>]`；`kern_exit.c`/`kern_sig.c` 挂点；`osfmk/arm64/status.c` 新增 `fairlady_v72_user_lr`。
- 编译期修复：`kern_exec.c` 补 `extern mach_vm_address_t machine_thread_pc(thread_t thread);`；`kern_exit.c` 前置原型改 `struct os_reason *reason`。
- `tools/build-fairlady-xnu12377.sh`：SHA-256 `f3d91a7967ef47b945253702e1bb47d5c444c7eab3b79de4183d869e2c4d7623`；新 v59 gate 检查 `fairlady_v59_trace_write(p, fd,`、`iovp[fairlady_i].iov_base`、`iovp[fairlady_i].iov_len`、`int fairlady_n = (iovcnt > 8) ? 8 : iovcnt;`；增加 0034 防半应用/apply/source/built marker 断言（全部 fail-closed，未弱化）。
- 未改厂商 PE32，未手改 `kernel.json`/`payload.json` 资格，`.github/workflows/xnu.yml` 未改、未触发 Actions。

## 3. 云 Mac 构建、产物与静态核对

| 项 | 结果 |
| --- | --- |
| 构建环境 | 云 Mac `fairlady-m4`（Tailscale `chuzu@100.86.50.50`，hostkey `SHA256:1HjvoBTkkzHourip+75rLHEzQmhEwAktRBwGlAEfCAc`）；M4 16GB，macOS 27.2.1 Build 26B131，Xcode 27.2，完整 iPhoneOS27.2 SDK，Homebrew `/opt/homebrew`；本地构建，未触发 GitHub Actions |
| 本地构建 | `bash tools/build-fairlady-xnu12377.sh > build4.log` 成功（无 error/BLOCKED；`build.log`/`build2.log`/`build3.log` 保留为失败历史）；随后 `verify-payload` 与 `panic-entry.py` 通过 |
| panic-entry gate | 首跑因云 Mac 选择性仓库缺 `device/drivers/DarwinBoot/DarwinBootPkg/Driver/DiagFont.h` 编译失败；从 VM 打包补齐（`/tmp/v72-diagfont.tar.gz` 1,724 B SHA `e31dc05e99cac8e0f61a7885ab4a33b2cb2e43ccaadc499aeb19138f028ccea2`）后通过，`panic-entry-v72.log` 110 B SHA `f44766032c826d9a48b42b69ca630a03141389167d849da9e123a1368b2bc54f`，原文 `PASS: real XNU panic/with_options/with_data wrappers, native va_list, early common hook and inactive fallback` |
| kernel | `v72/kernel-v72.macho` **139,156,776 B**，SHA-256 `f94a893082d80308d4b8cb5a744d0eeb1c57bbfd4cc547bf81df69b7289af438` |
| kernel.json | `v72/kernel-v72.json` 15,317 B SHA `a02203e5c3f3ce3315642cebd2d69b3cdf15f9e82d0db7a6b84af6c4c4865773`；原样生成：`loadable=true`、`instruction_relocation_complete=true`、`runtime_qualified=true`、`device_runtime_tested=false`、`images_modified=false`、`source_inputs_modified=false` |
| payload | `v72/Mu-fairlady-payload-v72.img` **167,772,160 B** SHA `d4e67d021d261192c477dddcb75e8d787aec10e56bfe7d0c7943853b5a175701`；`v72/payload-v72.json` 2,115 B SHA `cc25345d8a3628a094d3ffeb2543a41ddf842531837a8c901bd7bff21722f9e0`；`v72/verify-v72.log` 1,438 B SHA `bf361db7e055ca29a1a0f47cab0515480fb38ccfdb260732b36ef98cc52de550`，`verified: true`，`content_bytes=140,469,339` |
| ADT/trustcache/ramdisk | ADT 16,644 B SHA `6dfcc94783b0d4a8048904484766bc37baccd3f9e83dd85e335124f926942bc2`；**与 v71 ADT `a17abc…be986` 差异已解释**：`scripts/make-fairlady-adt.py` 每次调用用 `os.urandom(64)` 新 random-seed 生成 ADT，board.toml 输入相同（defaults vmm-present=1、display-rotation=0、display-scale=3、ephemeral-storage=1、kernel-ctrr=0），root-matching XML 仍 SHA `47c220290784500c25f0105884a3dd435aef40926c82d454c6721a4dae72d7ad`；trustcache 89,080 B `ff0ed48a9c18276919faa745dff17f01e4874f083f460a06fdc0aec47492ee1c`、ramdisk 1,085,568 B `de31befd12830db2f712dd5a7b6ffefb4f52795bd7588ce90c16dfe04bc1f6ed`、unixnu.toml SHA `3822814301049ad3453a08fe82218706695c9e8989aa7e29b10bf94e6b43e171` 与 v71 相同；kernel args 沿用 v71（`-v serial=0 debug=0x14e cpus=1 kt_fixed_zones=240 sheng-data-persist=2 -no_slto_panic native-ufs-root=1 native-ufs-diagnostics=1 fbwidth=1206 fbheight=2622 fbpitch=460`） |
| firmware & script | `v72/Mu-fairlady-v72.img` 3,313,664 B SHA `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`（与 v71/v70 字节一致）；`v72/run-v72.ps1` 11,886 B SHA `d612715c4fbf819e0f637fabce4a96838f9c273b615a6f4bddc3d9a6b6408f97`（payload guard `d4e67d02…5701`，firmware guard `2de26c5d…0f13d0`） |
| 静态核对 | `v72/static-checks.log` SHA `65f6c072e8f96192425c0845a211bea0fdf1fd417d99a1e018c7b1fe8e3af506`：`strings` 命中 `T%s %d C%s %d sg%d`×1、` pc%llx lr%llx`×2、`|EXS %s %d st%d pc%llx lr%llx`×1、`|EX %s %d rv%x xh%x ns%u c%llx f%llx`×1、`fairlady_v59_trace_write`×1、`fairlady_v71_msgs`×1、`W%x.%d.%u %s`×1；`kernel-v72.json` 资格逐项通过；`verify-v72.log` verified true；`panic-entry` PASS |

## 4. 实机记录（未实机）

- **2026-12-23 22:33–22:35 CST Windows `LULUZ` 检查**：`adb devices -l` 空，`fastboot devices` 空，`Get-PnpDevice -PresentOnly` 无 `VID_22D9`/OnePlus/PLZ110/Android USB；旧 adb server PID 13092 运行但无设备。**未运行 `v72\run-v72.ps1`，未触发 bootloader/fastboot，v72 实机次数 = 0**。
- `v72\Mu-fairlady-payload-v72.img` 已从 VM CDN `https://aka.doubaocdn.com/s/ZFZiUVsQOl` 下载到 Windows `...\new-chat-2\v72\` 并校验 SHA-256 `d4e67d02…5701`；实机脚本以本地 payload 文件为准并再次守卫 SHA。
- 未取得 v72 实机输出前不推断任何退出链结论、不写“已进锁屏/桌面/触控可用”。`v72/evidence-v72/runtime/runtime_result.json` 记录 `device_runtime_tested=false`、`run_status=paused_phone_not_connected`。

## 5. 归档、同步与清理

- VM 真源归档：`docs/2026-12-23-v72-exit-chain-telemetry.zh.md`、`porting.toml`（device.summary + findings + evidence v72）、`HANDOFF.md`、`v72/evidence-v72/runtime/runtime_result.json`、`v72/static-checks.log`、`v72/manifest-v72.json`、`v72/SHA256SUMS-v72.txt`、`v72/final-checks.log`、`v72/sync-v72-text.tar.gz`。
- 传输：云 Mac→VM 临时草稿 release `494687929`（tag `v72-transfer-tmp`，asset `928406838`）传 `v72-artifacts.tar.gz` 237,266,322 B SHA `08e8e97709d4f5e6f22afc9feeb4f8179d2771ee7f0aba17688a93dd027f76c7`，VM 核对 SHA 一致后解包；清理见 manifest/交付记录。
- Windows `...\new-chat-2\v72\`：`run-v72.ps1`、`Mu-fairlady-v72.img`、`Mu-fairlady-payload-v72.img` 就位；`v72\xfer` 中失败分片清理；待设备连接后运行。

## 6. 下一步

1. **需要用户操作**：把 OnePlus 15T fairlady 用数据线重新插到 Windows `LULUZ`，确认回到 Flyme 12.7 且 `adb devices -l` 可见 `3B164G01TZH00000`（若 USB 仅充电/未开 USB 调试请切换文件传输或重新插拔）。
2. 连接后执行**唯一一次** v72 RAM-only：`v72\run-v72.ps1`（fastboot boot 固件→等 fairlady-uefi→stage payload→oem ramdisk→120s 观察 live-log/screenshot→自动 oem reboot），脚本内 payload/firmware SHA 守卫；采集 `|TM/|AB/|SG/|EXS/|EX`、2KB stderr、屏幕帧；核对回 Android ADB。
3. 实机成功后归档证据、更新 docs/porting/HANDOFF/runtime_result/manifest/SHA256SUMS 并双端 SHA-256 核对；若 120s 内仍无锁屏/桌面，则按新遥测结论迭代 v73 最小修复。
4. 仍不写 UFS/GPT/unixnu/NVRAM、不 flash/erase、不持久化 set_active、不改 PE32、不绕门禁。

## 7. 硬约束

- 不写 UFS/GPT、不重分区、不重写 unixnu/NVRAM、不 flash/erase、不持久化 `set_active`；不改厂商预编译 PE32；不手改 `kernel.json`/`payload.json` 资格；不跳过/弱化 fail-closed 门禁；失败日志原样归档。
- 每轮先静态核对+本地构建/静态门禁通过，再做最多一次 RAM-only 实机；未实机前不写“已进桌面/触控可用”；不重复跑 v71/旧载荷；不触发 GitHub Actions 队列。
- 自动暂停条件：需要用户物理强重启、插机、进 bootloader、拍屏；需要改 GPT/写 UFS/重写 unixnu/持久化 `set_active`；需要改 PE32/绕门禁/伪造资格；已进入真实锁屏/桌面需目视确认。

## 8. 路径索引（VM repo `/home/user/build/unixnu-fairlady`）

- 文档：`docs/2026-12-23-v72-exit-chain-telemetry.zh.md`；配置记录：`porting.toml`、`HANDOFF.md`。
- 构建：`v72/kernel-v72.macho`、`v72/kernel-v72.json`、`v72/Mu-fairlady-payload-v72.img`、`v72/payload-v72.json`、`v72/verify-v72.log`、`v72/panic-entry-v72.log`、`v72/payload-build.log`、`v72/static-checks.log`。
- 补丁/脚本：`xnu12377/patches/0034-fairlady-v72-exit-chain-telemetry.patch`、`tools/build-fairlady-xnu12377.sh`。
- Windows 运行目录：`C:\Users\Administrator\Doubao\chats\2026-12-17\new-chat-2\v72`（`run-v72.ps1`、`Mu-fairlady-v72.img`、`Mu-fairlady-payload-v72.img`）。
- 云 Mac：`chuzu@100.86.50.50`，`/Users/chuzu/fairlady-v72`、`/Users/chuzu/fairlady-v72-out`、`~/v72-artifacts.tar.gz`、`~/v72-xfer`、`~/v72-diagfont.tar.gz`；临时草稿 release `494687929`；清理状态见 `v72/manifest-v72.json` 与最终交付记录。