/** @file
  Shared names for the generated Ethernet MAC address.

  Galileo boards have no MAC EEPROM, and a capsule update rewrites VPD with
  the build default. DXE keeps the Ethernet controller 0 address in a
  non-volatile variable: a copy of the VPD address when VPD holds one, else
  a random, locally administered unicast address generated on the first
  boot. When VPD holds no address, PEI programs the variable's address into
  the controller every boot, so the OS sees the same address across reboots
  and firmware updates.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef QUARK_ETHERNET_MAC_H_
#define QUARK_ETHERNET_MAC_H_

#define QUARK_ETHERNET_MAC_GUID \
  { 0xbde3f463, 0x02b1, 0x4f5f, { 0x9b, 0xa6, 0x09, 0x48, 0xc4, 0x4a, 0x56, 0x76 } }

///
/// Non-volatile, boot-services only. UINT8[6]: MAC address of Ethernet
/// controller 0.
///
#define QUARK_ETHERNET_MAC0_NAME  L"EthernetMac0"

extern EFI_GUID  gQuarkEthernetMacGuid;

#endif
