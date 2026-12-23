# HANDOFF — fairlady v73/v74 停点（云 Mac 编译 kernel + VM 本地打 payload + 唯一一次 RAM-only 实机）

更新时间：2026-12-24 · VM 真源 `/home/user/build/unixnu-fairlady`，分支 `bringup/m0-build-chain`，HEAD `6097c2d`（v73 copyin 修正）；v73 云 Mac 本地构建、未触发 GitHub Actions，RAM-only，无 GPT/UFS/unixnu/NVRAM 写盘、无 flash/erase、无持久化 set_active。

## 1. 当前停点（v73 已实机）

- **结论**：SpringBoard/backboardd/runningboardd 仍连环退出，未进锁屏/桌面（主区全黑，仅底部诊断条）。v73 关键进展是三次 backboardd self-SIGABRT 用户栈全部符号化：
  1. `backboardd pid62/238`：QuartzCore `sil_mgr_instance` `0x1840f31dc -> abort`，`"CoreAnimation: Failed to create SILManager, aborting..."`；根因 `SILManagerCreate` 0x26d407cf0 在 `[[SILManifest manifest] indicators].count == 0` 时返回 NULL。
  2. `backboardd pid279`：`CA::IOSAManager::create_new_iosa_manager(NULL)` `0x18407ac44 -> abort`，`"CoreAnimation: Invalid runloop"`；栈 `IOMFBDisplay::finish_update -> copy_surface -> Display::copy_iosa_manager`；stderr 槽 `IOServiceMatching failed for: AppleM2ScalerParavirtDriver`。
  3. 约 `+60.703s` launchd pid1 向 runningboardd pid28 发 `SIGTERM (rvf)`，`+60.779s` 向 SpringBoard pid283 发 SIGTERM，随后无新 runningboardd/SpringBoard；触发原因未定（紧接第三次 backboardd abort，疑 teardown/watchdog）。
- 末份 live header：`panic=0 fault=10986 stage=479 stage_count=1851 banner=0 last_label=S6.30 XR 38 2 9 substage=1 label=S6.28 AMFI Q6 launchd_cache_loader 1 screen_ready=1 fb=1216x2640 row=4864 elapsed=118.432s`。120.25s `oem reboot`，133.12s Android ADB 回连 Flyme 12.7.0.0A/PLZ110。
- 屏幕：17.1/32.1/47.2s Apple logo；62.2s 起主区全黑仅底端 20px 诊断条；62.2–107.6s 主区逐像素不变；无锁屏/桌面，触控未验证。

## 2. 传输流程调整（长期生效）

- 云 Mac 公网上行 ~200 KB/s：**不再回传 167MB payload**。云 Mac 只回传压缩 kernel（首次 zstd/xz 全量；后续 bsdiff 或 `zstd --patch-from` 几 MB 差分）、`kernel-vXX.json`、build/verify log、补丁文件；VM/Windows 本地用同一 kernel + payload-root/ADT/FAT/Data seed 组装 payload，核对 SHA-256 与 manifest。
- v73 首发：云 Mac `fairlady-m4`（`chuzu@100.86.50.50`，`/Users/chuzu/fairlady-v73`）本地构建，回传 `v73-minimal.tar.gz` 464KB（含 `kernel-v73.bsdiff.gz` 411KB SHA `819b072a...c4e`、json、build log、0035 补丁、构建脚本）；VM 从 v72 kernel 应用 bsdiff 重建 `v73/kernel-v73.macho` 139,157,656 B SHA `afce8d4e277fc8bf8d49be7b5af7799716eecadb7df3d7d67a90ff1033b3c160`；`kernel-v73.json` 15,310 B SHA `574e1cca...0e2e`，`loadable/runtime_qualified/instruction_relocation_complete=true`、`device_runtime_tested=false` 原样。
- VM 本地组装 `v73/Mu-fairlady-payload-v73.img` 167,772,160 B SHA `bd68195807d15c32cb008c76e3537f708b8a1ad5546196e712ecedaf6e260a8a`，`payload-v73.json` SHA `0334e682...b5a5`，`verify-v73.log` SHA `3402b537...a930`，`verified: true`；ADT 16,644 B SHA `0214341a...6672`；trustcache/ramdisk/root XML 不变；固件 `Mu-fairlady-v73.img` 3,313,664 B SHA `2de26c5d...0f13d0` 字节与 v72 一致。
- 如必须传大文件：多线程/分片/对象存储/国内网盘，避免单流 SCP；临时 GitHub release 用完删除；证据优先回传文本/JPG 拼图，不传原始大 BMP。

## 3. v73 补丁/归档

- 补丁 `xnu12377/patches/0035-fairlady-v73-prefs-and-abort-stack.patch` SHA `7e9e512f...68a0`：SIGABRT `|BT` 用户栈（PC/LR/SP/FP + 16 帧 FP walk，`copyin((user_addr_t)fp, pair, sizeof(pair))`）+ 首启 CA 偏好；`tools/build-fairlady-xnu12377.sh` SHA `f287ec4f...5a3b2`。
- 归档：`docs/2026-12-24-v73-abort-stack-and-silmanager.zh.md`、`v73/evidence-v73/runtime/runtime_result.json`、`porting.toml` 已更新；Windows `v73\` 保留 93 live-log、fastboot 日志、8 BMP、contact sheet、analysis json、evidence zip（文本/JPG 尚未回传 VM）。

## 4. 下一步（v74 最小动作，先静态后构建再最多一次 RAM-only）

1. **定位 `SILManifest` 空 cause**：在 `fairlady_v70_prepare_exclaveos` 把 target lookup / 逐项 alias 返回值 / probes / 两个硬编码目录 lookup 写入持久 journal；在 `open1` 对路径含 `ExclaveOS`/`SILManager` 的 open 记录进程名与 errno，确认是 alias 失败、synthetic readdir/stat、sandbox 还是 Bundle 解析。
2. 按结果最小修复（优先让 ExclaveOS 资源目录可被 Swift FileManager 枚举/打开，不改厂商 PE32、不跳门禁）；随后处理 `create_new_iosa_manager(NULL)` / `AppleM2ScalerParavirtDriver` / display runloop 与 IOSurfaceAccelerator。
3. 云 Mac 增量流程：只回传压缩 kernel/差分 + json + log + 补丁；VM 本地组装 payload、校验 SHA/manifest 后最多一次 RAM-only 实机。不重复 v71/v72/v73，不触发 GitHub Actions 队列，不写盘。

## 5. 硬约束

- 不写 UFS/GPT、不重分区、不重写 unixnu/NVRAM、不 flash/erase、不持久化 `set_active`；不改厂商 PE32；不手改 `kernel.json`/`payload.json` 资格；不跳过/弱化 fail-closed 门禁；失败日志原样归档；未实机前不写“已进锁屏/桌面/触控可用”。
- 自动暂停条件：需要用户物理强重启、插机、进 bootloader、拍屏；需要改 GPT/写 UFS/重写 unixnu/持久化 `set_active`；需要改 PE32/绕门禁/伪造资格；已进入真实锁屏/桌面需目视确认。
