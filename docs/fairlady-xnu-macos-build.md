# fairlady 手动 macOS 构建指南（无 GitHub 账号路线）

本文件 + `tools/build-fairlady-xnu-macos.sh` 是 `.github/workflows/xnu.yml` 在“任意一台有完整 Xcode 的 macOS 机器”上的手工等价物：不 fork、不 push、不触发 GitHub Actions，只用公开 GitHub 仓库即可产出真实的 `out/fairlady/kernel/kernel.macho`、`out/fairlady/payload/payload.img` 与 `Mu-fairlady-payload-v12.img`。

- **不改厂商 PE32、不写 UFS、不 flash/erase、不用 Android 内核或假文件/假内核**（脚本只读仓库内 overlay/配置并运行编译门禁）。
- `scripts/fetch-fairlady-binaries.py --verify` 保留在构建链中，不删不绕过；门禁失败时必须把日志记进 `porting.toml`，不得改 workflow/脚本绕过。
- 本脚本未在真实 Mac 上实跑过（本轮环境为 Windows + Linux VM）；以下版本/磁盘/时间均为按代码与 workflow 的静态要求或估算，首次执行后请以实际日志为准回填 `porting.toml`。

## 一键脚本用法

```bash
# 把本仓库工作树放到任意目录（例如 ~/fairlady-xnu/device），脚本自己找同级 ../uefi；
# 也可以已有 Mu-Silicium 检出，用 --uefi 指过去。
bash tools/build-fairlady-xnu-macos.sh
# 或：bash tools/build-fairlady-xnu-macos.sh --device /path/to/unixnu-fairlady --uefi /path/to/Mu-Silicium --jobs 3
```

可用选项 / 环境变量：

| 项 | 默认 | 说明 |
| --- | --- | --- |
| `--device DIR` | 脚本所在仓库根 | fairlady 设备仓库（需含 `board.toml`） |
| `--uefi DIR` | `<device>/../uefi` | Mu-Silicium 检出目录；不存在时自动 `git clone --recurse-submodules` 并更新 submodule |
| `--jobs N` / `JOBS` | `3` | 传给 `./unixnu build kernel payload -j N`（与 xnu.yml 一致） |
| `--force-seed` / `FORCE_SEED=1` | 关 | 即使 `Binaries/fairlady` 已存在也重新 `--seed-from infiniti --force` |
| `--skip-v12` | 关 | 不打包 `Mu-fairlady-payload-v12.img`，只留内核/payload |
| `DIST_DIR=...` | `out/fairlady/local-artifact` | 本地 artifact + v12 镜像输出目录 |
| `MIN_FREE_GIB=12` | `12` | 低于该空闲磁盘量直接退出（`<25 GiB` 只告警） |
| `GITHUB_TOKEN=...` | 空 | 可选，仅供 `prepare-xnu-source.py` 的 3 次 `api.github.com` 调用抗匿名限流（60 次/时） |

脚本执行顺序（对应 xnu.yml 去掉 Actions 语法后的完整命令序列）：

1. 平台/Python/Xcode/磁盘检查；确认 `board.toml` 的 `[kernel] source_only = true` 存在（缺它 `./unixnu build` 最后会走 `kernel.prelink()` 报 `board.toml has no [kernel.prelink]`）。
2. 检出/更新 Mu-Silicium 到同级 `uefi/`（`git clone --recurse-submodules https://github.com/Project-Silicium/Mu-Silicium.git`；已有则 `git -C uefi submodule update --init --recursive`），并检查 6 个关键目录非空：`Binaries`、`Mu_Basecore`、`Silicium-ACPI`、`Common/Mu`、`Common/Mu_OEM_Sample`、`Silicon/Silicium/OpensslPkg/Library/OpensslLib/openssl`。
3. 把 `uefi-overlay/` 落入 `uefi/`：`Platforms/OnePlus/fairladyPkg/`、`Resources/Configs/fairlady.toml`、`Resources/DTBs/fairlady.dtb`（← `FdtBlob/kaanapali-oneplus-fairlady.dtb`）、`Silicon/Qualcomm/QcomPkg/Library/PlatformPeiLib/XblProtocols.c`、`BootShim/BootShim.S`。
4. `python3 scripts/fetch-fairlady-binaries.py --uefi ../uefi --seed-from infiniti --proxy ""`（从 Device-Binaries 的 infiniti 目录 seed SM8850 级 DXE 驱动到 `uefi/Binaries/fairlady`）。
5. 板级门禁：`python3 scripts/test-upstream.py` → `TREE=$(./unixnu --prepare)` → `python3 scripts/fetch-fairlady-binaries.py --verify --uefi ../uefi` → `python3 scripts/test-adt.py` → `python3 "$TREE/drivers/DarwinBoot/Test/test-adt.py"` → `cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -I "$TREE/drivers/DarwinBoot/DarwinBootPkg/Driver" drivers/BootProgress/Test/console.c -o /tmp/boot-progress-test` → `ASAN_OPTIONS=detect_leaks=0 /tmp/boot-progress-test`。
6. `brew install cmake ninja unifdef llvm mtools`；`xcodebuild -version`、`xcrun --sdk iphoneos --show-sdk-path`、`df -h .`。
7. 取源码：`mkdir -p out/fairlady/logs` → `./unixnu defconfig fairlady_defconfig` → `./unixnu fetch xnu libplatform libdispatch AvailabilityVersions libpthread corecrypto-2023 IOStorageFamily 2>&1 | tee out/fairlady/logs/actions-fetch.log` → `cp unixnu.lock out/fairlady/unixnu.lock`。
8. 构建：`./unixnu build kernel payload -j 3 2>&1 | tee out/fairlady/logs/actions-build.log`。
9. `python3 drivers/BootProgress/Test/panic-entry.py out/fairlady/tree/.cache/xnu-work --font "$TREE/drivers/DarwinBoot/DarwinBootPkg/Driver"`。
10. 收本地 artifact（等价 `actions/upload-artifact`）：拷 `out/fairlady/{kernel,payload,logs}/**` 与 `out/fairlady/unixnu.lock` 到 `$DIST_DIR`；再跑 `python3 tools/build-fairlady-payload.py --kernel out/fairlady/kernel/kernel.macho --output "$DIST_DIR/Mu-fairlady-payload-v12.img" --manifest "$DIST_DIR/v12-manifest.json"`（该脚本会重生成 `kernel.macho.adt`、校验 `unixnu.toml` 无 `rd=md0`、更新 `SHA256SUMS.txt`、打包并输出容量检查/manifest）。

若想纯手工一步步敲（不用脚本），按上面 2–10 的原始命令在 `device/` 目录（`working-directory: device` 的等价）依次执行即可；每步前先设 `set -eo pipefail`。

## 环境要求（静态要求 + 估算）

| 项 | 要求 / 说明 |
| --- | --- |
| 操作系统 | macOS。xnu.yml 使用 `runs-on: macos-15-intel`（Sequoia Intel，已验证 run 7 成功）；脚本按 `uname -s == Darwin` 检查，Linux 直接拒绝。Apple Silicon 推荐；Intel 的 `/usr/local` Homebrew 路径在 `kernel.py` 的 `toolchain_path()` 与脚本里都有兼容分支。注意 2026-12 起 Homebrew 不再为 Intel macOS 提供 llvm/cmake/ninja/mtools bottles：workflow 改用 runner 预装 cmake/ninja/llvm@18，并仅源码编译 unifdef/mtools。 |
| Xcode | **完整 Xcode.app，不只是 CommandLineTools**。`xcode-select -p` 不能指向 `CommandLineTools`；`xcodebuild -version` 必须成功；`xcrun --sdk iphoneos --show-sdk-path` 与 `xcrun --sdk macosx --show-sdk-path` 必须返回 SDK 路径。 |
| Xcode / SDK 版本 | workflow 未 pin Xcode 版本，用 `macos-15` runner 自带 Xcode（当前为 Xcode 16.x 系 + iPhoneOS 18.x SDK）。源码硬性要求：iOS 17.0 deployment target（`-miphoneos-version-min=17.0`、`arm64-apple-ios17.0`）和 `SDKROOT=iphoneos` / `SDKROOT=macosx` 两套 SDK；因此下限是带 iOS 17 SDK 的完整 Xcode（Xcode 15+），推荐与 runner 一致的 Xcode 16.x。具体可用版本未在真 Mac 上实测。首次启动 Xcode 需先同意 license / 安装附加组件。 |
| Python | ≥ 3.11（`unixnu` 需要 `tomllib`）；workflow 用 `setup-python` 3.12。macOS 自带/CLT 的 `python3` 可能过旧——`brew install python@3.12` 即可，脚本会自动挑 ≥3.11 的解释器并用 shim 让 `./unixnu` 的 `#!/usr/bin/env python3` 也走它。 |
| Homebrew 工具 | `cmake ninja unifdef llvm mtools`（apt/brew 可用时）；`git make clang`（Xcode CLT 提供）；`cc` 用于 ASAN 版 `console.c` 自检。脚本把 `$(brew --prefix llvm)/bin`、`$(brew --prefix lld)/bin`、`$(brew --prefix)/bin` 前置到 PATH。macOS 15 runner 已预装 cmake/ninja/llvm@18，workflow 只补缺的 unifdef/mtools 并把 `llvm@18/bin` 加入 GITHUB_PATH。 |
| 网络 | 公开 GitHub 即可（**无需 GitHub 账号**）：`Project-Silicium/Mu-Silicium`（含 6 个 submodule）、`Project-Silicium/Device-Binaries`（仅 sparse 拉 `infiniti`）、`UniXNU/UniXNU`（`--prepare` 固定 `upstream.rev` d9460eb…）、`apple-oss-distributions/{xnu,AvailabilityVersions,libplatform,libdispatch}` 等被 `unixnu fetch` 锁定的源码、`api.github.com`（`prepare-xnu-source.py` 3 次调用，匿名 60 次/时够用；可选 `GITHUB_TOKEN`）。 |
| 磁盘 | **预计需 15–25 GiB 空闲**（估算）。已实测：VM 中 Mu-Silicium 含 submodules ≈ 2.2 GB（Binaries 654 MB、Mu_Basecore 503 MB、Resources 195 MB、Silicon 172 MB、Silicium-ACPI 47 MB、Common 22 MB、Platforms 11 MB、Build 162 MB）；UniXNU 49 MB；fairlady 仓库 12 MB。XNU/libplatform/libdispatch/IOStorageFamily 等 Apple 源码与 `out/fairlady/tree/build` 未实测，按 workflow 360 分钟上限估算。脚本默认 <12 GiB 硬失败，<25 GiB 告警。 |
| 时间 | 首次全量估算 **1–3 小时**（xnu.yml `timeout-minutes: 360` 是上限）；有 `.cache` 后增量大致 10–30 分钟量级。均为估算，未在真 Mac 计时。 |
| 产物 | source-only `kernel.macho` 约 20–22 MB（参考同源 lafa CI 产物 21,535,120 B）；`payload.img` 约 180 MiB（`[payload] size_mib = 180`）；脚本会打印大小与 `shasum -a 256` 并写 `v12-manifest.json`。 |

## 根文件系统（FS）支持说明

- `[kernel] source_only = true` 只发布源 XNU 可执行文件，不链接 Apple prelinked kext，因此没有 APFS/HFS+ 根文件系统驱动；详见 `docs/fairlady-rootfs-driver.md`。
- 本轮起 `configs/fairlady_defconfig` 开启 `CONFIG_XNU_SOURCE_MOCKFS=y`，`board.toml [kernel].archives` 加入 `build-mockfs-fixture.py`；`scripts/test-upstream.py`、`.github/workflows/xnu.yml` 与 `tools/build-fairlady-xnu-macos.sh` 都会在构建前断言这两项，缺任一即失败。
- 该配置让正式 source-only 构建的 `kernel.macho` 具备 `mockfs`（`vfc_mountroot`），用于后续最小诊断根（own signed `launchd.macho` 或 N4KROOT `root.img`，见上游 `scripts/build-native-user-fixture.py` 与 `probe-darwinboot-xnu.py --native-user`）。它是早期诊断文件系统，不是生产根。
- 真正 iOS/iPadOS 生产根仍需后续配置 `[kernel.prelink]`（含 `com.apple.filesystems.apfs` 等原始 kernelcache kext）+ OS/SystemOS/Data 原始卷/APFS Data seed + trust cache + `root_match_volume_uuid`。Actions run 9（50441028813，commit 2a231ce）已产出带 mockfs 与 AMFI NULL guard 的 fairlady source-only `kernel.macho`（21,553,512 B sha256 `cc5f85fa…02f3`），并由 `v15/payload-root` 打包出 `v15/Mu-fairlady-payload-v15.img`（33,554,432 B sha256 `c07e0507…ef879`，`initrd=Payloads/launchd.macho`、`rd=md0`，ADT `RAMDisk=16 zero bytes`）；v15 已于 2026-12-19 实机越过 v14 的 `_accelerate_entitlement_queries+0x1c`（`_amfi=NULL`，FAR=0x1a0）故障点并达到 `[XNU] exec_process_signature accepted`（`v15/v15_result.txt`；照片无 panic，但无内核阶段日志/用户态界面，不推断 launchd 用户态运行，仍为 mockfs 早期诊断、不计正式验收）。
- 正式构建仍必须使用**任意一台完整 Xcode 的 Mac**（需 `xcodebuild`、`xcrun --sdk iphoneos/macosx`、`lipo`、`codesign`、`ditto`、iPhoneOS SDK，且 iOS 17+ deployment target），或通过 GitHub Actions `.github/workflows/xnu.yml`（本轮已由 `luuuzzzz/UniXNU-fairlady` run 9 成功产出正式 source-only+mockfs+AMFI guard 内核；macOS 脚本已同步 AMFI/ mockfs-fixture 门禁）。Linux VM + osxcross 不能替代；lafa `ci-build` 诊断内核仍仅作诊断，不计入正式验收。

## 与 xnu.yml 的对应关系与差异

- 步骤顺序、命令参数、门禁与 xnu.yml 逐项对应；GHA 的 `actions/checkout` 换成 `git clone --recurse-submodules` / `git submodule update --init --recursive`，`GITHUB_ENV` 换成脚本变量 `TREE`/`UNIXNU_TREE`，`upload-artifact` 换成拷到 `$DIST_DIR` + `tools/build-fairlady-payload.py`。
- 新增的唯一构建语义改动：`board.toml` 的 `["kernel"]` 补了 `"source_only" = true`（lafa、infiniti 的 SM8850 board.toml 都有；fairlady 之前遗漏，导致 `./unixnu build kernel payload` 在 `kernel.build()` 之后进入 `kernel.prelink()` 并抛 `board.toml has no [kernel.prelink]`）。
- xnu.yml 里的 `verify` 步骤（`fetch-fairlady-binaries.py --verify --uefi ../uefi`）在脚本第 4 步原样保留，并在其后新增 mockfs 根文件系统配置断言；脚本在任何门禁失败时立即退出，不写任何绕过。
- 脚本本地未在 macOS 上实测；本地只通过了 `bash -n` 与非 Darwin 拒跑检查。

## 失败时怎么记录（不要绕过 verify）

- 若 `fetch-fairlady-binaries.py --verify` 失败：把终端完整输出与 `uefi/Platforms/OnePlus/fairladyPkg`、`uefi/Binaries/fairlady` 缺失清单原文追加进 `porting.toml` 的 `firmware.findings`；不要删/弱化 `--verify`。
- 若 `./unixnu build kernel payload` 失败：保留并回传 `out/fairlady/logs/actions-build.log`、`kernel-bootstrap.log`、`kernel.log`、`archive-*.log`、`storage-headers.log`。
- 拿到真实 `kernel.macho` 前，不推断 XNU 能否启动；拿到后按 `porting.toml` 里 v12 实机记录模板与分流表（X0–X7：pmap / ADT / DTB / IOKit / 显示黑屏）填写。

## Linux VM 交叉编译（osxcross）静态结论

**结论：Linux VM 无法按仓库现有构建系统产出 fairlady 的 `kernel.macho`；即使装 osxcross + 从 Xcode 提取 SDK 也不可行/不可取。** 依据（对上游 `UniXNU` 检出 @ d9460eb 的静态核对）：

- `scripts/unixnu/kernel.py:77`：`kernel.build()` 开头硬检查 `tool('xcodebuild', ...)` —— Linux 上必然失败；`cli.py:208` 也明确打印 “developed and tested on macOS only; the kernel step needs Xcode”。
- `scripts/build-xnu-4k-baseline.sh`：3 处 `ditto`（L102–104）；`make -C .cache/xnu-work installhdrs SDKROOT=macosx ARCH_CONFIGS=ARM64`（L124–129，依赖 macOS SDK + Apple XNU Makefile 的 Xcode 工具链）；最终 `make -C .cache/xnu-work build SDKROOT=iphoneos ARCH_CONFIGS=ARM64 DEPLOYMENT_TARGET_FLAGS="-miphoneos-version-min=17.0 -DXNU_TARGET_OS_IOS" DEPLOYMENT_LINKER_FLAGS="-Wl,-ios_version_min,17.0"`（L777–781，调用 Xcode 的 clang/ld64 与 iPhoneOS SDK）。
- archive builders 与头文件准备：`build-corecrypto-14.py`（`xcrun nm`、`xcrun --sdk iphoneos clang -target arm64-apple-ios17.0 -isysroot`、`xcrun ar`）、`build-libpthread-kernel.py`（同类 xcrun 调用）、`build-arm-platform.py`（`xcrun ar`）、`prepare-storage-headers.py`（`xcrun --sdk macosx --show-sdk-path`）。仅 `prepare-xnu-source.py` 是纯 GitHub API。
- payload 打包侧可在 Linux 跑：`make-fairlady-adt.py` 是纯 Python；`payload.py` 的 `mformat`/`mcopy`（mtools）可用 apt 安装；`hdiutil`/`diskutil` 只用于 `--skip-setup`/Data seed/userdata（本路线不用）；`llvm-nm` 只在 `native-ufs-root=1` 时检查 `_sheng_pmgr_run`（fairlady 启动参数不含它）；仓库内 `tools/build-fairlady-payload.py` 用纯 Python 的 `mkfat16-image.py`，不依赖 mtools，Linux/Windows 均已验证可打包（只差真实 `kernel.macho`）。
- osxcross 的缺口：它只提供 clang wrapper / ld64 / 从 Xcode 抽取的 SDK 文件，**不提供 `xcodebuild`、`xcrun --sdk iphoneos` 的 Xcode 安装布局语义、Apple 的 `make installhdrs SDKROOT=macosx` 构建行为，也不保证与 XNU Makefile/Xcode project 工具链兼容**；且 iPhoneOS SDK/macOS SDK 是 Apple 专有组件，需要在 Mac 上用 Xcode 抽取并受 Apple 许可约束。当前 VM 还缺 `mtools`、`llvm-nm`（不影响上述结论）。
- 因此 Linux VM 的定位：静态校验、TOML/YAML/脚本检查、payload 打包、取证与文档；**不能**替代 Mac 产出 `kernel.macho`。无 GitHub 账号时的可行路线按优先级为：① 借任意 macOS 跑本脚本；② 用同平台公开的 lafa `ci-build` 内核作**过渡诊断**（见 `docs/fairlady-diagnostic-kernel.md`，非 fairlady 正式构建、不保证启动）；③ 不采用假内核/Android 内核。
## v16 可观测 fixture 与 trustcache sidecar 构建对应（2026-12-19）

- Actions `xnu.yml` 与 `tools/build-fairlady-xnu-macos.sh` 已从 `build-native-user-fixture.py` 切换为 `tools/build-fairlady-observable-fixture.py`：在 macOS 上用 `xcrun clang/ld/vtool/codesign/nm` 生成可观测 `launchd.macho`（marker `V16-USERLAND-OK\n`、`/dev/console`、`exit(22)`）、`launchd-static.macho`、`addresses.json`、`trustcache.bundle/json`、`fixture.json`；verify/门禁断言 marker、`/dev/console`、process_sha256、bundle_sha、cdhash、entries=1、入口 `_start` 与 exit 22，缺任一失败。`test-upstream.py` 已更新为 4 tests OK，`test-adt.py` 为 5 tests OK。
- Actions run 10（50448450388，commit `5d988b7`）fixture 构建失败，`--log-failed` 原文 2,265 B sha256 `51ec4fd6…ee39f` 已写入 `porting.toml`、保存在 `v16/run10-log-failed.txt`；修复为检查汇编源文本字面量（commit `aae4b7a`）后 run 11（50450475146）success，所有 verify 门禁未绕过；artifact `fairlady-xnu-11` 的 `kernel.macho` 21,553,512 B sha256 `dae8688b…2d97`，含 mockfs 与 AMFI guard。
- 手工 macOS 脚本后续打包可给 `tools/build-fairlady-payload.py` 传 `--trust-cache <fixture>/trustcache.bundle`：校验 v2 bundle、复制为 `EFI/UniXNU/Payloads/kernel.macho.trustcache`、给 ADT 增加 `/chosen/memory-map/TrustCache` 16 零占位并做互斥检查；v16 payload `v16/Mu-fairlady-payload-v16.img` 33,554,432 B sha256 `33164390…edfc`，manifest 2,236 B sha256 `fca96b2f…4a41`，ADT 11,360 B sha256 `dd466ea2…5267`，SHA256SUMS 7/7 OK。
- v16 实机（v11 固件 boot→fairlady-uefi→stage→oem ramdisk）主机 0 份 oem log/screenshot，用户拍屏见最新行仍为 `[XNU] exec_process_signature accepted`，未见 marker/exit(22) panic/寄存器；不能证明 EL0 执行，不推断 launchd/userland，仍 `diagnostic_kernel=true`、`official_fairlady_build=false`、不计正式验收。正式 APFS/HFS+ rootfs 仍需 `[kernel.prelink]` + 原始 kernelcache/OS/Data/trustcache 配置与完整 Xcode Mac 构建；下一阶段 v17 无依赖 EL0 探针与 host 捕获窗口改进见 `porting.toml`。


## v17 裸 exit(22) 探针与返回用户态跟踪构建对应（2026-12-19）

- 新增上游 XNU patch `patches/xnu/zzzzzzz-fairlady-userland-return-trace.patch`（1,388 B sha256 `a3e0de526551ee41eb8f9f27f984109b0ed29df3c527439ca1860249ce830faf`），并加入 `scripts/build-xnu-4k-baseline.sh` LATE_PATCH 列表：`bsd_init.c` 在 `load_init_program(p)` 后打印 `v17 load_init_program returned`；`ast.c` include `boot_progress.h`，在 `bsd_ast(thread)` 后打印 `v17 ast_taken_user bsd_ast returned`、`ast_taken_user()` 返回 locore 前打印 `v17 ast_taken_user return_to_user`；`sleh.c` `thread_exception_return` 调 `arm64_thread_exception_return` 前打印 `v17 thread_exception_return enter`。bootstrap pass `XNU_BOOT_PROGRESS=0` no-op、不链接 BootProgress archive，最终 pass 真调用，未改 `locore.s`。
- `drivers/BootProgress/BootProgress.c` 新增 `boot_progress_user_breakpoint`（stage `v17 EL0 breakpoint (BRK)`）、`boot_progress_user_abort`（stage `v17 EL0 abort`）、`boot_progress_exit`（stage `v17 proc_exit observed`，打印 `[XNU] v17 proc_exit pid N exit status 22 raw status … namespace … code …`）；内核字符串/符号验证见 `porting.toml` 与 `tools/build-fairlady-xnu-macos.sh` 门禁。
- `tools/fairlady-userland-probe.S` 重写为无依赖裸探针：`mov x0,#22; mov x16,#1; svc #0x80; brk #0x17; _checkpoint: b _checkpoint`；`build-fairlady-observable-fixture.py` 校验 marker `V17-EL0-EXIT-22\n`、入口 16 字节 `c00280d2300080d2011000d4e00220d4`、无 `/dev/console`，生成 fixture `launchd.macho` 51,440 B sha256 `90b0fb52…bdb64`、cdhash `c26636e2…fa5a`、trustcache.bundle 56 B `3e9ffcb8…f3e7`。
- `.github/workflows/xnu.yml` verify 步骤改名 `Verify source-only AMFI guard and v17 return trace`，断言 patch/marker/顺序与 kernel 字符串；fixture 步骤改名 `Build the signed v17 raw-exit22 mockfs root fixture` / `Verify v17 raw-exit22 mockfs fixture`，解析 `__TEXT` 入口并断言入口 16 字节；`tools/build-fairlady-xnu-macos.sh` 同步门禁；`scripts/test-upstream.py` 测试改名 `test_v17_raw_exit22_fixture_trace_and_trustcache_contract`。
- Actions run 12（50455707044，commit `6e53f31357c94fe895b46f760eb580d331cd5aa2`，24m12s）success；kernel.macho 21,553,512 B sha256 `9e2f68e3…cdd59`；v17 payload 33,554,432 B sha256 `30ac5c68…c618`，manifest 2,184 B sha256 `316e00ad…6d1c6`；payload-root `SHA256SUMS.txt` 7/7 OK。
- 实机（v11 固件，boot → fairlady-uefi → stage → oem ramdisk）拍屏硬证据：`initproc failed to start — no exit reason available — (signal 0, exit status 22 )`，`last stage: v17 proc_exit observed`，RECENT STAGES 含 accepted → load_init_program returned → ast_taken_user bsd_ast returned ×2 → ast_taken_user return_to_user ×2 → proc_exit observed；caller `_proc_exit.cold.1+0x0`；无异常转储（`No fatal exception recorded before this panic`）。证明最小 mockfs EL0 探针执行裸 `exit(22)`；仍是 `diagnostic_kernel=true`、`official_fairlady_build=false`，不证明 launchd/正式 userland，不计正式验收。完整证据见 `v17/` 与 `porting.toml`。
