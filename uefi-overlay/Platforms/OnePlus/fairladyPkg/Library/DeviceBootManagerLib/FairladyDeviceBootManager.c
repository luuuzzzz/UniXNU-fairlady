/** @file
  fairlady v11 DeviceBootManagerLib: the board's BDS hook.

  Replaces QcomPkg/Library/PlatformBootManagerLib (which only signalled the SD
  card init event) with the same behaviour plus the "oem ramdisk" payload
  route from UniXNU-piano (pianoPkg/Library/DeviceBootManagerLib):

    DeviceBootManagerAfterConsole
      -> FairladyFastbootStart        fastboot-over-USB on UsbDeviceDxe
      -> FairladyFastbootWaitPayload  180 s window; pumps FbPoll by hand
      -> FairladyStartUniXNU          \EFI\UniXNU\UniXNU.efi from the published volume

  The payload volume is the fastboot staged buffer, published as a read-only
  BlockIo device by the "oem ramdisk" command (FairladyFastboot.c). Nothing
  here scans physical memory, writes storage or changes the vendor PE32 files.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Library/DebugLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/DeviceBootManagerLib.h>
#include <Library/RfsProtectionLib.h>
#include <Protocol/EFIScm.h>
#include <Protocol/SimpleFileSystem.h>
#include <Guid/FileInfo.h>

#include "FairladyFastboot.h"
#include "FairladyResident.h"

// How long the BDS hook waits for "fastboot stage" + "fastboot oem ramdisk".
// 180 s, same as Piano: a shorter window loses the race against the host
// noticing the firmware's re-enumerated fastboot device.
#define FAIRLADY_PAYLOAD_WAIT_MS  180000

STATIC CONST CHAR16  mConfigPath[] = L"\\EFI\\UniXNU\\unixnu.toml";
STATIC CONST CHAR16  mLoaderPath[] = L"\\EFI\\UniXNU\\UniXNU.efi";

STATIC
VOID
DummyNotify (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  return;
}

STATIC
EFI_STATUS
ReadWholeFile (
  IN  EFI_FILE_PROTOCOL  *Root,
  IN  CONST CHAR16       *Path,
  OUT VOID               **Buffer,
  OUT UINTN              *Size
  )
{
  EFI_STATUS         Status;
  EFI_FILE_PROTOCOL  *File;
  EFI_FILE_INFO      *Info;
  UINTN              InfoSize;
  UINTN              ReadSize;

  *Buffer = NULL;
  *Size   = 0;

  Status = Root->Open (Root, &File, (CHAR16 *)Path, EFI_FILE_MODE_READ, 0);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  InfoSize = 0;
  Status   = File->GetInfo (File, &gEfiFileInfoGuid, &InfoSize, NULL);
  if (Status != EFI_BUFFER_TOO_SMALL) {
    File->Close (File);
    return EFI_DEVICE_ERROR;
  }

  Info = AllocatePool (InfoSize);
  if (Info == NULL) {
    File->Close (File);
    return EFI_OUT_OF_RESOURCES;
  }

  Status = File->GetInfo (File, &gEfiFileInfoGuid, &InfoSize, Info);
  if (EFI_ERROR (Status) || (Info->FileSize == 0) || (Info->FileSize > 64 * 1024 * 1024)) {
    FreePool (Info);
    File->Close (File);
    return EFI_DEVICE_ERROR;
  }

  *Size   = (UINTN)Info->FileSize;
  *Buffer = AllocatePool (*Size);
  FreePool (Info);
  if (*Buffer == NULL) {
    File->Close (File);
    return EFI_OUT_OF_RESOURCES;
  }

  ReadSize = *Size;
  Status   = File->Read (File, &ReadSize, *Buffer);
  File->Close (File);
  if (EFI_ERROR (Status) || (ReadSize != *Size)) {
    FreePool (*Buffer);
    *Buffer = NULL;
    return EFI_DEVICE_ERROR;
  }

  return EFI_SUCCESS;
}

// Find the SimpleFileSystem volume that carries \EFI\UniXNU\unixnu.toml.
// With the oem-ramdisk route that is the fastboot staged payload published by
// PublishVolume (); no other volume in this firmware holds the file.
STATIC
EFI_STATUS
FindConfigVolume (
  OUT EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  **Fs,
  OUT EFI_FILE_PROTOCOL                **Root
  )
{
  EFI_STATUS                       Status;
  EFI_HANDLE                       *Handles;
  UINTN                            Count;
  UINTN                            Index;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Volume;
  EFI_FILE_PROTOCOL                *VolumeRoot;
  EFI_FILE_PROTOCOL                *Probe;

  *Fs   = NULL;
  *Root = NULL;

  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid, NULL, &Count, &Handles);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = EFI_NOT_FOUND;
  for (Index = 0; Index < Count; Index++) {
    if (EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Volume))) {
      continue;
    }

    if (EFI_ERROR (Volume->OpenVolume (Volume, &VolumeRoot))) {
      continue;
    }

    if (!EFI_ERROR (VolumeRoot->Open (VolumeRoot, &Probe, (CHAR16 *)mConfigPath, EFI_FILE_MODE_READ, 0))) {
      Probe->Close (Probe);
      *Fs   = Volume;
      *Root = VolumeRoot;
      Print (L"fairlady: %s on volume %u\n", mConfigPath, (UINT32)Index);
      Status = EFI_SUCCESS;
      break;
    }

    VolumeRoot->Close (VolumeRoot);
  }

  FreePool (Handles);
  return Status;
}

// Load and start \EFI\UniXNU\UniXNU.efi from the volume that carries the
// payload config. The menu then reads unixnu.toml and its entries from the
// same volume (the staged payload image).
VOID
FairladyStartUniXNU (
  VOID
  )
{
  EFI_STATUS                       Status;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs;
  EFI_FILE_PROTOCOL                *Root;
  VOID                             *Loader;
  UINTN                            LoaderSize;
  EFI_HANDLE                       ImageHandle;
  UINTN                            Try;

  //
  // DiskIoDxe -> PartitionDxe -> Fat bind asynchronously after
  // ConnectController in PublishVolume; give the SimpleFileSystem a moment.
  //
  Status = EFI_NOT_FOUND;
  for (Try = 0; Try < 20; Try++) {
    Status = FindConfigVolume (&Fs, &Root);
    if (!EFI_ERROR (Status)) {
      break;
    }

    gBS->Stall (100000);
  }

  if (EFI_ERROR (Status)) {
    Print (L"fairlady: no volume carries %s (%r)\n", mConfigPath, Status);
    return;
  }

  Status = ReadWholeFile (Root, mLoaderPath, &Loader, &LoaderSize);
  Root->Close (Root);
  if (EFI_ERROR (Status)) {
    Print (L"fairlady: %s read failed (%r)\n", mLoaderPath, Status);
    return;
  }

  Print (L"fairlady: loading %s (%u bytes)\n", mLoaderPath, (UINT32)LoaderSize);
  Status = gBS->LoadImage (FALSE, gImageHandle, NULL, Loader, LoaderSize, &ImageHandle);
  if (EFI_ERROR (Status)) {
    Print (L"fairlady: LoadImage %r\n", Status);
    FreePool (Loader);
    return;
  }

  Status = gBS->StartImage (ImageHandle, NULL, NULL);
  Print (L"fairlady: UniXNU returned %r\n", Status);
  FreePool (Loader);
}

EFI_HANDLE
EFIAPI
DeviceBootManagerBeforeConsole (
  OUT EFI_DEVICE_PATH_PROTOCOL   **DevicePath,
  OUT BDS_CONSOLE_CONNECT_ENTRY  **PlatformConsoles
  )
{
  return NULL;
}

EFI_DEVICE_PATH_PROTOCOL **
EFIAPI
DeviceBootManagerAfterConsole (
  VOID
  )
{
  EFI_STATUS  Status;
  EFI_EVENT   InitEvent;

  // Create SD Card Init Event (same as the QcomPkg boot manager this replaces)
  Status = gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, DummyNotify, NULL, &gSdCardInitGuid, &InitEvent);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a: Failed to Create SD Card Init Event! Status = %r\n", __FUNCTION__, Status));
  } else {
    // Init SD Card
    gBS->SignalEvent (InitEvent);
    gBS->CloseEvent (InitEvent);
  }

  Print (L"\nfairlady: v11 oem-ramdisk boot manager\n");

  // fastboot-over-USB: stage -> oem ramdisk -> read-only BlockIo volume
  FairladyFastbootStart ();

  // Hold the menu back until the host stages the payload and publishes it:
  // UniXNU scans the volumes once and would not see a volume published later.
  if (FairladyFastbootWaitPayload (FAIRLADY_PAYLOAD_WAIT_MS)) {
    EFI_STATUS                       PrepStatus;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *PayloadFs;
    EFI_FILE_PROTOCOL                *PayloadRoot;
    FAIRLADY_RESIDENT_START_INFO     ResidentInfo;
    FAIRLADY_RESIDENT_FB             ResidentFb;
    UINTN                            Try;

    PrepStatus = EFI_NOT_FOUND;
    PayloadFs = NULL;
    PayloadRoot = NULL;
    ZeroMem (&ResidentInfo, sizeof (ResidentInfo));
    ZeroMem (&ResidentFb, sizeof (ResidentFb));

    for (Try = 0; Try < 20; Try++) {
      PrepStatus = FindConfigVolume (&PayloadFs, &PayloadRoot);
      if (!EFI_ERROR (PrepStatus)) {
        break;
      }

      gBS->Stall (100000);
    }

    if (!EFI_ERROR (PrepStatus)) {
      PrepStatus = FairladyResidentPrepare (PayloadFs, PayloadRoot, &ResidentInfo, &ResidentFb);
      PayloadRoot->Close (PayloadRoot);
    }

    if (!EFI_ERROR (PrepStatus)) {
      //
      // CPU0 stays in UEFI/BDS; CPU4 runs XNU through the copied trampoline.
      // FairladyResidentRun enters the resident fastboot loop and never returns.
      //
      FairladyResidentRun (&ResidentInfo, &ResidentFb);
    }

    Print (L"fairlady v43: resident prepare failed (%r); keeping fastboot observer loop\n", PrepStatus);
    FairladyFastbootSetResident (NULL, 0, 0, 0, 0);
    FairladyFastbootResidentLoop ();
  }

  return NULL;
}

EFI_DEVICE_PATH_PROTOCOL **
EFIAPI
DeviceBootManagerOnDemandConInConnect (
  VOID
  )
{
  return NULL;
}

VOID
EFIAPI
DeviceBootManagerProcessBootCompletion (
  OUT EFI_BOOT_MANAGER_LOAD_OPTION  *BootOption
  )
{
  return;
}

EFI_STATUS
EFIAPI
DeviceBootManagerPriorityBoot (
  IN OUT EFI_BOOT_MANAGER_LOAD_OPTION  *BootOption
  )
{
  return EFI_SUCCESS;
}

VOID
EFIAPI
DeviceBootManagerUnableToBoot (
  VOID
  )
{
  return;
}

STATIC
VOID
ExitBootServicesCallback (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EFI_STATUS         Status;
  QCOM_SCM_PROTOCOL  *ScmProtocol;

  // Locate SCM Protocol
  Status = gBS->LocateProtocol (&gQcomScmProtocolGuid, NULL, (VOID **)&ScmProtocol);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a: Failed to Locate SCM Protocol! Status = %r\n", __FUNCTION__, Status));
    return;
  }

  // Call Exit Boot Services Callback
  Status = ScmProtocol->ScmExitBootServicesHandler (ScmProtocol);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a: Failed to Call Exit Boot Services Callback! Status = %r\n", __FUNCTION__, Status));
    return;
  }

  return;
}

STATIC
VOID
EFIAPI
RegisterEBSCallback (
  VOID
  )
{
  EFI_STATUS  Status;
  EFI_EVENT   EBSEvent;

  // Create Exit Boot Services Event
  Status = gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, ExitBootServicesCallback, NULL, &gEfiEventExitBootServicesGuid, &EBSEvent);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a: Failed to Create ExitBootServices Event! Status = %r\n", __FUNCTION__, Status));
  }

  return;
}

VOID
EFIAPI
DeviceBootManagerBdsEntry (
  VOID
  )
{
  // Protect Shared RFS Area
  ProtectRfsSharedArea ();

  // Register EBS Callback
  RegisterEBSCallback ();
}