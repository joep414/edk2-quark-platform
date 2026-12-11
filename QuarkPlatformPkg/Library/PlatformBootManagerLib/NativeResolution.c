/** @file
  Put the graphics console at the native resolution of the attached display.

  GraphicsConsoleDxe picks the GOP mode from PcdVideoHorizontalResolution and
  PcdVideoVerticalResolution when it binds to a GOP. This code reads the
  display's EDID from the GOP handle, takes the preferred timing from the
  first Detailed Timing Descriptor, and selects the best GOP mode for it:

    1. The mode that matches the native resolution exactly.
    2. Else the largest mode that fits in the native resolution and has the
       same aspect ratio.
    3. Else the largest mode that fits in the native resolution.
    4. Else (or without EDID) the highest resolution mode of the GOP.

  A protocol notify on GOP and EDID installs sets the boot video PCDs to that
  mode while the GOP driver is still starting, before GraphicsConsoleDxe
  binds to the GOP. The GOP then gets a single SetMode(); some option ROM GOP
  drivers output a blank picture after a second one.

  Like commercial firmware, only the boot profile (POST, logo, Shell, OS
  handoff) runs at native resolution. The text mode stays at PcdConOutColumn
  x PcdConOutRow (80 x 25), centred on the screen, so the serial consoles
  keep the same size. Setup and the boot menu switch to the setup profile
  (PcdSetupVideo* and PcdSetupConOut*, 800 x 600 and 80 x 25), which the
  monitor scales to full screen.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "PlatformBootManager.h"
#include <Protocol/GraphicsOutput.h>
#include <Protocol/EdidActive.h>
#include <Protocol/EdidDiscovered.h>

#define EDID_BLOCK_SIZE           128
#define EDID_FIRST_DTD_OFFSET     54

STATIC CONST UINT8  mEdidHeader[] = { 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00 };

/**
  Get the preferred (native) resolution of the display from its EDID.

  @param[in]  GopHandle  Handle with the Graphics Output Protocol.
  @param[out] Width      Native horizontal resolution.
  @param[out] Height     Native vertical resolution.

  @retval TRUE   The native resolution was found.
  @retval FALSE  There is no EDID or it has no preferred timing.
**/
STATIC
BOOLEAN
GetNativeResolution (
  IN  EFI_HANDLE  GopHandle,
  OUT UINT32      *Width,
  OUT UINT32      *Height
  )
{
  EFI_STATUS                     Status;
  EFI_EDID_ACTIVE_PROTOCOL       *EdidActive;
  EFI_EDID_DISCOVERED_PROTOCOL   *EdidDiscovered;
  UINT8                          *Edid;
  UINT32                         EdidSize;
  UINT8                          *Dtd;
  UINT8                          Sum;
  UINTN                          Index;

  Edid     = NULL;
  EdidSize = 0;

  Status = gBS->HandleProtocol (GopHandle, &gEfiEdidActiveProtocolGuid, (VOID **)&EdidActive);
  if (!EFI_ERROR (Status) && (EdidActive->SizeOfEdid >= EDID_BLOCK_SIZE)) {
    Edid     = EdidActive->Edid;
    EdidSize = EdidActive->SizeOfEdid;
  } else {
    Status = gBS->HandleProtocol (GopHandle, &gEfiEdidDiscoveredProtocolGuid, (VOID **)&EdidDiscovered);
    if (!EFI_ERROR (Status) && (EdidDiscovered->SizeOfEdid >= EDID_BLOCK_SIZE)) {
      Edid     = EdidDiscovered->Edid;
      EdidSize = EdidDiscovered->SizeOfEdid;
    }
  }

  if ((Edid == NULL) || (EdidSize < EDID_BLOCK_SIZE) ||
      (CompareMem (Edid, mEdidHeader, sizeof (mEdidHeader)) != 0))
  {
    return FALSE;
  }

  //
  // The bytes of the base block add up to zero. BiosVideoDxe publishes the
  // INT 10h EDID as EdidDiscovered without checking this.
  //
  Sum = 0;
  for (Index = 0; Index < EDID_BLOCK_SIZE; Index++) {
    Sum = (UINT8)(Sum + Edid[Index]);
  }

  if (Sum != 0) {
    return FALSE;
  }

  //
  // The first Detailed Timing Descriptor holds the preferred timing.
  // A pixel clock of zero means the block is a display descriptor instead.
  //
  Dtd = Edid + EDID_FIRST_DTD_OFFSET;
  if ((Dtd[0] == 0) && (Dtd[1] == 0)) {
    return FALSE;
  }

  *Width  = (UINT32)Dtd[2] | (((UINT32)Dtd[4] & 0xF0) << 4);
  *Height = (UINT32)Dtd[5] | (((UINT32)Dtd[7] & 0xF0) << 4);

  //
  // For an interlaced timing the descriptor gives the lines of one field.
  //
  if ((Dtd[17] & BIT7) != 0) {
    *Height *= 2;
  }

  return (BOOLEAN)((*Width != 0) && (*Height != 0));
}

/**
  Select the best GOP mode for the display.

  @param[in]  Gop     Graphics Output Protocol.
  @param[in]  Handle  Handle with the GOP, used to read the EDID.
  @param[out] Width   Horizontal resolution of the selected mode.
  @param[out] Height  Vertical resolution of the selected mode.

  @retval TRUE   A mode was selected.
  @retval FALSE  The GOP reports no usable mode.
**/
STATIC
BOOLEAN
SelectBestMode (
  IN  EFI_GRAPHICS_OUTPUT_PROTOCOL  *Gop,
  IN  EFI_HANDLE                    Handle,
  OUT UINT32                        *Width,
  OUT UINT32                        *Height
  )
{
  EFI_STATUS                            Status;
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION  *Info;
  UINTN                                 InfoSize;
  UINT32                                ModeIndex;
  BOOLEAN                               HaveNative;
  UINT32                                NativeWidth;
  UINT32                                NativeHeight;
  UINT32                                H;
  UINT32                                V;
  UINT64                                Area;
  UINT32                                Rank;
  UINT32                                BestRank;
  UINT64                                BestArea;

  if ((Gop->Mode == NULL) || (Gop->Mode->MaxMode == 0)) {
    return FALSE;
  }

  NativeWidth  = 0;
  NativeHeight = 0;
  HaveNative   = GetNativeResolution (Handle, &NativeWidth, &NativeHeight);
  if (HaveNative) {
    DEBUG ((DEBUG_INFO, "[Video] Display native resolution %u x %u\n", NativeWidth, NativeHeight));
  } else {
    DEBUG ((DEBUG_INFO, "[Video] No EDID preferred timing, using the highest GOP mode\n"));
  }

  //
  // Rank: 3 = exact native, 2 = fits with same aspect, 1 = fits, 0 = other.
  // Within a rank the larger area wins.
  //
  BestRank = 0;
  BestArea = 0;
  *Width   = 0;
  *Height  = 0;

  for (ModeIndex = 0; ModeIndex < Gop->Mode->MaxMode; ModeIndex++) {
    Status = Gop->QueryMode (Gop, ModeIndex, &InfoSize, &Info);
    if (EFI_ERROR (Status)) {
      continue;
    }

    H = Info->HorizontalResolution;
    V = Info->VerticalResolution;
    FreePool (Info);
    if ((H == 0) || (V == 0)) {
      continue;
    }

    Rank = 0;
    if (HaveNative) {
      if ((H == NativeWidth) && (V == NativeHeight)) {
        Rank = 3;
      } else if ((H <= NativeWidth) && (V <= NativeHeight)) {
        Rank = ((UINT64)H * NativeHeight == (UINT64)V * NativeWidth) ? 2 : 1;
      }
    }

    Area = (UINT64)H * V;
    if ((Rank > BestRank) || ((Rank == BestRank) && (Area > BestArea))) {
      BestRank = Rank;
      BestArea = Area;
      *Width   = H;
      *Height  = V;
    }
  }

  return (BOOLEAN)((*Width != 0) && (*Height != 0));
}

/**
  Find the first usable GOP that belongs to the graphics controller used for
  ConOut. A GOP whose device path is not installed yet is taken as belonging
  to it.

  @param[out] Gop  Graphics Output Protocol found.

  @return Handle with the GOP, or NULL.
**/
STATIC
EFI_HANDLE
FindConsoleGop (
  OUT EFI_GRAPHICS_OUTPUT_PROTOCOL  **Gop
  )
{
  EFI_STATUS                    Status;
  EFI_HANDLE                    Controller;
  EFI_DEVICE_PATH_PROTOCOL      *ControllerPath;
  EFI_DEVICE_PATH_PROTOCOL      *GopPath;
  UINTN                         PrefixSize;
  EFI_HANDLE                    *Handles;
  UINTN                         HandleCount;
  UINTN                         Index;
  EFI_HANDLE                    Found;
  EFI_GRAPHICS_OUTPUT_PROTOCOL  *Candidate;

  Controller     = GetGraphicsController ();
  ControllerPath = NULL;
  PrefixSize     = 0;
  if (Controller != NULL) {
    ControllerPath = DevicePathFromHandle (Controller);
    if (ControllerPath != NULL) {
      PrefixSize = GetDevicePathSize (ControllerPath) - END_DEVICE_PATH_LENGTH;
    }
  }

  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiGraphicsOutputProtocolGuid, NULL, &HandleCount, &Handles);
  if (EFI_ERROR (Status)) {
    return NULL;
  }

  Found = NULL;
  for (Index = 0; Index < HandleCount && Found == NULL; Index++) {
    if ((ControllerPath != NULL) && (Handles[Index] != Controller)) {
      GopPath = DevicePathFromHandle (Handles[Index]);
      if ((GopPath != NULL) &&
          ((GetDevicePathSize (GopPath) < PrefixSize) ||
           (CompareMem (GopPath, ControllerPath, PrefixSize) != 0)))
      {
        continue;
      }
    }

    Status = gBS->HandleProtocol (Handles[Index], &gEfiGraphicsOutputProtocolGuid, (VOID **)&Candidate);
    if (EFI_ERROR (Status) || (Candidate->Mode == NULL) || (Candidate->Mode->MaxMode == 0)) {
      continue;
    }

    *Gop  = Candidate;
    Found = Handles[Index];
  }

  FreePool (Handles);
  return Found;
}

/**
  Set PcdVideoHorizontalResolution and PcdVideoVerticalResolution to the
  best mode of the console GOP.

  @param[out] GopHandle  Optional. Handle with the console GOP.
  @param[out] Gop        Optional. The console GOP.

  @retval TRUE   The PCDs were set.
  @retval FALSE  There is no usable console GOP.
**/
STATIC
BOOLEAN
SetVideoPcdsFromConsoleGop (
  OUT EFI_HANDLE                    *GopHandle  OPTIONAL,
  OUT EFI_GRAPHICS_OUTPUT_PROTOCOL  **Gop       OPTIONAL
  )
{
  EFI_HANDLE                    Handle;
  EFI_GRAPHICS_OUTPUT_PROTOCOL  *Found;
  UINT32                        Width;
  UINT32                        Height;

  Found  = NULL;
  Handle = FindConsoleGop (&Found);
  if ((Handle == NULL) || !SelectBestMode (Found, Handle, &Width, &Height)) {
    return FALSE;
  }

  if ((PcdGet32 (PcdVideoHorizontalResolution) != Width) ||
      (PcdGet32 (PcdVideoVerticalResolution) != Height))
  {
    DEBUG ((DEBUG_INFO, "[Video] Boot video mode %u x %u\n", Width, Height));
    PcdSet32S (PcdVideoHorizontalResolution, Width);
    PcdSet32S (PcdVideoVerticalResolution, Height);
  }

  if (GopHandle != NULL) {
    *GopHandle = Handle;
  }

  if (Gop != NULL) {
    *Gop = Found;
  }

  return TRUE;
}

/**
  Runs when a GOP or EDID protocol is installed. GOP drivers install them
  from their Start(), before ConnectController() moves on to the child
  handle, so the PCDs are set before GraphicsConsoleDxe binds to the GOP and
  it sets the mode only once.
**/
STATIC
VOID
EFIAPI
NativeResolutionNotify (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  SetVideoPcdsFromConsoleGop (NULL, NULL);
}

/**
  Register for GOP and EDID installs, to set the boot video PCDs to the
  native mode before GraphicsConsoleDxe starts on the GOP.
**/
VOID
PlatformRegisterNativeResolutionNotify (
  VOID
  )
{
  EFI_STATUS  Status;
  EFI_EVENT   Event;
  VOID        *Registration;
  UINTN       Index;
  EFI_GUID    *Protocols[] = {
    &gEfiGraphicsOutputProtocolGuid,
    &gEfiEdidDiscoveredProtocolGuid,
    &gEfiEdidActiveProtocolGuid
  };

  Status = gBS->CreateEvent (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, NativeResolutionNotify, NULL, &Event);
  if (EFI_ERROR (Status)) {
    return;
  }

  for (Index = 0; Index < ARRAY_SIZE (Protocols); Index++) {
    gBS->RegisterProtocolNotify (Protocols[Index], Event, &Registration);
  }
}

/**
  Return the driver that has the GOP on Handle open BY_DRIVER (the graphics
  console), or NULL.
**/
STATIC
EFI_HANDLE
GetGopConsumer (
  IN EFI_HANDLE  Handle
  )
{
  EFI_STATUS                           Status;
  EFI_OPEN_PROTOCOL_INFORMATION_ENTRY  *OpenInfo;
  UINTN                                EntryCount;
  UINTN                                Index;
  EFI_HANDLE                           Driver;

  Status = gBS->OpenProtocolInformation (Handle, &gEfiGraphicsOutputProtocolGuid, &OpenInfo, &EntryCount);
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
  Make sure the console GOP is in the boot video mode.

  The protocol notify normally sets the PCDs before GraphicsConsoleDxe
  starts, so this does nothing. If the GOP is in another mode (for example
  its EDID appeared only after the graphics console started), only the
  graphics console driver is restarted. The GOP driver itself is never
  disconnected.
**/
VOID
PlatformSetNativeResolution (
  VOID
  )
{
  EFI_HANDLE                    GopHandle;
  EFI_GRAPHICS_OUTPUT_PROTOCOL  *Gop;
  EFI_HANDLE                    Consumer;
  UINT32                        Width;
  UINT32                        Height;

  if (!SetVideoPcdsFromConsoleGop (&GopHandle, &Gop)) {
    DEBUG ((DEBUG_INFO, "[Video] No usable GOP, native resolution not set\n"));
    return;
  }

  Width  = PcdGet32 (PcdVideoHorizontalResolution);
  Height = PcdGet32 (PcdVideoVerticalResolution);
  if ((Gop->Mode->Info != NULL) &&
      (Gop->Mode->Info->HorizontalResolution == Width) &&
      (Gop->Mode->Info->VerticalResolution == Height))
  {
    return;
  }

  DEBUG ((DEBUG_INFO, "[Video] GOP not in boot video mode, restarting the graphics console\n"));
  Consumer = GetGopConsumer (GopHandle);
  if (Consumer != NULL) {
    gBS->DisconnectController (GopHandle, Consumer, NULL);
  }

  gBS->ConnectController (GopHandle, NULL, NULL, TRUE);
}
