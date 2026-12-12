/** @file
  SMBIOS tables for Intel Galileo boards.

  Publishes the SMBIOS structures that describe the board: BIOS (Type 0),
  system (1), baseboard (2), enclosure (3), processor (4), cache (7), ports
  (8), slots (9), memory (16, 17, 19), boot status (32) and onboard devices
  (41). Values that are not known are left empty rather than filled with
  placeholder text.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "SmbiosPlatformDxe.h"

#include <Library/RngLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Guid/EthernetMac.h>
#include <Guid/EventGroup.h>

STATIC EFI_SMBIOS_PROTOCOL  *mSmbios;

#define SYSTEM_UUID_VARIABLE_NAME  L"SmbiosSystemUuid"

//
// Prefix of system UUIDs derived from a MAC address. The MAC address is
// copied, not hashed, into the last six bytes, so every board has its own
// UUID. Version 8 (custom layout, RFC 9562) and variant 1 are set.
//
STATIC CONST GUID  mMacUuidNamespace = {
  0x8a5b61d2, 0x3c1e, 0x8f0b, { 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 }
};

/**
  Check that a MAC address is a usable unicast address.

  @param[in] Mac  Address to check.

  @retval TRUE   The address is unicast and not all zeros.
  @retval FALSE  The address cannot be used.
**/
STATIC
BOOLEAN
IsUsableMac (
  IN CONST UINT8  *Mac
  )
{
  UINTN    Index;
  BOOLEAN  AllZeros;

  AllZeros = TRUE;
  for (Index = 0; Index < 6; Index++) {
    AllZeros = (BOOLEAN)(AllZeros && (Mac[Index] == 0x00));
  }

  //
  // All ones (the VPD default) is multicast, so bit 0 rejects it too.
  //
  return (BOOLEAN)(!AllZeros && ((Mac[0] & BIT0) == 0));
}

//
// Galileo (Gen 1) connectors.
//
STATIC CONST SMBIOS_PLATFORM_PORT  mGalileoPorts[] = {
  { NULL, PortConnectorTypeNone, "Ethernet",                PortConnectorTypeRJ45,  PortTypeNetworkPort            },
  { NULL, PortConnectorTypeNone, "USB Host (Micro-AB)",     PortConnectorTypeUsb,   PortTypeUsb                    },
  { NULL, PortConnectorTypeNone, "USB Client (Micro-B)",    PortConnectorTypeUsb,   PortTypeUsb                    },
  { NULL, PortConnectorTypeNone, "RS-232 (3.5 mm jack)",    PortConnectorTypeOther, PortTypeSerial16550ACompatible },
};

//
// Galileo Gen 2 connectors.
//
STATIC CONST SMBIOS_PLATFORM_PORT  mGalileoGen2Ports[] = {
  { NULL,                PortConnectorTypeNone,  "Ethernet",             PortConnectorTypeRJ45, PortTypeNetworkPort            },
  { NULL,                PortConnectorTypeNone,  "USB Host (Type-A)",    PortConnectorTypeUsb,  PortTypeUsb                    },
  { NULL,                PortConnectorTypeNone,  "USB Client (Micro-B)", PortConnectorTypeUsb,  PortTypeUsb                    },
  { "UART (6-pin TTL)",  PortConnectorTypeOther, NULL,                   PortConnectorTypeNone, PortTypeSerial16550ACompatible },
};

STATIC CONST SMBIOS_PLATFORM_BOARD  mBoards[] = {
  { Galileo,     "Galileo",       NULL, mGalileoPorts,     ARRAY_SIZE (mGalileoPorts),     TRUE },
  { GalileoGen2, "Galileo Gen 2", NULL, mGalileoGen2Ports, ARRAY_SIZE (mGalileoGen2Ports), TRUE },
};

//
// The board in use. Other boards get identity only.
//
STATIC SMBIOS_PLATFORM_BOARD  mBoard = {
  TypeUnknown, NULL, NULL, NULL, 0, FALSE
};

STATIC CHAR8  mBoardName[64];

SMBIOS_TABLE_STRING
SmbiosAddString (
  IN OUT SMBIOS_STRING_SET  *StringSet,
  IN     CONST CHAR8        *String OPTIONAL
  )
{
  if ((String == NULL) || (*String == '\0')) {
    return 0;
  }

  ASSERT (StringSet->Count < SMBIOS_PLATFORM_MAX_STRINGS);
  if (StringSet->Count >= SMBIOS_PLATFORM_MAX_STRINGS) {
    return 0;
  }

  StringSet->Strings[StringSet->Count] = String;
  StringSet->Count++;
  return (SMBIOS_TABLE_STRING)StringSet->Count;
}

EFI_STATUS
SmbiosAddRecord (
  IN  VOID                     *Record,
  IN  UINTN                    Length,
  IN  CONST SMBIOS_STRING_SET  *StringSet OPTIONAL,
  OUT EFI_SMBIOS_HANDLE        *Handle OPTIONAL
  )
{
  EFI_STATUS               Status;
  EFI_SMBIOS_TABLE_HEADER  *Header;
  UINTN                    StringsSize;
  UINTN                    Index;
  UINTN                    StringLength;
  CHAR8                    *Strings;
  EFI_SMBIOS_HANDLE        NewHandle;

  //
  // The strings, each with its terminator, then the terminator of the set.
  // A structure without strings ends with two zero bytes.
  //
  StringsSize = 1;
  if ((StringSet != NULL) && (StringSet->Count > 0)) {
    for (Index = 0; Index < StringSet->Count; Index++) {
      StringsSize += AsciiStrLen (StringSet->Strings[Index]) + 1;
    }
  } else {
    StringsSize = 2;
  }

  Header = AllocateZeroPool (Length + StringsSize);
  if (Header == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  CopyMem (Header, Record, Length);
  Header->Length = (UINT8)Length;
  Header->Handle = SMBIOS_HANDLE_PI_RESERVED;

  Strings = (CHAR8 *)Header + Length;
  if (StringSet != NULL) {
    for (Index = 0; Index < StringSet->Count; Index++) {
      StringLength = AsciiStrLen (StringSet->Strings[Index]);
      CopyMem (Strings, StringSet->Strings[Index], StringLength);
      Strings += StringLength + 1;
    }
  }

  NewHandle = SMBIOS_HANDLE_PI_RESERVED;
  Status    = mSmbios->Add (mSmbios, NULL, &NewHandle, Header);
  FreePool (Header);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "SMBIOS: adding Type %d failed: %r\n", ((SMBIOS_STRUCTURE *)Record)->Type, Status));
    return Status;
  }

  if (Handle != NULL) {
    *Handle = NewHandle;
  }

  return EFI_SUCCESS;
}

CONST SMBIOS_PLATFORM_BOARD *
SmbiosGetBoard (
  VOID
  )
{
  EFI_PLATFORM_TYPE  PlatformType;
  UINTN              Index;
  CONST CHAR16       *TypeName;

  PlatformType = (EFI_PLATFORM_TYPE)PcdGet16 (PcdPlatformType);
  for (Index = 0; Index < ARRAY_SIZE (mBoards); Index++) {
    if (mBoards[Index].PlatformType == PlatformType) {
      CopyMem (&mBoard, &mBoards[Index], sizeof (mBoard));
      break;
    }
  }

  //
  // Linux (stmmac, intel_quark_i2c_gpio) matches the baseboard name exactly,
  // so report the platform type name unchanged ("Galileo", "GalileoGen2").
  //
  TypeName = (CONST CHAR16 *)PcdGetPtr (PcdPlatformTypeName);
  if (TypeName != NULL) {
    UnicodeStrToAsciiStrS (TypeName, mBoardName, sizeof (mBoardName));
  }

  mBoard.PlatformType = PlatformType;
  mBoard.ProductName  = mBoardName;
  return &mBoard;
}

VOID
SmbiosGetSystemUuid (
  OUT GUID  *Uuid
  )
{
  EFI_STATUS   Status;
  CONST UINT8  *Mac;
  UINT8        StoredMac[6];
  UINTN        Size;
  UINT64       Random[2];

  //
  // The Ethernet MAC address identifies the board: the one in VPD, else
  // the one PlatformInitDxe keeps in a variable (copied from VPD or
  // generated on the first boot), which survives firmware updates.
  //
  Mac = (CONST UINT8 *)PcdGetPtr (PcdIohEthernetMac0);
  if ((Mac == NULL) || !IsUsableMac (Mac)) {
    Size   = sizeof (StoredMac);
    Status = gRT->GetVariable (QUARK_ETHERNET_MAC0_NAME, &gQuarkEthernetMacGuid, NULL, &Size, StoredMac);
    Mac    = (!EFI_ERROR (Status) && (Size == sizeof (StoredMac)) && IsUsableMac (StoredMac)) ? StoredMac : NULL;
  }

  if (Mac != NULL) {
    CopyGuid (Uuid, &mMacUuidNamespace);
    CopyMem (&Uuid->Data4[2], Mac, 6);
    return;
  }

  //
  // Otherwise use a random UUID, generated on the first boot.
  //
  Size   = sizeof (*Uuid);
  Status = gRT->GetVariable (SYSTEM_UUID_VARIABLE_NAME, &gEfiCallerIdGuid, NULL, &Size, Uuid);
  if (!EFI_ERROR (Status) && (Size == sizeof (*Uuid))) {
    return;
  }

  if (!GetRandomNumber128 (Random)) {
    Random[0] = 0;
    Random[1] = 0;
  }

  Random[0] ^= AsmReadTsc ();
  Random[1] ^= LShiftU64 (AsmReadTsc (), 17);
  CopyMem (Uuid, Random, sizeof (*Uuid));

  //
  // RFC 4122 version 4 (random), variant 1.
  //
  Uuid->Data3    = (UINT16)((Uuid->Data3 & 0x0FFF) | 0x4000);
  Uuid->Data4[0] = (UINT8)((Uuid->Data4[0] & 0x3F) | 0x80);

  Status = gRT->SetVariable (
                  SYSTEM_UUID_VARIABLE_NAME,
                  &gEfiCallerIdGuid,
                  EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS,
                  sizeof (*Uuid),
                  Uuid
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "SMBIOS: cannot save the system UUID: %r\n", Status));
  }
}

/**
  Add the system, baseboard and enclosure structures at EndOfDxe.

  @param[in] Event    The EndOfDxe event.
  @param[in] Context  The board, from SmbiosGetBoard().
**/
STATIC
VOID
EFIAPI
SmbiosOnEndOfDxe (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  gBS->CloseEvent (Event);
  SmbiosAddSystemInformation ((CONST SMBIOS_PLATFORM_BOARD *)Context);
}

/**
  Entry point: publish the platform SMBIOS structures.

  @param[in] ImageHandle  Image handle of this driver.
  @param[in] SystemTable  EFI system table.

  @retval EFI_SUCCESS  The structures were published.
  @return Other        The SMBIOS protocol is not available.
**/
EFI_STATUS
EFIAPI
SmbiosPlatformDxeEntryPoint (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS                   Status;
  CONST SMBIOS_PLATFORM_BOARD  *Board;
  EFI_EVENT                    EndOfDxeEvent;

  Status = gBS->LocateProtocol (&gEfiSmbiosProtocolGuid, NULL, (VOID **)&mSmbios);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "SMBIOS: protocol not found: %r\n", Status));
    return Status;
  }

  Board = SmbiosGetBoard ();

  //
  // Keep going after a failed structure, so one bad record does not hide
  // the others.
  //
  SmbiosAddBiosInformation ();
  SmbiosAddProcessorInformation ();
  SmbiosAddMemoryInformation ();
  SmbiosAddBoardDevices (Board);

  //
  // The system UUID (Type 1) is derived from the Ethernet MAC address,
  // which PlatformInitDxe generates on the first boot. Add the system
  // structures at EndOfDxe, when every DXE driver has run, so the first
  // boot does not store a random UUID that the MAC based one replaces on
  // the next boot.
  //
  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,
                  TPL_CALLBACK,
                  SmbiosOnEndOfDxe,
                  (VOID *)Board,
                  &gEfiEndOfDxeEventGroupGuid,
                  &EndOfDxeEvent
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "SMBIOS: no EndOfDxe event, adding system information now: %r\n", Status));
    SmbiosAddSystemInformation (Board);
  }

  return EFI_SUCCESS;
}
