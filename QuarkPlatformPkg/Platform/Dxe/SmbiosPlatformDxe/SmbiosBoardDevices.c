/** @file
  SMBIOS port connector (Type 8), system slot (Type 9) and onboard device
  (Type 41) information.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "SmbiosPlatformDxe.h"

#include <IndustryStandard/Pci.h>
#include <Ioh.h>
#include <QuarkNcSocId.h>

//
// The mini PCIe slot is on PCIe root port 0.
//
#define MINI_PCIE_ROOT_PORT_FUNCTION  PCI_FUNCTION_NUMBER_PCIE_ROOTPORT_0

//
// Slot characteristics (SMBIOS 7.10.6, 7.10.7): 3.3 V; PME and SMBus.
//
#define SLOT_CHARACTERISTICS1_3_3V        BIT2
#define SLOT_CHARACTERISTICS2_PME_SMBUS   (BIT0 | BIT2)

//
// Slot information for a PCI Express Gen 1 slot (SMBIOS 7.10.10).
//
#define SLOT_INFORMATION_PCIE_GEN1        0x01

//
// Onboard device status bit (SMBIOS 7.42.2).
//
#define ONBOARD_DEVICE_ENABLED            BIT7

typedef struct {
  CONST CHAR8    *Designation;
  UINT8          DeviceType;
  UINT8          Device;
  UINT8          Function;
} SMBIOS_PLATFORM_ONBOARD_DEVICE;

//
// Quark SoC X1000 devices the Galileo boards bring out.
//
STATIC CONST SMBIOS_PLATFORM_ONBOARD_DEVICE  mOnboardDevices[] = {
  { "Onboard Ethernet",   OnBoardDeviceExtendedTypeEthernet, IOH_MAC0_DEVICE_NUMBER,      IOH_MAC0_FUNCTION_NUMBER },
  { "Onboard SD Host",    OnBoardDeviceExtendedTypeOther,    IOH_PCI_IOSF2AHB_0_DEV_NUM,  0                        },
  { "Onboard USB EHCI",   OnBoardDeviceExtendedTypeOther,    IOH_USB_EHCI_DEVICE_NUMBER,  IOH_EHCI_FUNCTION_NUMBER },
  { "Onboard USB OHCI",   OnBoardDeviceExtendedTypeOther,    IOH_USB_OHCI_DEVICE_NUMBER,  IOH_OHCI_FUNCTION_NUMBER },
};

/**
  Return the usage of the mini PCIe slot, from the link state of its root
  port. PCI enumeration has not run yet, so the slot is not scanned.
**/
STATIC
UINT8
GetMiniPcieSlotUsage (
  VOID
  )
{
  UINTN   RootPort;
  UINT8   CapabilityOffset;
  UINT8   CapabilityId;
  UINT32  LinkCapabilities;
  UINT16  LinkStatus;
  UINTN   Guard;

  RootPort = PCI_LIB_ADDRESS (0, PCI_DEVICE_NUMBER_PCIE_ROOTPORT, MINI_PCIE_ROOT_PORT_FUNCTION, 0);
  if (PciRead16 (RootPort + PCI_VENDOR_ID_OFFSET) == 0xFFFF) {
    return SlotUsageUnavailable;
  }

  if ((PciRead16 (RootPort + PCI_PRIMARY_STATUS_OFFSET) & EFI_PCI_STATUS_CAPABILITY) == 0) {
    return SlotUsageUnknown;
  }

  CapabilityOffset = PciRead8 (RootPort + PCI_CAPBILITY_POINTER_OFFSET) & ~0x3;
  for (Guard = 0; (CapabilityOffset != 0) && (Guard < 48); Guard++) {
    CapabilityId = PciRead8 (RootPort + CapabilityOffset);
    if (CapabilityId == EFI_PCI_CAPABILITY_ID_PCIEXP) {
      //
      // Data Link Layer Link Active is only valid when the port reports it.
      //
      LinkCapabilities = PciRead32 (RootPort + CapabilityOffset + 0x0C);
      if ((LinkCapabilities & BIT20) == 0) {
        return SlotUsageUnknown;
      }

      LinkStatus = PciRead16 (RootPort + CapabilityOffset + 0x12);
      return ((LinkStatus & BIT13) != 0) ? SlotUsageInUse : SlotUsageAvailable;
    }

    CapabilityOffset = PciRead8 (RootPort + CapabilityOffset + 1) & ~0x3;
  }

  return SlotUsageUnknown;
}

/**
  Add the port connectors (Type 8), the mini PCIe slot (Type 9) and the
  onboard devices (Type 41) of the board.

  @param[in] Board  Board description.
**/
EFI_STATUS
SmbiosAddBoardDevices (
  IN CONST SMBIOS_PLATFORM_BOARD  *Board
  )
{
  SMBIOS_STRING_SET             Strings;
  SMBIOS_TABLE_TYPE8            Type8;
  UINT8                         Type9Buffer[sizeof (SMBIOS_TABLE_TYPE9) + sizeof (SMBIOS_TABLE_TYPE9_EXTENDED)];
  SMBIOS_TABLE_TYPE9            *Type9;
  SMBIOS_TABLE_TYPE9_EXTENDED   *Type9Extended;
  SMBIOS_TABLE_TYPE41           Type41;
  UINTN                         Index;
  UINT8                         Characteristics;
  UINT8                         Instance[0x100];

  //
  // Port connectors (Type 8).
  //
  for (Index = 0; Index < Board->PortCount; Index++) {
    ZeroMem (&Type8, sizeof (Type8));
    ZeroMem (&Strings, sizeof (Strings));
    Type8.Hdr.Type                    = EFI_SMBIOS_TYPE_PORT_CONNECTOR_INFORMATION;
    Type8.InternalReferenceDesignator = SmbiosAddString (&Strings, Board->Ports[Index].InternalDesignator);
    Type8.InternalConnectorType       = Board->Ports[Index].InternalConnectorType;
    Type8.ExternalReferenceDesignator = SmbiosAddString (&Strings, Board->Ports[Index].ExternalDesignator);
    Type8.ExternalConnectorType       = Board->Ports[Index].ExternalConnectorType;
    Type8.PortType                    = Board->Ports[Index].PortType;
    SmbiosAddRecord (&Type8, sizeof (Type8), &Strings, NULL);
  }

  //
  // Mini PCIe slot (Type 9), without peer groups, up to SMBIOS 3.5 fields.
  //
  if (Board->MiniPcieSlot) {
    ZeroMem (Type9Buffer, sizeof (Type9Buffer));
    ZeroMem (&Strings, sizeof (Strings));
    Type9         = (SMBIOS_TABLE_TYPE9 *)Type9Buffer;
    Type9Extended = (SMBIOS_TABLE_TYPE9_EXTENDED *)(Type9Buffer + OFFSET_OF (SMBIOS_TABLE_TYPE9, PeerGroups));
    Type9->Hdr.Type         = EFI_SMBIOS_TYPE_SYSTEM_SLOTS;
    Type9->SlotDesignation  = SmbiosAddString (&Strings, "Mini PCIe");
    Type9->SlotType         = SlotTypePciExpressMini52pinWithoutBSKO;
    Type9->SlotDataBusWidth = SlotDataBusWidth1X;
    Type9->CurrentUsage     = GetMiniPcieSlotUsage ();
    Type9->SlotLength       = SlotLengthShort;
    Type9->SlotID           = 1;
    Characteristics         = SLOT_CHARACTERISTICS1_3_3V;
    CopyMem (&Type9->SlotCharacteristics1, &Characteristics, sizeof (Characteristics));
    Characteristics         = SLOT_CHARACTERISTICS2_PME_SMBUS;
    CopyMem (&Type9->SlotCharacteristics2, &Characteristics, sizeof (Characteristics));
    Type9->SegmentGroupNum  = 0;
    Type9->BusNum           = 0;
    Type9->DevFuncNum       = (UINT8)((PCI_DEVICE_NUMBER_PCIE_ROOTPORT << 3) | MINI_PCIE_ROOT_PORT_FUNCTION);
    Type9->DataBusWidth     = 1;
    Type9->PeerGroupingCount            = 0;
    Type9Extended->SlotInformation      = SLOT_INFORMATION_PCIE_GEN1;
    Type9Extended->SlotPhysicalWidth    = SlotDataBusWidth1X;
    Type9Extended->SlotPitch            = 0;
    Type9Extended->SlotHeight           = SlotHeightNone;
    SmbiosAddRecord (
      Type9,
      OFFSET_OF (SMBIOS_TABLE_TYPE9, PeerGroups) + sizeof (SMBIOS_TABLE_TYPE9_EXTENDED),
      &Strings,
      NULL
      );
  }

  //
  // Onboard devices (Type 41), each type numbered from 1.
  //
  ZeroMem (Instance, sizeof (Instance));
  for (Index = 0; Index < ARRAY_SIZE (mOnboardDevices); Index++) {
    ZeroMem (&Type41, sizeof (Type41));
    ZeroMem (&Strings, sizeof (Strings));
    Type41.Hdr.Type             = EFI_SMBIOS_TYPE_ONBOARD_DEVICES_EXTENDED_INFORMATION;
    Type41.ReferenceDesignation = SmbiosAddString (&Strings, mOnboardDevices[Index].Designation);
    Type41.DeviceType           = mOnboardDevices[Index].DeviceType;
    if (PciRead16 (PCI_LIB_ADDRESS (0, mOnboardDevices[Index].Device, mOnboardDevices[Index].Function, PCI_VENDOR_ID_OFFSET)) != 0xFFFF) {
      Type41.DeviceType |= ONBOARD_DEVICE_ENABLED;
    }

    Instance[mOnboardDevices[Index].DeviceType]++;
    Type41.DeviceTypeInstance = Instance[mOnboardDevices[Index].DeviceType];
    Type41.SegmentGroupNum    = 0;
    Type41.BusNum             = 0;
    Type41.DevFuncNum         = (UINT8)((mOnboardDevices[Index].Device << 3) | mOnboardDevices[Index].Function);
    SmbiosAddRecord (&Type41, sizeof (Type41), &Strings, NULL);
  }

  return EFI_SUCCESS;
}
