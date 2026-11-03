/** @file
  Shared contract for Quark memory settings and PEI variable access.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef QUARK_MEMORY_SETTINGS_H_
#define QUARK_MEMORY_SETTINGS_H_

#define QUARK_MEMORY_SETTINGS_NAME       L"MemorySettings"
#define QUARK_MEMORY_SETTINGS_SIGNATURE  0x51534D54
#define QUARK_MEMORY_SETTINGS_VERSION    6
#define QUARK_MEMORY_SETTINGS_GUID \
  { 0x5d49a1f2, 0x42c7, 0x4ce4, { 0x9a, 0x63, 0x74, 0x1e, 0x2d, 0x81, 0xb0, 0x36 } }

#define QUARK_MEMORY_EFFECTIVE_SIGNATURE  0x514D4546

/// MRC platform-data flags.
#define PDAT_MRC_FLAG_ECC_EN            BIT0
#define PDAT_MRC_FLAG_SCRAMBLE_EN       BIT1
#define PDAT_MRC_FLAG_MEMTEST_EN        BIT2
#define PDAT_MRC_FLAG_TOP_TREE_EN       BIT3
#define PDAT_MRC_FLAG_WR_ODT_EN         BIT4

/// MRC platform data from the build-time PCD.
typedef struct {
  UINT32  Flags;
  UINT8   DramWidth;
  UINT8   DramSpeed;
  UINT8   DramType;
  UINT8   RankMask;
  UINT8   ChanMask;
  UINT8   ChanWidth;
  UINT8   AddrMode;
  UINT8   SrInt;
  UINT8   SrTemp;
  UINT8   DramRonVal;
  UINT8   DramRttNomVal;
  UINT8   DramRttWrVal;
  UINT8   SocRdOdtVal;
  UINT8   SocWrRonVal;
  UINT8   SocWrSlewRate;
  UINT8   DramDensity;
  UINT32  tRAS;
  UINT32  tWTR;
  UINT32  tRRD;
  UINT32  tFAW;
  UINT8   tCL;
} PDAT_MRC_ITEM;

typedef struct {
  UINT32  Signature;
  UINT16  Version;
  UINT8   DramWidth;
  UINT8   RankMask;
  UINT8   DramSpeed;
  UINT8   Reserved0;
  UINT8   tRAS;
  UINT8   tWTR;
  UINT8   tRRD;
  UINT8   tFAW;
  UINT8   tCL;
  UINT8   Reserved1[9];
} QUARK_MEMORY_SETTINGS;

#define QUARK_MEMORY_EFFECTIVE_VERSION    2

typedef struct {
  UINT32  Signature;
  UINT16  Version;
  UINT8   Density;
  UINT8   DramWidth;
  UINT8   RankMask;
  UINT8   DramSpeed;
  UINT8   tCL;
  UINT8   Reserved;
  UINT32  tRAS;
  UINT32  tWTR;
  UINT32  tRRD;
  UINT32  tFAW;
  UINT32  MemorySize;
} QUARK_MEMORY_EFFECTIVE_CONFIG;

#endif