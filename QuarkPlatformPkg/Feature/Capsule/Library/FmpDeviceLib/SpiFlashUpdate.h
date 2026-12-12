/** @file
  SPI flash erase and program helpers for the Quark system firmware
  FmpDeviceLib.

  Copyright (c) 2016 - 2018, Intel Corporation. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef SPI_FLASH_UPDATE_H_
#define SPI_FLASH_UPDATE_H_

#include <Uefi.h>
#include <Protocol/FirmwareManagement.h>

//
// Smallest erasable unit of the SPI part. The chipset requires 4 KB.
//
#define SPI_FLASH_BLOCK_SIZE  SIZE_4KB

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
  );

#endif
