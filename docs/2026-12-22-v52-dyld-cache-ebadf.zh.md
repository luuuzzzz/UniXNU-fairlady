# v52 dyld cache 打开失败（EBADF）与 v53 pid1 标准 fd 预留

## 结论

v52 已完成一次 RAM-only 实机并拿到完整探针链，定位到 launchd 阶段 1 的直接根因：

```
S6.27 ENV_X_OK
S6.27 ODIR_OK_0
S6.27 OCACHE_ERR_9
S6.27 OLIBSYS_ERR_2
```

- `DYLD_SHARED_CACHE_DIR=/private/preboot/Cryptexes/OS/System/Library/Caches/com.apple.dyld` 已实际进入 pid1 exec 环境（`ENV_X_OK`）。
- dyld `CacheFinder` 打开缓存目录成功，但拿到的是 **fd 0**（`ODIR_OK_0`）；随后打开 `dyld_shared_cache_arm64e` 失败，errno=9（`EBADF`，`OCACHE_ERR_9`）。
- dyld 因而回退按文件加载 `/usr/lib/libSystem.B.dylib`，返回 `ENOENT`（`OLIBSYS_ERR_2`），最终仍是：
  `Library not loaded: /usr/lib/libSystem.B.dylib ... Reason: tried: '/usr/lib/libSystem.B.dylib' (no such file, no dyld cache)`。

## 根因（离线 dyld 反汇编 + 实机探针）

离线 `/tmp/extracted_dyld`（OS 卷 `/usr/lib/dyld` 1,333,584 B）与 `/tmp/dyld-src` 对照：

1. `CacheFinder` 构造器先读取 `DYLD_SHARED_CACHE_DIR`，`open(overrideDir, O_RDONLY, 0)` 成功后把返回 fd 存为 `cacheDirFD`（反汇编 0x1c134–0x1c164）。
2. 因为 pid1 exec 进入 dyld 时 fd 0/1/2 均未占用，这次 `open` 拿到 **fd 0**。
3. 随后构造器调用 `_ignite()`（反汇编 0x1c384）；`_ignite()` 在 pid1 路径通过 `__open_as` 临时占用/dup `/dev/null` 到 0/1/2，并在返回前执行 `close(0); close(1); close(2)`（反汇编 0x1c6e0–0x1c700）。
4. `cacheDirFD` 仍是 0，但 fd 0 已被关闭；`SharedCacheRuntime::openMainSharedCacheFile()` 的 `openat(options.cacheDirFD, "dyld_shared_cache_arm64e")` 于是返回 **EBADF(9)**。
5. v51 文档中“env open 的 fd 不会被 ignition 影响”的假设被实机与反汇编推翻：ignition 返回失败/成功都不覆盖 cacheDirFD，但 pid1 的 `close(0..2)` 会关闭恰好落在 fd 0 的 cacheDirFD。

## v52 构建与实机产物

- 代码提交：`2247585`、`3c48be0`；CI `xnu.yml` run `50852174114`（head `3c48be024634993c064b14177cb4e42048c8d812`）`success`。
- kernel.macho：138,701,368 B，SHA-256 `fb0feae4533e1d51269bb8bef9dc35c73fb58592630327aebb0c1954aacf3ee8`；静态 marker 与 `loadable/instruction_relocation_complete` 检查通过。
- firmware `Mu-fairlady-v52.img`：3,313,664 B，SHA-256 `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`。
- payload `Mu-fairlady-payload-v52.img`：188,743,680 B，SHA-256 `8b582340e611c538e12c26a850bb1236c6935886e6ddf3603abd276914eaba93`；`payload-v52.json` `db244195...e0e3e27ce0`；`verify-v52.log` `verified=true`，content_bytes 140,008,852，7 个 FAT 文件齐全。
- 静态门禁：TOML/YAML 解析通过，`test-upstream.py` 6 tests OK，`test-adt.py` 6 tests OK，`validate_fairlady_config.py --uefi-root uefi-overlay` 全 PASS。
- 实机窗口：2026-12-22 01:36:17.080–01:37:10.226 Asia/Shanghai（Windows LULUZ，serial `3B164G01TZH00000`，RAM-only）：
  `fastboot boot` 0.261s OK → `fairlady-uefi` 27.2s → `fastboot stage` 5.366s OK → `oem ramdisk` 0.035s OK → 2.01s 首份 live-log 1728 B → 3.55s panic live-log 4742 B → 6.87s `oem reboot` OK → 19.09s ADB 恢复（`resetSeen=True`, captures=9）。
- live-log：`owner=2 heartbeat=240 stage=642 stage_count=222 panic=1 fault=5 banner=1`，`stage_label=S6.27 OLIBSYS_ERR_2`，`screen_ready=1 fb=1216x2640 row=4864 elapsed=2.454s`；phase ring 末段含 `#218 S6.27 ENV_X_OK`、`#220 S6.27 ODIR_OK_0`、`#221 S6.27 OCACHE_ERR_9`、`#222 S6.27 OLIBSYS_ERR_2`。
- 屏幕探针寄存器：ESR `0x0000000056000080`，ELR `0x0000000100E591D4`，FAR `0x0000000100CA0000`，SPSR `0x30000000`（从 v52 截屏诊断条读取）。
- 证据包：`v52/evidence-v52/v52-evidence-runtime.zip` 170,609 B，SHA-256 `10e59ffe26304f9ccae306ddc45586967f5da1f1bcdf18cd2573b6903688a0a7`；含 7 份 live-log、2 BMP、1 JPG、console/fastboot 日志、`runtime_result.json`、manifest、payload json、verify、run 脚本。
- 未进入锁屏/SpringBoard，未触发触控/显示交接验收。

## v53 最小修复

新增 `xnu12377/patches/0019-fairlady-v53-init-stdio-fds.patch`（只改 `bsd/kern/kern_exec.c`）：

- 在 `load_init_program_at_path()` 执行 launchd exec 之前，对 pid1 缺失的 fd 0/1/2 安装 `/dev/null`（fd0 `FREAD`，fd1/2 `FWRITE`），复用 XNU setuid exec 的标准 fd 预留实现。
- 这样 `CacheFinder` 的 `open(DYLD_SHARED_CACHE_DIR)` 会拿到 fd ≥3；`_ignite()` 的 pid1 `close(0..2)` 不再关闭 `cacheDirFD`，后续 `openat(cacheDirFD, ...)` 可继续执行。
- 新增诊断：`FAIRLADY XNU V53 INIT_STDIO_RESERVE: pid1 /dev/null fds reserved=<n>`（内核 console）与 `S6.27 INIT_STDIO_<n>`（阶段 648，live-log/screen）；保留 v52 的 env/open/pread/sigs 探针以验证下一步。
- 构建脚本与 `.github/workflows/xnu.yml` 已加 0019 补丁/marker 门禁；不修改厂商 PE32、不手改资格、不改盘。

## 下一步（v53 实机验收）

- CI 构建通过后组装 v53 payload，只做一轮 RAM-only 实机。
- 预期先看到 `S6.27 INIT_STDIO_3`，随后 `ODIR_OK_3`（或 ≥3），`OCACHE_OK_*`，再观察 `PREAD_*` / `SIGS_*`；若 launchd 仍退出，则按新出现的第一处完整错误继续阶段 2。

## 边界

全程 RAM-only；未 flash/erase、未写 UFS/GPT/userdata/NVRAM、未持久化 `set_active`；v52 失败日志与原始产物已原样归档。
