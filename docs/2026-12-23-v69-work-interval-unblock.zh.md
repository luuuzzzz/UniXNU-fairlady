# v69：授予 PRIV_WORK_INTERVAL 并软失败 CA_CLIENT work interval（2026-12-23）

## 阶段与假设

- 当前阶段：阶段 B（真实 UI 与基础用户态稳定）；v68 已消除 v67 的 `FBSDisplayMode cannot be configured as requested` 断言，但 SpringBoard/backboardd/chronod 仍早退，屏幕为黑底白色 spinner 占位，不是锁屏/桌面，触控未验证。
- 本轮假设：iOS 26.6.2 用户态 UIKit/CoreAnimation 把 work interval 创建失败（`PRIV_WORK_INTERVAL` 被拒，或 `CA_CLIENT` 因非 app task/重复创建被硬拒）视为编程错误并 abort（参考实现原文 “Failed to create work interval”）。v68 的 `backboardd` SIGABRT 与 SpringBoard 早退至少部分可由该路径解释，但不宣称已由实机确认；v69 先最小消除该硬失败并加只读遥测，由单次 RAM-only 实机检验。

## 静态定位（本仓匹配版 xnu-12377.121.6 源码）

1. `bsd/kern/kern_priv.c::priv_check_cred()`：先 `mac_priv_check`，再判断 uid==0，最后 `mac_priv_grant`；无 `PRIV_WORK_INTERVAL` 特判。SpringBoard/backboardd/chronod 非 root，且 fairlady 的 MAC/私权策略未授予该 priv，`work_interval_ctl(CREATE2)` 返回 `EPERM`。
2. `bsd/kern/sys_work_interval.c::work_interval_ctl()`：`WORK_INTERVAL_OPERATION_CREATE2` 在 copyin 后立刻 `priv_check_cred(..., PRIV_WORK_INTERVAL, 0)`，失败直接返回 error；`kern_work_interval_create()` 返回 `KERN_FAILURE` 被转成 `EALREADY`，其他非成功（包括 `KERN_NOT_SUPPORTED`）被转成 `EINVAL`，`KERN_RESOURCE_SHORTAGE` 才转 `ENOMEM`。
3. `osfmk/kern/work_interval.c::kern_work_interval_create()`：`WORK_INTERVAL_TYPE_CA_CLIENT` 分支在非 macOS 构建中，`!task_is_app()` 直接 `return KERN_NOT_SUPPORTED`；`task_set_ca_client_wi(creating_task, true) == false` 直接 `return KERN_FAILURE`。`WORK_INTERVAL_FLAG_IGNORED` 定义于 `bsd/sys/work_interval.h:155` (0x20)，可供软失败创建真实但被忽略的 work interval。
4. 参考仓 `ref-dataalive/xnu/patches/0064-sweet-priv-work-interval.patch` 注释明确：非 root 进程权限由 MAC 策略给出，`work_interval_create(CA_CLIENT)` 需要 `PRIV_WORK_INTERVAL`，拒绝会导致 SpringBoard “Failed to create work interval”。`HackiOS-Ace5-lab/xnu/files/bsd/kern/kern_minimac.c` 的 `minisandbox_priv_grant()` 对 `PRIV_WORK_INTERVAL` 无条件返回 0。上游 `.cache/...-21d7dcca5a0e/patches/xnu/native-priv-work-interval.patch` 在 `priv_check_cred()` 策略前直接授予 `PRIV_WORK_INTERVAL`；`native-work-interval-soft-fail.patch` 把非 app CA_CLIENT 和第二次 CA_CLIENT 创建改为设置 `WORK_INTERVAL_FLAG_IGNORED` 并成功返回。
5. 本仓 v68 前对 `PRIV_WORK_INTERVAL|kern_work_interval_create|work_interval_ctl|Failed to create work interval` grep 全 0 命中，确认 fairlady 内核尚未包含任何 work interval 授权或软失败修复。

## v69 最小修改

- 新补丁 `xnu12377/patches/0030-fairlady-v69-work-interval.patch`（基于匹配版 xnu-12377.121.6 源码形成，`git apply --check` 通过）：
  - `bsd/kern/kern_priv.c::priv_check_cred()`：在 MAC 策略评估之前加入 `if (priv == PRIV_WORK_INTERVAL) return 0;`，只放开这一个 priv，其他权限/MAC 检查不变。
  - `osfmk/kern/work_interval.c::kern_work_interval_create()`：非 app 的 CA_CLIENT 不再 `return KERN_NOT_SUPPORTED`，改为 `create_flags |= WORK_INTERVAL_FLAG_IGNORED` 后继续创建；`task_set_ca_client_wi()` 返回 false 时不再 `return KERN_FAILURE`，同样置 `WORK_INTERVAL_FLAG_IGNORED` 软失败。该行为与参考 native-PC soft-fail 补丁一致。
  - `bsd/kern/sys_work_interval.c`：仅日志遥测，不改变返回值；在 CREATE2 的权限拒绝和 `kern_work_interval_create()` 返回后调用 `fairlady_early_log_event(669U, ...)`，只记录名字前缀匹配 `SpringBoard`/`backboardd`/`chronod` 的进程或任意错误，标签格式 `WI<phase> <name6><pid> f<flags> e<err> k<kret>`（≤31 字节，不编码到早期屏幕，不覆盖 v58/v68 阶段文字）。
- `tools/build-fairlady-xnu12377.sh`：新增 0030 补丁防重复/半应用检查、`git apply`、源码标记检查（含 `WORK_INTERVAL_FLAG_IGNORED` 两个赋值分支计数），保留既有全部 fail-closed 门禁。
- `.github/workflows/xnu.yml`：新增 patch 0030 内容与 build script 标记静态检查，以及构建后 `out/fairlady/xnu12377/src/...` 中 `kern_priv.c` / `sys_work_interval.c` / `work_interval.c` 标记断言，防止补丁未落地或只落一半。
- 代码提交：`5173b8fc0a4fa8980990b231ea2889b7a46a9c83`（VM `bringup/m0-build-chain`，fork 已推送；前序 `e26f0b4` 已取消旧排队 run）。

## 构建与验证（完成后回填）

- Actions xnu run：`51204604005`（queued，macos-15-intel；旧 run 51204342707 已取消）。
- 尚未实机；`device_runtime_tested=false` 保持，未手改 kernel.json/payload.json 资格。
- 硬约束保持：不改 GPT/UFS/unixnu/NVRAM，不 flash/erase，不持久化 set_active，不改厂商 PE32，不跳过门禁；未进入真实锁屏/桌面之前不声称锁屏/桌面或触控可用。