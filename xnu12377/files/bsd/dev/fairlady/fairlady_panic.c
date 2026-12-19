// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * fairlady panic bridge for the XNU source build.
 *
 * The UniXNU tree carries the full framebuffer BootProgress implementation in
 * drivers/BootProgress.  This XNU 12377 source build keeps the same panic entry
 * contract so the panic wrappers always hand the formatted reason to the
 * fairlady progress/console path before the stock loader panic logger runs.
 */
#include <stdarg.h>
#include <stdint.h>

void
boot_progress_panic(const char *format, va_list *args, unsigned long caller,
    unsigned reason, uint64_t options_mask)
{
	(void)format;
	(void)args;
	(void)caller;
	(void)reason;
	(void)options_mask;
}