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
    4. Else (no EDID, a bad EDID, or no mode fits the native resolution)
       the safe fallback of 800 x 600, which every monitor accepts. If the
       GOP has no 800 x 600 mode, the largest mode that fits in it, else
       the smallest mode of the GOP.

  A protocol notify on the first GOP install sets the boot video PCDs to that
  mode while the GOP driver is still starting, before GraphicsConsoleDxe
  binds to the GOP. The GOP then gets a single SetMode(); some option ROM GOP
  drivers output a blank picture after a second one. The EDID is read once:
  the mode is not selected again if the EDID appears or changes later.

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

//
// Resolution used when the EDID is missing or cannot be used.
//
#define FALLBACK_HORIZONTAL_RESOLUTION  800
#define FALLBACK_VERTICAL_RESOLUTION    600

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
  Find the GOP mode closest to a target resolution.

  @param[in]  Gop           Graphics Output Protocol.
  @param[in]  TargetWidth   Target horizontal resolution.
  @param[in]  TargetHeight  Target vertical resolution.
  @param[out] Width         Horizontal resolution of the selected mode.
  @param[out] Height        Vertical resolution of the selected mode.

  @return 3 = exact match, 2 = fits with the same aspect ratio, 1 = fits,
          0 = no mode fits (the smallest mode is returned).
**/
STATIC
UINT32
FindModeForTarget (
  IN  EFI_GRAPHICS_OUTPUT_PROTOCOL  *Gop,
  IN  UINT32                        TargetWidth,
  IN  UINT32                        TargetHeight,
  OUT UINT32                        *Width,
  OUT UINT32                        *Height
  )
{
  EFI_STATUS                            Status;
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION  *Info;
  UINTN                                 InfoSize;
  UINT32                                ModeIndex;
  UINT32                                H;
  UINT32                                V;
  UINT64                                Area;
  UINT32                                Rank;
  UINT32                                BestRank;
  UINT64                                BestArea;
  BOOLEAN                               Better;

  //
  // Within ranks 1 to 3 the larger area wins. Within rank 0 (nothing fits)
  // the smaller area wins, to stay as close to the target as possible.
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
    if ((H == TargetWidth) && (V == TargetHeight)) {
      Rank = 3;
    } else if ((H <= TargetWidth) && (V <= TargetHeight)) {
      Rank = ((UINT64)H * TargetHeight == (UINT64)V * TargetWidth) ? 2 : 1;
    }

    Area = (UINT64)H * V;
    if (BestArea == 0) {
      Better = TRUE;
    } else if (Rank != BestRank) {
      Better = (BOOLEAN)(Rank > BestRank);
    } else {
      Better = (BOOLEAN)((Rank == 0) ? (Area < BestArea) : (Area > BestArea));
    }

    if (Better) {
      BestRank = Rank;
      BestArea = Area;
      *Width   = H;
      *Height  = V;
    }
  }

  return BestRank;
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
  UINT32  NativeWidth;
  UINT32  NativeHeight;

  if ((Gop->Mode == NULL) || (Gop->Mode->MaxMode == 0)) {
    return FALSE;
  }

  NativeWidth  = 0;
  NativeHeight = 0;
  if (GetNativeResolution (Handle, &NativeWidth, &NativeHeight)) {
    DEBUG ((DEBUG_INFO, "[Video] Display native resolution %u x %u\n", NativeWidth, NativeHeight));
    if (FindModeForTarget (Gop, NativeWidth, NativeHeight, Width, Height) != 0) {
      return TRUE;
    }

    DEBUG ((DEBUG_INFO, "[Video] No GOP mode fits the native resolution\n"));
  } else {
    DEBUG ((DEBUG_INFO, "[Video] No usable EDID preferred timing\n"));
  }

  DEBUG ((
    DEBUG_INFO,
    "[Video] Using the safe fallback of %u x %u\n",
    FALLBACK_HORIZONTAL_RESOLUTION,
    FALLBACK_VERTICAL_RESOLUTION
    ));
  FindModeForTarget (Gop, FALLBACK_HORIZONTAL_RESOLUTION, FALLBACK_VERTICAL_RESOLUTION, Width, Height);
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

  @retval TRUE   The PCDs were set.
  @retval FALSE  There is no usable console GOP.
**/
STATIC
BOOLEAN
SetVideoPcdsFromConsoleGop (
  VOID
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

  return TRUE;
}

/**
  Runs when a GOP is installed. GOP drivers install it (with the EDID
  protocols) from their Start(), before ConnectController() moves on to the
  child handle, so the PCDs are set before GraphicsConsoleDxe binds to the
  GOP and it sets the mode only once. The event is closed once the PCDs are
  set, so the mode is selected only once.
**/
STATIC
VOID
EFIAPI
NativeResolutionNotify (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  if (SetVideoPcdsFromConsoleGop ()) {
    gBS->CloseEvent (Event);
  }
}

/**
  Register for GOP installs, to set the boot video PCDs to the native mode
  before GraphicsConsoleDxe starts on the GOP.
**/
VOID
PlatformRegisterNativeResolutionNotify (
  VOID
  )
{
  EFI_STATUS  Status;
  EFI_EVENT   Event;
  VOID        *Registration;

  Status = gBS->CreateEvent (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, NativeResolutionNotify, NULL, &Event);
  if (EFI_ERROR (Status)) {
    return;
  }

  Status = gBS->RegisterProtocolNotify (&gEfiGraphicsOutputProtocolGuid, Event, &Registration);
  if (EFI_ERROR (Status)) {
    gBS->CloseEvent (Event);
  }
}
