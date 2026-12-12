/** @file
  Access to the CSM settings (see Guid/CsmSettings.h).

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <IndustryStandard/Pci.h>
#include <Library/CsmVideoPolicyLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>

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
      (Settings->CsmSupport > 1) ||
      (Settings->BootFilter > QUARK_CSM_BOOT_FILTER_MAX) ||
      (Settings->VideoOpRom > QUARK_CSM_VIDEO_OPROM_MAX))
  {
    Settings->CsmSupport = QUARK_CSM_DEFAULT_SUPPORT;
    Settings->BootFilter = QUARK_CSM_DEFAULT_BOOT_FILTER;
    Settings->VideoOpRom = QUARK_CSM_DEFAULT_VIDEO_OPROM;
  }
}

BOOLEAN
EFIAPI
CsmVideoCsmSupportEnabled (
  VOID
  )
{
  QUARK_CSM_SETTINGS  Settings;

  CsmVideoGetSettings (&Settings);
  return (BOOLEAN)(Settings.CsmSupport != 0);
}

BOOLEAN
EFIAPI
CsmVideoLegacyBootEnabled (
  VOID
  )
{
  QUARK_CSM_SETTINGS  Settings;

  CsmVideoGetSettings (&Settings);
  return (BOOLEAN)((Settings.CsmSupport != 0) &&
                   (Settings.BootFilter == QUARK_CSM_BOOT_FILTER_UEFI_AND_LEGACY));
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
  // Only a VGA-compatible controller has a VBIOS the CSM can use as the
  // display. Other display classes (3D controller, other) keep their EFI
  // driver.
  //
  return (BOOLEAN)((ClassCode[2] == PCI_CLASS_DISPLAY) &&
                   (ClassCode[1] == PCI_CLASS_DISPLAY_VGA));
}

BOOLEAN
EFIAPI
CsmVideoFindRomImage (
  IN     EFI_PCI_IO_PROTOCOL  *PciIo,
  IN     UINT8                CodeType,
  IN OUT UINT64               *Offset,
  OUT    UINT64               *Size
  )
{
  UINT8                     *Rom;
  UINT64                    RomSize;
  UINT64                    Current;
  UINT64                    ImageSize;
  PCI_EXPANSION_ROM_HEADER  *Header;
  PCI_DATA_STRUCTURE        *Pcir;

  Rom     = PciIo->RomImage;
  RomSize = PciIo->RomSize;
  if (Rom == NULL) {
    return FALSE;
  }

  //
  // The images are chained, so the walk always starts at the beginning of
  // the ROM. A malformed chain ends it.
  //
  for (Current = 0; Current + sizeof (PCI_EXPANSION_ROM_HEADER) <= RomSize; Current += ImageSize) {
    Header = (PCI_EXPANSION_ROM_HEADER *)(Rom + Current);
    if (Header->Signature != PCI_EXPANSION_ROM_HEADER_SIGNATURE) {
      return FALSE;
    }

    if ((Header->PcirOffset == 0) ||
        (Current + Header->PcirOffset + sizeof (PCI_DATA_STRUCTURE) > RomSize))
    {
      return FALSE;
    }

    Pcir = (PCI_DATA_STRUCTURE *)(Rom + Current + Header->PcirOffset);
    if (Pcir->Signature != PCI_DATA_STRUCTURE_SIGNATURE) {
      return FALSE;
    }

    ImageSize = (UINT64)Pcir->ImageLength * 512;
    if ((ImageSize == 0) || (Current + ImageSize > RomSize)) {
      return FALSE;
    }

    if ((Current >= *Offset) && (Pcir->CodeType == CodeType)) {
      *Offset = Current;
      *Size   = ImageSize;
      return TRUE;
    }

    //
    // Bit 7 of the indicator marks the last image in the ROM.
    //
    if ((Pcir->Indicator & BIT7) != 0) {
      return FALSE;
    }
  }

  return FALSE;
}
