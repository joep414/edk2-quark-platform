#include <Uefi.h>

#include <Guid/MdeModuleHii.h>
#include <Guid/MemorySettings.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/HiiLib.h>
#include <Library/HobLib.h>
#include <Library/PcdLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiDriverEntryPoint.h>
#include <Library/UefiHiiServicesLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/DevicePath.h>
#include <Protocol/HiiConfigAccess.h>

#define QUESTION_LOAD_DEFAULTS  0x10FF

#pragma pack(1)
typedef struct {
  VENDOR_DEVICE_PATH        VendorDevicePath;
  EFI_DEVICE_PATH_PROTOCOL  End;
} MEMORY_SETTINGS_DEVICE_PATH;
#pragma pack()

STATIC MEMORY_SETTINGS_DEVICE_PATH  mDevicePath = {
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

STATIC EFI_HII_HANDLE                 mHiiHandle;
STATIC EFI_HII_CONFIG_ACCESS_PROTOCOL mConfigAccess;

extern UINT8  MemorySettingsStrings[];
extern UINT8  MemorySettingsVfrBin[];

STATIC
UINT8
MemoryPsToClocks (
  IN UINT32  TimingPs,
  IN UINT8   DramSpeed
  )
{
  UINT32  Tck;

  Tck = (DramSpeed == 0) ? 2500 : 1875;
  return (UINT8)((TimingPs + Tck - 1) / Tck);
}

STATIC
VOID
MemorySettingsBuildDefaults (
  OUT QUARK_MEMORY_SETTINGS  *Settings
  )
{
  CONST PDAT_MRC_ITEM  *BuildDefaults;

  BuildDefaults = (CONST PDAT_MRC_ITEM *)PcdGetPtr (PcdMrcParameters);
  ZeroMem (Settings, sizeof (*Settings));
  Settings->Signature   = QUARK_MEMORY_SETTINGS_SIGNATURE;
  Settings->Version     = QUARK_MEMORY_SETTINGS_VERSION;
  Settings->DramWidth   = BuildDefaults->DramWidth;
  Settings->RankMask    = BuildDefaults->RankMask;
  Settings->DramSpeed   = BuildDefaults->DramSpeed;
  Settings->tCL         = BuildDefaults->tCL;
  Settings->tRAS        = MemoryPsToClocks (BuildDefaults->tRAS, BuildDefaults->DramSpeed);
  Settings->tWTR        = MemoryPsToClocks (BuildDefaults->tWTR, BuildDefaults->DramSpeed);
  Settings->tRRD        = MemoryPsToClocks (BuildDefaults->tRRD, BuildDefaults->DramSpeed);
  Settings->tFAW        = MemoryPsToClocks (BuildDefaults->tFAW, BuildDefaults->DramSpeed);
}

STATIC
EFI_STATUS
MemorySettingsInitializeVariable (
  VOID
  )
{
  EFI_STATUS             Status;
  UINTN                  DataSize;
  QUARK_MEMORY_SETTINGS  Settings;

  DataSize = sizeof (Settings);
  Status = gRT->GetVariable (
                  QUARK_MEMORY_SETTINGS_NAME,
                  &gQuarkMemorySettingsGuid,
                  NULL,
                  &DataSize,
                  &Settings
                  );
  if ((Status == EFI_NOT_FOUND) || (Status == EFI_BUFFER_TOO_SMALL) ||
      (!EFI_ERROR (Status) && ((Settings.Signature != QUARK_MEMORY_SETTINGS_SIGNATURE) ||
                               (Settings.Version != QUARK_MEMORY_SETTINGS_VERSION)))) {
    MemorySettingsBuildDefaults (&Settings);
    return gRT->SetVariable (
                    QUARK_MEMORY_SETTINGS_NAME,
                    &gQuarkMemorySettingsGuid,
                    EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS,
                    sizeof (Settings),
                    &Settings
                    );
  }

  return Status;
}

STATIC
EFI_STATUS
EFIAPI
MemorySettingsExtractConfig (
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
MemorySettingsRouteConfig (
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
MemorySettingsCallback (
  IN CONST EFI_HII_CONFIG_ACCESS_PROTOCOL  *This,
  IN EFI_BROWSER_ACTION                    Action,
  IN EFI_QUESTION_ID                       QuestionId,
  IN UINT8                                 Type,
  IN EFI_IFR_TYPE_VALUE                    *Value,
  OUT EFI_BROWSER_ACTION_REQUEST           *ActionRequest
  )
{
  QUARK_MEMORY_SETTINGS  Settings;

  if ((Action != EFI_BROWSER_ACTION_CHANGING) || (QuestionId != QUESTION_LOAD_DEFAULTS)) {
    return EFI_UNSUPPORTED;
  }

  MemorySettingsBuildDefaults (&Settings);
  if (!HiiSetBrowserData (
         &gQuarkMemorySettingsGuid,
         QUARK_MEMORY_SETTINGS_NAME,
         sizeof (Settings),
         (UINT8 *)&Settings,
         NULL
         )) {
    return EFI_DEVICE_ERROR;
  }

  *ActionRequest = EFI_BROWSER_ACTION_REQUEST_FORM_APPLY;
  return EFI_SUCCESS;
}

STATIC
VOID
MemorySettingsUpdateStatusStrings (
  VOID
  )
{
  EFI_HOB_GUID_TYPE                *GuidHob;
  QUARK_MEMORY_EFFECTIVE_CONFIG    *EffectiveConfig;
  CHAR16                           Text[128];
  UINT32                           DensityGb;

  GuidHob = GetFirstGuidHob (&gQuarkMemoryEffectiveConfigGuid);
  if ((GuidHob == NULL) ||
      (GET_GUID_HOB_DATA_SIZE (GuidHob) < sizeof (QUARK_MEMORY_EFFECTIVE_CONFIG))) {
    return;
  }

  EffectiveConfig = (QUARK_MEMORY_EFFECTIVE_CONFIG *)GET_GUID_HOB_DATA (GuidHob);
  if ((EffectiveConfig->Signature != QUARK_MEMORY_EFFECTIVE_SIGNATURE) ||
      (EffectiveConfig->Version != QUARK_MEMORY_EFFECTIVE_VERSION)) {
    return;
  }

  DensityGb = 0;
  if ((EffectiveConfig->Density >= 1) && (EffectiveConfig->Density <= 3)) {
    DensityGb = 1U << (EffectiveConfig->Density - 1);
  }

  UnicodeSPrint (
    Text,
    sizeof (Text),
    L"Active: %u Gb x%u %uR DDR-%u CL/RCD/RP/RAS %u-%u-%u-%u WTR%u RRD%u FAW%u %u MB",
    DensityGb,
    EffectiveConfig->DramWidth ? 16 : 8,
    EffectiveConfig->RankMask == 3 ? 2 : 1,
    EffectiveConfig->DramSpeed ? 1066 : 800,
    EffectiveConfig->tCL,
    EffectiveConfig->tCL,
    EffectiveConfig->tCL,
    MemoryPsToClocks (EffectiveConfig->tRAS, EffectiveConfig->DramSpeed),
    MemoryPsToClocks (EffectiveConfig->tWTR, EffectiveConfig->DramSpeed),
    MemoryPsToClocks (EffectiveConfig->tRRD, EffectiveConfig->DramSpeed),
    MemoryPsToClocks (EffectiveConfig->tFAW, EffectiveConfig->DramSpeed),
    EffectiveConfig->MemorySize >> 20
    );
  HiiSetString (mHiiHandle, STRING_TOKEN (STR_ACTIVE_CONFIG), Text, NULL);

}

EFI_STATUS
EFIAPI
MemorySettingsEntryPoint (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;

  Status = MemorySettingsInitializeVariable ();
  if (EFI_ERROR (Status)) {
    return Status;
  }

  mConfigAccess.ExtractConfig = MemorySettingsExtractConfig;
  mConfigAccess.RouteConfig   = MemorySettingsRouteConfig;
  mConfigAccess.Callback      = MemorySettingsCallback;
  Status = gBS->InstallMultipleProtocolInterfaces (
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

  mHiiHandle = HiiAddPackages (
                 &gQuarkMemorySettingsGuid,
                 ImageHandle,
                 MemorySettingsStrings,
                 MemorySettingsVfrBin,
                 NULL
                 );
  if (mHiiHandle == NULL) {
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

  MemorySettingsUpdateStatusStrings ();
  return EFI_SUCCESS;
}