/** @file
  SMBIOS BIOS (Type 0), system (1), baseboard (2), enclosure (3) and boot
  status (32) information.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "SmbiosPlatformDxe.h"

#include <Generated/FirmwareCommit.h>

//
// BIOS characteristics (SMBIOS 7.1.1).
//
#define BIOS_CHAR_PCI                BIT7
#define BIOS_CHAR_UPGRADEABLE        BIT11
#define BIOS_CHAR_SHADOWING          BIT12
#define BIOS_CHAR_BOOT_FROM_CD       BIT15
#define BIOS_CHAR_SELECTABLE_BOOT    BIT16
#define BIOS_CHAR_EDD                BIT19

//
// BIOS characteristics extension bytes (SMBIOS 7.1.2).
//
#define BIOS_CHAR_EXT1_ACPI          BIT0
#define BIOS_CHAR_EXT1_USB_LEGACY    BIT1
#define BIOS_CHAR_EXT2_BBS           BIT0
#define BIOS_CHAR_EXT2_UEFI          BIT3

//
// Legacy BIOS runtime image segment, when the CSM is built in.
//
#define LEGACY_BIOS_SEGMENT  0xE000

/**
  Build the firmware version string: the ESRT version, followed by the git
  commit of the source tree when it is known (1.0.0.0-0123456789ab-dirty).
  The commit comes from FirmwareCommit.h, written by the PREBUILD step of
  Quark.dsc.

  The same string, prefixed with "v", is set as PcdFirmwareVersionString
  for the setup front page.

  @param[out]  Version      Buffer for the version string.
  @param[in]   VersionSize  Size of Version in bytes.
**/
STATIC
VOID
SmbiosGetFirmwareVersion (
  OUT CHAR8  *Version,
  IN  UINTN  VersionSize
  )
{
  CHAR16      FrontPageVersion[64];
  UINTN       Size;
  EFI_STATUS  Status;

  AsciiStrCpyS (Version, VersionSize, (CONST CHAR8 *)PcdGetPtr (PcdSmbiosBiosVersion));
  if (FIRMWARE_COMMIT[0] != '\0') {
    AsciiStrCatS (Version, VersionSize, "-");
    AsciiStrCatS (Version, VersionSize, FIRMWARE_COMMIT);
  }

  StrCpyS (FrontPageVersion, ARRAY_SIZE (FrontPageVersion), L"v");
  Size = StrLen (FrontPageVersion);
  AsciiStrToUnicodeStrS (Version, FrontPageVersion + Size, ARRAY_SIZE (FrontPageVersion) - Size);
  Size   = StrSize (FrontPageVersion);
  Status = PcdSetPtrS (PcdFirmwareVersionString, &Size, FrontPageVersion);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "SMBIOS: cannot set the firmware version string: %r\n", Status));
  }
}

/**
  Add the BIOS information (Type 0).
**/
EFI_STATUS
SmbiosAddBiosInformation (
  VOID
  )
{
  SMBIOS_TABLE_TYPE0  Record;
  SMBIOS_STRING_SET   Strings;
  CHAR8               Vendor[64];
  CHAR8               Version[64];
  UINT32              Revision;
  UINT64              Characteristics;
  UINT64              RomBlocks;

  ZeroMem (&Record, sizeof (Record));
  ZeroMem (&Strings, sizeof (Strings));
  Record.Hdr.Type = EFI_SMBIOS_TYPE_BIOS_INFORMATION;

  //
  // The same vendor as the UEFI system table. gST->FirmwareVendor is only
  // filled in by BDS, after this driver runs, so read the PCD it is set
  // from. The version is the ESRT version, followed by the build commit
  // when it is known.
  //
  ZeroMem (Vendor, sizeof (Vendor));
  UnicodeStrToAsciiStrS ((CONST CHAR16 *)PcdGetPtr (PcdFirmwareVendor), Vendor, sizeof (Vendor));
  Revision = PcdGet32 (PcdFirmwareRevision);
  SmbiosGetFirmwareVersion (Version, sizeof (Version));

  Record.Vendor          = SmbiosAddString (&Strings, Vendor);
  Record.BiosVersion     = SmbiosAddString (&Strings, Version);
  Record.BiosReleaseDate = SmbiosAddString (&Strings, (CONST CHAR8 *)PcdGetPtr (PcdSmbiosBiosReleaseDate));

  //
  // ROM size in 64 KB blocks, minus one. Images of 16 MB and more use the
  // extended size field.
  //
  RomBlocks = DivU64x32 (PcdGet32 (PcdFlashAreaSize), SIZE_64KB);
  if (RomBlocks <= 0x100) {
    Record.BiosSize = (UINT8)(RomBlocks - 1);
  } else {
    Record.BiosSize                  = 0xFF;
    Record.ExtendedBiosSize.Size     = (UINT16)(PcdGet32 (PcdFlashAreaSize) / SIZE_1MB);
    Record.ExtendedBiosSize.Unit     = 0;
  }

  Characteristics = BIOS_CHAR_PCI | BIOS_CHAR_UPGRADEABLE | BIOS_CHAR_BOOT_FROM_CD | BIOS_CHAR_SELECTABLE_BOOT;
  Record.BIOSCharacteristicsExtensionBytes[0] = BIOS_CHAR_EXT1_ACPI;
  Record.BIOSCharacteristicsExtensionBytes[1] = BIOS_CHAR_EXT2_BBS | BIOS_CHAR_EXT2_UEFI;
  if (FeaturePcdGet (PcdSmbiosLegacyBiosSupport)) {
    Characteristics                             |= BIOS_CHAR_SHADOWING | BIOS_CHAR_EDD;
    Record.BIOSCharacteristicsExtensionBytes[0] |= BIOS_CHAR_EXT1_USB_LEGACY;
    Record.BiosSegment                           = LEGACY_BIOS_SEGMENT;
  }

  CopyMem (&Record.BiosCharacteristics, &Characteristics, sizeof (Characteristics));

  //
  // MAJOR.MINOR of the firmware version. There is no embedded controller.
  //
  Record.SystemBiosMajorRelease                 = (UINT8)(Revision >> 24);
  Record.SystemBiosMinorRelease                 = (UINT8)(Revision >> 16);
  Record.EmbeddedControllerFirmwareMajorRelease = 0xFF;
  Record.EmbeddedControllerFirmwareMinorRelease = 0xFF;

  return SmbiosAddRecord (&Record, sizeof (Record), &Strings, NULL);
}

/**
  Add the system (Type 1), enclosure (Type 3), baseboard (Type 2) and boot
  status (Type 32) information.

  @param[in] Board  Board description.
**/
EFI_STATUS
SmbiosAddSystemInformation (
  IN CONST SMBIOS_PLATFORM_BOARD  *Board
  )
{
  EFI_STATUS          Status;
  CONST CHAR8         *Manufacturer;
  SMBIOS_STRING_SET   Strings;
  SMBIOS_TABLE_TYPE1  Type1;
  SMBIOS_TABLE_TYPE2  Type2;
  SMBIOS_TABLE_TYPE3  Type3;
  SMBIOS_TABLE_TYPE32 Type32;
  EFI_SMBIOS_HANDLE   ChassisHandle;

  Manufacturer = (CONST CHAR8 *)PcdGetPtr (PcdSmbiosManufacturer);

  //
  // System information (Type 1).
  //
  ZeroMem (&Type1, sizeof (Type1));
  ZeroMem (&Strings, sizeof (Strings));
  Type1.Hdr.Type     = EFI_SMBIOS_TYPE_SYSTEM_INFORMATION;
  Type1.Manufacturer = SmbiosAddString (&Strings, Manufacturer);
  Type1.ProductName  = SmbiosAddString (&Strings, (Board->SystemName != NULL) ? Board->SystemName : Board->ProductName);
  Type1.Family       = SmbiosAddString (&Strings, "Galileo");
  Type1.WakeUpType   = SystemWakeupTypePowerSwitch;
  SmbiosGetSystemUuid (&Type1.Uuid);
  Status = SmbiosAddRecord (&Type1, sizeof (Type1), &Strings, NULL);

  //
  // Enclosure (Type 3). The board ships without an enclosure. The structure
  // ends with the SKU number string (offset 15h with no contained elements).
  //
  ZeroMem (&Type3, sizeof (Type3));
  ZeroMem (&Strings, sizeof (Strings));
  Type3.Hdr.Type         = EFI_SMBIOS_TYPE_SYSTEM_ENCLOSURE;
  Type3.Manufacturer     = SmbiosAddString (&Strings, Manufacturer);
  Type3.Type             = MiscChassisEmbeddedPc;
  Type3.BootupState      = ChassisStateSafe;
  Type3.PowerSupplyState = ChassisStateSafe;
  Type3.ThermalState     = ChassisStateSafe;
  Type3.SecurityStatus   = ChassisSecurityStatusNone;
  ChassisHandle          = 0xFFFF;
  SmbiosAddRecord (&Type3, OFFSET_OF (SMBIOS_TABLE_TYPE3, ContainedElements) + sizeof (SMBIOS_TABLE_STRING), &Strings, &ChassisHandle);

  //
  // Baseboard (Type 2), without contained object handles.
  //
  ZeroMem (&Type2, sizeof (Type2));
  ZeroMem (&Strings, sizeof (Strings));
  Type2.Hdr.Type                = EFI_SMBIOS_TYPE_BASEBOARD_INFORMATION;
  Type2.Manufacturer            = SmbiosAddString (&Strings, Manufacturer);
  Type2.ProductName             = SmbiosAddString (&Strings, Board->ProductName);
  Type2.FeatureFlag.Motherboard = 1;
  Type2.ChassisHandle           = ChassisHandle;
  Type2.BoardType               = BaseBoardTypeMotherBoard;
  SmbiosAddRecord (&Type2, OFFSET_OF (SMBIOS_TABLE_TYPE2, ContainedObjectHandles), &Strings, NULL);

  //
  // System boot information (Type 32).
  //
  ZeroMem (&Type32, sizeof (Type32));
  Type32.Hdr.Type   = EFI_SMBIOS_TYPE_SYSTEM_BOOT_INFORMATION;
  Type32.BootStatus = BootInformationStatusNoError;
  SmbiosAddRecord (&Type32, sizeof (Type32), NULL, NULL);

  return Status;
}
