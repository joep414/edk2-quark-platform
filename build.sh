#!/usr/bin/env bash
set -e

# --- Default values ---
CSM_ENABLED=TRUE
BUILD_TYPE="RELEASE"
RAM_SIZE=1
EXTRA_DEFINES=()

# --- Parse arguments ---
while [[ $# -gt 0 ]]; do
    case "$1" in
        -b|--build-type)
            BUILD_TYPE="$2"
            shift 2
            ;;
        --no-csm)
            CSM_ENABLED=FALSE
            shift
            ;;
        -r|--ram-size)
            RAM_SIZE="$2"
            shift 2
            ;;
        -D|--define)
            EXTRA_DEFINES+=(-D "$2")
            shift 2
            ;;
        *)
            echo "Unknown option: $1"
            exit 1
            ;;
    esac
done

echo "Build configuration:"
echo "    CSM Enabled: $CSM_ENABLED"
echo "    Build Type : $BUILD_TYPE"
echo "    RAM Size   : $RAM_SIZE"
echo ""

# --- Optional CSM build ---
if [[ "$CSM_ENABLED" == "TRUE" ]]; then
    echo "Building SeaBIOS CSM binary"

    cp --update=none -- ".config" "./seabios/.config"

    make -C seabios
    mv seabios/out/Csm16.bin QuarkPlatformPkg/Csm/Csm16/
fi

# --- Build BaseTools ---
make -C edk2/BaseTools

# --- EDK2 environment ---
export WORKSPACE=$PWD
export PACKAGES_PATH=$WORKSPACE/edk2:$WORKSPACE/
source edk2/edksetup.sh

# --- EDK2 build ---
# With CAPSULE_ENABLE (the default), the build ends by writing the signed
# update capsule to Build/Quark/<TARGET>_GCC/Capsules/.
echo "Building Quark EDK2"
build -a IA32 -t GCC -p QuarkPlatformPkg/Quark.dsc \
      -b "$BUILD_TYPE" -Y COMPILE_INFO \
      -D CSM_ENABLE="$CSM_ENABLED" \
      -D RAM_SIZE="$RAM_SIZE" \
      "${EXTRA_DEFINES[@]}"
