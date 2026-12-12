/** @file
  Shared contract for the Quark CSM settings variable.

  Written by the CsmSettings setup page and read through CsmVideoPolicyLib by
  LegacyBiosDxe, DenyOptionRomEfiImageLib and the legacy boot manager. A
  missing or malformed variable (including the older 2-byte layout) means
  the build defaults below.

  The options follow the usual UEFI firmware CSM page:
  - CSM Support:        Disabled means the CSM is not installed at all: no
                        legacy boot, no legacy option ROMs, no VBIOS.
  - Boot option filter: whether legacy boot options are offered.
  - Video OpROM policy: which image of a display card's option ROM runs.
                        UEFI: the card's EFI driver (GOP) is loaded and is
                        tried first; when the ROM has no EFI driver, or it
                        fails to start, the CSM video thunk (BiosVideoDxe)
                        drives the card through its VBIOS.
                        Legacy: the EFI driver is not loaded and the CSM
                        drives the card through its VBIOS. A card without a
                        VBIOS, or whose VBIOS gives no display, gets its EFI
                        driver after all.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef QUARK_CSM_SETTINGS_H_
#define QUARK_CSM_SETTINGS_H_

#define QUARK_CSM_SETTINGS_NAME  L"CsmSettings"
#define QUARK_CSM_SETTINGS_GUID \
  { 0x09a3668a, 0xb160, 0x4a3c, { 0xbc, 0x38, 0xbf, 0x71, 0xbf, 0x43, 0x78, 0xfe } }

#define QUARK_CSM_BOOT_FILTER_UEFI_AND_LEGACY  0
#define QUARK_CSM_BOOT_FILTER_UEFI_ONLY        1
#define QUARK_CSM_BOOT_FILTER_MAX              QUARK_CSM_BOOT_FILTER_UEFI_ONLY

#define QUARK_CSM_VIDEO_OPROM_UEFI    0
#define QUARK_CSM_VIDEO_OPROM_LEGACY  1
#define QUARK_CSM_VIDEO_OPROM_MAX     QUARK_CSM_VIDEO_OPROM_LEGACY

#define QUARK_CSM_DEFAULT_SUPPORT       1
#define QUARK_CSM_DEFAULT_BOOT_FILTER   QUARK_CSM_BOOT_FILTER_UEFI_AND_LEGACY
#define QUARK_CSM_DEFAULT_VIDEO_OPROM   QUARK_CSM_VIDEO_OPROM_UEFI

#pragma pack(1)
typedef struct {
  UINT8    CsmSupport;     ///< 1: install the CSM. 0: UEFI only.
  UINT8    BootFilter;     ///< QUARK_CSM_BOOT_FILTER_*
  UINT8    VideoOpRom;     ///< QUARK_CSM_VIDEO_OPROM_*
} QUARK_CSM_SETTINGS;
#pragma pack()

extern EFI_GUID  gQuarkCsmSettingsGuid;

//
// Marker installed (with a NULL interface) on a display controller's handle
// by BDS when its VBIOS gave no display under the Legacy video OpROM policy.
// DenyOptionRomEfiImageLib then lets that card's option ROM EFI driver load.
//
#define QUARK_CSM_VIDEO_EFI_OPROM_ALLOWED_GUID \
  { 0x92532b58, 0x0bf5, 0x44b7, { 0x99, 0x1b, 0x82, 0x10, 0x8d, 0x6f, 0xb6, 0x77 } }

extern EFI_GUID  gQuarkCsmVideoEfiOpRomAllowedGuid;

#endif
