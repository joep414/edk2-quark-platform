/** @file
  FmpDeviceLib instance that updates the Quark system firmware in SPI flash.

  The capsule payload is a complete flash image (the Quark FD). FmpDxe
  authenticates the capsule and checks its version and lowest supported
  version before this library is called. This library checks that the
  payload is a Quark firmware image and writes every firmware region of
  it. The NVRAM region (variables and fault tolerant write areas) is never
  written, so UEFI variables and settings survive an update.

  FmpDxe accepts any capsule version at or above the lowest supported
  version, including the running version and older ones. That allows a
  test board to be reflashed with builds that share a version number.
  Raise SYSTEM_FIRMWARE_LOWEST_SUPPORTED_VERSION to block rollback.

  Only 4 KB blocks that differ from the new image are written, so the boot
  block is only rewritten when it changed. If power is lost while the main
  firmware is written, the recovery module in the boot block
  (Feature/Recovery/RecoveryModuleLoadPei) can restore it from a USB disk.
  The Quark SoC has no redundant boot block: if power is lost while the
  boot block itself is written, the board must be reflashed with a SPI
  programmer.

  Copyright (c) Microsoft Corporation.<BR>
  Copyright (c) 2016 - 2019, Intel Corporation. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <PiDxe.h>
#include <LastAttemptStatus.h>
#include <Guid/SystemResourceTable.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/FmpDeviceLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/PrintLib.h>

#include "SpiFlashUpdate.h"

//
// Device library specific last attempt status codes, reported in the ESRT.
//
#define QUARK_FMP_ERROR_INVALID_SIZE     (LAST_ATTEMPT_STATUS_DEVICE_LIBRARY_MIN_ERROR_CODE_VALUE + 1)
#define QUARK_FMP_ERROR_INVALID_LAYOUT   (LAST_ATTEMPT_STATUS_DEVICE_LIBRARY_MIN_ERROR_CODE_VALUE + 2)
#define QUARK_FMP_ERROR_INVALID_PAYLOAD  (LAST_ATTEMPT_STATUS_DEVICE_LIBRARY_MIN_ERROR_CODE_VALUE + 3)
#define QUARK_FMP_ERROR_FLASH_WRITE      (LAST_ATTEMPT_STATUS_DEVICE_LIBRARY_MIN_ERROR_CODE_VALUE + 4)

//
// A firmware volume that every Quark firmware image must contain.
//
typedef struct {
  UINTN    Base;
  UINTN    Size;
} QUARK_FV_REGION;

//
// A range of flash written by an update.
//
typedef struct {
  UINTN    Base;
  UINTN    Size;
} QUARK_UPDATE_RANGE;

/**
  Get the firmware volumes that a payload must contain, as CPU addresses.

  @param[out] Regions  Three firmware volume regions.
**/
STATIC
VOID
GetRequiredFvRegions (
  OUT QUARK_FV_REGION  Regions[3]
  )
{
  Regions[0].Base = (UINTN)PcdGet32 (PcdFlashFvPayloadBase);
  Regions[0].Size = (UINTN)PcdGet32 (PcdFlashFvPayloadSize);
  Regions[1].Base = (UINTN)PcdGet32 (PcdFlashFvMainBase);
  Regions[1].Size = (UINTN)PcdGet32 (PcdFlashFvMainSize);
  Regions[2].Base = (UINTN)PcdGet32 (PcdFlashFvRecoveryBase);
  Regions[2].Size = (UINTN)PcdGet32 (PcdFlashFvRecoverySize);
}

/**
  Get the flash ranges written by an update, as CPU addresses, in the
  order they are written.

  The first range runs from the payload firmware volume up to the NVRAM
  region. The second runs from the end of the NVRAM region to the top of
  flash, and holds the RMU binary, the platform data and the boot block
  (FVRECOVERY with the reset vector). The boot block is written last.

  @param[out] Ranges  Two update ranges.

  @retval TRUE   The flash layout is valid.
  @retval FALSE  The flash layout is not what this library expects.
**/
STATIC
BOOLEAN
GetUpdateRanges (
  OUT QUARK_UPDATE_RANGE  Ranges[2]
  )
{
  UINTN  FlashBase;
  UINTN  FlashSize;
  UINTN  First;
  UINTN  NvStart;
  UINTN  NvEnd;

  //
  // Work in offsets from the flash base. Flash ends at 4 GB, so its end
  // address does not fit in a 32-bit UINTN.
  //
  FlashBase = (UINTN)PcdGet32 (PcdFlashAreaBaseAddress);
  FlashSize = (UINTN)PcdGet32 (PcdFlashAreaSize);
  First     = (UINTN)PcdGet32 (PcdFlashFvPayloadBase) - FlashBase;
  NvStart   = (UINTN)PcdGet32 (PcdFlashNvStorageVariableBase) - FlashBase;
  NvEnd     = (UINTN)PcdGet32 (PcdFlashNvStorageFtwSpareBase) - FlashBase +
              (UINTN)PcdGet32 (PcdFlashNvStorageFtwSpareSize);

  if ((First > NvStart) || (NvStart > NvEnd) || (NvEnd > FlashSize)) {
    return FALSE;
  }

  Ranges[0].Base = FlashBase + First;
  Ranges[0].Size = NvStart - First;
  Ranges[1].Base = FlashBase + NvEnd;
  Ranges[1].Size = FlashSize - NvEnd;
  return TRUE;
}

/**
  Check that a region of the payload holds a valid firmware volume, and
  that it is the same firmware volume as the one in flash.

  The payload follows the variable size authentication header of the
  capsule, so it may be at any alignment. Its header is copied to aligned
  memory before it is read.

  @param[in] PayloadFv  The region in the payload.
  @param[in] FlashFv    The same region in flash.
  @param[in] Size       Size of the region.

  @retval TRUE   The region holds a matching firmware volume.
  @retval FALSE  The region does not hold a matching firmware volume.
**/
STATIC
BOOLEAN
IsMatchingFv (
  IN CONST EFI_FIRMWARE_VOLUME_HEADER  *PayloadFv,
  IN CONST EFI_FIRMWARE_VOLUME_HEADER  *FlashFv,
  IN UINTN                             Size
  )
{
  EFI_FIRMWARE_VOLUME_HEADER            Header;
  EFI_FIRMWARE_VOLUME_EXT_HEADER        PayloadExt;
  CONST EFI_FIRMWARE_VOLUME_EXT_HEADER  *FlashExt;
  VOID                                  *AlignedHeader;
  UINT16                                Sum;

  if (Size < sizeof (EFI_FIRMWARE_VOLUME_HEADER)) {
    return FALSE;
  }

  CopyMem (&Header, PayloadFv, sizeof (Header));
  if ((Header.Signature != EFI_FVH_SIGNATURE) ||
      (Header.HeaderLength < sizeof (EFI_FIRMWARE_VOLUME_HEADER)) ||
      (Header.HeaderLength > Size) ||
      ((Header.HeaderLength & 1) != 0) ||
      (Header.FvLength > Size))
  {
    return FALSE;
  }

  AlignedHeader = AllocateCopyPool (Header.HeaderLength, PayloadFv);
  if (AlignedHeader == NULL) {
    return FALSE;
  }

  Sum = CalculateSum16 ((CONST UINT16 *)AlignedHeader, Header.HeaderLength);
  FreePool (AlignedHeader);
  if (Sum != 0) {
    return FALSE;
  }

  //
  // When the firmware volume in flash has a name, the payload must have
  // the same name, so an image for another platform is rejected.
  //
  if ((FlashFv->Signature == EFI_FVH_SIGNATURE) && (FlashFv->ExtHeaderOffset != 0)) {
    if ((Header.ExtHeaderOffset == 0) ||
        ((UINTN)Header.ExtHeaderOffset + sizeof (EFI_FIRMWARE_VOLUME_EXT_HEADER) > Size))
    {
      return FALSE;
    }

    CopyMem (&PayloadExt, (CONST UINT8 *)PayloadFv + Header.ExtHeaderOffset, sizeof (PayloadExt));
    FlashExt = (CONST EFI_FIRMWARE_VOLUME_EXT_HEADER *)((CONST UINT8 *)FlashFv + FlashFv->ExtHeaderOffset);
    if (!CompareGuid (&PayloadExt.FvName, &FlashExt->FvName)) {
      return FALSE;
    }
  }

  return TRUE;
}

/**
  Used to pass the FMP install function to this lib.  This allows the library to
  have control of the handle that the FMP instance is installed on.  This allows
  the library to use DriverBinding protocol model to locate its device(s) in the
  system.

  @param[in] Function  Function pointer to FMP install function.

  @retval EFI_UNSUPPORTED  Library doesn't use driver binding and only supports
                           a single instance.
**/
EFI_STATUS
EFIAPI
RegisterFmpInstaller (
  IN FMP_DEVICE_LIB_REGISTER_FMP_INSTALLER  Function
  )
{
  return EFI_UNSUPPORTED;
}

/**
  Provide a function to uninstall the Firmware Management Protocol instance from a
  device handle when the device is managed by a driver that follows the UEFI
  Driver Model.

  @param[in] Function  Function that uninstalls the Firmware Management Protocol.

  @retval EFI_UNSUPPORTED  The device is not managed by a driver that follows
                           the UEFI Driver Model.
**/
EFI_STATUS
EFIAPI
RegisterFmpUninstaller (
  IN FMP_DEVICE_LIB_REGISTER_FMP_UNINSTALLER  Function
  )
{
  return EFI_UNSUPPORTED;
}

/**
  Set the device context for the FmpDeviceLib services when the device is
  managed by a driver that follows the UEFI Driver Model.

  @param[in]      Handle   Device handle for the FmpDeviceLib services.
  @param[in, out] Context  Device context for the FmpDeviceLib services.

  @retval EFI_UNSUPPORTED  The device is not managed by a driver that follows
                           the UEFI Driver Model.
**/
EFI_STATUS
EFIAPI
FmpDeviceSetContext (
  IN EFI_HANDLE  Handle,
  IN OUT VOID    **Context
  )
{
  return EFI_UNSUPPORTED;
}

/**
  Returns the size, in bytes, of the firmware image currently stored in the
  firmware device.

  @param[out] Size  Pointer to the size, in bytes, of the firmware image
                    currently stored in the firmware device.

  @retval EFI_SUCCESS            The size was returned.
  @retval EFI_INVALID_PARAMETER  Size is NULL.
**/
EFI_STATUS
EFIAPI
FmpDeviceGetSize (
  OUT UINTN  *Size
  )
{
  if (Size == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  *Size = (UINTN)PcdGet32 (PcdFlashAreaSize);
  return EFI_SUCCESS;
}

/**
  Used to return a library supplied guid that will be the ImageTypeId guid of
  the FMP descriptor.

  @param[out] Guid  Double Guid Ptr that will be updated to point to guid.

  @return EFI_UNSUPPORTED  FmpDxe uses PcdFmpDeviceImageTypeIdGuid, which
                           FmpQuarkSystem.dsc sets to FMP_QUARK_SYSTEM.
**/
EFI_STATUS
EFIAPI
FmpDeviceGetImageTypeIdGuidPtr (
  OUT EFI_GUID  **Guid
  )
{
  return EFI_UNSUPPORTED;
}

/**
  Returns values used to fill in the AttributesSupported and AttributesSettings
  fields of the EFI_FIRMWARE_IMAGE_DESCRIPTOR structure.

  @param[out] Supported  Attributes supported by this firmware device.
  @param[out] Setting    Attributes settings for this firmware device.

  @retval EFI_SUCCESS            The attributes were returned.
  @retval EFI_INVALID_PARAMETER  Supported or Setting is NULL.
**/
EFI_STATUS
EFIAPI
FmpDeviceGetAttributes (
  OUT UINT64  *Supported,
  OUT UINT64  *Setting
  )
{
  if ((Supported == NULL) || (Setting == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  *Supported = (IMAGE_ATTRIBUTE_IMAGE_UPDATABLE         |
                IMAGE_ATTRIBUTE_RESET_REQUIRED          |
                IMAGE_ATTRIBUTE_AUTHENTICATION_REQUIRED |
                IMAGE_ATTRIBUTE_IN_USE);
  *Setting = (IMAGE_ATTRIBUTE_IMAGE_UPDATABLE         |
              IMAGE_ATTRIBUTE_RESET_REQUIRED          |
              IMAGE_ATTRIBUTE_AUTHENTICATION_REQUIRED |
              IMAGE_ATTRIBUTE_IN_USE);
  return EFI_SUCCESS;
}

/**
  Gets the current Lowest Supported Version.

  Every update writes the whole system firmware, so the value built into
  the running image is the lowest supported version of the device.

  @param[out] LowestSupportedVersion  The current Lowest Supported Version.

  @retval EFI_SUCCESS  The Lowest Supported Version was returned.
**/
EFI_STATUS
EFIAPI
FmpDeviceGetLowestSupportedVersion (
  OUT UINT32  *LowestSupportedVersion
  )
{
  if (LowestSupportedVersion == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  *LowestSupportedVersion = PcdGet32 (PcdSystemFirmwareFmpLowestSupportedVersion);
  return EFI_SUCCESS;
}

/**
  Returns the Null-terminated Unicode string that is used to fill in the
  VersionName field of the EFI_FIRMWARE_IMAGE_DESCRIPTOR structure.

  The string is the version as four dotted bytes, most significant first.

  @param[out] VersionString  The version string, allocated from pool.

  @retval EFI_SUCCESS            The version string was returned.
  @retval EFI_INVALID_PARAMETER  VersionString is NULL.
  @retval EFI_OUT_OF_RESOURCES   The string could not be allocated.
**/
EFI_STATUS
EFIAPI
FmpDeviceGetVersionString (
  OUT CHAR16  **VersionString
  )
{
  UINT32  Version;
  UINTN   Size;

  if (VersionString == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Version        = PcdGet32 (PcdSystemFirmwareFmpVersion);
  Size           = sizeof (L"255.255.255.255");
  *VersionString = AllocateZeroPool (Size);
  if (*VersionString == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  UnicodeSPrint (
    *VersionString,
    Size,
    L"%d.%d.%d.%d",
    (Version >> 24) & 0xFF,
    (Version >> 16) & 0xFF,
    (Version >> 8) & 0xFF,
    Version & 0xFF
    );
  return EFI_SUCCESS;
}

/**
  Gets the current running version.

  @param[out] Version  The current running version.

  @retval EFI_SUCCESS  The version was returned.
**/
EFI_STATUS
EFIAPI
FmpDeviceGetVersion (
  OUT UINT32  *Version
  )
{
  if (Version == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  *Version = PcdGet32 (PcdSystemFirmwareFmpVersion);
  return EFI_SUCCESS;
}

/**
  Returns the value used to fill in the HardwareInstance field of the
  EFI_FIRMWARE_IMAGE_DESCRIPTOR structure.

  @param[out] HardwareInstance  The hardware instance value.

  @retval EFI_UNSUPPORTED  There is one system firmware device.
**/
EFI_STATUS
EFIAPI
FmpDeviceGetHardwareInstance (
  OUT UINT64  *HardwareInstance
  )
{
  return EFI_UNSUPPORTED;
}

/**
  Returns a copy of the firmware image currently stored in the firmware device.

  @param[out]     Image      The current firmware image.
  @param[in, out] ImageSize  Size of the Image buffer. On return, the size of
                             the firmware image.

  The NVRAM region is returned erased (0xFF).

  @retval EFI_SUCCESS            The image was copied to Image.
  @retval EFI_UNSUPPORTED        The flash layout is not what this library
                                 expects.
  @retval EFI_BUFFER_TOO_SMALL   The buffer is too small. ImageSize holds the
                                 size needed.
  @retval EFI_INVALID_PARAMETER  Image or ImageSize is NULL.
**/
EFI_STATUS
EFIAPI
FmpDeviceGetImage (
  OUT    VOID   *Image,
  IN OUT UINTN  *ImageSize
  )
{
  UINTN               FlashBase;
  UINTN               FlashSize;
  QUARK_UPDATE_RANGE  Ranges[2];

  if ((Image == NULL) || (ImageSize == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  FlashSize = (UINTN)PcdGet32 (PcdFlashAreaSize);
  if (*ImageSize < FlashSize) {
    *ImageSize = FlashSize;
    return EFI_BUFFER_TOO_SMALL;
  }

  if (!GetUpdateRanges (Ranges)) {
    return EFI_UNSUPPORTED;
  }

  //
  // Copy the flash, but not the NVRAM region between the two update
  // ranges: it holds the UEFI variables, which are not part of the
  // firmware image and must not leak through GetImage(). It reads as
  // erased flash.
  //
  FlashBase  = (UINTN)PcdGet32 (PcdFlashAreaBaseAddress);
  *ImageSize = FlashSize;
  CopyMem (Image, (VOID *)FlashBase, FlashSize);
  SetMem (
    (UINT8 *)Image + (Ranges[0].Base + Ranges[0].Size - FlashBase),
    Ranges[1].Base - (Ranges[0].Base + Ranges[0].Size),
    0xFF
    );
  return EFI_SUCCESS;
}

/**
  Checks if a new firmware image is valid for the firmware device.

  @param[in]  Image           The new firmware image.
  @param[in]  ImageSize       Size of the new firmware image in bytes.
  @param[out] ImageUpdatable  Indicates if the new image is valid for update.

  @retval EFI_SUCCESS            The image was checked. ImageUpdatable holds
                                 the result.
  @retval EFI_INVALID_PARAMETER  ImageUpdatable is NULL.
**/
EFI_STATUS
EFIAPI
FmpDeviceCheckImage (
  IN  CONST VOID  *Image,
  IN  UINTN       ImageSize,
  OUT UINT32      *ImageUpdatable
  )
{
  UINT32  LastAttemptStatus;

  return FmpDeviceCheckImageWithStatus (Image, ImageSize, ImageUpdatable, &LastAttemptStatus);
}

/**
  Checks if a new firmware image is valid for the firmware device.

  The image must be a complete flash image of the same size as the flash
  part, with valid payload, main and boot block firmware volumes at the
  addresses this firmware uses. Named firmware volumes must have the same
  name as the ones in flash.

  @param[in]  Image              The new firmware image.
  @param[in]  ImageSize          Size of the new firmware image in bytes.
  @param[out] ImageUpdatable     Indicates if the new image is valid for update.
  @param[out] LastAttemptStatus  A device library specific status, reported in
                                 the ESRT when the image is not valid.

  @retval EFI_SUCCESS            The image was checked. ImageUpdatable holds
                                 the result.
  @retval EFI_INVALID_PARAMETER  ImageUpdatable or LastAttemptStatus is NULL.
**/
EFI_STATUS
EFIAPI
FmpDeviceCheckImageWithStatus (
  IN  CONST VOID  *Image,
  IN  UINTN       ImageSize,
  OUT UINT32      *ImageUpdatable,
  OUT UINT32      *LastAttemptStatus
  )
{
  UINTN               FlashBase;
  QUARK_FV_REGION     Regions[3];
  QUARK_UPDATE_RANGE  Ranges[2];
  UINTN               Index;
  UINTN               Offset;

  if (LastAttemptStatus == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  *LastAttemptStatus = LAST_ATTEMPT_STATUS_SUCCESS;

  if (ImageUpdatable == NULL) {
    *LastAttemptStatus = LAST_ATTEMPT_STATUS_DEVICE_LIBRARY_MIN_ERROR_CODE_VALUE;
    return EFI_INVALID_PARAMETER;
  }

  *ImageUpdatable = IMAGE_UPDATABLE_INVALID;

  if ((Image == NULL) || (ImageSize != (UINTN)PcdGet32 (PcdFlashAreaSize))) {
    DEBUG ((DEBUG_ERROR, "QuarkFmp: payload size 0x%x, expected 0x%x\n", ImageSize, PcdGet32 (PcdFlashAreaSize)));
    *ImageUpdatable    = IMAGE_UPDATABLE_INVALID_TYPE;
    *LastAttemptStatus = QUARK_FMP_ERROR_INVALID_SIZE;
    return EFI_SUCCESS;
  }

  if (!GetUpdateRanges (Ranges)) {
    DEBUG ((DEBUG_ERROR, "QuarkFmp: unexpected flash layout\n"));
    *LastAttemptStatus = QUARK_FMP_ERROR_INVALID_LAYOUT;
    return EFI_SUCCESS;
  }

  FlashBase = (UINTN)PcdGet32 (PcdFlashAreaBaseAddress);
  GetRequiredFvRegions (Regions);
  for (Index = 0; Index < ARRAY_SIZE (Regions); Index++) {
    Offset = Regions[Index].Base - FlashBase;
    if ((Regions[Index].Base < FlashBase) ||
        (Regions[Index].Size > ImageSize) ||
        (Offset > ImageSize - Regions[Index].Size) ||
        !IsMatchingFv (
           (CONST EFI_FIRMWARE_VOLUME_HEADER *)((CONST UINT8 *)Image + Offset),
           (CONST EFI_FIRMWARE_VOLUME_HEADER *)Regions[Index].Base,
           Regions[Index].Size
           ))
    {
      DEBUG ((DEBUG_ERROR, "QuarkFmp: no valid firmware volume at 0x%x\n", Regions[Index].Base));
      *ImageUpdatable    = IMAGE_UPDATABLE_INVALID_TYPE;
      *LastAttemptStatus = QUARK_FMP_ERROR_INVALID_PAYLOAD;
      return EFI_SUCCESS;
    }
  }

  *ImageUpdatable = IMAGE_UPDATABLE_VALID;
  return EFI_SUCCESS;
}

/**
  Updates a firmware device with a new firmware image.

  @param[in]  Image             The new firmware image.
  @param[in]  ImageSize         Size of the new firmware image in bytes.
  @param[in]  VendorCode        Not used.
  @param[in]  Progress          Progress callback.
  @param[in]  CapsuleFwVersion  Version of the new firmware image.
  @param[out] AbortReason       Not used.

  @retval EFI_SUCCESS  The firmware device was updated.
  @retval other        The update failed. See FmpDeviceSetImageWithStatus().
**/
EFI_STATUS
EFIAPI
FmpDeviceSetImage (
  IN  CONST VOID                                     *Image,
  IN  UINTN                                          ImageSize,
  IN  CONST VOID                                     *VendorCode        OPTIONAL,
  IN  EFI_FIRMWARE_MANAGEMENT_UPDATE_IMAGE_PROGRESS  Progress           OPTIONAL,
  IN  UINT32                                         CapsuleFwVersion,
  OUT CHAR16                                         **AbortReason
  )
{
  UINT32  LastAttemptStatus;

  return FmpDeviceSetImageWithStatus (
           Image,
           ImageSize,
           VendorCode,
           Progress,
           CapsuleFwVersion,
           AbortReason,
           &LastAttemptStatus
           );
}

/**
  Updates a firmware device with a new firmware image.

  Writes the firmware regions of the image in order, ending with the boot
  block. The NVRAM region is not written.

  @param[in]  Image              The new firmware image.
  @param[in]  ImageSize          Size of the new firmware image in bytes.
  @param[in]  VendorCode         Not used.
  @param[in]  Progress           Progress callback.
  @param[in]  CapsuleFwVersion   Version of the new firmware image.
  @param[out] AbortReason        Not used.
  @param[out] LastAttemptStatus  A device library specific status, reported in
                                 the ESRT when the update fails.

  @retval EFI_SUCCESS            The firmware device was updated.
  @retval EFI_ABORTED            The image is not valid for this device.
  @retval EFI_INVALID_PARAMETER  LastAttemptStatus is NULL.
  @retval EFI_DEVICE_ERROR       Writing flash failed.
**/
EFI_STATUS
EFIAPI
FmpDeviceSetImageWithStatus (
  IN  CONST VOID                                     *Image,
  IN  UINTN                                          ImageSize,
  IN  CONST VOID                                     *VendorCode        OPTIONAL,
  IN  EFI_FIRMWARE_MANAGEMENT_UPDATE_IMAGE_PROGRESS  Progress           OPTIONAL,
  IN  UINT32                                         CapsuleFwVersion,
  OUT CHAR16                                         **AbortReason,
  OUT UINT32                                         *LastAttemptStatus
  )
{
  EFI_STATUS          Status;
  UINT32              Updatable;
  QUARK_UPDATE_RANGE  Ranges[2];
  UINTN               FlashBase;
  UINTN               TotalSize;
  UINTN               DoneSize;
  UINTN               StartPercentage;
  UINTN               EndPercentage;
  UINTN               Index;

  if (LastAttemptStatus == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Status = FmpDeviceCheckImageWithStatus (Image, ImageSize, &Updatable, LastAttemptStatus);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  if (Updatable != IMAGE_UPDATABLE_VALID) {
    if (*LastAttemptStatus == LAST_ATTEMPT_STATUS_SUCCESS) {
      *LastAttemptStatus = QUARK_FMP_ERROR_INVALID_PAYLOAD;
    }

    return EFI_ABORTED;
  }

  if (!GetUpdateRanges (Ranges)) {
    *LastAttemptStatus = QUARK_FMP_ERROR_INVALID_LAYOUT;
    return EFI_ABORTED;
  }

  DEBUG ((DEBUG_INFO, "QuarkFmp: updating system firmware to version 0x%08x\n", CapsuleFwVersion));

  FlashBase = (UINTN)PcdGet32 (PcdFlashAreaBaseAddress);
  TotalSize = 0;
  for (Index = 0; Index < ARRAY_SIZE (Ranges); Index++) {
    TotalSize += Ranges[Index].Size;
  }

  //
  // Report 0% to 100% across all ranges. FmpDxe scales this into its own
  // progress range.
  //
  DoneSize = 0;
  for (Index = 0; Index < ARRAY_SIZE (Ranges); Index++) {
    StartPercentage = (DoneSize * 100) / TotalSize;
    EndPercentage   = ((DoneSize + Ranges[Index].Size) * 100) / TotalSize;
    Status          = SpiFlashUpdateRange (
                        Ranges[Index].Base,
                        (CONST UINT8 *)Image + (Ranges[Index].Base - FlashBase),
                        Ranges[Index].Size,
                        Progress,
                        StartPercentage,
                        EndPercentage
                        );
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "QuarkFmp: update of 0x%x-0x%x failed - %r\n", Ranges[Index].Base, Ranges[Index].Base + Ranges[Index].Size, Status));
      *LastAttemptStatus = QUARK_FMP_ERROR_FLASH_WRITE;
      return EFI_DEVICE_ERROR;
    }

    DoneSize += Ranges[Index].Size;
  }

  *LastAttemptStatus = LAST_ATTEMPT_STATUS_SUCCESS;
  return EFI_SUCCESS;
}

/**
  Lock the firmware device that contains a firmware image.

  PlatformFlashLockPolicy() in PlatformHelperLib write protects every range
  this library updates, except when the boot mode is BOOT_ON_FLASH_UPDATE
  or BOOT_IN_RECOVERY_MODE. This library has nothing more to lock.

  @retval EFI_UNSUPPORTED  The firmware device does not support locking.
**/
EFI_STATUS
EFIAPI
FmpDeviceLock (
  VOID
  )
{
  return EFI_UNSUPPORTED;
}
