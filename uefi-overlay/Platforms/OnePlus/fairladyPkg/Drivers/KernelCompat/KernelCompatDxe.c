/** @file
  Diagnostic KernelInterface compatibility provider for fairlady bring-up.

  The stock SchedulerInterface HOB is normally built by PlatformPeiLib from
  the preserved 0xC6800000 UEFI prefix. When that path cannot find the stock
  prefix, EnvDxeEnhanced and SmemDxe fail their KernelInterfaceLib constructors
  because gEfiKernelProtocolGuid / gEfiSchedulerInterfaceHobGuid is missing.

  This driver installs a diagnostic gEfiKernelProtocolGuid object ahead of
  EnvDxeEnhanced (APRIORI order). v2 populates every sub-interface table with
  valid non-NULL no-op AArch64 stubs so later DXE drivers do not fault on a
  missing sub-interface pointer. It is a diagnostic stop-gap only, not a
  substitute for the vendor scheduler: no real threads, timers, interrupts,
  locks, events, semaphores, watchdog petting, or power-transition callbacks
  are provided.
**/

#include <Uefi.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/DebugLib.h>
#include <Library/BaseLib.h>
#include <Protocol/EFIKernelInterface.h>
#include <Protocol/EFISmem.h>
#include <IndustryStandard/PeImage.h>

STATIC UINT64 mDummyLockHandle;
STATIC UINT64 mDummyEventStorage[8];
STATIC UINT64 mDummyMutexStorage[8];
STATIC UINT64 mDummySemaphoreStorage[8];
STATIC UINT64 mDummySpinlockStorage[8];
STATIC UINT64 mDummyThreadStorage[8];
STATIC UINT64 mDummyTimerStorage[8];
STATIC UINT8  mDummyUnsafeStack[4096];
STATIC VOID  *mDummyUnsafeSp = mDummyUnsafeStack;
STATIC CpuSchedStats mZeroCpuSchedStats;
STATIC ThreadStats    mZeroThreadStats;

STATIC
EFI_STATUS
EFIAPI
KernelCompatReservedNoop (
  VOID
  )
{
  return EFI_SUCCESS;
}

/* InterruptIntf */
STATIC VOID EFIAPI KernelCompatRegisterIntrHandler (
  IN UINT32 Vector,
  IN IntrHandler Handler,
  IN VOID *Arg
  )
{
  (VOID)Vector;
  (VOID)Handler;
  (VOID)Arg;
}

STATIC KStatus EFIAPI KernelCompatMaskInterrupt (IN UINT32 Vector)
{
  (VOID)Vector;
  return NO_ERROR;
}

STATIC KStatus EFIAPI KernelCompatUnmaskInterrupt (IN UINT32 Vector)
{
  (VOID)Vector;
  return NO_ERROR;
}

STATIC KStatus EFIAPI KernelCompatConfigureInterrupt (
  IN UINT32 Vector,
  IN enum IntrConfig Config,
  IN VOID *Arg
  )
{
  (VOID)Vector;
  (VOID)Config;
  (VOID)Arg;
  return NO_ERROR;
}

/* EventIntf */
STATIC Event * EFIAPI KernelCompatEventInit (
  IN UINT64 Id,
  IN _Bool Initial,
  IN UINT32 Flags
  )
{
  (VOID)Id;
  (VOID)Initial;
  (VOID)Flags;
  return (Event *)mDummyEventStorage;
}

STATIC VOID EFIAPI KernelCompatEventDestroy (IN Event *Evt)
{
  (VOID)Evt;
}

STATIC _Bool EFIAPI KernelCompatEventInitialized (IN Event *Evt)
{
  (VOID)Evt;
  return 1;
}

STATIC KStatus EFIAPI KernelCompatEventWait (IN Event *Evt)
{
  (VOID)Evt;
  return NO_ERROR;
}

STATIC KStatus EFIAPI KernelCompatEventWaitTimeout (
  IN Event *Evt,
  IN TimeDuration Duration
  )
{
  (VOID)Evt;
  (VOID)Duration;
  return NO_ERROR;
}

STATIC KStatus EFIAPI KernelCompatEventSignal (
  IN Event *Evt,
  IN _Bool Reschedule
  )
{
  (VOID)Evt;
  (VOID)Reschedule;
  return NO_ERROR;
}

STATIC KStatus EFIAPI KernelCompatEventUnsignal (IN Event *Evt)
{
  (VOID)Evt;
  return NO_ERROR;
}

STATIC _Bool EFIAPI KernelCompatEventGetSignalState (IN Event *Evt)
{
  (VOID)Evt;
  return 1;
}

/* MutexIntf */
STATIC Mutex * EFIAPI KernelCompatMutexInit (IN UINT64 Id)
{
  (VOID)Id;
  return (Mutex *)mDummyMutexStorage;
}

STATIC VOID EFIAPI KernelCompatMutexDestroy (IN Mutex *Mtx)
{
  (VOID)Mtx;
}

STATIC KStatus EFIAPI KernelCompatMutexAcquire (IN Mutex *Mtx)
{
  (VOID)Mtx;
  return NO_ERROR;
}

STATIC KStatus EFIAPI KernelCompatMutexAcquireTimeout (
  IN Mutex *Mtx,
  IN TimeDuration Duration
  )
{
  (VOID)Mtx;
  (VOID)Duration;
  return NO_ERROR;
}

STATIC KStatus EFIAPI KernelCompatMutexRelease (IN Mutex *Mtx)
{
  (VOID)Mtx;
  return NO_ERROR;
}

STATIC _Bool EFIAPI KernelCompatIsMutexHeld (IN Mutex *Mtx)
{
  (VOID)Mtx;
  return 1;
}

/* SemIntf */
STATIC Semaphore * EFIAPI KernelCompatSemInit (
  IN UINT64 Id,
  IN UINT32 Cnt
  )
{
  (VOID)Id;
  (VOID)Cnt;
  return (Semaphore *)mDummySemaphoreStorage;
}

STATIC VOID EFIAPI KernelCompatSemDestroy (IN Semaphore *Sem)
{
  (VOID)Sem;
}

STATIC INT32 EFIAPI KernelCompatSemPost (
  IN Semaphore *Sem,
  IN _Bool Resched
  )
{
  (VOID)Sem;
  (VOID)Resched;
  return 0;
}

STATIC KStatus EFIAPI KernelCompatSemWait (IN Semaphore *Sem)
{
  (VOID)Sem;
  return NO_ERROR;
}

STATIC KStatus EFIAPI KernelCompatSemTryWait (IN Semaphore *Sem)
{
  (VOID)Sem;
  return NO_ERROR;
}

STATIC KStatus EFIAPI KernelCompatSemTimedWait (
  IN Semaphore *Sem,
  IN TimeDuration Duration
  )
{
  (VOID)Sem;
  (VOID)Duration;
  return NO_ERROR;
}

/* SpinlockIntf */
STATIC Spinlock * EFIAPI KernelCompatSpinLockInit (IN UINT64 Id)
{
  (VOID)Id;
  return (Spinlock *)mDummySpinlockStorage;
}

STATIC _Bool EFIAPI KernelCompatSpinLockHeld (IN Spinlock *Lock)
{
  (VOID)Lock;
  return 1;
}

STATIC INTN EFIAPI KernelCompatSpinTryLock (IN Spinlock *Lock)
{
  (VOID)Lock;
  return 1;
}

STATIC VOID EFIAPI KernelCompatSpinLock (IN Spinlock *Lock)
{
  (VOID)Lock;
}

STATIC VOID EFIAPI KernelCompatSpinUnlock (IN Spinlock *Lock)
{
  (VOID)Lock;
}

/* ThreadIntf */
STATIC Thread * EFIAPI KernelCompatThreadCreate (
  IN const char *Name,
  IN ThreadStartRoutine EntryPoint,
  IN VOID *Arg,
  IN INT32 Priority,
  IN UINTN StackSize
  )
{
  (VOID)Name;
  (VOID)EntryPoint;
  (VOID)Arg;
  (VOID)Priority;
  (VOID)StackSize;
  return (Thread *)mDummyThreadStorage;
}

STATIC KStatus EFIAPI KernelCompatThreadResume (IN Thread *Thr)
{
  (VOID)Thr;
  return NO_ERROR;
}

STATIC VOID EFIAPI KernelCompatThreadExit (IN INT32 RetCode)
{
  (VOID)RetCode;
}

STATIC Thread * EFIAPI KernelCompatGetCurrentThread (VOID)
{
  return (Thread *)mDummyThreadStorage;
}

STATIC INT32 EFIAPI KernelCompatThreadGetCurrCpu (IN Thread *Thr)
{
  (VOID)Thr;
  return 0;
}

STATIC INT32 EFIAPI KernelCompatThreadGetPinnedCpu (IN Thread *Thr)
{
  (VOID)Thr;
  return 0;
}

STATIC VOID EFIAPI KernelCompatThreadSetPinnedCpu (
  IN Thread *Thr,
  IN INT32 Cpu
  )
{
  (VOID)Thr;
  (VOID)Cpu;
}

STATIC VOID EFIAPI KernelCompatThreadSetName (IN const char *Name)
{
  (VOID)Name;
}

STATIC VOID EFIAPI KernelCompatThreadSetPriority (IN INT32 Priority)
{
  (VOID)Priority;
}

STATIC VOID EFIAPI KernelCompatThreadSleep (IN TimeDuration Delay)
{
  (VOID)Delay;
}

STATIC KStatus EFIAPI KernelCompatThreadDetach (IN Thread *Thr)
{
  (VOID)Thr;
  return NO_ERROR;
}

STATIC KStatus EFIAPI KernelCompatThreadJoin (
  IN Thread *Thr,
  IN INT32 *RetCode,
  IN TimeDuration Timeout
  )
{
  (VOID)Thr;
  (VOID)RetCode;
  (VOID)Timeout;
  return NO_ERROR;
}

STATIC KStatus EFIAPI KernelCompatThreadDetachAndResume (IN Thread *Thr)
{
  (VOID)Thr;
  return NO_ERROR;
}

STATIC UINT64 EFIAPI KernelCompatThreadGetTimeStamp (VOID)
{
  return 0;
}

STATIC ThreadStats * EFIAPI KernelCompatThreadGetStats (
  IN Thread *Thr,
  IN ThreadStats *Tsp
  )
{
  (VOID)Thr;
  if (Tsp == NULL) {
    return &mZeroThreadStats;
  }
  *Tsp = mZeroThreadStats;
  return Tsp;
}

STATIC VOID ** EFIAPI KernelCompatThreadGetUnsafeSPCurrent (IN Thread *Thr)
{
  (VOID)Thr;
  return &mDummyUnsafeSp;
}

STATIC VOID * EFIAPI KernelCompatThreadGetUnsafeSPBase (IN Thread *Thr)
{
  (VOID)Thr;
  return mDummyUnsafeStack;
}

STATIC KStatus EFIAPI KernelCompatThreadSetUnsafeSP (
  IN Thread *Thr,
  IN ThrUnsafeStackIntf *Stack
  )
{
  (VOID)Thr;
  (VOID)Stack;
  return NO_ERROR;
}

STATIC UINT64 EFIAPI KernelCompatThreadGetUnsafeStackPaddingSize (VOID)
{
  return 0;
}

/* TimerIntf */
STATIC Timer * EFIAPI KernelCompatTimerInit (VOID)
{
  return (Timer *)mDummyTimerStorage;
}

STATIC VOID EFIAPI KernelCompatTimerSetOneshot (
  IN Timer *Tmr,
  IN TimeDuration Delay,
  IN TimerCallback Cb,
  IN VOID *Arg
  )
{
  (VOID)Tmr;
  (VOID)Delay;
  (VOID)Cb;
  (VOID)Arg;
}

STATIC VOID EFIAPI KernelCompatTimerSetPeriodic (
  IN Timer *Tmr,
  IN TimeDuration Period,
  IN TimerCallback Cb,
  IN VOID *Arg
  )
{
  (VOID)Tmr;
  (VOID)Period;
  (VOID)Cb;
  (VOID)Arg;
}

STATIC VOID EFIAPI KernelCompatTimerCancel (IN Timer *Tmr)
{
  (VOID)Tmr;
}

/* MpCpuIntf */
STATIC UINT32 EFIAPI KernelCompatMpcoreGetMaxCpuCount (VOID)
{
  return 1;
}

STATIC UINT32 EFIAPI KernelCompatMpcoreGetAvailCpuCount (VOID)
{
  return 1;
}

STATIC UINT32 EFIAPI KernelCompatMpcoreInitDeferredCores (IN UINT32 CpuMask)
{
  (VOID)CpuMask;
  return 0;
}

STATIC UINT32 EFIAPI KernelCompatMpcoreGetCurrCpu (VOID)
{
  return 0;
}

STATIC UINT32 EFIAPI KernelCompatMpcoreIsCpuActive (IN UINT32 Cpu)
{
  return (Cpu == 0) ? 1U : 0U;
}

STATIC UINT32 EFIAPI KernelCompatMpcoreGetActiveMask (VOID)
{
  return 1;
}

STATIC UINT32 EFIAPI KernelCompatMpcoreGetOnlineMask (VOID)
{
  return 1;
}

STATIC VOID EFIAPI KernelCompatMpcoreShutdownScheduler (VOID)
{
}

STATIC VOID EFIAPI KernelCompatMpcorePowerOffCpu (IN UINT32 CpuMask)
{
  (VOID)CpuMask;
}

STATIC VOID EFIAPI KernelCompatMpcorePowerOnCpu (IN UINT32 CpuMask)
{
  (VOID)CpuMask;
}

STATIC INT32 EFIAPI KernelCompatMpcoreSleepCpu (IN UINT64 DurationMs)
{
  (VOID)DurationMs;
  return 0;
}

STATIC EFI_STATUS EFIAPI KernelCompatRegisterPwrTransitionNotify (
  IN PwrTxnNotifyFn CbFn,
  IN VOID *Arg
  )
{
  (VOID)CbFn;
  (VOID)Arg;
  return EFI_SUCCESS;
}

STATIC EFI_STATUS EFIAPI KernelCompatUnRegisterPwrTransitionNotify (
  IN PwrTxnNotifyFn CbFn
  )
{
  (VOID)CbFn;
  return EFI_SUCCESS;
}

STATIC CpuSchedStats * EFIAPI KernelCompatMpcoreGetCpuSchedStats (
  IN UINT32 Cpu,
  IN CpuSchedStats *Csp
  )
{
  (VOID)Cpu;
  if (Csp == NULL) {
    return &mZeroCpuSchedStats;
  }
  *Csp = mZeroCpuSchedStats;
  return Csp;
}

/* WDogIntf (existing implementation retained) */
STATIC
EFI_STATUS
EFIAPI
KernelCompatWdogEnable (
  VOID
  )
{
  return EFI_SUCCESS;
}

STATIC
VOID
EFIAPI
KernelCompatWdogDisable (
  VOID
  )
{
}

STATIC
EFI_STATUS
EFIAPI
KernelCompatWdogSetBiteTimeout (
  IN UINT32 Timeoutms
  )
{
  (VOID)Timeoutms;
  return EFI_SUCCESS;
}

STATIC
VOID
EFIAPI
KernelCompatWdogForcePet (
  VOID
  )
{
}

STATIC
VOID
EFIAPI
KernelCompatWdogForceBite (
  VOID
  )
{
}

STATIC
EFI_STATUS
EFIAPI
KernelCompatWdogSetPetTimerPeriod (
  IN UINT32 Timeoutms
  )
{
  (VOID)Timeoutms;
  return EFI_SUCCESS;
}

/* LockIntf (existing implementation retained) */
STATIC
EFI_STATUS
EFIAPI
KernelCompatInitLock (
  IN  CONST CHAR8       *LockStrID,
  OUT LockHandle       **LockHandlePtr
  )
{
  (VOID)LockStrID;
  if (LockHandlePtr == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  *LockHandlePtr = (LockHandle *)&mDummyLockHandle;
  return EFI_SUCCESS;
}

STATIC
VOID
EFIAPI
KernelCompatDestroyLock (
  IN LockHandle *Handle
  )
{
  (VOID)Handle;
}

STATIC
VOID
EFIAPI
KernelCompatAcquireLock (
  IN LockHandle *Handle
  )
{
  (VOID)Handle;
}

STATIC
VOID
EFIAPI
KernelCompatReleaseLock (
  IN LockHandle *Handle
  )
{
  (VOID)Handle;
}

STATIC
UINT32
EFIAPI
KernelCompatGetLibVersion (
  VOID
  )
{
  return EFI_KERNEL_PROTOCOL_VERSION;
}

STATIC InterruptIntf mInterruptIntf = {
  KernelCompatRegisterIntrHandler,
  KernelCompatMaskInterrupt,
  KernelCompatUnmaskInterrupt,
  KernelCompatConfigureInterrupt
};

STATIC EventIntf mEventIntf = {
  KernelCompatEventInit,
  KernelCompatEventDestroy,
  KernelCompatEventInitialized,
  KernelCompatEventWait,
  KernelCompatEventWaitTimeout,
  KernelCompatEventSignal,
  KernelCompatEventUnsignal,
  KernelCompatEventGetSignalState
};

STATIC MutexIntf mMutexIntf = {
  KernelCompatMutexInit,
  KernelCompatMutexDestroy,
  KernelCompatMutexAcquire,
  KernelCompatMutexAcquireTimeout,
  KernelCompatMutexRelease,
  KernelCompatIsMutexHeld
};

STATIC SemIntf mSemIntf = {
  KernelCompatSemInit,
  KernelCompatSemDestroy,
  KernelCompatSemPost,
  KernelCompatSemWait,
  KernelCompatSemTryWait,
  KernelCompatSemTimedWait
};

STATIC SpinlockIntf mSpinlockIntf = {
  KernelCompatSpinLockInit,
  KernelCompatSpinLockHeld,
  KernelCompatSpinTryLock,
  KernelCompatSpinLock,
  KernelCompatSpinUnlock
};

STATIC ThreadIntf mThreadIntf = {
  KernelCompatThreadCreate,
  KernelCompatThreadResume,
  KernelCompatThreadExit,
  KernelCompatGetCurrentThread,
  KernelCompatThreadGetCurrCpu,
  KernelCompatThreadGetPinnedCpu,
  (VOID *)(UINTN)KernelCompatReservedNoop,
  KernelCompatThreadSetPinnedCpu,
  KernelCompatThreadSetName,
  KernelCompatThreadSetPriority,
  KernelCompatThreadSleep,
  KernelCompatThreadDetach,
  KernelCompatThreadJoin,
  KernelCompatThreadDetachAndResume,
  (VOID *)(UINTN)KernelCompatReservedNoop,
  (VOID *)(UINTN)KernelCompatReservedNoop,
  (VOID *)(UINTN)KernelCompatReservedNoop,
  (VOID *)(UINTN)KernelCompatReservedNoop,
  KernelCompatThreadGetTimeStamp,
  KernelCompatThreadGetStats,
  KernelCompatThreadGetUnsafeSPCurrent,
  KernelCompatThreadGetUnsafeSPBase,
  KernelCompatThreadSetUnsafeSP,
  KernelCompatThreadGetUnsafeStackPaddingSize
};

STATIC TimerIntf mTimerIntf = {
  KernelCompatTimerInit,
  KernelCompatTimerSetOneshot,
  KernelCompatTimerSetPeriodic,
  KernelCompatTimerCancel
};

STATIC MpCpuIntf mMpCpuIntf = {
  KernelCompatMpcoreGetMaxCpuCount,
  KernelCompatMpcoreGetAvailCpuCount,
  KernelCompatMpcoreInitDeferredCores,
  KernelCompatMpcoreGetCurrCpu,
  KernelCompatMpcoreIsCpuActive,
  KernelCompatMpcoreGetActiveMask,
  KernelCompatMpcoreGetOnlineMask,
  KernelCompatMpcoreShutdownScheduler,
  KernelCompatMpcorePowerOffCpu,
  KernelCompatMpcorePowerOnCpu,
  KernelCompatMpcoreSleepCpu,
  KernelCompatRegisterPwrTransitionNotify,
  KernelCompatUnRegisterPwrTransitionNotify,
  KernelCompatMpcoreGetCpuSchedStats
};

STATIC WDogIntf mWdogIntf = {
  KernelCompatWdogEnable,
  KernelCompatWdogDisable,
  KernelCompatWdogSetBiteTimeout,
  KernelCompatWdogForcePet,
  KernelCompatWdogForceBite,
  KernelCompatWdogSetPetTimerPeriod
};

STATIC LockIntf mLockIntf = {
  KernelCompatInitLock,
  KernelCompatInitLock,
  KernelCompatDestroyLock,
  KernelCompatAcquireLock,
  KernelCompatReleaseLock
};

STATIC EFI_KERNEL_PROTOCOL mKernelCompatProtocol = {
  EFI_KERNEL_PROTOCOL_VERSION,
  &mInterruptIntf,       /* Interrupt */
  &mTimerIntf,           /* Timer */
  &mThreadIntf,          /* Thread */
  &mEventIntf,           /* Event */
  &mMutexIntf,           /* Mutex */
  &mSemIntf,             /* Sem */
  &mSpinlockIntf,        /* Spinlock */
  &mMpCpuIntf,           /* MpCpu */
  &mWdogIntf,            /* WDog */
  KernelCompatGetLibVersion,
  &mLockIntf             /* Lock */
};

//
// Diagnostic v5: DtbExtension (GUID 0389b776-625f-11eb-83be-c741a913de34)
// path-schema compatibility hook. EnvDxeEnhanced copies the stock 0x150-byte
// vtable into its own .data and installs it after KernelCompatDxe. The
// fairlady/infiniti ClockDxe asks for flat paths such as
//   /soc/clock-controller@1760000
//   /soc/cesta@9549e00
// while the runtime Kaanapali post-ddr DTB from BootSharedImemCookie uses
//   /soc/clock-controllers/clock-controller@1760000
//   /soc/cesta/cesta@9549e00
// The hook keeps the original method +0x30, tries it first, and retries with
// the nested path when the flat path is not found. It only aliases lookup
// paths; it does not rewrite the DTB or modify any vendor PE32.
//
#define DTB_EXT_GET_NODE_HANDLE_OFFSET 0x30
#define DTB_EXT_GET_NODE_HANDLE_INDEX  (DTB_EXT_GET_NODE_HANDLE_OFFSET / sizeof (UINT64))

typedef
INT32
(EFIAPI *DTB_EXT_GET_NODE_HANDLE_FN)(
  IN OUT VOID        *NodeHandle,
  IN CONST CHAR8     *Path
  );

STATIC EFI_GUID mDtbExtensionProtocolGuid = {
  0x0389B776,
  0x625F,
  0x11EB,
  { 0x83, 0xBE, 0xC7, 0x41, 0xA9, 0x13, 0xDE, 0x34 }
};

STATIC DTB_EXT_GET_NODE_HANDLE_FN mOriginalDtbGetNodeHandle;
STATIC BOOLEAN                   mDtbCompatPatched;
STATIC EFI_EVENT                 mDtbNotifyEvent;
STATIC VOID                     *mDtbNotifyRegistration;

STATIC
BOOLEAN
AsciiStartsWith (
  IN CONST CHAR8 *Text,
  IN CONST CHAR8 *Prefix
  )
{
  if (Text == NULL || Prefix == NULL) {
    return FALSE;
  }
  while (*Prefix != '\0') {
    if (*Text != *Prefix) {
      return FALSE;
    }
    Text++;
    Prefix++;
  }
  return TRUE;
}

STATIC
UINTN
AsciiLength (
  IN CONST CHAR8 *Text
  )
{
  UINTN Length;

  Length = 0;
  if (Text == NULL) {
    return 0;
  }
  while (Text[Length] != '\0') {
    Length++;
  }
  return Length;
}

STATIC
BOOLEAN
BuildDtbAliasPath (
  IN  CONST CHAR8 *Path,
  OUT CHAR8       *AliasPath,
  IN  UINTN       AliasPathSize
  )
{
  CONST CHAR8 *Prefix;
  CONST CHAR8 *Suffix;
  UINTN       PrefixLength;
  UINTN       SuffixLength;
  UINTN       Index;

  if (AsciiStartsWith (Path, "/soc/clock-controller@")) {
    Prefix = "/soc/clock-controllers/clock-controller@";
    Suffix = Path + sizeof ("/soc/clock-controller@") - 1;
  } else if (AsciiStartsWith (Path, "/soc/cesta@")) {
    Prefix = "/soc/cesta/cesta@";
    Suffix = Path + sizeof ("/soc/cesta@") - 1;
  } else {
    return FALSE;
  }

  PrefixLength = AsciiLength (Prefix);
  SuffixLength = AsciiLength (Suffix);
  if (PrefixLength + SuffixLength + 1 > AliasPathSize) {
    return FALSE;
  }

  for (Index = 0; Index < PrefixLength; Index++) {
    AliasPath[Index] = Prefix[Index];
  }
  for (Index = 0; Index <= SuffixLength; Index++) {
    AliasPath[PrefixLength + Index] = Suffix[Index];
  }
  return TRUE;
}

STATIC
INT32
EFIAPI
DtbCompatGetNodeHandle (
  IN OUT VOID        *NodeHandle,
  IN CONST CHAR8     *Path
  )
{
  INT32 OriginalStatus;
  INT32 AliasStatus;
  CHAR8 AliasPath[192];

  if (mOriginalDtbGetNodeHandle == NULL) {
    return -0x3E8;
  }

  OriginalStatus = mOriginalDtbGetNodeHandle (NodeHandle, Path);
  if (OriginalStatus == 0 || Path == NULL) {
    return OriginalStatus;
  }

  if (!BuildDtbAliasPath (Path, AliasPath, sizeof (AliasPath))) {
    return OriginalStatus;
  }

  AliasStatus = mOriginalDtbGetNodeHandle (NodeHandle, AliasPath);
  DEBUG ((
    DEBUG_ERROR,
    "DtbCompat: alias rc=%d orig_rc=%d '%a' -> '%a'\n",
    AliasStatus,
    OriginalStatus,
    Path,
    AliasPath
    ));
  return AliasStatus;
}

STATIC
VOID
EFIAPI
DtbCompatNotify (
  IN EFI_EVENT Event,
  IN VOID      *Context
  )
{
  EFI_STATUS Status;
  VOID       *Interface;
  UINT64     *Vtable;
  UINTN      OriginalMethod;

  (VOID)Event;
  (VOID)Context;

  if (mDtbCompatPatched) {
    return;
  }

  Interface = NULL;
  Status = gBS->LocateProtocol (&mDtbExtensionProtocolGuid, NULL, &Interface);
  if (EFI_ERROR (Status) || Interface == NULL) {
    return;
  }

  Vtable = (UINT64 *)Interface;
  OriginalMethod = Vtable[DTB_EXT_GET_NODE_HANDLE_INDEX];
  if (OriginalMethod == 0) {
    return;
  }
  if (OriginalMethod == (UINTN)DtbCompatGetNodeHandle) {
    mDtbCompatPatched = TRUE;
    return;
  }

  mOriginalDtbGetNodeHandle = (DTB_EXT_GET_NODE_HANDLE_FN)OriginalMethod;
  Vtable[DTB_EXT_GET_NODE_HANDLE_INDEX] = (UINT64)(UINTN)DtbCompatGetNodeHandle;
  mDtbCompatPatched = TRUE;
  DEBUG ((
    DEBUG_ERROR,
    "DtbCompat: hooked DtbExtension +0x30 iface=0x%p orig=0x%p wrapper=0x%p\n",
    Interface,
    (VOID *)OriginalMethod,
    (VOID *)DtbCompatGetNodeHandle
    ));
}

//
// Diagnostic v7 transition: gEfiSMEMProtocolGuid alloc/get wrapper.
// Capture v7b confirmed SmemDxe state=3, max_item=0x2A6, vtab_rva=0x6B30,
// host=0 (primary), ptab_count=8; OplusProject item 0x87 returns Success+NULL.
// This transition returns a zero-initialized static 0x200-byte backing for
// item 0x87 from Alloc and Get, so Init_Ocdt_Smem takes its success path.
// SmemDxe RVA 0x146C (protocol +0x8) always writes the allocator result to
// the output pointer and returns EFI_SUCCESS, even when the legacy allocator
// returned NULL. OplusProject.efi Init_Ocdt_Smem then calls memset(NULL).
// We patch only the runtime protocol table's AllocFunc pointer, log SmemDxe
// state on an EFI_SUCCESS+NULL return, and turn that impossible combination
// into EFI_OUT_OF_RESOURCES so the caller takes its error path. No vendor
// PE32 file is modified.
//
#define SMEM_DXE_DATA_PAGE_OFFSET   0x8000
#define SMEM_DXE_ALLOC_VTABLE_OFFSET 0x210
#define SMEM_DXE_SMEM_BASE_OFFSET   0x1F0
#define SMEM_DXE_SMEM_SIZE_OFFSET   0x200
#define SMEM_DXE_MAX_ITEM_OFFSET    0x208
#define SMEM_DXE_HOST_ID_OFFSET     0x20A
#define SMEM_DXE_STATE_OFFSET       0x218
#define SMEM_DXE_HOST_IDX_OFFSET    0x228
#define SMEM_DXE_PTAB_COUNT_OFFSET  0x22C
#define SMEM_DXE_PTAB_PTR_OFFSET    0x230
#define SMEM_DXE_INTERFACE_OFFSET   0x8098

STATIC EFI_SMEM_ALLOCATE_ITEM  mOriginalSmemAlloc;
STATIC EFI_SMEM_GET_ITEM_ADDR  mOriginalSmemGetFunc;
STATIC EFI_SMEM_PROTOCOL       *mSmemProtocolHooked;
STATIC BOOLEAN                 mSmemCompatHooked;
STATIC BOOLEAN                 mSmemCompatInAlloc;
STATIC BOOLEAN                 mSmemCompatInGet;
STATIC EFI_EVENT               mSmemNotifyEvent;
STATIC VOID                    *mSmemNotifyRegistration;

//
// Transition v7: zero-initialized safe backing for OplusProject item 0x87
// (Alloc requests 0x88 bytes; Init_Ocdt_Smem immediately memsets/copies 0x88
// bytes, then GetFunc returns this pointer to be cached at [base+0x9BE0]).
//
STATIC UINT8                   mSmemCompatSafeOcdt[0x200] = { 0 };

STATIC
UINT8 *
SmemCompatFindImageBase (
  IN EFI_SMEM_PROTOCOL *Protocol
  )
{
  UINTN                   Address;
  UINT8                   *Candidate;
  EFI_IMAGE_DOS_HEADER    *DosHeader;
  EFI_IMAGE_NT_HEADERS64  *NtHeader;

  Address = (UINTN)Protocol;
  if (Address < 0x10000) {
    return NULL;
  }

  //
  // SmemDxe installs its EFI_SMEM_PROTOCOL structure at image RVA 0x8098.
  // Derive the page-aligned image base from that known layout and validate
  // the PE headers before reading any module-relative state.
  //
  Candidate = (UINT8 *)((Address & ~(UINTN)0xFFF) - (SMEM_DXE_INTERFACE_OFFSET & ~(UINTN)0xFFF));
  DosHeader = (EFI_IMAGE_DOS_HEADER *)Candidate;
  if (DosHeader->e_magic != EFI_IMAGE_DOS_SIGNATURE) {
    return NULL;
  }
  if ((DosHeader->e_lfanew < sizeof (EFI_IMAGE_DOS_HEADER)) ||
      (DosHeader->e_lfanew > 0x1000)) {
    return NULL;
  }

  NtHeader = (EFI_IMAGE_NT_HEADERS64 *)(Candidate + DosHeader->e_lfanew);
  if ((NtHeader->Signature != EFI_IMAGE_NT_SIGNATURE) ||
      (NtHeader->FileHeader.Machine != IMAGE_FILE_MACHINE_ARM64)) {
    return NULL;
  }
  return Candidate;
}

STATIC
VOID
SmemCompatDumpState (
  IN EFI_SMEM_PROTOCOL *Protocol
  )
{
  UINT8   *Base;
  UINT8   *Data;
  UINT64  Vtable;
  UINT64  SmemBase;
  UINT64  PtabPtr;
  UINT64  Entry0;
  UINT32  SmemSize;
  UINT32  HostIdx;
  UINT32  PtabCount;
  UINT32  VtableRva;
  UINT16  MaxItem;
  UINT16  HostId;
  UINT64  Delta;
  UINT32  *Header;

  Base = SmemCompatFindImageBase (Protocol);
  if (Base == NULL) {
    DEBUG ((
      DEBUG_ERROR,
      "SmemCompat: could not derive SmemDxe base from iface=0x%p\n",
      Protocol
      ));
    return;
  }

  Data     = Base + SMEM_DXE_DATA_PAGE_OFFSET;
  Vtable   = *(UINT64 *)(Data + SMEM_DXE_ALLOC_VTABLE_OFFSET);
  SmemBase = *(UINT64 *)(Data + SMEM_DXE_SMEM_BASE_OFFSET);
  SmemSize = *(UINT32 *)(Data + SMEM_DXE_SMEM_SIZE_OFFSET);
  MaxItem  = *(UINT16 *)(Data + SMEM_DXE_MAX_ITEM_OFFSET);
  HostId   = *(UINT16 *)(Data + SMEM_DXE_HOST_ID_OFFSET);
  HostIdx  = *(UINT32 *)(Data + SMEM_DXE_HOST_IDX_OFFSET);
  PtabCount = *(UINT32 *)(Data + SMEM_DXE_PTAB_COUNT_OFFSET);
  PtabPtr   = *(UINT64 *)(Data + SMEM_DXE_PTAB_PTR_OFFSET);

  VtableRva = 0xFFFFFFFFU;
  if (Vtable >= (UINT64)(UINTN)Base) {
    Delta = Vtable - (UINT64)(UINTN)Base;
    if (Delta < 0x100000) {
      VtableRva = (UINT32)Delta;
    }
  }

  DEBUG ((
    DEBUG_ERROR,
    "SmemCompat: base=0x%p state=%d max_item=0x%x vtab_rva=0x%x smem_base=0x%p smem_size=0x%x host=0x%x host_idx=%u ptab_count=%u ptab=0x%p\n",
    (VOID *)Base,
    *(INT32 *)(Data + SMEM_DXE_STATE_OFFSET),
    MaxItem,
    VtableRva,
    (VOID *)(UINTN)SmemBase,
    SmemSize,
    HostId,
    HostIdx,
    PtabCount,
    (VOID *)(UINTN)PtabPtr
    ));

  if ((PtabCount > 0) && (PtabPtr != 0) && (SmemBase != 0) && (SmemSize >= 0x20)) {
    Entry0 = *(UINT64 *)(UINTN)PtabPtr;
    if ((Entry0 >= SmemBase) && ((Entry0 - SmemBase) + 0x20 <= SmemSize)) {
      Header = (UINT32 *)(UINTN)Entry0;
      DEBUG ((
        DEBUG_ERROR,
        "SmemCompat: ptab0 hdr=0x%p h0=0x%x h1=0x%x dw0=0x%x dw1=0x%x dw2=0x%x dw3=0x%x dw4=0x%x dw5=0x%x\n",
        (VOID *)(UINTN)Entry0,
        *(UINT16 *)(UINTN)(PtabPtr + 8),
        *(UINT16 *)(UINTN)(PtabPtr + 0xA),
        Header[0],
        Header[1],
        Header[2],
        Header[3],
        Header[4],
        Header[5]
        ));
    } else {
      DEBUG ((
        DEBUG_ERROR,
        "SmemCompat: ptab0 entry hdr=0x%p outside smem range\n",
        (VOID *)(UINTN)Entry0
        ));
    }
  }
}

STATIC
EFI_STATUS
EFIAPI
SmemCompatAllocateItem (
  IN int          ItemIndex,
  IN unsigned int Size,
  IN void         **pAddr
  )
{
  EFI_STATUS Status;
  VOID       *OutPtr;

  if ((mOriginalSmemAlloc == NULL) || (mSmemProtocolHooked == NULL)) {
    return EFI_DEVICE_ERROR;
  }
  if (mSmemCompatInAlloc) {
    return EFI_DEVICE_ERROR;
  }

  mSmemCompatInAlloc = TRUE;
  Status = mOriginalSmemAlloc (ItemIndex, Size, pAddr);
  mSmemCompatInAlloc = FALSE;

  OutPtr = (pAddr != NULL) ? *pAddr : NULL;
  if ((ItemIndex == 0x87) && (pAddr != NULL) &&
      (Status == EFI_SUCCESS) && (OutPtr == NULL) &&
      (Size <= sizeof (mSmemCompatSafeOcdt))) {
    *pAddr = mSmemCompatSafeOcdt;
    DEBUG ((
      DEBUG_ERROR,
      "SMEMTRANS: op=ALLOC item=0x%x size=0x%x orig_status=%r orig_ptr=0x%p -> safe=0x%p\n",
      ItemIndex,
      Size,
      Status,
      OutPtr,
      (VOID *)mSmemCompatSafeOcdt
      ));
    return EFI_SUCCESS;
  }

  if (ItemIndex == 0x87) {
    DEBUG ((
      DEBUG_ERROR,
      "SMEMTRANS: op=ALLOC item=0x%x size=0x%x status=%r ptr=0x%p (no override)\n",
      ItemIndex,
      Size,
      Status,
      OutPtr
      ));
  }
  return Status;
}

STATIC
EFI_STATUS
EFIAPI
SmemCompatGetItemAddr (
  IN int            ItemIndex,
  IN unsigned int   *Size,
  IN void           **pAddr
  )
{
  EFI_STATUS  Status;
  UINT32      RequestedSize;
  VOID        *OutPtr;

  RequestedSize = (Size != NULL) ? *Size : 0;
  if ((mOriginalSmemGetFunc == NULL) || (mSmemProtocolHooked == NULL)) {
    return EFI_DEVICE_ERROR;
  }
  if (mSmemCompatInGet) {
    return EFI_DEVICE_ERROR;
  }

  mSmemCompatInGet = TRUE;
  Status = mOriginalSmemGetFunc (ItemIndex, Size, pAddr);
  mSmemCompatInGet = FALSE;

  OutPtr = (pAddr != NULL) ? *pAddr : NULL;
  if ((ItemIndex == 0x87) && (pAddr != NULL)) {
    *pAddr = mSmemCompatSafeOcdt;
    if (Size != NULL) {
      *Size = 0x88;
    }
    DEBUG ((
      DEBUG_ERROR,
      "SMEMTRANS: op=GET item=0x%x req_size=0x%x orig_status=%r orig_ptr=0x%p -> safe=0x%p size=0x88\n",
      ItemIndex,
      RequestedSize,
      Status,
      OutPtr,
      (VOID *)mSmemCompatSafeOcdt
      ));
    return EFI_SUCCESS;
  }
  return Status;
}

STATIC
VOID
EFIAPI
SmemCompatNotify (
  IN EFI_EVENT Event,
  IN VOID      *Context
  )
{
  EFI_STATUS        Status;
  VOID              *Interface;
  EFI_SMEM_PROTOCOL *Protocol;

  (VOID)Event;
  (VOID)Context;

  if (mSmemCompatHooked) {
    return;
  }

  Interface = NULL;
  Status = gBS->LocateProtocol (&gEfiSMEMProtocolGuid, NULL, &Interface);
  if (EFI_ERROR (Status) || (Interface == NULL)) {
    return;
  }

  Protocol = (EFI_SMEM_PROTOCOL *)Interface;
  if (Protocol->AllocFunc == NULL) {
    return;
  }
  if (Protocol->AllocFunc == SmemCompatAllocateItem) {
    mSmemCompatHooked = TRUE;
    return;
  }

  mOriginalSmemAlloc = Protocol->AllocFunc;
  mOriginalSmemGetFunc = Protocol->GetFunc;
  mSmemProtocolHooked = Protocol;
  Protocol->AllocFunc = SmemCompatAllocateItem;
  Protocol->GetFunc = SmemCompatGetItemAddr;
  mSmemCompatHooked = TRUE;
  DEBUG ((
    DEBUG_ERROR,
    "SmemCompat: hooked gEfiSMEMProtocolGuid iface=0x%p alloc=0x%p get=0x%p wrappers=0x%p/0x%p\n",
    Interface,
    (VOID *)mOriginalSmemAlloc,
    (VOID *)mOriginalSmemGetFunc,
    (VOID *)SmemCompatAllocateItem,
    (VOID *)SmemCompatGetItemAddr
    ));
  SmemCompatDumpState (Protocol);
}

EFI_STATUS
EFIAPI
KernelCompatDxeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_HANDLE Handle;
  EFI_STATUS Status;

  (VOID)ImageHandle;
  (VOID)SystemTable;

  Handle = NULL;
  Status = gBS->InstallMultipleProtocolInterfaces (
                  &Handle,
                  &gEfiKernelProtocolGuid,
                  &mKernelCompatProtocol,
                  NULL
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "KernelCompatDxe: InstallMultipleProtocolInterfaces failed: %r\n", Status));
    return Status;
  }

  Status = gBS->CreateEvent (
                  EVT_NOTIFY_SIGNAL,
                  TPL_CALLBACK,
                  DtbCompatNotify,
                  NULL,
                  &mDtbNotifyEvent
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "KernelCompatDxe: CreateEvent for DtbCompat failed: %r\n", Status));
  } else {
    Status = gBS->RegisterProtocolNotify (
                    &mDtbExtensionProtocolGuid,
                    mDtbNotifyEvent,
                    &mDtbNotifyRegistration
                    );
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "KernelCompatDxe: RegisterProtocolNotify(DtbExtension) failed: %r\n", Status));
    } else {
      gBS->SignalEvent (mDtbNotifyEvent);
      DEBUG ((DEBUG_ERROR, "DtbCompat: path alias hook armed for 0389b776 +0x30\n"));
    }
  }

  Status = gBS->CreateEvent (
                  EVT_NOTIFY_SIGNAL,
                  TPL_CALLBACK,
                  SmemCompatNotify,
                  NULL,
                  &mSmemNotifyEvent
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "KernelCompatDxe: CreateEvent for SmemCompat failed: %r\n", Status));
  } else {
    Status = gBS->RegisterProtocolNotify (
                    &gEfiSMEMProtocolGuid,
                    mSmemNotifyEvent,
                    &mSmemNotifyRegistration
                    );
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "KernelCompatDxe: RegisterProtocolNotify(SMEM) failed: %r\n", Status));
    } else {
      gBS->SignalEvent (mSmemNotifyEvent);
      DEBUG ((DEBUG_ERROR, "SmemCompat: SMEM alloc hook armed for gEfiSMEMProtocolGuid\n"));
    }
  }

  DEBUG ((DEBUG_INFO, "KernelCompatDxe v2: diagnostic full no-op gEfiKernelProtocolGuid stub installed\n"));
  return EFI_SUCCESS;
}