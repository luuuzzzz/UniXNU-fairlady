// SPDX-License-Identifier: BSD-2-Clause-Patent
// Fairlady v17 minimal no-dependency mockfs EL0 probe.
// Runs as /sbin/launchd (PID 1) from a signed static Mach-O on md0.
// Observable contract: the entry point has no libc, no write(2), no open(2)
// and no console path. It enters EL0 and issues the raw Darwin exit(22)
// syscall as its very first action. XNU must then take the initproc critical
// exit path and print an initproc exit status 22 panic. If the syscall
// unexpectedly returns instead of terminating PID 1, brk #0x17 raises a
// visible EL0 breakpoint exception (BootProgress prints V17-EL0-BRK).
//
// The marker length and exit status are asserted by
// build-fairlady-observable-fixture.py and .github/workflows/xnu.yml.

.text
.p2align 2
.globl _start
.globl _checkpoint
_start:
    // exit(22): raw Darwin arm64 syscall, no arguments read from stack/memory.
    mov x0, #22
    mov x16, #1
    svc #0x80
    // Only reached if exit(22) returned; makes EL0 execution observable even
    // when the exit syscall path is broken.
    brk #0x17

_checkpoint:
    b _checkpoint

.data
.p2align 3
.globl _message
_message:
    .ascii "V17-EL0-EXIT-22\n"
_message_end:
