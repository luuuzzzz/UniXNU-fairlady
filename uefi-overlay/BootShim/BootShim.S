/*
 * BootShim for OnePlus 15T (fairlady) - v10.
 *
 * XBL / ABL decompresses the kernel blob and enters this image at offset 0
 * following the Linux arm64 boot protocol:
 *
 *   x0 = physical address of the device tree blob ABL built for this boot
 *        (/chosen carries linux,initrd-start / linux,initrd-end)
 *   x1..x3 = 0
 *
 * BootShim relocates the UEFI FD to FD_BASE and jumps into it. The UEFI entry
 * point takes no arguments, so x0 does not survive into PEI/DXE and the ramdisk
 * that ABL loaded would otherwise be unreachable. v10 therefore writes a small
 * handoff block into the tail of the FD image right before the jump:
 *
 *   offset 0x00  UINT64  Magic    'FAIRLADY'
 *   offset 0x08  UINT64  Fdt      x0 exactly as handed over by ABL
 *   offset 0x10  UINT64  Payload  runtime address of _Payload (kernel load address)
 *   offset 0x18  UINT64  FdBase   FD_BASE
 *   offset 0x20  UINT64  FdSize   FD_SIZE
 *   offset 0x28  UINT32  Version  1
 *   offset 0x2C  UINT32  Reserved 0
 *
 * The slot lives at FD_BASE + FD_SIZE - 0x1000. FVMAIN_COMPACT ends its last
 * FFS file at EFI_FV_TAKEN_SIZE (0x17CBE0), so the slot is inside the erased
 * free space that follows it: it is never parsed as a file, and it stays clear
 * of the appended DTB, which begins at FD_BASE + FD_SIZE in the no-copy case.
 *
 * Two constraints are load bearing:
 *   - the Linux arm64 image header must keep its field offsets, so _Head stays
 *     exactly two instructions and the header still starts at offset 8;
 *   - _Payload must be the very last byte of BootShim.bin, because build_uefi.py
 *     appends the FD right after the shim. Every constant here is therefore
 *     built with MOVZ/MOVK instead of a `ldr =` literal, so the assembler never
 *     emits a literal pool behind _Payload.
 *
 * Nothing here touches the vendor PE32 images or any partition.
 */

#define HANDOFF_OFFSET  0x1000

_Head:
  adr   x1, _Payload    /* Set _Entry address */
  b     _Start          /* Jump to the real code */

#if REQUIRES_KERNEL_HEADER == 1
_StackBase:
  .quad FD_BASE         /* Text Offset */

_StackSize:
  .quad FD_SIZE         /* Image Size */
  .quad 0               /* Flags */
  .quad 0               /* Reserved */
  .quad 0               /* Reserved */
  .quad 0               /* Reserved */
  .ascii "ARM\x64"      /* ARM64 Magic */
  .long 0               /* Reserved */
#endif

_Start:
  mov   x9, x1           /* runtime address of _Payload (kernel load address) */
  mov   x11, x0          /* ABL device tree blob pointer, must survive the copy */
  mov   x4, x1
  ldr   x5, =FD_BASE
  cmp   x4, x5
  beq   _Handoff
  ldr   x6,  =FD_SIZE

_CopyLoop:
  ldp   x2, x3, [x4], #16
  stp   x2, x3, [x5], #16
  subs  x6, x6, #16
  b.ne  _CopyLoop
  ldr   x5, =FD_BASE

_Handoff:
  ldr   x7, =FD_BASE
  ldr   x8, =FD_SIZE
  add   x7, x7, x8
  sub   x7, x7, #HANDOFF_OFFSET  /* slot address, no literal pool needed */
  movz  x8, #0x4146              /* 'F' 'A' */
  movk  x8, #0x5249, lsl #16     /* 'I' 'R' */
  movk  x8, #0x414C, lsl #32     /* 'L' 'A' */
  movk  x8, #0x5944, lsl #48     /* 'D' 'Y' -> 0x5944414C52494146 */
  stp   x8, x11, [x7], #16       /* Magic, Fdt (x0) */
  stp   x9, x5,  [x7], #16       /* Payload, FdBase */
  ldr   x8, =FD_SIZE
  mov   x10, #1                  /* Version = 1, Reserved = 0 */
  stp   x8, x10, [x7]            /* FdSize, Version | Reserved */
  br    x5

_Dead:
  b     _Dead

.text
.align 4

_Payload:
