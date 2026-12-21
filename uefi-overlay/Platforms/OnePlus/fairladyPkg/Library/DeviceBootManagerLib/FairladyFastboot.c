/** @file
  fairlady v11: fastboot-over-USB ("oem ramdisk") server inside the BDS hook.

  Ported from UniXNU-piano:
    uefi/pianoPkg/Library/DeviceBootManagerLib/PianoFastboot.c
    patches/uefi/piano-fastboot-payload.patch
  The USB stack is Qualcomm's EFI_USB_DEVICE_PROTOCOL (UsbDeviceDxe /
  UsbConfigDxe on UsbfnDwc3Dxe), the same one ABL's fastboot uses; the
  descriptors follow ABL's FastbootLib so the host sees a normal fastboot
  interface.

  This file never writes storage:
    getvar:product|version|max-download-size|is-userspace
    download:<size>     fastboot stage <payload.img>
    oem ramdisk         publish the staged buffer as a read-only BlockIo volume
    upload              fastboot get_staged <file>, after oem log / oem screenshot
    oem log             stage a copy of everything printed to the console
    oem screenshot      stage the framebuffer as a 24-bit BMP
    boot                run the staged buffer when it is an EFI application
    reboot              cold reset

  Everything else, flash and erase included, is refused. Only RAM is touched.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Uefi.h>
#include <Protocol/BlockIo.h>
#include <Protocol/DevicePath.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/UsbIo.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>

#include "FairladyFastboot.h"
#include "FairladyLive.h"

#define FB_EP_RX     0x01      // bulk OUT, host to device
#define FB_EP_TX     0x81      // bulk IN, device to host
#define FB_RX_SIZE   4096
#define FB_TX_SIZE   256
#define FB_POLL_MS   5
#define FB_CHUNK     SIZE_1MB
#define FB_LOG_SIZE  SIZE_256KB
// Large enough for the UniXNU payload (a FAT volume holding the payload tree,
// later a real XNU kernel); the vendor ABL refuses large boot.img ramdisks, so
// the payload arrives over USB instead.
#define FB_MAX_DOWNLOAD  SIZE_256MB

//
// Qualcomm's EFI_USB_DEVICE_PROTOCOL (QcomPkg EFIUsbDevice.h). Its header
// clashes with MdePkg's Usb.h, so the parts used here are declared locally
// (same layout as QcomPkg/Include/Protocol/EFIUsbDevice.h).
//
#define USB_DESC_TYPE_DEVICE_QUALIFIER       0x06
#define USB_DESC_TYPE_SS_ENDPOINT_COMPANION  0x30

#pragma pack(1)
typedef struct {
  UINT8     Length;
  UINT8     DescriptorType;
  UINT16    BcdUSB;
  UINT8     DeviceClass;
  UINT8     DeviceSubClass;
  UINT8     DeviceProtocol;
  UINT8     MaxPacketSize0;
  UINT8     NumConfigurations;
  UINT8     Reserved;
} EFI_USB_DEVICE_QUALIFIER_DESCRIPTOR;

typedef struct {
  UINT8     Length;
  UINT8     DescriptorType;
  UINT8     MaxBurst;
  UINT8     Attributes;
  UINT16    BytesPerInterval;
} EFI_USB_SS_ENDPOINT_COMPANION_DESCRIPTOR;
#pragma pack()

typedef enum {
  UsbDeviceEventNoEvent,
  UsbDeviceEventDeviceStateChange,
  UsbDeviceEventTransferNotification,
  UsbDeviceEventOemEvent
} USB_DEVICE_EVENT;

typedef enum {
  UsbDeviceTransferStatusActive,
  UsbDeviceTransferStatusCompleteOK,
  UsbDeviceTransferStatusCancelled,
  UsbDeviceTransferStatusCompleteError,
} USB_DEVICE_TRANSFER_STATUS;

typedef enum {
  UsbDeviceStateConnected,
  UsbDeviceStateDisconnected
} USB_DEVICE_STATE;

typedef struct {
  USB_DEVICE_TRANSFER_STATUS    Status;
  UINT8                         EndpointIndex;
  UINTN                         BytesCompleted;
  VOID                          *DataBuffer;
} USB_DEVICE_TRANSFER_OUTCOME;

typedef struct {
  EFI_GUID    DataGuid;
  UINTN       VersionNumber;
  UINTN       Size;
  VOID        *Context;
} USB_DEVICE_OEM_DATA;

typedef union {
  USB_DEVICE_STATE               DeviceState;
  USB_DEVICE_TRANSFER_OUTCOME    TransferOutcome;
  USB_DEVICE_OEM_DATA            OemData;
} USB_DEVICE_EVENT_DATA;

typedef struct {
  EFI_USB_DEVICE_DESCRIPTOR              *DeviceDescriptor;
  VOID                                   **Descriptors;
  EFI_USB_DEVICE_DESCRIPTOR              *SSDeviceDescriptor;
  VOID                                   **SSDescriptors;
  EFI_USB_DEVICE_QUALIFIER_DESCRIPTOR    *DeviceQualifierDescriptor;
  VOID                                   *BinaryDeviceOjectStore;
  UINT8                                  StringDescriptorCount;
  EFI_USB_STRING_DESCRIPTOR              **StringDescritors;
} USB_DEVICE_DESCRIPTOR_SET;

typedef struct {
  UINTN    Revision;
  VOID     *Start;
  EFI_STATUS (*Send)(UINT8 EndpointIndex, UINTN Size, VOID *Buffer);
  EFI_STATUS (EFIAPI *HandleEvent)(USB_DEVICE_EVENT *Event, UINTN *DataSize, USB_DEVICE_EVENT_DATA *EventData);
  EFI_STATUS (EFIAPI *AllocateTransferBuffer)(UINTN Size, VOID **Buffer);
  EFI_STATUS (EFIAPI *FreeTransferBuffer)(VOID *Buffer);
  EFI_STATUS (*Stop)(VOID);
  EFI_STATUS (*AbortXfer)(UINT8 EndpointIndex);
  EFI_STATUS (EFIAPI *SetEndpointStallState)(UINT8 EndpointIndex, BOOLEAN State);
  EFI_STATUS (*StartEx)(USB_DEVICE_DESCRIPTOR_SET *UsbDevDescSet);
} EFI_USB_DEVICE_PROTOCOL;

#pragma pack(1)
typedef struct {
  EFI_USB_CONFIG_DESCRIPTOR       Config;
  EFI_USB_INTERFACE_DESCRIPTOR    Interface;
  EFI_USB_ENDPOINT_DESCRIPTOR     In;
  EFI_USB_ENDPOINT_DESCRIPTOR     Out;
} FB_CONFIG;

typedef struct {
  EFI_USB_CONFIG_DESCRIPTOR                   Config;
  EFI_USB_INTERFACE_DESCRIPTOR                Interface;
  EFI_USB_ENDPOINT_DESCRIPTOR                 In;
  EFI_USB_SS_ENDPOINT_COMPANION_DESCRIPTOR    InCompanion;
  EFI_USB_ENDPOINT_DESCRIPTOR                 Out;
  EFI_USB_SS_ENDPOINT_COMPANION_DESCRIPTOR    OutCompanion;
} FB_SS_CONFIG;
#pragma pack()

STATIC EFI_USB_DEVICE_DESCRIPTOR  mDevice = {
  sizeof (EFI_USB_DEVICE_DESCRIPTOR), USB_DESC_TYPE_DEVICE, 0x0210,
  0, 0, 0, 64, 0x18D1, 0xD00D, 0x0100, 1, 2, 3, 1
};

STATIC EFI_USB_DEVICE_DESCRIPTOR  mSsDevice = {
  sizeof (EFI_USB_DEVICE_DESCRIPTOR), USB_DESC_TYPE_DEVICE, 0x0300,
  0, 0, 0, 9, 0x18D1, 0xD00D, 0x0100, 1, 2, 3, 1
};

STATIC EFI_USB_DEVICE_QUALIFIER_DESCRIPTOR  mQualifier = {
  sizeof (EFI_USB_DEVICE_QUALIFIER_DESCRIPTOR), USB_DESC_TYPE_DEVICE_QUALIFIER,
  0x0200, 0xFF, 0xFF, 0xFF, 64, 1, 0
};

STATIC FB_CONFIG  mConfig = {
  { sizeof (EFI_USB_CONFIG_DESCRIPTOR), USB_DESC_TYPE_CONFIG, sizeof (FB_CONFIG), 1, 1, 0, 0x80, 0x50 },
  { sizeof (EFI_USB_INTERFACE_DESCRIPTOR), USB_DESC_TYPE_INTERFACE, 0, 0, 2, 0xFF, 0x42, 0x03, 4 },
  { sizeof (EFI_USB_ENDPOINT_DESCRIPTOR), USB_DESC_TYPE_ENDPOINT, FB_EP_TX, USB_ENDPOINT_BULK, 512, 0 },
  { sizeof (EFI_USB_ENDPOINT_DESCRIPTOR), USB_DESC_TYPE_ENDPOINT, FB_EP_RX, USB_ENDPOINT_BULK, 512, 1 },
};

STATIC FB_SS_CONFIG  mSsConfig = {
  { sizeof (EFI_USB_CONFIG_DESCRIPTOR), USB_DESC_TYPE_CONFIG, sizeof (FB_SS_CONFIG), 1, 1, 0, 0x80, 0x10 },
  { sizeof (EFI_USB_INTERFACE_DESCRIPTOR), USB_DESC_TYPE_INTERFACE, 0, 0, 2, 0xFF, 0x42, 0x03, 4 },
  { sizeof (EFI_USB_ENDPOINT_DESCRIPTOR), USB_DESC_TYPE_ENDPOINT, FB_EP_TX, USB_ENDPOINT_BULK, 1024, 0 },
  { sizeof (EFI_USB_SS_ENDPOINT_COMPANION_DESCRIPTOR), USB_DESC_TYPE_SS_ENDPOINT_COMPANION, 4, 0, 0 },
  { sizeof (EFI_USB_ENDPOINT_DESCRIPTOR), USB_DESC_TYPE_ENDPOINT, FB_EP_RX, USB_ENDPOINT_BULK, 1024, 0 },
  { sizeof (EFI_USB_SS_ENDPOINT_COMPANION_DESCRIPTOR), USB_DESC_TYPE_SS_ENDPOINT_COMPANION, 4, 0, 0 },
};

// Binary device object store: USB 2.0 extension (LPM) and SuperSpeed
// capability, as ABL sends. USB 3 and bcdUSB 2.1 devices must have one.
STATIC UINT8  mBos[] = {
  5, 0x0F, 22, 0, 2,
  7, 0x10, 0x02, 0x06, 0, 0, 0,
  10, 0x10, 0x03, 0x00, 0x0E, 0x00, 0x01, 0x07, 0x65, 0x00
};

STATIC VOID  *mConfigs[1]   = { &mConfig };
STATIC VOID  *mSsConfigs[1] = { &mSsConfig };

// String descriptors: 0 language, 1 manufacturer, 2 product, 3 serial, 4 interface.
STATIC CONST UINT8  mStr0[]       = { 4, USB_DESC_TYPE_STRING, 0x09, 0x04 };
STATIC CONST UINT8  mStrMaker[]   = { 18, USB_DESC_TYPE_STRING, 'f', 0, 'a', 0, 'i', 0, 'r', 0, 'l', 0, 'a', 0, 'd', 0, 'y', 0 };
STATIC CONST UINT8  mStrProduct[] = {
  28, USB_DESC_TYPE_STRING, 'f', 0, 'a', 0, 'i', 0, 'r', 0, 'l', 0, 'a', 0, 'd', 0, 'y', 0,
  '-', 0, 'u', 0, 'e', 0, 'f', 0, 'i', 0
};
STATIC CONST UINT8  mStrIface[]   = { 18, USB_DESC_TYPE_STRING, 'f', 0, 'a', 0, 's', 0, 't', 0, 'b', 0, 'o', 0, 'o', 0, 't', 0 };

STATIC EFI_USB_STRING_DESCRIPTOR  *mStrings[5] = {
  (EFI_USB_STRING_DESCRIPTOR *)mStr0,
  (EFI_USB_STRING_DESCRIPTOR *)mStrMaker,
  (EFI_USB_STRING_DESCRIPTOR *)mStrProduct,
  (EFI_USB_STRING_DESCRIPTOR *)mStrProduct,
  (EFI_USB_STRING_DESCRIPTOR *)mStrIface,
};

STATIC USB_DEVICE_DESCRIPTOR_SET  mDescSet = {
  &mDevice, mConfigs, &mSsDevice, mSsConfigs, &mQualifier, mBos, 5, mStrings
};

typedef enum {
  FbNextCommand,      // queue a receive for the next command
  FbNextDownload,     // receive the download payload
  FbNextUploadData,   // start sending the staged output buffer
  FbNextUploadMore,   // send its next piece, or the final OKAY
  FbNextReboot,
  FbNextBoot,
} FB_NEXT;

STATIC EFI_USB_DEVICE_PROTOCOL  *mUsb;
STATIC CHAR8                    *mRx;
STATIC CHAR8                    *mTx;
STATIC EFI_EVENT                mPollEvent;
STATIC EFI_EVENT                mExitEvent;
STATIC FB_NEXT                  mNext;

// Downloaded data ("fastboot stage" / "boot") and the published payload volume.
STATIC UINT8  *mData;
STATIC UINTN  mDataAlloc;
STATIC UINTN  mDataSize;
STATIC UINTN  mDataDone;

// Output staged by "oem log" / "oem screenshot" and read back by "upload".
// Kept apart from mData: once "oem ramdisk" has published mData as a block
// device it must not move or be overwritten under the FAT driver.
STATIC UINT8  *mOut;
STATIC UINTN  mOutAlloc;
STATIC UINTN  mOutSize;
STATIC UINTN  mOutDone;

// Copy of everything written to the console, for "oem log".
STATIC CHAR8                            *mLog;
STATIC UINTN                            mLogLen;
STATIC BOOLEAN                          mLogWrapped;
STATIC EFI_TEXT_STRING                  mOrigOutputString;

// v43 resident observer state: CPU0 stays in UEFI/fastboot while CPU1 runs XNU.
STATIC FAIRLADY_LIVE_MAILBOX  *mLiveMailbox;
STATIC BOOLEAN                mResidentMode;
STATIC UINT64                 mResidentFbBase;
STATIC UINT32                 mResidentFbWidth;
STATIC UINT32                 mResidentFbHeight;
STATIC UINT32                 mResidentFbRowBytes;
STATIC UINT64                 mResidentStartCnt;
STATIC UINT64                 mResidentFreq;
STATIC BOOLEAN                mResidentIrqMasked;
STATIC CHAR8                  mResidentReport[16384];

extern VOID    FairladyResidentInvalidateRange (UINT64 Start, UINT64 Length);
extern VOID    FairladyResidentPsciSystemReset (VOID);
extern UINT64  FairladyResidentReadCntpct (VOID);
extern UINT64  FairladyResidentReadCntfrq (VOID);

STATIC
EFI_STATUS
EFIAPI
LogOutputString (
  IN EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL  *This,
  IN CHAR16                           *String
  )
{
  CHAR16  *Char;

  for (Char = String; *Char != L'\0'; Char++) {
    if ((*Char == L'\r') || (*Char > 0x7E)) {
      continue;
    }

    mLog[mLogLen++] = (CHAR8)*Char;
    if (mLogLen == FB_LOG_SIZE) {
      mLogLen     = 0;
      mLogWrapped = TRUE;
    }
  }

  return mOrigOutputString (This, String);
}

STATIC
VOID
LogStart (
  VOID
  )
{
  mLog = AllocatePool (FB_LOG_SIZE);
  if (mLog == NULL) {
    return;
  }

  mOrigOutputString         = gST->ConOut->OutputString;
  gST->ConOut->OutputString = LogOutputString;
}

// Make room in the download transfer buffer for Size bytes.
STATIC
BOOLEAN
DataReserve (
  IN UINTN  Size
  )
{
  if (Size <= mDataAlloc) {
    return TRUE;
  }

  if (mData != NULL) {
    mUsb->FreeTransferBuffer (mData);
    mData      = NULL;
    mDataAlloc = 0;
  }

  if (EFI_ERROR (mUsb->AllocateTransferBuffer (Size, (VOID **)&mData))) {
    mData = NULL;
    return FALSE;
  }

  mDataAlloc = Size;
  return TRUE;
}

// Make room in the output transfer buffer ("oem log" / "oem screenshot").
STATIC
BOOLEAN
OutReserve (
  IN UINTN  Size
  )
{
  VOID  *Buffer;

  if (Size <= mOutAlloc) {
    return TRUE;
  }

  if (mOut != NULL) {
    mUsb->FreeTransferBuffer (mOut);
    mOut      = NULL;
    mOutAlloc = 0;
  }

  Buffer = NULL;
  if (EFI_ERROR (mUsb->AllocateTransferBuffer (Size, &Buffer))) {
    return FALSE;
  }

  mOut      = Buffer;
  mOutAlloc = Size;
  return TRUE;
}

STATIC
VOID
FbReply (
  IN CONST CHAR8  *Code,
  IN CONST CHAR8  *Text,
  IN FB_NEXT      Next
  )
{
  mNext = Next;
  AsciiSPrint (mTx, FB_TX_SIZE, "%a%a", Code, Text);
  mUsb->Send (FB_EP_TX, AsciiStrLen (mTx), mTx);
}

STATIC
VOID
FbFail (
  IN CONST CHAR8  *Text
  )
{
  FbReply ("FAIL", Text, FbNextCommand);
}

STATIC
VOID
ResidentDelayUs (
  IN UINTN  Microseconds
  )
{
  UINT64  Freq;
  UINT64  Ticks;
  UINT64  Start;
  UINT64  Now;

  Freq = (mResidentFreq != 0) ? mResidentFreq : 19200000ULL;
  Ticks = (Freq * (UINT64)Microseconds) / 1000000ULL;
  if (Ticks == 0) {
    Ticks = 1;
  }

  Start = FairladyResidentReadCntpct ();
  do {
    __asm__ volatile ("yield" ::: "memory");
    Now = FairladyResidentReadCntpct ();
  } while ((Now - Start) < Ticks);
}

STATIC
UINTN
ResidentReportText (
  IN OUT CHAR8        *Buf,
  IN     UINTN        Cap,
  IN     UINTN        Pos,
  IN     CONST CHAR8  *Text
  )
{
  if (Pos >= Cap) {
    return (Cap != 0) ? (Cap - 1) : 0;
  }

  while ((*Text != 0) && (Pos + 1 < Cap)) {
    Buf[Pos++] = *Text++;
  }

  Buf[Pos] = 0;
  return Pos;
}

STATIC
UINTN
ResidentReportHex (
  IN OUT CHAR8  *Buf,
  IN     UINTN  Cap,
  IN     UINTN  Pos,
  IN     UINT64 Value,
  IN     UINTN  Digits
  )
{
  CONST CHAR8  *Hex = "0123456789ABCDEF";
  CHAR8        Text[17];
  UINTN        Index;

  if ((Digits == 0) || (Digits > 16)) {
    Digits = 16;
  }

  for (Index = 0; Index < Digits; Index++) {
    Text[Index] = Hex[(Value >> (4 * (Digits - 1 - Index))) & 0xF];
  }

  Text[Digits] = 0;
  return ResidentReportText (Buf, Cap, Pos, Text);
}

STATIC
UINTN
ResidentReportDec (
  IN OUT CHAR8  *Buf,
  IN     UINTN  Cap,
  IN     UINTN  Pos,
  IN     UINT64 Value
  )
{
  CHAR8  Text[24];
  UINTN  Len;

  Len = 0;
  do {
    Text[Len++] = (CHAR8)('0' + (Value % 10));
    Value /= 10;
  } while (Value != 0);

  if (Pos >= Cap) {
    return (Cap != 0) ? (Cap - 1) : 0;
  }

  while ((Len > 0) && (Pos + 1 < Cap)) {
    Buf[Pos++] = Text[--Len];
  }

  Buf[Pos] = 0;
  return Pos;
}

STATIC
UINTN
ResidentReportSafeText (
  IN OUT CHAR8        *Buf,
  IN     UINTN        Cap,
  IN     UINTN        Pos,
  IN     CONST volatile CHAR8  *Src,
  IN     UINTN                  Max
  )
{
  UINTN  Index;
  CHAR8  Ch;

  for (Index = 0; Index < Max; Index++) {
    Ch = Src[Index];
    if (Ch == 0) {
      break;
    }

    if (Ch == '\r') {
      continue;
    }

    if ((Ch != '\n') && ((Ch < 0x20) || (Ch > 0x7E))) {
      Ch = '?';
    }

    if (Pos + 1 >= Cap) {
      break;
    }

    Buf[Pos++] = Ch;
  }

  if (Cap != 0) {
    Buf[Pos] = 0;
  }

  return Pos;
}

STATIC
VOID
StageLiveLog (
  VOID
  )
{
  volatile FAIRLADY_LIVE_MAILBOX  *Live;
  UINTN                           Pos;
  UINTN                           Index;
  UINTN                           Count;
  UINTN                           Start;
  UINTN                           Take;
  UINT64                          Now;
  UINT64                          Freq;
  UINT64                          Epoch;
  UINT64                          Delta;
  UINT64                          Secs;
  UINT64                          Millis;
  UINT32                          Head;
  UINT32                          Total;
  UINT32                          EntryIndex;
  UINT32                          Seq;
  UINT32                          Stage;
  UINT64                          EntryTime;
  UINT64                          EntryDelta;
  UINT64                          EntryMillis;
  CHAR8                           Ch;

  if (mLiveMailbox == NULL) {
    FbFail ("no live mailbox");
    return;
  }

  FairladyResidentInvalidateRange ((UINT64)(UINTN)mLiveMailbox, EFI_PAGE_SIZE);
  __asm__ volatile ("" ::: "memory");
  Live = (volatile FAIRLADY_LIVE_MAILBOX *)mLiveMailbox;
  if ((Live->magic != FAIRLADY_LIVE_MAGIC) ||
      (Live->version != FAIRLADY_LIVE_VERSION) ||
      (Live->size != sizeof (*Live))) {
    FbFail ("live mailbox invalid");
    return;
  }

  Now = FairladyResidentReadCntpct ();
  Freq = (mResidentFreq != 0) ? mResidentFreq : FairladyResidentReadCntfrq ();
  Epoch = Live->stage_epoch;
  Delta = (Now >= Epoch) ? (Now - Epoch) : 0;
  Secs = (Freq != 0) ? (Delta / Freq) : 0;
  Millis = (Freq != 0) ? (((Delta % Freq) * 1000ULL) / Freq) : 0;

  Pos = 0;
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos,
                           "FAIRLADY LIVE OBSERVER v1\r\n");
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "owner=");
  Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Live->owner);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " heartbeat=");
  Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Live->heartbeat);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " stage=");
  Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Live->stage);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " stage_count=");
  Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Live->stage_count);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " panic=");
  Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Live->panic_count);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " fault=");
  Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Live->fault_count);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " banner=");
  Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Live->banner_count);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "\r\n");

  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "boot_args=0x");
  Pos = ResidentReportHex (mResidentReport, sizeof (mResidentReport), Pos, Live->boot_args_pa, 16);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " kernel_pa=0x");
  Pos = ResidentReportHex (mResidentReport, sizeof (mResidentReport), Pos, Live->kernel_pa, 16);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " live_pa=0x");
  Pos = ResidentReportHex (mResidentReport, sizeof (mResidentReport), Pos, Live->live_pa, 16);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "\r\n");
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "screen_ready=");
  Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Live->screen_ready);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " fb=");
  Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Live->fb_width);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "x");
  Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Live->fb_height);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " row=");
  Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Live->fb_rowbytes);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " elapsed=");
  Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Secs);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, ".");
  if (Millis < 100) {
    Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "0");
  }

  if (Millis < 10) {
    Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "0");
  }

  Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Millis);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "s\r\n");

  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "stage_label=");
  Pos = ResidentReportSafeText (mResidentReport, sizeof (mResidentReport), Pos, Live->stage_label, sizeof (Live->stage_label));
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "\r\n");
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "last_label=");
  Pos = ResidentReportSafeText (mResidentReport, sizeof (mResidentReport), Pos, Live->last_label, sizeof (Live->last_label));
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "\r\n");
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "substage=");
  Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Live->substage);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " sub_count=");
  Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Live->sub_count);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " label=");
  Pos = ResidentReportSafeText (mResidentReport, sizeof (mResidentReport), Pos, Live->substage_label, sizeof (Live->substage_label));
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "\r\n");

  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "panic_reason=");
  Pos = ResidentReportSafeText (mResidentReport, sizeof (mResidentReport), Pos, Live->panic_reason, sizeof (Live->panic_reason));
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "\r\n");
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "fault kind=0x");
  Pos = ResidentReportHex (mResidentReport, sizeof (mResidentReport), Pos, Live->last_fault_kind, 8);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " result=0x");
  Pos = ResidentReportHex (mResidentReport, sizeof (mResidentReport), Pos, Live->last_fault_result, 16);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " esr=0x");
  Pos = ResidentReportHex (mResidentReport, sizeof (mResidentReport), Pos, Live->esr, 16);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " elr=0x");
  Pos = ResidentReportHex (mResidentReport, sizeof (mResidentReport), Pos, Live->elr, 16);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "\r\nfault far=0x");
  Pos = ResidentReportHex (mResidentReport, sizeof (mResidentReport), Pos, Live->far, 16);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " spsr=0x");
  Pos = ResidentReportHex (mResidentReport, sizeof (mResidentReport), Pos, Live->spsr, 16);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " hk=");
  Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Live->hk_count);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " vf_ok=");
  Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Live->vf_ok_count);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " vf_fail=");
  Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Live->vf_fail_count);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " fast_ok=");
  Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Live->fast_ok_count);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " recover_ok=");
  Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Live->recover_ok_count);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "\r\n");

  Head = Live->log_head % FAIRLADY_LIVE_LOG_CAP;
  Total = Live->log_count;
  Count = (Total < FAIRLADY_LIVE_LOG_CAP) ? (UINTN)Total : FAIRLADY_LIVE_LOG_CAP;
  Start = (Head + FAIRLADY_LIVE_LOG_CAP - Count) % FAIRLADY_LIVE_LOG_CAP;
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos,
                           "---- STAGE RING (last ");
  Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Count);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " of ");
  Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Total);
  Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, ") ----\r\n");
  for (Index = 0; Index < Count; Index++) {
    EntryIndex = (UINT32)((Start + Index) % FAIRLADY_LIVE_LOG_CAP);
    Seq = Live->log[EntryIndex].seq;
    Stage = Live->log[EntryIndex].stage;
    EntryTime = Live->log[EntryIndex].time_cntpct;
    EntryDelta = (EntryTime >= Epoch) ? (EntryTime - Epoch) : 0;
    EntryMillis = (Freq != 0) ? (((EntryDelta % Freq) * 1000ULL) / Freq) : 0;
    Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "#");
    Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Seq);
    Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " t=");
    Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, EntryTime);
    Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " (+");
    Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, (Freq != 0) ? (EntryDelta / Freq) : 0);
    Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, ".");
    if (EntryMillis < 100) {
      Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "0");
    }

    if (EntryMillis < 10) {
      Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "0");
    }

    Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, EntryMillis);
    Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "s) stage=");
    Pos = ResidentReportDec (mResidentReport, sizeof (mResidentReport), Pos, Stage);
    Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, " ");
    Pos = ResidentReportSafeText (mResidentReport, sizeof (mResidentReport), Pos,
                                  Live->log[EntryIndex].label, sizeof (Live->log[EntryIndex].label));
    Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos, "\r\n");
  }

  if ((mLog != NULL) && (mLogLen != 0)) {
    Pos = ResidentReportText (mResidentReport, sizeof (mResidentReport), Pos,
                             "---- UEFI CONSOLE LOG (tail 4096) ----\r\n");
    Take = MIN (mLogLen, 4096);
    Start = mLogWrapped ? ((mLogLen + FB_LOG_SIZE - Take) % FB_LOG_SIZE) : (mLogLen - Take);
    for (Index = 0; Index < Take; Index++) {
      Ch = mLog[(Start + Index) % FB_LOG_SIZE];
      if (Ch == '\r') {
        continue;
      }

      if ((Ch != '\n') && ((Ch < 0x20) || (Ch > 0x7E))) {
        Ch = '?';
      }

      if (Pos + 1 >= sizeof (mResidentReport)) {
        break;
      }

      mResidentReport[Pos++] = Ch;
    }

    if (Pos + 1 < sizeof (mResidentReport)) {
      if ((Pos == 0) || (mResidentReport[Pos - 1] != '\n')) {
        mResidentReport[Pos++] = '\n';
      }
    }

    mResidentReport[Pos] = 0;
  }

  if (!OutReserve ((Pos == 0) ? 1 : Pos)) {
    FbFail ("out of memory");
    return;
  }

  CopyMem (mOut, mResidentReport, Pos);
  mOutSize = Pos;
  FbReply ("OKAY", "", FbNextCommand);
}

STATIC
VOID
StageLog (
  VOID
  )
{
  UINTN  Size;

  Size = mLogWrapped ? FB_LOG_SIZE : mLogLen;
  if ((mLog == NULL) || !OutReserve (Size == 0 ? 1 : Size)) {
    FbFail ("no log");
    return;
  }

  if (mLogWrapped) {
    CopyMem (mOut, mLog + mLogLen, FB_LOG_SIZE - mLogLen);
    CopyMem (mOut + FB_LOG_SIZE - mLogLen, mLog, mLogLen);
  } else if (Size != 0) {
    CopyMem (mOut, mLog, mLogLen);
  }

  mOutSize = Size;
  FbReply ("OKAY", "", FbNextCommand);
}

// Stage the framebuffer as a 24-bit BMP.
STATIC
VOID
StageScreenshot (
  VOID
  )
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL   *Gop;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  *Blt;
  UINT32                         Width;
  UINT32                         Height;
  UINT32                         Stride;
  UINT32                         X;
  UINT32                         Y;
  UINT8                          *Row;
  UINT8                          *Head;
  UINTN                          Size;
  UINT32                         *Src;
  UINT32                         Pixel;

  if (mResidentMode && (mResidentFbBase != 0) && (mResidentFbWidth != 0) && (mResidentFbHeight != 0)) {
    Width  = mResidentFbWidth;
    Height = mResidentFbHeight;
    Stride = (Width * 3 + 3) & ~3U;
    Size   = 54 + (UINTN)Stride * Height;
    if (!OutReserve (Size)) {
      FbFail ("out of memory");
      return;
    }

    FairladyResidentInvalidateRange (mResidentFbBase, (UINT64)mResidentFbRowBytes * Height);
    __asm__ volatile ("" ::: "memory");
    Head = mOut;
    ZeroMem (Head, 54);
    Head[0] = 'B';
    Head[1] = 'M';
    WriteUnaligned32 ((UINT32 *)(Head + 2), (UINT32)Size);
    Head[10] = 54;
    Head[14] = 40;
    WriteUnaligned32 ((UINT32 *)(Head + 18), Width);
    WriteUnaligned32 ((UINT32 *)(Head + 22), Height);
    Head[26] = 1;
    Head[28] = 24;
    for (Y = 0; Y < Height; Y++) {
      Row = mOut + 54 + (UINTN)(Height - 1 - Y) * Stride;
      Src = (UINT32 *)(UINTN)(mResidentFbBase + (UINT64)Y * mResidentFbRowBytes);
      for (X = 0; X < Width; X++) {
        Pixel = Src[X];
        Row[X * 3]     = (UINT8)(Pixel & 0xFF);
        Row[X * 3 + 1] = (UINT8)((Pixel >> 8) & 0xFF);
        Row[X * 3 + 2] = (UINT8)((Pixel >> 16) & 0xFF);
      }
    }

    mOutSize = Size;
    FbReply ("OKAY", "", FbNextCommand);
    return;
  }

  if (EFI_ERROR (gBS->HandleProtocol (gST->ConsoleOutHandle, &gEfiGraphicsOutputProtocolGuid, (VOID **)&Gop)) &&
      EFI_ERROR (gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop)))
  {
    FbFail ("no display");
    return;
  }

  Width  = Gop->Mode->Info->HorizontalResolution;
  Height = Gop->Mode->Info->VerticalResolution;
  Stride = (Width * 3 + 3) & ~3U;
  Size   = 54 + (UINTN)Stride * Height;
  Blt    = AllocatePool ((UINTN)Width * Height * sizeof (*Blt));
  if ((Blt == NULL) || !OutReserve (Size)) {
    if (Blt != NULL) {
      FreePool (Blt);
    }

    FbFail ("out of memory");
    return;
  }

  if (EFI_ERROR (Gop->Blt (Gop, Blt, EfiBltVideoToBltBuffer, 0, 0, 0, 0, Width, Height, 0))) {
    FreePool (Blt);
    FbFail ("display read failed");
    return;
  }

  Head = mOut;
  ZeroMem (Head, 54);
  Head[0] = 'B';
  Head[1] = 'M';
  WriteUnaligned32 ((UINT32 *)(Head + 2), (UINT32)Size);
  Head[10] = 54;
  Head[14] = 40;
  WriteUnaligned32 ((UINT32 *)(Head + 18), Width);
  WriteUnaligned32 ((UINT32 *)(Head + 22), Height);
  Head[26] = 1;
  Head[28] = 24;
  for (Y = 0; Y < Height; Y++) {
    Row = mOut + 54 + (UINTN)(Height - 1 - Y) * Stride;
    for (X = 0; X < Width; X++) {
      Row[X * 3]     = Blt[Y * Width + X].Blue;
      Row[X * 3 + 1] = Blt[Y * Width + X].Green;
      Row[X * 3 + 2] = Blt[Y * Width + X].Red;
    }
  }

  FreePool (Blt);
  mOutSize = Size;
  FbReply ("OKAY", "", FbNextCommand);
}

//
// Publish the downloaded payload as a read-only block device. The FAT driver
// picks it up from BlockIo and the boot menu can then read
// \EFI\UniXNU\unixnu.toml out of it: the payload volume the boot.img ramdisk
// could not deliver (vendor ABL refuses a large ramdisk; FVMAIN_COMPACT has
// no room either).
//
#define RAM_BLOCK_SIZE  512

#pragma pack(1)
typedef struct {
  VENDOR_DEVICE_PATH        Vendor;
  EFI_DEVICE_PATH_PROTOCOL  End;
} RAM_VOLUME_DEVICE_PATH;
#pragma pack()

// A vendor device path of this volume's own. It must not repeat the one in
// UniXNURamDiskDxe (A9C6827C-1BD8-410C-885A-C46500F7D836): a device path that
// is already in the handle database makes InstallMultipleProtocolInterfaces
// fail with EFI_ALREADY_STARTED.
STATIC RAM_VOLUME_DEVICE_PATH  mVolumePath = {
  {
    { HARDWARE_DEVICE_PATH, HW_VENDOR_DP, { (UINT8)sizeof (VENDOR_DEVICE_PATH), (UINT8)(sizeof (VENDOR_DEVICE_PATH) >> 8) } },
    { 0x3E7B9C41, 0x8D52, 0x4A6F, { 0xB1, 0xC7, 0x2A, 0x5E, 0x9D, 0x43, 0x08, 0xBF } }
  },
  { END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE, { sizeof (EFI_DEVICE_PATH_PROTOCOL), 0 } }
};

STATIC UINT8                  *mVolumeBase;
STATIC UINTN                  mVolumeBytes;
STATIC EFI_BLOCK_IO_MEDIA     mVolumeMedia;
STATIC EFI_BLOCK_IO_PROTOCOL  mVolumeIo;
STATIC BOOLEAN                mVolumeReady;

STATIC
EFI_STATUS
EFIAPI
VolumeReset (
  IN EFI_BLOCK_IO_PROTOCOL  *This,
  IN BOOLEAN                ExtendedVerification
  )
{
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
VolumeRead (
  IN  EFI_BLOCK_IO_PROTOCOL  *This,
  IN  UINT32                 MediaId,
  IN  EFI_LBA                Lba,
  IN  UINTN                  BufferSize,
  OUT VOID                   *Buffer
  )
{
  UINTN  Available;

  if (Buffer == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  if (MediaId != mVolumeMedia.MediaId) {
    return EFI_MEDIA_CHANGED;
  }

  if (Lba > mVolumeMedia.LastBlock) {
    return EFI_INVALID_PARAMETER;
  }

  //
  // A BlockIo consumer may issue a short tail read at the end of the medium.
  // Serve the bytes that exist and zero the rest instead of refusing it: the
  // FAT driver's last cluster read is not always a whole number of blocks.
  //
  Available = (UINTN)(mVolumeMedia.LastBlock + 1 - Lba) * RAM_BLOCK_SIZE;
  if (BufferSize > Available) {
    CopyMem (Buffer, mVolumeBase + Lba * RAM_BLOCK_SIZE, Available);
    ZeroMem ((UINT8 *)Buffer + Available, BufferSize - Available);
    return EFI_SUCCESS;
  }

  CopyMem (Buffer, mVolumeBase + Lba * RAM_BLOCK_SIZE, BufferSize);
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
VolumeWrite (
  IN EFI_BLOCK_IO_PROTOCOL  *This,
  IN UINT32                 MediaId,
  IN EFI_LBA                Lba,
  IN UINTN                  BufferSize,
  IN VOID                   *Buffer
  )
{
  return EFI_WRITE_PROTECTED;
}

STATIC
EFI_STATUS
EFIAPI
VolumeFlush (
  IN EFI_BLOCK_IO_PROTOCOL  *This
  )
{
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
PublishVolume (
  VOID
  )
{
  EFI_STATUS  Status;
  EFI_HANDLE  Handle;

  DEBUG ((DEBUG_INFO, "fastboot: publish mData=%p size=0x%x ready=%u\n", mData, (UINT32)mDataSize, (UINT32)mVolumeReady));

  if ((mData == NULL) || (mDataSize < RAM_BLOCK_SIZE)) {
    return EFI_NOT_FOUND;
  }

  //
  // mData is the transfer buffer stage filled. It stays valid until the next
  // DataReserve (), which download:/ refuses once the volume is ready, and
  // the menu reads the volume moments from now. Alias it instead of copying:
  // the alias is what makes a 160 MiB payload fit (Piano porting.toml).
  //
  if (mVolumeReady) {
    return EFI_ALREADY_STARTED;
  }

  mVolumeBase  = (UINT8 *)mData;
  mVolumeBytes = mDataSize;

  ZeroMem (&mVolumeMedia, sizeof (mVolumeMedia));
  mVolumeMedia.MediaId          = 1;
  mVolumeMedia.RemovableMedia   = FALSE;
  mVolumeMedia.MediaPresent     = TRUE;
  mVolumeMedia.LogicalPartition = FALSE;
  mVolumeMedia.ReadOnly         = TRUE;
  mVolumeMedia.WriteCaching     = FALSE;
  mVolumeMedia.BlockSize        = RAM_BLOCK_SIZE;
  mVolumeMedia.IoAlign          = 1;
  mVolumeMedia.LastBlock        = mVolumeBytes / RAM_BLOCK_SIZE - 1;

  mVolumeIo.Revision     = EFI_BLOCK_IO_PROTOCOL_REVISION;
  mVolumeIo.Media        = &mVolumeMedia;
  mVolumeIo.Reset        = VolumeReset;
  mVolumeIo.ReadBlocks   = VolumeRead;
  mVolumeIo.WriteBlocks  = VolumeWrite;
  mVolumeIo.FlushBlocks  = VolumeFlush;

  Handle = NULL;
  Status = gBS->InstallMultipleProtocolInterfaces (
                  &Handle,
                  &gEfiDevicePathProtocolGuid, &mVolumePath,
                  &gEfiBlockIoProtocolGuid,    &mVolumeIo,
                  NULL
                  );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  gBS->ConnectController (Handle, NULL, NULL, TRUE);
  mVolumeReady = TRUE;
  return EFI_SUCCESS;
}

// Run the downloaded EFI application. Called from the poll path, so drop to
// TPL_APPLICATION for it, as the shell or a boot manager would run it.
STATIC
VOID
BootDownloaded (
  VOID
  )
{
  EFI_HANDLE  Image;
  EFI_STATUS  Status;
  EFI_TPL     Tpl;
  VOID        *App;
  UINTN       AppSize;
  UINT32      Page;

  // "fastboot boot app.efi" wraps the file as the kernel of a boot.img.
  App     = mData;
  AppSize = mDataSize;
  if ((mDataSize > 44) && (CompareMem (mData, "ANDROID!", 8) == 0)) {
    Page    = (ReadUnaligned32 ((UINT32 *)(mData + 40)) >= 3) ? 4096 : ReadUnaligned32 ((UINT32 *)(mData + 36));
    AppSize = ReadUnaligned32 ((UINT32 *)(mData + 8));
    App     = mData + Page;
    if ((Page == 0) || (Page + AppSize > mDataSize)) {
      AppSize = 0;
    }
  }

  gBS->SetTimer (mPollEvent, TimerCancel, 0);
  Status = gBS->LoadImage (FALSE, gImageHandle, NULL, App, AppSize, &Image);
  if (!EFI_ERROR (Status)) {
    Tpl = gBS->RaiseTPL (TPL_HIGH_LEVEL);
    gBS->RestoreTPL (TPL_APPLICATION);
    Status = gBS->StartImage (Image, NULL, NULL);
    gBS->RaiseTPL (Tpl);
  }

  Print (L"fastboot: boot returned %r\n", Status);
  gBS->SetTimer (mPollEvent, TimerPeriodic, EFI_TIMER_PERIOD_MILLISECONDS (FB_POLL_MS));
  mUsb->Send (FB_EP_RX, FB_RX_SIZE, mRx);
}

STATIC
VOID
FbCommand (
  IN CHAR8  *Cmd
  )
{
  CHAR8  Text[32];
  UINTN  Size;

  if (AsciiStrCmp (Cmd, "getvar:product") == 0) {
    FbReply ("OKAY", "fairlady-uefi", FbNextCommand);
  } else if (AsciiStrCmp (Cmd, "getvar:version") == 0) {
    FbReply ("OKAY", __DATE__ " " __TIME__, FbNextCommand);
  } else if (AsciiStrCmp (Cmd, "getvar:max-download-size") == 0) {
    AsciiSPrint (Text, sizeof (Text), "0x%x", FB_MAX_DOWNLOAD);
    FbReply ("OKAY", Text, FbNextCommand);
  } else if (AsciiStrCmp (Cmd, "getvar:is-userspace") == 0) {
    FbReply ("OKAY", "no", FbNextCommand);
  } else if (AsciiStrnCmp (Cmd, "getvar:", 7) == 0) {
    FbFail ("unknown variable");
  } else if (AsciiStrnCmp (Cmd, "download:", 9) == 0) {
    if (mVolumeReady) {
      FbFail ("payload volume already published");
      return;
    }

    Size = AsciiStrHexToUintn (Cmd + 9);
    if ((Size == 0) || (Size > FB_MAX_DOWNLOAD) || !DataReserve (Size)) {
      FbFail ("bad size");
      return;
    }

    mDataSize = Size;
    mDataDone = 0;
    AsciiSPrint (Text, sizeof (Text), "%08x", Size);
    FbReply ("DATA", Text, FbNextDownload);
  } else if (AsciiStrCmp (Cmd, "upload") == 0) {
    if ((mOut == NULL) || (mOutSize == 0)) {
      FbFail ("nothing staged for upload");
      return;
    }

    AsciiSPrint (Text, sizeof (Text), "%08x", mOutSize);
    FbReply ("DATA", Text, FbNextUploadData);
  } else if (AsciiStrCmp (Cmd, "oem log") == 0) {
    if (mLiveMailbox != NULL) {
      StageLiveLog ();
    } else {
      StageLog ();
    }
  } else if (AsciiStrCmp (Cmd, "oem live-log") == 0) {
    if (mLiveMailbox != NULL) {
      StageLiveLog ();
    } else {
      FbFail ("no live mailbox");
    }
  } else if (AsciiStrCmp (Cmd, "oem screenshot") == 0) {
    StageScreenshot ();
  } else if (AsciiStrCmp (Cmd, "oem ramdisk") == 0) {
    EFI_STATUS  Publish;

    if (mDataSize == 0) {
      FbFail ("nothing staged");
      return;
    }

    Publish = PublishVolume ();
    if (EFI_ERROR (Publish)) {
      DEBUG ((DEBUG_ERROR, "fastboot: publish failed %r\n", Publish));
      Print (L"fastboot: publish failed (%r)\n", Publish);
      FbFail ("cannot publish the payload");
      return;
    }

    Print (L"fastboot: payload volume published (%u bytes)\n", (UINT32)mVolumeBytes);
    FbReply ("OKAY", "", FbNextCommand);
  } else if (AsciiStrCmp (Cmd, "boot") == 0) {
    if (mDataSize == 0) {
      FbFail ("nothing downloaded");
      return;
    }

    FbReply ("OKAY", "", FbNextBoot);
  } else if ((AsciiStrCmp (Cmd, "reboot") == 0) || (AsciiStrCmp (Cmd, "continue") == 0) ||
             (AsciiStrCmp (Cmd, "oem reboot") == 0)) {
    FbReply ("OKAY", "", FbNextReboot);
  } else {
    FbFail ("not supported by fairlady-uefi");
  }
}

// A reply or upload piece went out.
STATIC
VOID
TxDone (
  IN USB_DEVICE_TRANSFER_OUTCOME  *Out
  )
{
  switch (mNext) {
    case FbNextDownload:
      mUsb->Send (FB_EP_RX, MIN (mDataSize, FB_CHUNK), mData);
      break;
    case FbNextUploadData:
      mNext     = FbNextUploadMore;
      mOutDone  = 0;
      mUsb->Send (FB_EP_TX, MIN (mOutSize, FB_CHUNK), mOut);
      break;
    case FbNextUploadMore:
      mOutDone += Out->BytesCompleted;
      if (mOutDone < mOutSize) {
        mUsb->Send (FB_EP_TX, MIN (mOutSize - mOutDone, FB_CHUNK), mOut + mOutDone);
      } else {
        FbReply ("OKAY", "", FbNextCommand);
      }

      break;
    case FbNextReboot:
      if (mResidentMode) {
        FairladyResidentPsciSystemReset ();
      }

      gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);
      CpuDeadLoop ();
      break;
    case FbNextBoot:
      mNext = FbNextCommand;
      BootDownloaded ();
      break;
    default:
      mUsb->Send (FB_EP_RX, FB_RX_SIZE, mRx);
      break;
  }
}

STATIC
VOID
RxDone (
  IN USB_DEVICE_TRANSFER_OUTCOME  *Out
  )
{
  UINTN  Len;

  if (mNext == FbNextDownload) {
    mDataDone += Out->BytesCompleted;
    if (mDataDone < mDataSize) {
      mUsb->Send (FB_EP_RX, MIN (mDataSize - mDataDone, FB_CHUNK), mData + mDataDone);
    } else {
      FbReply ("OKAY", "", FbNextCommand);
    }

    return;
  }

  Len = MIN (Out->BytesCompleted, FB_RX_SIZE - 1);
  mRx[Len] = '\0';
  FbCommand (mRx);
}

STATIC
VOID
EFIAPI
FbPoll (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  USB_DEVICE_EVENT       Msg;
  USB_DEVICE_EVENT_DATA  Payload;
  UINTN                  Size;

  Size = sizeof (Payload);
  if (EFI_ERROR (mUsb->HandleEvent (&Msg, &Size, &Payload))) {
    return;
  }

  if (Msg == UsbDeviceEventDeviceStateChange) {
    if (Payload.DeviceState == UsbDeviceStateConnected) {
      mNext = FbNextCommand;
      mUsb->Send (FB_EP_RX, FB_RX_SIZE, mRx);
    }

    return;
  }

  if ((Msg != UsbDeviceEventTransferNotification) ||
      (Payload.TransferOutcome.Status != UsbDeviceTransferStatusCompleteOK))
  {
    return;
  }

  // Bit 7 of the endpoint index is the direction: set for device to host.
  if ((Payload.TransferOutcome.EndpointIndex & 0x80) != 0) {
    TxDone (&Payload.TransferOutcome);
  } else {
    RxDone (&Payload.TransferOutcome);
  }
}

STATIC
VOID
EFIAPI
FbNoop (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
}

// Linux takes the controller over: stop polling it.
STATIC
VOID
EFIAPI
FbExitBootServices (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  gBS->SetTimer (mPollEvent, TimerCancel, 0);
}

VOID
FairladyFastbootStart (
  VOID
  )
{
  EFI_STATUS  Status;
  EFI_EVENT   InitEvent;
  UINTN       Tries;

  LogStart ();

  // Ask UsbConfigDxe to bring the controller up, as ABL does.
  if (!EFI_ERROR (gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, FbNoop, NULL, &gUsbControllerInitGuid, &InitEvent))) {
    gBS->SignalEvent (InitEvent);
    gBS->CloseEvent (InitEvent);
  }

  //
  // Report every step on the console and hold it there: this board has no
  // serial port, and the boot manager clears the screen when it draws, so a
  // line printed only once is gone before anyone can read it.
  //
  Print (L"\nfastboot: controller event signalled\n");
  gBS->Stall (500000);

  //
  // The controller comes up asynchronously, and BDS reaches this hook early.
  // Ask for the protocol repeatedly instead of once: a single lookup right
  // after the event loses the race and silently leaves the board without a
  // fastboot interface.
  //
  for (Tries = 0; Tries < 10; Tries++) {
    Status = gBS->LocateProtocol (&gEfiUsbDeviceProtocolGuid, NULL, (VOID **)&mUsb);
    if (!EFI_ERROR (Status)) {
      break;
    }

    gBS->Stall (200000);
  }

  Print (L"fastboot: UsbDevice protocol %r after %u tries\n", Status, Tries);
  gBS->Stall (2000000);

  if (!EFI_ERROR (Status)) {
    //
    // Starting the device role needs the PHY and the rails to be settled;
    // retry rather than give up on the first refusal.
    //
    for (Tries = 0; Tries < 5; Tries++) {
      Status = mUsb->StartEx (&mDescSet);
      if (!EFI_ERROR (Status)) {
        break;
      }

      gBS->Stall (300000);
    }

    Print (L"fastboot: StartEx %r after %u tries\n", Status, Tries);
    gBS->Stall (2000000);
  }

  if (!EFI_ERROR (Status)) {
    Status = mUsb->AllocateTransferBuffer (FB_RX_SIZE, (VOID **)&mRx);
  }

  if (!EFI_ERROR (Status)) {
    Status = mUsb->AllocateTransferBuffer (FB_TX_SIZE, (VOID **)&mTx);
  }

  if (!EFI_ERROR (Status)) {
    Status = gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_CALLBACK, FbPoll, NULL, &mPollEvent);
  }

  if (!EFI_ERROR (Status)) {
    Status = gBS->SetTimer (mPollEvent, TimerPeriodic, EFI_TIMER_PERIOD_MILLISECONDS (FB_POLL_MS));
  }

  if (EFI_ERROR (Status)) {
    Print (L"fastboot: not started (%r)\n", Status);
    gBS->Stall (6000000);
    return;
  }

  gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_NOTIFY, FbExitBootServices, NULL, &gEfiEventExitBootServicesGuid, &mExitEvent);
  Print (L"fastboot: ready as fairlady-uefi\n");
  gBS->Stall (3000000);
}

//
// Give the host a window to hand the payload over before the boot menu scans
// the volumes: the menu reads them once, so a payload published afterwards is
// invisible to it. Returns TRUE when a volume arrived.
//
// 180 s, not 20 s: the host has to notice the firmware's re-enumerated
// fastboot device, stage the payload and publish it. Piano's 20 s window lost
// that race every time (porting.toml: "the firmware drops off the bus shortly
// after the menu is drawn").
//
BOOLEAN
FairladyFastbootWaitPayload (
  IN UINTN  TimeoutMs
  )
{
  UINTN  Elapsed;
  UINTN  Pumps;

  if (mVolumeReady) {
    return TRUE;
  }

  if ((mUsb == NULL) || (mPollEvent == NULL)) {
    Print (L"fastboot: no payload channel, continuing without one\n");
    return FALSE;
  }

  Print (L"fastboot: waiting %u s for a payload (fastboot stage, then oem ramdisk)\n", (UINT32)(TimeoutMs / 1000));

  //
  // gBS->Stall () is a busy wait on the metronome and dispatches no event
  // notify, so the periodic FbPoll event that reads the fastboot endpoint
  // would never run: the host could not stage anything and the loop would
  // sit out its whole timeout with the USB link idle. Pump FbPoll by hand
  // instead, with the periodic timer cancelled so the two paths cannot
  // overlap.
  //
  gBS->SetTimer (mPollEvent, TimerCancel, 0);

  for (Elapsed = 0; (Elapsed < TimeoutMs) && !mVolumeReady; Elapsed += 10) {
    for (Pumps = 0; (Pumps < 5) && !mVolumeReady; Pumps++) {
      FbPoll (NULL, NULL);
      if (!mVolumeReady) {
        gBS->Stall (2000);
      }
    }
  }

  if (mVolumeReady) {
    Print (L"fastboot: payload volume published after %u ms\n", (UINT32)Elapsed);
  } else {
    Print (L"fastboot: no payload arrived, continuing without one\n");
  }

  //
  // Re-arm the periodic poll in both outcomes. Cancelling it is what lets this
  // loop pump FbPoll by hand without re-entry, but leaving it cancelled makes
  // the firmware deaf for the rest of the boot: "oem ramdisk" still answers,
  // while `oem log` / `oem screenshot` / `get_staged` would return nothing
  // (Piano saw exactly that: a successful publish followed by a 0-byte log).
  //
  gBS->SetTimer (mPollEvent, TimerPeriodic, EFI_TIMER_PERIOD_MILLISECONDS (FB_POLL_MS));
  Print (L"fastboot: poll timer re-armed\n");

  return mVolumeReady;
}

VOID
FairladyFastbootSetResident (
  IN FAIRLADY_LIVE_MAILBOX  *Live,
  IN UINT64                 FbBase,
  IN UINT32                 FbWidth,
  IN UINT32                 FbHeight,
  IN UINT32                 FbRowBytes
  )
{
  mLiveMailbox = Live;
  mResidentFbBase = FbBase;
  mResidentFbWidth = FbWidth;
  mResidentFbHeight = FbHeight;
  mResidentFbRowBytes = FbRowBytes;
  mResidentFreq = FairladyResidentReadCntfrq ();
  mResidentStartCnt = FairladyResidentReadCntpct ();
  mResidentIrqMasked = FALSE;
  mResidentMode = TRUE;
}

VOID
FairladyFastbootResidentLoop (
  VOID
  )
{
  UINT64  Start;
  UINT64  Freq;
  UINT64  Deadline;

  if (mPollEvent != NULL) {
    gBS->SetTimer (mPollEvent, TimerCancel, 0);
  }

  Freq = (mResidentFreq != 0) ? mResidentFreq : FairladyResidentReadCntfrq ();
  if (Freq == 0) {
    Freq = 19200000ULL;
  }

  mResidentFreq = Freq;
  Start = (mResidentStartCnt != 0) ? mResidentStartCnt : FairladyResidentReadCntpct ();
  mResidentStartCnt = Start;
  Deadline = Start + (24ULL * Freq);

  for (;;) {
    FbPoll (NULL, NULL);
    if (!mResidentIrqMasked && (FairladyResidentReadCntpct () >= Deadline)) {
      //
      // Mirror the Ace5 loader: after 24 s of UEFI interrupt-assisted logging,
      // stop taking UEFI IRQs on CPU0 while XNU owns the GIC distributor.
      // HandleEvent() keeps polling the controller for USB fastboot commands.
      //
      UINT64  Zero;
      Zero = 0;
      __asm__ volatile ("msr s3_0_c12_c12_7, %0" :: "r" (Zero) : "memory"); // ICC_IGRPEN1_EL1
      __asm__ volatile ("msr s3_0_c12_c12_6, %0" :: "r" (Zero) : "memory"); // ICC_IGRPEN0_EL1
      __asm__ volatile ("isb" ::: "memory");
      __asm__ volatile ("msr daifset, #0xf" ::: "memory");
      mResidentIrqMasked = TRUE;
    }

    ResidentDelayUs (2000);
  }
}
