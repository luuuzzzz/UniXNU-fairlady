/** @file
  fairlady v43: BDS-resident XNU loader on CPU1, UEFI/fastboot observer on CPU0.

  This file mirrors the validated DarwinBoot.c boot preparation (Mach-O layout,
  ADT parsing, trusted cache validation, 4.75 GiB kernel window allocation and
  DARWIN_BOOT_ARGS construction) but never calls ExitBootServices.  CPU0 stays
  in UEFI/BDS, and the trampoline in FairladyResidentAsm.S is copied to a
  loader page and entered on CPU4 through PSCI CPU_ON.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Guid/FileInfo.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/SimpleFileSystem.h>

#include "FairladyLive.h"
#include "FairladyResident.h"
#include "FairladyFastboot.h"

#define WINDOW_SIZE   SIZE_256MB
#define BLOCK_SIZE    SIZE_2MB
#define MAX_SEGMENTS  64

typedef struct {
  UINT16  Revision;
  UINT16  Version;
  UINT32  Padding;
  UINT64  VirtualBase;
  UINT64  PhysicalBase;
  UINT64  MemorySize;
  UINT64  TopOfKernelData;
  UINT64  Video[6];
  UINT32  MachineType;
  UINT32  TreePadding;
  UINT64  DeviceTree;
  UINT32  DeviceTreeLength;
  CHAR8   CommandLine[1024];
  UINT32  FlagsPadding;
  UINT64  BootFlags;
  UINT64  MemorySizeActual;
} FAIRLADY_BOOT_ARGS;

STATIC_ASSERT (OFFSET_OF (FAIRLADY_BOOT_ARGS, Video) == 0x28, "video ABI");
STATIC_ASSERT (OFFSET_OF (FAIRLADY_BOOT_ARGS, DeviceTree) == 0x60, "DT ABI");
STATIC_ASSERT (OFFSET_OF (FAIRLADY_BOOT_ARGS, CommandLine) == 0x6c, "cmdline ABI");
STATIC_ASSERT (OFFSET_OF (FAIRLADY_BOOT_ARGS, MemorySizeActual) == 0x478, "memory ABI");
STATIC_ASSERT (sizeof (FAIRLADY_BOOT_ARGS) == 0x480, "boot_args ABI");
STATIC_ASSERT (sizeof (FAIRLADY_LIVE_MAILBOX) == 0x1000, "live mailbox page ABI");

typedef struct {
  UINT64  Address;
  UINT64  Size;
  UINT64  FileOffset;
  UINT64  FileSize;
  UINT32  Protection;
} FAIRLADY_SEGMENT;

typedef struct {
  FAIRLADY_SEGMENT  Segments[MAX_SEGMENTS];
  UINTN             Count;
  UINT64            Base;
  UINT64            End;
  UINT64            Entry;
} FAIRLADY_KERNEL;

typedef struct {
  CHAR16   KernelPath[256];
  CHAR16   InitrdPath[256];
  CHAR8    Args[1024];
  BOOLEAN  Valid;
} FAIRLADY_TOML_ENTRY;

extern UINT8   FairladyResidentTrampolineStart[];
extern UINT8   FairladyResidentTrampolineEnd[];
extern UINT64  FairladyResidentReadCpacr (VOID);
extern UINT64  FairladyResidentReadSctlr (VOID);
extern UINT64  FairladyResidentReadCntpct (VOID);
extern VOID    FairladyResidentCleanRange (UINT64 Start, UINT64 Length);
extern INT64   FairladyResidentPsciCpuOn (UINT64 TargetCpu, UINT64 EntryPa, UINT64 ContextId);
extern VOID    FairladyResidentPsciSystemReset (VOID);

STATIC UINT32
FbU32 (
  CONST VOID  *P
  )
{
  return ReadUnaligned32 ((CONST UINT32 *)P);
}

STATIC UINT64
FbU64 (
  CONST VOID  *P
  )
{
  return ReadUnaligned64 ((CONST UINT64 *)P);
}

STATIC
EFI_STATUS
ResidentReadFile (
  IN  EFI_FILE_PROTOCOL  *Root,
  IN  CONST CHAR16       *Path,
  IN  UINTN              Limit,
  OUT VOID               **Data,
  OUT UINTN              *Size
  )
{
  EFI_STATUS         Status;
  EFI_FILE_PROTOCOL  *File;
  EFI_FILE_INFO      *Info;
  UINTN              InfoSize;
  UINTN              Actual;

  *Data = NULL;
  *Size = 0;
  Status = Root->Open (Root, &File, (CHAR16 *)Path, EFI_FILE_MODE_READ, 0);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Info = NULL;
  InfoSize = 0;
  Status = File->GetInfo (File, &gEfiFileInfoGuid, &InfoSize, NULL);
  if (Status != EFI_BUFFER_TOO_SMALL) {
    goto Done;
  }

  Info = AllocatePool (InfoSize);
  if (Info == NULL) {
    Status = EFI_OUT_OF_RESOURCES;
    goto Done;
  }

  Status = File->GetInfo (File, &gEfiFileInfoGuid, &InfoSize, Info);
  if (EFI_ERROR (Status)) {
    goto Done;
  }

  if ((Info->Attribute & EFI_FILE_DIRECTORY) || (Info->FileSize == 0) || (Info->FileSize > Limit)) {
    Status = EFI_BAD_BUFFER_SIZE;
    goto Done;
  }

  *Size = (UINTN)Info->FileSize;
  *Data = AllocatePool (*Size);
  if (*Data == NULL) {
    Status = EFI_OUT_OF_RESOURCES;
    goto Done;
  }

  Actual = *Size;
  Status = File->Read (File, &Actual, *Data);
  if (!EFI_ERROR (Status) && (Actual != *Size)) {
    Status = EFI_DEVICE_ERROR;
  }

Done:
  if (Info != NULL) {
    FreePool (Info);
  }

  File->Close (File);
  if (EFI_ERROR (Status) && (*Data != NULL)) {
    FreePool (*Data);
    *Data = NULL;
  }

  return Status;
}

STATIC
BOOLEAN
ResidentParseKernel (
  CONST UINT8     *Data,
  UINTN           Size,
  FAIRLADY_KERNEL *Kernel
  )
{
  UINTN              Offset;
  UINTN              End;
  UINTN              Index;
  UINTN              Other;
  UINT32             Count;
  UINT32             Command;
  UINT32             Length;
  FAIRLADY_SEGMENT   *Segment;
  BOOLEAN            HasEntry;
  BOOLEAN            Executable;

  if ((Size < 32) || (FbU32 (Data) != 0xfeedfacf) || (FbU32 (Data + 4) != 0x100000c) ||
      (FbU32 (Data + 8) != 0) || (FbU32 (Data + 12) != 2)) {
    return FALSE;
  }

  if (FbU32 (Data + 20) > Size - 32) {
    return FALSE;
  }

  ZeroMem (Kernel, sizeof (*Kernel));
  Count = FbU32 (Data + 16);
  End = 32 + FbU32 (Data + 20);
  Offset = 32;
  HasEntry = FALSE;
  for (Index = 0; Index < Count; Index++) {
    if (End - Offset < 8) {
      return FALSE;
    }

    Command = FbU32 (Data + Offset);
    Length = FbU32 (Data + Offset + 4);
    if ((Length < 8) || (Length & 7) || (Length > End - Offset)) {
      return FALSE;
    }

    if (Command == 0x19) {
      if ((Length < 72) || (FbU32 (Data + Offset + 64) > (Length - 72) / 80) ||
          (Kernel->Count == MAX_SEGMENTS)) {
        return FALSE;
      }

      if (FbU64 (Data + Offset + 32) != 0) {
        Segment = &Kernel->Segments[Kernel->Count++];
        Segment->Address = FbU64 (Data + Offset + 24);
        Segment->Size = FbU64 (Data + Offset + 32);
        Segment->FileOffset = FbU64 (Data + Offset + 40);
        Segment->FileSize = FbU64 (Data + Offset + 48);
        Segment->Protection = FbU32 (Data + Offset + 60);
        if ((Segment->Size > WINDOW_SIZE) || (Segment->Address > MAX_UINT64 - Segment->Size) ||
            (Segment->FileSize > Segment->Size) || (Segment->FileOffset > Size) ||
            (Segment->FileSize > Size - Segment->FileOffset)) {
          return FALSE;
        }
      }
    } else if (Command == 5) {
      if (HasEntry || (Length != 288) || (FbU32 (Data + Offset + 8) != 6) ||
          (FbU32 (Data + Offset + 12) != 68)) {
        return FALSE;
      }

      Kernel->Entry = FbU64 (Data + Offset + 272);
      HasEntry = TRUE;
    }

    Offset += Length;
  }

  if ((Offset != End) || !HasEntry || (Kernel->Count == 0)) {
    return FALSE;
  }

  Kernel->Base = MAX_UINT64;
  Executable = FALSE;
  for (Index = 0; Index < Kernel->Count; Index++) {
    Segment = &Kernel->Segments[Index];
    Kernel->Base = MIN (Kernel->Base, Segment->Address);
    Kernel->End = MAX (Kernel->End, Segment->Address + Segment->Size);
    if ((Kernel->Entry >= Segment->Address) && (Kernel->Entry - Segment->Address < Segment->FileSize) &&
        ((Segment->Protection & 4) != 0)) {
      Executable = TRUE;
    }

    for (Other = 0; Other < Index; Other++) {
      if ((Segment->Address < Kernel->Segments[Other].Address + Kernel->Segments[Other].Size) &&
          (Kernel->Segments[Other].Address < Segment->Address + Segment->Size)) {
        return FALSE;
      }
    }
  }

  if (!Executable || (Kernel->Entry & 3) || (Kernel->Base & EFI_PAGE_MASK) ||
      (Kernel->Base > MAX_UINT64 - WINDOW_SIZE) ||
      (Kernel->End - Kernel->Base > WINDOW_SIZE - SIZE_2MB)) {
    return FALSE;
  }

  return TRUE;
}

STATIC
BOOLEAN
ResidentAdtNode (
  CONST UINT8 *Data,
  UINTN       Size,
  UINTN       *Offset,
  UINTN       Depth,
  UINTN       ParentPath,
  UINTN       *RamdiskOffset,
  UINTN       *TrustCacheOffset,
  UINT64      *WindowSize,
  BOOLEAN     *KeepPacked,
  UINTN       DramOffsets[2]
  )
{
  UINT32        Properties;
  UINT32        Children;
  UINT32        Length;
  UINTN         Index;
  UINTN         Path;
  UINTN         Candidate;
  UINTN         TrustCandidate;
  UINTN         MemoryCandidate;
  UINTN         DramCandidate[2];
  UINTN         Field;
  CONST UINT8   *Name;
  UINTN         NameLength;

  Name = NULL;
  NameLength = 0;
  Candidate = MAX_UINTN;
  TrustCandidate = MAX_UINTN;
  MemoryCandidate = MAX_UINTN;
  DramCandidate[0] = DramCandidate[1] = MAX_UINTN;
  if ((Depth > 64) || (Size - *Offset < 8)) {
    return FALSE;
  }

  Properties = FbU32 (Data + *Offset);
  Children = FbU32 (Data + *Offset + 4);
  *Offset += 8;
  if (Properties > (Size - *Offset) / 36) {
    return FALSE;
  }

  for (Index = 0; Index < Properties; Index++) {
    if (Size - *Offset < 36) {
      return FALSE;
    }

    if (ScanMem8 (Data + *Offset, 32, 0) == NULL) {
      return FALSE;
    }

    Length = FbU32 (Data + *Offset + 32);
    *Offset += 36;
    if (Length > Size - *Offset) {
      return FALSE;
    }

    if (AsciiStrCmp ((CONST CHAR8 *)(Data + *Offset - 36), "name") == 0) {
      if (Name != NULL) {
        return FALSE;
      }

      Name = Data + *Offset;
      NameLength = Length;
    }

    if ((AsciiStrCmp ((CONST CHAR8 *)(Data + *Offset - 36), "RAMDisk") == 0) ||
        (AsciiStrCmp ((CONST CHAR8 *)(Data + *Offset - 36), "PackedRAMDisk") == 0)) {
      if (AsciiStrCmp ((CONST CHAR8 *)(Data + *Offset - 36), "PackedRAMDisk") == 0) {
        if (*KeepPacked) {
          return FALSE;
        }

        *KeepPacked = TRUE;
      }

      if ((Candidate != MAX_UINTN) || (Length != 16)) {
        return FALSE;
      }

      Candidate = *Offset;
    }

    if (AsciiStrCmp ((CONST CHAR8 *)(Data + *Offset - 36), "TrustCache") == 0) {
      if ((TrustCandidate != MAX_UINTN) || (Length != 16)) {
        return FALSE;
      }

      TrustCandidate = *Offset;
    }

    if (AsciiStrCmp ((CONST CHAR8 *)(Data + *Offset - 36), "darwinboot-memory-size") == 0) {
      if ((MemoryCandidate != MAX_UINTN) || (Length != 8)) {
        return FALSE;
      }

      MemoryCandidate = *Offset;
    }

    for (Field = 0; Field < 2; Field++) {
      if (AsciiStrCmp ((CONST CHAR8 *)(Data + *Offset - 36), Field == 0 ? "dram-base" : "dram-size") == 0) {
        if ((DramCandidate[Field] != MAX_UINTN) || (Length != 8)) {
          return FALSE;
        }

        DramCandidate[Field] = *Offset;
      }
    }

    *Offset += Length;
    if (ALIGN_VALUE (*Offset, 4) > Size) {
      return FALSE;
    }

    *Offset = ALIGN_VALUE (*Offset, 4);
  }

  Path = 3;
  if (Depth == 0) {
    Path = 0;
  }

  if ((Depth == 1) && (ParentPath == 0) && (NameLength == 7) && (CompareMem (Name, "chosen", 7) == 0)) {
    Path = 1;
  }

  if ((Depth == 2) && (ParentPath == 1) && (NameLength == 11) && (CompareMem (Name, "memory-map", 11) == 0)) {
    Path = 2;
  }

  if ((Path == 2) && (Candidate != MAX_UINTN)) {
    if (*RamdiskOffset != MAX_UINTN) {
      return FALSE;
    }

    *RamdiskOffset = Candidate;
  }

  if ((Path == 2) && (TrustCandidate != MAX_UINTN)) {
    if (*TrustCacheOffset != MAX_UINTN) {
      return FALSE;
    }

    *TrustCacheOffset = TrustCandidate;
  }

  if (MemoryCandidate != MAX_UINTN) {
    if ((Path != 1) || (*WindowSize != 0)) {
      return FALSE;
    }

    *WindowSize = FbU64 (Data + MemoryCandidate);
    if ((*WindowSize < 0x10000000ULL) || (*WindowSize > 0x200000000ULL) || (*WindowSize & 0x1fffffULL)) {
      return FALSE;
    }
  }

  for (Field = 0; Field < 2; Field++) {
    if (DramCandidate[Field] != MAX_UINTN) {
      if ((Path != 1) || (DramOffsets[Field] != MAX_UINTN)) {
        return FALSE;
      }

      DramOffsets[Field] = DramCandidate[Field];
    }
  }

  if (Children > (Size - *Offset) / 8) {
    return FALSE;
  }

  for (Index = 0; Index < Children; Index++) {
    if (!ResidentAdtNode (Data, Size, Offset, Depth + 1, Path, RamdiskOffset, TrustCacheOffset,
                          WindowSize, KeepPacked, DramOffsets)) {
      return FALSE;
    }
  }

  return TRUE;
}

STATIC
BOOLEAN
ResidentValidTrustCaches (
  CONST UINT8  *Data,
  UINTN        Size
  )
{
  UINTN  Count;
  UINTN  Index;
  UINTN  Start;
  UINTN  End;
  UINTN  Entries;
  UINTN  Entry;

  if (Size < 8) {
    return FALSE;
  }

  Count = FbU32 (Data);
  if ((Count == 0) || (Count > 128) || (Count > (Size - 4) / 4)) {
    return FALSE;
  }

  for (Index = 0; Index < Count; Index++) {
    Start = FbU32 (Data + 4 + Index * 4);
    End = (Index + 1 < Count) ? FbU32 (Data + 8 + Index * 4) : Size;
    if ((Start < 4 + Count * 4) || (Start & 3) || (End > Size) ||
        (End < Start) || (End - Start < 24) || (FbU32 (Data + Start) != 2)) {
      return FALSE;
    }

    Entries = FbU32 (Data + Start + 20);
    if ((Entries > (End - Start - 24) / 24) || (End - Start != 24 + Entries * 24)) {
      return FALSE;
    }

    for (Entry = 0; Entry < Entries; Entry++) {
      CONST UINT8  *Hash = Data + Start + 24 + Entry * 24;
      if ((Hash[20] < 1) || (Hash[20] > 4) ||
          ((Entry != 0) && (CompareMem (Hash - 24, Hash, 20) >= 0))) {
        return FALSE;
      }
    }
  }

  return TRUE;
}

STATIC
VOID
ResidentCopyRamdisk (
  VOID        *Destination,
  CONST VOID  *Input,
  UINTN       InputSize,
  BOOLEAN     Packed
  )
{
  CONST UINT8  *Bytes = Input;
  UINT64       Count;
  UINT64       Cursor;
  UINT64       Index;
  UINT64       Offset;
  UINT64       Length;

  if (!Packed) {
    CopyMem (Destination, Input, InputSize);
    return;
  }

  Count = FbU64 (Bytes + 24);
  Cursor = 32 + Count * 16;
  for (Index = 0; Index < Count; Index++) {
    Offset = FbU64 (Bytes + 32 + Index * 16);
    Length = FbU64 (Bytes + 32 + Index * 16 + 8);
    CopyMem ((UINT8 *)Destination + Offset, Bytes + Cursor, (UINTN)Length);
    Cursor += Length;
  }
}

STATIC
BOOLEAN
ResidentRamdiskLayout (
  CONST VOID  *Input,
  UINTN       InputSize,
  UINTN       *Expanded,
  BOOLEAN     *Packed
  )
{
  CONST UINT8  *Bytes = Input;
  UINT64       Logical;
  UINT64       Count;
  UINT64       Table;
  UINT64       Cursor;
  UINT64       End;
  UINT64       Index;
  UINT64       Offset;
  UINT64       Length;

  *Expanded = InputSize;
  *Packed = FALSE;
  if ((InputSize > SIZE_256MB) || ((Input == NULL) != (InputSize == 0))) {
    return FALSE;
  }

  if ((InputSize < 8) || (CompareMem (Input, "DBRDISK1", 8) != 0)) {
    return TRUE;
  }

  if ((InputSize < 32) || (FbU32 (Bytes + 8) != 1) || (FbU32 (Bytes + 12) != EFI_PAGE_SIZE)) {
    return FALSE;
  }

  Logical = FbU64 (Bytes + 16);
  Count = FbU64 (Bytes + 24);
  if ((Logical == 0) || (Logical > (1ULL << 40)) || (Logical & (EFI_PAGE_SIZE - 1)) ||
      (Count > 65536) || (Count > (InputSize - 32) / 16)) {
    return FALSE;
  }

  Table = 32 + Count * 16;
  Cursor = Table;
  End = 0;
  for (Index = 0; Index < Count; Index++) {
    Offset = FbU64 (Bytes + 32 + Index * 16);
    Length = FbU64 (Bytes + 40 + Index * 16);
    if (!Length || ((Offset | Length) & (EFI_PAGE_SIZE - 1)) || (Offset < End) ||
        (Offset > Logical) || (Length > Logical - Offset) || (Length > InputSize - Cursor)) {
      return FALSE;
    }

    End = Offset + Length;
    Cursor += Length;
  }

  if (Cursor != InputSize) {
    return FALSE;
  }

  *Expanded = (UINTN)Logical;
  *Packed = TRUE;
  return TRUE;
}

STATIC
EFI_STATUS
ResidentVideoFromGop (
  CONST EFI_GRAPHICS_OUTPUT_PROTOCOL  *Gop,
  UINT64                              Video[6]
  )
{
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION  *Info;
  UINT64                                RowBytes;
  UINT64                                Bytes;

  ZeroMem (Video, 6 * sizeof (*Video));
  if ((Gop->Mode == NULL) || (Gop->Mode->Info == NULL) ||
      (Gop->Mode->SizeOfInfo < sizeof (*Info))) {
    return EFI_COMPROMISED_DATA;
  }

  Info = Gop->Mode->Info;
  if (Info->PixelFormat != PixelBlueGreenRedReserved8BitPerColor) {
    return EFI_UNSUPPORTED;
  }

  RowBytes = (UINT64)Info->PixelsPerScanLine * 4;
  if ((Info->HorizontalResolution == 0) || (Info->VerticalResolution == 0) ||
      (Info->PixelsPerScanLine < Info->HorizontalResolution) ||
      (Info->VerticalResolution > MAX_UINT64 / RowBytes)) {
    return EFI_COMPROMISED_DATA;
  }

  Bytes = RowBytes * Info->VerticalResolution;
  if ((Gop->Mode->FrameBufferBase == 0) || (Gop->Mode->FrameBufferBase & 3) ||
      (Gop->Mode->FrameBufferSize < Bytes) ||
      (Gop->Mode->FrameBufferBase > MAX_UINT64 - Gop->Mode->FrameBufferSize)) {
    return EFI_COMPROMISED_DATA;
  }

  Video[0] = Gop->Mode->FrameBufferBase;
  Video[1] = 1;
  Video[2] = RowBytes;
  Video[3] = Info->HorizontalResolution;
  Video[4] = Info->VerticalResolution;
  Video[5] = 32;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
ResidentReadBootVideo (
  UINT64  Video[6]
  )
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL  *Gop;
  EFI_STATUS                    Status;

  ZeroMem (Video, 6 * sizeof (*Video));
  Status = gBS->HandleProtocol (gST->ConsoleOutHandle, &gEfiGraphicsOutputProtocolGuid, (VOID **)&Gop);
  if (EFI_ERROR (Status)) {
    Status = gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop);
  }

  if (Status == EFI_NOT_FOUND) {
    return EFI_SUCCESS;
  }

  if (EFI_ERROR (Status)) {
    return Status;
  }

  return ResidentVideoFromGop (Gop, Video);
}

STATIC
EFI_STATUS
ResidentGetMap (
  EFI_MEMORY_DESCRIPTOR  **Map,
  UINTN                  *Capacity,
  UINTN                  *Size,
  UINTN                  *Key,
  UINTN                  *Stride
  )
{
  EFI_STATUS  Status;
  UINT32      Version;
  UINTN       Attempt;

  for (Attempt = 0; Attempt < 3; Attempt++) {
    *Size = *Capacity;
    Status = gBS->GetMemoryMap (Size, *Map, Key, Stride, &Version);
    if (Status != EFI_BUFFER_TOO_SMALL) {
      return Status;
    }

    if (*Map != NULL) {
      FreePool (*Map);
    }

    *Capacity = *Size + 32 * sizeof (EFI_MEMORY_DESCRIPTOR);
    *Map = AllocatePool (*Capacity);
    if (*Map == NULL) {
      return EFI_OUT_OF_RESOURCES;
    }
  }

  return EFI_OUT_OF_RESOURCES;
}

STATIC
UINT64
ResidentRunEnd (
  EFI_MEMORY_DESCRIPTOR  *Map,
  UINTN                  Size,
  UINTN                  Stride,
  UINT64                 End
  )
{
  EFI_MEMORY_DESCRIPTOR  *Descriptor;
  UINTN                  Offset;
  BOOLEAN                Extended;

  do {
    Extended = FALSE;
    for (Offset = 0; Offset + Stride <= Size; Offset += Stride) {
      Descriptor = (EFI_MEMORY_DESCRIPTOR *)((UINT8 *)Map + Offset);
      if ((Descriptor->Type == EfiConventionalMemory) && (Descriptor->PhysicalStart == End) &&
          (Descriptor->NumberOfPages != 0) &&
          (Descriptor->NumberOfPages < (MAX_UINT64 - End) / EFI_PAGE_SIZE)) {
        End += EFI_PAGES_TO_SIZE (Descriptor->NumberOfPages);
        Extended = TRUE;
      }
    }
  } while (Extended);

  return End;
}

STATIC
EFI_STATUS
ResidentAllocateWindow (
  FAIRLADY_KERNEL  *Kernel,
  UINT64           WindowSize,
  UINT64           *Address
  )
{
  EFI_MEMORY_DESCRIPTOR  *Map;
  EFI_MEMORY_DESCRIPTOR  *Descriptor;
  EFI_STATUS             Status;
  UINTN                  Capacity;
  UINTN                  Size;
  UINTN                  Key;
  UINTN                  Stride;
  UINTN                  Offset;
  UINT64                 End;
  UINT64                 Candidate;
  UINT64                 BestStart;
  UINT64                 BestBytes;
  UINT64                 RunBytes;

  *Address = 0;
  Map = NULL;
  Capacity = 0;
  BestStart = 0;
  BestBytes = 0;
  Status = ResidentGetMap (&Map, &Capacity, &Size, &Key, &Stride);
  if (EFI_ERROR (Status)) {
    if (Map != NULL) {
      FreePool (Map);
    }

    return Status;
  }

  Status = EFI_OUT_OF_RESOURCES;
  for (Offset = 0; Offset + Stride <= Size; Offset += Stride) {
    Descriptor = (EFI_MEMORY_DESCRIPTOR *)((UINT8 *)Map + Offset);
    if ((Descriptor->Type != EfiConventionalMemory) || (Descriptor->NumberOfPages == 0)) {
      continue;
    }

    End = ResidentRunEnd (Map, Size, Stride,
                          Descriptor->PhysicalStart + EFI_PAGES_TO_SIZE (Descriptor->NumberOfPages));
    RunBytes = End - Descriptor->PhysicalStart;
    if (RunBytes > BestBytes) {
      BestBytes = RunBytes;
      BestStart = Descriptor->PhysicalStart;
    }

    Candidate = ALIGN_VALUE (Descriptor->PhysicalStart, BLOCK_SIZE) + (Kernel->Base & (BLOCK_SIZE - 1));
    if ((Candidate < Descriptor->PhysicalStart) || (End < Candidate) || (End - Candidate < WindowSize)) {
      continue;
    }

    Status = gBS->AllocatePages (AllocateAddress, EfiLoaderCode, EFI_SIZE_TO_PAGES (WindowSize), &Candidate);
    if (!EFI_ERROR (Status)) {
      *Address = Candidate;
      break;
    }
  }

  if (EFI_ERROR (Status)) {
    Print (L"fairlady v43: NO WINDOW %lx BIG RUN %lx @ %lx\n", WindowSize, BestBytes, BestStart);
  }

  FreePool (Map);
  return Status;
}

STATIC
VOID
ResidentCopyUnicodeString (
  OUT CHAR16        *Dst,
  IN  UINTN         Cap,
  IN  CONST CHAR16  *Src
  )
{
  UINTN  Index;

  if (Cap == 0) {
    return;
  }

  for (Index = 0; (Index + 1 < Cap) && (Src[Index] != 0); Index++) {
    Dst[Index] = Src[Index];
  }

  Dst[Index] = 0;
}

STATIC
VOID
ResidentCopyAscii (
  OUT CHAR8        *Dst,
  IN  UINTN        Cap,
  IN  CONST CHAR8  *Src
  )
{
  UINTN  Index;

  if (Cap == 0) {
    return;
  }

  for (Index = 0; (Index + 1 < Cap) && (Src[Index] != 0); Index++) {
    Dst[Index] = Src[Index];
  }

  Dst[Index] = 0;
}

STATIC
BOOLEAN
ResidentAppendPath (
  OUT CHAR16        *Out,
  IN  UINTN         Cap,
  IN  CONST CHAR16  *Rel
  )
{
  CONST CHAR16  *Prefix = L"\\EFI\\UniXNU\\";
  UINTN         Index;
  CHAR16        Ch;

  Index = 0;
  while (Prefix[Index] != 0) {
    if (Index + 1 >= Cap) {
      return FALSE;
    }

    Out[Index] = Prefix[Index];
    Index++;
  }

  while (*Rel != 0) {
    Ch = *Rel++;
    if (Ch == L'/') {
      Ch = L'\\';
    }

    if (Index + 1 >= Cap) {
      return FALSE;
    }

    Out[Index++] = Ch;
  }

  Out[Index] = 0;
  return TRUE;
}

STATIC
VOID
ResidentFinishEntry (
  IN  CONST CHAR8        *Type,
  IN  CONST CHAR8        *Path,
  IN  CONST CHAR8        *Initrd,
  IN  CONST CHAR8        *Args,
  IN  BOOLEAN            HasType,
  IN  BOOLEAN            HasPath,
  OUT FAIRLADY_TOML_ENTRY *Entry
  )
{
  UINTN  Index;
  CHAR16 KernelRel[256];

  if (Entry->Valid || !HasType || !HasPath || (AsciiStrCmp (Type, "xnu") != 0)) {
    return;
  }

  for (Index = 0; (Index + 1 < sizeof (KernelRel) / sizeof (KernelRel[0])) && (Path[Index] != 0); Index++) {
    KernelRel[Index] = (CHAR16)(UINT8)Path[Index];
  }

  KernelRel[Index] = 0;
  if (!ResidentAppendPath (Entry->KernelPath, sizeof (Entry->KernelPath) / sizeof (Entry->KernelPath[0]), KernelRel)) {
    return;
  }

  Entry->InitrdPath[0] = 0;
  if (Initrd[0] != 0) {
    for (Index = 0; (Index + 1 < sizeof (KernelRel) / sizeof (KernelRel[0])) && (Initrd[Index] != 0); Index++) {
      KernelRel[Index] = (CHAR16)(UINT8)Initrd[Index];
    }

    KernelRel[Index] = 0;
    if (!ResidentAppendPath (Entry->InitrdPath, sizeof (Entry->InitrdPath) / sizeof (Entry->InitrdPath[0]), KernelRel)) {
      return;
    }
  }

  for (Index = 0; (Index + 1 < sizeof (Entry->Args)) && (Args[Index] != 0); Index++) {
    Entry->Args[Index] = Args[Index];
  }

  Entry->Args[Index] = 0;
  Entry->Valid = TRUE;
}

STATIC
BOOLEAN
ResidentParseUnixnuToml (
  IN  CONST UINT8        *Data,
  IN  UINTN              Size,
  OUT FAIRLADY_TOML_ENTRY *Entry
  )
{
  CHAR8  *Text;
  CHAR8  *P;
  CHAR8  *Line;
  CHAR8  *Q;
  CHAR8  *Eq;
  CHAR8  *Key;
  CHAR8  *Val;
  CHAR8  *W;
  UINTN  Len;
  BOOLEAN  InEntry;
  BOOLEAN  HasType;
  BOOLEAN  HasPath;
  BOOLEAN  HasInitrd;
  BOOLEAN  HasArgs;
  CHAR8  Type[32];
  CHAR8  Path[256];
  CHAR8  Initrd[256];
  CHAR8  Args[1024];

  ZeroMem (Entry, sizeof (*Entry));
  ZeroMem (Type, sizeof (Type));
  ZeroMem (Path, sizeof (Path));
  ZeroMem (Initrd, sizeof (Initrd));
  ZeroMem (Args, sizeof (Args));
  InEntry = FALSE;
  HasType = FALSE;
  HasPath = FALSE;
  HasInitrd = FALSE;
  HasArgs = FALSE;

  Text = AllocatePool (Size + 1);
  if (Text == NULL) {
    return FALSE;
  }

  CopyMem (Text, Data, Size);
  Text[Size] = 0;
  P = Text;
  while (*P != 0) {
    Line = P;
    while ((*P != 0) && (*P != '\n')) {
      P++;
    }

    if (*P == '\n') {
      *P++ = 0;
    }

    Len = AsciiStrLen (Line);
    if ((Len > 0) && (Line[Len - 1] == '\r')) {
      Line[--Len] = 0;
    }

    Q = Line;
    while ((*Q == ' ') || (*Q == '\t')) {
      Q++;
    }

    if ((*Q == 0) || (*Q == '#')) {
      continue;
    }

    if (*Q == '[') {
      if (AsciiStrnCmp (Q, "[[entry]]", 9) == 0) {
        ResidentFinishEntry (Type, Path, Initrd, Args, HasType, HasPath, Entry);
        if (Entry->Valid) {
          break;
        }

        InEntry = TRUE;
        HasType = HasPath = HasInitrd = HasArgs = FALSE;
        Type[0] = Path[0] = Initrd[0] = Args[0] = 0;
      } else {
        ResidentFinishEntry (Type, Path, Initrd, Args, HasType, HasPath, Entry);
        if (Entry->Valid) {
          break;
        }

        InEntry = FALSE;
      }

      continue;
    }

    if (!InEntry) {
      continue;
    }

    Eq = Q;
    while ((*Eq != 0) && (*Eq != '=')) {
      Eq++;
    }

    if (*Eq != '=') {
      continue;
    }

    *Eq++ = 0;
    Key = Q;
    Len = AsciiStrLen (Key);
    while ((Len > 0) && ((Key[Len - 1] == ' ') || (Key[Len - 1] == '\t'))) {
      Key[--Len] = 0;
    }

    while ((*Eq == ' ') || (*Eq == '\t')) {
      Eq++;
    }

    if (*Eq != '"') {
      continue;
    }

    Val = ++Eq;
    W = Val;
    while ((*Eq != 0) && (*Eq != '"')) {
      if ((*Eq == '\\') && (Eq[1] != 0)) {
        Eq++;
      }

      *W++ = *Eq++;
    }

    if (*Eq != '"') {
      continue;
    }

    *W = 0;
    if (AsciiStrCmp (Key, "type") == 0) {
      ResidentCopyAscii (Type, sizeof (Type), Val);
      HasType = TRUE;
    } else if (AsciiStrCmp (Key, "path") == 0) {
      ResidentCopyAscii (Path, sizeof (Path), Val);
      HasPath = TRUE;
    } else if (AsciiStrCmp (Key, "initrd") == 0) {
      ResidentCopyAscii (Initrd, sizeof (Initrd), Val);
      HasInitrd = TRUE;
    } else if (AsciiStrCmp (Key, "args") == 0) {
      ResidentCopyAscii (Args, sizeof (Args), Val);
      HasArgs = TRUE;
    }
  }

  if (!Entry->Valid) {
    ResidentFinishEntry (Type, Path, Initrd, Args, HasType, HasPath, Entry);
  }

  FreePool (Text);
  (VOID)HasArgs;
  (VOID)HasInitrd;
  return Entry->Valid;
}

STATIC
EFI_STATUS
ResidentReadToml (
  IN  EFI_FILE_PROTOCOL   *Root,
  OUT FAIRLADY_TOML_ENTRY *Entry
  )
{
  EFI_STATUS  Status;
  VOID        *Data;
  UINTN       Size;

  Status = ResidentReadFile (Root, L"\\EFI\\UniXNU\\unixnu.toml", SIZE_64KB, &Data, &Size);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  if (!ResidentParseUnixnuToml (Data, Size, Entry)) {
    Status = EFI_COMPROMISED_DATA;
  }

  FreePool (Data);
  return Status;
}

EFI_STATUS
FairladyResidentPrepare (
  IN  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs,
  IN  EFI_FILE_PROTOCOL                *Root,
  OUT FAIRLADY_RESIDENT_START_INFO     *Info,
  OUT FAIRLADY_RESIDENT_FB             *Fb
  )
{
  EFI_STATUS             Status;
  FAIRLADY_TOML_ENTRY    Entry;
  VOID                   *Image;
  VOID                   *Tree;
  VOID                   *TrustCaches;
  VOID                   *Ramdisk;
  UINTN                  ImageSize;
  UINTN                  TreeSize;
  UINTN                  TrustCacheSize;
  UINTN                  RamdiskSize;
  UINTN                  RamdiskExpanded;
  UINTN                  RamdiskBytes;
  UINTN                  RamdiskOffset;
  UINTN                  TrustCacheOffset;
  UINTN                  DramOffsets[2];
  UINTN                  Index;
  UINTN                  Offset;
  BOOLEAN                RamdiskPacked;
  BOOLEAN                KeepPacked;
  FAIRLADY_KERNEL        Kernel;
  UINT64                 Address;
  UINT64                 ArgsAddress;
  UINT64                 TreeAddress;
  UINT64                 RamdiskAddress;
  UINT64                 TrustCacheAddress;
  UINT64                 Used;
  UINT64                 WindowSize;
  UINT64                 Video[6];
  FAIRLADY_BOOT_ARGS     *Args;
  CHAR16                 TreePath[272];
  CHAR16                 TrustPath[272];
  CHAR8                  CommandLine[1024];
  UINTN                  CmdLen;
  EFI_PHYSICAL_ADDRESS   LivePage;
  EFI_PHYSICAL_ADDRESS   TrampPage;
  EFI_PHYSICAL_ADDRESS   StartInfoPage;
  UINT64                 TrampSize;
  FAIRLADY_LIVE_MAILBOX  *Live;

  if ((Fs == NULL) || (Root == NULL) || (Info == NULL) || (Fb == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  (VOID)Fs;
  ZeroMem (Info, sizeof (*Info));
  ZeroMem (Fb, sizeof (*Fb));
  ZeroMem (&Entry, sizeof (Entry));
  Image = Tree = TrustCaches = Ramdisk = NULL;
  ImageSize = TreeSize = TrustCacheSize = RamdiskSize = 0;

  Status = ResidentReadToml (Root, &Entry);
  if (EFI_ERROR (Status)) {
    Print (L"fairlady v43: unixnu.toml parse failed %r\n", Status);
    return Status;
  }

  if (Entry.InitrdPath[0] == 0) {
    Print (L"fairlady v43: unixnu.toml xnu entry has no initrd\n");
    return EFI_NOT_FOUND;
  }

  Status = ResidentReadFile (Root, Entry.KernelPath, WINDOW_SIZE, &Image, &ImageSize);
  if (EFI_ERROR (Status)) {
    Print (L"fairlady v43: kernel read failed %r\n", Status);
    goto Fail;
  }

  if (!ResidentParseKernel (Image, ImageSize, &Kernel)) {
    Status = EFI_LOAD_ERROR;
    Print (L"fairlady v43: kernel Mach-O rejected\n");
    goto Fail;
  }

  ResidentCopyUnicodeString (TreePath, sizeof (TreePath) / sizeof (TreePath[0]), Entry.KernelPath);
  StrCatS (TreePath, sizeof (TreePath) / sizeof (TreePath[0]), L".adt");
  Status = ResidentReadFile (Root, TreePath, SIZE_16MB, &Tree, &TreeSize);
  if (EFI_ERROR (Status)) {
    Print (L"fairlady v43: ADT read failed %r\n", Status);
    goto Fail;
  }

  Offset = 0;
  RamdiskOffset = MAX_UINTN;
  TrustCacheOffset = MAX_UINTN;
  DramOffsets[0] = DramOffsets[1] = MAX_UINTN;
  WindowSize = 0;
  KeepPacked = FALSE;
  if (!ResidentAdtNode (Tree, TreeSize, &Offset, 0, 3, &RamdiskOffset, &TrustCacheOffset,
                        &WindowSize, &KeepPacked, DramOffsets) || (Offset != TreeSize)) {
    Status = EFI_COMPROMISED_DATA;
    Print (L"fairlady v43: ADT parse failed\n");
    goto Fail;
  }

  if ((DramOffsets[0] == MAX_UINTN) != (DramOffsets[1] == MAX_UINTN)) {
    Status = EFI_COMPROMISED_DATA;
    goto Fail;
  }

  if ((DramOffsets[0] != MAX_UINTN) &&
      ((FbU64 ((UINT8 *)Tree + DramOffsets[0]) == 0) != (FbU64 ((UINT8 *)Tree + DramOffsets[1]) == 0))) {
    Status = EFI_COMPROMISED_DATA;
    goto Fail;
  }

  if (WindowSize == 0) {
    WindowSize = WINDOW_SIZE;
  }

  if (Kernel.Base > MAX_UINT64 - WindowSize) {
    Status = EFI_LOAD_ERROR;
    goto Fail;
  }

  if ((RamdiskOffset == MAX_UINTN) ||
      (FbU64 ((UINT8 *)Tree + RamdiskOffset) != 0) ||
      (FbU64 ((UINT8 *)Tree + RamdiskOffset + 8) != 0)) {
    Status = EFI_COMPROMISED_DATA;
    Print (L"fairlady v43: ADT ramdisk slots invalid\n");
    goto Fail;
  }

  Status = ResidentReadFile (Root, Entry.InitrdPath, SIZE_256MB, &Ramdisk, &RamdiskSize);
  if (EFI_ERROR (Status)) {
    Print (L"fairlady v43: initrd read failed %r\n", Status);
    goto Fail;
  }

  if (!ResidentRamdiskLayout (Ramdisk, RamdiskSize, &RamdiskExpanded, &RamdiskPacked)) {
    Status = EFI_BAD_BUFFER_SIZE;
    Print (L"fairlady v43: initrd format rejected\n");
    goto Fail;
  }

  if (KeepPacked && !RamdiskPacked) {
    Status = EFI_COMPROMISED_DATA;
    goto Fail;
  }

  ResidentCopyUnicodeString (TrustPath, sizeof (TrustPath) / sizeof (TrustPath[0]), Entry.KernelPath);
  StrCatS (TrustPath, sizeof (TrustPath) / sizeof (TrustPath[0]), L".trustcache");
  Status = ResidentReadFile (Root, TrustPath, SIZE_16MB, &TrustCaches, &TrustCacheSize);
  if (Status == EFI_NOT_FOUND) {
    TrustCaches = NULL;
    TrustCacheSize = 0;
    Status = EFI_SUCCESS;
  }

  if (EFI_ERROR (Status)) {
    Print (L"fairlady v43: trustcache read failed %r\n", Status);
    goto Fail;
  }

  if (TrustCaches != NULL) {
    if ((TrustCacheOffset == MAX_UINTN) ||
        (FbU64 ((UINT8 *)Tree + TrustCacheOffset) != 0) ||
        (FbU64 ((UINT8 *)Tree + TrustCacheOffset + 8) != 0) ||
        !ResidentValidTrustCaches (TrustCaches, TrustCacheSize)) {
      Status = EFI_COMPROMISED_DATA;
      Print (L"fairlady v43: trustcache rejected\n");
      goto Fail;
    }
  } else if (TrustCacheOffset != MAX_UINTN) {
    Status = EFI_COMPROMISED_DATA;
    goto Fail;
  }

  Status = ResidentReadBootVideo (Video);
  if (EFI_ERROR (Status)) {
    Print (L"fairlady v43: GOP video read failed %r\n", Status);
    goto Fail;
  }

  Status = ResidentAllocateWindow (&Kernel, WindowSize, &Address);
  if (EFI_ERROR (Status)) {
    goto Fail;
  }

  ArgsAddress = ALIGN_VALUE (Address + Kernel.End - Kernel.Base, SIZE_16KB);
  TreeAddress = ArgsAddress + EFI_PAGE_SIZE;
  RamdiskAddress = ALIGN_VALUE (TreeAddress + TreeSize, EFI_PAGE_SIZE);
  RamdiskBytes = ALIGN_VALUE (KeepPacked ? RamdiskSize : RamdiskExpanded, EFI_PAGE_SIZE);
  TrustCacheAddress = RamdiskAddress + RamdiskBytes;
  TrampSize = (UINTN)(FairladyResidentTrampolineEnd - FairladyResidentTrampolineStart);
  if ((TrampSize == 0) || (TrampSize > EFI_PAGE_SIZE)) {
    Status = EFI_LOAD_ERROR;
    Print (L"fairlady v43: trampoline size invalid %lx\n", (UINT64)TrampSize);
    goto Fail;
  }

  //
  // v43: keep the observer mailbox and trampoline inside the owned kernel
  // window, directly after the trust-cache and below TopOfKernelData.  XNU's
  // pmap only allocates from avail_start (TopOfKernelData) upward, so pages
  // in [Address, TopOfKernelData) are never handed out or overwritten, and a
  // separate AllocateAnyPages page cannot accidentally land in the region
  // XNU believes it owns.
  //
  LivePage = ALIGN_VALUE (TrustCacheAddress + TrustCacheSize, EFI_PAGE_SIZE);
  TrampPage = LivePage + EFI_PAGE_SIZE;
  StartInfoPage = TrampPage + EFI_PAGE_SIZE * 2;
  Used = ALIGN_VALUE ((UINT64)StartInfoPage + EFI_PAGE_SIZE, SIZE_16KB) - Address;
  if (Used > WindowSize - BLOCK_SIZE) {
    Status = EFI_BAD_BUFFER_SIZE;
    Print (L"fairlady v43: payload exceeds window used=%lx\n", Used);
    goto Fail;
  }

  Live = (FAIRLADY_LIVE_MAILBOX *)(UINTN)LivePage;
  ZeroMem ((VOID *)(UINTN)Address, (UINTN)Used);
  CopyMem ((VOID *)(UINTN)TrampPage, FairladyResidentTrampolineStart, TrampSize);
  for (Index = 0; Index < Kernel.Count; Index++) {
    CopyMem ((VOID *)(UINTN)(Address + Kernel.Segments[Index].Address - Kernel.Base),
             (UINT8 *)Image + Kernel.Segments[Index].FileOffset,
             (UINTN)Kernel.Segments[Index].FileSize);
  }

  Args = (FAIRLADY_BOOT_ARGS *)(UINTN)ArgsAddress;
  Args->Revision = 2;
  Args->Version = 2;
  Args->VirtualBase = Kernel.Base;
  Args->PhysicalBase = Address;
  Args->MemorySize = WindowSize;
  Args->MemorySizeActual = WindowSize;
  Args->TopOfKernelData = Address + Used;
  CopyMem (Args->Video, Video, sizeof (Video));
  Args->DeviceTree = Kernel.Base + TreeAddress - Address;
  Args->DeviceTreeLength = (UINT32)TreeSize;

  CmdLen = AsciiStrLen (Entry.Args);
  if (CmdLen >= sizeof (CommandLine) - 1) {
    Status = EFI_BAD_BUFFER_SIZE;
    goto Fail;
  }

  ZeroMem (CommandLine, sizeof (CommandLine));
  CopyMem (CommandLine, Entry.Args, CmdLen);
  CmdLen += AsciiSPrint (CommandLine + CmdLen, sizeof (CommandLine) - CmdLen,
                         " fairlady-live=0x%lx", (UINT64)LivePage);
  if (CmdLen >= sizeof (CommandLine)) {
    Status = EFI_BAD_BUFFER_SIZE;
    goto Fail;
  }

  CopyMem (Args->CommandLine, CommandLine, sizeof (CommandLine));
  CopyMem ((VOID *)(UINTN)TreeAddress, Tree, TreeSize);
  if ((DramOffsets[0] != MAX_UINTN) && (FbU64 ((UINT8 *)Tree + DramOffsets[0]) == 0)) {
    WriteUnaligned64 ((UINT64 *)(UINTN)(TreeAddress + DramOffsets[0]), Address);
    WriteUnaligned64 ((UINT64 *)(UINTN)(TreeAddress + DramOffsets[1]), WindowSize);
  }

  if (KeepPacked) {
    CopyMem ((VOID *)(UINTN)RamdiskAddress, Ramdisk, RamdiskSize);
  } else {
    ZeroMem ((VOID *)(UINTN)RamdiskAddress, RamdiskBytes);
    ResidentCopyRamdisk ((VOID *)(UINTN)RamdiskAddress, Ramdisk, RamdiskSize, RamdiskPacked);
  }

  WriteUnaligned64 ((UINT64 *)(UINTN)(TreeAddress + RamdiskOffset), RamdiskAddress);
  WriteUnaligned64 ((UINT64 *)(UINTN)(TreeAddress + RamdiskOffset + 8),
                    KeepPacked ? RamdiskSize : RamdiskBytes);

  if (TrustCaches != NULL) {
    CopyMem ((VOID *)(UINTN)TrustCacheAddress, TrustCaches, TrustCacheSize);
    WriteUnaligned64 ((UINT64 *)(UINTN)(TreeAddress + TrustCacheOffset), TrustCacheAddress);
    WriteUnaligned64 ((UINT64 *)(UINTN)(TreeAddress + TrustCacheOffset + 8), TrustCacheSize);
  }

  Live->magic = FAIRLADY_LIVE_MAGIC;
  Live->version = FAIRLADY_LIVE_VERSION;
  Live->size = (UINT16)sizeof (*Live);
  Live->owner = FAIRLADY_LIVE_OWNER_LOADER;
  Live->boot_args_pa = ArgsAddress;
  Live->kernel_pa = Address;
  Live->live_pa = (UINT64)LivePage;
  Live->screen_ready = 1;
  Live->fb_width = (UINT32)Video[3];
  Live->fb_height = (UINT32)Video[4];
  Live->fb_rowbytes = (UINT32)Video[2];
  Live->stage_epoch = FairladyResidentReadCntpct ();
  Live->time_cntpct = Live->stage_epoch;
  Live->last_fault_kind = 0xFFFFFFFFU;
  Live->last_fault_result = 0xFFFFFFFFFFFFFFFFULL;

  Info->EntryPa = Address + Kernel.Entry - Kernel.Base;
  Info->BootArgsPa = ArgsAddress;
  Info->Cpacr = FairladyResidentReadCpacr ();
  Info->Sctlr = FairladyResidentReadSctlr ();
  Info->WindowPa = Address;
  Info->WindowSize = WindowSize;
  Info->TreePa = TreeAddress;
  Info->RamdiskPa = RamdiskAddress;
  Info->TrustCachePa = TrustCacheAddress;
  Info->UsedBytes = Used;
  Info->LivePa = (UINT64)LivePage;
  Info->FrameBufferPa = Video[0];
  Info->FrameBufferWidth = (UINT32)Video[3];
  Info->FrameBufferHeight = (UINT32)Video[4];
  Info->FrameBufferRowBytes = (UINT32)Video[2];
  Info->FrameBufferDepth = (UINT32)Video[5];
  Info->TrampolinePa = (UINT64)TrampPage;
  Info->TrampolineSize = TrampSize;
  Info->TrampolinePagePa = (UINT64)TrampPage;
  Info->TrampolinePageCount = 2;
  Info->KernelMpidr = FAIRLADY_RESIDENT_CPU_MPIDR;
  Info->StartInfoPa = (UINT64)StartInfoPage;
  ZeroMem ((VOID *)(UINTN)StartInfoPage, EFI_PAGE_SIZE);
  CopyMem ((VOID *)(UINTN)StartInfoPage, Info, sizeof (*Info));

  Fb->Base = Video[0];
  Fb->Size = Video[2] * Video[4];
  Fb->Width = Video[3];
  Fb->Height = (UINT32)Video[4];
  Fb->RowBytes = (UINT32)Video[2];
  Fb->Depth = (UINT32)Video[5];
  Fb->Reserved = 0;

  FairladyResidentCleanRange ((UINT64)Address, Used);
  FairladyResidentCleanRange ((UINT64)LivePage, EFI_PAGE_SIZE);
  FairladyResidentCleanRange ((UINT64)TrampPage, EFI_PAGE_SIZE * 2);
  FairladyResidentCleanRange ((UINT64)StartInfoPage, EFI_PAGE_SIZE);

  Print (L"fairlady v43: resident prepared entry=0x%lx args=0x%lx window=0x%lx used=0x%lx live=0x%lx cpu=0x%lx\n",
         Info->EntryPa, Info->BootArgsPa, Info->WindowSize, Info->UsedBytes, Info->LivePa, Info->KernelMpidr);
  Print (L"fairlady v43: kernel va=0x%lx pa=0x%lx video=0x%lx %lux%lu row=%lu\n",
         Kernel.Base, Address, Video[0], Video[3], Video[4], Video[2]);
  Print (L"fairlady v43: command line: %a\n", CommandLine);

  Status = EFI_SUCCESS;
  goto Done;

Fail:
  if (Image != NULL) {
    FreePool (Image);
  }

Done:
  if (Tree != NULL) {
    FreePool (Tree);
  }

  if (TrustCaches != NULL) {
    FreePool (TrustCaches);
  }

  if (Ramdisk != NULL) {
    FreePool (Ramdisk);
  }

  return Status;
}

VOID
FairladyResidentRun (
  IN OUT FAIRLADY_RESIDENT_START_INFO  *Info,
  IN CONST FAIRLADY_RESIDENT_FB        *Fb
  )
{
  INT64  PsciStatus;

  if ((Info == NULL) || (Fb == NULL)) {
    CpuDeadLoop ();
  }

  FairladyFastbootSetResident (
    (FAIRLADY_LIVE_MAILBOX *)(UINTN)Info->LivePa,
    Fb->Base,
    (UINT32)Fb->Width,
    Fb->Height,
    Fb->RowBytes
    );

  FairladyResidentCleanRange (Info->TrampolinePa, Info->TrampolineSize);
  FairladyResidentCleanRange (Info->LivePa, EFI_PAGE_SIZE);
  FairladyResidentCleanRange (Info->StartInfoPa, EFI_PAGE_SIZE);
  __asm__ volatile ("dsb sy" ::: "memory");
  __asm__ volatile ("isb" ::: "memory");

  Print (L"fairlady v43: PSCI CPU_ON 0x%lx entry=0x%lx info=0x%lx args=0x%lx; CPU0 enters resident observer\n",
         Info->KernelMpidr, Info->TrampolinePa, Info->StartInfoPa, Info->BootArgsPa);
  PsciStatus = FairladyResidentPsciCpuOn (Info->KernelMpidr, Info->TrampolinePa, Info->StartInfoPa);
  if (PsciStatus != 0) {
    Print (L"fairlady v43: PSCI CPU_ON returned %ld; staying observer\n", PsciStatus);
  }

  FairladyFastbootResidentLoop ();
}