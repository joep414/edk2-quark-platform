/** @file
  Video OpROM policy for the CSM Settings page.

  PciBusDxe loads EFI images found in a device's option ROM through
  gBS->LoadImage() with a device path of the form <PCI device>/Offset(..)
  (a MEDIA_RELATIVE_OFFSET_RANGE_DP node). When "Video OpROM policy" is
  Legacy and the CSM is enabled, this handler refuses such images for
  VGA-compatible display controllers whose option ROM also holds a legacy
  (PC-AT) image, so the card is driven through its VBIOS by the CSM video
  thunk (BiosVideoDxe). A card without a VBIOS keeps its EFI driver, so it
  still has a working display. When the VBIOS gives no display, BDS marks
  the card with gQuarkCsmVideoEfiOpRomAllowedGuid and loads its EFI driver,
  which this handler then allows. Otherwise every image is allowed and normal
  driver binding applies: the card's EFI driver is tried first, and the
  VBIOS is used when the ROM has no EFI driver or it fails to start.

  Option ROM images of other devices are not affected.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <PiDxe.h>
#include <IndustryStandard/Pci.h>
#include <Protocol/PciIo.h>
#include <Library/CsmVideoPolicyLib.h>
#include <Library/SecurityManagementLib.h>
#include <Library/DevicePathLib.h>
#include <Library/DebugLib.h>
#include <Library/UefiBootServicesTableLib.h>

/**
  Return the PCI I/O of the device whose option ROM holds File, or NULL
  when File is not an option ROM image. Handle receives the device's handle.
**/
STATIC
EFI_PCI_IO_PROTOCOL *
GetOptionRomPciIo (
  IN CONST EFI_DEVICE_PATH_PROTOCOL  *File,
  OUT EFI_HANDLE                     *Handle
  )
{
  CONST EFI_DEVICE_PATH_PROTOCOL  *Node;
  EFI_DEVICE_PATH_PROTOCOL        *Remaining;
  EFI_PCI_IO_PROTOCOL             *PciIo;

  for (Node = File; !IsDevicePathEnd (Node); Node = NextDevicePathNode (Node)) {
    if ((DevicePathType (Node) == MEDIA_DEVICE_PATH) &&
        (DevicePathSubType (Node) == MEDIA_RELATIVE_OFFSET_RANGE_DP))
    {
      break;
    }
  }

  if (IsDevicePathEnd (Node)) {
    return NULL;
  }

  Remaining = (EFI_DEVICE_PATH_PROTOCOL *)File;
  if (EFI_ERROR (gBS->LocateDevicePath (&gEfiPciIoProtocolGuid, &Remaining, Handle))) {
    return NULL;
  }

  if (EFI_ERROR (gBS->HandleProtocol (*Handle, &gEfiPciIoProtocolGuid, (VOID **)&PciIo))) {
    return NULL;
  }

  return PciIo;
}

EFI_STATUS
EFIAPI
DenyOptionRomEfiImageHandler (
  IN  UINT32                          AuthenticationStatus,
  IN  CONST EFI_DEVICE_PATH_PROTOCOL  *File,
  IN  VOID                            *FileBuffer,
  IN  UINTN                           FileSize,
  IN  BOOLEAN                         BootPolicy
  )
{
  EFI_PCI_IO_PROTOCOL  *PciIo;
  EFI_HANDLE           Handle;
  QUARK_CSM_SETTINGS   Settings;
  UINT64               Offset;
  UINT64               Size;
  VOID                 *Marker;

  if (File == NULL) {
    return EFI_SUCCESS;
  }

  CsmVideoGetSettings (&Settings);
  if ((Settings.CsmSupport == 0) || (Settings.VideoOpRom != QUARK_CSM_VIDEO_OPROM_LEGACY)) {
    return EFI_SUCCESS;
  }

  PciIo = GetOptionRomPciIo (File, &Handle);
  if ((PciIo == NULL) || !CsmVideoIsDisplay (PciIo)) {
    return EFI_SUCCESS;
  }

  //
  // Without a VBIOS the CSM cannot drive the card: keep its EFI driver.
  //
  Offset = 0;
  if (!CsmVideoFindRomImage (PciIo, PCI_CODE_TYPE_PCAT_IMAGE, &Offset, &Size)) {
    DEBUG ((DEBUG_INFO, "CsmVideoPolicy: option ROM has no VBIOS, loading its EFI driver (Video OpROM policy: Legacy)\n"));
    return EFI_SUCCESS;
  }

  //
  // The VBIOS gave no display, so BDS asked for the EFI driver.
  //
  if (!EFI_ERROR (gBS->HandleProtocol (Handle, &gQuarkCsmVideoEfiOpRomAllowedGuid, &Marker))) {
    return EFI_SUCCESS;
  }

  DEBUG ((DEBUG_INFO, "CsmVideoPolicy: display option ROM EFI driver not loaded (Video OpROM policy: Legacy)\n"));
  return EFI_ACCESS_DENIED;
}

EFI_STATUS
EFIAPI
DenyOptionRomEfiImageLibConstructor (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  return RegisterSecurity2Handler (
           DenyOptionRomEfiImageHandler,
           EFI_AUTH_OPERATION_VERIFY_IMAGE | EFI_AUTH_OPERATION_IMAGE_REQUIRED
           );
}
