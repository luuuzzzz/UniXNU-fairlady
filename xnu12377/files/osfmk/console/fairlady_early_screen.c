/*
 * fairlady v22 ultra-early VM diagnosis (v20 S1..S7 and v21 S4.1..S4.10 retained).
 *
 * This file is linked into xnu-12377.121.6 for the OnePlus 15T (fairlady /
 * SM8850) and is deliberately freestanding: fairlady_early_entry_c() runs from
 * _start before the MMU and before any kernel C runtime exists.  It paints the
 * GOP framebuffer directly so a photo can tell whether XNU executed _start,
 * arm_init, PE_init_platform, arm_vm_init (including the TTBR0/TTBR1 switch),
 * pmap bootstrap, PE_init_iokit, and vc_fairlady_boot_logo.
 *
 * v22 additions (RAM-only, no UFS/GPT access):
 *  - raw boot_args diagnostics: boot_args PA, Revision/Version qword, Video
 *    fb/row/width/height/depth, physBase/memSize, runtime _mh_execute_header
 *    physical base and a DarwinBoot-compatible kernel-end derived args PA;
 *  - probe the live framebuffer base by its UniXNU background pixel signature
 *    (0x000B0C0F at the screen border) before clearing anything.  v21 photo
 *    geometry showed the UI was scanout-aligned for UniXNU (footer status at
 *    row 2254) while our footer was ~1024 rows too high, i.e. drawing through
 *    the 0xFC300000 fallback rather than the actual scanout base.  The probe is
 *    a RAM read-only search over [0xFB000000,0xFE000000); it does not touch
 *    UFS/GPT.  If a candidate is found it becomes g_fb_base for all markers;
 *  - S4.31..S4.41 finer markers around arm_vm_physmap_init/slide/granular
 *    protection, plus a cheap "SUB" progress line for repeated helper calls;
 *  - a fixed diagnostic band at code rows 1040..1310 so that, even if the base
 *    is still wrong by ~1024 rows, the same values remain visible at the top.
 *
 * The code uses no FP/SIMD and no external library calls (constant /10 is
 * lowered to arm64 udiv), and is built with -ffreestanding -fno-builtin
 * -fno-stack-protector
 * -mgeneral-regs-only -fno-jump-tables by osfmk/conf/Makefile.arm64.
 */
typedef unsigned char  f_u8;
typedef unsigned int   f_u32;
typedef unsigned long  f_u64;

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
#define FB_USE_FALLBACK      1U
#define FB_USE_RAW           2U
#define FB_USE_PROBE         4U
#define FB_USE_RECOVERED     8U
#define FB_USE_PROBE_OR_RAW  16U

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
static f_u64 g_fb_alias;       /* phystokv(fb) KVA alias after the MMU switch */
static f_u32 g_vm_phase;       /* 1: post-TTBR0-switch alias, needs dc cvac */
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

/* Keep all v20/v21 marker literals and add the v22 build marker in one used blob. */
static const char fairlady_build_markers[] __attribute__((used)) =
	"FAIRLADY XNU V20 ULTRA-EARLY SCREEN MARKER\0"
	"FAIRLADY XNU V21 ULTRA-EARLY VM MARKER\0"
	"FAIRLADY XNU V22 ULTRA-EARLY VM DIAG\0";

static f_u32 stage_color(f_u32 stage);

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

static void flush_fb_cache(void)
{
	if (!g_vm_phase) {
		return;
	}
#if defined(__aarch64__)
	{
		f_u64 p = g_draw_base & ~63ULL;
		f_u64 end = g_draw_base + (f_u64)g_fb_rowbytes * (f_u64)g_fb_height;
		while (p < end) {
			__asm__ volatile("dc cvac, %0" : : "r"(p) : "memory");
			p += 64ULL;
		}
		__asm__ volatile("dsb sy" ::: "memory");
	}
#endif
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
	fill_rect(0U, 1036U, g_fb_width, 278U, 0xFF000000U);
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
	if (stage >= 400U) {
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

static void screen_stage(f_u32 stage, const char *label, f_u32 color)
{
	f_u32 line_y;
	if (!g_screen_ready) {
		return;
	}
	if (g_trace_count < 40U) {
		g_trace_colors[g_trace_count++] = color;
	}
	line_y = 430U + g_stage_lines * 62U;
	if (line_y + 50U < g_fb_height &&
	    line_y + 50U < ((g_fb_height > 360U) ? (g_fb_height - 360U) : 0U)) {
		fill_rect(56U, line_y, g_fb_width - 112U, 46U, 0xFF000000U);
		fill_rect(56U, line_y, 26U, 46U, color);
		draw_text(104U, line_y + 8U, label, 4U, 0xFFFFFFFFU);
	}
	g_stage_lines++;
	draw_diag_block();
	draw_footer(stage, label, color);
	screen_barrier();
	flush_fb_cache();
}

/* Cheap repeated-call progress line used inside the granular page-table
 * helpers.  It does not append to the persistent trace (there can be many
 * calls); it only keeps the latest sub-stage and call count visible at
 * code row 1284, inside the fixed diagnostic band. */
void
fairlady_early_screen_substage(f_u32 stage, const char *label)
{
	f_u32 x;
	f_u32 color;
	if (!g_screen_ready) {
		return;
	}
	g_sub_count++;
	if (g_fb_width < 640U || g_fb_height < 1400U) {
		return;
	}
	g_draw_base = (g_vm_phase && g_fb_alias >= 0xFFFF000000000000ULL) ? g_fb_alias : g_fb_base;
	color = stage_color(stage);
	fill_rect(36U, 1276U, g_fb_width - 72U, 36U, 0xFF000000U);
	fill_rect(40U, 1284U, 10U, 22U, color);
	x = draw_text(58U, 1284U, "SUB ", 3U, 0xFFA0A0A0U);
	x = draw_text(x, 1284U, label, 3U, 0xFFFFFFFFU);
	x = draw_text(x, 1284U, " N=", 3U, 0xFFA0A0A0U);
	draw_dec(x, 1284U, g_sub_count, 3U, 0xFFFFFFFFU);
	screen_barrier();
	flush_fb_cache();
}

static f_u32 stage_color(f_u32 stage)
{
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
	g_draw_base = g_fb_base;
	g_vm_phase = 0U;
	screen_stage(stage, label, color);
}

/* v22: show the /chosen dram-base/dram-size read by arm_init.c (RAM-only). */
void
fairlady_early_set_dram(f_u64 base, f_u64 size)
{
	g_dram_base = base;
	g_dram_size = size;
	if (g_screen_ready) {
		g_draw_base = g_fb_base;
		g_vm_phase = 0U;
		draw_diag_block();
		screen_barrier();
	}
}

/* v21: save the KVA framebuffer alias computed after arm_vm_physmap_init(). */
void
fairlady_early_set_vm_alias(f_u64 fb_kva)
{
	if (fb_kva >= 0xFFFF000000000000ULL) {
		g_fb_alias = fb_kva;
	}
}

/* v21 post-MMU-switch stage: draw through phystokv(fb) and clean D-cache. */
void
fairlady_early_screen_stage_vm(f_u32 stage, const char *label, f_u64 fb_kva)
{
	fairlady_early_set_vm_alias(fb_kva);
	if (g_fb_alias < 0xFFFF000000000000ULL) {
		return;
	}
	g_draw_base = g_fb_alias;
	g_vm_phase = 1U;
	screen_stage(stage, label, stage_color(stage));
}

void
fairlady_early_screen_stage_alias(f_u32 stage, const char *label)
{
	if (g_fb_alias < 0xFFFF000000000000ULL) {
		return;
	}
	g_draw_base = g_fb_alias;
	g_vm_phase = 1U;
	screen_stage(stage, label, stage_color(stage));
}

f_u64
fairlady_early_fb_pa(void)
{
	return g_fb_base;
}

void
fairlady_screen_stage_kva(f_u64 base, f_u64 rowbytes, f_u32 width, f_u32 height,
    f_u32 stage, const char *label)
{
	if (base != 0 && width >= 320U && height >= 320U && rowbytes >= (f_u64)width * 4ULL) {
		g_fb_base = base;
		g_fb_width = width;
		g_fb_height = height;
		g_fb_rowbytes = (f_u32)rowbytes;
		g_fb_stride_px = g_fb_rowbytes >> 2;
		g_screen_ready = 1U;
		g_screen_kva = 1U;
		g_draw_base = base;
		g_vm_phase = 0U;
		screen_stage(stage, label, stage_color(stage));
		return;
	}
	/* v21: if vinfo is not ready yet, keep drawing through the physmap alias
	 * saved by arm_vm_init instead of falling back to the unmapped low PA. */
	if (g_fb_alias >= 0xFFFF000000000000ULL) {
		g_draw_base = g_fb_alias;
		g_vm_phase = 1U;
		screen_stage(stage, label, stage_color(stage));
	}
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

	g_screen_ready = 0U;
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

	/* RAM-only scan for UniXNU's live framebuffer before clearing it. */
	g_probe_fb = fairlady_probe_fb_base();

	if (fb < 0x01000000ULL || fb >= 0x8000000000ULL) {
		fb = FB_FALLBACK_PA;
	}
	if (width < 320ULL || width > 4096ULL) {
		width = FB_FALLBACK_WIDTH;
	}
	if (height < 320ULL || height > 8192ULL) {
		height = FB_FALLBACK_HEIGHT;
	}
	if (row < width * 4ULL || row > 65536ULL) {
		row = FB_FALLBACK_ROWBYTES;
	}
	if (g_probe_fb != 0ULL) {
		/* Ground truth scanout base.  Geometry comes from raw boot_args when
		 * valid, otherwise the panel's fallback 1216x2640/4864. */
		fb = g_probe_fb;
		g_fb_use |= FB_USE_PROBE;
	} else if ((g_fb_use & FB_USE_RAW) == 0U) {
		g_fb_use |= FB_USE_FALLBACK;
	}
	g_fb_base = fb;
	g_draw_base = fb;
	g_fb_width = (f_u32)width;
	g_fb_height = (f_u32)height;
	g_fb_rowbytes = (f_u32)row;
	g_fb_stride_px = g_fb_rowbytes >> 2;
	g_fb_depth = (f_u32)depth;
	g_screen_ready = 1U;

	/* Deep blue background with a bright header stripe: impossible to miss. */
	clear_screen(0xFF101820U);
	fill_rect(0, 0, g_fb_width, 18U, 0xFFFFFF00U);
	fill_rect(0, 30, g_fb_width, 8U, 0xFF00A0FFU);
	/* Persistent swatch equivalent to the assembly magenta probe. */
	if (g_fb_width > 148U) {
		fill_rect(g_fb_width - 88U, 64U, 48U, 48U, 0xFFFF00FFU);
	}
	draw_text(40U, 64U, "FAIRLADY XNU V22", 6U, 0xFFFFFFFFU);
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
