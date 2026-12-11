/** @file
  Fall back to a video card's legacy VBIOS when its UEFI GOP is unusable.

  Runs after BDS has connected all drivers. For every VGA-compatible
  controller it checks for a usable Graphics Output Protocol. It resolves a
  PENDING GOP record to GOOD or BAD (see CsmVideoPolicyLib.h). When there is
  no usable GOP and the ROM has a legacy image, it disconnects the GOP driver
  and starts BiosVideoDxe (VBIOS through the CSM). If the CSM is not loaded,
  the system resets once so LegacyBiosDxe loads it on the next boot.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "PlatformBootManager.h"
#include <Protocol/GraphicsOutput.h>
#include <Protocol/LegacyBios.h>
#include <Guid/LegacyBios.h>
#include <Library/CsmVideoPolicyLib.h>

/**
  TRUE when Gop reports at least one mode with a non-zero resolution.
**/
STATIC
BOOLEAN
IsUsableGop (
  IN EFI_GRAPHICS_OUTPUT_PROTOCOL  *Gop
  )
{
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION  *Info;
  UINTN                                 InfoSize;
  BOOLEAN                               Usable;

  if ((Gop->Mode == NULL) || (Gop->Mode->MaxMode == 0)) {
    return FALSE;
  }

  if (EFI_ERROR (Gop->QueryMode (Gop, 0, &InfoSize, &Info))) {
    return FALSE;
  }

  Usable = (BOOLEAN)((Info->HorizontalResolution != 0) && (Info->VerticalResolution != 0));
  FreePool (Info);
  return Usable;
}

/**
  TRUE when Controller, or a child of it, has a usable GOP.
**/
STATIC
BOOLEAN
ControllerHasUsableGop (
  IN EFI_HANDLE  Controller
  )
{
  EFI_STATUS                    Status;
  EFI_DEVICE_PATH_PROTOCOL      *ControllerPath;
  EFI_DEVICE_PATH_PROTOCOL      *GopPath;
  UINTN                         PrefixSize;
  EFI_HANDLE                    *Handles;
  UINTN                         HandleCount;
  UINTN                         Index;
  EFI_GRAPHICS_OUTPUT_PROTOCOL  *Gop;
  BOOLEAN                       Usable;

  Status = gBS->HandleProtocol (Controller, &gEfiDevicePathProtocolGuid, (VOID **)&ControllerPath);
  if (EFI_ERROR (Status)) {
    return FALSE;
  }

  PrefixSize = GetDevicePathSize (ControllerPath) - END_DEVICE_PATH_LENGTH;

  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiGraphicsOutputProtocolGuid, NULL, &HandleCount, &Handles);
  if (EFI_ERROR (Status)) {
    return FALSE;
  }

  Usable = FALSE;
  for (Index = 0; Index < HandleCount && !Usable; Index++) {
    if (Handles[Index] != Controller) {
      Status = gBS->HandleProtocol (Handles[Index], &gEfiDevicePathProtocolGuid, (VOID **)&GopPath);
      if (EFI_ERROR (Status) ||
          (GetDevicePathSize (GopPath) < PrefixSize) ||
          (CompareMem (GopPath, ControllerPath, PrefixSize) != 0))
      {
        continue;
      }
    }

    Status = gBS->HandleProtocol (Handles[Index], &gEfiGraphicsOutputProtocolGuid, (VOID **)&Gop);
    if (!EFI_ERROR (Status)) {
      Usable = IsUsableGop (Gop);
    }
  }

  FreePool (Handles);
  return Usable;
}

/**
  Return the driver that has Controller's PCI I/O open BY_DRIVER, or NULL.
**/
STATIC
EFI_HANDLE
GetControllerDriver (
  IN EFI_HANDLE  Controller
  )
{
  EFI_STATUS                           Status;
  EFI_OPEN_PROTOCOL_INFORMATION_ENTRY  *OpenInfo;
  UINTN                                EntryCount;
  UINTN                                Index;
  EFI_HANDLE                           Driver;

  Status = gBS->OpenProtocolInformation (Controller, &gEfiPciIoProtocolGuid, &OpenInfo, &EntryCount);
  if (EFI_ERROR (Status)) {
    return NULL;
  }

  Driver = NULL;
  for (Index = 0; Index < EntryCount; Index++) {
    if ((OpenInfo[Index].Attributes & EFI_OPEN_PROTOCOL_BY_DRIVER) != 0) {
      Driver = OpenInfo[Index].AgentHandle;
      break;
    }
  }

  FreePool (OpenInfo);
  return Driver;
}

/**
  TRUE when Driver is a CSM video thunk driver (BiosVideoDxe), which marks
  its image handle with gEfiLegacyBiosGuid.
**/
STATIC
BOOLEAN
IsVbiosThunkDriver (
  IN EFI_HANDLE  Driver
  )
{
  VOID  *Interface;

  return (BOOLEAN)((Driver != NULL) &&
                   !EFI_ERROR (gBS->HandleProtocol (Driver, &gEfiLegacyBiosGuid, &Interface)));
}

/**
  Connect Controller with the CSM video thunk drivers ahead of all others.
**/
STATIC
EFI_STATUS
ConnectVbiosThunk (
  IN EFI_HANDLE  Controller
  )
{
  EFI_STATUS  Status;
  EFI_HANDLE  *Thunks;
  EFI_HANDLE  *DriverList;
  UINTN       ThunkCount;

  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiLegacyBiosGuid, NULL, &ThunkCount, &Thunks);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  DriverList = AllocateZeroPool (sizeof (EFI_HANDLE) * (ThunkCount + 1));
  if (DriverList == NULL) {
    FreePool (Thunks);
    return EFI_OUT_OF_RESOURCES;
  }

  CopyMem (DriverList, Thunks, sizeof (EFI_HANDLE) * ThunkCount);
  FreePool (Thunks);

  Status = gBS->ConnectController (Controller, DriverList, NULL, TRUE);
  FreePool (DriverList);
  return Status;
}

STATIC
VOID
VideoFallbackForController (
  IN EFI_HANDLE  Controller
  )
{
  EFI_STATUS                Status;
  EFI_PCI_IO_PROTOCOL       *PciIo;
  QUARK_CSM_SETTINGS        Settings;
  EFI_LEGACY_BIOS_PROTOCOL  *LegacyBios;
  EFI_HANDLE                Driver;
  BOOLEAN                   Usable;
  BOOLEAN                   ThunkOwns;
  BOOLEAN                   MarkedBad;

  Status = gBS->HandleProtocol (Controller, &gEfiPciIoProtocolGuid, (VOID **)&PciIo);
  if (EFI_ERROR (Status) || !CsmVideoIsDisplay (PciIo)) {
    return;
  }

  CsmVideoGetSettings (&Settings);
  Usable    = ControllerHasUsableGop (Controller);
  Driver    = GetControllerDriver (Controller);
  ThunkOwns = IsVbiosThunkDriver (Driver);
  MarkedBad = FALSE;

  //
  // Resolve this boot's GOP attempt. A usable GOP produced by BiosVideoDxe
  // means the option ROM driver did not take the device.
  //
  if ((Settings.VideoRom == QUARK_CSM_VIDEO_ROM_AUTO) &&
      (CsmVideoGetGopState (PciIo) == QUARK_CSM_GOP_STATE_PENDING))
  {
    if (Usable && !ThunkOwns) {
      CsmVideoSetGopState (PciIo, QUARK_CSM_GOP_STATE_GOOD);
    } else {
      CsmVideoSetGopState (PciIo, QUARK_CSM_GOP_STATE_BAD);
      MarkedBad = TRUE;
    }
  }

  if (Usable) {
    return;
  }

  DEBUG ((DEBUG_WARN, "VideoFallback: no usable GOP on the video controller\n"));
  if ((Settings.VideoRom == QUARK_CSM_VIDEO_ROM_UEFI_GOP) || !CsmVideoRomHasLegacyImage (PciIo)) {
    DEBUG ((DEBUG_WARN, "VideoFallback: VBIOS fallback not available\n"));
    return;
  }

  Status = gBS->LocateProtocol (&gEfiLegacyBiosProtocolGuid, NULL, (VOID **)&LegacyBios);
  if (EFI_ERROR (Status)) {
    //
    // CSM was not loaded because the GOP was expected to work. Now that the
    // ROM is marked bad, LegacyBiosDxe will load it on the next boot.
    //
    if (MarkedBad) {
      DEBUG ((DEBUG_WARN, "VideoFallback: CSM not loaded, resetting to load it for the VBIOS\n"));
      gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);
    }

    return;
  }

  if ((Driver != NULL) && !ThunkOwns) {
    gBS->DisconnectController (Controller, NULL, NULL);
  }

  Status = ConnectVbiosThunk (Controller);
  DEBUG ((
    DEBUG_INFO,
    "VideoFallback: legacy VBIOS connect %r, GOP %a\n",
    Status,
    ControllerHasUsableGop (Controller) ? "usable" : "still unusable"
    ));
}

/**
  Apply the VBIOS fallback to every VGA-compatible controller.
**/
VOID
PlatformVideoFallback (
  VOID
  )
{
  EFI_STATUS  Status;
  EFI_HANDLE  *Handles;
  UINTN       HandleCount;
  UINTN       Index;

  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiPciIoProtocolGuid, NULL, &HandleCount, &Handles);
  if (EFI_ERROR (Status)) {
    return;
  }

  for (Index = 0; Index < HandleCount; Index++) {
    VideoFallbackForController (Handles[Index]);
  }

  FreePool (Handles);
}
