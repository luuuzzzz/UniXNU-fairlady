# v62：ADT 增补显示元数据（display-scale=3 / display-rotation=0 / artwork-scale-factor=3）

日期：2026-12-22（Asia/Shanghai）
基线：v61（kernel SHA-256 `5def4b2c...7ed6`），v61 已实机取证 SpringBoard `FBSDisplayMode cannot be configured as requested : <FBSDisplayMode: ... (1125x2436/0)>`，静态定位 `preferredScale=0` 来自 MobileGestalt `screen-parameters` / `/chosen/display-scale` 路径。

## 1. 假设与修改
- 假设：ADT `/device-tree/chosen` 缺 `display-scale` / `display-rotation`，`/device-tree/product` 缺 `artwork-scale-factor`，导致 `FBSDisplayMode` 的 `preferredScale=0`。
- 修改：
  - `board.toml` `[payload.adt.chosen.u32]` 增加 `display-scale = 3`、`display-rotation = 0`；
  - `scripts/make-fairlady-adt.py` 在 `/product` 增加 `artwork-scale-factor = 3`；
  - `scripts/test-adt.py` 增加断言。
- 约束：不修改厂商 PE32、不改 `kernel.json`/`payload.json` 资格、不绕过门禁；仅复用 v61 kernel 重建 payload，做一轮 RAM-only 实机。

## 2. 构建与静态核对
- commit：`73e52efede8f27cb3c557e8677de663015a799d7`（v62）；v62 复用 v61 kernel，无 v62 Actions 内核构建。
- payload：`v62/Mu-fairlady-payload-v62.img` 167,772,160 B SHA-256 `6a4174fcba2f401e198f78dd6caa989b38f959d26d381661129848ab32fe3605`；`verify-v62.log` `verified:true`。
- ADT：11,724 B SHA-256 `bf95749c782c095f1266b4d8f6190577210ecd85d6fffa2844d59d8d02248255`；解码确认 `/chosen/display-scale=03000000`、`display-rotation=00000000`，`/product/artwork-scale-factor=03000000`。
- 固件：`v62/Mu-fairlady-v62.img` 3,313,664 B SHA-256 `2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0`。
- 本地门禁：`tomllib` 解析 `board.toml`、`yaml.safe_load` 解析 `xnu.yml` 通过；`validate_fairlady_config.py` PASS；`test-adt.py` 6 tests OK；`test-upstream.py` 6 tests OK。

## 3. 实机结果（v62，单轮 RAM-only）
- 时间：2026-12-22 12:46:23–12:49:24 Asia/Shanghai；`fastboot boot` 0.265 s → `fairlady-uefi` 27.3 s → `stage` 4.771 s → `oem ramdisk` 0.035 s。
- 采集：93 份 live-log（2.0–119.2 s）、8 对 BMP/JPG（1216×2640）、`fastboot_v62.log`、`host-run-v62.log`、`run-v62.ps1`。
- 最终日志：`owner=1 heartbeat=31298 stage=645 stage_count=1457 panic=0 fault=9946 banner=0`；`substage=1 sub_count=0 label=S6.28 AMFI Q6 launchd_cache_loader 1`；`stage_label=S6.30 EX 298 0 xpcproxy`。
- `panic_reason=V61BRK v60done=1 name=SpringBoard pid=120 esr=f2000000 pc=1af96ad60 lr=1af96ad60 ... msg=FBSDisplayMode cannot be configured as requested : <FBSDisplayMode: 0x1019348c0; infxinf@0x (1125x2436/0) 60Hz sRGB SDR>`。
- 运行期 120 s 无 XNU panic，末尾正常收到 `oem reboot` 并回 ADB（`REMOTE REBOOT OBSERVED`）。
- 截图：`v62_screen_085_108p9s.jpg` 目视仍为黑底苹果标+白色进度条，底部 `V31 LOGO MODE S6.45 S6.27 SIGS_OK`，非锁屏/SpringBoard，触控未验证。

## 4. 结论与下一步
- 结论：**仅增加 ADT 显示属性未使 `preferredScale` 从 0 变 3**，SpringBoard 仍在 `FBSDisplayMode` 断言退出；`(1125x2436/0)` 不变。
- 阻塞点：尚不能确定是 (a) MobileGestalt 进程内缓存先返回 0、(b) 用户态 libIOKit 默认 main port/path 解析失败、(c) MACF/属性查找/序列化失败，还是 (d) getter 其他路径问题。
- 下一步 v63：内核侧在 `is_io_registry_entry_from_path` / `is_io_registry_entry_get_property_bin_buf` 加无侵入计数与最后现场（`FairladyV63State`），并在 `V61BRK` note 中追加 `V63 pT/pB/p0/pE/qT/qM/qX/qD/qN/qS/...` 诊断字段；一次实机区分上述四种情况，不改 IOKit 返回语义。

## 5. 归档
- `v62/evidence-v62/runtime_result.json`（SHA-256 `cd9ddb7f50bf2a2ee84527479b5c91bbece23b1e6e2f294c26f87b15259c2c05`）
- `v62/evidence-v62/v62-runtime-manifest.csv`（SHA-256 `2197c81ce0e493aa31b4ee67f20c61a0ef928f5bce642794f354513091d350a7`）
- `v62/evidence-v62/v62-evidence-runtime.zip`（694,445 B，SHA-256 `1a302db7a2871c049e12a455edcfaa924369ee00368e97002069b40d4abe1856`）
- `v62/evidence-v62/v62-raw-evidence.zip`（685,094 B，SHA-256 `8ffd61910302386a060a71caeef28ddba04f6dcb350507f8cfd83871433e186c`）