# EDK2 Quark Platform

This repository is a hobby project to continue supporting the Intel Quark EDK2 firmware, with optional SeaBIOS CSM (Compatibility Support Module) integration. The project is aimed at adding features like the CSM and keeping it compatible with the latest versions of EDK2. 

---

## Overview

The build process includes:

1. Optional SeaBIOS CSM build  
2. Building EDK2 BaseTools  
3. Building the Quark EDK2 firmware with configurable parameters  

The script sets up the EDK2 workspace automatically and handles all required environment variables.

## Requirements

Ensure the following tools are installed on your system:

- Standard Linux build utilities  
- GCC toolchain  
- EDK2 building requirements 


## Building

Ensure that you follow the proper preperations for setting up the submodules. 
 
`git submodule update --init --recursive`  

The build script accepts several arguments to control the firmware build.

### Basic build (RELEASE, no CSM, RAM_SIZE=1) 

`./build.sh`

### Select build type

`./build.sh --build-type DEBUG`

### Enable SeaBIOS CSM

`./build.sh --csm`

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

## Output

After a successful build, firmware artifacts appear under:

`Build/Quark/<BUILD_TYPE>_GCC/`

## Flashing

If this is being flashed onto an Intel Galileo board, you will need to use the SPI chip header located near the top right corner of the board and a seperate hardware flashing device like a CH341A. Use the `QUARK.fd` file for flashing, do not use the .cap file.

## Updating
If you are updating a current system that has already been flashed with this firmware you can use the `CapsuleApp.efi` tool, which is found under the `IA32` folder and the `QUARKFIRMWAREUPDATECAPSULEFMPPKCS7.Cap` found in the `FV` folder of the built firmware. Put these files on a USB disk and from the UEFI shell run `CapsuleApp.efi QUARKFIRMWAREUPDATECAPSULEFMPPKCS7.Cap` from the disk and it should go through the updating process.