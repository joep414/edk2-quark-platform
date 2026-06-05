/** @file
This is the driver that implements the QNC S3 Support protocol

Copyright (c) 2013-2016 Intel Corporation.

SPDX-License-Identifier: BSD-2-Clause-Patent

**/
#include "QncS3Support.h"

//
// Global Variables
//
EFI_QNC_S3_SUPPORT_PROTOCOL mQncS3SupportProtocol;
QNC_S3_PARAMETER_HEADER     *mS3Parameter;
UINT32                      mQncS3ImageEntryPoint;
VOID                        *mQncS3ImageAddress;
UINTN                       mQncS3ImageSize;

extern EFI_GUID gQncS3CodeInLockBoxGuid;
extern EFI_GUID gQncS3ContextInLockBoxGuid;

/**

  Create a buffer that is used to store context information for use with
  dispatch functions.

  @retval EFI_SUCCESS - Buffer allocated and initialized.

**/
EFI_STATUS
CreateContextBuffer (
  VOID
  )
{
  EFI_STATUS            Status;
  EFI_PHYSICAL_ADDRESS  Address;
  UINT32                ContextStoreSize;

  ContextStoreSize = EFI_PAGE_SIZE;

  //
  // Allocate <4G EfiReservedMemory
  //
  Address = 0xFFFFFFFF;
  Status = gBS->AllocatePages (
                  AllocateMaxAddress,
                  EfiReservedMemoryType,
                  EFI_SIZE_TO_PAGES (ContextStoreSize),
                  &Address
                  );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  mS3Parameter = (QNC_S3_PARAMETER_HEADER *)(UINTN)Address;

  //
  // Determine the maximum number of context entries that can be stored in this
  // table.
  //
  mS3Parameter->MaxContexts    =
    ((ContextStoreSize - sizeof (QNC_S3_PARAMETER_HEADER)) /
     sizeof (EFI_DISPATCH_CONTEXT_UNION)) + 1;
  mS3Parameter->StorePosition = 0;

  return Status;
}

//
// Functions
//
EFI_STATUS
EFIAPI
QncS3SupportEntryPoint (
  IN EFI_HANDLE         ImageHandle,
  IN EFI_SYSTEM_TABLE   *SystemTable
  )
/*++

  Routine Description:

    QNC S3 support driver entry point

  Arguments:

    ImageHandle     - Handle for the image of this driver
    SystemTable     - Pointer to the EFI System Table

  Returns:

    EFI_STATUS

--*/
{
  EFI_STATUS                Status;
  EFI_EVENT                 Event;
  EFI_LOADED_IMAGE_PROTOCOL *LoadedImage;
  EFI_PHYSICAL_ADDRESS      CodeBuffer;

  DEBUG ((DEBUG_INFO, "QncS3SupportEntryPoint() - Begin\n"));

  //
  // Allocate and initialize context buffer.
  //
  Status = CreateContextBuffer ();
  if (EFI_ERROR (Status)) {
    return Status;
  }

  //
  // Install the QNC S3 Support protocol
  //
  mQncS3SupportProtocol.SetDispatchItem = QncS3SetDispatchItem;
  Status = gBS->InstallMultipleProtocolInterfaces (
                  &ImageHandle,
                  &gEfiQncS3SupportProtocolGuid,
                  &mQncS3SupportProtocol,
                  NULL
                  );
  ASSERT_EFI_ERROR (Status);

  //
  // Get our own image and copy it into reserved memory < 4G for S3 use.
  //
  Status = gBS->HandleProtocol (
                  ImageHandle,
                  &gEfiLoadedImageProtocolGuid,
                  (VOID **)&LoadedImage
                  );
  ASSERT_EFI_ERROR (Status);

  CodeBuffer = 0xFFFFFFFF;
  Status = gBS->AllocatePages (
                  AllocateMaxAddress,
                  EfiReservedMemoryType,
                  EFI_SIZE_TO_PAGES ((UINTN)LoadedImage->ImageSize),
                  &CodeBuffer
                  );
  ASSERT_EFI_ERROR (Status);

  mQncS3ImageAddress = (VOID *)(UINTN)CodeBuffer;
  mQncS3ImageSize    = (UINTN)LoadedImage->ImageSize;

  CopyMem (
    mQncS3ImageAddress,
    LoadedImage->ImageBase,
    mQncS3ImageSize
    );

  Status = PcdSet64S (
             PcdQncS3CodeInLockBoxAddress,
             (UINT64)(UINTN)mQncS3ImageAddress
             );
  ASSERT_EFI_ERROR (Status);

  Status = PcdSet64S (
             PcdQncS3CodeInLockBoxSize,
             (UINT64)mQncS3ImageSize
             );
  ASSERT_EFI_ERROR (Status);

  DEBUG ((DEBUG_INFO, "QncS3SupportEntry Code = %08x, Size = %08x\n",
          (UINTN)mQncS3ImageAddress, mQncS3ImageSize));
  DEBUG ((DEBUG_INFO, "QncS3SupportEntry Context = %08x, Size = %08x\n",
          (UINTN)mS3Parameter, EFI_PAGE_SIZE));

  //
  // Register EFI_END_OF_DXE_EVENT_GROUP_GUID event.
  //
  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,
                  TPL_CALLBACK,
                  QncS3BootEvent,
                  NULL,
                  &gEfiEndOfDxeEventGroupGuid,
                  &Event
                  );
  ASSERT_EFI_ERROR (Status);

  DEBUG ((DEBUG_INFO, "QncS3SupportEntryPoint() - End\n"));
  return Status;
}

EFI_STATUS
EFIAPI
QncS3SetDispatchItem (
  IN     EFI_QNC_S3_SUPPORT_PROTOCOL   *This,
  IN     EFI_QNC_S3_DISPATCH_ITEM      *DispatchItem,
  OUT    VOID                          **S3DispatchEntryPoint,
  OUT    VOID                          **Context
  )
/*++

Routine Description:

  Set an item to be dispatched at S3 resume time. At the same time, the entry point
  of the QNC S3 support image is returned to be used in subsequent boot script save
  call

Arguments:

  This                    - Pointer to the protocol instance.
  DispatchItem            - The item to be dispatched.
  S3DispatchEntryPoint    - The entry point of the QNC S3 support image.

Returns:

  EFI_STATUS              - Successfully completed.
  EFI_OUT_OF_RESOURCES    - Out of resources.

--*/
{

  DEBUG ((DEBUG_INFO, "QncS3SetDispatchItem() Start\n"));

  //
  // Set default values.
  //
  *S3DispatchEntryPoint = NULL;
  *Context              = NULL;

  //
  // Determine if this entry will fit.
  //
  if (mS3Parameter->StorePosition >= mS3Parameter->MaxContexts) {
    DEBUG ((DEBUG_INFO,
            "QncS3SetDispatchItem exceeds max length - 0x%08x\n",
            (UINTN)mS3Parameter->MaxContexts));
    return EFI_OUT_OF_RESOURCES;
  }

  switch (DispatchItem->Type) {
    case QncS3ItemTypeInitPcieRootPortDownstream:
      *S3DispatchEntryPoint = (VOID *)(UINTN)QncS3InitPcieRootPortDownstream;
      *Context              = &mS3Parameter->Contexts[mS3Parameter->StorePosition];
      CopyMem (
        &mS3Parameter->Contexts[mS3Parameter->StorePosition],
        DispatchItem->Parameter,
        sizeof (UINT32)
        );
      DEBUG ((DEBUG_INFO,
              "QncS3InitPcieRootPortDownstream @ 0x%08x - context 0x%08x\n",
              (UINTN)*S3DispatchEntryPoint,
              (UINTN)*Context));
      break;

    default:
      return EFI_UNSUPPORTED;
  }

  mS3Parameter->StorePosition++;
  DEBUG ((DEBUG_INFO, "QncS3SetDispatchItem() End\n"));

  return EFI_SUCCESS;
}

EFI_STATUS
QncS3InitPcieRootPortDownstream (
  IN EFI_HANDLE ImageHandle,
  IN VOID       *Context
  )
/*++

  Routine Description:
    Perform Init Root Port Downstream devices on S3 resume

  Arguments:
    Parameter         Parameters passed in from DXE

  Returns:
    EFI_STATUS

--*/
{
  EFI_STATUS  Status;

  DEBUG ((DEBUG_INFO, "QncS3InitPcieRootPortDownstream() Begin\n"));

  Status = PciExpressInit ();

  if (Status != EFI_SUCCESS) {
    DEBUG ((DEBUG_INFO, "QncS3InitPcieRootPortDownstream() failed\n"));
  }

  DEBUG ((DEBUG_INFO, "QncS3InitPcieRootPortDownstream() End\n"));
  return Status;
}

VOID
EFIAPI
QncS3BootEvent (
  IN EFI_EVENT    Event,
  IN VOID         *Context
  )
{
  EFI_STATUS  Status;
  VOID        *Interface;

  Status = gBS->LocateProtocol (&gEfiLockBoxProtocolGuid, NULL, &Interface);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_INFO | DEBUG_WARN,
            "QNC S3 context can't be saved without LockBox!\n"));
    goto Done;
  }

  //
  // These 2 boxes will be restored by RestoreAllLockBoxInPlace in S3Resume automatically
  //
  DEBUG ((DEBUG_INFO,
          "SaveLockBox QncS3Code = %08x, Size = %08x\n",
          (UINTN)mQncS3ImageAddress, mQncS3ImageSize));

  Status = SaveLockBox (
             &gQncS3CodeInLockBoxGuid,
             mQncS3ImageAddress,
             mQncS3ImageSize
             );
  ASSERT_EFI_ERROR (Status);

  Status = SetLockBoxAttributes (
             &gQncS3CodeInLockBoxGuid,
             LOCK_BOX_ATTRIBUTE_RESTORE_IN_PLACE
             );
  ASSERT_EFI_ERROR (Status);

  DEBUG ((DEBUG_INFO,
          "SaveLockBox QncS3Context = %08x, Size = %08x\n",
          (UINTN)mS3Parameter, EFI_PAGE_SIZE));

  Status = SaveLockBox (
             &gQncS3ContextInLockBoxGuid,
             (VOID *)mS3Parameter,
             EFI_PAGE_SIZE
             );
  ASSERT_EFI_ERROR (Status);

  Status = SetLockBoxAttributes (
             &gQncS3ContextInLockBoxGuid,
             LOCK_BOX_ATTRIBUTE_RESTORE_IN_PLACE
             );
  ASSERT_EFI_ERROR (Status);

Done:
  Status = gBS->CloseEvent (Event);
  ASSERT_EFI_ERROR (Status);
}
