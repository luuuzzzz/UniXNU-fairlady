// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * fairlady panic bridge for the XNU source build (v24).
 *
 * The stock panic entry point calls boot_progress_panic() before
 * loader_panic_log() and before the early-panic spin.  v24 renders the panic
 * reason plus the last early stage and ESR/ELR/FAR/SPSR into the framebuffer
 * through the verified g_fb_alias (dc cvac + dsb sy), so a post-S4.10 panic
 * can no longer be silent even when serial is absent (serial=0).
 */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

/* v50: match FAIRLADY_LIVE_REASON_LEN in osfmk/console/fairlady_live.h. */
#define FAIRLADY_PANIC_REASON_MAX 1024U

extern void fairlady_early_panic_report(const char *reason);
extern int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);

void
boot_progress_panic(const char *format, va_list *args, unsigned long caller,
    unsigned reason, uint64_t options_mask)
{
	char buf[FAIRLADY_PANIC_REASON_MAX];
	va_list ap;

	(void)caller;
	(void)reason;
	(void)options_mask;
	buf[0] = '\0';
	if (format != (const char *)0 && args != (va_list *)0) {
		va_copy(ap, *args);
		vsnprintf(buf, sizeof(buf), format, ap);
		va_end(ap);
	} else if (format != (const char *)0) {
		buf[0] = '?';
		buf[1] = '\0';
	}
	fairlady_early_panic_report(buf);
}
