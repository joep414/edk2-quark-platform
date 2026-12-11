/** @file
  Shared contract for the Quark CSM settings variable.

  Written by the CsmSettings setup page and read through CsmVideoPolicyLib by
  LegacyBiosDxe, DenyOptionRomEfiImageLib, the legacy boot manager and the
  platform boot manager. A missing or malformed variable means the build
  defaults below.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef QUARK_CSM_SETTINGS_H_
#define QUARK_CSM_SETTINGS_H_

#define QUARK_CSM_SETTINGS_NAME  L"CsmSettings"
#define QUARK_CSM_SETTINGS_GUID \
  { 0x09a3668a, 0xb160, 0x4a3c, { 0xbc, 0x38, 0xbf, 0x71, 0xbf, 0x43, 0x78, 0xfe } }

#define QUARK_CSM_VIDEO_ROM_UEFI_GOP      0   ///< GOP only, no VBIOS before boot
#define QUARK_CSM_VIDEO_ROM_LEGACY_VBIOS  1   ///< Never load the GOP, always VBIOS
#define QUARK_CSM_VIDEO_ROM_AUTO          2   ///< GOP, fall back to VBIOS if unusable
#define QUARK_CSM_VIDEO_ROM_MAX           QUARK_CSM_VIDEO_ROM_AUTO

#define QUARK_CSM_DEFAULT_ENABLE     0
#define QUARK_CSM_DEFAULT_VIDEO_ROM  QUARK_CSM_VIDEO_ROM_AUTO

///
/// Per-ROM record of whether the video card's GOP driver worked. Keyed by
/// vendor/device ID and a CRC32 of the whole option ROM image, so a
/// reflashed ROM is tried again.
///
#define QUARK_CSM_VIDEO_GOP_STATE_NAME  L"CsmVideoGopState"

#define QUARK_CSM_GOP_STATE_NONE     0   ///< No record for this ROM
#define QUARK_CSM_GOP_STATE_PENDING  1   ///< GOP loaded, not yet verified
#define QUARK_CSM_GOP_STATE_GOOD     2   ///< GOP produced a usable display
#define QUARK_CSM_GOP_STATE_BAD      3   ///< GOP failed, hung or produced no display

#pragma pack(1)
typedef struct {
  ///
  /// Legacy boot. 1: legacy boot options are offered. 0: no legacy boot
  /// options; the CSM is still loaded when a video card needs its VBIOS
  /// (see VideoRom).
  ///
  UINT8    CsmEnable;
  ///
  /// QUARK_CSM_VIDEO_ROM_*.
  ///
  UINT8    VideoRom;
} QUARK_CSM_SETTINGS;

typedef struct {
  UINT16    VendorId;
  UINT16    DeviceId;
  UINT32    RomCrc32;
  UINT8     State;      ///< QUARK_CSM_GOP_STATE_*
} QUARK_CSM_VIDEO_GOP_STATE;
#pragma pack()

extern EFI_GUID  gQuarkCsmSettingsGuid;

#endif
