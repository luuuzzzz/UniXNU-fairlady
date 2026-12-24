#!/bin/bash
# Build Apple xnu-12377.121.6 (Darwin 25.6.0, 0 Apple kexts) with the pinned
# annibale xnu26 overlay, then apply the fairlady overlay (GOP Apple logo +
# NativeUfs three board patches) and emit out/fairlady/kernel/kernel.macho.
set -euo pipefail
REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
WORK=${WORK:-$REPO/out/fairlady/xnu12377}
ANNIBALE_KERNEL=${ANNIBALE_KERNEL:-$WORK/annibale-kernel}
IOSTORAGE_FAMILY=${IOSTORAGE_FAMILY:-$WORK/IOStorageFamily}
SRC=${XNU26_SRC:-$WORK/src}
export XNU26_ROOT="$ANNIBALE_KERNEL"
export XNU26_SRC="$SRC"
export XNU26_DEPS=${XNU26_DEPS:-$WORK/deps/26}
LOG=$REPO/out/fairlady/logs/actions-xnu12377-build.log
VERIFIED_ROOT_INPUTS=${VERIFIED_ROOT_INPUTS:-$REPO/out/fairlady/verified-root}
mkdir -p "$(dirname "$LOG")" "$REPO/out/fairlady/kernel" "$WORK/bin"

# v38: verify the owner-signed VerifiedRoot policy inputs and public anchor before touching the tree.
python3 "$REPO/tools/verify-verified-root-inputs.py" --assets-dir "$VERIFIED_ROOT_INPUTS" 2>&1 | tee -a "$LOG"

# annibale's xnu26 Makefile calls nproc (Linux utility absent on macOS).
if ! command -v nproc >/dev/null 2>&1; then
  cat > "$WORK/bin/nproc" <<'SH'
#!/bin/sh
sysctl -n hw.ncpu
SH
  chmod +x "$WORK/bin/nproc"
  export PATH="$WORK/bin:$PATH"
fi

run_logged() {
  echo "+ $*" | tee -a "$LOG"
  "$@" 2>&1 | tee -a "$LOG"
}

run_logged bash "$ANNIBALE_KERNEL/xnu26/deps-macos.sh" --stage1

# annibale's build-macos.sh re-syncs $ANNIBALE_KERNEL/xnu/files and xnu26/files into
# $SRC on every invocation when contents differ.  Files that override a file shipped
# by annibale's xnu/files (v26 minicrypto mc_ce_arm64.c / mc_digests.c) must therefore
# be staged into the second overlay directory (xnu26/files), which build-macos.sh
# copies last.  This only touches the ephemeral out/fairlady build workspace.
mkdir -p "$ANNIBALE_KERNEL/xnu26/files/osfmk/minicrypto"
cp "$REPO/xnu12377/files/osfmk/minicrypto/mc_ce_arm64.c" \
   "$ANNIBALE_KERNEL/xnu26/files/osfmk/minicrypto/mc_ce_arm64.c"
cp "$REPO/xnu12377/files/osfmk/minicrypto/mc_digests.c" \
   "$ANNIBALE_KERNEL/xnu26/files/osfmk/minicrypto/mc_digests.c"
echo "+ staged v26 minicrypto overrides into $ANNIBALE_KERNEL/xnu26/files/osfmk/minicrypto" | tee -a "$LOG"

# v47: annibale's xnu/files ships bsd/miscfs/apfs/apfs_vnops_write.inc and build-macos.sh
# re-syncs it over $SRC on every invocation.  Stage the fairlady-patched copy into the
# second overlay (xnu26/files, copied last) so FSIOC_KERNEL_ROOTAUTH is acknowledged by
# the APFS vnode ioctl after VerifiedRoot has authenticated every served UFS block.
mkdir -p "$ANNIBALE_KERNEL/xnu26/files/bsd/miscfs/apfs"
cp "$REPO/xnu12377/files/bsd/miscfs/apfs/apfs_vnops_write.inc" \
   "$ANNIBALE_KERNEL/xnu26/files/bsd/miscfs/apfs/apfs_vnops_write.inc"
if ! grep -q 'FAIRLADY XNU V47 ROOTAUTH' "$ANNIBALE_KERNEL/xnu26/files/bsd/miscfs/apfs/apfs_vnops_write.inc" ||
   ! grep -q 'case FSIOC_KERNEL_ROOTAUTH:' "$ANNIBALE_KERNEL/xnu26/files/bsd/miscfs/apfs/apfs_vnops_write.inc"; then
  echo "BLOCKED: v47 APFS ROOTAUTH overlay missing from xnu26/files" >&2
  exit 1
fi
echo "+ staged v47 APFS ROOTAUTH override into $ANNIBALE_KERNEL/xnu26/files/bsd/miscfs/apfs" | tee -a "$LOG"

# v49: annibale's apfs_vfsops.c registers kern.apfs_synthetic without CTLFLAG_KERN.
# kernel_sysctlbyname() from bsd_init is rejected by sysctl_root (EPERM) unless the
# leaf carries CTLFLAG_KERN; stage the fairlady copy into xnu26/files (copied last).
cp "$REPO/xnu12377/files/bsd/miscfs/apfs/apfs_vfsops.c" \
   "$ANNIBALE_KERNEL/xnu26/files/bsd/miscfs/apfs/apfs_vfsops.c"
if ! grep -q 'FAIRLADY XNU V49 SYNTH_SYSCTL' "$ANNIBALE_KERNEL/xnu26/files/bsd/miscfs/apfs/apfs_vfsops.c" ||
   ! grep -q 'CTLFLAG_KERN | CTLFLAG_LOCKED' "$ANNIBALE_KERNEL/xnu26/files/bsd/miscfs/apfs/apfs_vfsops.c"; then
  echo "BLOCKED: v49 APFS synthetic sysctl overlay missing from xnu26/files" >&2
  exit 1
fi
echo "+ staged v49 APFS synthetic-sysctl override into $ANNIBALE_KERNEL/xnu26/files/bsd/miscfs/apfs" | tee -a "$LOG"

if [ ! -d "$SRC/.git" ]; then
  run_logged bash "$ANNIBALE_KERNEL/xnu26/apply.sh" "$SRC"
  cp -a "$REPO/xnu12377/files/." "$SRC/"
  # IOStorageFamily public headers + IOBlockStorageDevice.cpp (pinned e45fbe30)
  mkdir -p "$SRC/iokit/IOKit/storage" "$SRC/bsd/dev/fairlady"
  cp "$IOSTORAGE_FAMILY"/*.h "$SRC/iokit/IOKit/storage/"
  cp "$IOSTORAGE_FAMILY/IOBlockStorageDevice.cpp" "$SRC/bsd/dev/fairlady/IOBlockStorageDevice.cpp"
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0001-fairlady-boot-logo-and-nativeufs.patch"
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0002-fairlady-v20-early-screen-markers.patch"
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0003-fairlady-v21-early-vm-markers.patch"
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0004-fairlady-v22-early-vm-diag.patch"
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0005-fairlady-v23-early-vm-alias.patch"
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0006-fairlady-v24-post-vm-markers.patch"
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0007-fairlady-v27-fault-regs-markers.patch"
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0008-fairlady-v28-fault-attrs-slot-guard.patch"
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0009-fairlady-v29-sm8850-display-s6-markers.patch"
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0010-fairlady-v30-root-markers-logo-clean.patch"
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0011-fairlady-v31-post-mount-platform-guard.patch"
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0012-fairlady-v38-nativeufsroot-verifiedroot.patch"
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0013-fairlady-v43-live-observer.patch"
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0014-fairlady-v46-nativeufs-media.patch"
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0015-fairlady-v48-cryptex-graft.patch"
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0016-fairlady-v50-dyld-cryptex-diag.patch"
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0017-fairlady-v51-dyld-cache-env.patch"
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0018-fairlady-v52-dyld-open-trace.patch"
fi

# v43: refresh the freestanding early-screen/mailbox overlay every run.  They are
# device-overlay files (not created by annibale's xnu/files or xnu26/files), so
# cached workspaces must pick up the latest fairlady copies before patching.
mkdir -p "$SRC/osfmk/console"
cp "$REPO/xnu12377/files/osfmk/console/fairlady_early_screen.c" "$SRC/osfmk/console/fairlady_early_screen.c"
cp "$REPO/xnu12377/files/osfmk/console/fairlady_live.h" "$SRC/osfmk/console/fairlady_live.h"
# v50 mailbox ABI markers: FAIRLADY_LIVE_VERSION 2U / FAIRLADY_LIVE_REASON_LEN 1024U
if ! grep -Eq '^#define[[:space:]]+FAIRLADY_LIVE_VERSION[[:space:]]+2U' "$SRC/osfmk/console/fairlady_live.h" ||
   ! grep -Eq '^#define[[:space:]]+FAIRLADY_LIVE_REASON_LEN[[:space:]]+1024U' "$SRC/osfmk/console/fairlady_live.h"; then
  echo "BLOCKED: v50 fairlady_live.h is not mailbox v2 with 1024-byte panic_reason" >&2
  exit 1
fi

# Keep the cached-workspace path idempotent if a previous build stopped before 0011.
if ! grep -q 'S6.09 PRE_SECURE_BSDROOT' "$SRC/bsd/kern/bsd_init.c"; then
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0011-fairlady-v31-post-mount-platform-guard.patch"
fi
# v38 patch 0012: NativeUfsRoot personality + VerifiedRoot source registration.
if ! grep -q 'NativeUfsRoot' "$SRC/iokit/KernelConfigTables.cpp" ||
   ! grep -q 'verified_root.c' "$SRC/bsd/conf/files"; then
  if grep -q 'NativeUfsRoot' "$SRC/iokit/KernelConfigTables.cpp" ||
     grep -q 'verified_root.c' "$SRC/bsd/conf/files"; then
    echo "BLOCKED: partial v38 patch 0012 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0012-fairlady-v38-nativeufsroot-verifiedroot.patch"
fi
if ! grep -q "'IOMatchCategory' = NativeUfsRoot;" "$SRC/iokit/KernelConfigTables.cpp" ||
   ! grep -q "'IOProviderClass' = IOPlatformExpertDevice;" "$SRC/iokit/KernelConfigTables.cpp"; then
  echo "BLOCKED: v38 NativeUfsRoot personality missing in KernelConfigTables.cpp" >&2
  exit 1
fi
if ! grep -q 'bsd/dev/fairlady/verified_root_inputs.s' "$SRC/bsd/conf/files" ||
   ! grep -q 'bsd/dev/fairlady/verified_root_xnu_crypto.c' "$SRC/bsd/conf/files"; then
  echo "BLOCKED: v38 VerifiedRoot sources missing from bsd/conf/files" >&2
  exit 1
fi
# v43 patch 0013: map the live observer mailbox into arm_vm_init's early cpu_tte.
if ! grep -q 'fairlady_early_map_live_final' "$SRC/osfmk/arm64/arm_vm_init.c"; then
  if grep -q 'fairlady_early_set_live_alias' "$SRC/osfmk/arm64/arm_vm_init.c"; then
    echo "BLOCKED: partial v43 patch 0013 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0013-fairlady-v43-live-observer.patch"
fi
if ! grep -q 'fairlady_early_map_live_final' "$SRC/osfmk/arm64/arm_vm_init.c" ||
   ! grep -q 'fairlady_early_set_live_alias(fairlady_live_kva)' "$SRC/osfmk/arm64/arm_vm_init.c"; then
  echo "BLOCKED: v43 live alias mapping missing in arm_vm_init.c" >&2
  exit 1
fi
# v46 patch 0014: register NativeUfsMedia.cpp in bsd/conf/files.
if ! grep -q 'bsd/dev/fairlady/NativeUfsMedia.cpp' "$SRC/bsd/conf/files"; then
  if grep -q 'NativeUfsMedia' "$SRC/bsd/conf/files"; then
    echo "BLOCKED: partial v46 patch 0014 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0014-fairlady-v46-nativeufs-media.patch"
fi
if ! grep -q '^bsd/dev/fairlady/NativeUfsMedia.cpp' "$SRC/bsd/conf/files"; then
  echo "BLOCKED: v46 NativeUfsMedia.cpp missing from bsd/conf/files" >&2
  exit 1
fi
# v48 patch 0015: synthesize /private/preboot/Cryptexes/{OS,App} on the sealed OS root
# and graft disk4s2 (SystemOS) / disk4s3 (AppOS) there before /sbin/launchd runs.
if ! grep -q 'fairlady_v48_cryptex_prepare' "$SRC/bsd/kern/bsd_init.c"; then
  if grep -q 'FAIRLADY XNU V48 CRYPTEX' "$SRC/bsd/kern/bsd_init.c"; then
    echo "BLOCKED: partial v48 patch 0015 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0015-fairlady-v48-cryptex-graft.patch"
fi
if ! grep -q 'FAIRLADY XNU V48 CRYPTEX' "$SRC/bsd/kern/bsd_init.c" ||
   ! grep -q 'fairlady_v48_cryptex_prepare();' "$SRC/bsd/kern/bsd_init.c" ||
   ! grep -q '"/dev/disk4s2"' "$SRC/bsd/kern/bsd_init.c" ||
   ! grep -q 'kern.apfs_synthetic' "$SRC/bsd/kern/bsd_init.c"; then
  echo "BLOCKED: v48 cryptex graft preparation missing from bsd_init.c" >&2
  exit 1
fi
# v50 patch 0016: keep complete exec/launchd panic reason and probe cryptex/dyld/graft paths.
if ! grep -q 'fairlady_v50_check_cryptex_paths' "$SRC/bsd/kern/bsd_init.c"; then
  if grep -q 'FAIRLADY XNU V50 DYLD' "$SRC/bsd/kern/bsd_init.c"; then
    echo "BLOCKED: partial v50 patch 0016 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0016-fairlady-v50-dyld-cryptex-diag.patch"
fi
if ! grep -q 'FAIRLADY XNU V50 DYLD' "$SRC/bsd/kern/bsd_init.c" ||
   ! grep -q 'fairlady_v50_check_cryptex_paths();' "$SRC/bsd/kern/bsd_init.c" ||
   ! grep -q 'S6.26 %s' "$SRC/bsd/kern/bsd_init.c" ||
   ! grep -q '/System/Cryptexes/OS/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64e' "$SRC/bsd/kern/bsd_init.c"; then
  echo "BLOCKED: v50 dyld/cryptex path diagnostics missing from bsd_init.c" >&2
  exit 1
fi
# v51 patch 0017: inject DYLD_SHARED_CACHE_DIR into the launchd exec env and
# probe open/getpath/header-read of the grafted SystemOS dyld shared cache.
if ! grep -q 'fairlady_v51_check_cache_io' "$SRC/bsd/kern/bsd_init.c"; then
  if grep -q 'FAIRLADY XNU V51 DYLD_CACHE_ENV' "$SRC/bsd/kern/bsd_init.c"; then
    echo "BLOCKED: partial v51 patch 0017 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0017-fairlady-v51-dyld-cache-env.patch"
fi
if ! grep -q 'FAIRLADY XNU V51 DYLD_CACHE_ENV' "$SRC/bsd/kern/bsd_init.c" ||
   ! grep -q 'fairlady_v51_check_cache_io();' "$SRC/bsd/kern/bsd_init.c" ||
   ! grep -q 'S6.26 VCACHE_HDR_OK' "$SRC/bsd/kern/bsd_init.c" ||
   ! grep -q 'DYLD_SHARED_CACHE_DIR=/private/preboot/Cryptexes/OS/System/Library/Caches/com.apple.dyld' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'init_exec_args.envp = envp;' "$SRC/bsd/kern/kern_exec.c"; then
  echo "BLOCKED: v51 dyld cache env injection/probes missing" >&2
  exit 1
fi
# v52 patch 0018: trace pid1 env extraction, dyld path opens, 16KB pread and
# F_ADDFILESIGS_RETURN to distinguish env loss from post-open preflight failure.
if ! grep -q 'fairlady_v52_open_tag' "$SRC/bsd/vfs/vfs_syscalls.c"; then
  if grep -q 'S6.27 ODIR' "$SRC/bsd/vfs/vfs_syscalls.c"; then
    echo "BLOCKED: partial v52 patch 0018 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0018-fairlady-v52-dyld-open-trace.patch"
fi
if ! grep -q 'S6.27 ENV_X_OK' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v52_open_tag' "$SRC/bsd/vfs/vfs_syscalls.c" ||
   ! grep -q 'S6.27 ODIR_ERR_%d' "$SRC/bsd/vfs/vfs_syscalls.c" ||
   ! grep -q 'S6.27 PREAD_OK_%lld' "$SRC/bsd/kern/sys_generic.c" ||
   ! grep -q 'S6.27 SIGS_OK' "$SRC/bsd/kern/kern_descrip.c" ||
   ! grep -q 'FAIRLADY XNU V52 DYLD_OPEN_TRACE' "$SRC/bsd/kern/kern_exec.c"; then
  echo "BLOCKED: v52 dyld open/pread/signature trace probes missing" >&2
  exit 1
fi
# v53 patch 0019: reserve /dev/null on initproc fds 0/1/2 before exec so the
# DYLD_SHARED_CACHE_DIR fd (>=3) survives dyld _ignite()'s pid1 close(0..2).
if ! grep -q 'fairlady_v53_reserve_init_stdio' "$SRC/bsd/kern/kern_exec.c"; then
  if grep -q 'FAIRLADY XNU V53 INIT_STDIO_RESERVE' "$SRC/bsd/kern/kern_exec.c"; then
    echo "BLOCKED: partial v53 patch 0019 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0019-fairlady-v53-init-stdio-fds.patch"
fi
if ! grep -q 'fairlady_v53_reserve_init_stdio' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v53_reserve_init_stdio(p);' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'FAIRLADY XNU V53 INIT_STDIO_RESERVE' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'S6.27 INIT_STDIO_%d' "$SRC/bsd/kern/kern_exec.c"; then
  echo "BLOCKED: v53 init stdio fd reservation missing" >&2
  exit 1
fi
# v54 patch 0020: mount NativeRamBlock's 44 GiB packed Data seed on /private/var before launchd.
if ! grep -q 'fairlady_v54_prepare_owner_data' "$SRC/bsd/kern/kern_exec.c"; then
  if grep -q 'FAIRLADY XNU V54 DATA_MOUNT' "$SRC/bsd/kern/kern_exec.c"; then
    echo "BLOCKED: partial v54 patch 0020 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0020-fairlady-v54-owner-data-mount.patch"
fi
if ! grep -q 'fairlady_v54_prepare_owner_data' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v54_prepare_owner_data();' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'FAIRLADY XNU V54 DATA_MOUNT' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'S6.27 DATA_MOUNT_%d' "$SRC/bsd/kern/kern_exec.c"; then
  echo "BLOCKED: v54 Data mount preparation missing" >&2
  exit 1
fi
# v58 patch 0021: process lifecycle + Data mount persistent telemetry.
if ! grep -q 'fairlady_live_trace_stage' "$SRC/bsd/kern/kern_exec.c"; then
  if grep -q 'S6.29 SPF' "$SRC/bsd/kern/kern_exec.c"; then
    echo "BLOCKED: partial v58 patch 0021 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0021-fairlady-v58-proc-lifecycle-trace.patch"
fi
if ! grep -q 'fairlady_live_trace_stage' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'S6.29 SP %d' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'S6.29 SPF %d %d' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_live_set_substage_code' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_live_trace_stage' "$SRC/bsd/kern/kern_exit.c" ||
   ! grep -q 'S6.30 EX %d %x' "$SRC/bsd/kern/kern_exit.c" ||
   ! grep -q 'S6.30 XR %d %d' "$SRC/bsd/kern/kern_exit.c"; then
  echo "BLOCKED: v58 process lifecycle trace missing" >&2
  exit 1
fi
if ! grep -q 'fairlady_live_trace_stage' "$SRC/osfmk/console/fairlady_early_screen.c" ||
   ! grep -q 'fairlady_live_set_substage_code' "$SRC/osfmk/console/fairlady_early_screen.c"; then
  echo "BLOCKED: v58 live trace/stage code helpers missing" >&2
  exit 1
fi
# v59 patch 0022: capture SpringBoard stderr bytes and EL0 BRK PC/LR into the
# existing 48-entry live mailbox stage ring (no mailbox ABI change).
if ! grep -q 'fairlady_v59_trace_write' "$SRC/bsd/kern/kern_exec.c"; then
  if grep -q 'W%x.%d.%u' "$SRC/bsd/kern/kern_exec.c"; then
    echo "BLOCKED: partial v59 patch 0022 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0022-fairlady-v59-springboard-trace.patch"
fi
if ! grep -q 'fairlady_v59_trace_write' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'W%x.%d.%u' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'B1 %x %x %llx' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'B2 %x %.4s %llx' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v59_trace_brk' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v59_trace_write(p, fd, buf, nbyte);' "$SRC/bsd/kern/sys_generic.c" ||
   ! grep -q 'fairlady_v59_trace_write(p, fd,' "$SRC/bsd/kern/sys_generic.c" ||
   ! grep -q 'iovp\[fairlady_i\].iov_base' "$SRC/bsd/kern/sys_generic.c" ||
   ! grep -q 'iovp\[fairlady_i\].iov_len' "$SRC/bsd/kern/sys_generic.c" ||
   ! grep -q 'int fairlady_n = (iovcnt > 8) ? 8 : iovcnt;' "$SRC/bsd/kern/sys_generic.c" ||
   ! grep -q 'fairlady_v59_trace_brk(fairlady_p' "$SRC/osfmk/arm64/sleh.c"; then
  echo "BLOCKED: v59 SpringBoard stderr/BRK trace missing" >&2
  exit 1
fi
# v60 patch 0023: one-shot SpringBoard/contextstore BRK register + x0 C-string dump.
if ! grep -q 'fairlady_v60_trace_brk' "$SRC/bsd/kern/kern_exec.c"; then
  if grep -q 'H0 %x %x %llx' "$SRC/bsd/kern/kern_exec.c"; then
    echo "BLOCKED: partial v60 patch 0023 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0023-fairlady-v60-brk-message.patch"
fi
if ! grep -q 'fairlady_v60_trace_brk' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'H0 %x %x %llx' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'S0 %llx e=%d n=%u' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'M%u %s' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v60_trace_brk(fairlady_p' "$SRC/osfmk/arm64/sleh.c" ||
   ! grep -q 'get_saved_state_reg(state, 19)' "$SRC/osfmk/arm64/sleh.c" ||
   ! grep -q 'get_saved_state_reg(state, 28)' "$SRC/osfmk/arm64/sleh.c" ||
   ! grep -q 'get_saved_state_fp(state)' "$SRC/osfmk/arm64/sleh.c"; then
  echo "BLOCKED: v60 BRK register/message detail dump missing" >&2
  exit 1
fi
# v61 patch 0024: persistent V61BRK note in mailbox panic_reason (no name/static gate).
if ! grep -q 'fairlady_v61_trace_brk' "$SRC/bsd/kern/kern_exec.c"; then
  if grep -q 'V61BRK' "$SRC/bsd/kern/kern_exec.c"; then
    echo "BLOCKED: partial v61 patch 0024 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0024-fairlady-v61-brk-note.patch"
fi
if ! grep -q 'fairlady_v61_trace_brk' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'V61BRK v60done=%d' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_live_set_diag_note(fairlady_v61_note);' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v61_trace_brk(fairlady_p' "$SRC/osfmk/arm64/sleh.c" ||
   ! grep -q 'fairlady_live_set_diag_note' "$SRC/osfmk/console/fairlady_early_screen.c" ||
   ! grep -q 'fairlady_live_copy_reason(m->panic_reason' "$SRC/osfmk/console/fairlady_early_screen.c"; then
  echo "BLOCKED: v61 persistent BRK note instrumentation missing" >&2
  exit 1
fi
# v63 patch 0025: IOKit /chosen display-scale telemetry appended to V61BRK note.
if ! grep -q 'fairlady_v63_kernel_probe' "$SRC/iokit/Kernel/IOUserClient.cpp"; then
  if grep -q 'FairladyV63State' "$SRC/iokit/Kernel/IOUserClient.cpp"; then
    echo "BLOCKED: partial v63 patch 0025 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0025-fairlady-v63-display-scale-telemetry.patch"
fi
if ! grep -q 'fairlady_v63_kernel_probe' "$SRC/iokit/Kernel/IOUserClient.cpp" ||
   ! grep -q 'fairlady_v63_trace_from_path' "$SRC/iokit/Kernel/IOUserClient.cpp" ||
   ! grep -q 'fairlady_v63_trace_prop' "$SRC/iokit/Kernel/IOUserClient.cpp" ||
   ! grep -q 'fairlady_v63_trace_plain' "$SRC/iokit/Kernel/IOUserClient.cpp" ||
   ! grep -q 'fairlady_v63_format_extra' "$SRC/iokit/Kernel/IOUserClient.cpp" ||
   ! grep -q 'fairlady_v63_kernel_probe();' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v63_format_extra(fairlady_v63_extra' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'V63 pT=%u' "$SRC/iokit/Kernel/IOUserClient.cpp" ||
   ! grep -q 'uT=%u uM=%u' "$SRC/iokit/Kernel/IOUserClient.cpp"; then
  echo "BLOCKED: v63 display-scale IOKit telemetry missing" >&2
  exit 1
fi
# v64 patch 0026: pre-CHECK IOKit property handler entry telemetry.
if ! grep -q 'fairlady_v64_trace_entry' "$SRC/iokit/Kernel/IOUserClient.cpp"; then
  if grep -q 'FairladyV63State' "$SRC/iokit/Kernel/IOUserClient.cpp" && \
     grep -q 'fairlady_v64_format_extra' "$SRC/iokit/Kernel/IOUserClient.cpp"; then
    echo "BLOCKED: partial v64 patch 0026 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0026-fairlady-v64-io-entry-telemetry.patch"
fi
if ! grep -q 'fairlady_v64_trace_entry' "$SRC/iokit/Kernel/IOUserClient.cpp" ||
   ! grep -q 'fairlady_v64_format_extra' "$SRC/iokit/Kernel/IOUserClient.cpp" ||
   ! grep -q 'V64 bT=%u bS=%u' "$SRC/iokit/Kernel/IOUserClient.cpp" ||
   ! grep -q 'fairlady_v64_format_extra(fairlady_v64_extra' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v64_extra' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'bin_entry_scale_cast_fail' "$SRC/iokit/Kernel/IOUserClient.cpp"; then
  echo "BLOCKED: v64 pre-CHECK IOKit entry telemetry missing" >&2
  exit 1
fi

# v65 patch 0027: MIG getter key telemetry (bytes / plain / recursively / bin_buf
# entry hooks, /chosen from_path hooks and IORegistryEntryPropertyKeys array
# introspection) plus the log-only mailbox event writer.
if ! grep -q 'fairlady_v65_trace_entry' "$SRC/iokit/Kernel/IOUserClient.cpp"; then
  if grep -q 'FairladyV65State' "$SRC/iokit/Kernel/IOUserClient.cpp" ||
     grep -q 'fairlady_v65_format_extra' "$SRC/bsd/kern/kern_exec.c"; then
    echo "BLOCKED: partial v65 patch 0027 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0027-fairlady-v65-mig-getter-key-telemetry.patch"
fi
if ! grep -q 'fairlady_v65_trace_entry' "$SRC/iokit/Kernel/IOUserClient.cpp" ||
   ! grep -q 'fairlady_v65_trace_keys' "$SRC/iokit/Kernel/IOUserClient.cpp" ||
   ! grep -q 'fairlady_v65_trace_from_path' "$SRC/iokit/Kernel/IOUserClient.cpp" ||
   ! grep -q 'fairlady_v65_format_extra' "$SRC/iokit/Kernel/IOUserClient.cpp" ||
   ! grep -qF 'V65 yT=%u yS=%u' "$SRC/iokit/Kernel/IOUserClient.cpp" ||
   ! grep -qF 'fairlady_v65_format_extra(fairlady_v65_extra' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -qF 'fairlady_v65_extra[512]' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_early_log_event' "$SRC/osfmk/console/fairlady_early_screen.c"; then
  echo "BLOCKED: v65 MIG getter key telemetry missing" >&2
  exit 1
fi
# v67 patch 0028: get_properties_bin_buf whole-dictionary telemetry and
# dedicated display-rotation single-key caller/value slot. Log-only; keeps all
# existing fail-closed build gates intact.
if ! grep -q 'fairlady_v67_note_props_entry' "$SRC/iokit/Kernel/IOUserClient.cpp"; then
  if grep -q 'FairladyV67State' "$SRC/iokit/Kernel/IOUserClient.cpp" ||
     grep -q 'fairlady_v67_format_extra' "$SRC/bsd/kern/kern_exec.c"; then
    echo "BLOCKED: partial v67 patch 0028 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0028-fairlady-v67-getproperties-and-rotation-telemetry.patch"
fi
if ! grep -q 'fairlady_v67_note_props_entry' "$SRC/iokit/Kernel/IOUserClient.cpp" ||
   ! grep -q 'fairlady_v67_note_props_result' "$SRC/iokit/Kernel/IOUserClient.cpp" ||
   ! grep -q 'fairlady_v67_note_lookup' "$SRC/iokit/Kernel/IOUserClient.cpp" ||
   ! grep -qF 'V67 ZT=%u ZC=%u ZS=%u' "$SRC/iokit/Kernel/IOUserClient.cpp" ||
   ! grep -q 'fairlady_v67_format_extra' "$SRC/iokit/Kernel/IOUserClient.cpp" ||
   ! grep -qF 'fairlady_v67_format_extra(fairlady_v67_extra' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -qF 'fairlady_v67_extra[512]' "$SRC/bsd/kern/kern_exec.c"; then
  echo "BLOCKED: v67 get_properties/rotation telemetry missing" >&2
  exit 1
fi
# v68 patch 0029: kernel pre-seed of the MobileGestalt on-disk cache plist in
# the owned RAM-only APFS Data volume before launchd exec.  Runtime data only;
# no UFS/GPT/unixnu/NVRAM write and no weakening of existing build gates.
if ! grep -q 'fairlady_v68_prepare_mg_cache' "$SRC/bsd/kern/kern_exec.c"; then
  if grep -q 'FairladyV68State' "$SRC/bsd/kern/kern_exec.c" ||
     grep -q 'fairlady_v68_format_extra' "$SRC/bsd/kern/kern_exec.c"; then
    echo "BLOCKED: partial v68 patch 0029 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0029-fairlady-v68-mg-cache-preseed.patch"
fi
if ! grep -q 'FairladyV68State' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v68_prepare_mg_cache' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v68_mkdir_p' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v68_b64_48' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -qF 'com.apple.MobileGestalt.plist' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -qF '89FC2129-F3A9-4A89-A692-030004C25826' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -qF '0x15e8U + 0x01caU' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -qF 'V68=%u,%d,%u,%u,%u' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -qF 'fairlady_v68_format_extra(fairlady_v68_extra' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -qF 'fairlady_v68_extra[64]' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -qF 'fairlady_early_log_event(6840U' "$SRC/bsd/kern/kern_exec.c"; then
  echo "BLOCKED: v68 MG cache pre-seed payload/telemetry missing" >&2
  exit 1
fi
# v69 patch 0030: grant PRIV_WORK_INTERVAL before MAC policy evaluation and
# soft-fail CA_CLIENT work-interval creates (non-app task or duplicate) so
# UIKit/CoreAnimation does not abort with "Failed to create work interval".
if ! grep -q 'fairlady_v69_wi_trace' "$SRC/bsd/kern/sys_work_interval.c"; then
  if grep -q 'fairlady_v69_wi_trace' "$SRC/bsd/kern/sys_work_interval.c" ||
     grep -qF 'Fairlady v69: iOS userland' "$SRC/bsd/kern/kern_priv.c" ||
     grep -qF 'Fairlady v69: this is a uniprocessor' "$SRC/osfmk/kern/work_interval.c"; then
    echo "BLOCKED: partial v69 patch 0030 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0030-fairlady-v69-work-interval.patch"
fi
if ! grep -qF 'Fairlady v69: iOS userland' "$SRC/bsd/kern/kern_priv.c" ||
   ! grep -qF 'priv == PRIV_WORK_INTERVAL' "$SRC/bsd/kern/kern_priv.c" ||
   ! grep -q 'fairlady_v69_wi_trace' "$SRC/bsd/kern/sys_work_interval.c" ||
   ! grep -qF 'fairlady_early_log_event(669U' "$SRC/bsd/kern/sys_work_interval.c" ||
   ! grep -qF 'Fairlady v69: this is a uniprocessor' "$SRC/osfmk/kern/work_interval.c" ||
   ! grep -qF 'Fairlady v69: a second CA_CLIENT' "$SRC/osfmk/kern/work_interval.c" ||
   [ "$(grep -c 'create_flags |= WORK_INTERVAL_FLAG_IGNORED' "$SRC/osfmk/kern/work_interval.c")" -lt 2 ]; then
  echo "BLOCKED: v69 work-interval privilege/soft-fail patch missing" >&2
  exit 1
fi

# v70 patch 0031: synthetic /private/preboot/Cryptexes/ExclaveOS tree + read-only
# graft of the already-mounted RAM-only Data seed after /private/var mounts.  The
# rebuilt Data seed carries the real ExclaveOS SILManagerAssets/secureindicatorassets
# files at its root under System/ExclaveKit/..., so SILManager finds Camera with a
# real manifest type instead of returning -1 and aborting SpringBoard/chronod.
if ! grep -q 'fairlady_v70_prepare_exclaveos' "$SRC/bsd/kern/kern_exec.c"; then
  if grep -q 'fairlady_v70_exclave_lookup' "$SRC/bsd/kern/kern_exec.c" ||
     grep -qF 'FAIRLADY XNU V70 EXCLAVEOS' "$SRC/bsd/kern/kern_exec.c"; then
    echo "BLOCKED: partial v70 patch 0031 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0031-fairlady-v70-exclaveos-graft.patch"
fi
if ! grep -q 'fairlady_v70_prepare_exclaveos' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v70_exclave_lookup' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -qF 'FAIRLADY XNU V70 EXCLAVEOS' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -qF 'S6.27 EXO_SYNTH_OK' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -qF 'S6.27 EXO_VISIBLE' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -qF '/private/preboot/Cryptexes/ExclaveOS' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -qF '/System/Library/PrivateFrameworks/SILManager.framework' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v70_exclave_entries' "$SRC/bsd/kern/kern_exec.c"; then
  echo "BLOCKED: v70 ExclaveOS synthetic/graft patch missing" >&2
  exit 1
fi
# v71 patch 0032: keep v65-v67 IOKit getter counters but stop their 6500..6599
# ring entries (overlay below), widen stderr tracing to backboardd/launch
# services with a persistent 1024-byte exit journal in panic_reason.
if ! grep -q 'fairlady_v71_journal_exit' "$SRC/bsd/kern/kern_exec.c"; then
  if grep -q 'fairlady_v71_is_key_name' "$SRC/bsd/kern/kern_exec.c" ||
     grep -q 'fairlady_v71_journal_exit' "$SRC/bsd/kern/kern_exit.c"; then
    echo "BLOCKED: partial v71 patch 0032 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0032-fairlady-v71-journal-and-stderr-trace.patch"
fi
if ! grep -q 'fairlady_v71_journal_exit' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v71_is_key_name' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v71_remember_msg' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v71_journal_exit(p, rv);' "$SRC/bsd/kern/kern_exit.c" ||
   ! grep -q 'FAIRLADY_V71_IOKIT_EVENT_BASE' "$SRC/osfmk/console/fairlady_early_screen.c"; then
  echo "BLOCKED: v71 journal/stderr/ring-filter patch missing" >&2
  exit 1
fi
# v71 patch 0033: trace every iovec slot of writev (max 8), not just iov[0].
if ! grep -q 'fairlady_n = (iovcnt > 8) ? 8 : iovcnt' "$SRC/bsd/kern/sys_generic.c"; then
  if grep -q 'fairlady_i < fairlady_n' "$SRC/bsd/kern/sys_generic.c" ||
     grep -q 'fairlady_iov[0]' "$SRC/bsd/kern/sys_generic.c"; then
    echo "BLOCKED: partial v71 patch 0033 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0033-fairlady-v71-writev-all-iov.patch"
fi
if ! grep -q 'fairlady_n = (iovcnt > 8) ? 8 : iovcnt' "$SRC/bsd/kern/sys_generic.c" ||
   ! grep -q 'fairlady_v59_trace_write(p, fd,' "$SRC/bsd/kern/sys_generic.c"; then
  echo "BLOCKED: v71 writev all-iov trace patch missing" >&2
  exit 1
fi
# v72 patch 0034: per-pid stderr ring 192B -> 2048B, rotating 1024B exit
# journal, exit-reason kcdata decode (signal sender PID/name, RunningBoard
# reason desc/payload), abort/terminate hooks, and exit-syscall PC/LR telemetry.
if ! grep -q 'fairlady_v72_note_reason_event' "$SRC/bsd/kern/kern_exec.c"; then
  if grep -q 'FAIRLADY_V72_CHUNK' "$SRC/bsd/kern/kern_exec.c" ||
     grep -q 'fairlady_v72_note_reason_event' "$SRC/bsd/kern/kern_sig.c" ||
     grep -q 'fairlady_v72_user_lr' "$SRC/osfmk/arm64/status.c"; then
    echo "BLOCKED: partial v72 patch 0034 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0034-fairlady-v72-exit-chain-telemetry.patch"
fi
if ! grep -q 'FAIRLADY_V72_MSG     2048' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'FAIRLADY_V72_CHUNK   512' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v72_note_reason_event' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v72_journal_append_locked' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'EXIT_REASON_USER_DESC' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'EXIT_REASON_USER_PAYLOAD' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v72_note_exit_syscall(p, (int)(uint32_t)uap->rval);' "$SRC/bsd/kern/kern_exit.c" ||
   ! grep -q 'fairlady_v72_note_reason_event("AB", p, p, SIGABRT, exit_reason);' "$SRC/bsd/kern/kern_exit.c" ||
   ! grep -q 'fairlady_v72_note_reason_event("TM", cur_proc, target_proc, SIGKILL, signal_reason);' "$SRC/bsd/kern/kern_sig.c" ||
   ! grep -q 'fairlady_v72_note_reason_event("SG", current_proc(), sig_proc,' "$SRC/bsd/kern/kern_sig.c" ||
   ! grep -q 'fairlady_v72_user_lr(thread_t thread)' "$SRC/osfmk/arm64/status.c"; then
  echo "BLOCKED: v72 exit-chain telemetry patch incomplete or weak" >&2
  exit 1
fi

# v73 patch 0035: first-boot compatibility preferences in the RAM-backed Data
# volume (skip-setup + deep/compressed framebuffer off for the CPU render
# server) and a userspace frame-pointer backtrace at self-SIGABRT.
if ! grep -q 'fairlady_v73_prepare_prefs' "$SRC/bsd/kern/kern_exec.c"; then
  if grep -q 'fairlady_v73_note_abort_stack' "$SRC/bsd/kern/kern_sig.c" ||
     grep -q 'fairlady_v73_user_frame' "$SRC/osfmk/arm64/status.c" ||
     grep -q 'fairlady_v73_note_abort_stack' "$SRC/bsd/kern/kern_exec.c"; then
    echo "BLOCKED: partial v73 patch 0035 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0035-fairlady-v73-prefs-and-abort-stack.patch"
fi
if ! grep -q 'fairlady_v73_prepare_prefs();' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v73_note_abort_stack(proc_t p)' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'CAEnableDeepFramebuffer' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v73_note_abort_stack(current_proc());' "$SRC/bsd/kern/kern_sig.c" ||
   ! grep -q 'fairlady_v73_user_frame(thread_t thread' "$SRC/osfmk/arm64/status.c"; then
  echo "BLOCKED: v73 prefs/abort-stack patch incomplete or weak" >&2
  exit 1
fi
# v74 patch 0036: persistent boot/open/readdir telemetry for ExclaveOS and
# SILManager paths, to explain why SILManifest indicators.count == 0.
if ! grep -q 'fairlady_v74_journalf' "$SRC/bsd/kern/kern_exec.c"; then
  if grep -q 'V74E2' "$SRC/bsd/kern/kern_exec.c" ||
     grep -q 'V74O %s %d rc=' "$SRC/bsd/vfs/vfs_syscalls.c" ||
     grep -q 'fairlady_v74_dirent_trace' "$SRC/bsd/vfs/vfs_syscalls.c"; then
    echo "BLOCKED: partial v74 patch 0036 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0036-fairlady-v74-exclaveos-open-trace.patch"
fi
if ! grep -q 'fairlady_v74_journalf("|V74E0 t=%d"' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v74_journalf("|V74E2 s=%d,%d,%d,%d,%d,%d,%d,%d,%d,%d"' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v74_journalf("|V74E5 d=%d,%d,%d,%d"' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v74_journalf(const char \*fmt, ...)' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'fairlady_v74_open_trace(p, v74path, error, flags);' "$SRC/bsd/vfs/vfs_syscalls.c" ||
   ! grep -q 'fairlady_v74_dirent_trace(vp, vfs_context_proc(&context), error,' "$SRC/bsd/vfs/vfs_syscalls.c"; then
  echo "BLOCKED: v74 ExclaveOS open/readdir telemetry patch incomplete or weak" >&2
  exit 1
fi

# v75 patch 0037: create the fallback cursor alias before SILManagerAssets so the
# last (default) alias owns the shared vnode identity, fix the probe 2/3 paths,
# and trace exact openat() paths + vn_getpath() canonical paths for SILManager.
if ! grep -q 'fairlady_v75_canon_trace' "$SRC/bsd/vfs/vfs_syscalls.c"; then
  if grep -q 'V75O %s %d rc=' "$SRC/bsd/vfs/vfs_syscalls.c" ||
     grep -q 'fairlady_v75_open_trace' "$SRC/bsd/vfs/vfs_syscalls.c" ||
     grep -q 'V75A rc=%d p=%s' "$SRC/bsd/kern/kern_exec.c"; then
    echo "BLOCKED: partial v75 patch 0037 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0037-fairlady-v75-silmanager-identity-and-open-trace.patch"
fi
if ! grep -q 'fairlady_v75_canon_trace(p, ndp->ni_vp, 0, flags);' "$SRC/bsd/vfs/vfs_syscalls.c" ||
   ! grep -q 'fairlady_v75_open_trace(fairlady_p, fairlady_v75path, error, flags,' "$SRC/bsd/vfs/vfs_syscalls.c" ||
   ! grep -q 'fairlady_v74_journalf("|V75A rc=%d p=%s", aerr, apath);' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q 'System/Library/Frameworks/SILManagerComponent.framework/secureindicatorassets/cursor.plist' "$SRC/bsd/kern/kern_exec.c"; then
  echo "BLOCKED: v75 SILManager alias identity/open trace patch incomplete or weak" >&2
  exit 1
fi

# v76 patch 0038: sticky detail tracer for the first backboardd access window
# after SILManagerAssets.framework readdir (open/stat rc for the plists) plus
# journal eviction that protects |V76 lines from the later BT/SG/EX flood.
if ! grep -q 'fairlady_v76_note_open' "$SRC/bsd/vfs/vfs_syscalls.c"; then
  if grep -q 'V76R p=%d' "$SRC/bsd/vfs/vfs_syscalls.c" ||
     grep -q 'fairlady_v76_detail_pid' "$SRC/bsd/vfs/vfs_syscalls.c" ||
     grep -q 'Fairlady v76: evict the first non-protected line' "$SRC/bsd/kern/kern_exec.c"; then
    echo "BLOCKED: partial v76 patch 0038 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0038-fairlady-v76-sticky-silmanager-access-window-trace.patch"
fi
if ! grep -q 'fairlady_v76_note_open(p, path, error, flags, fd);' "$SRC/bsd/vfs/vfs_syscalls.c" ||
   ! grep -q 'fairlady_v76_note_stat(vfs_context_proc(ctx), path, segflg, error);' "$SRC/bsd/vfs/vfs_syscalls.c" ||
   ! grep -q 'fairlady_v76_dirent_arm(p);' "$SRC/bsd/vfs/vfs_syscalls.c" ||
   ! grep -q 'fairlady_v74_journalf("|V76R p=%d", fairlady_v76_detail_pid);' "$SRC/bsd/vfs/vfs_syscalls.c" ||
   ! grep -q 'memcmp(fairlady_v71_journal + pos, "|V76", 4)' "$SRC/bsd/kern/kern_exec.c"; then
  echo "BLOCKED: v76 sticky SILManager access-window trace patch incomplete or weak" >&2
  exit 1
fi

# v77 patch 0039: syscall-level trace (fstat size, lseek request/result,
# read/pread return + first 8 bytes) for the sticky backboardd SILManager
# detail pid, with journal eviction protecting |V77 then |V76.
if ! grep -q 'fairlady_v77_note_read' "$SRC/bsd/kern/sys_generic.c"; then
  if grep -q 'fairlady_v77_note_fstat' "$SRC/bsd/kern/kern_descrip.c" ||
     grep -q 'fairlady_v77_note_read' "$SRC/bsd/vfs/vfs_syscalls.c" ||
     grep -q 'Fairlady v77: protect |V77' "$SRC/bsd/kern/kern_exec.c"; then
    echo "BLOCKED: partial v77 patch 0039 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0039-fairlady-v77-silmanager-syscall-trace.patch"
fi
if ! grep -q 'fairlady_v77_note_read(p, fd, buf, (long long)nbyte,' "$SRC/bsd/kern/sys_generic.c" ||
   ! grep -q 'fairlady_v77_note_fstat(p, fd, error, fairlady_v77_sz);' "$SRC/bsd/kern/kern_descrip.c" ||
   ! grep -q 'fairlady_v77_note_lseek(p, uap->fd, uap->whence, (long long)uap->offset,' "$SRC/bsd/vfs/vfs_syscalls.c" ||
   ! grep -q 'fairlady_v74_journalf("|V77D f=%d n=%lld o=%lld fl=%x e=%d r=%lld b=%016llx",' "$SRC/bsd/vfs/vfs_syscalls.c" ||
   ! grep -q 'memcmp(fairlady_v71_journal + pos, "|V77", 4)' "$SRC/bsd/kern/kern_exec.c"; then
  echo "BLOCKED: v77 SILManager syscall trace patch incomplete or weak" >&2
  exit 1
fi

# v78 patch 0040: restrict V77 syscall tracing to the actual SILManager plist
# fds armed by V76O (SILManager path filter + fd bitmask) and cut per-type
# quotas (F=4,L=4,D=4) so the protected V77 lines stay inside the 1024-byte
# live mailbox journal.
if ! grep -q 'fairlady_v77_fd_mask' "$SRC/bsd/vfs/vfs_syscalls.c" &&
   ! grep -q 'fairlady_v79_fd_mask' "$SRC/bsd/vfs/vfs_syscalls.c"; then
  if grep -q 'Opening anything else (VoiceOver, Accessibility, etc.) must not' "$SRC/bsd/vfs/vfs_syscalls.c"; then
    echo "BLOCKED: partial v78 patch 0040 state in $SRC" >&2
    exit 1
  fi
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0040-fairlady-v78-silmanager-fd-mask-tight-trace.patch"
fi
if grep -q 'fairlady_v79_fd_mask' "$SRC/bsd/vfs/vfs_syscalls.c"; then
  : # v79 patch 0041 supersedes the v78 fd-mask anchors
elif ! grep -q 'fairlady_v77_fd_mask |= (1U << fd);' "$SRC/bsd/vfs/vfs_syscalls.c" ||
   ! grep -q '(fairlady_v77_fd_mask & (1U << fd)) != 0;' "$SRC/bsd/vfs/vfs_syscalls.c" ||
   ! grep -q 'fairlady_v77_match(p, fd) || fairlady_v77_d_n >= 4' "$SRC/bsd/vfs/vfs_syscalls.c" ||
   ! grep -q 'Opening anything else (VoiceOver, Accessibility, etc.) must not' "$SRC/bsd/vfs/vfs_syscalls.c"; then
  echo "BLOCKED: v78 SILManager fd-mask tight trace patch incomplete or weak" >&2
  exit 1
fi

# v79 patch 0041: complete SILManager manifest access tracer.  Every open1()
# success for the six manifest basenames arms a 32-bit fd mask and emits a
# protected |V79O line (covers open/openat/open_extended/open_dprotected_np/
# openbyid_np), failed wrapper opens emit |V79E, fstat/lseek/read emit
# |V79F/|V79L/|V79D, readv emits |V79V and mmap emits |V79M.  The journal
# evictor protects |V79 lines; retired v76/v77 lines are no longer logged.
if ! grep -q 'fairlady_v79_fd_mask' "$SRC/bsd/vfs/vfs_syscalls.c"; then
  git -C "$SRC" apply --whitespace=nowarn "$REPO/xnu12377/patches/0041-fairlady-v79-silmanager-open1-readv-mmap-trace.patch"
fi
if ! grep -q 'fairlady_v79_note_open_ok(p, ndp->ni_vp, flags, indx);' "$SRC/bsd/vfs/vfs_syscalls.c" ||
   ! grep -q 'fairlady_v79_note_readv(p, fd, iovcnt, (long long)offset, flags, error,' "$SRC/bsd/kern/sys_generic.c" ||
   ! grep -q 'fairlady_v79_note_mmap(p, fd, (long long)user_size, prot, error);' "$SRC/bsd/kern/kern_mman.c" ||
   ! grep -q 'memcmp(fairlady_v71_journal + pos, "|V79", 4)' "$SRC/bsd/kern/kern_exec.c" ||
   ! grep -q '|V79D f=%d n=%lld o=%lld fl=%x e=%d r=%lld b=%016llx' "$SRC/bsd/vfs/vfs_syscalls.c"; then
  echo "BLOCKED: v79 SILManager open1/readv/mmap trace patch incomplete or weak" >&2
  exit 1
fi
if ! grep -q 'FAIRLADY XNU V43 LIVE_OBSERVER MAILBOX' "$SRC/osfmk/console/fairlady_early_screen.c" ||
   ! grep -q 'fairlady_live_write_panic' "$SRC/osfmk/console/fairlady_early_screen.c" ||
   ! grep -q 'FAIRLADY_LIVE_MAGIC' "$SRC/osfmk/console/fairlady_live.h"; then
  echo "BLOCKED: v43 live observer early-screen/mailbox overlay not present in $SRC" >&2
  exit 1
fi

# annibale's build-macos.sh re-syncs xnu/files over $SRC on every invocation, so the
# v29 patched MiniFramebuffer*.inc files must live in the second overlay directory
# (xnu26/files, copied last) or the original SM8750 DISPCC 0x0af00000 constants return.
if ! grep -q '0x09ba2000UL' "$SRC/iokit/Kernel/MiniFramebufferFlip.inc"; then
  echo "BLOCKED: v29 MiniFramebufferFlip.inc patch not present in $SRC" >&2
  exit 1
fi
if ! grep -q '#define DCS_DEFAULT             0u' "$SRC/iokit/Kernel/MiniFramebufferDCS.inc"; then
  echo "BLOCKED: v29 MiniFramebufferDCS.inc patch not present in $SRC" >&2
  exit 1
fi
if ! grep -q 'S6.01 IOFINDBSD_ENTER' "$SRC/iokit/bsddev/IOKitBSDInit.cpp"; then
  echo "BLOCKED: v30 IOFindBSDRoot S6.01–S6.05 markers not present in $SRC" >&2
  exit 1
fi
if ! grep -q 'V30 LOGO MODE' "$SRC/osfmk/console/fairlady_early_screen.c"; then
  echo "BLOCKED: v30 logo-clean early screen override not present in $SRC" >&2
  exit 1
fi
if ! grep -q 'V31 LOGO MODE' "$SRC/osfmk/console/fairlady_early_screen.c"; then
  echo "BLOCKED: v31 logo-clean early screen version not present in $SRC" >&2
  exit 1
fi
if ! grep -q 'S6.09 PRE_SECURE_BSDROOT' "$SRC/bsd/kern/bsd_init.c" ||
   ! grep -q 'S6.21 LOAD_INIT_RETURNED' "$SRC/bsd/kern/bsd_init.c"; then
  echo "BLOCKED: v31 post-mount S6.09-S6.21 markers not present in $SRC" >&2
  exit 1
fi
if ! grep -q 'V31 skip non-annibale platform' "$SRC/bsd/dev/annibale/annibale_audio.c" ||
   ! grep -q 'V31 skip non-annibale platform' "$SRC/bsd/dev/annibale/annibale_adsp.c" ||
   ! grep -q 'V31 skip non-annibale platform' "$SRC/bsd/dev/annibale/annibale_audio_reach.c"; then
  echo "BLOCKED: v31 non-annibale platform guards missing in annibale audio/ADSP/Reach" >&2
  exit 1
fi
if ! grep -q '#define IPCC_PHYS                 0x01106000UL' "$SRC/bsd/dev/annibale/annibale_adsp.c" ||
   ! grep -q 'uint32_t try_boot = 0;' "$SRC/bsd/dev/annibale/annibale_adsp.c"; then
  echo "BLOCKED: v31 SM8850 IPCC base / try_boot=0 not present in annibale_adsp.c" >&2
  exit 1
fi
mkdir -p "$ANNIBALE_KERNEL/xnu26/files/iokit/Kernel"
cp "$SRC/iokit/Kernel/MiniFramebufferFlip.inc" "$ANNIBALE_KERNEL/xnu26/files/iokit/Kernel/MiniFramebufferFlip.inc"
cp "$SRC/iokit/Kernel/MiniFramebufferDCS.inc" "$ANNIBALE_KERNEL/xnu26/files/iokit/Kernel/MiniFramebufferDCS.inc"
echo "+ staged v29 patched MiniFramebufferFlip.inc/MiniFramebufferDCS.inc into $ANNIBALE_KERNEL/xnu26/files/iokit/Kernel" | tee -a "$LOG"
# build-macos.sh re-syncs annibale's xnu/files over $SRC on every invocation.
# Stage the v31-patched annibale drivers into the second overlay (copied last)
# so the platform guards and SM8850 IPCC/carveout bases are not reverted.
mkdir -p "$ANNIBALE_KERNEL/xnu26/files/bsd/dev/annibale"
cp "$SRC/bsd/dev/annibale/annibale_audio.c" \
   "$ANNIBALE_KERNEL/xnu26/files/bsd/dev/annibale/annibale_audio.c"
cp "$SRC/bsd/dev/annibale/annibale_adsp.c" \
   "$ANNIBALE_KERNEL/xnu26/files/bsd/dev/annibale/annibale_adsp.c"
cp "$SRC/bsd/dev/annibale/annibale_audio_reach.c" \
   "$ANNIBALE_KERNEL/xnu26/files/bsd/dev/annibale/annibale_audio_reach.c"
echo "+ staged v31 patched annibale_audio.c/annibale_adsp.c/annibale_audio_reach.c into $ANNIBALE_KERNEL/xnu26/files/bsd/dev/annibale" | tee -a "$LOG"

# v38: stage the fairlady VerifiedRoot/NativeUfs sources on every run (annibale does not
# ship bsd/dev/fairlady), generate the policy/anchor assembly from the verified public
# inputs, and inject the XNU_NATIVE_UFS/NATIVE_VERIFIED_BLOCK compile macros.
mkdir -p "$SRC/bsd/dev/fairlady"
for v38_file in fairlady_panic.c NativeUfs.cpp SmmuTakeover.h verified_root.h verified_root.c verified_root_xnu_crypto.c VerifiedBlockPolicy.h NativeUfsMedia.cpp NativeRamBlock.cpp SparseDisk.h SeedDisk.h PersistOverlay.h DirectDisk.h RootCommands.h FairladyAMFI.cpp fairlady_trust_catalog.h; do
  cp "$REPO/xnu12377/files/bsd/dev/fairlady/$v38_file" "$SRC/bsd/dev/fairlady/$v38_file"
done
if ! grep -q 'FAIRLADY_PANIC_REASON_MAX 1024U' "$SRC/bsd/dev/fairlady/fairlady_panic.c"; then
  echo "BLOCKED: v50 fairlady_panic.c does not carry the 1024-byte panic reason buffer" >&2
  exit 1
fi
python3 "$REPO/tools/gen-verified-root-inputs.py" \
  --assets-dir "$VERIFIED_ROOT_INPUTS" \
  --output "$SRC/bsd/dev/fairlady/verified_root_inputs.s" 2>&1 | tee -a "$LOG"
grep -q '_verified_root_policies' "$SRC/bsd/dev/fairlady/verified_root_inputs.s" || {
  echo "BLOCKED: generated verified_root_inputs.s missing policy table" >&2; exit 1;
}
if ! grep -q 'FAIRLADY XNU V38 NATIVEUFS_ROOT_VERIFIEDROOT' "$SRC/bsd/dev/fairlady/NativeUfs.cpp"; then
  echo "BLOCKED: v38 marker missing from staged NativeUfs.cpp" >&2
  exit 1
fi
if ! grep -q 'FAIRLADY XNU V46 NATIVEUFS_MEDIA_BDEVSW' "$SRC/bsd/dev/fairlady/NativeUfs.cpp" ||
   ! grep -q 'gNativeUfsBdevsw' "$SRC/bsd/dev/fairlady/NativeUfs.cpp" ||
   ! grep -q 'FAIRLADY XNU V46 NATIVEUFS_MEDIA' "$SRC/bsd/dev/fairlady/NativeUfsMedia.cpp" ||
   ! grep -q 'native_ufs_media_publish' "$SRC/bsd/dev/fairlady/NativeUfsMedia.cpp"; then
  echo "BLOCKED: v46 NativeUfsMedia/bdevsw overlay missing from staged fairlady sources" >&2
  exit 1
fi
if ! grep -q 'FAIRLADY XNU V54 NATIVERAMBLOCK_READY' "$SRC/bsd/dev/fairlady/NativeRamBlock.cpp" ||
   ! grep -q 'publishBlockDevice' "$SRC/bsd/dev/fairlady/NativeRamBlock.cpp" ||
   ! grep -q 'readWriteRaw' "$SRC/bsd/dev/fairlady/NativeRamBlock.cpp" ||
   ! grep -q 'FAIRLADY XNU V54 NATIVERAMBLOCK_MEDIA' "$SRC/bsd/dev/fairlady/NativeRamBlock.cpp"; then
  echo "BLOCKED: v54 NativeRamBlock publish/readWriteRaw overlay missing" >&2
  exit 1
fi
# v55: persistent Data-store failure telemetry (live mailbox substage_label),
# persistent label copies, safe strategy IOLog, and FUA fallback + flush.
if ! grep -q 'FAIRLADY XNU V54 DATA_STORE v55' "$SRC/bsd/dev/fairlady/NativeRamBlock.cpp" ||
   ! grep -q 'S6.27 DST st%u h%u g%u/%u' "$SRC/bsd/dev/fairlady/NativeRamBlock.cpp" ||
   ! grep -q 'S6.27 RWB %c b%llx' "$SRC/bsd/dev/fairlady/NativeRamBlock.cpp" ||
   grep -q 'block %s failed' "$SRC/bsd/dev/fairlady/NativeRamBlock.cpp" ||
   ! grep -q 'FAIRLADY XNU V55 STORE_FAIL' "$SRC/bsd/dev/fairlady/NativeUfs.cpp" ||
   ! grep -q 'fairlady_live_set_substage_label' "$SRC/osfmk/console/fairlady_early_screen.c" ||
   ! grep -q 'g_stage_label_copies' "$SRC/osfmk/console/fairlady_early_screen.c" ||
   ! grep -q 'fairlady_live_set_substage_label(telemetry)' "$SRC/bsd/dev/fairlady/NativeRamBlock.cpp" ||
   ! grep -q 'bool retried = false;' "$SRC/bsd/dev/fairlady/RootCommands.h" ||
   ! grep -q 'retried && status == kIOReturnSuccess' "$SRC/bsd/dev/fairlady/RootCommands.h"; then
  echo "BLOCKED: v55 store telemetry/label/FUA fallback overlay missing" >&2
  exit 1
fi
# v56: read-only IOKit AMFI service using the pinned v33 trustcache bundle.
if ! grep -q 'S6.28 AMFI READY' "$SRC/bsd/dev/fairlady/FairladyAMFI.cpp" ||
   ! grep -q 'AppleMobileFileIntegrity' "$SRC/bsd/dev/fairlady/FairladyAMFI.cpp" ||
   ! grep -q 'externalMethod' "$SRC/bsd/dev/fairlady/FairladyAMFI.cpp" ||
   ! grep -q 'selector != 6' "$SRC/bsd/dev/fairlady/FairladyAMFI.cpp" ||
   ! grep -q 'fltc_validate' "$SRC/bsd/dev/fairlady/FairladyAMFI.cpp" ||
   ! grep -q 'buf_map(bp, &map)' "$SRC/bsd/dev/fairlady/NativeRamBlock.cpp" ||
   ! grep -q 'buf_unmap(bp)' "$SRC/bsd/dev/fairlady/NativeRamBlock.cpp" ||
   ! grep -q 'S6.27 RWB %c b%llx n%u r%x p%u m%u' "$SRC/bsd/dev/fairlady/NativeRamBlock.cpp"; then
  echo "BLOCKED: v56/v57 AMFI service, UPL buf_map, or RWB telemetry overlay missing" >&2
  exit 1
fi
# v54: register NativeRamBlock.cpp in bsd/conf/files and add its IOResources
# personality to gIOKernelConfigTables.
if ! grep -q '^bsd/dev/fairlady/NativeRamBlock.cpp' "$SRC/bsd/conf/files"; then
  printf 'bsd/dev/fairlady/NativeRamBlock.cpp\t\t\tstandard\n' >> "$SRC/bsd/conf/files"
fi
if ! grep -q '^bsd/dev/fairlady/FairladyAMFI.cpp' "$SRC/bsd/conf/files"; then
  printf 'bsd/dev/fairlady/FairladyAMFI.cpp\t\t\tstandard\n' >> "$SRC/bsd/conf/files"
fi
python3 - "$SRC/iokit/KernelConfigTables.cpp" <<'PY'
import sys
from pathlib import Path
p = Path(sys.argv[1]); text = p.read_text()
if "'IOClass'         = NativeRamBlock" in text and "'IOMatchCategory' = NativeRamBlock" not in text:
    raise SystemExit('BLOCKED: partial v54 NativeRamBlock personality in KernelConfigTables.cpp')
if "'IOMatchCategory' = NativeRamBlock" not in text:
    idx = text.rfind('    \")";')
    if idx < 0:
        raise SystemExit('BLOCKED: KernelConfigTables.cpp final table terminator not found')
    block = '''#if defined(XNU_NATIVE_RAM_BLOCK) && XNU_NATIVE_RAM_BLOCK
    "   ,{"
    "     'IOClass'         = NativeRamBlock;"
    "     'IOMatchCategory' = NativeRamBlock;"
    "     'IOProviderClass' = IOResources;"
    "     'IOResourceMatch' = IOBSD;"
    "     'IOProbeScore'    = 1000:32;"
    "   }"
#endif
'''
    p.write_text(text[:idx] + block + text[idx:])
text = p.read_text()
if "'IOClass'         = AppleMobileFileIntegrity" in text and "'IOMatchCategory' = AppleMobileFileIntegrity" not in text:
    raise SystemExit('BLOCKED: partial v56 AppleMobileFileIntegrity personality in KernelConfigTables.cpp')
if "'IOMatchCategory' = AppleMobileFileIntegrity" not in text:
    idx = text.rfind('    \")";')
    if idx < 0:
        raise SystemExit('BLOCKED: KernelConfigTables.cpp final table terminator not found for v56 AMFI')
    block = '''#if defined(XNU_FAIRLADY_AMFI) && XNU_FAIRLADY_AMFI
    "   ,{"
    "     'IOClass'         = AppleMobileFileIntegrity;"
    "     'IOProviderClass' = IOResources;"
    "     'IOMatchCategory' = AppleMobileFileIntegrity;"
    "   }"
#endif
'''
    p.write_text(text[:idx] + block + text[idx:])
PY
if ! grep -q '^bsd/dev/fairlady/NativeRamBlock.cpp' "$SRC/bsd/conf/files" ||
   ! grep -q "IOMatchCategory' = NativeRamBlock" "$SRC/iokit/KernelConfigTables.cpp" ||
   ! grep -q "IOProviderClass' = IOResources" "$SRC/iokit/KernelConfigTables.cpp"; then
  echo "BLOCKED: v54 NativeRamBlock build registration missing" >&2
  exit 1
fi
if ! grep -q '^bsd/dev/fairlady/FairladyAMFI.cpp' "$SRC/bsd/conf/files" ||
   ! grep -q "IOMatchCategory' = AppleMobileFileIntegrity" "$SRC/iokit/KernelConfigTables.cpp"; then
  echo "BLOCKED: v56 AppleMobileFileIntegrity build registration missing" >&2
  exit 1
fi
if ! grep -q 'FAIRLADY XNU V45 RSA_SELF_CONTAINED' "$SRC/bsd/dev/fairlady/verified_root_xnu_crypto.c" ||
   grep -q 'rsa_make_pub(&' "$SRC/bsd/dev/fairlady/verified_root_xnu_crypto.c"; then
  echo "BLOCKED: v45 self-contained RSA verifier missing from staged verified_root_xnu_crypto.c" >&2
  exit 1
fi
python3 - "$ANNIBALE_KERNEL/xnu26/build-macos.sh" "$SRC" <<'PY'
import glob, os, sys
from pathlib import Path
script = Path(sys.argv[1]); src = Path(sys.argv[2])
text = script.read_text()
needle = 'RC_NONARCH_CFLAGS="-ffile-prefix-map=$SRC/= -Wno-reserved-identifier -Wno-reserved-macro-identifier"'
wanted = ['-DXNU_NATIVE_UFS=1', '-DNATIVE_VERIFIED_BLOCK=1', '-DNATIVE_VERIFIED_BLOCK_MULTI_POLICY=1',
          '-DXNU_NATIVE_RAM_BLOCK=1', '-DXNU_FAIRLADY_AMFI=1']
changed = False
if '-DXNU_NATIVE_UFS=1' not in text:
    if needle not in text:
        raise SystemExit('BLOCKED: annibale build-macos.sh RC_NONARCH_CFLAGS needle not found')
    text = text.replace(needle, needle[:-1] + ' ' + ' '.join(wanted) + '"', 1)
    changed = True
else:
    for flag in wanted:
        if flag not in text:
            marker = wanted[wanted.index(flag) - 1]
            old = marker + '"'
            if old not in text:
                raise SystemExit(f'BLOCKED: annibale build-macos.sh macro tail not found for {flag}')
            text = text.replace(old, marker + ' ' + flag + '"', 1)
            changed = True
script.write_text(text)
if changed:
    # Cached workspaces do not track compiler flag changes in kbuild dependencies:
    # force rebuild of the macro-sensitive objects and the final kernel link.
    for pattern in ('iokit/*/KernelConfigTables.o', 'bsd/*/NativeUfs.o',
                    'bsd/*/NativeRamBlock.o', 'bsd/*/FairladyAMFI.o', 'bsd/*/kern_exec.o',
                    'bsd/*/verified_root.o', 'bsd/*/verified_root_xnu_crypto.o',
                    'bsd/*/verified_root_inputs.o', '*/mach.development.bcm2837*'):
        for path in glob.glob(str(src / 'BUILD/obj/DEVELOPMENT_ARM64_BCM2837' / pattern)):
            os.remove(path)
    print('+ injected v54/v56 compile macros into annibale build-macos.sh (updated)', flush=True)
else:
    print('+ v54/v56 compile macros already present in annibale build-macos.sh', flush=True)
PY
echo "+ staged v38 VerifiedRoot sources/assembly and compile macros into $SRC" | tee -a "$LOG"

# Export headers, build the two open-source kernel libraries against them, then build the kernel.
run_logged bash "$ANNIBALE_KERNEL/xnu26/build-macos.sh" exporthdrs installhdrs
# XNU 12377 does not contain IOKit/storage headers (they come from IOStorageFamily).
# Export them into the same tree XNU compiles against before building bsd.
STORAGE_EXPORT="$SRC/BUILD/obj/EXPORT_HDRS/iokit/IOKit/storage"
mkdir -p "$STORAGE_EXPORT"
cp "$IOSTORAGE_FAMILY"/*.h "$STORAGE_EXPORT/"
# IOStorageFamily public headers include <TargetConditionals.h>; XNU 12377 kbuild
# does not otherwise expose it, while annibale's pinned tree ships the kernel-safe
# stand-in used for the pthread kext build.
cp "$ANNIBALE_KERNEL/xnu-deps/build/pthread/inc/TargetConditionals.h" \
  "$SRC/BUILD/obj/EXPORT_HDRS/iokit/TargetConditionals.h"
run_logged bash "$ANNIBALE_KERNEL/xnu26/deps-macos.sh" --stage2
run_logged bash "$ANNIBALE_KERNEL/xnu26/build-macos.sh"
if ! grep -q 'FAIRLADY XNU V47 ROOTAUTH' "$SRC/bsd/miscfs/apfs/apfs_vnops_write.inc" ||
   ! grep -q 'case FSIOC_KERNEL_ROOTAUTH:' "$SRC/bsd/miscfs/apfs/apfs_vnops_write.inc"; then
  echo "BLOCKED: v47 APFS ROOTAUTH overlay did not reach $SRC/bsd/miscfs/apfs/apfs_vnops_write.inc" >&2
  exit 1
fi

BUILT="$SRC/BUILD/obj/DEVELOPMENT_ARM64_BCM2837/mach.development.bcm2837"
cp "$BUILT" "$REPO/out/fairlady/kernel/kernel.macho"
python3 "$REPO/tools/qualify-fairlady-xnu12377.py" \
  --kernel "$REPO/out/fairlady/kernel/kernel.macho" \
  --source-lock "$REPO/resources/fairlady-xnu12377-source.json" \
  --build-log "$LOG" \
  --output "$REPO/out/fairlady/kernel/kernel.json"
