##
#
#  Copyright (c) 2011 - 2022, ARM Limited. All rights reserved.
#  Copyright (c) 2014, Linaro Limited. All rights reserved.
#  Copyright (c) 2015 - 2020, Intel Corporation. All rights reserved.
#  Copyright (c) 2018, Bingxing Wang. All rights reserved.
#  Copyright (c) Microsoft Corporation.
#
#  SPDX-License-Identifier: BSD-2-Clause-Patent
#
##

################################################################################
#
# fairladyPkg - OnePlus 15T (SM8850)
#
# Derived from Platforms/OnePlus/infinitiPkg (OnePlus 15, SM8850-AC): same SoC, same
# vendor, same UEFI stack, so the include chain, the driver list and the APRIORI/DXE
# ordering carry over unchanged. What does NOT carry over, and must come from a 15T
# firmware package instead of being copied:
#
#   1. FdtBlob/kaanapali-oneplus-fairlady.dtb
#        Device tree: /memory, /reserved-memory, panel timing, UFS, GPIO, PMIC.
#   2. Library/MemoryMapLib/MemoryMapLib.c
#        Reserved-memory layout. The entries currently in it are infiniti's. A map
#        that does not describe this board corrupts the firmware allocator without
#        printing anything: black screen, no log.
#   3. Include/RAW.inc (panel XML) and RawFiles/SecParti.cfg
#        Panel init sequence and the partition table the UFS driver walks.
#
# Binaries/fairlady/ is seeded from Binaries/infiniti/ (same SoC, see
# scripts/fetch-fairlady-binaries.py). That script does not fail silently: it prints
# the exact list of files that still have to be replaced from the device.
#
################################################################################

################################################################################
#
# Defines Section - statements that will be processed to create a Makefile.
#
################################################################################
[Defines]
  PLATFORM_NAME                  = fairlady
  PLATFORM_GUID                  = EA89DD05-76BC-503D-97D2-5BEE456189A4
  PLATFORM_VERSION               = 0.1
  DSC_SPECIFICATION              = 0x00010005
  OUTPUT_DIRECTORY               = Build/fairladyPkg
  SUPPORTED_ARCHITECTURES        = AARCH64
  BUILD_TARGETS                  = RELEASE|DEBUG
  SKUID_IDENTIFIER               = DEFAULT
  FLASH_DEFINITION               = fairladyPkg/fairlady.fdf
  USE_CUSTOM_DISPLAY_DRIVER      = 0

  #
  # 0 = SM8850-AC
  # 1 = SM8850-5-AC
  # 2 = SM8850-1-AD
  #
  SOC_TYPE                       = 0

!include KaanapaliPkg/KaanapaliPkg.dsc.inc

[PcdsFixedAtBuild]
  #
  # DDR Memory
  #
  gArmTokenSpaceGuid.PcdSystemMemoryBase|0x80000000

  #
  # UEFI Stack
  #
  # TODO(fairlady): 0xC6E0D000 is infiniti's stack base; it is the UEFI_Stack entry of
  # that board's MemoryMapLib. Keep it only together with infiniti's map, and move both
  # together once the 15T map is extracted - a stack that lands inside a reserved range
  # looks like random corruption, not like a stack overflow.
  gArmPlatformTokenSpaceGuid.PcdCPUCoresStackBase|0xC6E0D000
  gArmPlatformTokenSpaceGuid.PcdCPUCorePrimaryStackSize|0x40000

  #
  # SMBIOS
  #
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemManufacturer|"OnePlus"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemModel|"15T"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailModel|"fairlady"
  # TODO(fairlady): PLZ110 is the model number reported in the bring-up notes; replace it
  # with the value in the device's own bootloader strings if it differs.
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailSku|"PLZ110"
  # TODO(fairlady): board model is device specific (infiniti carries 24831). Read it from
  # `ro.product.board` (or the XBL string table) of a 15T firmware package.
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemBoardModel|"FAIRLADY"

  #
  # Simple Frame Buffer
  #
  # TODO(fairlady): 1216x2640 is inferred from the resolution of the screenshots the port's
  # author posted (1216x2640), not from panel timings. Confirm against the panel node in the
  # 15T device tree (<mdss_dsi0>, qcom,mdss-dsi-panel-width/height) before trusting it:
  # a wrong width here shifts the entire GOP frame and every boot diagnostic line.
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferWidth|1216
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferHeight|2640
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferColorDepth|32

  #
  # Platform PEI
  #
  gQcomPkgTokenSpaceGuid.PcdPlatformType|"LA"

[LibraryClasses]
  #
  # Memory Libraries
  #
  MemoryMapLib|fairladyPkg/Library/MemoryMapLib/MemoryMapLib.inf

  #
  # BDS hook (v11, oem ramdisk route): replaces QcomPkg/Library/PlatformBootManagerLib.
  # Starts fastboot-over-USB, waits up to 180 s for "oem ramdisk", then loads
  # \EFI\UniXNU\UniXNU.efi from the staged payload volume.
  #
  DeviceBootManagerLib|fairladyPkg/Library/DeviceBootManagerLib/FairladyDeviceBootManagerLib.inf

  #
  # QCOM Libraries
  #
  ConfigurationMapLib|fairladyPkg/Library/ConfigurationMapLib/ConfigurationMapLib.inf

[Components]
  #
  # Diagnostic only: minimal gEfiKernelProtocolGuid provider before EnvDxeEnhanced.
  #
  fairladyPkg/Drivers/KernelCompat/KernelCompatDxe.inf

  #
  # v11 oem ramdisk route: UniXNU-piano's UniXNURamDiskDxe (upstream source,
  # unchanged). Publishes the FDT /chosen initrd as a read-only BlockIo volume
  # once Mu-Silicium SEC hands the device tree over in the DAEE82E6 HOB; on
  # fairlady the fastboot staged payload is published by FairladyFastboot.c
  # ("oem ramdisk") instead. Both are read-only BlockIo volumes for Fat/UniXNU.
  #
  fairladyPkg/Drivers/UniXNURamDiskDxe/UniXNURamDiskDxe.inf

  #
  # ACPI Tables
  #
  #fairlady/AcpiTables.inf
