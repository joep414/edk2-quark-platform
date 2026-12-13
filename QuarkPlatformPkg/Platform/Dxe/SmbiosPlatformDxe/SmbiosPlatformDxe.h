/** @file
  SMBIOS tables for Intel Galileo boards.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef SMBIOS_PLATFORM_DXE_H_
#define SMBIOS_PLATFORM_DXE_H_

#include <PiDxe.h>

#include <IndustryStandard/SmBios.h>
#include <Protocol/Smbios.h>

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/PciLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>

#include <Platform.h>

//
// Upper bound on the strings of one structure.
//
#define SMBIOS_PLATFORM_MAX_STRINGS  8

//
// The strings of one SMBIOS structure, in string number order. String
// number 0 means "no string" and is used for every unknown value instead of
// placeholder text.
//
typedef struct {
  CONST CHAR8    *Strings[SMBIOS_PLATFORM_MAX_STRINGS];
  UINTN          Count;
} SMBIOS_STRING_SET;

//
// A connector on the board (SMBIOS Type 8).
//
typedef struct {
  CONST CHAR8    *InternalDesignator;
  UINT8          InternalConnectorType;
  CONST CHAR8    *ExternalDesignator;
  UINT8          ExternalConnectorType;
  UINT8          PortType;
} SMBIOS_PLATFORM_PORT;

//
// What SMBIOS reports for one board type.
//
// SystemName is the product name as sold, for the system (Type 1) product
// name shown on the front page. ProductName is always PcdPlatformTypeName,
// used for the baseboard (Type 2) product name, which Linux (stmmac,
// intel_quark_i2c_gpio) and mraa match exactly. Type 1 falls back to
// ProductName when SystemName is NULL.
//
typedef struct {
  EFI_PLATFORM_TYPE             PlatformType;
  CONST CHAR8                   *SystemName;
  CONST CHAR8                   *ProductName;
  CONST SMBIOS_PLATFORM_PORT    *Ports;
  UINTN                         PortCount;
  BOOLEAN                       MiniPcieSlot;
} SMBIOS_PLATFORM_BOARD;

/**
  Add a string to a structure's string set.

  @param[in, out] StringSet  String set of the structure.
  @param[in]      String     ASCII string, or NULL or "" for no string.

  @return The SMBIOS string number, or 0 if String is NULL or empty.
**/
SMBIOS_TABLE_STRING
SmbiosAddString (
  IN OUT SMBIOS_STRING_SET  *StringSet,
  IN     CONST CHAR8        *String OPTIONAL
  );

/**
  Add one structure to the SMBIOS table.

  @param[in]  Record     Formatted area of the structure. Hdr.Type is used.
  @param[in]  Length     Length of the formatted area.
  @param[in]  StringSet  Strings of the structure, or NULL for none.
  @param[out] Handle     Handle assigned to the structure, optional.

  @retval EFI_SUCCESS  The structure was added.
  @return Other        Error from the SMBIOS protocol or memory allocation.
**/
EFI_STATUS
SmbiosAddRecord (
  IN  VOID                     *Record,
  IN  UINTN                    Length,
  IN  CONST SMBIOS_STRING_SET  *StringSet OPTIONAL,
  OUT EFI_SMBIOS_HANDLE        *Handle OPTIONAL
  );

/**
  Return the description of the board this image runs on.
**/
CONST SMBIOS_PLATFORM_BOARD *
SmbiosGetBoard (
  VOID
  );

/**
  Return the system UUID: derived from the Ethernet MAC address when one is
  programmed, otherwise generated once and kept in a variable.

  @param[out] Uuid  System UUID.
**/
VOID
SmbiosGetSystemUuid (
  OUT GUID  *Uuid
  );

EFI_STATUS
SmbiosAddBiosInformation (
  VOID
  );

EFI_STATUS
SmbiosAddSystemInformation (
  IN CONST SMBIOS_PLATFORM_BOARD  *Board
  );

EFI_STATUS
SmbiosAddProcessorInformation (
  VOID
  );

EFI_STATUS
SmbiosAddMemoryInformation (
  VOID
  );

EFI_STATUS
SmbiosAddBoardDevices (
  IN CONST SMBIOS_PLATFORM_BOARD  *Board
  );

#endif
