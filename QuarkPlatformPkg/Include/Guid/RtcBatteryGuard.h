/** @file
  Shared names for the RTC battery guard.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef QUARK_RTC_BATTERY_GUARD_H_
#define QUARK_RTC_BATTERY_GUARD_H_

#define QUARK_RTC_GUARD_GUID \
  { 0x3b1e6a7c, 0x6d5f, 0x4a0e, { 0x9f, 0x24, 0xc8, 0x0b, 0x57, 0xd1, 0x6e, 0x92 } }

///
/// Volatile UINT8 (BS|RT), recreated each boot: 1 = RTC time may be trusted for
/// security decisions (certificate expiry, rollback checks), 0 = it may not.
///
#define QUARK_RTC_TRUSTED_NAME        L"RtcTimeTrusted"

///
/// Non-volatile, boot-services only (OS cannot write it): EFI_TIME of the last
/// time the clock was known good.
///
#define QUARK_RTC_LAST_GOOD_NAME      L"RtcLastGoodTime"

///
/// Non-volatile, boot-services only UINT8. Set when RTC power loss (RTCRST_N)
/// is detected; stays set until a provisioning/setup action deletes it after
/// the time has been re-established from a trusted source.
///
#define QUARK_RTC_NEEDS_SYNC_NAME     L"RtcNeedsSync"

#endif
