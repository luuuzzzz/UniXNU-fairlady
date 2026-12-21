# v50 dyld 完整 panic 文本 / cryptex graft 可见性实机记录

## 结论

2026-12-21 23:01:01–23:02:09（Asia/Shanghai，Windows LULUZ，单次 RAM-only）在 PLZ110（`3B164G01TZH00000`）上完成 v50 实机运行。v50 将 live mailbox 的 `panic_reason` 从 96 B 扩到 1024 B，并增加 graft 后 VFS 路径探针；完整 panic 已拿到：

```
initproc failed to start -- exit reason namespace 6 subcode 0x1 description: Library not loaded: /usr/lib/libSystem.B.dylib   Referenced from: <162D1085-1171-34C7-A7AC-F2805371BFAB> /sbin/launchd   Reason: tried: '/usr/lib/libSystem.B.dylib' (no such file, no dyld cache)
```

launchd 已由内核拉起，dyld 在加载 `libSystem.B.dylib` 时找不到共享缓存；仍停在阶段 1，未进入锁屏/桌面。

## 构建与产物

- CI：`xnu.yml` run [50822093435](https://github.com/luuuzzzz/UniXNU-fairlady/actions/runs/50822093435)，head `a90ace13cfd4151a2590b915f9413cb4378cba77`，conclusion `success`。
- 固件：`Mu-fairlady-v50.img` 3,313,664 B，SHA-256 `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`。
- payload：`Mu-fairlady-payload-v50.img` 188,743,680 B，SHA-256 `652b1729ac4a8cc56abc84a828c4c202c3b37588b42c68776934fe2008c1c90e`；离线验证 `verify-v50.log` `verified=true`，内核 SHA-256 `4180c2d0668dda242f6ec4a55c22c38fce8fcfd9436552ade75f53d7c7aa5ade`，ADT SHA-256 `ceaa783f04ebc9f537300ccf8353779405643129e32238ebddfedb2ac2507fe1`。
- 代码提交：`4d8b439`（panic_reason 1024 B、mailbox ABI v2、patch 0016 路径诊断）、`85a7a2e`（mailbox ABI gate 空白修正）、`a90ace1`（诊断改用 `vnode_attr.va_data_size`）。

## 实机关键结果

- 流程：`fastboot boot` 0.265s OK → `fairlady-uefi` 27.3s 出现 → `fastboot stage` 5.335s OK → `oem ramdisk` 0.035s OK；2.00s 首份 live-log（1728 B），3.57s 捕获 panic live-log（4747 B）；6.97s 经常驻 loader 发送 `oem reboot` OK；19.78s 观察到 ADB 设备恢复（`resetSeen=True`），共 7 份 live-log + 2 张 BMP + 1 张 JPG。
- 最后 live-log：`owner=2 heartbeat=233 stage=621 stage_count=215 panic=1 fault=5 banner=1`，`stage_label=last_label=S6.21 LOAD_INIT_RETURNED`，`screen_ready=1 fb=1216x2640 row=4864 elapsed=5.676s`。
- v50 路径探针（接在 graft 之后）：`S6.26 DYLD SZ_1333584`、`S6.26 OSLINK DIR`、`S6.26 PREBOOT DIR`、`S6.26 CACHE SZ_622592`、`S6.26 PRECACHE SZ_622592`、`S6.26 CACHEDIR DIR`、`S6.26 PRECACHEDIR DIR`、`S6.26 LIBSYS LOOKUP_2`。
- 即 `/usr/lib/dyld` 与 `/System/Cryptexes/OS`、`/private/preboot/Cryptexes/OS` 目标对 VFS 可见，SystemOS 共享缓存主文件在路径上元数据可见（622592 B）；OS 卷与 SystemOS 卷根都没有 `/usr/lib/libSystem.B.dylib` 实体（应来自共享缓存）；`LIBSYS` 查询返回 ENOENT 属预期。
- 证据：`v50/evidence-v50/v50-evidence-runtime.zip` 173,116 B，SHA-256 `3129db4a4bf900e054c95a8ba2d84d78caab7a6a6dc83842b75c8036189a47db`（含 verify-v50.log、7 live-log、2 BMP、1 JPG、fastboot 日志、脚本和 payload 清单）；`runtime_result.json` 与 `v50-runtime-manifest.csv` 同目录。

## 离线静态分析

- 从 OS 卷解密镜像解压 `/usr/lib/dyld`（1,333,584 B，UUID `0f8d35b6...`）与 `/sbin/launchd`（620,432 B，UUID `162d1085...`，与 panic `Referenced from` 一致）。
- dyld 内置 libignition/cryptex：`CacheFinder` 构造器先读 `DYLD_SHARED_CACHE_DIR` 并 `open(path, O_RDONLY)`，否则调用 `_ignite`；`_ignite` 失败时若环境变量目录 fd 已成功打开则保留该 fd。默认回退目录是 `/System/Library/Caches/com.apple.dyld/`（OS 根缺失）。
- `preflightCacheFile` 读取缓存文件头部 0x4000 B 并校验 `dyld_v1  arm64e`；SystemOS 卷 fext stream 的主缓存文件（inode 47，622,592 B，paddr 133318）及 `.01`（inode 48，112,623,616 B，paddr 133470）头部均合法。
- 结论：v50 已把问题缩小到 dyld 共享缓存查找入口，不是 `libSystem` 在根树缺失，也不是 graft 路径不可见。v51 的最小候选修复是内核在 `load_init_program_at_path` 为 launchd 注入 `DYLD_SHARED_CACHE_DIR=/private/preboot/Cryptexes/OS/System/Library/Caches/com.apple.dyld`，并在 bsd_init 增加实际 open/read 缓存头探针；尚未构建/实机。

## 边界

- 全程 RAM-only：`fastboot boot <firmware>` + `fastboot stage <payload>` + `oem ramdisk`；未 flash/erase，未写 UFS/GPT/userdata/NVRAM，未持久化 `set_active`，未改 xbl/abl/厂商 PE32。