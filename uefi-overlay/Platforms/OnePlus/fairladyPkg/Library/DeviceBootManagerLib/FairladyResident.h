/** @file
  fairlady v43: resident loader interface shared by BDS and FairladyFastboot.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef FAIRLADY_RESIDENT_H_
#define FAIRLADY_RESIDENT_H_

#include <Uefi.h>
#include <Protocol/SimpleFileSystem.h>
#include "FairladyLive.h"

#define FAIRLADY_RESIDENT_CPU_MPIDR     0x400ULL  /* CPU4 (big core, Ziyan) */
#define FAIRLADY_RESIDENT_WINDOW_SIZE   (256ULL * 1024ULL * 1024ULL)
#define FAIRLADY_RESIDENT_BLOCK_SIZE    (2ULL * 1024ULL * 1024ULL)

//
// Must stay layout-compatible with FairladyResidentTrampolineStart:
// [0] EntryPa, [8] BootArgsPa, [16] Cpacr, [24] Sctlr.
//
typedef struct {
  UINT64  EntryPa;
  UINT64  BootArgsPa;
  UINT64  Cpacr;
  UINT64  Sctlr;
  UINT64  WindowPa;
  UINT64  WindowSize;
  UINT64  TreePa;
  UINT64  RamdiskPa;
  UINT64  TrustCachePa;
  UINT64  UsedBytes;
  UINT64  LivePa;
  UINT64  FrameBufferPa;
  UINT32  FrameBufferWidth;
  UINT32  FrameBufferHeight;
  UINT32  FrameBufferRowBytes;
  UINT32  FrameBufferDepth;
  UINT64  TrampolinePa;
  UINT64  TrampolineSize;
  UINT64  TrampolinePagePa;
  UINT64  TrampolinePageCount;
  UINT64  KernelMpidr;
  UINT64  StartInfoPa;       // physical copy of this struct passed to trampoline in x0
} FAIRLADY_RESIDENT_START_INFO;

typedef struct {
  UINT64  Base;
  UINT64  Size;
  UINT64  Width;
  UINT32  Height;
  UINT32  RowBytes;
  UINT32  Depth;
  UINT32  Reserved;
} FAIRLADY_RESIDENT_FB;

EFI_STATUS
FairladyResidentPrepare (
  IN  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs,
  IN  EFI_FILE_PROTOCOL                *Root,
  OUT FAIRLADY_RESIDENT_START_INFO     *Info,
  OUT FAIRLADY_RESIDENT_FB             *Fb
  );

VOID
FairladyResidentRun (
  IN OUT FAIRLADY_RESIDENT_START_INFO  *Info,
  IN CONST FAIRLADY_RESIDENT_FB        *Fb
  );

#endif