/** @file
  Video option ROM policy (UEFI GOP vs legacy VBIOS fallback).

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <IndustryStandard/Pci.h>
#include <Library/CsmVideoPolicyLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>

#define ROM_IMAGE_UNIT  512

VOID
EFIAPI
CsmVideoGetSettings (
  OUT QUARK_CSM_SETTINGS  *Settings
  )
{
  EFI_STATUS  Status;
  UINTN       DataSize;

  DataSize = sizeof (*Settings);
  Status   = gRT->GetVariable (
                    QUARK_CSM_SETTINGS_NAME,
                    &gQuarkCsmSettingsGuid,
                    NULL,
                    &DataSize,
                    Settings
                    );
  if (EFI_ERROR (Status) || (DataSize != sizeof (*Settings)) ||
      (Settings->CsmEnable > 1) || (Settings->VideoRom > QUARK_CSM_VIDEO_ROM_MAX))
  {
    Settings->CsmEnable = QUARK_CSM_DEFAULT_ENABLE;
    Settings->VideoRom  = QUARK_CSM_DEFAULT_VIDEO_ROM;
  }
}

BOOLEAN
EFIAPI
CsmVideoLegacyBootEnabled (
  VOID
  )
{
  QUARK_CSM_SETTINGS  Settings;

  CsmVideoGetSettings (&Settings);
  return (BOOLEAN)(Settings.CsmEnable != 0);
}

BOOLEAN
EFIAPI
CsmVideoIsDisplay (
  IN EFI_PCI_IO_PROTOCOL  *PciIo
  )
{
  UINT8  ClassCode[3];

  if (EFI_ERROR (PciIo->Pci.Read (PciIo, EfiPciIoWidthUint8, PCI_CLASSCODE_OFFSET, sizeof (ClassCode), ClassCode))) {
    return FALSE;
  }

  //
  // VGA-compatible controllers only (class 03, subclass 00): these are the
  // devices BiosVideoDxe can drive and the platform boot manager uses as
  // the graphics console.
  //
  return (BOOLEAN)((ClassCode[2] == PCI_CLASS_DISPLAY) && (ClassCode[1] == PCI_CLASS_DISPLAY_VGA));
}

/**
  Walk the images of an option ROM. Returns TRUE if any image matches the
  requested code type (and, for EFI images, is a native boot service
  driver).
**/
STATIC
BOOLEAN
RomHasImage (
  IN EFI_PCI_IO_PROTOCOL  *PciIo,
  IN UINT8                CodeType
  )
{
  UINT8                                *Rom;
  UINTN                                RomSize;
  UINTN                                Offset;
  PCI_EXPANSION_ROM_HEADER             *Header;
  EFI_PCI_EXPANSION_ROM_HEADER         *EfiHeader;
  PCI_DATA_STRUCTURE                   *Pcir;
  UINTN                                ImageSize;

  Rom     = (UINT8 *)PciIo->RomImage;
  RomSize = (UINTN)PciIo->RomSize;
  if ((Rom == NULL) || (RomSize == 0)) {
    return FALSE;
  }

  Offset = 0;
  while (Offset + sizeof (PCI_EXPANSION_ROM_HEADER) <= RomSize) {
    Header = (PCI_EXPANSION_ROM_HEADER *)(Rom + Offset);
    if (Header->Signature != PCI_EXPANSION_ROM_HEADER_SIGNATURE) {
      break;
    }

    if ((Header->PcirOffset == 0) ||
        (Offset + Header->PcirOffset + sizeof (PCI_DATA_STRUCTURE) > RomSize))
    {
      break;
    }

    Pcir = (PCI_DATA_STRUCTURE *)(Rom + Offset + Header->PcirOffset);
    if (Pcir->Signature != PCI_DATA_STRUCTURE_SIGNATURE) {
      break;
    }

    if (Pcir->CodeType == CodeType) {
      if (CodeType != PCI_CODE_TYPE_EFI_IMAGE) {
        return TRUE;
      }

      EfiHeader = (EFI_PCI_EXPANSION_ROM_HEADER *)Header;
      if (EFI_IMAGE_MACHINE_TYPE_SUPPORTED (EfiHeader->EfiMachineType) &&
          (EfiHeader->EfiSubsystem == EFI_IMAGE_SUBSYSTEM_EFI_BOOT_SERVICE_DRIVER))
      {
        return TRUE;
      }
    }

    ImageSize = (UINTN)Pcir->ImageLength * ROM_IMAGE_UNIT;
    if (((Pcir->Indicator & 0x80) != 0) || (ImageSize == 0)) {
      break;
    }

    Offset += ImageSize;
  }

  return FALSE;
}

BOOLEAN
EFIAPI
CsmVideoRomHasLegacyImage (
  IN EFI_PCI_IO_PROTOCOL  *PciIo
  )
{
  return RomHasImage (PciIo, PCI_CODE_TYPE_PCAT_IMAGE);
}

BOOLEAN
EFIAPI
CsmVideoRomHasEfiDriver (
  IN EFI_PCI_IO_PROTOCOL  *PciIo
  )
{
  return RomHasImage (PciIo, PCI_CODE_TYPE_EFI_IMAGE);
}

/**
  Fill the identity part of a GOP state record for this device's ROM.
**/
STATIC
EFI_STATUS
GetRomKey (
  IN  EFI_PCI_IO_PROTOCOL        *PciIo,
  OUT QUARK_CSM_VIDEO_GOP_STATE  *Key
  )
{
  EFI_STATUS  Status;
  UINT16      Ids[2];
  UINT32      Crc;

  if ((PciIo->RomImage == NULL) || (PciIo->RomSize == 0)) {
    return EFI_NOT_FOUND;
  }

  Status = PciIo->Pci.Read (PciIo, EfiPciIoWidthUint16, PCI_VENDOR_ID_OFFSET, 2, Ids);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = gBS->CalculateCrc32 (PciIo->RomImage, (UINTN)PciIo->RomSize, &Crc);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  ZeroMem (Key, sizeof (*Key));
  Key->VendorId = Ids[0];
  Key->DeviceId = Ids[1];
  Key->RomCrc32 = Crc;
  return EFI_SUCCESS;
}

UINT8
EFIAPI
CsmVideoGetGopState (
  IN EFI_PCI_IO_PROTOCOL  *PciIo
  )
{
  QUARK_CSM_VIDEO_GOP_STATE  Key;
  QUARK_CSM_VIDEO_GOP_STATE  Stored;
  UINTN                      DataSize;
  EFI_STATUS                 Status;

  if (EFI_ERROR (GetRomKey (PciIo, &Key))) {
    return QUARK_CSM_GOP_STATE_NONE;
  }

  DataSize = sizeof (Stored);
  Status   = gRT->GetVariable (
                    QUARK_CSM_VIDEO_GOP_STATE_NAME,
                    &gQuarkCsmSettingsGuid,
                    NULL,
                    &DataSize,
                    &Stored
                    );
  if (EFI_ERROR (Status) || (DataSize != sizeof (Stored)) ||
      (Stored.VendorId != Key.VendorId) || (Stored.DeviceId != Key.DeviceId) ||
      (Stored.RomCrc32 != Key.RomCrc32) || (Stored.State > QUARK_CSM_GOP_STATE_BAD))
  {
    return QUARK_CSM_GOP_STATE_NONE;
  }

  return Stored.State;
}

EFI_STATUS
EFIAPI
CsmVideoSetGopState (
  IN EFI_PCI_IO_PROTOCOL  *PciIo,
  IN UINT8                State
  )
{
  QUARK_CSM_VIDEO_GOP_STATE  Key;
  EFI_STATUS                 Status;

  Status = GetRomKey (PciIo, &Key);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Key.State = State;
  DEBUG ((
    DEBUG_INFO,
    "CsmVideoPolicy: %04x:%04x ROM CRC %08x GOP state -> %u\n",
    Key.VendorId,
    Key.DeviceId,
    Key.RomCrc32,
    State
    ));
  return gRT->SetVariable (
                QUARK_CSM_VIDEO_GOP_STATE_NAME,
                &gQuarkCsmSettingsGuid,
                EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS,
                sizeof (Key),
                &Key
                );
}

BOOLEAN
EFIAPI
CsmVideoDeviceNeedsVbios (
  IN EFI_PCI_IO_PROTOCOL       *PciIo,
  IN CONST QUARK_CSM_SETTINGS  *Settings
  )
{
  if (!CsmVideoIsDisplay (PciIo) || !CsmVideoRomHasLegacyImage (PciIo)) {
    return FALSE;
  }

  switch (Settings->VideoRom) {
    case QUARK_CSM_VIDEO_ROM_LEGACY_VBIOS:
      return TRUE;
    case QUARK_CSM_VIDEO_ROM_UEFI_GOP:
      return FALSE;
    default:
      return (BOOLEAN)(!CsmVideoRomHasEfiDriver (PciIo) ||
                       (CsmVideoGetGopState (PciIo) == QUARK_CSM_GOP_STATE_BAD));
  }
}

BOOLEAN
EFIAPI
CsmVideoAnyDisplayNeedsVbios (
  VOID
  )
{
  EFI_STATUS           Status;
  EFI_HANDLE           *Handles;
  UINTN                HandleCount;
  UINTN                Index;
  EFI_PCI_IO_PROTOCOL  *PciIo;
  QUARK_CSM_SETTINGS   Settings;
  BOOLEAN              Needed;

  CsmVideoGetSettings (&Settings);
  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiPciIoProtocolGuid, NULL, &HandleCount, &Handles);
  if (EFI_ERROR (Status)) {
    return FALSE;
  }

  Needed = FALSE;
  for (Index = 0; Index < HandleCount && !Needed; Index++) {
    Status = gBS->HandleProtocol (Handles[Index], &gEfiPciIoProtocolGuid, (VOID **)&PciIo);
    if (!EFI_ERROR (Status)) {
      Needed = CsmVideoDeviceNeedsVbios (PciIo, &Settings);
    }
  }

  FreePool (Handles);
  return Needed;
}
