/** @file
Essential platform configuration.

Copyright (c) 2013 Intel Corporation.

SPDX-License-Identifier: BSD-2-Clause-Patent


**/

#include "PlatformInitDxe.h"

//
// The protocols, PPI and GUID defintions for this module
//

//
// The Library classes this module consumes
//

//
// RTC:28208 - System hang/crash when entering probe mode(ITP) when relocating SMBASE
//             Workaround to make default SMRAM UnCachable
//
#define SMM_DEFAULT_SMBASE                  0x30000     // Default SMBASE address
#define SMM_DEFAULT_SMBASE_SIZE_BYTES       0x10000     // Size in bytes of default SMRAM

BOOLEAN                       mMemCfgDone = FALSE;
UINT8                         ChipsetDefaultMac [6] = {0xff,0xff,0xff,0xff,0xff,0xff};

//
// CMOS RTC index and data ports.
//
#define RTC_INDEX_PORT  0x70
#define RTC_DATA_PORT   0x71

VOID
EFIAPI
PlatformInitializeUart0MuxGalileo (
  VOID
  )
/*++


Routine Description:

  This is the routine to initialize UART0 for DBG2 support. The hardware used in this process is a
  Legacy Bridge (Legacy GPIO), I2C controller, a bi-directional MUX and a Cypress CY8C9540A chip.

Arguments:

  None.

Returns:

  None.

--*/
{
  EFI_STATUS                        Status;
  EFI_I2C_DEVICE_ADDRESS            I2CSlaveAddress;
  UINTN                             Length;
  UINT8                             Buffer[2];

  if (PlatformLegacyGpioGetLevel (R_QNC_GPIO_RGLVL_RESUME_WELL, GALILEO_DETERMINE_IOEXP_SLA_RESUMEWELL_GPIO)) {
    I2CSlaveAddress.I2CDeviceAddress = GALILEO_IOEXP_J2HI_7BIT_SLAVE_ADDR;
  } else {
    I2CSlaveAddress.I2CDeviceAddress = GALILEO_IOEXP_J2LO_7BIT_SLAVE_ADDR;
  }

  //
  // Set GPIO_SUS<2> as an output, raise voltage to Vdd.
  //
  PlatformLegacyGpioSetLevel (R_QNC_GPIO_RGLVL_RESUME_WELL, 2, TRUE);

  //
  // Select Port 3
  //
  Length = 2;
  Buffer[0] = 0x18; //sub-address
  Buffer[1] = 0x03; //data

  Status = I2cWriteMultipleByte (
              I2CSlaveAddress,
              EfiI2CSevenBitAddrMode,
              &Length,
              &Buffer
              );
  ASSERT_EFI_ERROR (Status);

  //
  // Set "Pin Direction" bit4 and bit5 as outputs
  //
  Length = 2;
  Buffer[0] = 0x1C; //sub-address
  Buffer[1] = 0xCF; //data

  Status = I2cWriteMultipleByte (
              I2CSlaveAddress,
              EfiI2CSevenBitAddrMode,
              &Length,
              &Buffer
              );
  ASSERT_EFI_ERROR (Status);

  //
  // Lower GPORT3 bit4 and bit5 to Vss
  //
  Length = 2;
  Buffer[0] = 0x0B; //sub-address
  Buffer[1] = 0xCF; //data

  Status = I2cWriteMultipleByte (
              I2CSlaveAddress,
              EfiI2CSevenBitAddrMode,
              &Length,
              &Buffer
              );
  ASSERT_EFI_ERROR (Status);
}

VOID
EFIAPI
PlatformInitializeUart0MuxGalileoGen2 (
  VOID
  )
/*++


Routine Description:

  This is the routine to initialize UART0 on GalileoGen2. The hardware used in this process is
  I2C controller and the configuring the following IO Expander signal.

  EXP1.P1_5 should be configured as an output & driven high.
  EXP1.P0_0 should be configured as an output & driven high.
  EXP0.P1_4 should be configured as an output, driven low.
  EXP1.P0_1 pullup should be disabled.
  EXP0.P1_5 Pullup should be disabled.

Arguments:

  None.

Returns:

  None.

--*/

{
  //
  //  EXP1.P1_5 should be configured as an output & driven high.
  //
  PlatformPcal9555GpioSetDir (
    GALILEO_GEN2_IOEXP1_7BIT_SLAVE_ADDR,  // IO Expander 1.
    13,                                   // P1-5.
    TRUE
    );
  PlatformPcal9555GpioSetLevel (
    GALILEO_GEN2_IOEXP1_7BIT_SLAVE_ADDR,  // IO Expander 1.
    13,                                   // P1-5.
    TRUE
    );

  //
  // EXP1.P0_0 should be configured as an output & driven high.
  //
  PlatformPcal9555GpioSetDir (
    GALILEO_GEN2_IOEXP0_7BIT_SLAVE_ADDR,  // IO Expander 0.
    0,                                    // P0_0.
    TRUE
    );
  PlatformPcal9555GpioSetLevel (
    GALILEO_GEN2_IOEXP0_7BIT_SLAVE_ADDR,  // IO Expander 0.
    0,                                    // P0_0.
    TRUE
    );

  //
  //  EXP0.P1_4 should be configured as an output, driven low.
  //
  PlatformPcal9555GpioSetDir (
    GALILEO_GEN2_IOEXP0_7BIT_SLAVE_ADDR,  // IO Expander 0.
    12,                                   // P1-4.
    FALSE
    );
  PlatformPcal9555GpioSetLevel (          // IO Expander 0.
    GALILEO_GEN2_IOEXP0_7BIT_SLAVE_ADDR,  // P1-4
    12,
    FALSE
    );

  //
  // EXP1.P0_1 pullup should be disabled.
  //
  PlatformPcal9555GpioDisablePull (
    GALILEO_GEN2_IOEXP1_7BIT_SLAVE_ADDR,  // IO Expander 1.
    1                                     // P0-1.
    );

  //
  // EXP0.P1_5 Pullup should be disabled.
  //
  PlatformPcal9555GpioDisablePull (
    GALILEO_GEN2_IOEXP0_7BIT_SLAVE_ADDR,  // IO Expander 0.
    13                                    // P1-5.
    );
}

VOID
EFIAPI
PlatformConfigOnSmmConfigurationProtocol (
  IN  EFI_EVENT Event,
  IN  VOID      *Context
  )
/*++

Routine Description:

  Function runs in PI-DXE to perform platform specific config when
  SmmConfigurationProtocol is installed.

Arguments:
  Event       - The event that occured.
  Context     - For EFI compatiblity.  Not used.

Returns:
  None.
--*/

{
  EFI_STATUS            Status;
  UINT32                NewValue;
  UINT64                BaseAddress;
  UINT64                SmramLength;
  VOID                  *SmmCfgProt;

  Status = gBS->LocateProtocol (&gEfiSmmConfigurationProtocolGuid, NULL, &SmmCfgProt);
  if (Status != EFI_SUCCESS){
    DEBUG ((DEBUG_INFO, "gEfiSmmConfigurationProtocolGuid triggered but not valid.\n"));
    return;
  }
  if (mMemCfgDone) {
    DEBUG ((DEBUG_INFO, "Platform DXE Mem config already done.\n"));
    return;
  }

  //
  // Disable eSram block (this will also clear/zero eSRAM)
  // We only use eSRAM in the PEI phase. Disable now that we are in the DXE phase
  //
  NewValue = QNCPortRead (QUARK_NC_MEMORY_MANAGER_SB_PORT_ID, QUARK_NC_MEMORY_MANAGER_ESRAMPGCTRL_BLOCK);
  NewValue |= BLOCK_DISABLE_PG;
  QNCPortWrite (QUARK_NC_MEMORY_MANAGER_SB_PORT_ID, QUARK_NC_MEMORY_MANAGER_ESRAMPGCTRL_BLOCK, NewValue);

  //
  // Update HMBOUND to top of DDR3 memory and LOCK
  // We disabled eSRAM so now we move HMBOUND down to top of DDR3
  //
  QNCGetTSEGMemoryRange (&BaseAddress, &SmramLength);
  NewValue = (UINT32)(BaseAddress + SmramLength);
  DEBUG ((EFI_D_INFO,"Locking HMBOUND at: = 0x%8x\n",NewValue));
  QNCPortWrite (QUARK_NC_HOST_BRIDGE_SB_PORT_ID, QUARK_NC_HOST_BRIDGE_HMBOUND_REG, (NewValue | HMBOUND_LOCK));

  //
  // Lock IMR5 now that HMBOUND is locked (legacy S3 region)
  //
  NewValue = QNCPortRead (QUARK_NC_MEMORY_MANAGER_SB_PORT_ID, QUARK_NC_MEMORY_MANAGER_IMR5+QUARK_NC_MEMORY_MANAGER_IMRXL);
  NewValue |= IMR_LOCK;
  QNCPortWrite (QUARK_NC_MEMORY_MANAGER_SB_PORT_ID, QUARK_NC_MEMORY_MANAGER_IMR5+QUARK_NC_MEMORY_MANAGER_IMRXL, NewValue);

  //
  // Lock IMR6 now that HMBOUND is locked (ACPI Reclaim/ACPI/Runtime services/Reserved)
  //
  NewValue = QNCPortRead (QUARK_NC_MEMORY_MANAGER_SB_PORT_ID, QUARK_NC_MEMORY_MANAGER_IMR6+QUARK_NC_MEMORY_MANAGER_IMRXL);
  NewValue |= IMR_LOCK;
  QNCPortWrite (QUARK_NC_MEMORY_MANAGER_SB_PORT_ID, QUARK_NC_MEMORY_MANAGER_IMR6+QUARK_NC_MEMORY_MANAGER_IMRXL, NewValue);

  //
  // Disable IMR2 memory protection (RMU Main Binary)
  //
  QncImrWrite (
            QUARK_NC_MEMORY_MANAGER_IMR2,
            (UINT32)(IMRL_RESET & ~IMR_EN),
            (UINT32)IMRH_RESET,
            (UINT32)IMRX_ALL_ACCESS,
            (UINT32)IMRX_ALL_ACCESS
        );

  //
  // Disable IMR3 memory protection (Default SMRAM)
  //
  QncImrWrite (
            QUARK_NC_MEMORY_MANAGER_IMR3,
            (UINT32)(IMRL_RESET & ~IMR_EN),
            (UINT32)IMRH_RESET,
            (UINT32)IMRX_ALL_ACCESS,
            (UINT32)IMRX_ALL_ACCESS
        );

  //
  // Disable IMR4 memory protection (eSRAM).
  //
  QncImrWrite (
            QUARK_NC_MEMORY_MANAGER_IMR4,
            (UINT32)(IMRL_RESET & ~IMR_EN),
            (UINT32)IMRH_RESET,
            (UINT32)IMRX_ALL_ACCESS,
            (UINT32)IMRX_ALL_ACCESS
        );

  //
  // RTC:28208 - System hang/crash when entering probe mode(ITP) when relocating SMBASE
  //             Workaround to make default SMRAM UnCachable
  //
  Status = gDS->SetMemorySpaceAttributes (
                  (EFI_PHYSICAL_ADDRESS) SMM_DEFAULT_SMBASE,
                  SMM_DEFAULT_SMBASE_SIZE_BYTES,
                  EFI_MEMORY_WB
                  );
  ASSERT_EFI_ERROR (Status);

  mMemCfgDone = TRUE;
}

VOID
EFIAPI
PlatformConfigOnSpiReady (
  IN  EFI_EVENT Event,
  IN  VOID      *Context
  )
/*++

Routine Description:

  Function runs in PI-DXE to perform platform specific config when SPI
  interface is ready.

Arguments:
  Event       - The event that occured.
  Context     - For EFI compatiblity.  Not used.

Returns:
  None.

--*/
{
  EFI_STATUS                        Status;
  VOID                              *SpiReadyProt = NULL;
  EFI_PLATFORM_TYPE                 Type;
  EFI_BOOT_MODE                      BootMode;

  BootMode = GetBootModeHob ();

  Status = gBS->LocateProtocol (&gEfiSmmSpiReadyProtocolGuid, NULL, &SpiReadyProt);
  if (Status != EFI_SUCCESS){
    DEBUG ((DEBUG_INFO, "gEfiSmmSpiReadyProtocolGuid triggered but not valid.\n"));
    return;
  }

  //
  // Lock regions SPI flash.
  //
  PlatformFlashLockPolicy (FALSE);

  //
  // Configurations and checks to be done when DXE tracing available.
  //

  //
  // Platform specific Signal routing.
  //

  //
  // Skip any signal not needed for recovery and flash update.
  //
  if (BootMode != BOOT_ON_FLASH_UPDATE && BootMode != BOOT_IN_RECOVERY_MODE) {

    //
    // Galileo Platform UART0 support.
    //
    Type = (EFI_PLATFORM_TYPE)PcdGet16 (PcdPlatformType);
    if (Type == Galileo) {
      //
      // Use MUX to connect out UART0 pins.
      //
      PlatformInitializeUart0MuxGalileo ();
    }

    //
    // GalileoGen2 Platform UART0 support.
    //
    if (Type == GalileoGen2) {
      //
      // Use route out UART0 pins.
      //
      PlatformInitializeUart0MuxGalileoGen2 ();
    }
  }
}

/**
  Check that a MAC address is a usable unicast address.

  @param  MacAddr  Address to check.

  @retval TRUE   The address is unicast and neither all zeros nor all ones.
  @retval FALSE  The address cannot be used.
**/
STATIC
BOOLEAN
IsUsableMacAddr (
  IN CONST UINT8  *MacAddr
  )
{
  UINTN    Index;
  BOOLEAN  AllZeros;

  AllZeros = TRUE;
  for (Index = 0; Index < 6; Index++) {
    AllZeros = (BOOLEAN)(AllZeros && (MacAddr[Index] == 0));
  }

  return (BOOLEAN)(!AllZeros &&
                   ((MacAddr[0] & BIT0) == 0) &&
                   (CompareMem (ChipsetDefaultMac, MacAddr, sizeof (ChipsetDefaultMac)) != 0));
}

/**
  Mix a 64-bit value (SplitMix64 finalizer), so every input bit affects
  every output bit.

  @param  Value  Value to mix.

  @return The mixed value.
**/
STATIC
UINT64
MixBits64 (
  IN UINT64  Value
  )
{
  Value ^= RShiftU64 (Value, 30);
  Value  = MultU64x64 (Value, 0xBF58476D1CE4E5B9ULL);
  Value ^= RShiftU64 (Value, 27);
  Value  = MultU64x64 (Value, 0x94D049BB133111EBULL);
  Value ^= RShiftU64 (Value, 31);
  return Value;
}

/**
  Collect 64 random bits for a MAC address.

  The X1000 has no hardware random number generator: RngLib derives its
  bits from timer jitter. Boards running the same firmware reach this point
  after nearly the same number of cycles, so several RngLib samples are
  mixed with the TSC and the RTC time, which differ between boards and
  between power-ups.

  @param  Random  Receives the random bits.

  @retval TRUE   Random bits were returned.
  @retval FALSE  RngLib returned no random number.
**/
STATIC
BOOLEAN
GetMacRandomBits (
  OUT UINT64  *Random
  )
{
  STATIC CONST UINT8  RtcRegisters[] = { 0x00, 0x02, 0x04, 0x07, 0x08, 0x09 };
  UINT64              Seed;
  UINT64              Sample;
  UINTN               Index;
  UINT8               NmiMask;
  EFI_TPL             OldTpl;

  Seed = 0;
  for (Index = 0; Index < 16; Index++) {
    if (!GetRandomNumber64 (&Sample)) {
      return FALSE;
    }

    Seed = MixBits64 (Seed ^ Sample ^ AsmReadTsc ());
  }

  //
  // RTC seconds, minutes, hours, day, month and year. Keep the NMI mask
  // bit of the index port as it is. Raise the TPL so the RTC driver, which
  // also runs from timer callbacks, cannot change the index port between
  // the index write and the data read.
  //
  OldTpl  = gBS->RaiseTPL (TPL_HIGH_LEVEL);
  NmiMask = (UINT8)(IoRead8 (RTC_INDEX_PORT) & BIT7);
  for (Index = 0; Index < ARRAY_SIZE (RtcRegisters); Index++) {
    IoWrite8 (RTC_INDEX_PORT, (UINT8)(NmiMask | RtcRegisters[Index]));
    Seed = MixBits64 (Seed ^ LShiftU64 (IoRead8 (RTC_DATA_PORT), (UINTN)(8 * Index)));
  }

  gBS->RestoreTPL (OldTpl);

  *Random = MixBits64 (Seed ^ AsmReadTsc ());
  return TRUE;
}

/**
  Give Ethernet controller 0 a stable address that survives updates.

  Galileo boards have no MAC EEPROM. The address can only come from VPD,
  and a capsule update rewrites VPD with the build default. So:
  - When VPD holds an address, keep a copy in a non-volatile variable. A
    later update that resets VPD then keeps using it.
  - When VPD holds no address and no variable exists (first boot), generate
    a random, locally administered unicast address, keep it in the variable
    and program it.
  PEI programs the variable's address on every boot when VPD has none.

  @param  Event    The event that occurred.
  @param  Context  Not used.
**/
STATIC
VOID
EFIAPI
PlatformConfigOnVariableWrite (
  IN  EFI_EVENT  Event,
  IN  VOID       *Context
  )
{
  EFI_STATUS   Status;
  VOID         *Interface;
  CONST UINT8  *VpdMac;
  UINT8        StoredMac[6];
  UINT8        MacAddr[6];
  UINTN        Size;
  BOOLEAN      HaveStored;
  UINT64       Random;

  Status = gBS->LocateProtocol (&gEfiVariableWriteArchProtocolGuid, NULL, &Interface);
  if (EFI_ERROR (Status)) {
    return;
  }

  gBS->CloseEvent (Event);

  Size       = sizeof (StoredMac);
  Status     = gRT->GetVariable (QUARK_ETHERNET_MAC0_NAME, &gQuarkEthernetMacGuid, NULL, &Size, StoredMac);
  HaveStored = (BOOLEAN)(!EFI_ERROR (Status) && (Size == sizeof (StoredMac)) && IsUsableMacAddr (StoredMac));

  VpdMac = (CONST UINT8 *)PcdGetPtr (PcdIohEthernetMac0);
  if (IsUsableMacAddr (VpdMac)) {
    //
    // PEI already programmed the VPD address. Only keep the copy current.
    //
    if (HaveStored && (CompareMem (StoredMac, VpdMac, sizeof (StoredMac)) == 0)) {
      return;
    }

    Status = gRT->SetVariable (
                    QUARK_ETHERNET_MAC0_NAME,
                    &gQuarkEthernetMacGuid,
                    EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS,
                    sizeof (StoredMac),
                    (VOID *)VpdMac
                    );
    DEBUG ((DEBUG_INFO, "Ethernet MAC: saved the VPD address: %r\n", Status));
    return;
  }

  if (HaveStored) {
    return;
  }

  do {
    if (!GetMacRandomBits (&Random)) {
      DEBUG ((DEBUG_ERROR, "Ethernet MAC: no random number, address not generated\n"));
      return;
    }

    CopyMem (MacAddr, &Random, sizeof (MacAddr));
    //
    // Locally administered (bit 1) unicast (bit 0 clear) address.
    //
    MacAddr[0] = (UINT8)((MacAddr[0] & ~BIT0) | BIT1);
  } while (!IsUsableMacAddr (MacAddr));

  Status = gRT->SetVariable (
                  QUARK_ETHERNET_MAC0_NAME,
                  &gQuarkEthernetMacGuid,
                  EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS,
                  sizeof (MacAddr),
                  MacAddr
                  );
  DEBUG ((
    DEBUG_INFO,
    "Ethernet MAC: generated %02x:%02x:%02x:%02x:%02x:%02x, save %r\n",
    MacAddr[0], MacAddr[1], MacAddr[2], MacAddr[3], MacAddr[4], MacAddr[5],
    Status
    ));

  //
  // PCI enumeration has not run yet, so the controller can still be
  // programmed through its temporary BAR.
  //
  SetLanControllerMacAddr (
    IOH_MAC0_BUS_NUMBER,
    IOH_MAC0_DEVICE_NUMBER,
    IOH_MAC0_FUNCTION_NUMBER,
    MacAddr,
    (UINT32)PcdGet64 (PcdIohMac0MmioBase)
    );
}

EFI_STATUS
EFIAPI
CreateConfigEvents (
  VOID
  )
/*++

Routine Description:

Arguments:
  None

Returns:
  EFI_STATUS

--*/
{
  EFI_EVENT   EventSmmCfg;
  EFI_EVENT   EventSpiReady;
  EFI_EVENT   EventVariableWrite;
  VOID        *RegistrationSmmCfg;
  VOID        *RegistrationSpiReady;
  VOID        *RegistrationVariableWrite;

  //
  // Schedule callback for when SmmConfigurationProtocol installed.
  //
  EventSmmCfg = EfiCreateProtocolNotifyEvent (
                  &gEfiSmmConfigurationProtocolGuid,
                  TPL_CALLBACK,
                  PlatformConfigOnSmmConfigurationProtocol,
                  NULL,
                  &RegistrationSmmCfg
                  );
  ASSERT (EventSmmCfg != NULL);

  //
  // Schedule callback to setup SPI Flash Policy when SPI interface ready.
  //
  EventSpiReady = EfiCreateProtocolNotifyEvent (
                    &gEfiSmmSpiReadyProtocolGuid,
                    TPL_CALLBACK,
                    PlatformConfigOnSpiReady,
                    NULL,
                    &RegistrationSpiReady
                    );
  ASSERT (EventSpiReady != NULL);

  //
  // Generate the Ethernet MAC address once variables can be written.
  //
  EventVariableWrite = EfiCreateProtocolNotifyEvent (
                         &gEfiVariableWriteArchProtocolGuid,
                         TPL_CALLBACK,
                         PlatformConfigOnVariableWrite,
                         NULL,
                         &RegistrationVariableWrite
                         );
  ASSERT (EventVariableWrite != NULL);
  return EFI_SUCCESS;
}
