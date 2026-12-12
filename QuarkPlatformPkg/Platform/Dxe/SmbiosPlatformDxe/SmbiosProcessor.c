/** @file
  SMBIOS processor (Type 4) and cache (Type 7) information for the
  Intel Quark SoC X1000.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "SmbiosPlatformDxe.h"

//
// Quark SoC X1000: one 400 MHz core with a 16 KB, 4-way set associative,
// unified L1 cache and no L2 or L3 cache.
//
#define QUARK_CORE_SPEED_MHZ     400
#define QUARK_L1_CACHE_SIZE_KB   16

//
// Cache configuration (SMBIOS 7.8): level 1, internal, enabled, write-back.
//
#define CACHE_CONFIG_L1_INTERNAL_ENABLED_WRITE_BACK  0x0180

//
// Processor status (SMBIOS 7.5): socket populated, CPU enabled.
//
#define PROCESSOR_STATUS_POPULATED_ENABLED  0x41

/**
  Add the cache (Type 7) and processor (Type 4) information.
**/
EFI_STATUS
SmbiosAddProcessorInformation (
  VOID
  )
{
  EFI_STATUS          Status;
  SMBIOS_STRING_SET   Strings;
  SMBIOS_TABLE_TYPE7  Type7;
  SMBIOS_TABLE_TYPE4  Type4;
  EFI_SMBIOS_HANDLE   L1CacheHandle;
  UINT16              CacheSize;
  UINT32              CacheSize2;
  UINT16              SramType;
  UINT32              CpuidEax;
  UINT32              CpuidEdx;

  //
  // L1 cache (Type 7).
  //
  ZeroMem (&Type7, sizeof (Type7));
  ZeroMem (&Strings, sizeof (Strings));
  Type7.Hdr.Type             = EFI_SMBIOS_TYPE_CACHE_INFORMATION;
  Type7.SocketDesignation    = SmbiosAddString (&Strings, "L1 Cache");
  Type7.CacheConfiguration   = CACHE_CONFIG_L1_INTERNAL_ENABLED_WRITE_BACK;
  CacheSize                  = QUARK_L1_CACHE_SIZE_KB;
  CacheSize2                 = QUARK_L1_CACHE_SIZE_KB;
  CopyMem (&Type7.MaximumCacheSize, &CacheSize, sizeof (CacheSize));
  CopyMem (&Type7.InstalledSize, &CacheSize, sizeof (CacheSize));
  CopyMem (&Type7.MaximumCacheSize2, &CacheSize2, sizeof (CacheSize2));
  CopyMem (&Type7.InstalledSize2, &CacheSize2, sizeof (CacheSize2));
  SramType = BIT1;  // Unknown
  CopyMem (&Type7.SupportedSRAMType, &SramType, sizeof (SramType));
  CopyMem (&Type7.CurrentSRAMType, &SramType, sizeof (SramType));
  Type7.ErrorCorrectionType = CacheErrorUnknown;
  Type7.SystemCacheType     = CacheTypeUnified;
  Type7.Associativity       = CacheAssociativity4Way;
  L1CacheHandle             = 0xFFFF;
  SmbiosAddRecord (&Type7, sizeof (Type7), &Strings, &L1CacheHandle);

  //
  // Processor (Type 4).
  //
  ZeroMem (&Type4, sizeof (Type4));
  ZeroMem (&Strings, sizeof (Strings));
  Type4.Hdr.Type              = EFI_SMBIOS_TYPE_PROCESSOR_INFORMATION;
  Type4.Socket                = SmbiosAddString (&Strings, "SoC");
  Type4.ProcessorType         = CentralProcessor;
  Type4.ProcessorFamily       = ProcessorFamilyOther;
  Type4.ProcessorFamily2      = ProcessorFamilyOther;
  Type4.ProcessorManufacturer = SmbiosAddString (&Strings, "Intel(R) Corporation");
  Type4.ProcessorVersion      = SmbiosAddString (&Strings, "Intel(R) Quark(TM) SoC X1000");

  AsmCpuid (1, &CpuidEax, NULL, NULL, &CpuidEdx);
  CopyMem (&Type4.ProcessorId.Signature, &CpuidEax, sizeof (CpuidEax));
  CopyMem (&Type4.ProcessorId.FeatureFlags, &CpuidEdx, sizeof (CpuidEdx));

  Type4.MaxSpeed          = QUARK_CORE_SPEED_MHZ;
  Type4.CurrentSpeed      = QUARK_CORE_SPEED_MHZ;
  Type4.Status            = PROCESSOR_STATUS_POPULATED_ENABLED;
  Type4.ProcessorUpgrade  = ProcessorUpgradeNone;
  Type4.L1CacheHandle     = L1CacheHandle;
  Type4.L2CacheHandle     = 0xFFFF;
  Type4.L3CacheHandle     = 0xFFFF;
  Type4.CoreCount         = 1;
  Type4.EnabledCoreCount  = 1;
  Type4.ThreadCount       = 1;
  Type4.CoreCount2        = 1;
  Type4.EnabledCoreCount2 = 1;
  Type4.ThreadCount2      = 1;
  Type4.ThreadEnabled     = 1;
  Status = SmbiosAddRecord (&Type4, sizeof (Type4), &Strings, NULL);

  return Status;
}
