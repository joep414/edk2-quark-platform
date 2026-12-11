/** @file
  Video option ROM policy: when to use a video card's UEFI GOP driver and
  when to fall back to its legacy VBIOS through the CSM.

  Flow for QUARK_CSM_VIDEO_ROM_AUTO:
   1. PciBusDxe loads the GOP image from the option ROM. The image
      verification handler marks the ROM PENDING (first time only), or
      refuses the image if the ROM is already marked BAD, or if it was left
      PENDING by the previous boot (the GOP hung or crashed the system).
   2. LegacyBiosDxe loads the CSM when legacy boot is enabled, or when a
      display device needs its VBIOS: its ROM has a legacy image and no
      usable EFI driver, or its GOP is marked BAD.
   3. The platform boot manager connects the display and checks for a
      usable GOP. A PENDING ROM becomes GOOD or BAD. With no usable GOP the
      GOP driver is disconnected and BiosVideoDxe (VBIOS) started instead;
      if the CSM is not loaded, the system resets once so step 2 loads it.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef CSM_VIDEO_POLICY_LIB_H_
#define CSM_VIDEO_POLICY_LIB_H_

#include <Uefi.h>
#include <Guid/CsmSettings.h>
#include <Protocol/PciIo.h>

/**
  Read the CSM settings, substituting build defaults for a missing or
  malformed variable.
**/
VOID
EFIAPI
CsmVideoGetSettings (
  OUT QUARK_CSM_SETTINGS  *Settings
  );

/**
  TRUE when legacy boot options should be offered.
**/
BOOLEAN
EFIAPI
CsmVideoLegacyBootEnabled (
  VOID
  );

/**
  TRUE when PciIo is a VGA-compatible display controller (class 03/00).
**/
BOOLEAN
EFIAPI
CsmVideoIsDisplay (
  IN EFI_PCI_IO_PROTOCOL  *PciIo
  );

/**
  TRUE when the device's option ROM has an x86 legacy (VBIOS) image.
**/
BOOLEAN
EFIAPI
CsmVideoRomHasLegacyImage (
  IN EFI_PCI_IO_PROTOCOL  *PciIo
  );

/**
  TRUE when the device's option ROM has an EFI boot service driver this
  firmware can run (native machine type).
**/
BOOLEAN
EFIAPI
CsmVideoRomHasEfiDriver (
  IN EFI_PCI_IO_PROTOCOL  *PciIo
  );

/**
  Return the recorded QUARK_CSM_GOP_STATE_* for this device's current
  option ROM, or QUARK_CSM_GOP_STATE_NONE.
**/
UINT8
EFIAPI
CsmVideoGetGopState (
  IN EFI_PCI_IO_PROTOCOL  *PciIo
  );

/**
  Record State for this device's current option ROM.
**/
EFI_STATUS
EFIAPI
CsmVideoSetGopState (
  IN EFI_PCI_IO_PROTOCOL  *PciIo,
  IN UINT8                State
  );

/**
  TRUE when this display device should be driven by its VBIOS under the
  given settings (decided before the GOP has been tried this boot).
**/
BOOLEAN
EFIAPI
CsmVideoDeviceNeedsVbios (
  IN EFI_PCI_IO_PROTOCOL       *PciIo,
  IN CONST QUARK_CSM_SETTINGS  *Settings
  );

/**
  TRUE when any display device in the system needs its VBIOS, so the CSM
  must be loaded even with legacy boot disabled.
**/
BOOLEAN
EFIAPI
CsmVideoAnyDisplayNeedsVbios (
  VOID
  );

#endif
