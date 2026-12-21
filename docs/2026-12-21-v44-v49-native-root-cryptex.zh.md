# v44–v49 NativeUfs root / VerifiedRoot / APFS root-auth / cryptex graft 实机记录

## 结论

2026-12-21 21:31:30–21:32:23（Asia/Shanghai，Windows LULUZ，单次 RAM-only）在 PLZ110（`3B164G01TZH00000`）上完成 v49 实机运行。v49 是当前最远阶段：XNU 已通过 root 认证、完成 `bsd_init`、调用 `load_init_program()`，日志到达 `S6.21 LOAD_INIT_RETURNED`；随后 initproc（launchd）因 dyld 库加载失败 panic：

```
initproc failed to start -- exit reason namespace 6 subcode 0x1 description: Library not loade
```

（live mailbox 的 `panic_reason` 为 96 字节，尾部被截断；截图和 live-log 均确认该前缀。）尚未进入桌面。

## 版本链

- **v44**：`NativeUfs::uicHibern8Exit()` 接受 `UPMCRS=1` 本地完成（PWR_LOCAL）并保留 ARG2 诊断，继续由后续 `hostNop()` 验证链路唤醒。v44 实机仍有后续异常（最终 `pc 0` 取指 abort），但 UFS hibernate exit 不再卡在 `UIC_RC`。
- **v45**：VerifiedRoot 自包含 RSA-3072 校验（不依赖 CoreCrypto slots）。v45 实机报 `SystemOS signed volume not found`（`result=e00002d6`），未过 root match。
- **v46**：`NativeUfsBlock` 将三个 root window 发布为 IOMedia 并提供只读 bdevsw/devfs 节点；实机首次挂载 root，到达 `S6.11 VFS_ROOT_OK`，随后在 `bsd_init.c:1019` 报 `rootvp not authenticated after mounting`。
- **v47**：APFS vnode ioctl 对 `FSIOC_KERNEL_ROOTAUTH` 返回成功（由 VerifiedRoot 已验签的 UFS window 支撑），绕开 `rootvp not authenticated`。
- **v48**：在 `devfs_kernel_mount()` 后合成 `/private/preboot/Cryptexes/{OS,App}` 目录，并通过 `APFS_IOC_GRAFT` 将 `/dev/disk4s2`（SystemOS）与 `/dev/disk4s3`（AppOS）挂到这两个目录，匹配 OS 卷 `/System/Cryptexes/OS -> ../../private/preboot/Cryptexes/OS` 符号链接。
- **v49**：`kern.apfs_synthetic` 增加 `CTLFLAG_KERN`，使早期 `bsd_init` 的内核 sysctl 调用可以创建上述合成目录。v49 构建/静态门禁通过后于 21:31 完成实机。

## v49 实机关键结果

- 固件：`Mu-fairlady-v49.img` 3,313,664 B，SHA-256 `f0f16937b71d4acf62947e755202468645bc6d53ee2573cef74ba7556349d0aa`（与 v43b 常驻 loader 相同）。
- payload：`Mu-fairlady-payload-v49.img` 188,743,680 B，SHA-256 `dc05f6e8b1f09ce1bf8cd38dd2e2405037d1a465b0e02918bdb871dfa879896d`。
- 流程：`fastboot boot` 0.263s OK → `fairlady-uefi` 27.1s 出现 → `fastboot stage` 5.351s OK → `oem ramdisk` 0.035s OK；2.01s 首份 live-log（1635 B），3.55s panic live-log（5625 B）；6.83s 通过常驻 loader 发送 `oem reboot` OK；19.65s 观察 ADB 设备恢复（`resetSeen=True`），共 7 份 live-log + 2 张截屏。
- 最后 live-log：`owner=2 heartbeat=225 stage=621 stage_count=207 panic=1 fault=5 banner=1`，`stage_label=last_label=S6.21 LOAD_INIT_RETURNED`，`screen_ready=1 fb=1216x2640 row=4864`。
- 阶段环（末段）：`S6.13 DEVFS_MOUNTED` → `S6.22 PREBOOT_SYNTH_BEGIN` → `S6.23 CRYPTEX_DIRS_OK` → `S6.24 OS_GRAFT_OK` → `S6.25 APP_GRAFT_OK` → `S6.14 PRE_INPUT_INIT` → `S6.15 INPUT_INIT_DONE` → `S6.16 PRE_AUDIO_INIT` → `S6.17 AUDIO_INIT_DONE` → `S6.18 POST_MOUNT_INIT_DONE` → `S6.19 BSD_INIT_DONE` → `S6.20 PRE_LOAD_INIT_PROGRAM` → `S6.21 LOAD_INIT_RETURNED` → `PANIC CONFIRMED`。
- v49 证据：`v49/evidence-v49/v49-evidence-runtime.zip` 184,005 B，SHA-256 `ff14f66b9d73a21515f11790115a1b10507d60e19d26e576749b27d348b7154a`；含 7 份 live-log、2 份 BMP、1 份 JPG、fastboot 日志、脚本、payload 清单和 verify 日志。`runtime_result.json` 与 `v49-runtime-manifest.csv` 已生成。

## 当前缺口 / 下一步

- v49 已证明 `FSIOC_KERNEL_ROOTAUTH`、合成 Preboot 目录和 SystemOS/AppOS graft 均返回成功，但 initproc 在 dyld 加载阶段退出；当前 `panic_reason` 96 字节截断，无法从 live-log 直接读出缺失库全名。
- 下一步（v50 方向，尚未实施）：扩展 live mailbox 或增加早期诊断以拿到 dyld 完整失败文本/缺失库名，并核查 `/System/Cryptexes/OS` 符号链接经 graft 后 `/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64e` 的可见性，以及 dyld 查找路径与 launchd 首个缺失 dylib 的解析结果。

## 边界

- 全程 RAM-only：`fastboot boot <firmware>` + `fastboot stage <payload>` + `oem ramdisk`；未 flash/erase，未写 UFS/GPT/userdata/NVRAM，未持久化 `set_active`，未改 xbl/abl/厂商 PE32。
