#include <Library/DebugLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/BootGraphicsLib.h>
#include <Library/DevicePathLib.h>
#include <Library/BootGraphics.h>
#include <Library/UefiLib.h>

#include <Protocol/EFIPlatformInfo.h>
#include <Protocol/EFIUsbMsd.h>

#include "MassStorage.h"

//
// Global Protocols
//
STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL *mGopProtocol;
STATIC EFI_USB_MSD_PROTOCOL         *mUsbMsdProtocol;

STATIC
VOID
EFIAPI
DummyUsbNotify (
  IN EFI_EVENT Event,
  IN VOID     *Context)
{
  return;
}

typedef struct {
  UINT32     PlatformType;
  UINTN      BlockIoCount;
  EFI_STATUS UsbfnStatus;
  UINT8      AssignedLuns;
} MASS_STORAGE_DIAG;

VOID
PrintUI (IN CHAR8 *Message)
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL Color[2];
  UINTN                         YPos;
  UINTN                         XPos;
  UINTN                         MsgWidth;
  CHAR16                        WMsg[160];

  // Verify Parameter
  if (Message == NULL || mGopProtocol == NULL) {
    return;
  }

  AsciiStrToUnicodeStrS (Message, WMsg, ARRAY_SIZE (WMsg));

  // Get Screen Resolution
  UINT32 ScreenWidth  = mGopProtocol->Mode->Info->HorizontalResolution;
  UINT32 ScreenHeight = mGopProtocol->Mode->Info->VerticalResolution;

  // Calculate Message Position (guard against unsigned underflow)
  MsgWidth = AsciiStrLen (Message) * EFI_GLYPH_WIDTH;
  XPos     = (ScreenWidth > MsgWidth) ? (ScreenWidth - MsgWidth) / 2 : 0;
  YPos     = (ScreenHeight - EFI_GLYPH_HEIGHT) * 48 / 50;

  // Set Draw Colors
  Color[0].Red = Color[0].Green = Color[0].Blue = Color[0].Reserved = 0;
  Color[1].Red = Color[1].Green = Color[1].Blue = 255;
  Color[1].Reserved = 0;

  // Clear Message Row
  mGopProtocol->Blt (mGopProtocol, &Color[0], EfiBltVideoFill, 0, 0, 0, YPos, ScreenWidth, 24, 0);

  // Use PrintXY (not AsciiPrintXY, which has an upstream va_list bug in UefiLibPrint.c)
  if (PrintXY (XPos, YPos, &Color[1], &Color[0], L"%s", WMsg) == 0) {
    if (gST->ConOut != NULL) {
      gST->ConOut->SetCursorPosition (gST->ConOut, 0, 1);
      Print (L"%s\n", WMsg);
    }
  }
}

STATIC
VOID
ShowErrorAndWait (IN CONST CHAR8 *Message)
{
  EFI_INPUT_KEY Key;

  if (mGopProtocol != NULL) {
    PrintUI ((CHAR8 *)Message);
  }
  if (gST->ConOut != NULL) {
    gST->ConOut->SetCursorPosition (gST->ConOut, 0, 1);
    Print (L"%a\n", Message);
  }

  // Drain any stale key press before waiting.
  while (!EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn, &Key))) {
  }

  // Hold message on screen long enough to read, or exit early on key press.
  gBS->Stall (500 * 1000);
  for (UINTN i = 0; i < 120; i++) {
    if (!EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn, &Key))) {
      break;
    }
    gBS->Stall (100 * 1000);
  }
}

EFI_INPUT_KEY
GetPressedKey (IN BOOLEAN Wait)
{
  EFI_INPUT_KEY Key;

  // Wait for Keypress
  if (Wait) {
    gBS->WaitForEvent (1, &gST->ConIn->WaitForKey, NULL);
  }

  // Get Detected Keypress
  gST->ConIn->ReadKeyStroke (gST->ConIn, &Key);

  return Key;
}

VOID
MassStorageStart (IN CONST MASS_STORAGE_DIAG *Diag)
{
  EFI_STATUS Status;
  EFI_STATUS LastEvStatus  = EFI_SUCCESS;
  BOOLEAN    HasReportedEv = FALSE;
  UINTN      EvReportCount = 0;
  CHAR8      Msg[128];

  // Show Cancel Instruction with basic status
  AsciiSPrint (
    Msg,
    sizeof (Msg),
    "Starting USB | LUN=%u P=0x%x Fn=%r Blk=%u",
    (UINT32)Diag->AssignedLuns,
    Diag->PlatformType,
    Diag->UsbfnStatus,
    (UINT32)Diag->BlockIoCount);
  PrintUI (Msg);

  // Start USB Device (retry once briefly if USB controller initialization just completed)
  Status = mUsbMsdProtocol->StartDevice (mUsbMsdProtocol);
  if (Status == EFI_NOT_READY) {
    gBS->Stall (250 * 1000);
    Status = mUsbMsdProtocol->StartDevice (mUsbMsdProtocol);
  }
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "%a: Failed to Start USB Device! Status = %r\n", __FUNCTION__, Status));
    AsciiSPrint (
      Msg,
      sizeof (Msg),
      "ERR StartDev=%r Fn=%r P=0x%x LUN=%u Blk=%u",
      Status,
      Diag->UsbfnStatus,
      Diag->PlatformType,
      (UINT32)Diag->AssignedLuns,
      (UINT32)Diag->BlockIoCount);
    ShowErrorAndWait (Msg);
    return;
  }

  AsciiSPrint (
    Msg,
    sizeof (Msg),
    "[Vol Up] Exit | USB OK LUN=%u P=0x%x Fn=%r Blk=%u",
    (UINT32)Diag->AssignedLuns,
    Diag->PlatformType,
    Diag->UsbfnStatus,
    (UINT32)Diag->BlockIoCount);
  PrintUI (Msg);

  while (TRUE) {
    // Handle USB Events
    Status = mUsbMsdProtocol->EventHandler (mUsbMsdProtocol);
    if (EFI_ERROR (Status) && (!HasReportedEv || Status != LastEvStatus) && EvReportCount < 4) {
      LastEvStatus  = Status;
      HasReportedEv = TRUE;
      EvReportCount++;
      AsciiSPrint (
        Msg,
        sizeof (Msg),
        "[Vol Up] Exit | USB OK Ev=%r LUN=%u P=0x%x Fn=%r",
        Status,
        (UINT32)Diag->AssignedLuns,
        Diag->PlatformType,
        Diag->UsbfnStatus);
      PrintUI (Msg);
    }

    // Get current Keypress
    EFI_INPUT_KEY Key = GetPressedKey (FALSE);
    if (Key.ScanCode == SCAN_UP) {
      break;
    }
  }

  // Stop USB Device
  Status = mUsbMsdProtocol->StopDevice (mUsbMsdProtocol);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "%a: Failed to Stop USB Device! Status = %r\n", __FUNCTION__, Status));
  }
}

EFI_STATUS
AssignStorageHandles (IN OUT MASS_STORAGE_DIAG *Diag)
{
  EFI_STATUS                Status            = EFI_SUCCESS;
  EFI_DEVICE_PATH_PROTOCOL *StorageDevicePath = NULL;
  EFI_BLOCK_IO_PROTOCOL    *BlkIoProtocol     = NULL;
  EFI_HANDLE                ProtocolHandle    = NULL;
  UINT8                     AssignableMsdLuns = 0;
  UINT8                     AssignedMsdLuns   = 0;
  EFI_STATUS                LocStatus[3]      = { EFI_NOT_STARTED, EFI_NOT_STARTED, EFI_NOT_STARTED };
  CHAR8                     Msg[128];

  // Set Storage GUIDs
  EFI_GUID StorageGuid[] = {
    gEfiUfsLU0Guid,
    /*
    gEfiUfsLU0Guid,            gEfiUfsLU1Guid,
    gEfiUfsLU2Guid,            gEfiUfsLU3Guid,
    gEfiUfsLU4Guid,            gEfiUfsLU5Guid,
    gEfiUfsLU6Guid,            gEfiUfsLU7Guid,
    */
    gEfiEmmcUserPartitionGuid, gEfiSdRemovableGuid
  };

  // Get Max Number of Assignable LUNs
  Status = mUsbMsdProtocol->QueryMaxLun (mUsbMsdProtocol, &AssignableMsdLuns);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "%a: Failed to get Number of Max Assignable LUNs! Status = %r\n", __FUNCTION__, Status));
    AssignableMsdLuns = 2;
  }

  // Go thru each Storage
  for (UINT8 i = 0; i < ARRAY_SIZE (StorageGuid); i++) {
    // Compare Assigned and Assignable LUNs
    if (AssignedMsdLuns + 1 == AssignableMsdLuns) {
      break;
    }

    // Set Storage GUID
    StorageVendorDevicePath.VendorDevicePath.Guid = StorageGuid[i];

    // Convert Storage Device Path
    StorageDevicePath = (EFI_DEVICE_PATH_PROTOCOL *)&StorageVendorDevicePath;

    // Locate Storage Device Path
    ProtocolHandle = NULL;
    Status = gBS->LocateDevicePath (&gEfiBlockIoProtocolGuid, &StorageDevicePath, &ProtocolHandle);
    LocStatus[i] = Status;
    if (EFI_ERROR (Status)) {
      continue;
    }

    // Get Storage BLKIO Protocol
    Status = gBS->HandleProtocol (ProtocolHandle, &gEfiBlockIoProtocolGuid, (VOID *)&BlkIoProtocol);
    if (EFI_ERROR (Status)) {
      DEBUG ((EFI_D_ERROR, "%a: Failed to Get BLKIO Protocol from Storage %u Device Path!\n", __FUNCTION__, i));
      AsciiSPrint (
        Msg,
        sizeof (Msg),
        "ERR BlkIo[%u]=%r Blk=%u Fn=%r P=0x%x",
        (UINT32)i,
        Status,
        (UINT32)Diag->BlockIoCount,
        Diag->UsbfnStatus,
        Diag->PlatformType);
      ShowErrorAndWait (Msg);
      return Status;
    }

    // Assign Storage BLKIO Protocol
    Status = mUsbMsdProtocol->AssignBlkIoHandle (mUsbMsdProtocol, BlkIoProtocol, AssignedMsdLuns);
    if (!EFI_ERROR (Status)) {
      AssignedMsdLuns++;
    } else {
      LocStatus[i] = Status;
    }
  }

  Diag->AssignedLuns = AssignedMsdLuns;

  // Verify Assigned MSD LUNs
  if (!AssignedMsdLuns) {
    DEBUG ((EFI_D_ERROR, "%a: No BLKIO Protocol was Assigned!\n", __FUNCTION__));
    AsciiSPrint (
      Msg,
      sizeof (Msg),
      "ERR NoLUN Blk=%u U=%r E=%r S=%r Fn=%r P=0x%x",
      (UINT32)Diag->BlockIoCount,
      LocStatus[0],
      LocStatus[1],
      LocStatus[2],
      Diag->UsbfnStatus,
      Diag->PlatformType);
    ShowErrorAndWait (Msg);
    return EFI_NOT_FOUND;
  }

  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
MassStorageEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE *SystemTable)
{
  EFI_STATUS                         Status;
  EFI_PLATFORMINFO_PROTOCOL         *PlatformInfoProtocol = NULL;
  EFI_PLATFORMINFO_PLATFORM_INFO_TYPE PlatformInfo;
  EFI_HANDLE                        *BlkHandles           = NULL;
  VOID                              *UsbfnDummy           = NULL;
  MASS_STORAGE_DIAG                  Diag;
  CHAR8                              Msg[128];

  Diag.PlatformType = 0xFFFF;
  Diag.BlockIoCount = 0;
  Diag.UsbfnStatus  = EFI_NOT_STARTED;
  Diag.AssignedLuns = 0;

  // Locate GOP Protocol
  Status = gBS->HandleProtocol (gST->ConsoleOutHandle, &gEfiGraphicsOutputProtocolGuid, (VOID *)&mGopProtocol);
  if (EFI_ERROR (Status)) {
    Status = gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID *)&mGopProtocol);
    if (EFI_ERROR (Status)) {
      DEBUG ((EFI_D_ERROR, "%a: Failed to Locate GOP Protocol! Status = %r\n", __FUNCTION__, Status));
      AsciiSPrint (Msg, sizeof (Msg), "ERR GOP=%r", Status);
      ShowErrorAndWait (Msg);
      return Status;
    }
  }

  // Gather non-invasive diagnostics before touching USB MSD state
  if (!EFI_ERROR (gBS->LocateProtocol (&gEfiPlatformInfoProtocolGuid, NULL, (VOID **)&PlatformInfoProtocol)) &&
      !EFI_ERROR (PlatformInfoProtocol->GetPlatformInfo (PlatformInfoProtocol, &PlatformInfo)))
  {
    Diag.PlatformType = (UINT32)PlatformInfo.platform;
  }

  if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiBlockIoProtocolGuid, NULL, &Diag.BlockIoCount, &BlkHandles)) &&
      BlkHandles != NULL)
  {
    gBS->FreePool (BlkHandles);
  }

  Diag.UsbfnStatus = gBS->LocateProtocol (&gEfiUsbfnIoProtocolGuid, NULL, &UsbfnDummy);
  if (Diag.UsbfnStatus == EFI_NOT_FOUND) {
    EFI_EVENT UsbInitEvent = NULL;
    if (!EFI_ERROR (gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, DummyUsbNotify, NULL, &gUsbControllerInitGuid, &UsbInitEvent))) {
      gBS->SignalEvent (UsbInitEvent);
      gBS->CloseEvent (UsbInitEvent);
      gBS->Stall (200 * 1000);
      Diag.UsbfnStatus = gBS->LocateProtocol (&gEfiUsbfnIoProtocolGuid, NULL, &UsbfnDummy);
    }
  }

  // Locate USB MSD Protocol
  Status = gBS->LocateProtocol (&gEfiUsbMsdProtocolGuid, NULL, (VOID *)&mUsbMsdProtocol);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "%a: Failed to Locate USB MSD Protocol! Status = %r\n", __FUNCTION__, Status));
    AsciiSPrint (
      Msg,
      sizeof (Msg),
      "ERR UsbMsd=%r Fn=%r P=0x%x Blk=%u",
      Status,
      Diag.UsbfnStatus,
      Diag.PlatformType,
      (UINT32)Diag.BlockIoCount);
    ShowErrorAndWait (Msg);
    return Status;
  }

  // Assign Storage Handles
  Status = AssignStorageHandles (&Diag);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  // Disable Watchdog Timer
  gBS->SetWatchdogTimer (0, 0, 0, (CHAR16 *)NULL);

  // Show Mass Storage Splash
  DisplayBootGraphic (BG_MASS_STORAGE);

  // Start Mass Storage
  MassStorageStart (&Diag);

  // Unassign BLKIO Protocols
  for (UINT8 i = 0; i < MAX_UINT8; i++) {
    Status = mUsbMsdProtocol->AssignBlkIoHandle (mUsbMsdProtocol, NULL, i);
    if (EFI_ERROR (Status)) {
      break;
    }
  }

  return EFI_SUCCESS;
}
