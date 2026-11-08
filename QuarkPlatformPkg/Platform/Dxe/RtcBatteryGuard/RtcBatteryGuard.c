/** @file
  RTC battery-loss guard.

  CMOS RAM sits in the RTC power well, so it is reset by RTCRST_N together with
  the clock. A signature written there therefore survives exactly as long as the
  battery does. If it is missing at boot, the RTC lost power and its time cannot
  be trusted.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Guid/EventGroup.h>
#include <Guid/RtcBatteryGuard.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>

//
// CMOS bytes 0x60..0x64. Indexes 0x0E..0x32 are used by the CSM; the standard
// RTC registers are 0x00..0x0D. Verify 0x60+ is free before changing this.
//
#define CMOS_INDEX_PORT   0x70
#define CMOS_DATA_PORT    0x71
#define CMOS_GUARD_BASE   0x60
#define CMOS_GUARD_LEN    4
#define CMOS_GUARD_CSUM   (CMOS_GUARD_BASE + CMOS_GUARD_LEN)

STATIC CONST UINT8  mMagic[CMOS_GUARD_LEN] = { 'R', 'T', 'C', 'G' };

//
// Write the last-good time at most this often (flash wear).
//
#define LAST_GOOD_MIN_ADVANCE_SECONDS  3600

#define BUILD_YEAR_FLOOR  2026

STATIC EFI_EVENT  mReadyToBootEvent;
STATIC BOOLEAN    mTrusted;

STATIC
UINT8
CmosRead (
  IN UINT8  Index
  )
{
  IoWrite8 (CMOS_INDEX_PORT, Index);
  return IoRead8 (CMOS_DATA_PORT);
}

STATIC
VOID
CmosWrite (
  IN UINT8  Index,
  IN UINT8  Value
  )
{
  IoWrite8 (CMOS_INDEX_PORT, Index);
  IoWrite8 (CMOS_DATA_PORT, Value);
}

STATIC
UINT8
GuardChecksum (
  VOID
  )
{
  UINTN  I;
  UINT8  Sum;

  Sum = 0xA5;
  for (I = 0; I < CMOS_GUARD_LEN; I++) {
    Sum = (UINT8)(Sum + CmosRead ((UINT8)(CMOS_GUARD_BASE + I)));
  }

  return (UINT8)~Sum;
}

STATIC
BOOLEAN
GuardIsPresent (
  VOID
  )
{
  UINTN  I;

  for (I = 0; I < CMOS_GUARD_LEN; I++) {
    if (CmosRead ((UINT8)(CMOS_GUARD_BASE + I)) != mMagic[I]) {
      return FALSE;
    }
  }

  return CmosRead (CMOS_GUARD_CSUM) == GuardChecksum ();
}

STATIC
VOID
GuardWrite (
  VOID
  )
{
  UINTN  I;

  for (I = 0; I < CMOS_GUARD_LEN; I++) {
    CmosWrite ((UINT8)(CMOS_GUARD_BASE + I), mMagic[I]);
  }

  CmosWrite (CMOS_GUARD_CSUM, GuardChecksum ());
}

/** Compare two EFI_TIME values by calendar fields only. */
STATIC
INTN
TimeCompare (
  IN CONST EFI_TIME  *A,
  IN CONST EFI_TIME  *B
  )
{
  UINT64  Ka;
  UINT64  Kb;

  Ka = ((((((UINT64)A->Year * 16 + A->Month) * 32 + A->Day) * 32 + A->Hour) * 64 + A->Minute) * 64) + A->Second;
  Kb = ((((((UINT64)B->Year * 16 + B->Month) * 32 + B->Day) * 32 + B->Hour) * 64 + B->Minute) * 64) + B->Second;
  return (Ka > Kb) ? 1 : ((Ka < Kb) ? -1 : 0);
}

/** Seconds from Old to New, saturating at 0 if New is not later. Day-level approximation is fine for rate limiting. */
STATIC
UINT64
ApproxSecondsAfter (
  IN CONST EFI_TIME  *Old,
  IN CONST EFI_TIME  *New
  )
{
  UINT64  O;
  UINT64  N;

  if (TimeCompare (New, Old) <= 0) {
    return 0;
  }

  O = (((UINT64)Old->Year * 372 + (UINT64)(Old->Month - 1) * 31 + Old->Day) * 86400) + Old->Hour * 3600 + Old->Minute * 60 + Old->Second;
  N = (((UINT64)New->Year * 372 + (UINT64)(New->Month - 1) * 31 + New->Day) * 86400) + New->Hour * 3600 + New->Minute * 60 + New->Second;
  return (N > O) ? (N - O) : 0;
}

/** Firmware build date as a floor for the clock (parses __DATE__ "Mmm dd yyyy"). */
STATIC
VOID
BuildTimeFloor (
  OUT EFI_TIME  *Floor
  )
{
  STATIC CONST CHAR8  Months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
  CONST CHAR8         *D;
  UINTN               M;

  ZeroMem (Floor, sizeof (*Floor));
  D = __DATE__;
  Floor->Month = 1;
  for (M = 0; M < 12; M++) {
    if (CompareMem (D, &Months[M * 3], 3) == 0) {
      Floor->Month = (UINT8)(M + 1);
      break;
    }
  }

  Floor->Day  = (UINT8)(((D[4] == ' ') ? 0 : (D[4] - '0')) * 10 + (D[5] - '0'));
  Floor->Year = (UINT16)((D[7] - '0') * 1000 + (D[8] - '0') * 100 + (D[9] - '0') * 10 + (D[10] - '0'));
  if ((Floor->Year < BUILD_YEAR_FLOOR) || (Floor->Day == 0)) {
    Floor->Year = BUILD_YEAR_FLOOR;
    Floor->Month = 1;
    Floor->Day = 1;
  }
}

STATIC
VOID
PublishTrusted (
  VOID
  )
{
  UINT8  Value;

  Value = mTrusted ? 1 : 0;
  gRT->SetVariable (
         QUARK_RTC_TRUSTED_NAME,
         &gQuarkRtcGuardGuid,
         EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
         sizeof (Value),
         &Value
         );
}

STATIC
VOID
EFIAPI
OnReadyToBoot (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EFI_TIME    Now;
  EFI_TIME    LastGood;
  UINTN       Size;
  EFI_STATUS  Status;

  gBS->CloseEvent (Event);

  if (!mTrusted || EFI_ERROR (gRT->GetTime (&Now, NULL))) {
    return;
  }

  Size = sizeof (LastGood);
  Status = gRT->GetVariable (QUARK_RTC_LAST_GOOD_NAME, &gQuarkRtcGuardGuid, NULL, &Size, &LastGood);
  if (!EFI_ERROR (Status) && (ApproxSecondsAfter (&LastGood, &Now) < LAST_GOOD_MIN_ADVANCE_SECONDS)) {
    return;
  }

  Now.TimeZone = EFI_UNSPECIFIED_TIMEZONE;
  Now.Daylight = 0;
  gRT->SetVariable (
         QUARK_RTC_LAST_GOOD_NAME,
         &gQuarkRtcGuardGuid,
         EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS,
         sizeof (Now),
         &Now
         );
}

EFI_STATUS
EFIAPI
RtcBatteryGuardEntryPoint (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_TIME    Now;
  EFI_TIME    Floor;
  EFI_TIME    LastGood;
  UINTN       Size;
  UINT8       Flag;
  BOOLEAN     BatteryLost;
  BOOLEAN     HaveLastGood;
  BOOLEAN     NeedsSync;
  EFI_STATUS  Status;

  BatteryLost = !GuardIsPresent ();

  Size = sizeof (LastGood);
  HaveLastGood = !EFI_ERROR (gRT->GetVariable (QUARK_RTC_LAST_GOOD_NAME, &gQuarkRtcGuardGuid, NULL, &Size, &LastGood));

  Size = sizeof (Flag);
  NeedsSync = !EFI_ERROR (gRT->GetVariable (QUARK_RTC_NEEDS_SYNC_NAME, &gQuarkRtcGuardGuid, NULL, &Size, &Flag));

  BuildTimeFloor (&Floor);
  if (HaveLastGood && (TimeCompare (&LastGood, &Floor) > 0)) {
    CopyMem (&Floor, &LastGood, sizeof (Floor));
  }

  if (BatteryLost) {
    DEBUG ((DEBUG_ERROR, "RtcBatteryGuard: RTC power loss detected (no CMOS signature); time untrusted\n"));
    Flag = 1;
    NeedsSync = TRUE;
    gRT->SetVariable (
           QUARK_RTC_NEEDS_SYNC_NAME,
           &gQuarkRtcGuardGuid,
           EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS,
           sizeof (Flag),
           &Flag
           );
    GuardWrite ();
  }

  //
  // Never let the clock sit before the last known good time / build time.
  //
  Status = gRT->GetTime (&Now, NULL);
  if (EFI_ERROR (Status) || (TimeCompare (&Now, &Floor) < 0)) {
    DEBUG ((DEBUG_ERROR, "RtcBatteryGuard: RTC time %r or behind floor; clamping to %04d-%02d-%02d\n",
      Status, (UINTN)Floor.Year, (UINTN)Floor.Month, (UINTN)Floor.Day));
    Floor.Hour = 0;
    Floor.Minute = 0;
    Floor.Second = 0;
    Floor.Nanosecond = 0;
    Floor.TimeZone = EFI_UNSPECIFIED_TIMEZONE;
    Floor.Daylight = 0;
    gRT->SetTime (&Floor);
    NeedsSync = TRUE;
  }

  mTrusted = (BOOLEAN)(!BatteryLost && !NeedsSync);
  PublishTrusted ();
  DEBUG ((DEBUG_INFO, "RtcBatteryGuard: RTC time %a\n", mTrusted ? "trusted" : "NOT trusted"));

  return gBS->CreateEventEx (
                EVT_NOTIFY_SIGNAL,
                TPL_CALLBACK,
                OnReadyToBoot,
                NULL,
                &gEfiEventReadyToBootGuid,
                &mReadyToBootEvent
                );
}
