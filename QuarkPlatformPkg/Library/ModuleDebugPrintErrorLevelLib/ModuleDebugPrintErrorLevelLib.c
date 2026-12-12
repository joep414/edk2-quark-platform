/** @file
  Debug print error level library with a level owned by the module.

  The level starts at PcdDebugPrintErrorLevel. SetDebugPrintErrorLevel()
  changes it for the calling module only and stores nothing, unlike
  DxeDebugPrintErrorLevelLib, which writes a non-volatile variable that
  every module reads.

  Copyright (c) 2026, Quark platform contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Base.h>
#include <Library/DebugPrintErrorLevelLib.h>
#include <Library/PcdLib.h>

STATIC BOOLEAN  mLevelSet = FALSE;
STATIC UINT32   mLevel;

/**
  Return the debug print error level mask for this module.

  @return  The level set by SetDebugPrintErrorLevel(), or
           PcdDebugPrintErrorLevel if it was not set.
**/
UINT32
EFIAPI
GetDebugPrintErrorLevel (
  VOID
  )
{
  if (mLevelSet) {
    return mLevel;
  }

  return PcdGet32 (PcdDebugPrintErrorLevel);
}

/**
  Set the debug print error level mask for this module.

  @param  ErrorLevel  The new mask.

  @retval TRUE        Always.
**/
BOOLEAN
EFIAPI
SetDebugPrintErrorLevel (
  UINT32  ErrorLevel
  )
{
  mLevel    = ErrorLevel;
  mLevelSet = TRUE;
  return TRUE;
}
