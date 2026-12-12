/** @file
This file include all platform action which can be customized
by IBV/OEM.

Copyright (c) 2015 - 2019, Intel Corporation. All rights reserved.<BR>
SPDX-License-Identifier: BSD-2-Clause-Patent

**/

#include "PlatformBootManager.h"

//
// BootOrder when BDS started, before this boot added any option.
//
STATIC UINT16  *mBootOrderAtStart;
STATIC UINTN   mBootOrderAtStartSize;

/**
  Connect all DXE drivers

  @retval EFI_SUCCESS           All drivers have been connected
  @retval EFI_NOT_FOUND         No handles match the search.
  @retval EFI_OUT_OF_RESOURCES  There is not resource pool memory to store the matching results.

**/
EFI_STATUS
BdsConnectAllDrivers (
  VOID
  )
{
  UINTN                     HandleCount, Index;
  EFI_HANDLE                *HandleBuffer;
  EFI_STATUS                Status;

  do {
    // Locate all the driver handles
    Status = gBS->LocateHandleBuffer (
                AllHandles,
                NULL,
                NULL,
                &HandleCount,
                &HandleBuffer
                );
    if (EFI_ERROR (Status)) {
      break;
    }

    // Connect every handles
    for (Index = 0; Index < HandleCount; Index++) {
      gBS->ConnectController (HandleBuffer[Index], NULL, NULL, TRUE);
    }

    if (HandleBuffer != NULL) {
      FreePool (HandleBuffer);
    }

    // Check if new handles have been created after the start of the previous handles
    Status = gDS->Dispatch ();
  } while (!EFI_ERROR(Status));

  return EFI_SUCCESS;
}

BOOLEAN
IsVgaHandle (
  IN EFI_HANDLE Handle
  )
{
  EFI_PCI_IO_PROTOCOL *PciIo;
  PCI_TYPE00          Pci;
  EFI_STATUS          Status;

  Status = gBS->HandleProtocol (
                  Handle,
                  &gEfiPciIoProtocolGuid,
                  (VOID **)&PciIo
                  );
  if (!EFI_ERROR (Status)) {
    Status = PciIo->Pci.Read (
                          PciIo,
                          EfiPciIoWidthUint32,
                          0,
                          sizeof (Pci) / sizeof (UINT32),
                          &Pci
                          );
    if (!EFI_ERROR (Status)) {
      if (IS_PCI_VGA (&Pci) || IS_PCI_OLD_VGA (&Pci)) {
        return TRUE;
      }
    }
  }
  return FALSE;
}

BOOLEAN
IsGopDevicePath (
  IN EFI_DEVICE_PATH_PROTOCOL  *DevicePath
  )
{
  while (!IsDevicePathEndType (DevicePath)) {
    if (DevicePathType (DevicePath) == ACPI_DEVICE_PATH &&
        DevicePathSubType (DevicePath) == ACPI_ADR_DP) {
      return TRUE;
    }
    DevicePath = NextDevicePathNode (DevicePath);
  }
  return FALSE;
}

/**
  Remove all GOP device path instance from DevicePath and add the Gop to the DevicePath.
**/
EFI_DEVICE_PATH_PROTOCOL *
UpdateGopDevicePath (
  EFI_DEVICE_PATH_PROTOCOL *DevicePath,
  EFI_DEVICE_PATH_PROTOCOL *Gop
  )
{
  UINTN                    Size;
  UINTN                    GopSize;
  EFI_DEVICE_PATH_PROTOCOL *Temp;
  EFI_DEVICE_PATH_PROTOCOL *Return;
  EFI_DEVICE_PATH_PROTOCOL *Instance;
  BOOLEAN                  Exist;

  Exist = FALSE;
  Return = NULL;
  GopSize = GetDevicePathSize (Gop);
  do {
    Instance = GetNextDevicePathInstance (&DevicePath, &Size);
    if (Instance == NULL) {
      break;
    }
    if (!IsGopDevicePath (Instance) ||
        (Size == GopSize && CompareMem (Instance, Gop, GopSize) == 0)
       ) {
      if (Size == GopSize && CompareMem (Instance, Gop, GopSize) == 0) {
        Exist = TRUE;
      }
      Temp = Return;
      Return = AppendDevicePathInstance (Return, Instance);
      if (Temp != NULL) {
        FreePool (Temp);
      }
    }
    FreePool (Instance);
  } while (DevicePath != NULL);

  if (!Exist) {
    Temp = Return;
    Return = AppendDevicePathInstance (Return, Gop);
    if (Temp != NULL) {
      FreePool (Temp);
    }
  }
  return Return;
}

/**
  Get Graphics Controller Handle.

  @retval GraphicsController    Successfully located
  @retval NULL                  Failed to locate
**/
EFI_HANDLE
EFIAPI
GetGraphicsController (
  // IN BOOLEAN    NeedTrustedConsole
  )
{
  EFI_STATUS                Status;
  UINTN                     Index;
  EFI_HANDLE                *PciHandles;
  UINTN                     PciHandlesSize;
  EFI_DEVICE_PATH_PROTOCOL  *DevicePath;

  Status = gBS->LocateHandleBuffer (
                  ByProtocol,
                  &gEfiPciIoProtocolGuid,
                  NULL,
                  &PciHandlesSize,
                  &PciHandles
                  );
  if (EFI_ERROR (Status)) {
    return NULL;
  }

  for (Index = 0; Index < PciHandlesSize; Index++) {
    Status = gBS->HandleProtocol (
                    PciHandles[Index],
                    &gEfiDevicePathProtocolGuid,
                    (VOID **) &DevicePath
                    );
    if (EFI_ERROR(Status)) {
      continue;
    }
    if (!IsVgaHandle (PciHandles[Index])) {
      continue;
    }
    // if ((NeedTrustedConsole && IsTrustedConsole (ConOut, DevicePath)) ||
    //     ((!NeedTrustedConsole) && (!IsTrustedConsole (ConOut, DevicePath)))) {
      return PciHandles[Index];
    //}
  }

  return NULL;
}

VOID
UpdateGraphicConOut (
  // IN BOOLEAN    NeedTrustedConsole
  )
{
  EFI_HANDLE                          GraphicsControllerHandle;
  EFI_DEVICE_PATH_PROTOCOL            *GopDevicePath;
  EFI_DEVICE_PATH_PROTOCOL            *ConOutDevicePath;
  EFI_DEVICE_PATH_PROTOCOL            *UpdatedConOutDevicePath;

  //
  // Update ConOut variable
  //
  GraphicsControllerHandle = GetGraphicsController (/*NeedTrustedConsole*/);
  if (GraphicsControllerHandle != NULL) {
    //
    // Connect the GOP driver
    //
    gBS->ConnectController (GraphicsControllerHandle, NULL, NULL, TRUE);

    //
    // Get the GOP device path
    // NOTE: We may get a device path that contains Controller node in it.
    //
    GopDevicePath = EfiBootManagerGetGopDevicePath (GraphicsControllerHandle);
    if (GopDevicePath != NULL) {
      GetEfiGlobalVariable2 (L"ConOut", (VOID **)&ConOutDevicePath, NULL);
      UpdatedConOutDevicePath = UpdateGopDevicePath (ConOutDevicePath, GopDevicePath);
      if (ConOutDevicePath != NULL) {
        FreePool (ConOutDevicePath);
      }
      FreePool (GopDevicePath);
      gRT->SetVariable (
                      L"ConOut",
                      &gEfiGlobalVariableGuid,
                      EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_RUNTIME_ACCESS | EFI_VARIABLE_BOOTSERVICE_ACCESS,
                      GetDevicePathSize (UpdatedConOutDevicePath),
                      UpdatedConOutDevicePath
                      );
    }
  }
}

/**
  Apply the pending capsules with DEBUG_INFO messages off.

  DxeCapsuleLibFmp logs every percent of update progress at DEBUG_INFO, one
  line each, while the console already shows the progress on one line.
  Errors and warnings are still logged. BdsDxe links
  ModuleDebugPrintErrorLevelLib, so the change only affects this module.

  @return  The status returned by ProcessCapsules().
**/
STATIC
EFI_STATUS
ProcessCapsulesQuietly (
  VOID
  )
{
  EFI_STATUS  Status;
  UINT32      DebugLevel;

  DebugLevel = GetDebugPrintErrorLevel ();
  SetDebugPrintErrorLevel (DebugLevel & ~(UINT32)DEBUG_INFO);
  Status = ProcessCapsules ();
  SetDebugPrintErrorLevel (DebugLevel);
  return Status;
}

#define CSM_VIDEO_MAX_ROM_DRIVERS  8

/**
  Give a VGA card its UEFI driver when its VBIOS produced no display.

  Under the Legacy video OpROM policy DenyOptionRomEfiImageLib keeps the
  card's option ROM EFI driver from loading, so BiosVideoDxe drives the card
  through its VBIOS. If that fails, for example because the VBIOS does not
  run on this platform, the screen would stay blank. Instead, mark the card
  with gQuarkCsmVideoEfiOpRomAllowedGuid, which the security handler accepts
  for that card only, load and start the EFI drivers in its ROM, and connect
  the card again with those drivers tried first.

  Call after all drivers have been connected.
**/
STATIC
VOID
CsmVideoGopFallback (
  VOID
  )
{
  QUARK_CSM_SETTINGS                       Settings;
  EFI_HANDLE                               Controller;
  EFI_PCI_IO_PROTOCOL                      *PciIo;
  EFI_DEVICE_PATH_PROTOCOL                 *PciDevicePath;
  EFI_DEVICE_PATH_PROTOCOL                 *GopDevicePath;
  EFI_DEVICE_PATH_PROTOCOL                 *ImagePath;
  MEDIA_RELATIVE_OFFSET_RANGE_DEVICE_PATH  Node;
  EFI_PCI_EXPANSION_ROM_HEADER             *Header;
  EFI_HANDLE                               ImageHandle;
  EFI_HANDLE                               Drivers[CSM_VIDEO_MAX_ROM_DRIVERS + 1];
  UINT64                                   Offset;
  UINT64                                   Size;
  UINTN                                    Started;
  EFI_STATUS                               Status;

  CsmVideoGetSettings (&Settings);
  if ((Settings.CsmSupport == 0) || (Settings.VideoOpRom != QUARK_CSM_VIDEO_OPROM_LEGACY)) {
    return;
  }

  Controller = GetGraphicsController ();
  if (Controller == NULL) {
    return;
  }

  GopDevicePath = EfiBootManagerGetGopDevicePath (Controller);
  if (GopDevicePath != NULL) {
    FreePool (GopDevicePath);
    return;
  }

  if (EFI_ERROR (gBS->HandleProtocol (Controller, &gEfiPciIoProtocolGuid, (VOID **)&PciIo)) ||
      EFI_ERROR (gBS->HandleProtocol (Controller, &gEfiDevicePathProtocolGuid, (VOID **)&PciDevicePath)) ||
      !CsmVideoIsDisplay (PciIo))
  {
    return;
  }

  Offset = 0;
  if (!CsmVideoFindRomImage (PciIo, PCI_CODE_TYPE_EFI_IMAGE, &Offset, &Size)) {
    DEBUG ((DEBUG_WARN, "CsmVideoPolicy: VBIOS gave no display and the option ROM has no EFI driver\n"));
    return;
  }

  DEBUG ((DEBUG_WARN, "CsmVideoPolicy: VBIOS gave no display, starting the option ROM EFI driver\n"));
  Status = gBS->InstallProtocolInterface (
                  &Controller,
                  &gQuarkCsmVideoEfiOpRomAllowedGuid,
                  EFI_NATIVE_INTERFACE,
                  NULL
                  );
  if (EFI_ERROR (Status)) {
    return;
  }

  //
  // Load each EFI driver image of the ROM through the device path PciBusDxe
  // uses, <PCI device>/Offset(start,end); PciBusDxe's LoadFile2 serves the
  // image. The drivers are then passed to ConnectController() explicitly:
  // PciBusDxe's own driver override matches loaded images by exact device
  // path, and its recorded path need not match this one byte for byte.
  //
  Started = 0;
  for (Offset = 0;
       (Started < CSM_VIDEO_MAX_ROM_DRIVERS) &&
       CsmVideoFindRomImage (PciIo, PCI_CODE_TYPE_EFI_IMAGE, &Offset, &Size);
       Offset += Size)
  {
    Header = (EFI_PCI_EXPANSION_ROM_HEADER *)((UINT8 *)PciIo->RomImage + Offset);
    if (Header->EfiSubsystem == EFI_IMAGE_SUBSYSTEM_EFI_APPLICATION) {
      continue;
    }

    ZeroMem (&Node, sizeof (Node));
    Node.Header.Type    = MEDIA_DEVICE_PATH;
    Node.Header.SubType = MEDIA_RELATIVE_OFFSET_RANGE_DP;
    SetDevicePathNodeLength (&Node.Header, sizeof (Node));
    Node.StartingOffset = Offset;
    Node.EndingOffset   = Offset + Size - 1;

    ImagePath = AppendDevicePathNode (PciDevicePath, &Node.Header);
    if (ImagePath == NULL) {
      continue;
    }

    ImageHandle = NULL;
    Status      = gBS->LoadImage (FALSE, gImageHandle, ImagePath, NULL, 0, &ImageHandle);
    FreePool (ImagePath);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_WARN, "CsmVideoPolicy: option ROM image at 0x%lx not loaded: %r\n", Offset, Status));
      continue;
    }

    Status = gBS->StartImage (ImageHandle, NULL, NULL);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_WARN, "CsmVideoPolicy: option ROM image at 0x%lx failed to start: %r\n", Offset, Status));
      continue;
    }

    Drivers[Started++] = ImageHandle;
  }

  if (Started != 0) {
    Drivers[Started] = NULL;
    gBS->ConnectController (Controller, Drivers, NULL, TRUE);
  }
}

/**
  Return the index of the load option in the load option array.

  The function consider two load options are equal when the
  OptionType, Attributes, Description, FilePath and OptionalData are equal.

  @param Key    Pointer to the load option to be found.
  @param Array  Pointer to the array of load options to be found.
  @param Count  Number of entries in the Array.

  @retval -1          Key wasn't found in the Array.
  @retval 0 ~ Count-1 The index of the Key in the Array.
**/
INTN
PlatformFindLoadOption (
  IN CONST EFI_BOOT_MANAGER_LOAD_OPTION *Key,
  IN CONST EFI_BOOT_MANAGER_LOAD_OPTION *Array,
  IN UINTN                              Count
  )
{
  UINTN                             Index;

  for (Index = 0; Index < Count; Index++) {
    if ((Key->OptionType == Array[Index].OptionType) &&
        (Key->Attributes == Array[Index].Attributes) &&
        (StrCmp (Key->Description, Array[Index].Description) == 0) &&
        (CompareMem (Key->FilePath, Array[Index].FilePath, GetDevicePathSize (Key->FilePath)) == 0) &&
        (Key->OptionalDataSize == Array[Index].OptionalDataSize) &&
        (CompareMem (Key->OptionalData, Array[Index].OptionalData, Key->OptionalDataSize) == 0)) {
      return (INTN) Index;
    }
  }

  return -1;
}

EFI_DEVICE_PATH_PROTOCOL *
BdsCreateShellDevicePath (
  VOID
  )
/*++

Routine Description:

  This function will create a SHELL BootOption to boot.

Arguments:

  None.

Returns:

  Shell Device path for booting.

--*/
{
  UINTN                             FvHandleCount;
  EFI_HANDLE                        *FvHandleBuffer;
  UINTN                             Index;
  EFI_STATUS                        Status;
  EFI_FIRMWARE_VOLUME2_PROTOCOL     *Fv;
  UINTN                             Size;
  UINT32                            AuthenticationStatus;
  EFI_DEVICE_PATH_PROTOCOL          *DevicePath;
  VOID                              *Buffer;

  DevicePath  = NULL;
  Status      = EFI_SUCCESS;

  DEBUG ((DEBUG_INFO, "BdsCreateShellDevicePath\n"));
  gBS->LocateHandleBuffer (
        ByProtocol,
        &gEfiFirmwareVolume2ProtocolGuid,
        NULL,
        &FvHandleCount,
        &FvHandleBuffer
        );

  for (Index = 0; Index < FvHandleCount; Index++) {
    gBS->HandleProtocol (
          FvHandleBuffer[Index],
          &gEfiFirmwareVolume2ProtocolGuid,
          (VOID **) &Fv
          );

    Buffer  = NULL;
    Size    = 0;
    Status  = Fv->ReadSection (
                    Fv,
                    &gUefiShellFileGuid,
                    EFI_SECTION_PE32,
                    0,
                    &Buffer,
                    &Size,
                    &AuthenticationStatus
                    );
    if (EFI_ERROR (Status)) {
      //
      // Skip if no shell file in the FV
      //
      continue;
    } else {
      //
      // Found the shell
      //
      break;
    }
  }

  if (EFI_ERROR (Status)) {
    //
    // No shell present
    //
    if (FvHandleCount) {
      FreePool (FvHandleBuffer);
    }
    return NULL;
  }
  //
  // Build the shell boot option
  //
  DevicePath = DevicePathFromHandle (FvHandleBuffer[Index]);

  if (FvHandleCount) {
    FreePool (FvHandleBuffer);
  }

  return DevicePath;
}


EFI_STATUS
CreateFvBootOption (
  EFI_GUID                     *FileGuid,
  CHAR16                       *Description,
  EFI_BOOT_MANAGER_LOAD_OPTION *BootOption,
  UINT32                       Attributes,
  UINT8                        *OptionalData,    OPTIONAL
  UINT32                       OptionalDataSize
  )
{
  EFI_STATUS                         Status;
  EFI_DEVICE_PATH_PROTOCOL           *DevicePath;
  EFI_LOADED_IMAGE_PROTOCOL          *LoadedImage;
  MEDIA_FW_VOL_FILEPATH_DEVICE_PATH  FileNode;
  EFI_FIRMWARE_VOLUME2_PROTOCOL      *Fv;
  UINT32                             AuthenticationStatus;
  VOID                               *Buffer;
  UINTN                              Size;

  if ((BootOption == NULL) || (FileGuid == NULL) || (Description == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  EfiInitializeFwVolDevicepathNode (&FileNode, FileGuid);

  if (!CompareGuid (&gUefiShellFileGuid, FileGuid)) {
    Status = gBS->HandleProtocol (
                    gImageHandle,
                    &gEfiLoadedImageProtocolGuid,
                    (VOID **) &LoadedImage
                    );
    if (!EFI_ERROR (Status)) {
      Status = gBS->HandleProtocol (
                      LoadedImage->DeviceHandle,
                      &gEfiFirmwareVolume2ProtocolGuid,
                      (VOID **) &Fv
                      );
      if (!EFI_ERROR (Status)) {
        Buffer  = NULL;
        Size    = 0;
        Status  = Fv->ReadSection (
                        Fv,
                        FileGuid,
                        EFI_SECTION_PE32,
                        0,
                        &Buffer,
                        &Size,
                        &AuthenticationStatus
                        );
        if (Buffer != NULL) {
          FreePool (Buffer);
        }
      }
    }
    if (EFI_ERROR (Status)) {
      return EFI_NOT_FOUND;
    }

    DevicePath = AppendDevicePathNode (
                   DevicePathFromHandle (LoadedImage->DeviceHandle),
                   (EFI_DEVICE_PATH_PROTOCOL *) &FileNode
                   );
  } else {
    DevicePath = AppendDevicePathNode (
                   BdsCreateShellDevicePath (),
                   (EFI_DEVICE_PATH_PROTOCOL *) &FileNode
                   );
  }

  Status = EfiBootManagerInitializeLoadOption (
             BootOption,
             LoadOptionNumberUnassigned,
             LoadOptionTypeBoot,
             Attributes,
             Description,
             DevicePath,
             OptionalData,
             OptionalDataSize
             );
  FreePool (DevicePath);
  return Status;
}


UINTN
RegisterFvBootOption (
  EFI_GUID                         *FileGuid,
  CHAR16                           *Description,
  UINTN                            Position,
  UINT32                           Attributes,
  UINT8                            *OptionalData,    OPTIONAL
  UINT32                           OptionalDataSize
  )
{
  EFI_STATUS                       Status;
  UINTN                            OptionIndex;
  EFI_BOOT_MANAGER_LOAD_OPTION     NewOption;
  EFI_BOOT_MANAGER_LOAD_OPTION     *BootOptions;
  UINTN                            BootOptionCount;

  NewOption.OptionNumber = LoadOptionNumberUnassigned;
  Status = CreateFvBootOption (FileGuid, Description, &NewOption, Attributes, OptionalData, OptionalDataSize);
  if (!EFI_ERROR (Status)) {
    BootOptions = EfiBootManagerGetLoadOptions (&BootOptionCount, LoadOptionTypeBoot);

    OptionIndex = PlatformFindLoadOption (&NewOption, BootOptions, BootOptionCount);

    if (OptionIndex == -1) {
      Status = EfiBootManagerAddLoadOptionVariable (&NewOption, Position);
      ASSERT_EFI_ERROR (Status);
    } else {
      NewOption.OptionNumber = BootOptions[OptionIndex].OptionNumber;
    }
    EfiBootManagerFreeLoadOption (&NewOption);
    EfiBootManagerFreeLoadOptions (BootOptions, BootOptionCount);
  }

  return NewOption.OptionNumber;
}

VOID
EFIAPI
InternalBdsEmptyCallbackFuntion (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  return;
}

VOID
RegisterBootOptionHotkey (
  UINT16                       OptionNumber,
  EFI_INPUT_KEY                *Key,
  BOOLEAN                      Add
  )
{
  EFI_STATUS                   Status;

  if (!Add) {
    //
    // No enter hotkey when force to setup or there is no boot option
    //
    Status = EfiBootManagerDeleteKeyOptionVariable (NULL, 0, Key, NULL);
    ASSERT (Status == EFI_SUCCESS || Status == EFI_NOT_FOUND);
  } else {
    //
    // Register enter hotkey for the first boot option
    //
    Status = EfiBootManagerAddKeyOptionVariable (NULL, OptionNumber, 0, Key,NULL);
    ASSERT (Status == EFI_SUCCESS || Status == EFI_ALREADY_STARTED);
  }
}

//
// Update the console variables.
//
VOID
UpdateConsoleVars (
VOID
)
{
  UINTN                               Index;
  
  for (Index = 0; gPlatformConsole[Index].DevicePath != NULL; Index++) {
    if ((gPlatformConsole[Index].ConnectType & CONSOLE_IN) == CONSOLE_IN) {
      EfiBootManagerUpdateConsoleVariable (ConIn, gPlatformConsole[Index].DevicePath, NULL);
      EfiBootManagerUpdateConsoleVariable (ConInDev, gPlatformConsole[Index].DevicePath, NULL);
    }

    if ((gPlatformConsole[Index].ConnectType & CONSOLE_OUT) == CONSOLE_OUT) {
      EfiBootManagerUpdateConsoleVariable (ConOut, gPlatformConsole[Index].DevicePath, NULL);
      EfiBootManagerUpdateConsoleVariable (ConOutDev, gPlatformConsole[Index].DevicePath, NULL);
    }

    if ((gPlatformConsole[Index].ConnectType & STD_ERROR) == STD_ERROR) {
      EfiBootManagerUpdateConsoleVariable (ErrOut, gPlatformConsole[Index].DevicePath, NULL);
      EfiBootManagerUpdateConsoleVariable (ErrOutDev, gPlatformConsole[Index].DevicePath, NULL);
    }
  }
}

STATIC
BOOLEAN
IsShellBootOption (
  IN CONST EFI_BOOT_MANAGER_LOAD_OPTION  *Option
  );

STATIC
VOID
PlatformRemoveStaleShellOptions (
  IN UINTN  KeepOptionNumber
  );

/**
  Do the platform specific action before the console is connected.

  Such as:
    Update console variable;
    Register new Driver#### or Boot####;
    Signal ReadyToLock event.
**/
VOID
EFIAPI
PlatformBootManagerBeforeConsole (
  VOID
  )
{
  EFI_STATUS                    Status;
  EFI_INPUT_KEY                 Enter;
  EFI_INPUT_KEY                 ESC;
  EFI_INPUT_KEY                 F2;
  EFI_INPUT_KEY                 F7;
  EFI_BOOT_MANAGER_LOAD_OPTION  BootOption;
  ESRT_MANAGEMENT_PROTOCOL      *EsrtManagement;
  EFI_BOOT_MODE                 BootMode;
  UINTN                         ShellOptionNumber;
  EFI_HANDLE                    Handle;
  EFI_EVENT                     EndOfDxeEvent;

  //
  // Remember the boot options that existed before this boot added any, so
  // PlatformMoveShellAfterDevices() can tell new options from the ones the
  // user already ordered.
  //
  GetEfiGlobalVariable2 (L"BootOrder", (VOID **)&mBootOrderAtStart, &mBootOrderAtStartSize);

  BdsConnectAllDrivers ();
  //
  // We should make all UEFI memory and GCD information populated before ExitPmAuth.
  // SMM may consume these information.
  //
  EXTENDMEM_COVERAGE_LEVEL Level = QUICK;
  MemoryTest(Level);

  UpdateConsoleVars ();
  CsmVideoGopFallback ();
  UpdateGraphicConOut ();

  //
  // Register ENTER as CONTINUE key
  //
  Enter.ScanCode    = SCAN_NULL;
  Enter.UnicodeChar = CHAR_CARRIAGE_RETURN;
  EfiBootManagerRegisterContinueKeyOption (0, &Enter, NULL);

  //
  // [F2]/[ESC]/[F7]
  //
  F2.ScanCode    = SCAN_F2;
  F2.UnicodeChar = CHAR_NULL;
  Status = EfiBootManagerGetBootManagerMenu (&BootOption);
  ASSERT_EFI_ERROR (Status);
  RegisterBootOptionHotkey ((UINT16) BootOption.OptionNumber, &F2, TRUE);

  ESC.ScanCode    = SCAN_ESC;
  ESC.UnicodeChar = CHAR_NULL;
  RegisterBootOptionHotkey ((UINT16) BootOption.OptionNumber, &ESC, TRUE);
  EfiBootManagerFreeLoadOption (&BootOption);

  F7.ScanCode    = SCAN_F7;
  F7.UnicodeChar = CHAR_NULL;
  UINTN BootMenuOptionNumber = RegisterFvBootOption (&gBootMenuFileGuid, L"Boot Device List", (UINTN) -1, LOAD_OPTION_CATEGORY_APP | LOAD_OPTION_ACTIVE | LOAD_OPTION_HIDDEN, NULL, 0);
  RegisterBootOptionHotkey ((UINT16) BootMenuOptionNumber, &F7, TRUE);

  //
  // Register UEFI Shell
  //
  ShellOptionNumber = RegisterFvBootOption (&gUefiShellFileGuid, L"UEFI Shell", (UINTN) -1, LOAD_OPTION_ACTIVE, NULL, 0);
  PlatformRemoveStaleShellOptions (ShellOptionNumber);

  Status = gBS->LocateProtocol(&gEsrtManagementProtocolGuid, NULL, (VOID **)&EsrtManagement);
  if (EFI_ERROR(Status)) {
    EsrtManagement = NULL;
  }

  BootMode = GetBootModeHob();
  switch (BootMode) {
  case BOOT_ON_FLASH_UPDATE:
  case BOOT_IN_RECOVERY_MODE:
    //
    // In recovery mode the capsule comes from the recovery module in PEI,
    // which loaded it from QUARKREC.CAP and booted DXE from it.
    //
    DEBUG((DEBUG_INFO, "ProcessCapsules Before EndOfDxe ......\n"));
    Status = ProcessCapsules ();
    DEBUG((DEBUG_INFO, "ProcessCapsules %r\n", Status));
    break;
  case BOOT_ASSUMING_NO_CONFIGURATION_CHANGES:
  case BOOT_WITH_MINIMAL_CONFIGURATION:
  case BOOT_ON_S4_RESUME:
    if (EsrtManagement != NULL) {
      //
      // Lock ESRT cache repository before EndofDxe if ESRT sync is not needed
      //
      EsrtManagement->LockEsrtRepository();
    }
    break;
  default:
    //
    // Require to sync ESRT from FMP in a new boot
    //
    if (EsrtManagement != NULL) {
      EsrtManagement->SyncEsrtFmp();
    }
    break;
  }

  //
  // Inform PI SMM drivers that BDS may run 3rd party code
  // Create and signal End of DXE event group
  //
  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,
                  TPL_CALLBACK,
                  InternalBdsEmptyCallbackFuntion,
                  NULL,
                  &gEfiEndOfDxeEventGroupGuid,
                  &EndOfDxeEvent
                  );
  ASSERT_EFI_ERROR (Status);
  gBS->SignalEvent (EndOfDxeEvent);
  gBS->CloseEvent (EndOfDxeEvent);

  DEBUG((EFI_D_INFO,"All EndOfDxe callbacks have returned successfully\n"));

  //
  // Install SMM Ready To Lock protocol so all resources can be locked down
  // before BDS runs 3rd party code.  This action must be done last so all
  // other SMM driver signals are processed before this final lock down action.
  //
  Handle = NULL;
  Status = gBS->InstallProtocolInterface (
                  &Handle,
                  &gEfiDxeSmmReadyToLockProtocolGuid,
                  EFI_NATIVE_INTERFACE,
                  NULL
                  );
  ASSERT_EFI_ERROR (Status);

  //
  // Dispatch deferred images after EndOfDxe event and ReadyToLock installation.
  //
  EfiBootManagerDispatchDeferredImages ();
}

/**
  Check whether a boot option starts the UEFI Shell in the firmware volume.

  @param[in] Option  Boot option to check.

  @retval TRUE   The option starts the UEFI Shell.
  @retval FALSE  The option starts something else.
**/
STATIC
BOOLEAN
IsShellBootOption (
  IN CONST EFI_BOOT_MANAGER_LOAD_OPTION  *Option
  )
{
  EFI_DEVICE_PATH_PROTOCOL  *Node;
  EFI_GUID                  *FileGuid;

  FileGuid = NULL;
  for (Node = Option->FilePath; !IsDevicePathEnd (Node); Node = NextDevicePathNode (Node)) {
    FileGuid = EfiGetNameGuidFromFwVolDevicePathNode ((CONST MEDIA_FW_VOL_FILEPATH_DEVICE_PATH *)Node);
    if (FileGuid != NULL) {
      break;
    }
  }

  return (BOOLEAN)((FileGuid != NULL) && CompareGuid (FileGuid, &gUefiShellFileGuid));
}

/**
  Delete UEFI Shell boot options other than the current one.

  The Shell option's device path holds the memory-mapped address of the
  PAYLOAD firmware volume. When a new flash layout moves that volume, the
  option saved in NV storage by the old image no longer matches, so a second
  "UEFI Shell" option is registered and the stale one cannot boot. Remove
  every Shell option except the one just registered.

  @param[in] KeepOptionNumber  Option number of the current Shell option.
**/
STATIC
VOID
PlatformRemoveStaleShellOptions (
  IN UINTN  KeepOptionNumber
  )
{
  EFI_BOOT_MANAGER_LOAD_OPTION  *Options;
  UINTN                         Count;
  UINTN                         Index;

  if (KeepOptionNumber == LoadOptionNumberUnassigned) {
    return;
  }

  Options = EfiBootManagerGetLoadOptions (&Count, LoadOptionTypeBoot);
  for (Index = 0; Index < Count; Index++) {
    if ((Options[Index].OptionNumber != KeepOptionNumber) && IsShellBootOption (&Options[Index])) {
      DEBUG ((DEBUG_INFO, "Removing stale UEFI Shell option Boot%04x\n", Options[Index].OptionNumber));
      EfiBootManagerDeleteLoadOptionVariable (Options[Index].OptionNumber, LoadOptionTypeBoot);
    }
  }
  EfiBootManagerFreeLoadOptions (Options, Count);
}

/**
  Check whether a boot option existed when this boot started.

  @param[in] OptionNumber  Boot option number.

  @retval TRUE   The option was in BootOrder when BDS started.
  @retval FALSE  The option was added during this boot.
**/
STATIC
BOOLEAN
WasInBootOrderAtStart (
  IN UINTN  OptionNumber
  )
{
  UINTN  Index;

  if (mBootOrderAtStart == NULL) {
    return FALSE;
  }

  for (Index = 0; Index < mBootOrderAtStartSize / sizeof (UINT16); Index++) {
    if (mBootOrderAtStart[Index] == OptionNumber) {
      return TRUE;
    }
  }

  return FALSE;
}

/**
  Keep the UEFI Shell after the boot devices in BootOrder.

  New boot options are appended to BootOrder, so devices found after the
  Shell option was registered land behind it, and the Shell would be booted
  by default. Only options added during this boot are moved:
  - When the Shell option itself is new (first boot), it is moved after
    every other option.
  - Otherwise each new visible option that follows the Shell is moved to
    just before it.
  An order the user set in Boot Maintenance, including the Shell first, is
  kept as long as no new device appears.
**/
STATIC
VOID
PlatformMoveShellAfterDevices (
  VOID
  )
{
  EFI_STATUS                    Status;
  EFI_BOOT_MANAGER_LOAD_OPTION  *Options;
  UINTN                         Count;
  UINTN                         Index;
  UINTN                         NewIndex;
  UINTN                         FirstShell;
  UINT16                        *BootOrder;
  BOOLEAN                       *Move;
  BOOLEAN                       ShellIsNew;
  BOOLEAN                       Changed;

  Options = EfiBootManagerGetLoadOptions (&Count, LoadOptionTypeBoot);
  if (Options == NULL) {
    return;
  }

  FirstShell = Count;
  for (Index = 0; Index < Count; Index++) {
    if (IsShellBootOption (&Options[Index])) {
      FirstShell = Index;
      break;
    }
  }

  BootOrder = AllocatePool (Count * sizeof (UINT16));
  Move      = AllocateZeroPool (Count * sizeof (BOOLEAN));
  if ((FirstShell == Count) || (BootOrder == NULL) || (Move == NULL)) {
    goto Done;
  }

  //
  // Select the options to place in front of the first Shell option: every
  // non-Shell option after it when the Shell is new, else only the visible
  // non-Shell options added during this boot.
  //
  ShellIsNew = (BOOLEAN)!WasInBootOrderAtStart (Options[FirstShell].OptionNumber);
  Changed    = FALSE;
  for (Index = FirstShell + 1; Index < Count; Index++) {
    if (IsShellBootOption (&Options[Index]) || ((Options[Index].Attributes & LOAD_OPTION_HIDDEN) != 0)) {
      continue;
    }

    if (ShellIsNew || !WasInBootOrderAtStart (Options[Index].OptionNumber)) {
      Move[Index] = TRUE;
      Changed     = TRUE;
    }
  }

  if (!Changed) {
    goto Done;
  }

  NewIndex = 0;
  for (Index = 0; Index < FirstShell; Index++) {
    BootOrder[NewIndex++] = (UINT16)Options[Index].OptionNumber;
  }

  for (Index = FirstShell + 1; Index < Count; Index++) {
    if (Move[Index]) {
      BootOrder[NewIndex++] = (UINT16)Options[Index].OptionNumber;
    }
  }

  for (Index = FirstShell; Index < Count; Index++) {
    if (!Move[Index]) {
      BootOrder[NewIndex++] = (UINT16)Options[Index].OptionNumber;
    }
  }

  Status = gRT->SetVariable (
                  L"BootOrder",
                  &gEfiGlobalVariableGuid,
                  EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
                  Count * sizeof (UINT16),
                  BootOrder
                  );
  DEBUG ((DEBUG_INFO, "[Bds] Move new boot devices ahead of the UEFI Shell: %r\n", Status));

Done:
  if (BootOrder != NULL) {
    FreePool (BootOrder);
  }

  if (Move != NULL) {
    FreePool (Move);
  }

  EfiBootManagerFreeLoadOptions (Options, Count);
}

//
// FmpDxe sets PcdTestKeyUsed when a firmware update certificate is a
// published test key. BdsDxe then prints this line at the cursor of every
// console, right after PlatformBootManagerAfterConsole() returns.
//
#define BDS_TEST_KEY_WARNING  L"**  WARNING: Test Key is used.  **"

/**
  Return the text lines shown on the boot screen.

  @param[out] Lines  Hint and warning lines. Unused entries are NULL.
  @param[out] Count  Number of lines.
**/
STATIC
VOID
GetBootScreenLines (
  OUT CONST CHAR16  *Lines[],
  OUT UINTN         *Count
  )
{
  *Count = 0;
  Lines[(*Count)++] = L"ESC/F2: Setup    F7: Boot Menu    ENTER: Boot";
}

/**
  Print the boot screen lines on a serial terminal.

  A terminal has no logo and the host window may have any size, so the lines
  are printed at the cursor, left aligned, like a log. The BdsDxe test key
  warning follows them on its own line.

  @param[in] TextOut  Terminal text output.
  @param[in] Lines    Lines to print.
  @param[in] Count    Number of lines.
**/
STATIC
VOID
PrintHintsOnTerminal (
  IN EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL  *TextOut,
  IN CONST CHAR16                     *Lines[],
  IN UINTN                            Count
  )
{
  UINTN  Index;

  TextOut->OutputString (TextOut, L"\r\n");
  for (Index = 0; Index < Count; Index++) {
    TextOut->OutputString (TextOut, (CHAR16 *)Lines[Index]);
    TextOut->OutputString (TextOut, L"\r\n");
  }

  TextOut->OutputString (TextOut, L"\r\n");
}

/**
  Print the boot screen lines on the graphics console, centered below the
  logo.

  The logo is centered on the screen and BootLogoUpdateProgress() draws the
  progress bar at 96% of the screen height. The lines start at 3/4 of the
  screen height, which is between the two at every resolution. The text grid
  of GraphicsConsoleDxe is centered on the screen, so the pixel position is
  converted to a text row with the grid offset.

  @param[in] TextOut  Graphics console text output.
  @param[in] Gop      GOP of the graphics console.
  @param[in] Lines    Lines to print.
  @param[in] Count    Number of lines.
**/
STATIC
VOID
PrintHintsOnGraphics (
  IN EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL  *TextOut,
  IN EFI_GRAPHICS_OUTPUT_PROTOCOL     *Gop,
  IN CONST CHAR16                     *Lines[],
  IN UINTN                            Count
  )
{
  EFI_STATUS  Status;
  UINTN       Columns;
  UINTN       Rows;
  UINTN       ScreenHeight;
  UINTN       GridTop;
  UINTN       Row;
  UINTN       Index;
  UINTN       Length;
  UINTN       Reserved;
  CHAR16      *Line;

  //
  // Keep a row free for the test key warning of BdsDxe.
  //
  Reserved = PcdGetBool (PcdTestKeyUsed) ? 1 : 0;

  Status = TextOut->QueryMode (TextOut, TextOut->Mode->Mode, &Columns, &Rows);
  if (EFI_ERROR (Status) || (Rows < Count + Reserved + 2) || (Gop->Mode == NULL) || (Gop->Mode->Info == NULL)) {
    return;
  }

  ScreenHeight = Gop->Mode->Info->VerticalResolution;
  GridTop      = (ScreenHeight > Rows * EFI_GLYPH_HEIGHT) ? (ScreenHeight - Rows * EFI_GLYPH_HEIGHT) / 2 : 0;
  Row          = (ScreenHeight * 3 / 4 > GridTop) ? (ScreenHeight * 3 / 4 - GridTop) / EFI_GLYPH_HEIGHT : 0;

  //
  // Keep every line on the screen and the last row empty, so nothing scrolls.
  //
  if (Row + Count + Reserved > Rows - 1) {
    Row = Rows - 1 - Count - Reserved;
  }

  for (Index = 0; Index < Count; Index++) {
    //
    // Clip a line wider than the screen, so it does not wrap.
    //
    Length = StrLen (Lines[Index]);
    if (Length >= Columns) {
      Length = Columns - 1;
    }

    Line = AllocateCopyPool ((Length + 1) * sizeof (CHAR16), Lines[Index]);
    if (Line == NULL) {
      continue;
    }

    Line[Length] = CHAR_NULL;
    TextOut->SetAttribute (TextOut, EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK));
    TextOut->SetCursorPosition (TextOut, (Columns - Length) / 2, Row + Index);
    TextOut->OutputString (TextOut, Line);
    FreePool (Line);
  }

  //
  // Leave the cursor where the BdsDxe warning centers on the next row.
  // Otherwise it is printed right after the last hint and wraps.
  //
  Length = StrLen (BDS_TEST_KEY_WARNING);
  TextOut->SetCursorPosition (TextOut, (Length < Columns) ? (Columns - Length) / 2 : 0, Row + Count);
}

/**
  Show the hotkeys, and any firmware warning, on every console.

  ConSplitter sends the same text to every console, but the consoles need
  different layouts: on the graphics console the text must stay clear of the
  logo and progress bar, while on a serial terminal absolute positions land
  in odd places of a host window with another size. So the lines are written
  to each physical console directly, each in its own layout.
**/
STATIC
VOID
PrintBootScreenHints (
  VOID
  )
{
  EFI_STATUS                       Status;
  CONST CHAR16                     *Lines[1];
  UINTN                            Count;
  EFI_HANDLE                       *Handles;
  UINTN                            HandleCount;
  UINTN                            Index;
  EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL  *TextOut;
  EFI_GRAPHICS_OUTPUT_PROTOCOL     *Gop;
  INT32                            Attribute;

  GetBootScreenLines (Lines, &Count);

  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleTextOutProtocolGuid, NULL, &HandleCount, &Handles);
  if (EFI_ERROR (Status)) {
    return;
  }

  for (Index = 0; Index < HandleCount; Index++) {
    //
    // Skip the ConSplitter handles; only physical consoles have a device path.
    //
    if ((Handles[Index] == gST->ConsoleOutHandle) ||
        (Handles[Index] == gST->StandardErrorHandle) ||
        (DevicePathFromHandle (Handles[Index]) == NULL))
    {
      continue;
    }

    Status = gBS->HandleProtocol (Handles[Index], &gEfiSimpleTextOutProtocolGuid, (VOID **)&TextOut);
    if (EFI_ERROR (Status) || (TextOut->Mode == NULL)) {
      continue;
    }

    Attribute = TextOut->Mode->Attribute;
    Status    = gBS->HandleProtocol (Handles[Index], &gEfiGraphicsOutputProtocolGuid, (VOID **)&Gop);
    if (!EFI_ERROR (Status)) {
      TextOut->EnableCursor (TextOut, FALSE);
      PrintHintsOnGraphics (TextOut, Gop, Lines, Count);
    } else {
      PrintHintsOnTerminal (TextOut, Lines, Count);
    }

    TextOut->SetAttribute (TextOut, (UINTN)Attribute);
  }

  FreePool (Handles);
}

/**
  Do the platform specific action after the console is connected.

  Such as:
    Dynamically switch output mode;
    Signal console ready platform customized event;
    Run diagnostics like memory testing;
    Connect certain devices;
    Dispatch additional option ROMs
**/
VOID
EFIAPI
PlatformBootManagerAfterConsole (
  VOID
  )
{
  EFI_STATUS                     Status;
  EFI_BOOT_MODE                  BootMode;
  ESRT_MANAGEMENT_PROTOCOL       *EsrtManagement;

  Status = gBS->LocateProtocol(&gEsrtManagementProtocolGuid, NULL, (VOID **)&EsrtManagement);
  if (EFI_ERROR(Status)) {
    EsrtManagement = NULL;
  }

  BootMode = GetBootModeHob();

  DEBUG((DEBUG_INFO, "PlatformBootManagerAfterConsole(): BootMode = %02x\n", BootMode));

  //
  // Show the logo now that the consoles are connected. Before
  // EfiBootManagerConnectAllDefaultConsoles() the console splitter has no
  // GOP device, so its mode is 0 x 0 and the logo is not drawn.
  //
  Status = BootLogoEnableLogo ();
  DEBUG ((DEBUG_INFO, "[Video] Boot logo %r\n", Status));

  switch (BootMode) {
  case BOOT_ASSUMING_NO_CONFIGURATION_CHANGES:
  case BOOT_WITH_MINIMAL_CONFIGURATION:
  case BOOT_ON_S4_RESUME:
    EfiBootManagerRefreshAllBootOption ();
    break;

  case BOOT_ON_FLASH_UPDATE:
  case BOOT_IN_RECOVERY_MODE:
    if (FeaturePcdGet(PcdSupportUpdateCapsuleReset)) {
      EfiBootManagerConnectAll ();
      EfiBootManagerRefreshAllBootOption ();

      //
      // Always sync ESRT Cache from FMP Instances after connect all and before capsule process
      //
      if (EsrtManagement != NULL) {
        EsrtManagement->SyncEsrtFmp();
      }

      DEBUG((DEBUG_INFO, "ProcessCapsules After ConnectAll ......\n"));
      Status = ProcessCapsulesQuietly ();
      DEBUG((DEBUG_INFO, "ProcessCapsules %r\n", Status));
    }

    //
    // A successful recovery resets the board, so reaching here means the
    // flash was not rewritten. This boot runs from the recovery capsule in
    // memory.
    //
    if (BootMode == BOOT_IN_RECOVERY_MODE) {
      Print (L"\r\nRecovery: the system firmware could not be written to flash.\r\n");
      Print (L"Running the firmware from the recovery capsule in memory.\r\n");
      Print (L"Retry with CapsuleApp, or reflash the board with a SPI programmer.\r\n\r\n");
    }

    //
    // A successful system firmware update resets the board. The flash was
    // left writable for the update: lock it before booting an OS.
    //
    PlatformFlashLockAfterUpdate ();
    break;

  default:
    EfiBootManagerConnectAll ();
    EfiBootManagerRefreshAllBootOption ();

    //
    // Sync ESRT Cache from FMP Instance on demand after Connect All
    //
    if (EsrtManagement != NULL) {
      EsrtManagement->SyncEsrtFmp();
    }
    break;
  }

  PlatformMoveShellAfterDevices ();

  PrintBootScreenHints ();

  //
  // Use a DynamicHii type pcd to save the boot status, which is used to
  // control configuration mode, such as FULL/MINIMAL/NO_CHANGES configuration.
  //
  if (PcdGetBool(PcdBootState)) {
    Status = PcdSetBoolS (PcdBootState, FALSE);
    ASSERT_EFI_ERROR (Status);
  }
}

/**
  This function is called each second during the boot manager waits the timeout.

  @param TimeoutRemain  The remaining timeout.
**/
VOID
EFIAPI
PlatformBootManagerWaitCallback (
  UINT16  TimeoutRemain
  )
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL_UNION Black;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL_UNION White;
  UINT16                              Timeout;

  Timeout = PcdGet16 (PcdPlatformBootTimeOut);
  //
  // If PcdPlatformBootTimeOut is set to zero, then we consider
  // that no progress update should be enacted (since we'd only
  // ever display a one-shot progress of either 0% or 100%).
  //
  if (Timeout == 0) {
    return;
  }

  Black.Raw = 0x00000000;
  White.Raw = 0x00FFFFFF;

  BootLogoUpdateProgress (
    White.Pixel,
    Black.Pixel,
    L"Start boot option",
    White.Pixel,
    (Timeout - TimeoutRemain) * 100 / Timeout,
    0
    );
}

/**
  The function is called when no boot option could be launched,
  including platform recovery options and options pointing to applications
  built into firmware volumes.

  If this function returns, BDS attempts to enter an infinite loop.
**/
VOID
EFIAPI
PlatformBootManagerUnableToBoot (
  VOID
  )
{
  return;
}

