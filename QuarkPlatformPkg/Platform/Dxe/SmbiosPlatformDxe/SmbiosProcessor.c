/** @file
  SMBIOS processor (Type 4) and cache (Type 7) information for the
  Intel Quark SoC X1000.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "SmbiosPlatformDxe.h"

#include <Register/Intel/Cpuid.h>

//
// Quark SoC X1000: one core and one thread, with a 16 KB, 4-way set
// associative, unified L1 cache and no L2 or L3 cache. CPUID does not
// describe the cache (leaves 2 and 4 report nothing), so these come from the
// datasheet.
//
#define QUARK_L1_CACHE_SIZE_KB   16
#define QUARK_CORE_COUNT         1

//
// Time over which the core speed is measured. The ACPI PM timer is the
// reference; one tick of it is 0.003% of this interval.
//
#define CORE_SPEED_MEASURE_US  10000

//
// Cache configuration (SMBIOS 7.8): level 1, internal, enabled, write-back.
//
#define CACHE_CONFIG_L1_INTERNAL_ENABLED_WRITE_BACK  0x0180

//
// Cache handle of a cache level the processor does not have (SMBIOS 7.5).
//
#define SMBIOS_NO_CACHE_HANDLE  0xFFFF

//
// Processor status (SMBIOS 7.5): socket populated, CPU enabled.
//
#define PROCESSOR_STATUS_POPULATED_ENABLED  0x41

/**
  Measure the core speed.

  The TSC runs at the core clock, whose speed the frequency SKU straps
  select. It is counted across a delay timed by the ACPI PM timer, with
  interrupts disabled so that no handler stretches the delay.

  @return The core speed in MHz, or 0 if it could not be measured.
**/
STATIC
UINT16
SmbiosMeasureCoreSpeedMhz (
  VOID
  )
{
  BOOLEAN  InterruptState;
  UINT64   StartTsc;
  UINT64   EndTsc;
  UINT64   SpeedMhz;

  InterruptState = SaveAndDisableInterrupts ();
  StartTsc       = AsmReadTsc ();
  MicroSecondDelay (CORE_SPEED_MEASURE_US);
  EndTsc         = AsmReadTsc ();
  SetInterruptState (InterruptState);

  //
  // TSC ticks per microsecond are MHz; round to the nearest MHz.
  //
  SpeedMhz = DivU64x32 (EndTsc - StartTsc + CORE_SPEED_MEASURE_US / 2, CORE_SPEED_MEASURE_US);
  if (SpeedMhz > MAX_UINT16) {
    DEBUG ((DEBUG_WARN, "SMBIOS: core speed %Lu MHz out of range; reported as unknown.\n", SpeedMhz));
    return 0;
  }

  DEBUG ((DEBUG_INFO, "SMBIOS: core speed %Lu MHz.\n", SpeedMhz));
  return (UINT16)SpeedMhz;
}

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
  CPUID_VERSION_INFO_EAX  VersionEax;
  CPUID_VERSION_INFO_EDX  VersionEdx;
  UINT16                  CoreSpeedMhz;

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
  L1CacheHandle             = SMBIOS_NO_CACHE_HANDLE;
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

  AsmCpuid (CPUID_VERSION_INFO, &VersionEax.Uint32, NULL, NULL, &VersionEdx.Uint32);
  CopyMem (&Type4.ProcessorId.Signature, &VersionEax, sizeof (VersionEax));
  CopyMem (&Type4.ProcessorId.FeatureFlags, &VersionEdx, sizeof (VersionEdx));

  CoreSpeedMhz            = SmbiosMeasureCoreSpeedMhz ();
  Type4.MaxSpeed          = CoreSpeedMhz;
  Type4.CurrentSpeed      = CoreSpeedMhz;
  Type4.Status            = PROCESSOR_STATUS_POPULATED_ENABLED;
  Type4.ProcessorUpgrade  = ProcessorUpgradeNone;
  Type4.L1CacheHandle     = L1CacheHandle;
  Type4.L2CacheHandle     = SMBIOS_NO_CACHE_HANDLE;
  Type4.L3CacheHandle     = SMBIOS_NO_CACHE_HANDLE;
  Type4.CoreCount         = QUARK_CORE_COUNT;
  Type4.EnabledCoreCount  = QUARK_CORE_COUNT;
  Type4.ThreadCount       = QUARK_CORE_COUNT;
  Type4.CoreCount2        = QUARK_CORE_COUNT;
  Type4.EnabledCoreCount2 = QUARK_CORE_COUNT;
  Type4.ThreadCount2      = QUARK_CORE_COUNT;
  Type4.ThreadEnabled     = QUARK_CORE_COUNT;
  Status = SmbiosAddRecord (&Type4, sizeof (Type4), &Strings, NULL);

  return Status;
}
