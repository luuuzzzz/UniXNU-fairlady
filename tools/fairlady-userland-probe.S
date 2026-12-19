// SPDX-License-Identifier: BSD-2-Clause-Patent
// Fairlady v16 observable mockfs EL0 fixture.
// Runs as /sbin/launchd (PID 1) from a signed static Mach-O on md0.
// Observable contract:
//   1. attempt write(1, "V16-USERLAND-OK\n", 16);
//   2. open("/dev/console", O_WRONLY) and, if open succeeds, write the same marker;
//   3. exit(22) (0x16) so XNU records an unambiguous initproc exit status/panic
//      even if no console output reaches the framebuffer.
// The marker length and exit status are asserted by build-fairlady-observable-fixture.py.

.text
.p2align 2
.globl _start
.globl _checkpoint
_start:
    adrp x19, _results@PAGE
    add x19, x19, _results@PAGEOFF

    // write(1, marker, 16): works if the launcher inherited a console descriptor.
    mov x0, #1
    adrp x1, _message@PAGE
    add x1, x1, _message@PAGEOFF
    mov x2, #16
    mov x16, #4
    svc #0x80
    mrs x9, nzcv
    str x0, [x19]
    str x9, [x19, #8]

    // fd = open("/dev/console", O_WRONLY, 0)
    adrp x0, _console_path@PAGE
    add x0, x0, _console_path@PAGEOFF
    mov x1, #1
    mov x2, #0
    mov x16, #5
    svc #0x80
    mrs x9, nzcv
    str x0, [x19, #16]
    str x9, [x19, #24]
    tbnz w9, #29, .Lskip_console_write       // carry set => open error

    // write(fd, marker, 16): BootProgress console receives this synchronously.
    adrp x1, _message@PAGE
    add x1, x1, _message@PAGEOFF
    mov x2, #16
    mov x16, #4
    svc #0x80
    mrs x9, nzcv
    str x0, [x19, #32]
    str x9, [x19, #40]

.Lskip_console_write:
    // exit(22): PID 1 exit is a fatal, visible initproc panic with exit status 22.
    mov x0, #22
    mov x16, #1
    svc #0x80
    brk #0x16

_checkpoint:
    b _checkpoint

.data
.p2align 3
.globl _results
.globl _console_path
.globl _message
_results:
    .quad 0, 0, 0, 0, 0, 0
_console_path:
    .asciz "/dev/console"
.p2align 3
_message:
    .ascii "V16-USERLAND-OK\n"
_message_end:
