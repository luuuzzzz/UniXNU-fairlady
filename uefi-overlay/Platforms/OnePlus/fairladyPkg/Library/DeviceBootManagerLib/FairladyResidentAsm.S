// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// fairlady v43 resident loader helpers and CPU1 entry trampoline.
//
// FairladyResidentTrampolineStart..End is a completely position-independent
// 4 KiB blob copied to an allocated UEFI page.  CPU1 enters it through PSCI
// CPU_ON with the MMU and D-cache off.  It restores CPACR/SCTLR, points
// VBAR_EL1 at its own tiny vector table, and branches to the XNU entry point.
//
// The blob layout is fixed:
//   +0x000 entry code / fault trap / fault marker
//   +0x800 16-entry EL1 vector table (2 KiB aligned as required by VBAR_EL1)
//   +0x1000 end

	.text

// x0 -> FAIRLADY_RESIDENT_START_INFO { EntryPa, BootArgsPa, Cpacr, Sctlr, ... }
	.balign 4096
	.global FairladyResidentTrampolineStart
FairladyResidentTrampolineStart:
	msr	daifset, #0xf
	ldr	x9, [x0, #16]
	msr	cpacr_el1, x9
	ldr	x9, [x0, #24]
	bic	x9, x9, #0x1
	bic	x9, x9, #0x4
	bic	x9, x9, #0x1000
	msr	sctlr_el1, x9
	isb
	tlbi	vmalle1
	dsb	sy
	isb
	adr	x9, FairladyResidentVectors
	msr	vbar_el1, x9
	isb
	ldr	x9, [x0, #0]
	ldr	x10, [x0, #8]
	mov	x0, x10
	br	x9

	// Entry must never fall through into the fault trap.
	b	FairladyResidentFault

	.balign 8
FairladyResidentFaultMark:
	.quad 0

FairladyResidentFault:
	adr	x9, FairladyResidentFaultMark
	movz	x10, #0xFA17
	movk	x10, #0x464C, lsl #16
	str	x10, [x9]
	dsb	sy
1:
	wfe
	b	1b

	.balign 0x800
FairladyResidentVectors:
	.rept 16
	b	FairladyResidentFault
	.balign 0x80
	.endr

	.global FairladyResidentTrampolineEnd
FairladyResidentTrampolineEnd:

// UINT64 FairladyResidentReadCpacr(VOID)
	.global FairladyResidentReadCpacr
FairladyResidentReadCpacr:
	mrs	x0, cpacr_el1
	ret

// UINT64 FairladyResidentReadSctlr(VOID)
	.global FairladyResidentReadSctlr
FairladyResidentReadSctlr:
	mrs	x0, sctlr_el1
	ret

// UINT64 FairladyResidentReadCntpct(VOID)
	.global FairladyResidentReadCntpct
FairladyResidentReadCntpct:
	isb
	mrs	x0, cntpct_el0
	ret

// UINT64 FairladyResidentReadCntfrq(VOID)
	.global FairladyResidentReadCntfrq
FairladyResidentReadCntfrq:
	mrs	x0, cntfrq_el0
	ret

// VOID FairladyResidentCleanRange(UINT64 Start, UINT64 Length)
	.global FairladyResidentCleanRange
FairladyResidentCleanRange:
	cbz	x1, 2f
	bic	x0, x0, #63
	add	x1, x0, x1
1:
	dc	civac, x0
	add	x0, x0, #64
	cmp	x0, x1
	b.lo	1b
	dsb	sy
	isb
2:
	ret

// VOID FairladyResidentInvalidateRange(UINT64 Start, UINT64 Length)
	.global FairladyResidentInvalidateRange
FairladyResidentInvalidateRange:
	cbz	x1, 2f
	bic	x0, x0, #63
	add	x1, x0, x1
1:
	dc	ivac, x0
	add	x0, x0, #64
	cmp	x0, x1
	b.lo	1b
	dsb	sy
	isb
2:
	ret

// INT64 FairladyResidentPsciCpuOn(UINT64 TargetCpu, UINT64 EntryPa, UINT64 ContextId)
	.global FairladyResidentPsciCpuOn
FairladyResidentPsciCpuOn:
	mov	x3, x2
	mov	x2, x1
	mov	x1, x0
	movz	x0, #0x0003
	movk	x0, #0xC400, lsl #16
	smc	#0
	ret

// VOID FairladyResidentPsciSystemReset(VOID)
	.global FairladyResidentPsciSystemReset
FairladyResidentPsciSystemReset:
	movz	x0, #0x0009
	movk	x0, #0x8400, lsl #16
	mov	x1, xzr
	mov	x2, xzr
	mov	x3, xzr
	smc	#0
	ret