/** @file
  Video option ROM policy for the CSM Settings page.

  PciBusDxe loads EFI images found in a device's option ROM through
  gBS->LoadImage() with a device path of the form <PCI device>/Offset(..)
  (a MEDIA_RELATIVE_OFFSET_RANGE_DP node). For display-class devices this
  handler applies the "Video option ROM" setting:

  - Legacy VBIOS: refuse the image, BiosVideoDxe runs the VBIOS.
  - UEFI GOP:     allow the image.
  - Auto:         refuse it if the ROM is recorded BAD, or if the previous
                  boot left it PENDING (the GOP never got verified, so it
                  hung or reset the system). Otherwise record PENDING the
                  first time and allow it. The platform boot manager then
                  marks it GOOD or BAD.

  Option ROM images of other device classes are not affected.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <PiDxe.h>
#include <Protocol/PciIo.h>
#include <Library/CsmVideoPolicyLib.h>
#include <Library/SecurityManagementLib.h>
#include <Library/DevicePathLib.h>
#include <Library/DebugLib.h>
#include <Library/UefiBootServicesTableLib.h>

///
/// Devices this handler marked PENDING during the current boot, so further
/// EFI images in the same ROM are not mistaken for a previous boot's
/// unfinished attempt.
///
#define MAX_PENDING_THIS_BOOT  4
STATIC EFI_PCI_IO_PROTOCOL  *mPendingThisBoot[MAX_PENDING_THIS_BOOT];
STATIC UINTN                mPendingCount;

/**
  Return the PCI I/O of the device whose option ROM holds File, or NULL
  when File is not an option ROM image.
**/
STATIC
EFI_PCI_IO_PROTOCOL *
GetOptionRomPciIo (
  IN CONST EFI_DEVICE_PATH_PROTOCOL  *File
  )
{
  CONST EFI_DEVICE_PATH_PROTOCOL  *Node;
  EFI_DEVICE_PATH_PROTOCOL        *Remaining;
  EFI_HANDLE                      Handle;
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
  if (EFI_ERROR (gBS->LocateDevicePath (&gEfiPciIoProtocolGuid, &Remaining, &Handle))) {
    return NULL;
  }

  if (EFI_ERROR (gBS->HandleProtocol (Handle, &gEfiPciIoProtocolGuid, (VOID **)&PciIo))) {
    return NULL;
  }

  return PciIo;
}

STATIC
BOOLEAN
PendingThisBoot (
  IN EFI_PCI_IO_PROTOCOL  *PciIo
  )
{
  UINTN  Index;

  for (Index = 0; Index < mPendingCount; Index++) {
    if (mPendingThisBoot[Index] == PciIo) {
      return TRUE;
    }
  }

  return FALSE;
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
  QUARK_CSM_SETTINGS   Settings;
  UINT8                State;

  if (File == NULL) {
    return EFI_SUCCESS;
  }

  PciIo = GetOptionRomPciIo (File);
  if ((PciIo == NULL) || !CsmVideoIsDisplay (PciIo)) {
    return EFI_SUCCESS;
  }

  CsmVideoGetSettings (&Settings);
  switch (Settings.VideoRom) {
    case QUARK_CSM_VIDEO_ROM_UEFI_GOP:
      return EFI_SUCCESS;

    case QUARK_CSM_VIDEO_ROM_LEGACY_VBIOS:
      DEBUG ((DEBUG_INFO, "CsmVideoPolicy: video ROM EFI image skipped (setup: Legacy VBIOS)\n"));
      return EFI_ACCESS_DENIED;

    default:
      break;
  }

  State = CsmVideoGetGopState (PciIo);
  switch (State) {
    case QUARK_CSM_GOP_STATE_GOOD:
      return EFI_SUCCESS;

    case QUARK_CSM_GOP_STATE_BAD:
      DEBUG ((DEBUG_INFO, "CsmVideoPolicy: video ROM GOP marked bad, using legacy VBIOS\n"));
      return EFI_ACCESS_DENIED;

    case QUARK_CSM_GOP_STATE_PENDING:
      if (PendingThisBoot (PciIo)) {
        return EFI_SUCCESS;
      }

      DEBUG ((DEBUG_WARN, "CsmVideoPolicy: video ROM GOP did not finish last boot, marking bad\n"));
      CsmVideoSetGopState (PciIo, QUARK_CSM_GOP_STATE_BAD);
      return EFI_ACCESS_DENIED;

    default:
      if (EFI_ERROR (CsmVideoSetGopState (PciIo, QUARK_CSM_GOP_STATE_PENDING))) {
        return EFI_SUCCESS;
      }

      if (mPendingCount < MAX_PENDING_THIS_BOOT) {
        mPendingThisBoot[mPendingCount++] = PciIo;
      }

      return EFI_SUCCESS;
  }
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
