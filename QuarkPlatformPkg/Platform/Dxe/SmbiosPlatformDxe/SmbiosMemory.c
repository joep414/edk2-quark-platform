/** @file
  SMBIOS memory array (Type 16), memory device (Type 17) and memory array
  mapped address (Type 19) information.

  The Quark SoC X1000 has one 16-bit DDR3 channel with memory soldered on the
  board. Size, speed and rank count come from the configuration the MRC
  applied.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "SmbiosPlatformDxe.h"

#include <Guid/MemorySettings.h>
#include <Library/HobLib.h>
#include <Library/QNCAccessLib.h>

//
// Largest memory the Quark SoC X1000 memory controller supports.
//
#define QUARK_MAX_MEMORY_KB      (SIZE_2GB / SIZE_1KB)
#define QUARK_CHANNEL_WIDTH      16
#define DDR3_VOLTAGE_MV          1500

//
// Memory device type detail (SMBIOS 7.18.3): synchronous, unbuffered.
//
#define MEMORY_TYPE_DETAIL_SYNCHRONOUS_UNBUFFERED  (BIT7 | BIT14)

//
// Memory operating mode capability (SMBIOS 7.18.7): volatile memory.
//
#define MEMORY_OPERATING_MODE_VOLATILE  BIT3

/**
  Return the memory configuration the MRC applied, or NULL.
**/
STATIC
CONST QUARK_MEMORY_EFFECTIVE_CONFIG *
GetEffectiveMemoryConfig (
  VOID
  )
{
  EFI_HOB_GUID_TYPE                    *GuidHob;
  CONST QUARK_MEMORY_EFFECTIVE_CONFIG  *Config;

  GuidHob = GetFirstGuidHob (&gQuarkMemoryEffectiveConfigGuid);
  if ((GuidHob == NULL) || (GET_GUID_HOB_DATA_SIZE (GuidHob) < sizeof (QUARK_MEMORY_EFFECTIVE_CONFIG))) {
    return NULL;
  }

  Config = (CONST QUARK_MEMORY_EFFECTIVE_CONFIG *)GET_GUID_HOB_DATA (GuidHob);
  if ((Config->Signature != QUARK_MEMORY_EFFECTIVE_SIGNATURE) ||
      (Config->Version != QUARK_MEMORY_EFFECTIVE_VERSION))
  {
    return NULL;
  }

  return Config;
}

/**
  Add the memory array (Type 16), device (Type 17) and mapped address
  (Type 19) information.
**/
EFI_STATUS
SmbiosAddMemoryInformation (
  VOID
  )
{
  EFI_STATUS                           Status;
  CONST QUARK_MEMORY_EFFECTIVE_CONFIG  *Config;
  UINT64                               MemorySize;
  UINT16                               SpeedMts;
  UINT8                                Ranks;
  UINT16                               TypeDetail;
  UINT16                               OperatingMode;
  SMBIOS_STRING_SET                    Strings;
  SMBIOS_TABLE_TYPE16                  Type16;
  SMBIOS_TABLE_TYPE17                  Type17;
  SMBIOS_TABLE_TYPE19                  Type19;
  EFI_SMBIOS_HANDLE                    ArrayHandle;

  Config = GetEffectiveMemoryConfig ();
  if (Config != NULL) {
    MemorySize = Config->MemorySize;
    SpeedMts   = (Config->DramSpeed != 0) ? 1066 : 800;
    Ranks      = (Config->RankMask == 3) ? 2 : 1;
  } else {
    //
    // Without the MRC record, report the size the memory controller maps
    // and leave speed and ranks unknown.
    //
    MemorySize = QNCPortRead (QUARK_NC_HOST_BRIDGE_SB_PORT_ID, QUARK_NC_HOST_BRIDGE_HMBOUND_REG) & HMBOUND_MASK;
    SpeedMts   = 0;
    Ranks      = 0;
  }

  //
  // Physical memory array (Type 16).
  //
  ZeroMem (&Type16, sizeof (Type16));
  Type16.Hdr.Type                     = EFI_SMBIOS_TYPE_PHYSICAL_MEMORY_ARRAY;
  Type16.Location                     = MemoryArrayLocationSystemBoard;
  Type16.Use                          = MemoryArrayUseSystemMemory;
  Type16.MemoryErrorCorrection        = MemoryErrorCorrectionNone;
  Type16.MaximumCapacity              = QUARK_MAX_MEMORY_KB;
  Type16.MemoryErrorInformationHandle = 0xFFFE;
  Type16.NumberOfMemoryDevices        = 1;
  ArrayHandle                         = 0xFFFF;
  Status = SmbiosAddRecord (&Type16, sizeof (Type16), NULL, &ArrayHandle);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  //
  // Memory device (Type 17): the soldered-down DDR3 on the channel.
  //
  ZeroMem (&Type17, sizeof (Type17));
  ZeroMem (&Strings, sizeof (Strings));
  Type17.Hdr.Type                     = EFI_SMBIOS_TYPE_MEMORY_DEVICE;
  Type17.MemoryArrayHandle            = ArrayHandle;
  Type17.MemoryErrorInformationHandle = 0xFFFE;
  Type17.TotalWidth                   = QUARK_CHANNEL_WIDTH;
  Type17.DataWidth                    = QUARK_CHANNEL_WIDTH;
  Type17.Size                         = (UINT16)RShiftU64 (MemorySize, 20);  // MB
  Type17.FormFactor                   = MemoryFormFactorRowOfChips;
  Type17.DeviceLocator                = SmbiosAddString (&Strings, "Onboard DRAM");
  Type17.BankLocator                  = SmbiosAddString (&Strings, "Channel 0");
  Type17.MemoryType                   = MemoryTypeDdr3;
  TypeDetail                          = MEMORY_TYPE_DETAIL_SYNCHRONOUS_UNBUFFERED;
  CopyMem (&Type17.TypeDetail, &TypeDetail, sizeof (TypeDetail));
  Type17.Speed                        = SpeedMts;
  Type17.ConfiguredMemoryClockSpeed   = SpeedMts;
  Type17.Attributes                   = Ranks;
  Type17.MinimumVoltage               = DDR3_VOLTAGE_MV;
  Type17.MaximumVoltage               = DDR3_VOLTAGE_MV;
  Type17.ConfiguredVoltage            = DDR3_VOLTAGE_MV;
  Type17.MemoryTechnology             = MemoryTechnologyDram;
  OperatingMode                       = MEMORY_OPERATING_MODE_VOLATILE;
  CopyMem (&Type17.MemoryOperatingModeCapability, &OperatingMode, sizeof (OperatingMode));
  Type17.VolatileSize                 = MemorySize;
  SmbiosAddRecord (&Type17, sizeof (Type17), &Strings, NULL);

  //
  // Memory array mapped address (Type 19), in KB.
  //
  ZeroMem (&Type19, sizeof (Type19));
  Type19.Hdr.Type          = EFI_SMBIOS_TYPE_MEMORY_ARRAY_MAPPED_ADDRESS;
  Type19.StartingAddress   = 0;
  Type19.EndingAddress     = (UINT32)RShiftU64 (MemorySize, 10) - 1;
  Type19.MemoryArrayHandle = ArrayHandle;
  Type19.PartitionWidth    = 1;
  return SmbiosAddRecord (&Type19, sizeof (Type19), NULL, NULL);
}
