/** @file
  Access to the CSM settings (see Guid/CsmSettings.h).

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
  TRUE when the CSM should be installed.
**/
BOOLEAN
EFIAPI
CsmVideoCsmSupportEnabled (
  VOID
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
  TRUE when PciIo is a VGA-compatible display controller (class 03, subclass 00).
**/
BOOLEAN
EFIAPI
CsmVideoIsDisplay (
  IN EFI_PCI_IO_PROTOCOL  *PciIo
  );

/**
  Find an image of the given PCI code type in the device's option ROM
  (PciIo->RomImage).

  @param[in]      PciIo     Device whose option ROM is searched.
  @param[in]      CodeType  PCI_CODE_TYPE_PCAT_IMAGE (VBIOS) or
                            PCI_CODE_TYPE_EFI_IMAGE.
  @param[in, out] Offset    On input, the lowest ROM offset to accept. On
                            output, the offset of the image found.
  @param[out]     Size      Length of the image found, in bytes.

  @retval TRUE   An image was found.
  @retval FALSE  None was found, or the ROM's image chain is malformed.
**/
BOOLEAN
EFIAPI
CsmVideoFindRomImage (
  IN     EFI_PCI_IO_PROTOCOL  *PciIo,
  IN     UINT8                CodeType,
  IN OUT UINT64               *Offset,
  OUT    UINT64               *Size
  );

#endif
