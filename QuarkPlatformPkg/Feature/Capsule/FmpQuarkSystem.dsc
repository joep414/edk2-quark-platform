## @file
#  FmpDxe instance for Quark system firmware capsule update.
#
#  Included from the [Components] section of Quark.dsc. FMP_QUARK_SYSTEM is
#  both the FILE_GUID and the ESRT/FMP ImageTypeId of the system firmware.
#  The capsule payload is the complete Quark FD, signed with PKCS7 and
#  wrapped by BaseTools GenerateCapsule, which
#  GenerateCapsule/GenCapsule.py runs as the POSTBUILD step of Quark.dsc.
#
#  Copyright (c) 2018 - 2020, Intel Corporation. All rights reserved.<BR>
#  SPDX-License-Identifier: BSD-2-Clause-Patent
#
##

  FmpDevicePkg/FmpDxe/FmpDxe.inf {
    <Defines>
      #
      # ESRT and FMP GUID for system firmware capsule update
      #
      FILE_GUID = $(FMP_QUARK_SYSTEM)
    <PcdsFixedAtBuild>
      #
      # Unicode name string that is used to populate FMP Image Descriptor for this capsule update module
      #
      gFmpDevicePkgTokenSpaceGuid.PcdFmpDeviceImageIdName|L"Quark System Firmware"

      #
      # ESRT/FMP ImageTypeId. FmpDxe no longer falls back to FILE_GUID and
      # asserts if this is not set. Macros are not expanded in a component
      # PCD value, so FMP_QUARK_SYSTEM is spelled out: keep both equal.
      # GenCapsule.py refuses a build where it differs from FILE_GUID.
      #
      gFmpDevicePkgTokenSpaceGuid.PcdFmpDeviceImageTypeIdGuid|{GUID("62af20c0-7016-424a-9bf8-9ccc86584090")}

      #
      # Lowest supported version that FmpDxe uses until a capsule update has
      # stored one. FmpDeviceLib reports the value built into the image.
      #
      gFmpDevicePkgTokenSpaceGuid.PcdFmpDeviceBuildTimeLowestSupportedVersion|$(SYSTEM_FIRMWARE_LOWEST_SUPPORTED_VERSION)

      #
      # Reset the watchdog on every progress report. Erasing and programming
      # one 4 KB block takes well under this time.
      #
      gFmpDevicePkgTokenSpaceGuid.PcdFmpDeviceProgressWatchdogTimeInSeconds|30

      #
      # Trusted root certificate used to authenticate capsule images. FmpDxe
      # sets PcdTestKeyUsed when this is the EDK II test root.
      #
      !include $(CAPSULE_PKCS7_CERT_INC)

    <LibraryClasses>
      #
      # Generic libraries that are used "as is" by all FMP modules
      #
      FmpPayloadHeaderLib|FmpDevicePkg/Library/FmpPayloadHeaderLibV1/FmpPayloadHeaderLibV1.inf
      FmpAuthenticationLib|SecurityPkg/Library/FmpAuthenticationLibPkcs7/FmpAuthenticationLibPkcs7.inf
      FmpDependencyLib|FmpDevicePkg/Library/FmpDependencyLib/FmpDependencyLib.inf
      FmpDependencyCheckLib|FmpDevicePkg/Library/FmpDependencyCheckLibNull/FmpDependencyCheckLibNull.inf
      FmpDependencyDeviceLib|FmpDevicePkg/Library/FmpDependencyDeviceLibNull/FmpDependencyDeviceLibNull.inf
      #
      # Platform specific capsule policy library
      #
      CapsuleUpdatePolicyLib|FmpDevicePkg/Library/CapsuleUpdatePolicyLibNull/CapsuleUpdatePolicyLibNull.inf
      #
      # Device specific library that checks a capsule and updates the SPI flash
      #
      FmpDeviceLib|QuarkPlatformPkg/Feature/Capsule/Library/FmpDeviceLib/FmpDeviceLib.inf
  }
