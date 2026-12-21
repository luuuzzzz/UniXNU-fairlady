/** @file
  fairlady v11/v43: fastboot-over-USB inside the BDS hook.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef FAIRLADY_FASTBOOT_H_
#define FAIRLADY_FASTBOOT_H_

#include <Uefi.h>
#include "FairladyLive.h"

VOID
FairladyFastbootStart (
  VOID
  );

BOOLEAN
FairladyFastbootWaitPayload (
  IN UINTN  TimeoutMs
  );

VOID
FairladyFastbootSetResident (
  IN FAIRLADY_LIVE_MAILBOX  *Live,
  IN UINT64                 FbBase,
  IN UINT32                 FbWidth,
  IN UINT32                 FbHeight,
  IN UINT32                 FbRowBytes
  );

VOID
FairladyFastbootResidentLoop (
  VOID
  );

#endif