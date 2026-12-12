/** @file
  SPI flash erase and program helpers for the Quark system firmware
  FmpDeviceLib.

  Copyright (c) 2016 - 2018, Intel Corporation. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <PiDxe.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/PcdLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/Spi.h>

#include "SpiFlashUpdate.h"

//
// SPI default opcode slots
//
#define SPI_OPCODE_WRITE_INDEX  3
#define SPI_OPCODE_ERASE_INDEX  5

STATIC EFI_SPI_PROTOCOL  *mSpiProtocol = NULL;

/**
  Erase one block of flash.

  @param[in] FlashOffset  Offset of the block from the start of the flash part.

  @return Status of the SPI erase command.
**/
STATIC
EFI_STATUS
SpiFlashEraseBlock (
  IN UINTN  FlashOffset
  )
{
  EFI_STATUS  Status;

  Status = mSpiProtocol->Execute (
                           mSpiProtocol,
                           SPI_OPCODE_ERASE_INDEX, // OpcodeIndex
                           0,                      // PrefixOpcodeIndex
                           FALSE,                  // DataCycle
                           TRUE,                   // Atomic
                           FALSE,                  // ShiftOut
                           FlashOffset,            // Address
                           0,                      // Data Number
                           NULL,
                           EnumSpiRegionBios       // SPI_REGION_TYPE
                           );
  AsmWbinvd ();
  return Status;
}

/**
  Program one block of flash. The block must be erased.

  @param[in] FlashOffset  Offset of the block from the start of the flash part.
  @param[in] Buffer       SPI_FLASH_BLOCK_SIZE bytes to program.

  @return Status of the SPI program command.
**/
STATIC
EFI_STATUS
SpiFlashWriteBlock (
  IN UINTN        FlashOffset,
  IN CONST UINT8  *Buffer
  )
{
  EFI_STATUS  Status;

  Status = mSpiProtocol->Execute (
                           mSpiProtocol,
                           SPI_OPCODE_WRITE_INDEX, // OpcodeIndex
                           0,                      // PrefixOpcodeIndex
                           TRUE,                   // DataCycle
                           TRUE,                   // Atomic
                           TRUE,                   // ShiftOut
                           FlashOffset,            // Address
                           SPI_FLASH_BLOCK_SIZE,   // Data Number
                           (UINT8 *)Buffer,
                           EnumSpiRegionBios       // SPI_REGION_TYPE
                           );
  AsmWbinvd ();
  return Status;
}

/**
  Write a range of flash with the matching range of a new image.

  Blocks that already hold the new contents are skipped. Every block that
  is written is read back and compared.

  @param[in] FlashAddress     CPU address of the first byte to update.
                              Must be a multiple of SPI_FLASH_BLOCK_SIZE.
  @param[in] Buffer           New contents.
  @param[in] Length           Bytes to update. Must be a multiple of
                              SPI_FLASH_BLOCK_SIZE.
  @param[in] Progress         Optional progress callback.
  @param[in] StartPercentage  Progress reported before the first block.
  @param[in] EndPercentage    Progress reported after the last block.

  @retval EFI_SUCCESS            The range holds the new contents.
  @retval EFI_INVALID_PARAMETER  The range is not block aligned or is
                                 outside the flash part.
  @retval EFI_NOT_READY          The SPI protocol is not available.
  @retval EFI_DEVICE_ERROR       An erase, program or verify failed.
**/
EFI_STATUS
SpiFlashUpdateRange (
  IN UINTN                                          FlashAddress,
  IN CONST UINT8                                    *Buffer,
  IN UINTN                                          Length,
  IN EFI_FIRMWARE_MANAGEMENT_UPDATE_IMAGE_PROGRESS  Progress         OPTIONAL,
  IN UINTN                                          StartPercentage,
  IN UINTN                                          EndPercentage
  )
{
  EFI_STATUS  Status;
  UINTN       FlashBase;
  UINTN       FlashSize;
  UINTN       BlockCount;
  UINTN       Index;
  UINTN       Offset;
  UINT8       *Current;

  FlashBase = (UINTN)PcdGet32 (PcdFlashAreaBaseAddress);
  FlashSize = (UINTN)PcdGet32 (PcdFlashAreaSize);

  if (((FlashAddress % SPI_FLASH_BLOCK_SIZE) != 0) ||
      ((Length % SPI_FLASH_BLOCK_SIZE) != 0) ||
      (FlashAddress < FlashBase) ||
      (Length > FlashSize) ||
      (FlashAddress - FlashBase > FlashSize - Length))
  {
    return EFI_INVALID_PARAMETER;
  }

  if (mSpiProtocol == NULL) {
    Status = gBS->LocateProtocol (&gEfiSpiProtocolGuid, NULL, (VOID **)&mSpiProtocol);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "SpiFlashUpdate: SPI protocol not found - %r\n", Status));
      mSpiProtocol = NULL;
      return EFI_NOT_READY;
    }
  }

  BlockCount = Length / SPI_FLASH_BLOCK_SIZE;
  for (Index = 0; Index < BlockCount; Index++) {
    if ((Progress != NULL) && (BlockCount != 0)) {
      Progress (StartPercentage + ((Index * (EndPercentage - StartPercentage)) / BlockCount));
    }

    Offset  = Index * SPI_FLASH_BLOCK_SIZE;
    Current = (UINT8 *)(FlashAddress + Offset);
    if (CompareMem (Current, Buffer + Offset, SPI_FLASH_BLOCK_SIZE) == 0) {
      continue;
    }

    Status = SpiFlashEraseBlock (FlashAddress + Offset - FlashBase);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "SpiFlashUpdate: erase 0x%x - %r\n", FlashAddress + Offset, Status));
      return EFI_DEVICE_ERROR;
    }

    Status = SpiFlashWriteBlock (FlashAddress + Offset - FlashBase, Buffer + Offset);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "SpiFlashUpdate: write 0x%x - %r\n", FlashAddress + Offset, Status));
      return EFI_DEVICE_ERROR;
    }

    if (CompareMem (Current, Buffer + Offset, SPI_FLASH_BLOCK_SIZE) != 0) {
      DEBUG ((DEBUG_ERROR, "SpiFlashUpdate: verify 0x%x failed\n", FlashAddress + Offset));
      return EFI_DEVICE_ERROR;
    }
  }

  if (Progress != NULL) {
    Progress (EndPercentage);
  }

  return EFI_SUCCESS;
}
