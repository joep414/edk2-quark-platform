## @file
# Generate the Quark system firmware update capsule.
#
# Runs as the POSTBUILD step of Quark.dsc when CAPSULE_ENABLE is TRUE. The
# build passes its own command line options to this script.
#
# The capsule ImageTypeId, firmware version and lowest supported version are
# read from the AutoGen.h files of the FmpDxe module and the Quark
# FmpDeviceLib that were just built, so the capsule always matches what the
# new image reports in the ESRT. The capsule file name is the version
# followed by the git commit built into the image, which the PREBUILD step
# (QuarkPlatformPkg/Tools/GenFirmwareCommit.py) records:
# QuarkSystemFirmware.<version>[-<commit>[-dirty]].cap
#
# The payload is the complete flash image (FV/QUARK.fd). It is signed with
# PKCS7 and wrapped in an FMP capsule by BaseTools GenerateCapsule, which
# needs openssl in PATH.
#
# Signing certificates are the EDK II test certificates unless these build
# defines name others (PEM files):
#   CAPSULE_SIGNER_PRIVATE_CERT  - signer certificate and private key
#   CAPSULE_OTHER_PUBLIC_CERT    - intermediate certificate
#   CAPSULE_TRUSTED_PUBLIC_CERT  - trusted root certificate
# When CAPSULE_PKCS7_CERT_INC is set, the signing certificates must be set
# as well, so a capsule is never signed with a key the image does not trust.
#
# Copyright (c) 2019, Intel Corporation. All rights reserved.<BR>
# SPDX-License-Identifier: BSD-2-Clause-Patent
##

import argparse
import glob
import os
import re
import shutil
import subprocess
import sys

PROG = 'GenCapsule'

SIGNING_DEFINES = (
    'CAPSULE_SIGNER_PRIVATE_CERT',
    'CAPSULE_OTHER_PUBLIC_CERT',
    'CAPSULE_TRUSTED_PUBLIC_CERT',
)

TEST_CERTS = {
    'CAPSULE_SIGNER_PRIVATE_CERT': 'TestCert.pem',
    'CAPSULE_OTHER_PUBLIC_CERT':   'TestSub.pub.pem',
    'CAPSULE_TRUSTED_PUBLIC_CERT': 'TestRoot.pub.pem',
}


def Log(Message):
    sys.stdout.write('%s: %s\n' % (PROG, Message))
    sys.stdout.flush()


def Error(Message):
    sys.stderr.write('%s: ERROR: %s\n' % (PROG, Message))
    sys.exit(1)


def ParseDefines(DefineArgs):
    Defines = {}
    for Group in DefineArgs or []:
        for Item in Group:
            Name, _, Value = Item.partition('=')
            Defines[Name.strip()] = Value.strip()
    return Defines


def FindInPackagesPath(Workspace, Relative):
    Paths = [Workspace] + [
        P for P in os.environ.get('PACKAGES_PATH', '').split(os.pathsep) if P
    ]
    for Path in Paths:
        Candidate = os.path.join(Path, Relative)
        if os.path.exists(Candidate):
            return Candidate
    return None


def ReadAutoGenValue(AutoGen, Pattern, What):
    Match = re.search(Pattern, AutoGen, re.MULTILINE)
    if Match is None:
        Error('%s not found in AutoGen.h' % What)
    return Match.group(1)


def GuidFromAutoGen(Text):
    #
    # {0x62af20c0, 0x7016, 0x424a, {0x9b, 0xf8, 0x9c, ...}}
    #
    Values = [int(V, 16) for V in re.findall(r'0x[0-9a-fA-F]+', Text)]
    if len(Values) != 11:
        Error('cannot parse GUID %s' % Text)
    return '%08x-%04x-%04x-%02x%02x-%s' % (
        Values[0], Values[1], Values[2], Values[3], Values[4],
        ''.join('%02x' % V for V in Values[5:]))


def GuidFromBytes(Text):
    #
    # {0xC0, 0x20, 0xAF, 0x62, ...}: the 16 bytes of an EFI_GUID in memory
    # order, as AutoGen.c stores a VOID* PCD.
    #
    Bytes = [int(V, 16) for V in re.findall(r'0x[0-9a-fA-F]+', Text)]
    if len(Bytes) != 16:
        Error('cannot parse GUID bytes %s' % Text)
    return '%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%s' % (
        Bytes[3], Bytes[2], Bytes[1], Bytes[0], Bytes[5], Bytes[4],
        Bytes[7], Bytes[6], Bytes[8], Bytes[9],
        ''.join('%02x' % V for V in Bytes[10:]))


def ReadFirmwareCommit(Workspace):
    #
    # FIRMWARE_COMMIT from the header written by the PREBUILD step, or None
    # if the header is missing.
    #
    Header = FindInPackagesPath(
        Workspace, os.path.join('QuarkPlatformPkg', 'Include', 'Generated', 'FirmwareCommit.h'))
    if Header is None:
        return None
    with open(Header) as File:
        Match = re.search(r'#define\s+FIRMWARE_COMMIT\s+"([^"]*)"', File.read())
    return Match.group(1) if Match else None


def Main():
    Parser = argparse.ArgumentParser(prog=PROG, conflict_handler='resolve')
    Parser.add_argument('-a', '--arch', dest='Arch', action='append', required=True)
    Parser.add_argument('-t', '--tagname', dest='ToolChain', required=True)
    Parser.add_argument('-p', '--platform', dest='PlatformFile', required=True)
    Parser.add_argument('-b', '--buildtarget', dest='BuildTarget', required=True)
    Parser.add_argument('--conf', dest='ConfDirectory')
    Parser.add_argument('-D', '--define', dest='Define', nargs='*', action='append')
    Args, _ = Parser.parse_known_args()

    Workspace = os.environ.get('WORKSPACE')
    if not Workspace:
        Error('WORKSPACE environment variable not set')

    BaseTools = FindInPackagesPath(Workspace, 'BaseTools')
    if BaseTools is None:
        Error('BaseTools not found in WORKSPACE or PACKAGES_PATH')

    Defines = ParseDefines(Args.Define)

    #
    # Build output directory, from OUTPUT_DIRECTORY in the DSC.
    #
    Dsc = FindInPackagesPath(Workspace, Args.PlatformFile)
    if Dsc is None:
        Error('platform file %s not found' % Args.PlatformFile)
    OutputDirectory = None
    with open(Dsc) as File:
        for Line in File:
            Match = re.match(r'\s*OUTPUT_DIRECTORY\s*=\s*(\S+)', Line)
            if Match:
                OutputDirectory = Match.group(1)
                break
    if OutputDirectory is None:
        Error('OUTPUT_DIRECTORY not found in %s' % Dsc)
    BuildOutput = os.path.join(
        Workspace, OutputDirectory,
        '%s_%s' % (Args.BuildTarget, Args.ToolChain))
    Arch = Args.Arch[0]

    #
    # Capsule identity and versions, as built into the image: the
    # ImageTypeId is PcdFmpDeviceImageTypeIdGuid of FmpDxe, the versions are
    # PCDs of the Quark FmpDeviceLib.
    #
    def ReadAutoGen(Pattern, Name='AutoGen.h'):
        #
        # A module built with another FILE_GUID by an earlier build leaves
        # its output directory behind: use the one this build wrote last.
        #
        Files = glob.glob(os.path.join(BuildOutput, Arch, Pattern, 'DEBUG', 'AutoGen.h'))
        if not Files:
            Error('no AutoGen.h found for %s' % Pattern)
        Newest = max(Files, key=os.path.getmtime)
        if len(Files) > 1:
            Log('WARNING: %d build directories for %s, using %s' % (
                len(Files), Pattern, os.path.relpath(os.path.dirname(Newest), BuildOutput)))
        with open(os.path.join(os.path.dirname(Newest), Name)) as File:
            return File.read()

    FmpDxePattern = os.path.join('FmpDevicePkg', 'FmpDxe', '*')
    FmpDxeAutoGen = ReadAutoGen(FmpDxePattern)
    FmpDxeAutoGenC = ReadAutoGen(FmpDxePattern, 'AutoGen.c')
    LibAutoGen = ReadAutoGen(os.path.join(
        'QuarkPlatformPkg', 'Feature', 'Capsule', 'Library', 'FmpDeviceLib', 'FmpDeviceLib'))

    #
    # FmpDxe reports PcdFmpDeviceImageTypeIdGuid as the ImageTypeId in the
    # FMP descriptor and the ESRT, so the capsule must carry that GUID. It is
    # meant to equal the FILE_GUID of FmpDxe: refuse a build where they
    # differ, as its capsules would never be applied.
    #
    Guid = GuidFromBytes(ReadAutoGenValue(
        FmpDxeAutoGenC,
        r'_gPcd_FixedAtBuild_PcdFmpDeviceImageTypeIdGuid\[16\]\s*=\s*(\{[^}]*\})',
        'PcdFmpDeviceImageTypeIdGuid'))
    FileGuid = GuidFromAutoGen(ReadAutoGenValue(
        FmpDxeAutoGen, r'^#define\s+EFI_CALLER_ID_GUID\s+\\?\s*(\{.*\})', 'EFI_CALLER_ID_GUID'))
    if Guid.lower() != FileGuid.lower():
        Error('FmpDxe ImageTypeId %s differs from its FILE_GUID %s' % (Guid, FileGuid))
    Version = int(ReadAutoGenValue(
        LibAutoGen, r'^#define\s+_PCD_VALUE_PcdSystemFirmwareFmpVersion\s+(0x[0-9a-fA-F]+)',
        'PcdSystemFirmwareFmpVersion'), 16)
    Lsv = int(ReadAutoGenValue(
        LibAutoGen, r'^#define\s+_PCD_VALUE_PcdSystemFirmwareFmpLowestSupportedVersion\s+(0x[0-9a-fA-F]+)',
        'PcdSystemFirmwareFmpLowestSupportedVersion'), 16)

    #
    # Signing certificates.
    #
    Custom = [Name for Name in SIGNING_DEFINES if Name in Defines]
    if Custom and len(Custom) != len(SIGNING_DEFINES):
        Error('set all of %s, or none' % ', '.join(SIGNING_DEFINES))
    if 'CAPSULE_PKCS7_CERT_INC' in Defines and not Custom:
        Error('CAPSULE_PKCS7_CERT_INC is set, so %s must be set too' %
              ', '.join(SIGNING_DEFINES))
    Certs = {}
    for Name in SIGNING_DEFINES:
        if Custom:
            Path = Defines[Name]
            if not os.path.isabs(Path):
                Path = FindInPackagesPath(Workspace, Path) or os.path.join(Workspace, Path)
        else:
            Path = os.path.join(BaseTools, 'Source', 'Python', 'Pkcs7Sign', TEST_CERTS[Name])
        if not os.path.isfile(Path):
            Error('%s not found: %s' % (Name, Path))
        Certs[Name] = Path
    if not Custom:
        Log('WARNING: signing with the EDK II test certificate')

    #
    # Generate the capsule.
    #
    Payload = os.path.join(BuildOutput, 'FV', 'QUARK.fd')
    if not os.path.isfile(Payload):
        Error('payload not found: %s' % Payload)

    VersionString = '%d.%d.%d.%d' % (
        (Version >> 24) & 0xFF, (Version >> 16) & 0xFF,
        (Version >> 8) & 0xFF, Version & 0xFF)

    #
    # SmbiosPlatformDxe builds the SMBIOS and front page version strings
    # from PcdSmbiosBiosVersion: make sure it shows the same version as the
    # ESRT.
    #
    SmbiosAutoGenC = ReadAutoGen(os.path.join(
        'QuarkPlatformPkg', 'Platform', 'Dxe', 'SmbiosPlatformDxe', 'SmbiosPlatformDxe'), 'AutoGen.c')
    Match = re.search(r'_gPcd_FixedAtBuild_PcdSmbiosBiosVersion\[\d+\]\s*=\s*\{([^}]*)\}', SmbiosAutoGenC)
    if Match is None:
        Error('PcdSmbiosBiosVersion not found in the SmbiosPlatformDxe AutoGen.c')
    BiosVersion = bytes(int(V, 0) for V in Match.group(1).split(',') if V.strip()).rstrip(b'\0').decode()
    if BiosVersion != VersionString:
        Error('PcdSmbiosBiosVersion %s does not match version %s: '
              'update SYSTEM_FIRMWARE_VERSION_STRING' % (BiosVersion, VersionString))

    #
    # The commit built into the image, recorded by the PREBUILD step.
    #
    Commit = ReadFirmwareCommit(Workspace)
    if Commit is None:
        Error('FirmwareCommit.h not found: the PREBUILD step did not run')
    if Commit:
        FullVersion = '%s-%s' % (VersionString, Commit)
    else:
        FullVersion = VersionString
        Log('WARNING: not a git checkout, the capsule name has no commit')

    CapsulesPath = os.path.join(BuildOutput, 'Capsules')
    os.makedirs(CapsulesPath, exist_ok=True)
    Capsule = os.path.join(CapsulesPath, 'QuarkSystemFirmware.%s.cap' % FullVersion)

    Command = [
        sys.executable, os.path.join(BaseTools, 'Source', 'Python', 'Capsule', 'GenerateCapsule.py'),
        '--encode',
        '--guid', Guid,
        '--fw-version', '0x%08x' % Version,
        '--lsv', '0x%08x' % Lsv,
        '--capflag', 'PersistAcrossReset',
        '--capflag', 'InitiateReset',
        '--signer-private-cert=%s' % Certs['CAPSULE_SIGNER_PRIVATE_CERT'],
        '--other-public-cert=%s' % Certs['CAPSULE_OTHER_PUBLIC_CERT'],
        '--trusted-public-cert=%s' % Certs['CAPSULE_TRUSTED_PUBLIC_CERT'],
        '-o', Capsule,
        Payload,
    ]
    Log('%s version %s (0x%08x) lowest supported 0x%08x' % (
        Guid, FullVersion, Version, Lsv))
    Environment = dict(os.environ)
    Environment['PYTHONPATH'] = os.pathsep.join(
        [os.path.join(BaseTools, 'Source', 'Python')] +
        [P for P in [os.environ.get('PYTHONPATH')] if P])
    Result = subprocess.run(Command, env=Environment, capture_output=True, text=True)
    if Result.returncode != 0:
        sys.stderr.write(Result.stdout + Result.stderr)
        Error('GenerateCapsule failed')

    #
    # CapsuleApp.efi applies the capsule; ForceRecovery.efi makes the next
    # boot a recovery boot that loads QUARKREC.CAP from a USB disk.
    #
    for Tool in ('CapsuleApp.efi', 'ForceRecovery.efi'):
        ToolPath = os.path.join(BuildOutput, Arch, Tool)
        if os.path.isfile(ToolPath):
            shutil.copy(ToolPath, CapsulesPath)

    Log('created %s' % os.path.relpath(Capsule, Workspace))

    #
    # The recovery module in the boot block looks for this 8.3 name in the
    # root of a FAT USB stick (FatPei does not read long file names).
    #
    RecoveryCapsule = os.path.join(CapsulesPath, 'QUARKREC.CAP')
    shutil.copyfile(Capsule, RecoveryCapsule)
    Log('created %s (recovery copy)' % os.path.relpath(RecoveryCapsule, Workspace))


if __name__ == '__main__':
    Main()
