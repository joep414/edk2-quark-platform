/** @file
  ACPI Debug Port Table 2 (DBG2) layout for this platform, defined by the
  Microsoft Debug Port Table 2 specification.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef _DBG2_H_
#define _DBG2_H_

#include <IndustryStandard/Acpi.h>
#include <IndustryStandard/DebugPort2Table.h>

#define EFI_ACPI_OEM_DBG2_REVISION  0x01

//
// Number of debug device information structures in the table.
//
#define DBG2_NUMBER_OF_DEBUG_DEVICES  1

//
// Number of Generic Address Registers in the UART debug device entry.
//
#define DBG2_UART_NUMBER_OF_GAR  1

//
// ACPI namespace path of the debug UART: HSUART1, PCI Bus 0, Device 20,
// Function 5 (PcdIohUart*Number), declared as URT1 in QuarkSouthCluster.asi.
//
#define DBG2_UART_NAMESPACE_STRING  "\\_SB.PCI0.URT1"

//
// Debug UART register window: MMIO BAR0 of HSUART1 (PcdSerialRegisterBase),
// 4 KiB wide (B_IOH_UART_MEMBAR_ADDRESS_MASK).
//
#define DBG2_UART_BASE_ADDRESS  0x000000009412B000
#define DBG2_UART_ADDRESS_SIZE  0x1000

#pragma pack(1)

//
// One debug device information structure with its variable-length data.
//
typedef struct {
  EFI_ACPI_DBG2_DEBUG_DEVICE_INFORMATION_STRUCT    Device;
  EFI_ACPI_6_0_GENERIC_ADDRESS_STRUCTURE           BaseAddressRegister[DBG2_UART_NUMBER_OF_GAR];
  UINT32                                           AddressSize[DBG2_UART_NUMBER_OF_GAR];
  CHAR8                                            NameSpaceString[sizeof (DBG2_UART_NAMESPACE_STRING)];
} DBG2_UART_DEBUG_DEVICE;

typedef struct {
  EFI_ACPI_DEBUG_PORT_2_DESCRIPTION_TABLE    Header;
  DBG2_UART_DEBUG_DEVICE                     Uart;
} EFI_ACPI_DBG2_TABLE;

#pragma pack()

#endif
