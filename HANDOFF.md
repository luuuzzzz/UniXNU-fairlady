# HANDOFF — fairlady (OnePlus 15T / PLZ110 / SM8850) v68 停点（CI 阻塞，未实机）

更新时间：2026-12-22 20:35 UTC · 实现 commit `bcc1e95c36fddf9d172d809288b995cbb5980166`（分支 `bringup/m0-build-chain`，fork `luuuzzzz/UniXNU-fairlady`）；本轮文档/记录归档提交见 `git log -1 --format=%h`。

## 1. 当前停点（v68 代码已推送，CI runner 阻塞，未产出内核/payload）

- **状态**：v68 补丁与门禁已实现、静态检查通过、推送到 fork；`firmware.yml` 成功，但 `xnu.yml` 自 2026-12-22 17:05 UTC 起持续没有获得 GitHub hosted macOS runner，主分支和所有临时分支全 queued 或 `failure(cancelled, steps=[])`（runner-not-acquired，非代码/配置/门禁问题）。**v68 未构建出内核，未组装 payload，未做 RAM-only 实机。设备最后实测仍是 v67，屏幕为 `V31 LOGO MODE` 占位，不是锁屏/桌面，触控未验证。**
- **实现 commit**：`bcc1e95c36fddf9d172d809288b995cbb5980166`（3 files，+497）：
  - `xnu12377/patches/0029-fairlady-v68-mg-cache-preseed.patch` 442 行 / 12,127 B，SHA-256 `1e47f21b6018a8a7f6f55068c83e59a156193b9b8ceb86d60141812bb49a316e`。
  - `tools/build-fairlady-xnu12377.sh`（0029 guard/apply/V68 marker gates）。
  - `.github/workflows/xnu.yml`（0029 文件/marker 与 built-binary V68 gates）。
- **v68 最小假设/方案**：在 `kern_exec.c` 的 `load_init_program` 中，于 `fairlady_v54_prepare_owner_data()` 后、exec `/sbin/launchd` 前调用 `fairlady_v68_prepare_mg_cache()`，向 RAM-only APFS Data 写入：
  `/private/var/containers/Shared/SystemGroup/systemgroup.com.apple.mobilegestaltcache/Library/Caches/com.apple.MobileGestalt.plist`
  8806 B XML（`CacheVersion=23G90`、`CacheUUID=89FC2129-F3A9-4A89-A692-030004C25826`、`CacheExtra={}`、`CacheData` 6309 B 中 slot 458 `main-screen-scale` float `3.0` 且 valid=1）。写入后 close、FREAD 重开、size=8806、前 16 B `<?xml version=` 读回校验；phase 1..5 遥测；v61 note 追加 ` V68=<ok>,<err>,<phase>,<file_size>,<readback>`；独立 live ring `V68 W68=<ok> e=<err> p=<phase> b=<bytes> s=<size> r=<readback>`（stage 6840）。
- **静态门禁**（`v68/static-checks.log` 747 B SHA-256 `485821a17907597e50f63247a767c7bb763ae75cee63071cdc8f4bd1d68804c4`）：`bash -n` OK；PyYAML safe_load `xnu.yml` OK；17 项 marker/gate 全 OK；`git diff --check` OK；C 单测 6309 B raw→21 块 base64 8412 B 与 Python b64 一致；v61 note 追加后最坏约 1006 B < 1024 B（静态，未编译实测）。
- **v68 静态取证要点**：
  1. MG 表 `0x1f1e4be38` stride160：`main-screen-scale` idx562 flags `0x000c` cache_idx `0x01ca`(458) type7(float) getter `0x1b22b1c24`；`screen-parameters` idx918 flags `0x000e` cache_idx `0x01cb`(459) type1(CFData) getter thunk `0x1b22cabac`→`0x1b22ba89c`。旧混淆串 `SNfDJgQFV2Xj7+WnozcJPw`（cstr `0x1b231c187`）**不是** `main-screen-scale` 实际来源；`screen-parameters` 实际 key 串 `oBbtJ8x+s1q0OkaiocPuog`（cstr `0x1b231963d`，CFString `0x1f1ead7c0`）。
  2. MG loader `0x1b22a9c44` 校验：根 `CacheExtra` 非空（`9UCjT7Qfi4xLVvPAKIzTCQ`）；`CacheVersion` CFEqual `23G90`；`CacheUUID` CFEqual `89FC2129-F3A9-4A89-A692-030004C25826`；`CacheData` len `0x18a5`(6309)；`memcpy` 到 `0x1eccf0000+0xe18`；`0x1b22f2eb4` 清 flags bit3==0 或 type mask `0x71f`（保留 type7 slot458）→loaded=1。`__MGWriteCache 0x1b22f2240` 掩码 `0x71f` 不含 type7；`__MGRebuildCache 0x1b22f2b94` 经 `0x1b22af4e4` 返回1 跳过重建。运行时是否覆盖 plist 仍待实机。
  3. `CADisplayMode -[CADisplayMode preferredScale] 0x183f47ef8`：私有槽非0返回，否则 bit4 读 `main-screen-scale`，`MGGetFloat32Answer` 返回0.0 则 preferredScale=0。FBSDisplayMode validity：`preferredScale==0` 且主屏 scaleOverride=0.0 时必失败（`brk @0x1a473ed60`）；`preferredScale=3` 走非零分支应通过，`1206x2622` 不需等于 `1216x2640`。boot args 保持 v67：`-v serial=0 debug=0x14e cpus=1 kt_fixed_zones=240 sheng-data-persist=2 -no_slto_panic native-ufs-root=1 native-ufs-diagnostics=1 fbwidth=1206 fbheight=2622 fbpitch=460`。
  4. 显示端：annibale `MiniIOMobileFramebuffer.cpp` `gFBScale=0` 默认，仅 `!=0&&!=3` 改写 `/chosen display-scale` 和 `/product artwork-scale-factor`；`publishModes()` 无独立 scale/display mode 发布；`MiniFramebufferUserClient.inc` 无 GetScale。

## 2. CI 状态（截至 2026-12-22 20:32Z）

| run | workflow / 分支 | 结果 |
| --- | --- | --- |
| `51118044397` | `firmware.yml` / push `bcc1e95` | **success** 17:05:16Z→17:10:27Z（5m11s）；artifact `fairlady-uefi-67` 1,492,616 B（id 17572811770）；裸 FD `v68/gh-firmware-51118044397/fairlady-uefi-67/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd` 3,145,728 B SHA `7c5cfbe2106dd9f318faf17d71fa7e81c5dbf2754e2cc558707f6a48a7e49cba`；固件源码未改，boot image 沿用 v67 `2de26c5d...f13d0`（`v68/Mu-fairlady-v68.img`） |
| `51118088020` | `xnu.yml` / `bringup/m0-build-chain` | 17:05:28Z queued 0 steps，17:18:32Z 手动 cancel（capacity） |
| `51121063703` | `xnu.yml` / `bringup/m0-build-chain` / `bcc1e95` | 17:18:39Z created；attempt 1..5 均 15min runner-not-acquired failure（job cancelled steps=[]）；20:32Z attempt 11 queued |
| `51136668159` | `xnu.yml` / `ci/v68-macos15-arm64` / `ffaec9b`（仅 runs-on macos-15） | attempt 1..2 failure（cancelled 0 steps），之后自动重排；20:32Z attempt 8 queued |
| `51136949088` | `xnu.yml` / `ci/v68-macos14-arm64` / `ab04e33` | 18:31:24→18:31:27Z 立即 cancelled（0 steps） |
| `51137507817` | `xnu.yml` / `ci/v68-macos13` / `7286a32` | 18:33:58Z queued→18:56:46Z 手动 cancel（>20min 无 runner） |
| `51138885676` / `51140104574` / `51142383185` / `51143561690` / `51145814337` | `xnu.yml` / `ci/v68-intel-b/c/d/e/f`（headSha `bcc1e95`） | 全部 queued/failure 0 steps；20:32Z b attempt7 failure、d attempt6 queued、f attempt5 queued、c/e failure（cancelled 0 steps） |
| `51160338956` | `xnu.yml` / `ci/v68-macos26`（runs-on macos-26） | 20:20:48Z dispatch；20:32Z attempt1 queued 0 steps |

- 根因：所有失败 job `conclusion=cancelled`、`steps=[]`，annotation `The job was not acquired by Runner of type hosted even after multiple attempts`；fork 为 public repo，Actions 配额不是原因；githubstatus API `Actions operational`；属 hosted runner 基础设施/容量问题。
- watcher：`v68/ci-watch.sh`（未提交临时脚本）后台每 25s 轮询 6 个 run（含 macos26），自动 rerun cancelled 0-step；日志 `v68/ci-watch.log`；成功退出 42，真实编译失败（steps>0）退出 43，超时退出 44。旧 watcher 日志止于 20:20:20Z iter72，已于 20:35:12Z `setsid nohup` 重启（PID 1173，PID 文件 `v68/ci-watch.pid`），日志追加不截断。若 watcher 消失以 `gh run list/view` 现状为准。
- 元数据：`v68/ci/firmware-51118044397*.json`、`xnu-51121063703-attempt{1..5}{,-jobs}.json`、`final-xnu-{51121063703,51160338956,51138885676,51142383185,51145814337,51136668159}{,-jobs}.json`。

## 3. 当前 v68 产物与未产出项

- 已有：`v68/Mu-fairlady-v68.img` 3,313,664 B SHA `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`；裸 FD（见 §2）；`v68/run-v68.ps1` 11,841 B SHA `59487fe210e1137988710df41ab37e4610073ea8f033f155ad6986a85aa6bace`（payload 期望 SHA **仍为占位 `__PAYLOAD_SHA256__`，不得运行**）；`v68/payload-root/`（kernel 仍复制自 v67）；`v68/static-checks.log`；`v68/evidence-v68/runtime/runtime_result.json`（阻塞态，`device_runtime_tested=false`）；`v68/evidence-v68/runtime/v68-runtime-manifest.csv`；`v68/manifest-v68.json`；`v68/SHA256SUMS-v68.txt`；文档 `docs/2026-12-22-v68-mg-cache-preseed.zh.md`；porting.toml 已追加 v68 条目。
- **未产出**：`v68/kernel-v68.macho`、`v68/kernel-v68.json`、`v68/Mu-fairlady-payload-v68.img`、`v68/payload-v68.json`、`v68/verify-v38-payload.log`、`v68/payload-build.log`、v68 实机 raw/runtime/windows 证据、5 张截图（未实机）。
- boot image 策略：`bcc1e95` 未改 `uefi-overlay/**` 或 firmware workflow，firmware 源码未变；v68 firmware artifact 裸 FD 与 v67 不同（构建非确定性/提交元数据）但无证据需重打 boot image，沿用已验证 v67 boot image。

## 4. 下一步（CI 恢复后立即执行，先静态后实机，最多一次 RAM-only）

1. 任一 xnu run 获得 runner 并成功：核对成功分支/headSha（主分支 `bcc1e95` 或临时 arm64`ffaec9b`，仅 workflow `runs-on` 行不同），下载 artifact 得到 `v68/kernel-v68.macho` + `v68/kernel-v68.json`（不手改资格）。
2. 组装 + 验证 payload（注意 `--ramdisk-name owner-data-44gib.dbr` 必带；v67 用 `--size-mib 160`）：

```bash
cd /home/user/build/unixnu-fairlady
python3 tools/build-fairlady-payload.py --kernel v68/kernel-v68.macho \
  --payload-root v68/payload-root --output v68/Mu-fairlady-payload-v68.img \
  --manifest v68/payload-v68.json \
  --ramdisk v37/data-seed/owner-data-44gib.dbr --ramdisk-name owner-data-44gib.dbr \
  --trust-cache v33/fairlady-trustcache.bundle --size-mib 160
python3 tools/verify-v38-final-payload.py --payload v68/Mu-fairlady-payload-v68.img \
  --manifest v68/payload-v68.json --board board.toml --kernel v68/kernel-v68.macho
```

3. `verify-v38-final-payload.py` 必须 `"verified": true`；替换 `v68/run-v68.ps1` 的 payload 期望 SHA-256（当前占位）并重算脚本哈希；更新 runtime_result/manifest/SHA256SUMS/docs/porting/HANDOFF；VM→Windows 同步并逐文件 SHA-256 MATCH。
4. Windows 单次 RAM-only 实机（最多一次；无 flash/erase/写盘），观察：
   - `V68=<ok>,<err>,<phase>,<file_size>,<readback>` 与 `W68=<ok> e=<err> p=<phase> b=<bytes> s=<size> r=<readback>`（目标 phase=5、size=8806、readback 成功）；
   - SpringBoard/chronod `FBSDisplayMode` 断言是否消失、preferredScale 是否 0→3、文本是否变 `(1206x2622/3)`；
   - 屏幕是否从 `V31 LOGO MODE` 切到真实 SpringBoard/BackBoard 渲染；未目视前不得写已进桌面/触控可用；
   - 若仍断言/缓存校验失败，归档新 `(wxh/scale)`、err/phase/readback 后再评估下一最小修复，不盲跑。
5. CI 若继续无 runner：保持不绕门禁、不手改 kernel/payload、不写盘、不无产物上机；记录为基础设施阻塞。

## 5. 硬约束（继续有效）

1. 不写 UFS/GPT、不重分区、不重写 unixnu/NVRAM、不 flash/erase、不持久化 set_active（除非用户明确批准回滚）。
2. 不改厂商 PE32；不手改 `kernel.json`/`payload.json` 资格；不跳过/弱化任何 fail-closed 门禁；失败日志原样归档。
3. 每轮先静态核对/反汇编 + CI 成功，最多一次 RAM-only 实机；未实机观察前不得写已进锁屏/桌面/触控可用。
4. VM 是唯一 Git 真源（只推 fork `https://github.com/luuuzzzz/UniXNU-fairlady.git`，`origin` 为 gh-proxy 上游不要推）；大文件（img/macho/zip/bmp/jpg/evidence）不入 Git；双端同步逐文件 SHA-256 MATCH。
5. 自动暂停：需用户物理强重启/插机/进 bootloader/拍屏；需改 GPT/写 UFS/set_active；需改 PE32/绕门禁；已进真实锁屏需目视确认。

## 6. 路径索引（VM repo `/home/user/build/unixnu-fairlady`）

- 文档：`docs/2026-12-22-v68-mg-cache-preseed.zh.md`。
- 记录：`porting.toml`（device.summary + firmware findings/completion/limits/next_action/evidence v68 条目）、`HANDOFF.md`。
- 阻塞态运行记录：`v68/evidence-v68/runtime/runtime_result.json`；manifest：`v68/evidence-v68/runtime/v68-runtime-manifest.csv` 与 `v68/manifest-v68.json`。
- CI 日志/元数据：`v68/ci-watch.log`、`v68/ci-watch.sh`、`v68/ci/*.json`。
- 上一轮 v67 证据（仍是设备最后一次实机）：`v67/evidence-v67/{raw/v67,runtime,windows/v67}`；v67 文档 `docs/2026-12-22-v67-getproperties-and-rotation-telemetry.zh.md`；v67 截图与实机细节见该文档/HANDOFF 历史提交。
- 临时分支（fork，未清理）：`ci/v68-macos15-arm64`、`ci/v68-macos14-arm64`、`ci/v68-macos13`、`ci/v68-macos26`、`ci/v68-intel-b/c/d/e/f`；清理可用 `git push fork --delete <branch>`，先确认无需继续重排。