#include <Library/MemoryMapHelperLib.h>
#include <Library/AssemblyUtilsLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>

//
// Diagnostic v8 fallback switch: set to 0 to restore the v7 transition
// behavior (SchedulerInterfaceAddr=0; no Scheduler HOB and no CreateFvList).
//
#ifndef XBL_DIAG_ENABLE_SCHEDULER_INTERFACE
#define XBL_DIAG_ENABLE_SCHEDULER_INTERFACE 1
#endif

#define STOCK_KERNEL_PROTOCOL_SIZE 0x60U

VOID
ParseAdrpInstruction (
  IN  UINT32                Instruction,
  IN  UINT64                InstructionLocation,
  OUT EFI_PHYSICAL_ADDRESS *BaseAddress,
  OUT UINT32               *Register)
{
  // Extract IMMHI & IMMLO
  UINT32 ImmHi = (Instruction >> 5)  & 0x7FFFF;
  UINT32 ImmLo = (Instruction >> 29) & 0x3;

  // Create IMM21
  INT32 Imm21 = (ImmHi << 2) | ImmLo;

  // Populate Remaining Bits
  if (Imm21 & 0x100000) { 
    Imm21 |= 0xFFE00000; 
  }

  // Pass Values
  *BaseAddress = (InstructionLocation & ~0xFFF) + ((INT64)Imm21 << 12);
  *Register    = Instruction & 0x1F;
}

VOID
ParseAddInstruction (
  IN  UINT32  Instruction,
  OUT UINT32 *AddressOffset,
  OUT UINT32 *SourceRegister,
  OUT UINT32 *TargetRegister)
{
  // Pass Values
  *AddressOffset  = (Instruction >> 10) & 0xFFF;
  *SourceRegister = (Instruction >> 5)  & 0x1F;
  *TargetRegister = Instruction         & 0x1F;
}

EFI_PHYSICAL_ADDRESS
ParseHobFunction (
  IN EFI_PHYSICAL_ADDRESS  FunctionStart,
  IN EFI_GUID             *ProtocolGuid,
  IN EFI_PHYSICAL_ADDRESS  Limit)
{
  EFI_PHYSICAL_ADDRESS ProtocolAddress  = 0;
  UINT64               AdrpRegValue[32] = {0};
  BOOLEAN              GuidMatched      = FALSE;

  // Go thru the HOB Function (bounded to the stock FD_Reserved region so a candidate
  // without a RET cannot scan past the region into arbitrary memory)
  for (EFI_PHYSICAL_ADDRESS Current = FunctionStart; Current < Limit; Current += ARM64_INSTRUCTION_LENGTH) {
    // Get Current Instruction
    UINT32 Instruction = ARM64_INSTRUCTION (Current);

    // Check for Return Instruction
    if (Instruction == 0xD65F03C0) {
      break;
    }

    // Check for ADRP Instruction
    if ((Instruction & 0x9F000000) == 0x90000000) {
      EFI_PHYSICAL_ADDRESS BaseAddress;
      UINT32               Register;

      // Parse ADRP Instruction
      ParseAdrpInstruction (Instruction, Current, &BaseAddress, &Register);

      // Save ADRP Value
      AdrpRegValue[Register] = BaseAddress;
    }

    // Check for ADD Instruction
    if ((Instruction & 0xFFC00000) == 0x91000000) {
      UINT32 AddressOffset;
      UINT32 SourceRegister;
      UINT32 TargetRegister;

      // Parse ADD Instruction
      ParseAddInstruction (Instruction, &AddressOffset, &SourceRegister, &TargetRegister);

      // Verify ADRP Instruction Value
      if (AdrpRegValue[TargetRegister] == 0) {
        continue;
      }

      // Append Address Offset
      AdrpRegValue[TargetRegister] += AddressOffset;

      // Compare Protocol GUIDs
      if (CompareGuid ((EFI_GUID *)AdrpRegValue[TargetRegister], ProtocolGuid) != 0) {
        GuidMatched = TRUE;
        continue;
      }

      // Set Protocol Address
      ProtocolAddress = AdrpRegValue[TargetRegister];
    }
  }

  // Return Protocol Address
  return GuidMatched == TRUE ? ProtocolAddress : 0;
}


//
// Diagnostic v4: minimal SecFdtInit replication for the stock UEFI
// DtbExtension vtable. Stock PlatformPei::SecFdtInit (0xC6815DB0)
// initializes the global DTB pointer at 0xC684D100 from the BootSharedImem
// cookie. The Mu-Silicium replacement PEI previously only recovered the
// DtbExtension HOB pointer, leaving 0xC684D100 zero.
//
#define BOOT_SHARED_IMEM_COOKIE_BASE  0x14680000ULL
#define BOOT_SHARED_DTB_PTR_OFFSET    0x58
#define BOOT_SHARED_DTB_SIZE_OFFSET   0x60
#define STOCK_XBL_DT_BASE             0x81A00000ULL
#define STOCK_XBL_DT_LIMIT            0x81A40000ULL
#define STOCK_DTB_GLOBAL_ADDR         0xC684D100ULL
#define FDT_MAGIC_BE                  0xD00DFEEDU
#define FDT_HEADER_SIZE               0x28U

STATIC
UINT32
ReadBe32 (
  IN CONST volatile UINT8 *Buffer
  )
{
  return ((UINT32)Buffer[0] << 24) |
         ((UINT32)Buffer[1] << 16) |
         ((UINT32)Buffer[2] << 8)  |
         (UINT32)Buffer[3];
}

STATIC
BOOLEAN
ContainsAsciiString (
  IN EFI_PHYSICAL_ADDRESS Base,
  IN UINT32               Length,
  IN CONST CHAR8          *Needle
  )
{
  volatile CONST UINT8 *Bytes;
  UINT32                NeedleLength;
  UINT32                Index;
  UINT32                Match;

  if (Base == 0 || Length == 0 || Needle == NULL) {
    return FALSE;
  }

  NeedleLength = 0;
  while (Needle[NeedleLength] != '\0') {
    NeedleLength++;
  }
  if (NeedleLength == 0 || Length < NeedleLength) {
    return FALSE;
  }

  Bytes = (volatile CONST UINT8 *)(UINTN)Base;
  for (Index = 0; Index + NeedleLength <= Length; Index++) {
    if (Bytes[Index] != (UINT8)Needle[0]) {
      continue;
    }
    Match = 1;
    while (Match < NeedleLength && Bytes[Index + Match] == (UINT8)Needle[Match]) {
      Match++;
    }
    if (Match == NeedleLength) {
      return TRUE;
    }
  }

  return FALSE;
}

STATIC
VOID
InitializeStockDtbExtensionGlobal (
  IN EFI_PHYSICAL_ADDRESS ReservedFdAddress,
  IN EFI_PHYSICAL_ADDRESS ReservedFdLength,
  IN EFI_PHYSICAL_ADDRESS DtbExtensionAddr
  )
{
  volatile UINT8 *Cookie;
  UINT64          DtbBlob;
  UINT32          DtbSize;
  UINT32          Magic;
  UINT32          TotalSize;
  BOOLEAN         RangeValid;
  BOOLEAN         LooksKaanapali;
  BOOLEAN         LooksCanoe;
  BOOLEAN         LooksClockControllers;

  if (DtbExtensionAddr == 0) {
    DEBUG ((EFI_D_ERROR, "DtbExtensionInit: skipped, DtbExtensionAddr is NULL\n"));
    return;
  }

  if (DtbExtensionAddr < ReservedFdAddress ||
      DtbExtensionAddr >= ReservedFdAddress + ReservedFdLength ||
      STOCK_DTB_GLOBAL_ADDR < ReservedFdAddress ||
      STOCK_DTB_GLOBAL_ADDR + sizeof (UINT64) > ReservedFdAddress + ReservedFdLength) {
    DEBUG ((
      EFI_D_ERROR,
      "DtbExtensionInit: skipped, vtable=0x%p or global=0x%p outside FD_Reserved [0x%p,0x%p)\n",
      (VOID *)(UINTN)DtbExtensionAddr,
      (VOID *)(UINTN)STOCK_DTB_GLOBAL_ADDR,
      (VOID *)(UINTN)ReservedFdAddress,
      (VOID *)(UINTN)(ReservedFdAddress + ReservedFdLength)
      ));
    return;
  }

  Cookie  = (volatile UINT8 *)(UINTN)BOOT_SHARED_IMEM_COOKIE_BASE;
  DtbBlob = *(volatile UINT64 *)(Cookie + BOOT_SHARED_DTB_PTR_OFFSET);
  DtbSize = *(volatile UINT32 *)(Cookie + BOOT_SHARED_DTB_SIZE_OFFSET);

  if (DtbBlob == 0) {
    DEBUG ((
      EFI_D_ERROR,
      "DtbExtensionInit: DTBBlob NULL (cookie=0x%p +0x58=0x%p, +0x60 size=0x%x); not writing 0x%p\n",
      (VOID *)(UINTN)BOOT_SHARED_IMEM_COOKIE_BASE,
      (VOID *)(UINTN)DtbBlob,
      (UINTN)DtbSize,
      (VOID *)(UINTN)STOCK_DTB_GLOBAL_ADDR
      ));
    return;
  }

  RangeValid = (DtbBlob >= STOCK_XBL_DT_BASE) &&
               (DtbBlob < STOCK_XBL_DT_LIMIT) &&
               (DtbSize >= FDT_HEADER_SIZE) &&
               (DtbSize <= (STOCK_XBL_DT_LIMIT - STOCK_XBL_DT_BASE)) &&
               (DtbBlob <= STOCK_XBL_DT_LIMIT - DtbSize);
  if (!RangeValid) {
    DEBUG ((
      EFI_D_ERROR,
      "DtbExtensionInit: DTBBlob Invalid range (ptr=0x%p size=0x%x expected [0x%p,0x%p)); not writing 0x%p\n",
      (VOID *)(UINTN)DtbBlob,
      (UINTN)DtbSize,
      (VOID *)(UINTN)STOCK_XBL_DT_BASE,
      (VOID *)(UINTN)STOCK_XBL_DT_LIMIT,
      (VOID *)(UINTN)STOCK_DTB_GLOBAL_ADDR
      ));
    return;
  }

  Magic     = ReadBe32 ((volatile CONST UINT8 *)(UINTN)DtbBlob);
  TotalSize = ReadBe32 ((volatile CONST UINT8 *)(UINTN)(DtbBlob + 4));
  if (Magic != FDT_MAGIC_BE || TotalSize < FDT_HEADER_SIZE || TotalSize > DtbSize) {
    DEBUG ((
      EFI_D_ERROR,
      "DtbExtensionInit: DTBBlob Invalid header (ptr=0x%p size=0x%x magic=0x%x totalsize=0x%x); not writing 0x%p\n",
      (VOID *)(UINTN)DtbBlob,
      (UINTN)DtbSize,
      (UINTN)Magic,
      (UINTN)TotalSize,
      (VOID *)(UINTN)STOCK_DTB_GLOBAL_ADDR
      ));
    return;
  }

  LooksKaanapali      = ContainsAsciiString (DtbBlob, TotalSize, "qcom,kaanapali");
  LooksCanoe          = ContainsAsciiString (DtbBlob, TotalSize, "qcom,canoe");
  LooksClockControllers = ContainsAsciiString (DtbBlob, TotalSize, "/soc/clock-controllers/clock-controller@");

  // No separate size global was found next to 0xC684D100 in stock
  // DtbExtension methods; only the pointer global is consumed by +0x08/+0x30.
  *(volatile UINT64 *)(UINTN)STOCK_DTB_GLOBAL_ADDR = DtbBlob;

  DEBUG ((
    EFI_D_ERROR,
    "DtbExtensionInit: DTBBlob OK ptr=0x%p size=0x%x totalsize=0x%x kaanapali=%u canoe=%u clock_controllers=%u; wrote 0x%p=0x%p\n",
    (VOID *)(UINTN)DtbBlob,
    (UINTN)DtbSize,
    (UINTN)TotalSize,
    (UINTN)LooksKaanapali,
    (UINTN)LooksCanoe,
    (UINTN)LooksClockControllers,
    (VOID *)(UINTN)STOCK_DTB_GLOBAL_ADDR,
    (VOID *)(UINTN)DtbBlob
    ));
}

STATIC
BOOLEAN
ValidateStockSchedulerInterface (
  IN EFI_PHYSICAL_ADDRESS ReservedFdAddress,
  IN EFI_PHYSICAL_ADDRESS ReservedFdLength,
  IN EFI_PHYSICAL_ADDRESS SchedulerInterfaceAddr
  )
{
  EFI_PHYSICAL_ADDRESS ReservedFdLimit;
  UINT64               Version;
  UINT64               Entry;
  UINT64               LockIntf;
  UINT64               InitLock;
  UINT32               Index;

  ReservedFdLimit = ReservedFdAddress + ReservedFdLength;
  if (SchedulerInterfaceAddr < ReservedFdAddress ||
      SchedulerInterfaceAddr > ReservedFdLimit - STOCK_KERNEL_PROTOCOL_SIZE) {
    DEBUG ((
      EFI_D_ERROR,
      "SchedIfaceInit: Invalid interface address 0x%p outside FD_Reserved [0x%p,0x%p); fallback SchedulerInterfaceAddr=0\n",
      (VOID *)(UINTN)SchedulerInterfaceAddr,
      (VOID *)(UINTN)ReservedFdAddress,
      (VOID *)(UINTN)ReservedFdLimit
      ));
    return FALSE;
  }

  Version = *(volatile UINT64 *)(UINTN)SchedulerInterfaceAddr;
  if ((Version >> 16) != 1) {
    DEBUG ((
      EFI_D_ERROR,
      "SchedIfaceInit: Invalid version 0x%x at 0x%p; fallback SchedulerInterfaceAddr=0\n",
      (UINTN)Version,
      (VOID *)(UINTN)SchedulerInterfaceAddr
      ));
    return FALSE;
  }

  for (Index = 0; Index < 11; Index++) {
    Entry = *(volatile UINT64 *)(UINTN)(SchedulerInterfaceAddr + 8 + Index * 8);
    if (Entry < ReservedFdAddress || Entry > ReservedFdLimit - 8) {
      DEBUG ((
        EFI_D_ERROR,
        "SchedIfaceInit: Invalid table ptr[%u]=0x%x outside FD_Reserved; fallback SchedulerInterfaceAddr=0\n",
        Index,
        (UINTN)Entry
        ));
      return FALSE;
    }
  }

  LockIntf = *(volatile UINT64 *)(UINTN)(SchedulerInterfaceAddr + 0x58);
  if (LockIntf < ReservedFdAddress || LockIntf > ReservedFdLimit - 0x28) {
    DEBUG ((
      EFI_D_ERROR,
      "SchedIfaceInit: Invalid LockIntf=0x%x; fallback SchedulerInterfaceAddr=0\n",
      (UINTN)LockIntf
      ));
    return FALSE;
  }

  InitLock = *(volatile UINT64 *)(UINTN)LockIntf;
  if (InitLock < ReservedFdAddress || InitLock > ReservedFdLimit - 4 ||
      ARM64_INSTRUCTION (InitLock) == 0) {
    DEBUG ((
      EFI_D_ERROR,
      "SchedIfaceInit: Invalid InitLock=0x%x; fallback SchedulerInterfaceAddr=0\n",
      (UINTN)InitLock
      ));
    return FALSE;
  }

  DEBUG ((
    EFI_D_ERROR,
    "SchedIfaceInit: OK iface=0x%p version=0x%x lock=0x%p initlock=0x%p; enabling Scheduler HOB + CreateFvList\n",
    (VOID *)(UINTN)SchedulerInterfaceAddr,
    (UINTN)Version,
    (VOID *)(UINTN)LockIntf,
    (VOID *)(UINTN)InitLock
    ));
  return TRUE;
}

VOID
GetXblHobAddresses (
  OUT EFI_PHYSICAL_ADDRESS *SchedulerInterfaceAddr,
  OUT EFI_PHYSICAL_ADDRESS *DtbExtensionAddr)
{
  EFI_MEMORY_REGION_DESCRIPTOR ReservedFd = {0};
#if XBL_DIAG_ENABLE_SCHEDULER_INTERFACE
  BOOLEAN SchedulerCandidateFound = FALSE;
  EFI_PHYSICAL_ADDRESS SchedulerCandidate;
#endif

  // Locate Reserved FD Region
  LocateMemoryRegionByName ("FD Reserved", &ReservedFd);
  LocateMemoryRegionByName ("FD_Reserved", &ReservedFd);

  // Verify Reserved FD Region
  if (ReservedFd.Address == 0 && ReservedFd.Length == 0) {
    return;
  }

#if !XBL_DIAG_ENABLE_SCHEDULER_INTERFACE
  (void)SchedulerInterfaceAddr;
  DEBUG ((
    EFI_D_ERROR,
    "SchedIfaceInit: scan disabled by XBL_DIAG_ENABLE_SCHEDULER_INTERFACE=0; SchedulerInterfaceAddr stays 0\n"
    ));
#endif

  // Go thru the Reserved FD Region
  for (EFI_PHYSICAL_ADDRESS Current = ReservedFd.Address; Current < ReservedFd.Address + ReservedFd.Length; Current += ARM64_INSTRUCTION_LENGTH) {
    // Check for Basic HOB Registration Function
    if (*(UINT64 *)Current != 0xA9017BFDD10083FF) {
      continue;
    }

    // Verify 8th Function Instruction
    if ((ARM64_INSTRUCTION (Current + ARM64_TOTAL_INSTRUCTION_LENGTH (8)) & 0xFFFFFFE0) != 0x52800100) {
      continue;
    }

    // Get DTB Extension Protocol Address
    if (*DtbExtensionAddr == 0) {
      *DtbExtensionAddr = ParseHobFunction (Current, &gEfiDtbExtensionHobGuid, ReservedFd.Address + ReservedFd.Length);
    }

#if XBL_DIAG_ENABLE_SCHEDULER_INTERFACE
    // Diagnostic v8: also resolve the stock SchedulerInterface address, then
    // validate the EFI_KERNEL_PROTOCOL table and its Lock->InitLock chain
    // before allowing BuildXblHobs to create the Scheduler HOB and FvList.
    if (!SchedulerCandidateFound) {
      SchedulerCandidate = ParseHobFunction (Current, &gEfiSchedulerInterfaceHobGuid, ReservedFd.Address + ReservedFd.Length);
      if (SchedulerCandidate != 0) {
        SchedulerCandidateFound = TRUE;
        if (ValidateStockSchedulerInterface (ReservedFd.Address, ReservedFd.Length, SchedulerCandidate)) {
          *SchedulerInterfaceAddr = SchedulerCandidate;
        }
      }
    }
#endif
  }

#if XBL_DIAG_ENABLE_SCHEDULER_INTERFACE
  if (*SchedulerInterfaceAddr == 0) {
    DEBUG ((
      EFI_D_ERROR,
      "SchedIfaceInit: %a; fallback SchedulerInterfaceAddr=0 (no Scheduler HOB / no CreateFvList)\n",
      SchedulerCandidateFound ? "candidate rejected by validation" : "gEfiSchedulerInterfaceHobGuid not found in FD_Reserved"
      ));
  }
#endif

  // Diagnostic v4: initialize the stock DtbExtension DTBBlob global only when
  // the stock vtable was found and the IMEM cookie points to a bounded, valid
  // FDT inside the stock XBL_DT window.
  if (*DtbExtensionAddr != 0) {
    InitializeStockDtbExtensionGlobal (ReservedFd.Address, ReservedFd.Length, *DtbExtensionAddr);
  } else {
    DEBUG ((
      EFI_D_ERROR,
      "DtbExtensionInit: DtbExtensionAddr not found; skip 0x%p write\n",
      (VOID *)(UINTN)STOCK_DTB_GLOBAL_ADDR
      ));
  }
}
