  INF MdeModulePkg/Core/Dxe/DxeMain.inf
  INF MdeModulePkg/Universal/PCD/Dxe/Pcd.inf
  # Diagnostic only: minimal gEfiKernelProtocolGuid stub before EnvDxeEnhanced.
  INF fairladyPkg/Drivers/KernelCompat/KernelCompatDxe.inf

  # v11: UniXNU-piano's UniXNURamDiskDxe (FDT /chosen initrd -> read-only BlockIo).
  # The fastboot staged payload volume is published by FairladyFastboot.c ("oem ramdisk").
  INF fairladyPkg/Drivers/UniXNURamDiskDxe/UniXNURamDiskDxe.inf

  INF Binaries/fairlady/QcomPkg/Drivers/EnvDxe/EnvDxeEnhanced.inf

  INF MdeModulePkg/Universal/ReportStatusCodeRouter/RuntimeDxe/ReportStatusCodeRouterRuntimeDxe.inf
  INF MdeModulePkg/Universal/StatusCodeHandler/RuntimeDxe/StatusCodeHandlerRuntimeDxe.inf
  INF ArmPkg/Drivers/CpuDxe/CpuDxe.inf
  INF MdeModulePkg/Core/RuntimeDxe/RuntimeDxe.inf
  INF MdeModulePkg/Universal/SecurityStubDxe/SecurityStubDxe.inf

  INF Binaries/fairlady/QcomPkg/Drivers/ShmBridgeDxe/ShmBridgeDxeLA.inf
  INF Binaries/fairlady/QcomPkg/Drivers/TzDxe/ScmDxeCompat.inf
  INF Binaries/fairlady/QcomPkg/Drivers/TzDxe/TzDxeLA.inf

  INF MdeModulePkg/Universal/WatchdogTimerDxe/WatchdogTimer.inf
  INF MdeModulePkg/Universal/CapsuleRuntimeDxe/CapsuleRuntimeDxe.inf
  INF MdeModulePkg/Universal/Variable/RuntimeDxe/VariableRuntimeDxe.inf
  INF EmbeddedPkg/EmbeddedMonotonicCounter/EmbeddedMonotonicCounter.inf
  INF MdeModulePkg/Universal/ResetSystemRuntimeDxe/ResetSystemRuntimeDxe.inf
  INF EmbeddedPkg/RealTimeClockRuntimeDxe/RealTimeClockRuntimeDxe.inf
  INF EmbeddedPkg/MetronomeDxe/MetronomeDxe.inf
  INF MdeModulePkg/Universal/HiiDatabaseDxe/HiiDatabaseDxe.inf
  INF ArmPkg/Drivers/ArmGicDxe/ArmGicDxe.inf
  INF ArmPkg/Drivers/TimerDxe/TimerDxe.inf

  INF Binaries/fairlady/QcomPkg/Drivers/ChipInfoDxe/ChipInfoDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/PlatformInfoDxe/PlatformInfoDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/DALSYSDxe/DALSYSDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/HALIOMMUDxe/HALIOMMUDxe.inf 
  INF Binaries/fairlady/QcomPkg/Drivers/HWIODxe/HWIODxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/QupDxe/QupDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/GpiDxe/GpiDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/I2CDxe/I2CDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/I3CMasterDxe/I3CMasterDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/SPIDxe/SPIDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/TLMMDxe/TLMMDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/PmicDxe/PmicDxeLa.inf

  INF MdeModulePkg/Universal/DevicePathDxe/DevicePathDxe.inf

  INF Binaries/fairlady/MdeModulePkg/Universal/Disk/DiskIoDxe/DiskIoDxe.inf
  INF Binaries/fairlady/MdeModulePkg/Universal/Disk/PartitionDxe/PartitionDxe.inf

  INF FatPkg/EnhancedFatDxe/Fat.inf
  INF MdeModulePkg/Universal/Disk/UnicodeCollation/EnglishDxe/EnglishDxe.inf

  INF Binaries/fairlady/QcomPkg/Drivers/UFSDxe/UFSDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/CmdDbDxe/CmdDbDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/PwrUtilsDxe/PwrUtilsDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/RpmhDxe/RpmhDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/NpaDxe/NpaDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/ULogDxe/ULogDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/MailboxDxe/MailboxDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/QcomScmiDxe/QcomScmiDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/VcsDxe/VcsDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/ClockDxe/ClockDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/SPMIDxe/SPMIDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/ICBDxe/ICBDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/SmemDxe/SmemDxe.inf
  INF MdeModulePkg/Universal/BdsDxe/BdsDxe.inf

  INF Binaries/fairlady/QcomPkg/Drivers/RscDxe/RscDxe.inf

  INF EmbeddedPkg/SimpleTextInOutSerial/SimpleTextInOutSerial.inf
  INF MdeModulePkg/Universal/PrintDxe/PrintDxe.inf
  INF MdeModulePkg/Universal/Console/ConPlatformDxe/ConPlatformDxe.inf
  INF MdeModulePkg/Universal/Console/ConSplitterDxe/ConSplitterDxe.inf
  INF MdeModulePkg/Universal/Console/GraphicsConsoleDxe/GraphicsConsoleDxe.inf

!if $(USE_CUSTOM_DISPLAY_DRIVER) == 1
  INF Binaries/fairlady/QcomPkg/Drivers/CPRDxe/CPRDxe.inf
!endif
  INF Binaries/fairlady/QcomPkg/Drivers/SdccDxe/SdccDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/FeatureEnablerDxe/FeatureEnablerDxe.inf

!if $(USE_CUSTOM_DISPLAY_DRIVER) == 1
  INF Binaries/fairlady/QcomPkg/Drivers/DisplayDxe/DisplayDxe.inf
!else
  INF SiliciumPkg/Drivers/SimpleFbDxe/SimpleFbDxe.inf
!endif

  INF Binaries/fairlady/QcomPkg/Drivers/ButtonsDxe/ButtonsDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/ChargerExDxe/ChargerExDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/OcdtDxe/OplusProject.inf
  INF Binaries/fairlady/QcomPkg/Drivers/OplusExGpio/TLMMExDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/IPCCDxe/IPCCDxe.inf
  #INF Binaries/fairlady/QcomPkg/Drivers/GLinkDxe/GLinkDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/PmicGlinkDxe/PmicGlinkSoccpDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/QcomChargerDxe/QcomChargerDxeLAGio.inf
  INF Binaries/fairlady/QcomPkg/Drivers/UsbPwrCtrlDxe/UsbPwrCtrlDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/TsensDxe/TsensDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/DDRInfoDxe/DDRInfoDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/UsbfnDwc3Dxe/UsbfnDwc3Dxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/XhciPciEmulationDxe/XhciPciEmulationDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/XhciDxe/XhciDxe.inf

  INF MdeModulePkg/Bus/Usb/UsbBusDxe/UsbBusDxe.inf
  INF MdeModulePkg/Bus/Usb/UsbKbDxe/UsbKbDxe.inf
  INF MdeModulePkg/Bus/Usb/UsbMassStorageDxe/UsbMassStorageDxe.inf

  INF Binaries/fairlady/QcomPkg/Drivers/UsbMsdDxe/UsbMsdDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/UsbDeviceDxe/UsbDeviceDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/UsbConfigDxe/UsbConfigDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/UsbInitDxe/UsbInitDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/UCDxe/UCDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/RNGDxe/RngDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/PILDxe/PILDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/PILProxyDxe/PILProxyDxe.inf
  INF Binaries/fairlady/QcomPkg/Drivers/SPSSDxe/SPSSDxe.inf
