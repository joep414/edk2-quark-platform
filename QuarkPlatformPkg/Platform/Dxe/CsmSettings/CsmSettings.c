/** @file
  CSM settings HII page.

  Publishes a Device Manager form backed by the CsmSettings variable, and
  creates the variable with build defaults when it is missing or malformed.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>

#include <Guid/CsmSettings.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/HiiLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiDriverEntryPoint.h>
#include <Library/UefiHiiServicesLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/DevicePath.h>
#include <Protocol/HiiConfigAccess.h>

#pragma pack(1)
typedef struct {
  VENDOR_DEVICE_PATH          VendorDevicePath;
  EFI_DEVICE_PATH_PROTOCOL    End;
} CSM_SETTINGS_DEVICE_PATH;
#pragma pack()

STATIC CSM_SETTINGS_DEVICE_PATH  mDevicePath = {
  {
    {
      HARDWARE_DEVICE_PATH,
      HW_VENDOR_DP,
      { (UINT8)sizeof (VENDOR_DEVICE_PATH), (UINT8)(sizeof (VENDOR_DEVICE_PATH) >> 8) }
    },
    EFI_CALLER_ID_GUID
  },
  {
    END_DEVICE_PATH_TYPE,
    END_ENTIRE_DEVICE_PATH_SUBTYPE,
    { (UINT8)sizeof (EFI_DEVICE_PATH_PROTOCOL), (UINT8)(sizeof (EFI_DEVICE_PATH_PROTOCOL) >> 8) }
  }
};

STATIC EFI_HII_CONFIG_ACCESS_PROTOCOL  mConfigAccess;

extern UINT8  CsmSettingsStrings[];
extern UINT8  CsmSettingsVfrBin[];

STATIC
EFI_STATUS
CsmSettingsInitializeVariable (
  VOID
  )
{
  EFI_STATUS          Status;
  UINTN               DataSize;
  QUARK_CSM_SETTINGS  Settings;

  DataSize = sizeof (Settings);
  Status   = gRT->GetVariable (
                    QUARK_CSM_SETTINGS_NAME,
                    &gQuarkCsmSettingsGuid,
                    NULL,
                    &DataSize,
                    &Settings
                    );
  if (!EFI_ERROR (Status) &&
      (DataSize == sizeof (Settings)) &&
      (Settings.CsmSupport <= 1) &&
      (Settings.BootFilter <= QUARK_CSM_BOOT_FILTER_MAX) &&
      (Settings.VideoOpRom <= QUARK_CSM_VIDEO_OPROM_MAX))
  {
    return EFI_SUCCESS;
  }

  //
  // Missing, or written by an older firmware with a different layout: delete
  // it first, so the write below also succeeds when the old variable has
  // different attributes (SetVariable refuses an attribute change).
  //
  gRT->SetVariable (QUARK_CSM_SETTINGS_NAME, &gQuarkCsmSettingsGuid, 0, 0, NULL);

  //
  // The GOP pass/fail record of older firmware is no longer used.
  //
  gRT->SetVariable (L"CsmVideoGopState", &gQuarkCsmSettingsGuid, 0, 0, NULL);

  Settings.CsmSupport = QUARK_CSM_DEFAULT_SUPPORT;
  Settings.BootFilter = QUARK_CSM_DEFAULT_BOOT_FILTER;
  Settings.VideoOpRom = QUARK_CSM_DEFAULT_VIDEO_OPROM;
  return gRT->SetVariable (
                QUARK_CSM_SETTINGS_NAME,
                &gQuarkCsmSettingsGuid,
                EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS,
                sizeof (Settings),
                &Settings
                );
}

STATIC
EFI_STATUS
EFIAPI
CsmSettingsExtractConfig (
  IN CONST EFI_HII_CONFIG_ACCESS_PROTOCOL  *This,
  IN CONST EFI_STRING                      Request,
  OUT EFI_STRING                           *Progress,
  OUT EFI_STRING                           *Results
  )
{
  if (Progress != NULL) {
    *Progress = (EFI_STRING)Request;
  }

  if (Results != NULL) {
    *Results = NULL;
  }

  return EFI_UNSUPPORTED;
}

STATIC
EFI_STATUS
EFIAPI
CsmSettingsRouteConfig (
  IN CONST EFI_HII_CONFIG_ACCESS_PROTOCOL  *This,
  IN CONST EFI_STRING                      Configuration,
  OUT EFI_STRING                           *Progress
  )
{
  if (Progress != NULL) {
    *Progress = (EFI_STRING)Configuration;
  }

  return EFI_UNSUPPORTED;
}

STATIC
EFI_STATUS
EFIAPI
CsmSettingsCallback (
  IN CONST EFI_HII_CONFIG_ACCESS_PROTOCOL  *This,
  IN EFI_BROWSER_ACTION                    Action,
  IN EFI_QUESTION_ID                       QuestionId,
  IN UINT8                                 Type,
  IN EFI_IFR_TYPE_VALUE                    *Value,
  OUT EFI_BROWSER_ACTION_REQUEST           *ActionRequest
  )
{
  return EFI_UNSUPPORTED;
}

EFI_STATUS
EFIAPI
CsmSettingsEntryPoint (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS      Status;
  EFI_HII_HANDLE  HiiHandle;

  Status = CsmSettingsInitializeVariable ();
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "CsmSettings: cannot write defaults: %r\n", Status));
  }

  mConfigAccess.ExtractConfig = CsmSettingsExtractConfig;
  mConfigAccess.RouteConfig   = CsmSettingsRouteConfig;
  mConfigAccess.Callback      = CsmSettingsCallback;
  Status                      = gBS->InstallMultipleProtocolInterfaces (
                                       &ImageHandle,
                                       &gEfiDevicePathProtocolGuid,
                                       &mDevicePath,
                                       &gEfiHiiConfigAccessProtocolGuid,
                                       &mConfigAccess,
                                       NULL
                                       );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  HiiHandle = HiiAddPackages (
                &gQuarkCsmSettingsGuid,
                ImageHandle,
                CsmSettingsStrings,
                CsmSettingsVfrBin,
                NULL
                );
  if (HiiHandle == NULL) {
    gBS->UninstallMultipleProtocolInterfaces (
           ImageHandle,
           &gEfiDevicePathProtocolGuid,
           &mDevicePath,
           &gEfiHiiConfigAccessProtocolGuid,
           &mConfigAccess,
           NULL
           );
    return EFI_OUT_OF_RESOURCES;
  }

  return EFI_SUCCESS;
}
