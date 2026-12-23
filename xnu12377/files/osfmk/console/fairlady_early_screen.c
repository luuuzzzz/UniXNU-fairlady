/*
 * fairlady v27 fault regs/backtrace, v28 slot-guarded multi-banner reporting,
 * v30 clean logo screen (suppress recoverable entry banner/substage overlays)
 * and S5.85..S5.99 markers retained; v29 adds the SM8850 DISPCC/gdsc and
 * DSI0 address correction in IOMobileFramebuffer (with optional panel paths
 * skipped by default), S6.00..S6.03 setconf/mountroot markers, and a compact
 * LOGO_MODE footer that stops the early stage list/diag band from erasing
 * the 192x240 Apple logo and 1216x2640 progress bar after LOGO_ENTER).
 *
 * This file is linked into xnu-12377.121.6 for the OnePlus 15T (fairlady /
 * SM8850) and is deliberately freestanding: fairlady_early_entry_c() runs from
 * _start before the MMU and before any kernel C runtime exists.  It paints the
 * GOP framebuffer directly so a photo can tell whether XNU executed _start,
 * arm_init, PE_init_platform, arm_vm_init (including the TTBR0/TTBR1 switch),
 * pmap bootstrap, PE_init_iokit, and vc_fairlady_boot_logo.
 *
 * v21/v22 additions (RAM-only, no UFS/GPT access):
 *  - raw boot_args diagnostics: boot_args PA, Revision/Version qword, Video
 *    fb/row/width/height/depth, physBase/memSize, runtime _mh_execute_header
 *    physical base and a DarwinBoot-compatible kernel-end derived args PA;
 *  - probe the live framebuffer base by its UniXNU background pixel signature
 *    (0x000B0C0F at the screen border) before clearing anything.  v21 photo
 *    geometry showed the UI was scanout-aligned for UniXNU (footer status at
 *    row 2254) while our footer was ~1024 rows too high, i.e. drawing through
 *    the 0xFC300000 fallback rather than the actual scanout base.  The probe is
 *    a RAM read-only search over [0xFB000000,0xFE000000); it does not touch
 *    UFS/GPT.  v23 keeps the probe as a diagnostic field only: raw GOP
 *    Video.v_baseAddr is authoritative when present (the border-colour probe
 *    can match a base shifted by whole background rows);
 *  - S4.31..S4.41 finer markers around arm_vm_physmap_init/slide/granular
 *    protection, plus a cheap "SUB" progress line for repeated helper calls;
 *  - a fixed diagnostic band at code rows 1036..1386.
 * v23 additions:
 *  - keep drawing after set_mmu_ttb(invalid_ttep) through a 2 MiB-block
 *    Normal-NC/WRITECOMB+NX kernel VA alias mapped in arm_vm_init before the
 *    TTBR0 switch (no phystokv() on the low framebuffer PA);
 *  - a rolling 12-row stage list (PGRAN/PHELP calls only update SUB), so
 *    S4.5..S4.10 remain visible in the final photo.
 * v24 additions:
 *  - S4.11..S4.99 and S5.xx markers are drawn only through g_fb_alias (the
 *    verified high-VA FB alias mapped in arm_vm_init), never through vinfo or
 *    a low physical address after the TTBR0 switch;
 *  - early EL1 synchronous faults and panics paint ESR/ELR/FAR/SPSR plus the
 *    last stage into the header band via g_fb_alias (dc cvac + dsb sy), so a
 *    silent stop after S4.10 becomes a visible FAULT/PANIC banner;
 *  - a watchdog SUB line identifies the last kernel_startup subsystem entry.
 * v25 changes:
 *  - the v24 device photo reached S4.87 PRE_PE_CPU and panicked at
 *    gic_v3_irq.c:573 because scripts/make-fairlady-adt.py emitted the GIC
 *    node as /arm-io/intc; v25 renames the ADT node to /arm-io/gic (the
 *    marker banner only bumps V24 -> V25 so the build is unambiguously new).
 * v26 changes:
 *  - the v25 device photo reached S5.36 PRE_STARTUP_EARLY after the logo and
 *    panicked in mc_provider.c:505 (SHA-384 self-test failed); v26 fixes the
 *    minicrypto SHA2 capability field and forces SHA-384/SHA-512 to scalar
 *    compression (the marker banner bumps V25 -> V26; v27 adds fault regs/backtrace).
 *
 * The code uses no FP/SIMD and no external library calls (constant /10 is
 * lowered to arm64 udiv), and is built with -ffreestanding -fno-builtin
 * -fno-stack-protector
 * -mgeneral-regs-only -fno-jump-tables by osfmk/conf/Makefile.arm64.
 */
typedef unsigned char  f_u8;
typedef unsigned int   f_u32;
typedef unsigned long  f_u64;

#include "fairlady_live.h"

#define FB_FALLBACK_PA       0x00000000FC300000ULL
#define FB_FALLBACK_WIDTH    1216U
#define FB_FALLBACK_HEIGHT   2640U
#define FB_FALLBACK_ROWBYTES 4864U
#define FB_PROBE_START       0x00000000FB000000ULL
#define FB_PROBE_END         0x00000000FE000000ULL
#define FB_PROBE_STEP        0x1000ULL
/* Highest byte sampled below (y=2490, right edge x=1211) plus one. */
#define FB_PROBE_MAX_READ    (2490ULL * 4864ULL + 4848ULL)
#define FB_BG_PIXEL          0x000B0C0FU  /* UniXNU PIXEL(0x0B,0x0C,0x0F), BGRA bytes */
#define FB_ACCENT_PIXEL      0x002A5BD7U  /* UniXNU PIXEL(0x2A,0x5B,0xD7) selected card */
#define BA_PHYS_BASE_OFF     0x10ULL
#define BA_MEM_SIZE_OFF      0x18ULL
#define BA_VIDEO_BASE_OFF    0x28ULL
#define BA_VIDEO_ROW_OFF     0x38ULL
#define BA_VIDEO_WIDTH_OFF   0x40ULL
#define BA_VIDEO_HEIGHT_OFF  0x48ULL
#define BA_VIDEO_DEPTH_OFF   0x50ULL
#define BA_CMDLINE_OFF       0x6cULL
#define FB_USE_FALLBACK      1U
#define FB_USE_RAW           2U
#define FB_USE_PROBE         4U
#define FB_USE_RECOVERED     8U
#define FB_USE_PROBE_OR_RAW  16U
#define STAGE_RING           12U
#define STAGE_TOP_Y          430U
#define STAGE_STEP_Y         48U
#define STAGE_BAR_H          44U

/* 16 KiB bootstrap stack used only between _start and start_first_cpu. */
f_u8 fairlady_early_stack[16384] __attribute__((aligned(16), used));

/* Address of the Mach-O header as executed before the MMU is on (a runtime PA). */
extern const f_u8 _mh_execute_header[];

static f_u64 g_fb_base;
static f_u32 g_fb_width;
static f_u32 g_fb_height;
static f_u32 g_fb_rowbytes;
static f_u32 g_fb_stride_px;
static f_u32 g_fb_depth;
static f_u64 g_boot_args_pa;
static f_u64 g_ba_selected_pa;
static f_u64 g_ba_r0;
static f_u64 g_kernel_pa_hint;
static f_u64 g_ba_recovered_pa;
static f_u64 g_ba_recovered_r0;
static f_u32 g_screen_ready;
static f_u32 g_screen_kva;
static f_u32 g_stage_lines;
static f_u64 g_draw_base;      /* active framebuffer VA/PA for the current phase */
static f_u64 g_fb_alias;       /* kernel high-VA alias of the FB mapped in arm_vm_init */
static f_u32 g_vm_phase;       /* 1: drawing through g_fb_alias, needs dc cvac */
static const char *g_stage_labels[STAGE_RING];
static char g_stage_label_copies[STAGE_RING][48];
static f_u32 g_stage_colors[STAGE_RING];
static f_u32 g_trace_count;
static f_u32 g_trace_colors[40];
static f_u32 g_ba_raw_width;
static f_u32 g_ba_raw_height;
static f_u32 g_ba_raw_rowbytes;
static f_u32 g_ba_raw_depth;
static f_u64 g_ba_raw_fb;
static f_u64 g_ba_phys_base;
static f_u64 g_ba_mem_size;
static f_u64 g_probe_fb;
static f_u64 g_dram_base;
static f_u64 g_dram_size;
static f_u32 g_fb_use;
static f_u32 g_sub_count;
static f_u32 g_last_stage;
static const char *g_last_label;
static char g_last_label_copy[48];
static f_u32 g_banner_events;
static f_u32 g_logo_mode;       /* v29: logo handoff; compact footer only */
static f_u32 g_banner_slot_kind[3]; /* v28: 0 empty, 1 entry report, 2 confirmed panic */
static f_u32 g_hk_count;
static f_u32 g_vf_ok_count;
static f_u32 g_vf_fail_count;
static f_u32 g_fast_ok_count;
static f_u32 g_recover_ok_count;
static f_u32 g_fault_entry_count;
static f_u32 g_panic_count;
static f_u64 g_vf_last_result;
static f_u32 g_fault_enter_seen;
static f_u64 g_fault_enter_last_far;
static f_u32 g_fault_enter_first;
static f_u32 g_fault_enter_write;
static f_u32 g_fault_handler_kind;
static f_u64 g_fault_handler_result;
/* v43: shared CPU0/CPU1 live observer mailbox (see fairlady_live.h). */
static f_u64 g_live_pa;
static f_u64 g_live_alias;
static f_u32 g_live_active;

/* Keep all v20/v21/v22 marker literals and add the v23 build marker in one used blob. */
static const char fairlady_build_markers[] __attribute__((used)) =
	"FAIRLADY XNU V20 ULTRA-EARLY SCREEN MARKER\0"
	"FAIRLADY XNU V21 ULTRA-EARLY VM MARKER\0"
	"FAIRLADY XNU V22 ULTRA-EARLY VM DIAG\0"
	"FAIRLADY XNU V23 ULTRA-EARLY VM ALIAS\0"
	"FAIRLADY XNU V24 POST_VM_MARKERS FAULT_BANNER\0"
	"FAIRLADY XNU V25 GIC_NODE_FIX POST_S4_87\0"
	"EARLY DIAGNOSTIC V25 ALIAS-ONLY FB WRITE\0"
	"FAIRLADY XNU V26 MINICRYPTO_SHA384_FIX\0"
	"EARLY DIAGNOSTIC V26 MINICRYPTO_SHA384_FIX\0"
	"FAIRLADY XNU V27 FAULT_REGS_BACKTRACE\0"
	"EARLY DIAGNOSTIC V27 FAULT_REGS_BACKTRACE\0"
	"EARLY DIAGNOSTIC V27 FAULT_REGS_BACKTRACE ENTRY\0"
	"EARLY DIAGNOSTIC V27 FAULT_REGS_BACKTRACE PANIC\0"
	"V27 REG_BT EVT=\0"
	"FAIRLADY XNU V28 FAULT_ATTRS_SLOT_GUARD\0"
	"EARLY DIAGNOSTIC V28 FAULT_ATTRS_SLOT_GUARD\0"
	"EARLY DIAGNOSTIC V28 ENTRY REPORT NOT PANIC\0"
	"EARLY DIAGNOSTIC V28 PANIC CONFIRMED\0"
	"V28 REG_BT_SLOT EVT=\0"
	"FAIRLADY XNU V29 DISPCC_SM8850 LOGO_CLEAN\0"
	"EARLY DIAGNOSTIC V29 DISPCC_SM8850 LOGO_CLEAN\0"
	"EARLY DIAGNOSTIC V29 ENTRY REPORT NOT PANIC\0"
	"EARLY DIAGNOSTIC V29 PANIC CONFIRMED\0"
	"V29 REG_BT_SLOT EVT=\0"
	"V29 LOGO MODE\0"
	"FAIRLADY XNU V30 ROOT_MARKERS LOGO_CLEAN\0"
	"EARLY DIAGNOSTIC V30 ROOT_MARKERS LOGO_CLEAN\0"
	"EARLY DIAGNOSTIC V30 ENTRY REPORT NOT PANIC\0"
	"EARLY DIAGNOSTIC V30 PANIC CONFIRMED\0"
	"V30 REG_BT_SLOT EVT=\0"
	"V30 LOGO MODE\0"
	"FAIRLADY XNU V31 POST_MOUNT_PLATFORM_GUARD\0"
	"EARLY DIAGNOSTIC V31 POST_MOUNT_PLATFORM_GUARD\0"
	"EARLY DIAGNOSTIC V31 ENTRY REPORT NOT PANIC\0"
	"EARLY DIAGNOSTIC V31 PANIC CONFIRMED\0"
	"V31 REG_BT_SLOT EVT=\0"
	"V31 LOGO MODE\0"
	"FAIRLADY XNU V43 LIVE_OBSERVER MAILBOX\0"
	"EARLY DIAGNOSTIC V43 LIVE_OBSERVER\0"
	"EARLY DIAGNOSTIC V43 PANIC WAIT REBOOT\0"
	"V43 LIVE OBSERVER\0";

static f_u32 stage_color(f_u32 stage);
static f_u32 draw_stage_id(f_u32 x, f_u32 y, f_u32 stage, f_u32 scale, f_u32 color);
f_u64 fairlady_early_fb_bytes(void);

/* v43 live observer mailbox helpers (freestanding, no library calls). */
static f_u64
fairlady_live_now(void)
{
	f_u64 v = 0ULL;
#if defined(__aarch64__)
	__asm__ volatile("isb" ::: "memory");
	__asm__ volatile("mrs %0, cntpct_el0" : "=r"(v));
#endif
	return v;
}

static void
fairlady_live_copy_str(volatile char *dst, f_u32 cap, const char *src)
{
	f_u32 i = 0U;
	if (cap == 0U) {
		return;
	}
	if (src != (const char *)0) {
		while ((i + 1U < cap) && (src[i] != '\0')) {
			dst[i] = src[i];
			i++;
		}
	}
	dst[i] = '\0';
}

static void
fairlady_keep_label_copy(char *dst, f_u32 cap, const char *src)
{
	f_u32 i = 0U;
	if (cap == 0U) {
		return;
	}
	if (src != (const char *)0) {
		while ((i + 1U < cap) && (src[i] != '\0')) {
			dst[i] = src[i];
			i++;
		}
	}
	dst[i] = '\0';
}

static void
fairlady_keep_last_label(const char *label)
{
	fairlady_keep_label_copy(g_last_label_copy, (f_u32)sizeof(g_last_label_copy), label);
	g_last_label = g_last_label_copy;
}

static void
fairlady_live_copy_reason(volatile char *dst, f_u32 cap, const char *src)
{
	f_u32 i = 0U;
	char c;
	if (cap == 0U) {
		return;
	}
	if (src != (const char *)0) {
		while ((i + 1U < cap) && (src[i] != '\0')) {
			c = src[i];
			if ((c == '\r') || (c == '\n')) {
				c = ' ';
			}
			if (((unsigned char)c < 0x20U) || ((unsigned char)c > 0x7eU)) {
				c = '?';
			}
			dst[i] = c;
			i++;
		}
	}
	dst[i] = '\0';
}

static volatile FAIRLADY_LIVE_MAILBOX *
fairlady_live_ptr(void)
{
	if (g_live_active == 0U) {
		return (volatile FAIRLADY_LIVE_MAILBOX *)0;
	}
	if (g_live_alias >= 0xFFFF000000000000ULL) {
		return (volatile FAIRLADY_LIVE_MAILBOX *)g_live_alias;
	}
	if (g_vm_phase != 0U) {
		return (volatile FAIRLADY_LIVE_MAILBOX *)0;
	}
	return (volatile FAIRLADY_LIVE_MAILBOX *)g_live_pa;
}

static void
fairlady_live_commit(void)
{
#if defined(__aarch64__)
	f_u64 base;
	f_u64 addr;
	f_u64 end;
	if (g_live_active == 0U) {
		return;
	}
	base = (g_live_alias >= 0xFFFF000000000000ULL) ? g_live_alias : g_live_pa;
	addr = base & ~63ULL;
	end = addr + (f_u64)sizeof(FAIRLADY_LIVE_MAILBOX);
	__asm__ volatile("dsb sy" ::: "memory");
	while (addr < end) {
		__asm__ volatile("dc cvac, %0" :: "r"(addr) : "memory");
		addr += 64ULL;
	}
	__asm__ volatile("dsb sy" ::: "memory");
	__asm__ volatile("isb" ::: "memory");
#endif
}

/* v55: keep one short diagnostic string in the unused mailbox substage_label
 * slot (the UEFI live report prints it as label=).  Callers use it for Data
 * store / strategy failure telemetry that must survive the 48-entry stage ring
 * being filled by later dyld probes. */
void
fairlady_live_set_substage_label(const char *label)
{
	volatile FAIRLADY_LIVE_MAILBOX *m = fairlady_live_ptr();
	if (m == (volatile FAIRLADY_LIVE_MAILBOX *)0) {
		return;
	}
	fairlady_live_copy_str(m->substage_label, (f_u32)sizeof(m->substage_label), label);
	fairlady_live_commit();
}

/* v58: persistent numeric substage code (e.g. Data mount result) that later
 * substage_label rewrites cannot overwrite. */
void
fairlady_live_set_substage_code(f_u32 code)
{
	volatile FAIRLADY_LIVE_MAILBOX *m = fairlady_live_ptr();
	if (m == (volatile FAIRLADY_LIVE_MAILBOX *)0) {
		return;
	}
	m->substage = code;
	fairlady_live_commit();
}

/* v61: persistent diagnostic note mirrored into the 1024-byte mailbox
 * panic_reason slot (printed by the UEFI live report as panic_reason=).
 * Used for the BRK #0 x0 assertion string so later ring churn cannot erase it. */
void
fairlady_live_set_diag_note(const char *note)
{
	volatile FAIRLADY_LIVE_MAILBOX *m = fairlady_live_ptr();
	if (m == (volatile FAIRLADY_LIVE_MAILBOX *)0) {
		return;
	}
	fairlady_live_copy_reason(m->panic_reason, (f_u32)sizeof(m->panic_reason), note);
	fairlady_live_commit();
}

static void
fairlady_live_add_log(volatile FAIRLADY_LIVE_MAILBOX *m, f_u32 stage,
    const char *label, f_u64 now)
{
	f_u32 head;
	f_u32 i = 0U;
	volatile FAIRLADY_LIVE_LOG_ENTRY *e;
	if (m == (volatile FAIRLADY_LIVE_MAILBOX *)0) {
		return;
	}
	head = m->log_head % FAIRLADY_LIVE_LOG_CAP;
	e = &m->log[head];
	e->seq = m->log_count;
	e->stage = stage;
	e->time_cntpct = now;
	if (label != (const char *)0) {
		while ((i + 1U < (f_u32)sizeof(e->label)) && (label[i] != '\0')) {
			e->label[i] = label[i];
			i++;
		}
	}
	e->label[i] = '\0';
	m->log_head = (head + 1U) % FAIRLADY_LIVE_LOG_CAP;
	m->log_count = m->log_count + 1U;
}

static void
fairlady_live_init(f_u64 boot_args_pa, f_u64 kernel_pa)
{
	volatile const char *cmd;
	volatile FAIRLADY_LIVE_MAILBOX *m;
	f_u64 parsed;
	f_u32 i;
	f_u32 j;
	f_u32 digits;
	f_u32 d;
	char c;
	const char token[] = "fairlady-live=";

	g_live_pa = 0ULL;
	g_live_alias = 0ULL;
	g_live_active = 0U;
	if ((boot_args_pa < 0x100000ULL) || (boot_args_pa >= 0x1000000000ULL)) {
		return;
	}
	cmd = (volatile const char *)(boot_args_pa + BA_CMDLINE_OFF);
	i = 0U;
	while (i + 14U < 1024U) {
		for (j = 0U; j < 14U; j++) {
			if (cmd[i + j] != token[j]) {
				break;
			}
		}
		if (j == 14U) {
			break;
		}
		i++;
	}
	if (i + 14U >= 1024U) {
		return;
	}
	i += 14U;
	parsed = 0ULL;
	digits = 0U;
	while (i < 1024U) {
		c = cmd[i];
		if ((c >= '0') && (c <= '9')) {
			d = (f_u32)(c - '0');
		} else if ((c >= 'a') && (c <= 'f')) {
			d = (f_u32)(c - 'a') + 10U;
		} else if ((c >= 'A') && (c <= 'F')) {
			d = (f_u32)(c - 'A') + 10U;
		} else {
			break;
		}
		if (digits >= 16U) {
			return;
		}
		parsed = (parsed << 4) | (f_u64)d;
		digits++;
		i++;
	}
	if ((digits == 0U) || ((parsed & 0xFFFULL) != 0ULL) ||
	    (parsed < 0x100000ULL) || (parsed >= 0x8000000000ULL)) {
		return;
	}
	m = (volatile FAIRLADY_LIVE_MAILBOX *)parsed;
	if ((m->magic != FAIRLADY_LIVE_MAGIC) ||
	    (m->version != FAIRLADY_LIVE_VERSION) ||
	    (m->size != (unsigned short)sizeof(FAIRLADY_LIVE_MAILBOX))) {
		return;
	}
	g_live_pa = parsed;
	g_live_active = 1U;
	m->boot_args_pa = boot_args_pa;
	m->kernel_pa = kernel_pa;
	m->live_pa = parsed;
	m->owner = FAIRLADY_LIVE_OWNER_RUNNING;
	m->heartbeat = m->heartbeat + 1U;
	m->time_cntpct = fairlady_live_now();
	fairlady_live_add_log(m, 0U, "S0 LIVE_INIT", m->time_cntpct);
	fairlady_live_commit();
}

void
fairlady_early_set_live_alias(f_u64 live_kva)
{
	if (g_live_active == 0U) {
		return;
	}
	if (live_kva >= 0xFFFF000000000000ULL) {
		g_live_alias = live_kva;
	} else {
		g_live_alias = 0ULL;
		g_live_active = 0U;
	}
}

f_u64
fairlady_early_live_pa(void)
{
	return (g_live_active != 0U) ? g_live_pa : 0ULL;
}

static void
fairlady_live_sync_screen(void)
{
	volatile FAIRLADY_LIVE_MAILBOX *m = fairlady_live_ptr();
	if (m == (volatile FAIRLADY_LIVE_MAILBOX *)0) {
		return;
	}
	m->screen_ready = 1U;
	m->fb_width = g_fb_width;
	m->fb_height = g_fb_height;
	m->fb_rowbytes = g_fb_rowbytes;
	m->heartbeat = m->heartbeat + 1U;
	m->time_cntpct = fairlady_live_now();
	fairlady_live_commit();
}

static void
fairlady_live_write_stage(f_u32 stage, const char *label)
{
	volatile FAIRLADY_LIVE_MAILBOX *m = fairlady_live_ptr();
	f_u64 now;
	if (m == (volatile FAIRLADY_LIVE_MAILBOX *)0) {
		return;
	}
	now = fairlady_live_now();
	fairlady_keep_last_label(label);
	m->heartbeat = m->heartbeat + 1U;
	m->stage = stage;
	m->stage_count = m->stage_count + 1U;
	m->time_cntpct = now;
	m->last_stage_cntpct = now;
	fairlady_live_copy_str(m->stage_label, (f_u32)sizeof(m->stage_label), label);
	fairlady_live_copy_str(m->last_label, (f_u32)sizeof(m->last_label), label);
	fairlady_live_add_log(m, stage, label, now);
	fairlady_live_commit();
}

/* v58: mailbox-only trace for high-frequency lifecycle events; does not redraw
 * the early screen diagnostic overlay. */
void
fairlady_live_trace_stage(f_u32 stage, const char *label)
{
	fairlady_live_write_stage(stage, label);
}

/* v65: append one entry to the 48-entry mailbox stage ring without touching
 * stage / stage_count / stage_label / last_label / heartbeat, so high-frequency
 * IOKit MIG getter telemetry cannot overwrite the boot stage diagnostics.
 *
 * v71: v65-v67 IOKit getter events (6500..6599) are counters only now.  In the
 * v70 run they emitted >10 entries per second and constantly replaced the
 * 48-entry ring, hiding backboardd/SpringBoard stderr and exit ordering.
 * Their counters and fairlady_v65/v67_format_extra() summaries stay intact. */
#define FAIRLADY_V71_IOKIT_EVENT_BASE 6500U
#define FAIRLADY_V71_IOKIT_EVENT_END  6599U
void
fairlady_early_log_event(f_u32 stage, const char *label)
{
	volatile FAIRLADY_LIVE_MAILBOX *m = fairlady_live_ptr();

	if (m == (volatile FAIRLADY_LIVE_MAILBOX *)0) {
		return;
	}
	if (stage >= FAIRLADY_V71_IOKIT_EVENT_BASE &&
	    stage <= FAIRLADY_V71_IOKIT_EVENT_END) {
		return;
	}
	fairlady_live_add_log(m, stage, label, fairlady_live_now());
	fairlady_live_commit();
}

static void
fairlady_live_update_fault(void)
{
	volatile FAIRLADY_LIVE_MAILBOX *m = fairlady_live_ptr();
	if (m == (volatile FAIRLADY_LIVE_MAILBOX *)0) {
		return;
	}
	m->fault_count = g_fault_entry_count;
	m->banner_count = g_banner_events;
	m->last_fault_kind = g_fault_handler_kind;
	m->last_fault_result = g_fault_handler_result;
	m->hk_count = g_hk_count;
	m->vf_ok_count = g_vf_ok_count;
	m->vf_fail_count = g_vf_fail_count;
	m->fast_ok_count = g_fast_ok_count;
	m->recover_ok_count = g_recover_ok_count;
	m->stage = g_last_stage;
	fairlady_live_copy_str(m->last_label, (f_u32)sizeof(m->last_label), g_last_label);
	m->heartbeat = m->heartbeat + 1U;
	m->time_cntpct = fairlady_live_now();
	fairlady_live_commit();
}

static void
fairlady_live_fault_regs(f_u64 esr, f_u64 far, f_u64 elr, f_u64 spsr)
{
	volatile FAIRLADY_LIVE_MAILBOX *m = fairlady_live_ptr();
	if (m == (volatile FAIRLADY_LIVE_MAILBOX *)0) {
		return;
	}
	m->esr = esr;
	m->far = far;
	m->elr = elr;
	m->spsr = spsr;
	fairlady_live_commit();
}

static void
fairlady_live_write_panic(const char *reason)
{
	volatile FAIRLADY_LIVE_MAILBOX *m = fairlady_live_ptr();
	f_u64 now;
	if (m == (volatile FAIRLADY_LIVE_MAILBOX *)0) {
		return;
	}
	now = fairlady_live_now();
	m->owner = FAIRLADY_LIVE_OWNER_PANIC;
	m->panic_count = g_panic_count;
	m->fault_count = g_fault_entry_count;
	m->banner_count = g_banner_events;
	m->last_fault_kind = g_fault_handler_kind;
	m->last_fault_result = g_fault_handler_result;
	m->stage = g_last_stage;
	fairlady_live_copy_str(m->last_label, (f_u32)sizeof(m->last_label), g_last_label);
	fairlady_live_copy_reason(m->panic_reason, (f_u32)sizeof(m->panic_reason), reason);
	m->heartbeat = m->heartbeat + 1U;
	m->time_cntpct = now;
	fairlady_live_add_log(m, g_last_stage, "PANIC CONFIRMED", now);
	fairlady_live_commit();
}

/* 5x7 glyphs, five bits per row, MSB = leftmost column. */
static const f_u8 font5x7[128][7] = {
	[' '] = {0x00,0x00,0x00,0x00,0x00,0x00,0x00},
	['!'] = {0x04,0x04,0x04,0x04,0x04,0x00,0x04},
	['-'] = {0x00,0x00,0x00,0x1F,0x00,0x00,0x00},
	['.'] = {0x00,0x00,0x00,0x00,0x00,0x00,0x04},
	['/'] = {0x01,0x01,0x02,0x04,0x08,0x10,0x10},
	[':'] = {0x00,0x04,0x00,0x00,0x04,0x00,0x00},
	['='] = {0x00,0x00,0x1F,0x00,0x1F,0x00,0x00},
	['0'] = {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E},
	['1'] = {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},
	['2'] = {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F},
	['3'] = {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E},
	['4'] = {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02},
	['5'] = {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
	['6'] = {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E},
	['7'] = {0x1F,0x01,0x02,0x04,0x08,0x08,0x08},
	['8'] = {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E},
	['9'] = {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C},
	['A'] = {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11},
	['B'] = {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},
	['C'] = {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E},
	['D'] = {0x1E,0x11,0x11,0x11,0x11,0x11,0x1E},
	['E'] = {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F},
	['F'] = {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},
	['G'] = {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F},
	['H'] = {0x11,0x11,0x11,0x1F,0x11,0x11,0x11},
	['I'] = {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E},
	['J'] = {0x07,0x02,0x02,0x02,0x02,0x12,0x0C},
	['K'] = {0x11,0x12,0x14,0x18,0x14,0x12,0x11},
	['L'] = {0x10,0x10,0x10,0x10,0x10,0x10,0x1F},
	['M'] = {0x11,0x1B,0x15,0x15,0x11,0x11,0x11},
	['N'] = {0x11,0x19,0x15,0x13,0x11,0x11,0x11},
	['O'] = {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E},
	['P'] = {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10},
	['Q'] = {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D},
	['R'] = {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11},
	['S'] = {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E},
	['T'] = {0x1F,0x04,0x04,0x04,0x04,0x04,0x04},
	['U'] = {0x11,0x11,0x11,0x11,0x11,0x11,0x0E},
	['V'] = {0x11,0x11,0x11,0x11,0x11,0x0A,0x04},
	['W'] = {0x11,0x11,0x11,0x15,0x15,0x15,0x0A},
	['X'] = {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11},
	['Y'] = {0x11,0x11,0x0A,0x04,0x04,0x04,0x04},
	['Z'] = {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F},
	['_'] = {0x00,0x00,0x00,0x00,0x00,0x00,0x1F},
};

static inline void screen_barrier(void)
{
#if defined(__aarch64__)
	__asm__ volatile("dsb sy" ::: "memory");
#endif
}

static void fill_rect(f_u32 x, f_u32 y, f_u32 w, f_u32 h, f_u32 color)
{
	volatile f_u32 *p;
	f_u32 row, col;

	if (!g_screen_ready || x >= g_fb_width || y >= g_fb_height) {
		return;
	}
	if (x + w > g_fb_width) {
		w = g_fb_width - x;
	}
	if (y + h > g_fb_height) {
		h = g_fb_height - y;
	}
	p = (volatile f_u32 *)(g_draw_base + (f_u64)y * g_fb_rowbytes + (f_u64)x * 4ULL);
	for (row = 0; row < h; row++) {
		for (col = 0; col < w; col++) {
			p[col] = color;
		}
		p += g_fb_stride_px;
	}
}

static void clear_screen(f_u32 color)
{
	volatile f_u64 *p64;
	volatile f_u32 *p32;
	f_u64 words;
	f_u64 i;

	if (!g_screen_ready) {
		return;
	}
	if ((g_fb_rowbytes & 7U) == 0) {
		p64 = (volatile f_u64 *)g_draw_base;
		words = ((f_u64)g_fb_rowbytes * (f_u64)g_fb_height) >> 3;
		for (i = 0; i < words; i++) {
			p64[i] = ((f_u64)color << 32) | (f_u64)color;
		}
	} else {
		p32 = (volatile f_u32 *)g_draw_base;
		words = ((f_u64)g_fb_stride_px * (f_u64)g_fb_height);
		for (i = 0; i < words; i++) {
			p32[i] = color;
		}
	}
}

static void draw_char(f_u32 x, f_u32 y, char ch, f_u32 scale, f_u32 color)
{
	f_u32 u = (f_u32)(f_u8)ch;
	f_u32 row, col, sy, sx;
	volatile f_u32 *p;

	if (u >= 128U) {
		u = ' ';
	}
	for (row = 0; row < 7; row++) {
		f_u8 bits = font5x7[u][row];
		for (col = 0; col < 5; col++) {
			if ((bits & (f_u8)(0x10U >> col)) == 0) {
				continue;
			}
			for (sy = 0; sy < scale; sy++) {
				f_u32 py = y + row * scale + sy;
				if (py >= g_fb_height) {
					continue;
				}
				p = (volatile f_u32 *)(g_draw_base + (f_u64)py * g_fb_rowbytes +
				    (f_u64)(x + col * scale) * 4ULL);
				for (sx = 0; sx < scale; sx++) {
					if (x + col * scale + sx < g_fb_width) {
						p[sx] = color;
					}
				}
			}
		}
	}
}

static f_u32 draw_text(f_u32 x, f_u32 y, const char *s, f_u32 scale, f_u32 color)
{
	f_u32 cx = x;
	while (*s) {
		char c = *s++;
		if (c >= 'a' && c <= 'z') {
			c = (char)(c - 'a' + 'A');
		}
		draw_char(cx, y, c, scale, color);
		cx += 6U * scale;
	}
	return cx;
}

static f_u32 draw_hex(f_u32 x, f_u32 y, f_u64 v, f_u32 digits, f_u32 scale, f_u32 color)
{
	f_u32 i;
	for (i = 0; i < digits; i++) {
		f_u32 shift = (digits - 1U - i) * 4U;
		f_u32 nib = (f_u32)((v >> shift) & 0xFU);
		char c = (nib < 10U) ? (char)('0' + nib) : (char)('A' + nib - 10U);
		draw_char(x + i * 6U * scale, y, c, scale, color);
	}
	return x + digits * 6U * scale;
}

static f_u32 draw_dec(f_u32 x, f_u32 y, f_u32 v, f_u32 scale, f_u32 color)
{
	char buf[12];
	f_u32 n = 0, i;
	if (v == 0) {
		draw_char(x, y, '0', scale, color);
		return x + 6U * scale;
	}
	while (v > 0U && n < 10U) {
		buf[n++] = (char)('0' + (v % 10U));
		v /= 10U;
	}
	for (i = 0; i < n; i++) {
		draw_char(x + i * 6U * scale, y, buf[n - 1U - i], scale, color);
	}
	return x + n * 6U * scale;
}

static void flush_fb_bytes(f_u64 base, f_u64 bytes)
{
	if (!g_vm_phase || bytes == 0ULL) {
		return;
	}
#if defined(__aarch64__)
	{
		f_u64 p = base & ~63ULL;
		f_u64 end = base + bytes;
		while (p < end) {
			__asm__ volatile("dc cvac, %0" : : "r"(p) : "memory");
			p += 64ULL;
		}
		__asm__ volatile("dsb sy" ::: "memory");
	}
#endif
}

static void flush_fb_rows(f_u32 y, f_u32 h)
{
	f_u64 base;
	if (!g_vm_phase || y >= g_fb_height || h == 0U) {
		return;
	}
	if (y + h > g_fb_height) {
		h = g_fb_height - y;
	}
	base = g_draw_base + (f_u64)y * (f_u64)g_fb_rowbytes;
	flush_fb_bytes(base, (f_u64)h * (f_u64)g_fb_rowbytes);
}

static void fairlady_select_draw_base(void)
{
	if (g_fb_alias >= 0xFFFF000000000000ULL) {
		g_draw_base = g_fb_alias;
		g_vm_phase = 1U;
	} else {
		g_draw_base = g_fb_base;
		g_vm_phase = 0U;
	}
}

/* v27: fault-handler counters shown at rows 1354..1385 in the diagnostic
 * band.  HK counts handle_kernel_abort entries, VFOK/VFFL count vm_fault()
 * results and VFR records the last KERN_* return value. */
static f_u32
fairlady_fault_stage_active(void)
{
	return ((g_last_stage >= 41U && g_last_stage < 700U) ||
	    (g_last_stage >= 5U && g_last_stage <= 7U)) ? 1U : 0U;
}

static f_u32
fairlady_fault_ui_active(void)
{
	if (g_screen_ready == 0U || g_fb_width < 640U ||
	    g_fb_height < 1400U ||
	    g_fb_alias < 0xFFFF000000000000ULL ||
	    fairlady_fault_stage_active() == 0U) {
		return 0U;
	}
	return 1U;
}

static f_u32
fairlady_fault_status_y(void)
{
	/* v29: once the logo is on screen, keep the status line above the compact
	 * bottom footer so the logo and progress bar remain unobstructed. */
	if (g_logo_mode != 0U && g_fb_height > 220U) {
		return g_fb_height - 126U;
	}
	return 1354U;
}

static void
draw_fault_status_line(void)
{
	f_u32 x, y;
	const f_u32 grey = 0xFFA0A0A0U;
	const f_u32 white = 0xFFFFFFFFU;
	const f_u32 green = 0xFF00FF00U;
	const f_u32 red = 0xFFFF6060U;

	if (g_screen_ready == 0U || g_fb_width < 640U || g_fb_height < 1400U) {
		return;
	}
	y = fairlady_fault_status_y();
	fill_rect(0U, y, g_fb_width, 32U, 0xFF000000U);
	fill_rect(0U, y, g_fb_width, 2U, 0xFF808080U);
	x = 40U;
	x = draw_text(x, y + 6U, "HK=", 2U, grey);
	x = draw_dec(x, y + 6U, g_hk_count, 2U, white);
	x = draw_text(x, y + 6U, " VFOK=", 2U, grey);
	x = draw_dec(x, y + 6U, g_vf_ok_count, 2U, green);
	x = draw_text(x, y + 6U, " VFFL=", 2U, grey);
	x = draw_dec(x, y + 6U, g_vf_fail_count, 2U, red);
	x = draw_text(x, y + 6U, " VFR=0X", 2U, grey);
	x = draw_hex(x, y + 6U, g_vf_last_result, 8U, 2U, white);
	x = draw_text(x, y + 6U, " FAST=", 2U, grey);
	x = draw_dec(x, y + 6U, g_fast_ok_count, 2U, green);
	x = draw_text(x, y + 6U, " REC=", 2U, grey);
	x = draw_dec(x, y + 6U, g_recover_ok_count, 2U, green);
	x = draw_text(x, y + 6U, " FE=", 2U, grey);
	x = draw_dec(x, y + 6U, g_fault_entry_count, 2U, white);
	x = draw_text(x, y + 6U, " PAN=", 2U, grey);
	draw_dec(x, y + 6U, g_panic_count, 2U, red);
}

static void
fairlady_redraw_fault_status(void)
{
	f_u32 y;
	if (fairlady_fault_ui_active() == 0U) {
		return;
	}
	fairlady_select_draw_base();
	draw_fault_status_line();
	screen_barrier();
	y = fairlady_fault_status_y();
	flush_fb_rows(y, 32U);
}

/* Fixed RAM-only diagnostic band.  Rows 1036..1314 are chosen so that even if
 * the base is still off by the v21-observed 1024 rows, this band lands at
 * screen rows 12..290 and remains visible.  All values are read before any
 * clear_screen() so probing does not destroy the evidence. */
static void draw_diag_block(void)
{
	f_u32 x;
	const f_u32 grey = 0xFFA0A0A0U;
	const f_u32 white = 0xFFFFFFFFU;
	const f_u32 cyan = 0xFF00FFFFU;

	if (!g_screen_ready || g_fb_width < 640U || g_fb_height < 1400U) {
		return;
	}
	fill_rect(0U, 1036U, g_fb_width, 350U, 0xFF000000U);
	fill_rect(0U, 1036U, g_fb_width, 4U, 0xFFFF8000U);

	x = 40U;
	x = draw_text(x, 1046U, "BA=0X", 3U, grey);
	x = draw_hex(x, 1046U, g_boot_args_pa, 9U, 3U, white);
	x = draw_text(x, 1046U, " R0=0X", 3U, grey);
	draw_hex(x, 1046U, g_ba_r0, 16U, 3U, white);

	x = 40U;
	x = draw_text(x, 1080U, "KB=0X", 3U, grey);
	x = draw_hex(x, 1080U, g_kernel_pa_hint, 9U, 3U, white);
	x = draw_text(x, 1080U, " A2=0X", 3U, grey);
	x = draw_hex(x, 1080U, g_ba_recovered_pa, 9U, 3U, white);
	x = draw_text(x, 1080U, " AR0=0X", 3U, grey);
	draw_hex(x, 1080U, g_ba_recovered_r0 & 0xFFFFFFFFULL, 8U, 3U, white);

	x = 40U;
	x = draw_text(x, 1114U, "RAW FB=0X", 3U, grey);
	x = draw_hex(x, 1114U, g_ba_raw_fb, 9U, 3U, white);
	x = draw_text(x, 1114U, " W=", 3U, grey);
	x = draw_dec(x, 1114U, g_ba_raw_width, 3U, white);
	x = draw_text(x, 1114U, " H=", 3U, grey);
	draw_dec(x, 1114U, g_ba_raw_height, 3U, white);

	x = 40U;
	x = draw_text(x, 1148U, "RAW R=", 3U, grey);
	x = draw_dec(x, 1148U, g_ba_raw_rowbytes, 3U, white);
	x = draw_text(x, 1148U, " D=", 3U, grey);
	x = draw_dec(x, 1148U, g_ba_raw_depth, 3U, white);
	x = draw_text(x, 1148U, " PRB=0X", 3U, grey);
	draw_hex(x, 1148U, g_probe_fb, 9U, 3U, cyan);

	x = 40U;
	x = draw_text(x, 1182U, "RAW PB=0X", 3U, grey);
	x = draw_hex(x, 1182U, g_ba_phys_base, 9U, 3U, white);
	x = draw_text(x, 1182U, " MS=0X", 3U, grey);
	draw_hex(x, 1182U, g_ba_mem_size, 9U, 3U, white);

	x = 40U;
	x = draw_text(x, 1216U, "DRAM B=0X", 3U, grey);
	x = draw_hex(x, 1216U, g_dram_base, 9U, 3U, cyan);
	x = draw_text(x, 1216U, " S=0X", 3U, grey);
	draw_hex(x, 1216U, g_dram_size, 9U, 3U, cyan);

	x = 40U;
	x = draw_text(x, 1250U, "USE=0X", 3U, grey);
	x = draw_hex(x, 1250U, g_fb_base, 9U, 3U, white);
	x = draw_text(x, 1250U, " M=", 3U, grey);
	x = draw_dec(x, 1250U, g_fb_use, 3U, white);
	x = draw_text(x, 1250U, " SEL=0X", 3U, grey);
	draw_hex(x, 1250U, g_ba_selected_pa, 9U, 3U, white);

	/* v23: full 64-bit kernel alias and mapped byte count. */
	x = 40U;
	x = draw_text(x, 1284U, "AL=0X", 3U, grey);
	x = draw_hex(x, 1284U, g_fb_alias, 16U, 3U, cyan);
	x = draw_text(x, 1284U, " B=0X", 3U, grey);
	draw_hex(x, 1284U, fairlady_early_fb_bytes(), 9U, 3U, white);
	draw_fault_status_line();
}

static void draw_footer(f_u32 stage, const char *label, f_u32 color)
{
	f_u32 y = (g_fb_height > 280U) ? (g_fb_height - 280U) : 0U;
	f_u32 x;
	f_u32 i;
	f_u32 tx;
	f_u32 ty;
	f_u32 cell = 40U;

	fill_rect(0, y, g_fb_width, 220U, 0xFF000000U);
	fill_rect(0, y, g_fb_width, 8U, color);
	x = 40U;
	x = draw_text(x, y + 32U, "LAST STAGE ", 4U, 0xFFFFFFFFU);
	if (stage >= 600U && stage < 700U) {
		draw_text(x, y + 32U, "S6.", 4U, color);
		draw_dec(x + 3U * 24U, y + 32U, stage - 600U, 4U, color);
	} else if (stage >= 500U && stage < 600U) {
		draw_text(x, y + 32U, "S5.", 4U, color);
		draw_dec(x + 3U * 24U, y + 32U, stage - 500U, 4U, color);
	} else if (stage >= 400U) {
		draw_text(x, y + 32U, "S4.", 4U, color);
		draw_dec(x + 3U * 24U, y + 32U, stage - 400U, 4U, color);
	} else if (stage >= 40U) {
		draw_text(x, y + 32U, "S4.", 4U, color);
		draw_dec(x + 3U * 24U, y + 32U, stage - 40U, 4U, color);
	} else {
		draw_text(x, y + 32U, "S", 4U, color);
		draw_dec(x + 24U, y + 32U, stage, 4U, color);
	}
	x = 40U;
	draw_text(x, y + 100U, label, 4U, 0xFFFFFFFFU);
	/* Raw boot_args height (selected PA) vs effective/sanitized geometry. */
	x = draw_text(40U, y + 154U, "BAH=", 3U, 0xFFC0C0C0U);
	x = draw_dec(x, y + 154U, g_ba_raw_height, 3U, 0xFFFFFFFFU);
	x = draw_text(x, y + 154U, " H=", 3U, 0xFFC0C0C0U);
	x = draw_dec(x, y + 154U, g_fb_height, 3U, 0xFFFFFFFFU);
	x = draw_text(x, y + 154U, " W=", 3U, 0xFFC0C0C0U);
	x = draw_dec(x, y + 154U, g_fb_width, 3U, 0xFFFFFFFFU);
	x = draw_text(x, y + 154U, " R=", 3U, 0xFFC0C0C0U);
	draw_dec(x, y + 154U, g_fb_rowbytes, 3U, 0xFFFFFFFFU);
	x = draw_text(40U, y + 186U, "FB=0X", 3U, 0xFFC0C0C0U);
	x = draw_hex(x, y + 186U, g_fb_base, 9U, 3U, 0xFFFFFFFFU);
	x = draw_text(x, y + 186U, " PRB=0X", 3U, 0xFFC0C0C0U);
	draw_hex(x, y + 186U, g_probe_fb, 9U, 3U, 0xFF00FFFFU);
	/* Persistent trace: up to 40 stage calls, 8 columns x 5 rows. */
	if (g_fb_width > 360U) {
		tx = g_fb_width - 360U;
		ty = y + 14U;
		for (i = 0; i < g_trace_count && i < 40U; i++) {
			f_u32 cx = tx + (i % 8U) * cell;
			f_u32 cy = ty + (i / 8U) * cell;
			if (cy + 30U > y + 214U) {
				break;
			}
			fill_rect(cx, cy, 30U, 30U, g_trace_colors[i]);
		}
	}
}

/* v29: after LOGO_ENTER/LOGO_BODY the full 12-row stage list, diagnostic
 * band and 220-row footer would repaint rows 1036..1386 on every marker and
 * overwrite the centred 192x240 Apple logo (rows 1140..1379) and progress bar
 * (1410..1417).  Keep only a compact bottom status strip in logo mode. */
static void
draw_logo_status(f_u32 stage, const char *label, f_u32 color)
{
	f_u32 y, x;

	if (!g_screen_ready || g_fb_width < 640U || g_fb_height < 1400U) {
		return;
	}
	y = g_fb_height - 86U;
	fill_rect(0U, y, g_fb_width, 86U, 0xFF000000U);
	fill_rect(0U, y, g_fb_width, 4U, color);
	x = 40U;
	x = draw_text(x, y + 14U, "V31 LOGO MODE ", 3U, 0xFFA0A0A0U);
	x = draw_stage_id(x, y + 14U, stage, 3U, color);
	draw_text(x + 18U, y + 14U, (label != (const char *)0) ? label : "?", 3U, 0xFFFFFFFFU);
	draw_text(40U, y + 52U, "APPLE LOGO + PROGRESS BAR PRESERVED", 2U, 0xFF80FF80U);
	screen_barrier();
	if (g_vm_phase) {
		flush_fb_rows(y, 86U);
	}
}

static void screen_stage(f_u32 stage, const char *label, f_u32 color)
{
	f_u32 slot, count, base, i, y;
	if (!g_screen_ready) {
		return;
	}
	if (stage == 560U || stage == 7U) {
		g_logo_mode = 1U;
	}
	g_last_stage = stage;
	fairlady_keep_last_label(label);
	if (g_trace_count < 40U) {
		g_trace_colors[g_trace_count++] = color;
	}
	/* Rolling 12-row stage window: always shows the most recent 12 calls. */
	slot = g_stage_lines % STAGE_RING;
	fairlady_keep_label_copy(g_stage_label_copies[slot],
	    (f_u32)sizeof(g_stage_label_copies[slot]), label);
	g_stage_labels[slot] = g_stage_label_copies[slot];
	g_stage_colors[slot] = color;
	g_stage_lines++;
	count = (g_stage_lines < STAGE_RING) ? g_stage_lines : STAGE_RING;
	base = g_stage_lines - count;
	if (g_logo_mode != 0U) {
		/* v30: stage 560 is entered before vc_fairlady_boot_logo's black
		 * fill and stage 7 just after it.  Clear the full framebuffer via
		 * the verified g_fb_alias once before the logo is drawn so stale
		 * S4.48 SUB/diagnostic rows cannot survive the vc_blit_rect clear. */
		if (stage == 7U) {
			clear_screen(0xFF000000U);
			screen_barrier();
			if (g_vm_phase) {
				flush_fb_rows(0U, g_fb_height);
			}
		}
		draw_logo_status(stage, label, color);
		return;
	}
	fill_rect(56U, STAGE_TOP_Y, g_fb_width - 112U, STAGE_RING * STAGE_STEP_Y, 0xFF101820U);
	for (i = 0U; i < count; i++) {
		f_u32 idx = (base + i) % STAGE_RING;
		y = STAGE_TOP_Y + i * STAGE_STEP_Y;
		fill_rect(56U, y, g_fb_width - 112U, STAGE_BAR_H, 0xFF000000U);
		fill_rect(56U, y, 26U, STAGE_BAR_H, g_stage_colors[idx]);
		draw_text(104U, y + 8U, g_stage_labels[idx], 4U, 0xFFFFFFFFU);
	}
	draw_diag_block();
	draw_footer(stage, label, color);
	screen_barrier();
	if (g_vm_phase) {
		flush_fb_rows(STAGE_TOP_Y, STAGE_RING * STAGE_STEP_Y);
		flush_fb_rows(1036U, 350U);
		flush_fb_rows((g_fb_height > 280U) ? (g_fb_height - 280U) : 0U, 220U);
	}
}

/* Cheap repeated-call progress line used inside the granular page-table
 * helpers (PGRAN/PHELP).  It does not append to the stage ring or persistent
 * trace; only the latest substage and its call count are shown in the SUB row
 * at the bottom of the diagnostic band. */
void
fairlady_early_screen_substage(f_u32 stage, const char *label)
{
	f_u32 x;
	f_u32 color;
	if (!g_screen_ready) {
		return;
	}
	g_sub_count++;
	if (g_logo_mode != 0U) {
		/* v30: keep the Apple logo/progress-bar screen clean. */
		return;
	}
	if (g_fb_width < 640U || g_fb_height < 1400U) {
		return;
	}
	fairlady_select_draw_base();
	color = stage_color(stage);
	fill_rect(36U, 1314U, g_fb_width - 72U, 40U, 0xFF000000U);
	fill_rect(40U, 1322U, 10U, 22U, color);
	x = draw_text(58U, 1322U, "SUB ", 3U, 0xFFA0A0A0U);
	x = draw_text(x, 1322U, label, 3U, 0xFFFFFFFFU);
	x = draw_text(x, 1322U, " N=", 3U, 0xFFA0A0A0U);
	draw_dec(x, 1322U, g_sub_count, 3U, 0xFFFFFFFFU);
	screen_barrier();
	flush_fb_rows(1314U, 40U);
}

static f_u64
fairlady_read_esr_el1(void)
{
	f_u64 v = 0;
#if defined(__aarch64__)
	__asm__ volatile("mrs %0, esr_el1" : "=r"(v));
#endif
	return v;
}

static f_u64
fairlady_read_elr_el1(void)
{
	f_u64 v = 0;
#if defined(__aarch64__)
	__asm__ volatile("mrs %0, elr_el1" : "=r"(v));
#endif
	return v;
}

static f_u64
fairlady_read_far_el1(void)
{
	f_u64 v = 0;
#if defined(__aarch64__)
	__asm__ volatile("mrs %0, far_el1" : "=r"(v));
#endif
	return v;
}

static f_u64
fairlady_read_spsr_el1(void)
{
	f_u64 v = 0;
#if defined(__aarch64__)
	__asm__ volatile("mrs %0, spsr_el1" : "=r"(v));
#endif
	return v;
}

static f_u32
draw_stage_id(f_u32 x, f_u32 y, f_u32 stage, f_u32 scale, f_u32 color)
{
	if (stage >= 600U && stage < 700U) {
		x = draw_text(x, y, "S6.", scale, color);
		return draw_dec(x, y, stage - 600U, scale, color);
	}
	if (stage >= 500U && stage < 600U) {
		x = draw_text(x, y, "S5.", scale, color);
		return draw_dec(x, y, stage - 500U, scale, color);
	}
	if (stage >= 400U) {
		x = draw_text(x, y, "S4.", scale, color);
		return draw_dec(x, y, stage - 400U, scale, color);
	}
	if (stage >= 40U) {
		x = draw_text(x, y, "S4.", scale, color);
		return draw_dec(x, y, stage - 40U, scale, color);
	}
	x = draw_text(x, y, "S", scale, color);
	return draw_dec(x, y, stage, scale, color);
}

static void
draw_reason_text(f_u32 x, f_u32 y, const char *s, f_u32 scale, f_u32 color, f_u32 max_chars)
{
	f_u32 i = 0U;
	if (s == (const char *)0 || *s == '\0') {
		s = "NO REASON";
	}
	while (i < max_chars && s[i] != '\0') {
		char c = s[i++];
		if (c >= 'a' && c <= 'z') {
			c = (char)(c - 'a' + 'A');
		}
		if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
		    c == ' ' || c == '.' || c == '-' || c == '_' || c == '=' ||
		    c == ':' || c == '/' || c == '!')) {
			c = ' ';
		}
		draw_char(x + (i - 1U) * 6U * scale, y, c, scale, color);
	}
}

/* v27: compact FAULT/PANIC banner through the v23-verified g_fb_alias only.
 * The FAULT banner overwrites rows 0..429, keeping the 12-row stage window
 * (430+), diagnostic band and footer intact.  A later real PANIC banner uses
 * rows 1480..1909 so the first FAULT banner and the "FAULT HANDLED" strip at
 * 1400..1443 remain visible in the same photo. */
typedef struct fairlady_saved_state64 {
	f_u32 flavor;
	f_u32 count;
	f_u64 x[29];
	f_u64 fp;
	f_u64 lr;
	f_u64 sp;
	f_u64 pc;
	f_u32 cpsr;
	f_u32 reserved;
	f_u64 far;
	f_u64 esr;
} fairlady_saved_state64_t;

static f_u32
draw_label_hex(f_u32 x, f_u32 y, const char *label, f_u64 v, f_u32 digits,
    f_u32 scale, f_u32 color)
{
	x = draw_text(x, y, label, scale, 0xFFA0A0A0U);
	return draw_hex(x, y, v, digits, scale, color) + 12U;
}

static f_u32
draw_prefixed_index_hex(f_u32 x, f_u32 y, const char *prefix, f_u32 idx,
    f_u64 v, f_u32 scale, f_u32 color)
{
	char label[16];
	f_u32 n = 0U;
	f_u32 i = 0U;

	while (prefix[i] != '\0' && n < 8U) {
		label[n++] = prefix[i++];
	}
	if (idx >= 10U) {
		label[n++] = (char)('0' + ((idx / 10U) % 10U));
	}
	label[n++] = (char)('0' + (idx % 10U));
	label[n++] = '=';
	label[n++] = '0';
	label[n++] = 'X';
	label[n] = '\0';
	x = draw_text(x, y, label, scale, 0xFFA0A0A0U);
	return draw_hex(x, y, v, 16U, scale, color) + 12U;
}

static void
fairlady_early_banner(f_u32 y0, const char *title, const char *reason,
    f_u64 esr, f_u64 elr, f_u64 far, f_u64 spsr,
    const f_u64 *regs8, f_u64 sp, f_u64 fp, f_u64 lr, f_u64 pc,
    const f_u64 *bt, f_u32 bt_count, f_u32 show_regs, f_u32 confirmed_panic)
{
	f_u32 x, y, i;

	if (g_screen_ready == 0U || g_fb_alias < 0xFFFF000000000000ULL ||
	    g_fb_width < 640U || g_fb_height < 1400U ||
	    y0 + 430U > g_fb_height) {
		return;
	}
	g_draw_base = g_fb_alias;
	g_vm_phase = 1U;
	fill_rect(0U, y0, g_fb_width, 430U, 0xFF300000U);
	fill_rect(0U, y0, g_fb_width, 14U, 0xFFFFFFFFU);
	fill_rect(0U, y0 + 14U, g_fb_width, 6U, 0xFFFF0000U);
	draw_text(40U, y0 + 26U, title, 5U, 0xFFFFFFFFU);

	y = y0 + 76U;
	x = 40U;
	x = draw_text(x, y, "STG=", 3U, 0xFFA0A0A0U);
	x = draw_stage_id(x, y, g_last_stage, 3U, 0xFFFFFF00U);
	draw_text(x + 18U, y, (g_last_label != (const char *)0) ? g_last_label : "?",
	    3U, 0xFFFFFFFFU);

	y = y0 + 108U;
	x = 40U;
	x = draw_label_hex(x, y, "ESR=0X", esr, 16U, 2U, 0xFFFFFFFFU);
	x = draw_label_hex(x, y, "ELR=0X", elr, 16U, 2U, 0xFFFFFFFFU);
	x = draw_label_hex(x, y, "FAR=0X", far, 16U, 2U, 0xFFFFFFFFU);
	(void)draw_label_hex(x, y, "SPSR=0X", spsr, 8U, 2U, 0xFFFFFFFFU);

	if (show_regs != 0U && regs8 != (const f_u64 *)0) {
		y = y0 + 138U;
		x = 40U;
		for (i = 0U; i < 4U; i++) {
			x = draw_prefixed_index_hex(x, y, "X", i, regs8[i],
			    2U, 0xFFFFFFFFU);
		}
		y = y0 + 168U;
		x = 40U;
		for (i = 4U; i < 8U; i++) {
			x = draw_prefixed_index_hex(x, y, "X", i, regs8[i],
			    2U, 0xFFFFFFFFU);
		}
		y = y0 + 198U;
		x = 40U;
		x = draw_label_hex(x, y, "SP=0X", sp, 16U, 2U, 0xFFFFFFFFU);
		x = draw_label_hex(x, y, "FP=0X", fp, 16U, 2U, 0xFFFFFFFFU);
		x = draw_label_hex(x, y, "LR=0X", lr, 16U, 2U, 0xFFFFFFFFU);
		(void)draw_label_hex(x, y, "PC=0X", pc, 16U, 2U, 0xFFFFFFFFU);

		y = y0 + 228U;
		x = 40U;
		for (i = 0U; i < 4U; i++) {
			f_u64 v = (bt != (const f_u64 *)0 && i < bt_count) ?
			    bt[i] : 0ULL;
			x = draw_prefixed_index_hex(x, y, "BT", i, v,
			    2U, 0xFF00FFFFU);
		}
		y = y0 + 258U;
		x = 40U;
		for (i = 4U; i < 8U; i++) {
			f_u64 v = (bt != (const f_u64 *)0 && i < bt_count) ?
			    bt[i] : 0ULL;
			x = draw_prefixed_index_hex(x, y, "BT", i, v,
			    2U, 0xFF00FFFFU);
		}
		y = y0 + 288U;
		x = 40U;
		x = draw_text(x, y, "BTC=", 2U, 0xFFA0A0A0U);
		x = draw_dec(x, y, bt_count, 2U, 0xFFFFFFFFU);
		draw_text(x + 12U, y, "REASON ", 2U, 0xFFA0A0A0U);
		draw_reason_text(x + 12U + 7U * 12U, y + 2U, reason, 2U,
		    0xFFFFFFFFU, 58U);
	} else {
		y = y0 + 138U;
		draw_text(40U, y, "REASON ", 3U, 0xFFA0A0A0U);
		draw_reason_text(40U + 7U * 18U, y + 4U, reason, 2U,
		    0xFFFFFFFFU, 78U);
	}

	x = 40U;
	y = y0 + 326U;
	x = draw_text(x, y, "ALIAS=0X", 2U, 0xFFA0A0A0U);
	x = draw_hex(x, y, g_fb_alias, 16U, 2U, 0xFF00FFFFU);
	x += 12U;
	x = draw_text(x, y, "STAGE=0X", 2U, 0xFFA0A0A0U);
	x = draw_hex(x, y, (f_u64)g_last_stage, 4U, 2U, 0xFFFFFFFFU);
	x = draw_text(x + 12U, y, "V31 REG_BT_SLOT EVT=", 2U, 0xFFFFC0C0U);
	draw_dec(x, y, g_banner_events, 2U, 0xFFFFC0C0U);
	draw_text(40U, y0 + 356U, (confirmed_panic != 0U) ?
	    "EARLY DIAGNOSTIC V31 PANIC CONFIRMED" :
	    "EARLY DIAGNOSTIC V31 ENTRY REPORT NOT PANIC", 2U, 0xFFFFC0C0U);

	screen_barrier();
	flush_fb_rows(y0, 430U);
}

static f_u32
fairlady_banner_slot_y(f_u32 slot)
{
	if (slot == 0U) {
		return 0U;
	}
	if (slot == 1U) {
		return 1480U;
	}
	return 1920U;
}

/* v28: keep the three 430-row banner slots role-aware.  Slot 2 (rows
 * 1920..2349) is reserved for a confirmed panic, so a later synchronous
 * exception entry from the debugger trap cannot erase "PANIC CONFIRMED".
 * Entry reports fill slots 0 -> 1 -> 2 and then recycle slot 1, preserving
 * the first report at the top and the newest report in the middle. */
static f_u32
fairlady_next_banner_y(f_u32 is_panic)
{
	f_u32 slot;

	g_banner_events++;
	if (is_panic != 0U) {
		slot = 2U;
		g_banner_slot_kind[slot] = 2U;
		return fairlady_banner_slot_y(slot);
	}
	if (g_banner_slot_kind[0] == 0U) {
		slot = 0U;
	} else if (g_banner_slot_kind[1] == 0U) {
		slot = 1U;
	} else if (g_banner_slot_kind[2] == 0U) {
		slot = 2U;
	} else {
		slot = 1U;
	}
	g_banner_slot_kind[slot] = 1U;
	return fairlady_banner_slot_y(slot);
}

/* v27/v28: hook from handle_kernel_abort() entry.  This counts entries; it
 * does not itself imply that the fault will be handled successfully.  v28
 * records the raw ESR so the green handled strip can report WnR (write
 * access) and whether this FAR is the same as the previous fault entry. */
void
fairlady_early_fault_enter(f_u64 far, f_u64 esr)
{
	g_fault_enter_first = (g_fault_enter_seen == 0U ||
	    far != g_fault_enter_last_far) ? 1U : 0U;
	g_fault_enter_last_far = far;
	g_fault_enter_write = (((esr >> 6) & 1ULL) != 0ULL) ? 1U : 0U;
	g_fault_enter_seen++;
	g_fault_handler_kind = 0xFFFFFFFFU;
	g_fault_handler_result = 0xFFFFFFFFFFFFFFFFULL;
	g_hk_count++;
	fairlady_redraw_fault_status();
	fairlady_live_update_fault();
}

/* v27: hook for arm_fast_fault()/vm_fault() results.  kind 0 = fast fault,
 * 1 = vm_fault, 2 = copyio recovery; result is the raw KERN_* status. */
void
fairlady_early_fault_result(f_u64 far, f_u32 kind, f_u32 result)
{
	(void)far;
	g_fault_handler_kind = kind;
	g_fault_handler_result = (f_u64)result;
	if (kind == 1U) {
		if (result == 0U) {
			g_vf_ok_count++;
		} else {
			g_vf_fail_count++;
		}
		g_vf_last_result = (f_u64)result;
	} else if (kind == 0U) {
		if (result == 0U) {
			g_fast_ok_count++;
		}
	} else if (kind == 2U) {
		g_recover_ok_count++;
	}
	fairlady_redraw_fault_status();
	fairlady_live_update_fault();
}

/* Called from sleh_synchronous() before current_thread()/panic paths.
 * This is an exception-entry report, not confirmation of a real panic. */
void
fairlady_early_fault_report(f_u64 esr, f_u64 far, const void *saved_state,
    const f_u64 *bt, f_u32 bt_count)
{
	f_u64 spsr = fairlady_read_spsr_el1();
	f_u64 elr = fairlady_read_elr_el1();
	f_u64 regs8[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
	f_u64 sp = 0ULL;
	f_u64 fp = 0ULL;
	f_u64 lr = 0ULL;
	f_u64 pc = 0ULL;
	f_u32 y0;
	f_u32 i;

	if ((spsr & 0xFULL) == 0ULL) {
		/* EL0t user fault: do not overwrite the kernel bring-up screen. */
		return;
	}
	if (fairlady_fault_stage_active() == 0U) {
		/* Before S4.1 or long after early boot: leave normal handling alone. */
		return;
	}
	if (g_logo_mode != 0U) {
		/* v30: recoverable entry reports must not paint the top red banner
		 * over the Apple logo.  Keep the entry count in the compact bottom
		 * fault status line; a real panic still uses its dedicated banner. */
		g_fault_entry_count++;
		fairlady_redraw_fault_status();
		fairlady_live_update_fault();
		return;
	}
	if (saved_state != (const void *)0) {
		const fairlady_saved_state64_t *st =
		    (const fairlady_saved_state64_t *)saved_state;
		if (st->flavor == 21U) {
			for (i = 0U; i < 8U; i++) {
				regs8[i] = st->x[i];
			}
			sp = st->sp;
			fp = st->fp;
			lr = st->lr;
			pc = st->pc;
			if (elr == 0ULL) {
				elr = pc;
			}
		}
	}
	if (esr == 0ULL && far == 0ULL) {
		esr = fairlady_read_esr_el1();
		far = fairlady_read_far_el1();
	}
	g_fault_entry_count++;
	y0 = fairlady_next_banner_y(0U);
	fairlady_early_banner(y0, "FAULT SYNC ENTRY", "EL1 SYNCHRONOUS EXCEPTION",
	    esr, elr, far, spsr, regs8, sp, fp, lr, pc, bt, bt_count, 1U, 0U);
	fairlady_redraw_fault_status();
	fairlady_live_fault_regs(esr, far, elr, spsr);
	fairlady_live_update_fault();
}

/* Called only after a handler (arm_fast_fault/vm_fault) returns KERN_SUCCESS.
 * v28 adds the raw return code (VFR), handler kind (K: 0 fast fault, 1
 * vm_fault), first-fault-for-this-FAR flag (FST), ESR WnR write flag (WR)
 * and page-established flag (NEW) to the green strip. */
void
fairlady_early_fault_handled(f_u64 far)
{
	f_u32 x;
	f_u32 kind;
	f_u32 new_page;
	f_u32 y;
	f_u64 result;

	if (fairlady_fault_ui_active() == 0U) {
		return;
	}
	if (g_logo_mode != 0U) {
		/* v30: the bottom HK/VFOK status line already records the handled
		 * fault; do not overlay the green strip below the progress bar. */
		return;
	}
	kind = (g_fault_handler_kind <= 2U) ? g_fault_handler_kind : 1U;
	result = g_fault_handler_result;
	new_page = (result == 0ULL && (kind == 0U || kind == 1U)) ? 1U : 0U;
	g_draw_base = g_fb_alias;
	g_vm_phase = 1U;
	/* v29: rows 1400..1443 overlap the progress bar (1410..1417) after the
	 * logo is shown; move the green strip to the free gap 1428..1471. */
	y = (g_logo_mode != 0U) ? 1428U : 1400U;
	fill_rect(0U, y, g_fb_width, 44U, 0xFF003000U);
	fill_rect(0U, y, g_fb_width, 4U, 0xFF00FF00U);
	x = 40U;
	x = draw_text(x, y + 14U, "FAULT HANDLED FAR=0X", 2U, 0xFFFFFFFFU);
	x = draw_hex(x, y + 14U, far, 16U, 2U, 0xFF00FF00U);
	x += 12U;
	x = draw_text(x, y + 14U, "VFR=0X", 2U, 0xFFA0A0A0U);
	x = draw_hex(x, y + 14U, result, 8U, 2U, 0xFF00FF00U);
	x += 12U;
	x = draw_text(x, y + 14U, "K=", 2U, 0xFFA0A0A0U);
	x = draw_dec(x, y + 14U, kind, 2U, 0xFFFFFFFFU);
	x = draw_text(x + 12U, y + 14U, "FST=", 2U, 0xFFA0A0A0U);
	x = draw_dec(x, y + 14U, g_fault_enter_first, 2U, 0xFFFFFFFFU);
	x = draw_text(x + 12U, y + 14U, "WR=", 2U, 0xFFA0A0A0U);
	x = draw_dec(x, y + 14U, g_fault_enter_write, 2U, 0xFFFFFFFFU);
	x = draw_text(x + 12U, y + 14U, "NEW=", 2U, 0xFFA0A0A0U);
	x = draw_dec(x, y + 14U, new_page, 2U, 0xFFFFFFFFU);
	x += 12U;
	draw_text(x, y + 14U, (kind == 1U) ? "VM_FAULT_OK" : "FAST_FAULT_OK",
	    2U, 0xFF00FF00U);
	screen_barrier();
	flush_fb_rows(y, 44U);
}

#define FAIRLADY_PANIC_RESET_SECONDS 30ULL
#define FAIRLADY_PANIC_RESET_TEXT "AUTO RESET 30S PSCI"

/* v42: after a confirmed panic has been painted and flushed to the GOP
 * framebuffer, keep the evidence on screen for a fixed window, then request
 * PSCI SYSTEM_RESET over the same SMC conduit ArmDTPlatform uses.  This
 * removes the manual long-press after every failed real-device attempt; the
 * host can watch for adb/fastboot re-enumeration and relaunch.  The routine
 * is freestanding (generic timer + SMC only, no kernel calls). */
static void
fairlady_panic_arm_reset(f_u32 y0)
{
	f_u64 freq = 0ULL;
	f_u64 start = 0ULL;
	f_u64 now = 0ULL;
	f_u64 target = 0ULL;
	f_u64 i;
	register f_u64 x0 __asm__("x0");
	register f_u64 x1 __asm__("x1");
	register f_u64 x2 __asm__("x2");
	register f_u64 x3 __asm__("x3");

	g_draw_base = g_fb_alias;
	g_vm_phase = 1U;
	if (g_fb_alias >= 0xFFFF000000000000ULL && y0 + 430U <= g_fb_height) {
		draw_text(40U, y0 + 388U, FAIRLADY_PANIC_RESET_TEXT, 2U,
		    0xFFFFFF80U);
		screen_barrier();
		flush_fb_rows(y0 + 380U, 50U);
	}
	__asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
	__asm__ volatile("mrs %0, cntpct_el0" : "=r"(start));
	if (freq != 0ULL) {
		target = start + freq * FAIRLADY_PANIC_RESET_SECONDS;
		do {
			__asm__ volatile("yield");
			__asm__ volatile("mrs %0, cntpct_el0" : "=r"(now));
		} while (now < target);
	} else {
		for (i = 0ULL; i < 600000000ULL; i++) {
			__asm__ volatile("nop");
		}
	}
	x0 = 0x84000009ULL; /* PSCI SYSTEM_RESET */
	x1 = 0ULL;
	x2 = 0ULL;
	x3 = 0ULL;
	__asm__ volatile("smc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3)
	    : "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12",
	    "x13", "x14", "x15", "x16", "x17", "memory");
	/* Reaching here means the monitor rejected or ignored SYSTEM_RESET. */
	if (g_fb_alias >= 0xFFFF000000000000ULL && y0 + 430U <= g_fb_height) {
		g_draw_base = g_fb_alias;
		g_vm_phase = 1U;
		fill_rect(40U, y0 + 386U, g_fb_width - 80U, 28U, 0xFF300000U);
		draw_text(40U, y0 + 388U, "PSCI RESET RETURNED", 2U,
		    0xFFFF4040U);
		screen_barrier();
		flush_fb_rows(y0 + 380U, 50U);
	}
	for (;;) {
		__asm__ volatile("wfe");
	}
}

/* v43: with the Ace5-style resident loader on CPU0, CPU4's panic must stay on
 * screen and in the shared mailbox until the host explicitly asks CPU0 to
 * reboot.  No 30s self-reset in live mode.  The mailbox owner/PANIC state and
 * the panic reason are already stored by fairlady_live_write_panic(). */
static void
fairlady_panic_wait_live(f_u32 y0)
{
	g_draw_base = g_fb_alias;
	g_vm_phase = 1U;
	if (g_fb_alias >= 0xFFFF000000000000ULL && y0 + 430U <= g_fb_height) {
		fill_rect(40U, y0 + 386U, g_fb_width - 80U, 28U, 0xFF003000U);
		draw_text(40U, y0 + 388U, "LIVE OBSERVER WAIT REBOOT", 2U,
		    0xFF80FF80U);
		screen_barrier();
		flush_fb_rows(y0 + 380U, 50U);
	}
	for (;;) {
		__asm__ volatile("wfe");
	}
}

/* Called from boot_progress_panic() before loader_panic_log().  This is the
 * only path that labels a banner "PANIC CONFIRMED"; every call gets a new
 * slot (top, 1480, then 1920) instead of being swallowed by the first fault. */
void
fairlady_early_panic_report(const char *reason)
{
	f_u32 y0;

	g_panic_count++;
	y0 = fairlady_next_banner_y(1U);
	fairlady_early_banner(y0, "PANIC CONFIRMED", reason,
	    fairlady_read_esr_el1(), fairlady_read_elr_el1(),
	    fairlady_read_far_el1(), fairlady_read_spsr_el1(),
	    (const f_u64 *)0, 0ULL, 0ULL, 0ULL, 0ULL,
	    (const f_u64 *)0, 0U, 0U, 1U);
	fairlady_redraw_fault_status();
	fairlady_live_write_panic(reason);
	if (fairlady_live_ptr() != (volatile FAIRLADY_LIVE_MAILBOX *)0) {
		fairlady_panic_wait_live(y0);
	}
	fairlady_panic_arm_reset(y0);
}

static f_u32 stage_color(f_u32 stage)
{
	if (stage >= 411U && stage <= 420U) {
		return 0xFF00FFFFU;
	}
	if (stage >= 421U && stage <= 430U) {
		return 0xFFFFFF00U;
	}
	if (stage >= 480U && stage <= 499U) {
		return 0xFF80FF80U;
	}
	if (stage >= 600U && stage < 700U) {
		return 0xFF80FFFFU;
	}
	if (stage >= 500U && stage < 600U) {
		return 0xFFFFA000U;
	}
	switch (stage) {
	case 1: return 0xFFFFFF00U;
	case 2: return 0xFF00FFFFU;
	case 3: return 0xFF00FF00U;
	case 4: return 0xFFFF8000U;
	case 41: return 0xFFFF0000U;
	case 42: return 0xFFFF8000U;
	case 43: return 0xFFFFFF00U;
	case 44: return 0xFF00FF00U;
	case 45: return 0xFF00FFFFU;
	case 46: return 0xFF00A0FFU;
	case 47: return 0xFFFF00FFU;
	case 48: return 0xFFFFFFFFU;
	case 49: return 0xFFA0FFA0U;
	case 410: return 0xFFFF40FFU;
	case 431: return 0xFFFF8000U;
	case 432: return 0xFFFFFF00U;
	case 433: return 0xFF00FFFFU;
	case 434: return 0xFF00FF00U;
	case 435: return 0xFFFF00FFU;
	case 436: return 0xFF80FFFFU;
	case 437: return 0xFFFF8080U;
	case 438: return 0xFFFFFF80U;
	case 439: return 0xFF80FF80U;
	case 440: return 0xFFFFFFFFU;
	case 441: return 0xFFFF40FFU;
	case 444: return 0xFFFF0000U;
	case 445: return 0xFF00FF00U;
	case 446: return 0xFF00FFFFU;
	case 447: return 0xFFFF8000U;
	case 448: return 0xFFFFFF00U;
	case 451: return 0xFFFF00FFU;
	case 452: return 0xFF80FFFFU;
	case 453: return 0xFFFF8080U;
	case 471: return 0xFFFFFF80U;
	case 472: return 0xFF80FF80U;
	case 473: return 0xFFA0A0FFU;
	case 474: return 0xFFFFA0A0U;
	case 5: return 0xFFFF00FFU;
	case 6: return 0xFF00A0FFU;
	case 7: return 0xFFFFFFFFU;
	default: return 0xFFFFFFFFU;
	}
}

/* Read-only probe for the live GOP framebuffer.  UniXNU paints the full frame
 * with mBackground=0x000B0C0F (BGRA bytes 0F 0C 0B 00) and leaves the left and
 * right margins at x=4 / x=1211 background even when firmware text overlays the
 * middle.  A wrong base will not reproduce this colour pattern at 14 heights. */
static f_u64
fairlady_probe_fb_base(void)
{
	f_u64 a;
	f_u32 y;
	f_u32 hits;

	for (a = FB_PROBE_START; a + FB_PROBE_MAX_READ <= FB_PROBE_END; a += FB_PROBE_STEP) {
		hits = 0U;
		for (y = 20U; y < 2640U; y += 190U) {
			f_u64 off = (f_u64)y * 4864ULL;
			if (*(volatile f_u32 *)(a + off + 16ULL) == FB_BG_PIXEL) {
				hits++;
			}
			if (*(volatile f_u32 *)(a + off + 4844ULL) == FB_BG_PIXEL) {
				hits++;
			}
		}
		if (hits >= 26U) {
			return a;
		}
	}
	return 0ULL;
}

/* DarwinBoot-compatible args recovery: KPA is the runtime physical address of
 * _mh_execute_header (adrp/add is PC-relative while the MMU is off).  Parse
 * LC_SEGMENT_64 records and compute ALIGN_16K(KPA + max(vmaddr+vmsize)-min(vmaddr)),
 * exactly the formula in DarwinBoot.c line 583.  Returns 0 unless the candidate
 * carries Revision=2, Version=2 in its first 32 bits. */
static f_u64
fairlady_recover_args_pa(f_u64 kernel_pa, f_u64 *r0_out)
{
	volatile f_u32 *mh;
	f_u32 ncmds, sizeofcmds, idx, off;
	f_u64 minaddr = ~0ULL;
	f_u64 maxend = 0ULL;
	f_u64 seg_count = 0ULL;
	f_u64 a2, r0;

	if (kernel_pa < 0x100000ULL || kernel_pa >= 0x1000000000ULL) {
		return 0ULL;
	}
	mh = (volatile f_u32 *)kernel_pa;
	if (mh[0] != 0xFEEDFACFU) {
		return 0ULL;
	}
	ncmds = mh[4];
	sizeofcmds = mh[5];
	if (ncmds == 0U || ncmds > 512U || sizeofcmds < 8U || sizeofcmds > 0x20000U) {
		return 0ULL;
	}
	off = 32U;
	for (idx = 0U; idx < ncmds; idx++) {
		volatile f_u32 *cmd;
		f_u32 c, len;
		if (off + 8U > 32U + sizeofcmds) {
			return 0ULL;
		}
		cmd = (volatile f_u32 *)(kernel_pa + (f_u64)off);
		c = cmd[0];
		len = cmd[1];
		if (len < 8U || (len & 3U) != 0U || off + len > 32U + sizeofcmds) {
			return 0ULL;
		}
		if (c == 0x19U && len >= 72U) {
			volatile f_u64 *seg = (volatile f_u64 *)(kernel_pa + (f_u64)off);
			f_u64 vmaddr = seg[3];
			f_u64 vmsize = seg[4];
			if (vmsize != 0ULL) {
				if (vmaddr < minaddr) {
					minaddr = vmaddr;
				}
				if (vmaddr + vmsize > maxend) {
					maxend = vmaddr + vmsize;
				}
				seg_count++;
			}
		}
		off += len;
	}
	if (seg_count == 0ULL || maxend <= minaddr) {
		return 0ULL;
	}
	a2 = (kernel_pa + (maxend - minaddr) + 0x3FFFU) & ~0x3FFFU;
	if (a2 < 0x100000ULL || a2 >= 0x1000000000ULL) {
		return 0ULL;
	}
	r0 = *(volatile f_u64 *)a2;
	if (r0_out != (f_u64 *)0) {
		*r0_out = r0;
	}
	if ((f_u32)(r0 & 0xFFFFFFFFULL) != 0x00020002U) {
		return 0ULL;
	}
	return a2;
}

void
fairlady_early_screen_stage(f_u32 stage, const char *label)
{
	f_u32 color = stage_color(stage);
	fairlady_live_write_stage(stage, label);
	/* Before arm_vm_init maps the alias this is the low PA (MMU off or
	 * bootstrap identity).  Once g_fb_alias exists every draw goes through it. */
	fairlady_select_draw_base();
	screen_stage(stage, label, color);
}

/* v22: show the /chosen dram-base/dram-size read by arm_init.c (RAM-only). */
void
fairlady_early_set_dram(f_u64 base, f_u64 size)
{
	g_dram_base = base;
	g_dram_size = size;
	if (g_screen_ready) {
		fairlady_select_draw_base();
		draw_diag_block();
		screen_barrier();
		flush_fb_rows(1036U, 350U);
	}
}

/* v23: install the kernel high-VA framebuffer alias mapped in arm_vm_init.
 * Only kernel VAs are accepted; the old phystokv(fb) low-PA result is gone. */
void
fairlady_early_set_vm_alias(f_u64 fb_kva)
{
	if (fb_kva >= 0xFFFF000000000000ULL) {
		g_fb_alias = fb_kva;
	}
}

/* v23 post-MMU-switch stage: draw through g_fb_alias and clean D-cache. */
void
fairlady_early_screen_stage_vm(f_u32 stage, const char *label, f_u64 fb_kva)
{
	fairlady_early_set_vm_alias(fb_kva);
	fairlady_live_write_stage(stage, label);
	if (g_fb_alias < 0xFFFF000000000000ULL) {
		return;
	}
	fairlady_select_draw_base();
	screen_stage(stage, label, stage_color(stage));
}

void
fairlady_early_screen_stage_alias(f_u32 stage, const char *label)
{
	fairlady_live_write_stage(stage, label);
	if (g_fb_alias < 0xFFFF000000000000ULL) {
		return;
	}
	fairlady_select_draw_base();
	screen_stage(stage, label, stage_color(stage));
}

f_u64
fairlady_early_fb_pa(void)
{
	return g_fb_base;
}

f_u64
fairlady_early_fb_bytes(void)
{
	f_u64 bytes = (f_u64)g_fb_rowbytes * (f_u64)g_fb_height;
	if (bytes == 0ULL) {
		bytes = (f_u64)FB_FALLBACK_ROWBYTES * (f_u64)FB_FALLBACK_HEIGHT;
	}
	if (bytes > 64ULL * 1024ULL * 1024ULL) {
		bytes = 64ULL * 1024ULL * 1024ULL;
	}
	return bytes;
}

void
fairlady_screen_stage_kva(f_u64 base, f_u64 rowbytes, f_u32 width, f_u32 height,
    f_u32 stage, const char *label)
{
	/* v24: post-switch rendering (including vc_fairlady_screen_stage) is
	 * strictly g_fb_alias-only.  Never adopt vinfo.v_baseaddr or any legacy
	 * low PA fallback after arm_vm_init switched TTBR0 to invalid_ttep. */
	(void)base;
	(void)rowbytes;
	(void)width;
	(void)height;
	fairlady_early_screen_stage_alias(stage, label);
}

/* Called from _start via fairlady_early_entry with x0 = boot_args PA. */
void
fairlady_early_entry_c(f_u64 boot_args_pa)
{
	volatile f_u64 *ba = (volatile f_u64 *)boot_args_pa;
	volatile f_u64 *rb = (volatile f_u64 *)0;
	f_u64 fb = 0;
	f_u64 row = 0;
	f_u64 width = 0;
	f_u64 height = 0;
	f_u64 depth = 0;
	f_u64 phys_base = 0;
	f_u64 mem_size = 0;
	f_u64 orig_r0 = 0;
	f_u64 rec_pa = 0;
	f_u64 rec_r0 = 0;
	f_u64 kernel_pa;
	f_u32 x, y;
	f_u32 orig_ok = 0U;
	f_u32 raw_ok = 0U;

	g_screen_ready = 0U;
	g_logo_mode = 0U;
	g_screen_kva = 0U;
	g_stage_lines = 0U;
	g_trace_count = 0U;
	g_vm_phase = 0U;
	g_fb_alias = 0ULL;
	g_ba_raw_width = 0U;
	g_ba_raw_height = 0U;
	g_ba_raw_rowbytes = 0U;
	g_ba_raw_depth = 0U;
	g_ba_raw_fb = 0ULL;
	g_ba_phys_base = 0ULL;
	g_ba_mem_size = 0ULL;
	g_boot_args_pa = boot_args_pa;
	g_ba_selected_pa = 0ULL;
	g_ba_r0 = 0ULL;
	g_kernel_pa_hint = 0ULL;
	g_ba_recovered_pa = 0ULL;
	g_ba_recovered_r0 = 0ULL;
	g_probe_fb = 0ULL;
	g_dram_base = 0ULL;
	g_dram_size = 0ULL;
	g_fb_use = 0U;
	g_sub_count = 0U;

	if (boot_args_pa >= 0x100000ULL && boot_args_pa < 0x1000000000ULL) {
		orig_r0 = ba[0];
		g_ba_r0 = orig_r0;
		if ((f_u32)(orig_r0 & 0xFFFFFFFFULL) == 0x00020002U) {
			orig_ok = 1U;
		}
	}

	/* adrp/add for &_mh_execute_header is PC-relative: with the MMU off this
	 * expression is the runtime physical address of the Mach-O header. */
	kernel_pa = (f_u64)(const void *)_mh_execute_header;
	g_kernel_pa_hint = kernel_pa;
	rec_pa = fairlady_recover_args_pa(kernel_pa, &rec_r0);
	g_ba_recovered_pa = rec_pa;
	g_ba_recovered_r0 = rec_r0;

	if (orig_ok != 0U) {
		g_ba_selected_pa = boot_args_pa;
		fb = ba[BA_VIDEO_BASE_OFF >> 3];
		row = ba[BA_VIDEO_ROW_OFF >> 3];
		width = ba[BA_VIDEO_WIDTH_OFF >> 3];
		height = ba[BA_VIDEO_HEIGHT_OFF >> 3];
		depth = ba[BA_VIDEO_DEPTH_OFF >> 3];
		phys_base = ba[BA_PHYS_BASE_OFF >> 3];
		mem_size = ba[BA_MEM_SIZE_OFF >> 3];
		g_fb_use = FB_USE_RAW;
	} else if (rec_pa != 0ULL) {
		g_ba_selected_pa = rec_pa;
		rb = (volatile f_u64 *)rec_pa;
		fb = rb[BA_VIDEO_BASE_OFF >> 3];
		row = rb[BA_VIDEO_ROW_OFF >> 3];
		width = rb[BA_VIDEO_WIDTH_OFF >> 3];
		height = rb[BA_VIDEO_HEIGHT_OFF >> 3];
		depth = rb[BA_VIDEO_DEPTH_OFF >> 3];
		phys_base = rb[BA_PHYS_BASE_OFF >> 3];
		mem_size = rb[BA_MEM_SIZE_OFF >> 3];
		g_fb_use = FB_USE_RAW | FB_USE_RECOVERED;
	}
	g_ba_raw_fb = fb;
	g_ba_raw_width = (f_u32)width;
	g_ba_raw_height = (f_u32)height;
	g_ba_raw_rowbytes = (f_u32)row;
	g_ba_raw_depth = (f_u32)depth;
	g_ba_phys_base = phys_base;
	g_ba_mem_size = mem_size;
	fairlady_live_init(g_ba_selected_pa, kernel_pa);

	/* RAM-only scan for UniXNU's live framebuffer before clearing it.
	 * v23: this is diagnostic evidence only; raw GOP Video.v_baseAddr wins. */
	g_probe_fb = fairlady_probe_fb_base();

	raw_ok = (fb >= 0x01000000ULL && fb < 0x8000000000ULL) ? 1U : 0U;
	if (width < 320ULL || width > 4096ULL) {
		width = FB_FALLBACK_WIDTH;
	}
	if (height < 320ULL || height > 8192ULL) {
		height = FB_FALLBACK_HEIGHT;
	}
	if (row < width * 4ULL || row > 65536ULL) {
		row = FB_FALLBACK_ROWBYTES;
	}
	if (raw_ok != 0U) {
		/* Authoritative raw boot_args GOP base; PRB= stays visible for audit. */
		g_fb_use |= FB_USE_RAW;
	} else if (g_probe_fb != 0ULL) {
		fb = g_probe_fb;
		g_fb_use = FB_USE_PROBE;
	} else {
		fb = FB_FALLBACK_PA;
		g_fb_use = FB_USE_FALLBACK;
	}
	g_fb_base = fb;
	g_draw_base = fb;
	g_fb_width = (f_u32)width;
	g_fb_height = (f_u32)height;
	g_fb_rowbytes = (f_u32)row;
	g_fb_stride_px = g_fb_rowbytes >> 2;
	g_fb_depth = (f_u32)depth;
	g_screen_ready = 1U;
	fairlady_live_sync_screen();

	/* Deep blue background with a bright header stripe: impossible to miss. */
	clear_screen(0xFF101820U);
	fill_rect(0, 0, g_fb_width, 18U, 0xFFFFFF00U);
	fill_rect(0, 30, g_fb_width, 8U, 0xFF00A0FFU);
	/* Persistent swatch equivalent to the assembly magenta probe. */
	if (g_fb_width > 148U) {
		fill_rect(g_fb_width - 88U, 64U, 48U, 48U, 0xFFFF00FFU);
	}
	draw_text(40U, 64U, "FAIRLADY XNU V31", 6U, 0xFFFFFFFFU);
	draw_text(40U, 196U, "ULTRA-EARLY SCREEN MARKER", 4U, 0xFF00FFFFU);
	draw_text(40U, 300U, "BA=0X", 3U, 0xFFA0A0A0U);
	draw_hex(40U + 7U * 18U, 300U, boot_args_pa, 8U, 3U, 0xFFFFFFFFU);
	draw_text(40U + 16U * 18U, 300U, "FB=0X", 3U, 0xFFA0A0A0U);
	draw_hex(40U + 23U * 18U, 300U, fb, 8U, 3U, 0xFFFFFFFFU);
	draw_text(40U + 32U * 18U, 300U, "W=", 3U, 0xFFA0A0A0U);
	draw_dec(40U + 34U * 18U, 300U, g_fb_width, 3U, 0xFFFFFFFFU);
	draw_text(40U + 40U * 18U, 300U, "H=", 3U, 0xFFA0A0A0U);
	draw_dec(40U + 42U * 18U, 300U, g_fb_height, 3U, 0xFFFFFFFFU);
	draw_text(40U, 360U, "DPI=32  ROW=", 3U, 0xFFA0A0A0U);
	draw_dec(40U + 12U * 18U, 360U, g_fb_rowbytes, 3U, 0xFFFFFFFFU);
	draw_text(40U + 24U * 18U, 360U, "M=", 3U, 0xFFA0A0A0U);
	draw_dec(40U + 26U * 18U, 360U, g_fb_use, 3U, 0xFFFFFFFFU);
	/* horizontal rule */
	for (y = 760U; y < 768U; y++) {
		for (x = 40U; x < g_fb_width - 40U; x++) {
			volatile f_u32 *p = (volatile f_u32 *)(g_draw_base + (f_u64)y * g_fb_rowbytes + (f_u64)x * 4ULL);
			*p = 0xFF00A0FFU;
		}
	}
	screen_barrier();
	fairlady_early_screen_stage(1U, "S1 START_ENTRY");
}

/*
 * Ensure [fb_base, fb_base+size) is mapped in the TTBR0 V=P bootstrap table.
 * Existing L2 entries covering the framebuffer are replaced with 2 MiB
 * write-combining block descriptors: xnu's bootstrap map marks all of RAM as
 * write-back, and leaving the GOP range cacheable would keep post-MMU stage
 * markers in the D-cache instead of the scanout buffer.  Mappings outside the
 * framebuffer are untouched.  Runs before the MMU is enabled, with the early
 * stack in place.
 */
f_u64
fairlady_early_bootstrap_map(f_u64 l1_root, f_u64 free_ptr, f_u64 end_ptr)
{
	f_u64 start, end, a;
	f_u64 fb = g_fb_base;
	f_u64 bytes;

	if (fb < 0x01000000ULL || fb >= 0x8000000000ULL) {
		fb = FB_FALLBACK_PA;
	}
	if (g_fb_width == 0U || g_fb_height == 0U || g_fb_rowbytes == 0U) {
		bytes = (f_u64)FB_FALLBACK_ROWBYTES * (f_u64)FB_FALLBACK_HEIGHT;
	} else {
		bytes = (f_u64)g_fb_rowbytes * (f_u64)g_fb_height;
	}
	start = fb & ~0x1FFFFFULL;
	end = (fb + bytes + 0x1FFFFFULL) & ~0x1FFFFFULL;
	for (a = start; a < end; a += 0x200000ULL) {
		f_u64 l1_index = (a >> 30) & 0x1FFULL;
		volatile f_u64 *l1 = (volatile f_u64 *)(l1_root + l1_index * 8ULL);
		f_u64 entry = *l1;
		if ((entry & 1ULL) == 0ULL) {
			f_u64 l2_pa;
			volatile f_u64 *l2;
			f_u32 i;
			if (free_ptr + 4096ULL > end_ptr) {
				return 0ULL;
			}
			l2_pa = free_ptr;
			free_ptr += 4096ULL;
			l2 = (volatile f_u64 *)l2_pa;
			for (i = 0; i < 512U; i++) {
				l2[i] = 0ULL;
			}
			*l1 = (l2_pa & 0x0000fffffffff000ULL) | 0x3ULL;
			entry = *l1;
		}
		if ((entry & 3ULL) != 3ULL) {
			/* xnu's V=P bootstrap map uses L2 tables; leave an unexpected
			 * 1 GiB block covering the whole kernel region intact. */
			continue;
		}
		{
			f_u64 l2_pa = entry & 0x0000fffffffff000ULL;
			f_u64 l2_index = (a >> 21) & 0x1FFULL;
			volatile f_u64 *l2e = (volatile f_u64 *)(l2_pa + l2_index * 8ULL);
			*l2e = (a & 0x0000ffffffe00000ULL) |
			    (1ULL << 54) | (1ULL << 53) | 0x605ULL;
		}
	}
	screen_barrier();
	return 1ULL;
}
