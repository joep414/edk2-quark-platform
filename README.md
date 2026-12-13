# EDK2 Quark Platform

This repository is a hobby project to continue supporting the Intel Quark EDK2 firmware, with optional SeaBIOS CSM (Compatibility Support Module) integration. The project is aimed at adding features like the CSM and keeping it compatible with the latest versions of EDK2. 

---

## Overview

The build process includes:

1. SeaBIOS CSM build (on by default, `--no-csm` to skip)  
2. Building EDK2 BaseTools  
3. Building the Quark EDK2 firmware with configurable parameters  

The script sets up the EDK2 workspace automatically and handles all required environment variables.

## Requirements

Ensure the following tools are installed on your system:

- Standard Linux build utilities  
- GCC toolchain  
- EDK2 building requirements 
- Python 3 and `openssl`, to sign the firmware update capsule


## Building

Ensure that you follow the proper preperations for setting up the submodules. 
 
`git submodule update --init --recursive`  

The build script accepts several arguments to control the firmware build.

### Basic build (RELEASE, CSM enabled, RAM_SIZE=1) 

`./build.sh`

### Select build type

`./build.sh --build-type DEBUG`

### Disable the SeaBIOS CSM

The CSM is built in by default. To build without it:

`./build.sh --no-csm`

### Set RAM size

The `--ram-size` argument accepts a numeric value that maps to a specific memory size used by the firmware build.  
Typical values for Galileo based boards, values modify the ram chip density confirguraiton of the memory controller:

| RAM_SIZE Value | Actual Memory Size |
|----------------|--------------------|
| 0 | 128 MB |
| 1 | 256 MB |
| 2 | 512 MB |
| 3 | 1 GB |

`./build.sh --ram-size 2`

### Pass build defines

`-D NAME=VALUE` passes a define to the EDK2 build. It can be repeated. For example, to build for the Galileo Gen 1 board (the default is Gen 2) without recovery:

`./build.sh -D GALILEO=GEN1 -D RECOVERY_ENABLE=FALSE`

See `QuarkPlatformPkg/Readme.md` for the available defines, and [Signing keys](#signing-keys) for the capsule signing defines.

## Setup pages

Press `ESC` or `F2` during boot to enter Setup. The firmware adds these pages:

### Memory Settings

Shows the active memory configuration and lets you pick CAS latency (CL-tRCD-tRP), tRAS, tWTR, tRRD and tFAW from lists of realistic values. DRAM speed follows the build default. Changes apply after a reboot, when the memory controller retrains. The firmware validates the values before the MRC uses them. `Load build defaults` restores the values the firmware was built with.

### CSM Settings

Only present in builds with the CSM.

- **CSM Support** (default `Enabled`): `Disabled` does not load the CSM at all, so only UEFI boot and UEFI option ROM drivers are available. A video card without a UEFI GOP driver then shows no picture.
- **Boot option filter** (default `UEFI and Legacy`): `UEFI only` hides legacy (BIOS) boot options.
- **Video OpROM policy** (default `UEFI`): with `UEFI`, the video card's UEFI GOP driver is used. The card's VBIOS is used instead if its ROM has no UEFI driver or the driver fails to start. With `Legacy`, the UEFI driver is not loaded and the VBIOS is used. If the card's ROM has no VBIOS, or the VBIOS fails to set up a display, the UEFI driver is used instead, so the card still shows a picture. Pick `Legacy` for a card whose GOP starts but shows no picture.

## Boot screen

- The boot logo is the picture of the board the firmware was built for (`GALILEO=GEN1` or `GEN2`). It is also published in the ACPI BGRT table, so an OS can keep it on screen while it starts.
- The line `ESC/F2: Setup    F7: Boot Menu    ENTER: Boot` is shown below the logo, and on a serial console.
- The UEFI Shell stays behind the boot devices in the boot order. A boot device found later, for example a newly inserted USB disk, is placed in front of the Shell. A boot order set in Boot Maintenance is kept as long as no new boot device appears.
- Picking an entry in the Boot Manager boots it directly. The firmware no longer resets first when the memory map grew since the last boot, which used to drop the picked entry.

## Display

- POST, the logo, the Shell and OS handoff run at the display's native resolution, read from its EDID. Without a usable EDID, or when no mode fits the native resolution, the boot video falls back to 800 x 600.
- The text console stays 80 x 25 and is centred, so serial consoles keep the same size.
- Setup and the boot menu use 800 x 600, which the monitor scales to full screen.

## Ethernet MAC address

Galileo boards have no EEPROM for the Ethernet MAC address. If the build sets no address (`PcdIohEthernetMac0`), the firmware generates a random, locally administered address on the first boot and keeps it in an NVRAM variable (`EthernetMac0`). If the build sets one, the firmware keeps a copy of it in the same variable. The address is programmed into the controller on every boot, so it stays the same across reboots and firmware updates. Erasing the NVRAM, for example by flashing `QUARK.fd` with a SPI programmer, generates a new address.

## SMBIOS

The firmware publishes SMBIOS tables for the Galileo boards: BIOS (with the firmware version and release date), system, baseboard, enclosure, processor, cache, ports, slots, memory, boot status and onboard devices. Unknown values are left empty instead of being filled with placeholder text. The system UUID is derived from the Ethernet MAC address, so each board has its own.

## Output

After a successful build, firmware artifacts appear under:

`Build/Quark/<BUILD_TYPE>_GCC/`

- `FV/QUARK.fd`: the full flash image.
- `Capsules/`: the signed update capsule, `QUARKREC.CAP`, `CapsuleApp.efi` and `ForceRecovery.efi`. See [Updating](#updating).

## Flashing

If this is being flashed onto an Intel Galileo board, you will need to use the SPI chip header located near the top right corner of the board and a seperate hardware flashing device like a CH341A. Use the `QUARK.fd` file for flashing, do not use the .cap file.

## Updating

Firmware updates use UEFI capsules through the EDK II `FmpDevicePkg`. The system firmware is reported in the ESRT as "Quark System Firmware" with ImageTypeId `62af20c0-7016-424a-9bf8-9ccc86584090`.

Each build writes a signed capsule, a copy of it named `QUARKREC.CAP` for recovery, and the `CapsuleApp.efi` and `ForceRecovery.efi` tools to:

`Build/Quark/<BUILD_TYPE>_GCC/Capsules/`

The capsule is named after its version and the commit it was built from, for example `QuarkSystemFirmware.1.0.0.0-0123456789ab.cap`.

To update a board that already runs this firmware:

1. Copy `CapsuleApp.efi` and the `.cap` file to a USB disk.
2. Boot to the UEFI shell and run `CapsuleApp.efi QuarkSystemFirmware.1.0.0.0-0123456789ab.cap` from the disk.
3. The board resets and writes the new firmware during the next boot, then resets again.

The update writes every firmware region of the flash. It does not write the NVRAM region, so setup settings, boot options and the generated Ethernet MAC address are kept.

The update only writes the 4 KB flash blocks that differ from the new image, and reads back every block it writes.

Do not remove power while the update writes the flash. If power is lost while the main firmware is written, the board can be restored with recovery (see below). The Quark SoC has no backup boot block, so if power is lost while the boot block itself is written, the board can only be restored by flashing `QUARK.fd` with a SPI programmer.

The update checks the capsule's signature and version before writing anything. A capsule is refused if it is not a Quark firmware image, or if its version is below the lowest supported version of the running firmware. A capsule with the same or an older version than the running firmware is accepted, so a test board can be reflashed with any build of the same version.

### Firmware version

The version is part of the source, in `QuarkPlatformPkg/Quark.dsc`:

```
DEFINE SYSTEM_FIRMWARE_VERSION                  = 0x01000000
DEFINE SYSTEM_FIRMWARE_VERSION_STRING           = 1.0.0.0
DEFINE SYSTEM_FIRMWARE_RELEASE_DATE             = 12/11/2026
DEFINE SYSTEM_FIRMWARE_LOWEST_SUPPORTED_VERSION = 0x00000000
```

The version is `MAJOR.MINOR.PATCH.BUILD`, one byte each (`1.2.3.4` is `0x01020304`). It appears in the ESRT, the SMBIOS BIOS version, and the setup front page (`v1.0.0.0-0123456789ab`). The capsule build fails if `SYSTEM_FIRMWARE_VERSION_STRING` does not match `SYSTEM_FIRMWARE_VERSION`.

To release, bump the version and release date in one commit, then tag that commit `vMAJOR.MINOR.PATCH`. Give every released capsule a new version, so the ESRT shows which release a board runs.

The capsule name also records the git commit it was built from, with `-dirty` if the tree had uncommitted changes: `QuarkSystemFirmware.1.0.0.0-0123456789ab.cap`. The same commit follows the version in SMBIOS and on the setup front page. The build records it before compiling, in `QuarkPlatformPkg/Include/Generated/FirmwareCommit.h`. To set it by hand, pass `-D SYSTEM_FIRMWARE_COMMIT=<text>`.

To block rollback to older releases, raise `SYSTEM_FIRMWARE_LOWEST_SUPPORTED_VERSION`. The board then refuses any capsule with a lower version.

### Signing keys

By default capsules are signed with the public EDK II test certificate, and the firmware trusts that certificate. Anyone can sign a capsule with it. The build prints a warning, and the board prints `**  WARNING: Test Key is used.  **` at every boot.

For your own keys, pass the trusted root (as a `PcdFmpDevicePkcs7CertBufferXdr` `.inc` file made by `BaseTools/Scripts/BinToPcd.py`) and the PEM signing certificates:

```
./build.sh -D CAPSULE_PKCS7_CERT_INC=<path>/MyRoot.cer.gFmpDevicePkgTokenSpaceGuid.PcdFmpDevicePkcs7CertBufferXdr.inc \
           -D CAPSULE_SIGNER_PRIVATE_CERT=<path>/MySigner.pem \
           -D CAPSULE_OTHER_PUBLIC_CERT=<path>/MySub.pub.pem \
           -D CAPSULE_TRUSTED_PUBLIC_CERT=<path>/MyRoot.pub.pem
```

The build stops if the trusted root is changed but the signing certificates are not.

Boards running firmware built with the test certificate accept only test-signed capsules. To move a board to your own keys, make one transition build: set `CAPSULE_PKCS7_CERT_INC` to your trusted root, and set the three signing certificates to the test files in `edk2/BaseTools/Source/Python/Pkcs7Sign/` (`TestCert.pem`, `TestSub.pub.pem`, `TestRoot.pub.pem`). Update the board with that capsule, then sign with your own keys from then on.

### Updating from older builds

Builds made before the move to `FmpDevicePkg` used `SignedCapsulePkg`, which EDK II has removed. Their update capsule had a different format. To move such a board to this firmware, flash `QUARK.fd` with a SPI programmer once.

## Recovery

Recovery restores the firmware from a USB disk when the main firmware in flash is damaged, or when the board does not boot far enough to run `CapsuleApp.efi`. It uses the same signed capsule as a normal update. The recovery code lives in the boot block (`FVRECOVERY`), which an update only rewrites when it changed.

### Prepare the USB disk

1. Format a USB disk as FAT (FAT12, FAT16 or FAT32). An MBR or GPT partition table, or none, works.
2. Copy `QUARKREC.CAP` from `Build/Quark/<BUILD_TYPE>_GCC/Capsules/` to the root of the disk. Any build's capsule can be used: copy it and name it `QUARKREC.CAP`. The name must be exactly this 8.3 name, because recovery does not read long file names.
3. Plug the disk into the board's USB host port, directly or through a USB hub, before the board starts. Recovery reads USB 2.0 high-speed disks through the EHCI controller and scans the ports once per boot, so a disk plugged in later is found after the next reset.

### Start recovery

The board enters recovery in any of these cases:

- The main firmware volume header in flash is not valid, for example after an update was interrupted. Recovery starts by itself.
- `ForceRecovery.efi` was run from the UEFI shell. The next boot is a recovery boot.
- The shield RESET button is held while the board starts. Hold it, press REBOOT or apply power, and release RESET once the board resets itself. This works on Galileo Gen 1 and Gen 2.

### What happens

1. The boot block reads `QUARKREC.CAP` from the USB disk.
2. It checks that the capsule is a system firmware capsule for this platform and verifies its PKCS7 signature with the same certificates as a normal update. A capsule that fails a check is not used. Its version is not checked, so any signed build can be recovered.
3. The board boots the firmware inside the capsule from memory instead of the damaged firmware in flash.
4. That firmware writes the capsule to flash, as a normal update does, and resets. The board then boots the new firmware. Setup settings, boot options and the Ethernet MAC address are kept unless the NVRAM itself was damaged.

The recovery boot shows no progress on the display before the update starts. A DEBUG build reports each step on the serial console.

If no valid `QUARKREC.CAP` is found, the board waits 10 seconds and resets. When the main firmware is damaged, it enters recovery again after the reset, so the disk can be plugged in while the board waits. After `ForceRecovery.efi` or the RESET button, the board boots normally after the reset.

If the update fails during the recovery boot, the board stays in the firmware that was loaded from the capsule and shows a message. Update the board again with `CapsuleApp.efi`, or flash `QUARK.fd` with a SPI programmer.

### Limitations

- The boot block must be intact. Recovery cannot repair a damaged boot block; use a SPI programmer.
- During the recovery boot, the firmware from the capsule runs with settings prepared by the boot block of the firmware in flash. The two builds must use the same set of dynamic PCDs, which is the case for builds of this repository unless PCDs were added or removed. After recovery has written the new firmware, both parts match again.
- Recovery reads USB disks only, not SD cards.
- Recovery is built by default. Add `-D RECOVERY_ENABLE=FALSE` to the build command to leave it out. It requires capsule support (`CAPSULE_ENABLE`).
