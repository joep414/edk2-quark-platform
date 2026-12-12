/** @file
  Quark recovery module.

  PEI enters BOOT_IN_RECOVERY_MODE when the FvMain header in flash is not
  valid, when ForceRecovery.efi set the force recovery sticky bit, or when
  the shield RESET button is held during boot. DxeIpl then calls
  LoadRecoveryCapsule() below instead of loading DXE from flash.

  LoadRecoveryCapsule() reads the system firmware update capsule from a
  recovery device: FatPei finds the file PcdRecoveryFileName on a FAT disk,
  for example a USB stick. It is the same signed capsule as for a normal
  update. This module:

  1. checks the capsule layout: one system firmware image for this
     platform's ImageTypeId, and no embedded drivers;
  2. authenticates the image with the PKCS7 certificates FmpDxe uses
     (PcdFmpDevicePkcs7CertBufferXdr), before anything in it is used;
  3. copies the payload and main firmware volumes of the flash image in the
     capsule to memory and publishes them, so DXE runs from the capsule and
     not from the damaged flash;
  4. passes the capsule to DXE in a capsule HOB. In recovery mode BDS runs
     ProcessCapsules(), and FmpDxe writes the capsule to flash and resets.

  The capsule version is not checked: recovery accepts any authenticated
  image for this platform.

  When no valid capsule is found, the board resets after a delay. A board
  whose flash FvMain is damaged returns to recovery, so a recovery disk can
  be plugged in meanwhile. After ForceRecovery.efi or the RESET button, the
  sticky bit is already clear and the board boots normally.

  Caution: the capsule is external input. Every header is checked against
  the size of the file before it is used.

  Copyright (c) 2016 - 2019, Intel Corporation. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <PiPei.h>
#include <Uefi/UefiSpec.h>
#include <Guid/FmpCapsule.h>
#include <Guid/WinCertificate.h>
#include <Protocol/FirmwareManagement.h>
#include <Ppi/RecoveryModule.h>
#include <Ppi/DeviceRecoveryModule.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/FmpAuthenticationLib.h>
#include <Library/HobLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/PeiServicesLib.h>
#include <Library/ResetSystemLib.h>
#include <Library/TimerLib.h>

//
// Seconds to wait before the reset that follows a failed recovery.
//
#define RECOVERY_RETRY_DELAY_SECONDS  10

//
// FMP payload header added by GenerateCapsule --fw-version, as defined by
// FmpDevicePkg FmpPayloadHeaderLibV1 (which is DXE only).
//
#define FMP_PAYLOAD_HEADER_SIGNATURE  SIGNATURE_32 ('M', 'S', 'S', '1')

typedef struct {
  UINT32    Signature;
  UINT32    HeaderSize;
  UINT32    FwVersion;
  UINT32    LowestSupportedVersion;
} FMP_PAYLOAD_HEADER;

EFI_STATUS
EFIAPI
LoadRecoveryCapsule (
  IN EFI_PEI_SERVICES             **PeiServices,
  IN EFI_PEI_RECOVERY_MODULE_PPI  *This
  );

STATIC EFI_PEI_RECOVERY_MODULE_PPI  mRecoveryPpi = {
  LoadRecoveryCapsule
};

STATIC EFI_PEI_PPI_DESCRIPTOR  mRecoveryPpiList = {
  (EFI_PEI_PPI_DESCRIPTOR_PPI | EFI_PEI_PPI_DESCRIPTOR_TERMINATE_LIST),
  &gEfiPeiRecoveryModulePpiGuid,
  &mRecoveryPpi
};

/**
  Authenticate a system firmware image with each certificate of
  PcdFmpDevicePkcs7CertBufferXdr, as FmpDxe does.

  @param[in] Image      The image, starting with its
                        EFI_FIRMWARE_IMAGE_AUTHENTICATION.
  @param[in] ImageSize  Size of the image in bytes.

  @retval TRUE   One of the certificates authenticates the image.
  @retval FALSE  None does.
**/
STATIC
BOOLEAN
AuthenticateImage (
  IN CONST VOID  *Image,
  IN UINTN       ImageSize
  )
{
  CONST UINT8  *Xdr;
  CONST UINT8  *XdrEnd;
  UINT32       KeyLength;

  Xdr    = PcdGetPtr (PcdFmpDevicePkcs7CertBufferXdr);
  XdrEnd = Xdr + PcdGetSize (PcdFmpDevicePkcs7CertBufferXdr);

  //
  // Each certificate is a big endian UINT32 length followed by the
  // certificate, padded to a multiple of 4 bytes.
  //
  while ((Xdr != NULL) && ((UINTN)(XdrEnd - Xdr) >= sizeof (UINT32))) {
    KeyLength = SwapBytes32 (ReadUnaligned32 ((CONST UINT32 *)Xdr));
    Xdr      += sizeof (UINT32);
    if ((KeyLength == 0) || (KeyLength > (UINTN)(XdrEnd - Xdr))) {
      break;
    }

    if (!RETURN_ERROR (
           AuthenticateFmpImage (
             (EFI_FIRMWARE_IMAGE_AUTHENTICATION *)Image,
             ImageSize,
             Xdr,
             KeyLength
             )
           ))
    {
      return TRUE;
    }

    if (ALIGN_VALUE (KeyLength, 4) > (UINTN)(XdrEnd - Xdr)) {
      break;
    }

    Xdr += ALIGN_VALUE (KeyLength, 4);
  }

  return FALSE;
}

/**
  Find the authenticated system firmware image in an FMP capsule.

  @param[in]  Capsule      The capsule file.
  @param[in]  CapsuleSize  Size of the file in bytes.
  @param[out] Image        The image, starting with its authentication
                           header.
  @param[out] ImageSize    Size of the image in bytes.

  @retval EFI_SUCCESS             The capsule holds one authenticated system
                                  firmware image for this platform.
  @retval EFI_UNSUPPORTED         The capsule is not a system firmware
                                  capsule for this platform.
  @retval EFI_VOLUME_CORRUPTED    A header is not consistent with the file.
  @retval EFI_SECURITY_VIOLATION  The image is not signed by a trusted
                                  certificate.
**/
STATIC
EFI_STATUS
GetCapsuleImage (
  IN  VOID   *Capsule,
  IN  UINTN  CapsuleSize,
  OUT UINT8  **Image,
  OUT UINTN  *ImageSize
  )
{
  EFI_CAPSULE_HEADER                            *CapsuleHeader;
  EFI_FIRMWARE_MANAGEMENT_CAPSULE_HEADER        *FmpHeader;
  EFI_FIRMWARE_MANAGEMENT_CAPSULE_IMAGE_HEADER  *ImageHeader;
  UINTN                                         FmpSize;
  UINT64                                        ItemOffset;
  UINTN                                         ImageHeaderSize;
  UINTN                                         Remaining;

  CapsuleHeader = Capsule;
  if ((CapsuleSize < sizeof (EFI_CAPSULE_HEADER)) ||
      (CapsuleHeader->HeaderSize < sizeof (EFI_CAPSULE_HEADER)) ||
      (CapsuleHeader->HeaderSize > CapsuleSize) ||
      (CapsuleHeader->CapsuleImageSize != CapsuleSize))
  {
    return EFI_VOLUME_CORRUPTED;
  }

  if (!CompareGuid (&CapsuleHeader->CapsuleGuid, &gEfiFmpCapsuleGuid)) {
    DEBUG ((DEBUG_ERROR, "Recovery: %g is not an FMP capsule\n", &CapsuleHeader->CapsuleGuid));
    return EFI_UNSUPPORTED;
  }

  //
  // One payload item, the system firmware image, and no embedded driver.
  //
  FmpHeader = (EFI_FIRMWARE_MANAGEMENT_CAPSULE_HEADER *)((UINT8 *)Capsule + CapsuleHeader->HeaderSize);
  FmpSize   = CapsuleSize - CapsuleHeader->HeaderSize;
  if ((FmpSize < sizeof (EFI_FIRMWARE_MANAGEMENT_CAPSULE_HEADER) + sizeof (UINT64)) ||
      (FmpHeader->Version != EFI_FIRMWARE_MANAGEMENT_CAPSULE_HEADER_INIT_VERSION))
  {
    return EFI_VOLUME_CORRUPTED;
  }

  if ((FmpHeader->EmbeddedDriverCount != 0) || (FmpHeader->PayloadItemCount != 1)) {
    DEBUG ((
      DEBUG_ERROR,
      "Recovery: capsule has %d drivers and %d images, expected 0 and 1\n",
      FmpHeader->EmbeddedDriverCount,
      FmpHeader->PayloadItemCount
      ));
    return EFI_UNSUPPORTED;
  }

  ItemOffset = ReadUnaligned64 ((UINT64 *)(FmpHeader + 1));
  if ((ItemOffset < sizeof (EFI_FIRMWARE_MANAGEMENT_CAPSULE_HEADER) + sizeof (UINT64)) ||
      (ItemOffset >= FmpSize))
  {
    return EFI_VOLUME_CORRUPTED;
  }

  ImageHeader = (EFI_FIRMWARE_MANAGEMENT_CAPSULE_IMAGE_HEADER *)((UINT8 *)FmpHeader + (UINTN)ItemOffset);
  Remaining   = FmpSize - (UINTN)ItemOffset;

  //
  // Version 1 headers end before UpdateHardwareInstance, version 2 headers
  // before ImageCapsuleSupport.
  //
  if (Remaining < OFFSET_OF (EFI_FIRMWARE_MANAGEMENT_CAPSULE_IMAGE_HEADER, UpdateHardwareInstance)) {
    return EFI_VOLUME_CORRUPTED;
  }

  if (ImageHeader->Version == 1) {
    ImageHeaderSize = OFFSET_OF (EFI_FIRMWARE_MANAGEMENT_CAPSULE_IMAGE_HEADER, UpdateHardwareInstance);
  } else if (ImageHeader->Version == 2) {
    ImageHeaderSize = OFFSET_OF (EFI_FIRMWARE_MANAGEMENT_CAPSULE_IMAGE_HEADER, ImageCapsuleSupport);
  } else {
    ImageHeaderSize = sizeof (EFI_FIRMWARE_MANAGEMENT_CAPSULE_IMAGE_HEADER);
  }

  if (Remaining < ImageHeaderSize) {
    return EFI_VOLUME_CORRUPTED;
  }

  Remaining -= ImageHeaderSize;
  if ((ImageHeader->UpdateImageSize > Remaining) ||
      (ImageHeader->UpdateVendorCodeSize > Remaining - ImageHeader->UpdateImageSize))
  {
    return EFI_VOLUME_CORRUPTED;
  }

  if (!CompareGuid (&ImageHeader->UpdateImageTypeId, PcdGetPtr (PcdSystemFmpCapsuleImageTypeIdGuid))) {
    DEBUG ((DEBUG_ERROR, "Recovery: image type %g is not this platform's system firmware\n", &ImageHeader->UpdateImageTypeId));
    return EFI_UNSUPPORTED;
  }

  *Image     = (UINT8 *)ImageHeader + ImageHeaderSize;
  *ImageSize = ImageHeader->UpdateImageSize;

  if (!AuthenticateImage (*Image, *ImageSize)) {
    DEBUG ((DEBUG_ERROR, "Recovery: capsule image is not signed by a trusted certificate\n"));
    return EFI_SECURITY_VIOLATION;
  }

  return EFI_SUCCESS;
}

/**
  Find the flash image in an authenticated system firmware image.

  The image is the EFI_FIRMWARE_IMAGE_AUTHENTICATION header, the FMP
  payload header and the complete flash image.

  @param[in]  Image      The authenticated image.
  @param[in]  ImageSize  Size of the image in bytes.
  @param[out] Flash      The flash image.

  @retval EFI_SUCCESS           The flash image was found.
  @retval EFI_VOLUME_CORRUPTED  The image does not hold a flash image of
                                this platform's flash size.
**/
STATIC
EFI_STATUS
GetFlashImage (
  IN  UINT8  *Image,
  IN  UINTN  ImageSize,
  OUT UINT8  **Flash
  )
{
  EFI_FIRMWARE_IMAGE_AUTHENTICATION  *Auth;
  FMP_PAYLOAD_HEADER                 PayloadHeader;
  UINTN                              AuthSize;
  UINTN                              Remaining;

  //
  // AuthenticateFmpImage() already checked these sizes; check them again
  // so this function stands on its own.
  //
  Auth = (EFI_FIRMWARE_IMAGE_AUTHENTICATION *)Image;
  if (ImageSize < OFFSET_OF (EFI_FIRMWARE_IMAGE_AUTHENTICATION, AuthInfo) + sizeof (WIN_CERTIFICATE)) {
    return EFI_VOLUME_CORRUPTED;
  }

  AuthSize = OFFSET_OF (EFI_FIRMWARE_IMAGE_AUTHENTICATION, AuthInfo) + ReadUnaligned32 (&Auth->AuthInfo.Hdr.dwLength);
  if ((AuthSize > ImageSize) || (ImageSize - AuthSize < sizeof (FMP_PAYLOAD_HEADER))) {
    return EFI_VOLUME_CORRUPTED;
  }

  CopyMem (&PayloadHeader, Image + AuthSize, sizeof (PayloadHeader));
  Remaining = ImageSize - AuthSize;
  if ((PayloadHeader.Signature != FMP_PAYLOAD_HEADER_SIGNATURE) ||
      (PayloadHeader.HeaderSize < sizeof (FMP_PAYLOAD_HEADER)) ||
      (PayloadHeader.HeaderSize > Remaining))
  {
    return EFI_VOLUME_CORRUPTED;
  }

  Remaining -= PayloadHeader.HeaderSize;
  if (Remaining != (UINTN)PcdGet32 (PcdFlashAreaSize)) {
    DEBUG ((DEBUG_ERROR, "Recovery: flash image size 0x%x, expected 0x%x\n", Remaining, PcdGet32 (PcdFlashAreaSize)));
    return EFI_VOLUME_CORRUPTED;
  }

  DEBUG ((
    DEBUG_INFO,
    "Recovery: capsule version 0x%08x, lowest supported 0x%08x\n",
    PayloadHeader.FwVersion,
    PayloadHeader.LowestSupportedVersion
    ));

  *Flash = Image + AuthSize + PayloadHeader.HeaderSize;
  return EFI_SUCCESS;
}

/**
  Copy a firmware volume of the flash image to memory.

  @param[in]  Flash       The flash image.
  @param[in]  Base        CPU address of the volume in flash.
  @param[in]  RegionSize  Size of the flash region that holds it.
  @param[out] Volume      The copy, aligned as the volume requires.

  @retval EFI_SUCCESS           The volume was copied.
  @retval EFI_VOLUME_CORRUPTED  The region does not hold a valid volume.
  @retval EFI_OUT_OF_RESOURCES  No memory for the copy.
**/
STATIC
EFI_STATUS
CopyFirmwareVolume (
  IN  CONST UINT8                  *Flash,
  IN  UINTN                        Base,
  IN  UINTN                        RegionSize,
  OUT EFI_FIRMWARE_VOLUME_HEADER   **Volume
  )
{
  UINTN                       FlashBase;
  UINTN                       Offset;
  EFI_FIRMWARE_VOLUME_HEADER  Header;
  EFI_FIRMWARE_VOLUME_HEADER  *Copy;
  UINTN                       Alignment;

  FlashBase = (UINTN)PcdGet32 (PcdFlashAreaBaseAddress);
  Offset    = Base - FlashBase;
  if ((Base < FlashBase) ||
      (RegionSize < sizeof (Header)) ||
      (RegionSize > (UINTN)PcdGet32 (PcdFlashAreaSize)) ||
      (Offset > (UINTN)PcdGet32 (PcdFlashAreaSize) - RegionSize))
  {
    return EFI_VOLUME_CORRUPTED;
  }

  CopyMem (&Header, Flash + Offset, sizeof (Header));
  if ((Header.Signature != EFI_FVH_SIGNATURE) ||
      (Header.HeaderLength < sizeof (Header)) ||
      ((Header.HeaderLength & 1) != 0) ||
      (Header.FvLength < Header.HeaderLength) ||
      (Header.FvLength > RegionSize))
  {
    return EFI_VOLUME_CORRUPTED;
  }

  Alignment = (UINTN)1 << ((Header.Attributes & EFI_FVB2_ALIGNMENT) >> 16);
  if (Alignment < EFI_PAGE_SIZE) {
    Alignment = EFI_PAGE_SIZE;
  }

  Copy = AllocateAlignedPages (EFI_SIZE_TO_PAGES ((UINTN)Header.FvLength), Alignment);
  if (Copy == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  CopyMem (Copy, Flash + Offset, (UINTN)Header.FvLength);
  if (CalculateSum16 ((UINT16 *)Copy, Copy->HeaderLength) != 0) {
    FreeAlignedPages (Copy, EFI_SIZE_TO_PAGES ((UINTN)Header.FvLength));
    return EFI_VOLUME_CORRUPTED;
  }

  *Volume = Copy;
  return EFI_SUCCESS;
}

/**
  Use an authenticated recovery capsule: publish the firmware volumes of
  its flash image and pass the capsule to DXE.

  @param[in] Capsule      The capsule file.
  @param[in] CapsuleSize  Size of the file in bytes.

  @retval EFI_SUCCESS  DXE will run from the capsule and apply it.
  @retval other        The capsule cannot be used.
**/
STATIC
EFI_STATUS
ProcessRecoveryCapsule (
  IN VOID   *Capsule,
  IN UINTN  CapsuleSize
  )
{
  EFI_STATUS                  Status;
  UINT8                       *Image;
  UINTN                       ImageSize;
  UINT8                       *Flash;
  EFI_FIRMWARE_VOLUME_HEADER  *FvMain;
  EFI_FIRMWARE_VOLUME_HEADER  *FvPayload;

  Status = GetCapsuleImage (Capsule, CapsuleSize, &Image, &ImageSize);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = GetFlashImage (Image, ImageSize, &Flash);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = CopyFirmwareVolume (
             Flash,
             (UINTN)PcdGet32 (PcdFlashFvMainBase),
             (UINTN)PcdGet32 (PcdFlashFvMainSize),
             &FvMain
             );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "Recovery: no valid FvMain in the capsule - %r\n", Status));
    return Status;
  }

  Status = CopyFirmwareVolume (
             Flash,
             (UINTN)PcdGet32 (PcdFlashFvPayloadBase),
             (UINTN)PcdGet32 (PcdFlashFvPayloadSize),
             &FvPayload
             );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "Recovery: no valid payload FV in the capsule - %r\n", Status));
    return Status;
  }

  //
  // Publish the volumes as PlatformEarlyInit does for the ones in flash.
  // Installing the FV info processes the compressed FvMain inside it at
  // once, so DxeIpl finds the DXE core in it.
  //
  DEBUG ((DEBUG_INFO, "Recovery: FvMain at %p, payload FV at %p\n", FvMain, FvPayload));
  BuildFvHob ((UINTN)FvMain, FvMain->FvLength);
  BuildFvHob ((UINTN)FvPayload, FvPayload->FvLength);
  PeiServicesInstallFvInfoPpi (NULL, FvMain, (UINT32)FvMain->FvLength, NULL, NULL);

  //
  // Hand the capsule to DXE, as CapsulePei does for an update capsule.
  // ProcessCapsules() in BDS applies it.
  //
  BuildCvHob ((UINTN)Capsule, CapsuleSize);
  return EFI_SUCCESS;
}

/**
  Load the recovery capsule from a recovery device and prepare DXE to run
  from it.

  Never returns an error: when no valid capsule is found, the board resets
  after a delay.

  @param[in] PeiServices  General purpose services available to every PEIM.
  @param[in] This         This PPI.

  @retval EFI_SUCCESS  The capsule was loaded and its firmware volumes
                       published.
**/
EFI_STATUS
EFIAPI
LoadRecoveryCapsule (
  IN EFI_PEI_SERVICES             **PeiServices,
  IN EFI_PEI_RECOVERY_MODULE_PPI  *This
  )
{
  EFI_STATUS                          Status;
  EFI_PEI_DEVICE_RECOVERY_MODULE_PPI  *Device;
  UINTN                               Instance;
  UINTN                               Count;
  UINTN                               Index;
  UINTN                               CapsuleSize;
  EFI_GUID                            CapsuleType;
  VOID                                *Capsule;

  DEBUG ((DEBUG_INFO, "Recovery: looking for %s\n", (CHAR16 *)PcdGetPtr (PcdRecoveryFileName)));

  for (Instance = 0; ; Instance++) {
    Status = PeiServicesLocatePpi (&gEfiPeiDeviceRecoveryModulePpiGuid, Instance, NULL, (VOID **)&Device);
    if (EFI_ERROR (Status)) {
      break;
    }

    Count  = 0;
    Status = Device->GetNumberRecoveryCapsules (PeiServices, Device, &Count);
    if (EFI_ERROR (Status)) {
      continue;
    }

    for (Index = 1; Index <= Count; Index++) {
      CapsuleSize = 0;
      Status      = Device->GetRecoveryCapsuleInfo (PeiServices, Device, Index, &CapsuleSize, &CapsuleType);
      if (EFI_ERROR (Status) || (CapsuleSize == 0)) {
        continue;
      }

      Capsule = AllocatePages (EFI_SIZE_TO_PAGES (CapsuleSize));
      if (Capsule == NULL) {
        DEBUG ((DEBUG_ERROR, "Recovery: no memory for a 0x%x byte capsule\n", CapsuleSize));
        continue;
      }

      Status = Device->LoadRecoveryCapsule (PeiServices, Device, Index, Capsule);
      if (!EFI_ERROR (Status)) {
        Status = ProcessRecoveryCapsule (Capsule, CapsuleSize);
      }

      if (!EFI_ERROR (Status)) {
        DEBUG ((DEBUG_INFO, "Recovery: capsule loaded, booting DXE from it\n"));
        return EFI_SUCCESS;
      }

      DEBUG ((DEBUG_ERROR, "Recovery: capsule %d of device %d not used - %r\n", Index, Instance, Status));
      FreePages (Capsule, EFI_SIZE_TO_PAGES (CapsuleSize));
    }
  }

  DEBUG ((
    DEBUG_ERROR,
    "Recovery: no valid %s found. Resetting in %d seconds.\n",
    (CHAR16 *)PcdGetPtr (PcdRecoveryFileName),
    RECOVERY_RETRY_DELAY_SECONDS
    ));
  MicroSecondDelay (RECOVERY_RETRY_DELAY_SECONDS * 1000 * 1000);
  ResetCold ();
  CpuDeadLoop ();
  return EFI_NOT_FOUND;
}

/**
  Install the recovery module PPI.

  @param[in] FileHandle   Handle of this PEIM.
  @param[in] PeiServices  General purpose services available to every PEIM.

  @return Status of installing the PPI.
**/
EFI_STATUS
EFIAPI
RecoveryModuleLoadPeiEntry (
  IN       EFI_PEI_FILE_HANDLE  FileHandle,
  IN CONST EFI_PEI_SERVICES     **PeiServices
  )
{
  return PeiServicesInstallPpi (&mRecoveryPpiList);
}
