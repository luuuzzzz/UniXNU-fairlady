/** @file
  fairlady v11: fastboot-over-USB ("oem ramdisk") inside the BDS hook.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef FAIRLADY_FASTBOOT_H_
#define FAIRLADY_FASTBOOT_H_

VOID
FairladyFastbootStart (
  VOID
  );

BOOLEAN
FairladyFastbootWaitPayload (
  IN UINTN  TimeoutMs
  );

#endif