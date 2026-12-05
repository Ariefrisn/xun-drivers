/** @file
 * XunDualBoot - Standalone UEFI Dual-Boot Manager for Xiaomi Redmi Pad SE (xun).
 *
 * Deployed at \EFI\Boot\bootaa64.efi on the ESP partition (original Windows
 * bootmgfw.efi remains at \EFI\Microsoft\Boot\bootmgfw.efi and backed up at
 * \EFI\xun\bootaa64.orig.efi).
 *
 * Physical button mapping from Qualcomm ButtonsDxe (verified on xun):
 *   Vol+  -> SCAN_UP (0x0001)
 *   Vol-  -> SCAN_DOWN (0x0002)
 *   Power -> CHAR_CARRIAGE_RETURN ('\r')
 */

#include <Uefi.h>
#include <Protocol/BlockIo.h>
#include <Protocol/DevicePath.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleTextIn.h>
#include <Protocol/SimpleTextOut.h>
#include <Uefi/UefiGpt.h>
#include "XunFont8x19.h"

#define STARTUP_DRAIN_MS        250U
#define POLL_INTERVAL_MS        30U
#define BLOCK_SIZE_512          512U
#define GPT_MAX_ENTRIES         256U
#define GPT_ENTRY_SIZE          128U
#define MISC_MSG_SECTORS        4U
#define MISC_MSG_BYTES          (MISC_MSG_SECTORS * BLOCK_SIZE_512)
#define MIN_EMMC_BLOCKS         1000000ULL

#define WINDOWS_BOOTMGFW_PATH   L"\\EFI\\Microsoft\\Boot\\bootmgfw.efi"

/* Exact Qualcomm/Android A/B slot attribute bytes (GPT bits 48..55, byte 6)
 * observed on live xun eMMC across Slot A (Windows) and Slot B (Android). */
#define ATTR_SLOT_A_BOOT_ACTIVE     0x7BULL
#define ATTR_SLOT_B_BOOT_WITH_A     0x77ULL
#define ATTR_SLOT_OTHER_A_WITH_A    0x7BULL
#define ATTR_SLOT_OTHER_B           0x7FULL

#define ATTR_SLOT_A_BOOT_WITH_B     0x32ULL
#define ATTR_SLOT_B_BOOT_ACTIVE     0x7FULL
#define ATTR_SLOT_OTHER_A_WITH_B    0x3BULL

/* Qualcomm inactive A/B slot PartitionTypeGUID (77036cd4-03d5-42bb-8ed1-37e5a88baa34).
 * Active slot entries MUST hold their real type GUIDs and inactive entries hold
 * this GUID (or their slot-specific partner); failing to swap *_a <-> *_b
 * TypeGUIDs alongside Attributes causes ABL LoadImage/BootLinux Device Error. */
static CONST EFI_GUID gQcomInactiveSlotGuid = {
  0x77036CD4U,
  0x03D5U,
  0x42BBU,
  { 0x8EU, 0xD1U, 0x37U, 0xE5U, 0xA8U, 0x8BU, 0xAAU, 0x34U }
};

static EFI_GUID gLocalLoadedImageGuid  = EFI_LOADED_IMAGE_PROTOCOL_GUID;
static EFI_GUID gLocalDevicePathGuid   = EFI_DEVICE_PATH_PROTOCOL_GUID;
static EFI_GUID gLocalBlockIoGuid      = EFI_BLOCK_IO_PROTOCOL_GUID;
static EFI_GUID gLocalGopGuid          = EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID;

/* Qualcomm / Mu-Silicium USB Mass Storage Device Protocol & init GUIDs */
static EFI_GUID gLocalUsbMsdGuid = {
  0xC8591FAFU, 0xDBCCU, 0x479EU, { 0x9EU, 0xF2U, 0xFDU, 0x08U, 0x5BU, 0xC3U, 0x7BU, 0xC7U }
};
static EFI_GUID gLocalUsbfnIoGuid = {
  0x32D2963AU, 0xFE5DU, 0x4F30U, { 0xB6U, 0x33U, 0x6EU, 0x5DU, 0xC5U, 0x58U, 0x03U, 0xCCU }
};
static EFI_GUID gLocalUsbCtrlInitGuid = {
  0x1C0CFFCEU, 0xFC8DU, 0x4E44U, { 0x8CU, 0x78U, 0x9CU, 0x9EU, 0x5BU, 0x53U, 0x0DU, 0x36U }
};
static EFI_GUID gLocalQcomUsbConfigGuid = {
  0xE722B03FU, 0xB250U, 0x42CEU, { 0x8EU, 0xBDU, 0x5BU, 0xD5U, 0x18U, 0x12U, 0xD0U, 0x37U }
};

typedef EFI_STATUS (EFIAPI *XUN_QCOM_USB_GET_CONN_STATUS)(
  IN  VOID    *This,
  IN  UINT32  CoreNum,
  OUT BOOLEAN *IsConnected
  );
typedef EFI_STATUS (EFIAPI *XUN_QCOM_USB_START_CONTROLLER)(
  IN VOID   *This,
  IN UINT32 CoreNum,
  IN UINT32 ModeType
  );

typedef struct {
  UINT64                         Revision;
  VOID                           *Fn1;
  VOID                           *Fn2;
  VOID                           *Fn3;
  VOID                           *Fn4;
  VOID                           *Fn5;
  XUN_QCOM_USB_GET_CONN_STATUS   GetUsbFnConnStatus;
  VOID                           *Fn7;
  VOID                           *Fn8;
  VOID                           *Fn9;
  XUN_QCOM_USB_START_CONTROLLER  StartController;
} XUN_QCOM_USB_CONFIG_PROTOCOL;

typedef struct _XUN_USB_MSD_PROTOCOL XUN_USB_MSD_PROTOCOL;

typedef EFI_STATUS (EFIAPI *XUN_MSD_ASSIGN_BLKIO)(
  IN XUN_USB_MSD_PROTOCOL  *This,
  IN EFI_BLOCK_IO_PROTOCOL *BlkIo,
  IN UINT32                Lun
  );
typedef EFI_STATUS (EFIAPI *XUN_MSD_QUERY_MAX_LUN)(
  IN  XUN_USB_MSD_PROTOCOL *This,
  OUT UINT8                *Count
  );
typedef EFI_STATUS (EFIAPI *XUN_MSD_EVENT_HANDLER)(
  IN XUN_USB_MSD_PROTOCOL *This
  );
typedef EFI_STATUS (EFIAPI *XUN_MSD_START_DEVICE)(
  IN XUN_USB_MSD_PROTOCOL *This
  );
typedef EFI_STATUS (EFIAPI *XUN_MSD_STOP_DEVICE)(
  IN XUN_USB_MSD_PROTOCOL *This
  );

struct _XUN_USB_MSD_PROTOCOL {
  UINT32                Revision;
  XUN_MSD_ASSIGN_BLKIO  AssignBlkIoHandle;
  XUN_MSD_QUERY_MAX_LUN QueryMaxLun;
  XUN_MSD_EVENT_HANDLER EventHandler;
  XUN_MSD_START_DEVICE  StartDevice;
  XUN_MSD_STOP_DEVICE   StopDevice;
  VOID                  *GetDeviceSpeed;
  VOID                  *UnmountHandle;
  VOID                  *MountHandle;
  VOID                  *FindPartitions;
};

static EFI_BOOT_SERVICES    *gBS;
static EFI_RUNTIME_SERVICES *gRT;
static EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *gOut;
static EFI_SIMPLE_TEXT_INPUT_PROTOCOL  *gIn;

typedef enum {
  ACTION_WINDOWS = 0,
  ACTION_ANDROID,
  ACTION_RECOVERY,
  ACTION_FASTBOOT,
  ACTION_UMS,
  ACTION_SHUTDOWN,
  ACTION_COUNT
} MENU_ACTION;

static CONST CHAR16 *mMenuLabels[ACTION_COUNT] = {
  L"Boot Windows 11 (Slot A)",
  L"Boot Android (Slot B)",
  L"Boot PBRP Recovery (Slot B)",
  L"Reboot to Fastboot Bootloader",
  L"USB Mass Storage (UMS Mode)",
  L"Power Off Tablet"
};

void *
memcpy (
  void       *Dst,
  const void *Src,
  UINTN      Size
  )
{
  UINT8       *D = (UINT8 *)Dst;
  const UINT8 *S = (const UINT8 *)Src;
  for (UINTN i = 0; i < Size; i++) {
    D[i] = S[i];
  }
  return Dst;
}

void *
memset (
  void  *Dst,
  int   Ch,
  UINTN Size
  )
{
  UINT8 *D = (UINT8 *)Dst;
  for (UINTN i = 0; i < Size; i++) {
    D[i] = (UINT8)Ch;
  }
  return Dst;
}

static VOID
ZeroMemoryBytes (
  OUT VOID  *Buffer,
  IN  UINTN Size
  )
{
  memset (Buffer, 0, Size);
}

static VOID
CopyMemoryBytes (
  OUT VOID       *Dst,
  IN  CONST VOID *Src,
  IN  UINTN      Size
  )
{
  memcpy (Dst, Src, Size);
}

static BOOLEAN
CompareMemoryBytes (
  IN CONST VOID *A,
  IN CONST VOID *B,
  IN UINTN      Size
  )
{
  CONST UINT8 *Pa = (CONST UINT8 *)A;
  CONST UINT8 *Pb = (CONST UINT8 *)B;
  for (UINTN i = 0; i < Size; i++) {
    if (Pa[i] != Pb[i]) {
      return FALSE;
    }
  }
  return TRUE;
}

static BOOLEAN
IsGuidEq (
  IN CONST EFI_GUID *A,
  IN CONST EFI_GUID *B
  )
{
  return CompareMemoryBytes (A, B, sizeof (EFI_GUID));
}

static EFI_STATUS
AllocDmaPages (
  IN  UINTN Bytes,
  OUT VOID  **Buffer
  )
{
  EFI_PHYSICAL_ADDRESS Addr = 0;
  UINTN Pages = (Bytes + 4095U) / 4096U;
  if (Pages == 0) {
    Pages = 1;
  }
  EFI_STATUS Status = gBS->AllocatePages (AllocateAnyPages, EfiLoaderData, Pages, &Addr);
  if (EFI_ERROR (Status)) {
    *Buffer = NULL;
    return Status;
  }
  ZeroMemoryBytes ((VOID *)(UINTN)Addr, Pages * 4096U);
  *Buffer = (VOID *)(UINTN)Addr;
  return EFI_SUCCESS;
}

static VOID
FreeDmaPages (
  IN VOID  *Buffer,
  IN UINTN Bytes
  )
{
  if (Buffer == NULL) {
    return;
  }
  UINTN Pages = (Bytes + 4095U) / 4096U;
  if (Pages == 0) {
    Pages = 1;
  }
  gBS->FreePages ((EFI_PHYSICAL_ADDRESS)(UINTN)Buffer, Pages);
}

static VOID
CopyAsciiToBuffer (
  OUT UINT8       *Dst,
  IN  CONST CHAR8 *Src
  )
{
  while (*Src != '\0') {
    *Dst++ = (UINT8)*Src++;
  }
  *Dst = 0;
}

static BOOLEAN
StrEq16 (
  IN CONST CHAR16 *A,
  IN CONST CHAR16 *B
  )
{
  while (*A != L'\0' && *B != L'\0') {
    if (*A != *B) {
      return FALSE;
    }
    A++;
    B++;
  }
  return (*A == *B);
}

static UINTN
StrLen16 (
  IN CONST CHAR16 *Str
  )
{
  UINTN Len = 0;
  while (Str[Len] != L'\0') {
    Len++;
  }
  return Len;
}

static CHAR16
EndsWithSlotSuffix (
  IN CONST CHAR16 *Name
  )
{
  UINTN Len = StrLen16 (Name);
  if (Len >= 2 && Name[Len - 2] == L'_') {
    if (Name[Len - 1] == L'a' || Name[Len - 1] == L'b') {
      return Name[Len - 1];
    }
  }
  return 0;
}

static UINT32
ComputeCrc32 (
  IN CONST VOID *Data,
  IN UINTN      Length
  )
{
  CONST UINT8 *Bytes = (CONST UINT8 *)Data;
  UINT32      Crc    = 0xFFFFFFFFU;

  for (UINTN i = 0; i < Length; i++) {
    Crc ^= Bytes[i];
    for (UINTN Bit = 0; Bit < 8; Bit++) {
      UINT32 Mask = -(INT32)(Crc & 1U);
      Crc = (Crc >> 1) ^ (0xEDB88320U & Mask);
    }
  }
  return ~Crc;
}

static VOID
PrintHex (
  IN UINT64 Value,
  IN UINTN  Digits
  )
{
  CHAR16 Buf[19];
  Buf[0] = L'0';
  Buf[1] = L'x';
  for (INTN i = (INTN)Digits - 1; i >= 0; i--) {
    UINT8 Nibble = (UINT8)((Value >> (i * 4)) & 0xFU);
    Buf[2 + ((INTN)Digits - 1 - i)] = (Nibble < 10) ? (CHAR16)(L'0' + Nibble) : (CHAR16)(L'A' + (Nibble - 10));
  }
  Buf[2 + Digits] = L'\0';
  gOut->OutputString (gOut, Buf);
}

static VOID
PrintLine (
  IN CONST CHAR16 *Text
  )
{
  gOut->OutputString (gOut, (CHAR16 *)Text);
  gOut->OutputString (gOut, L"\r\n");
}

static VOID
PrintStatusError (
  IN CONST CHAR16 *Context,
  IN EFI_STATUS   Status
  )
{
  gOut->SetAttribute (gOut, EFI_LIGHTRED | EFI_BACKGROUND_BLACK);
  gOut->OutputString (gOut, (CHAR16 *)Context);
  gOut->OutputString (gOut, L": ");
  PrintHex (Status, 16);
  gOut->OutputString (gOut, L"\r\n");
  gOut->SetAttribute (gOut, EFI_LIGHTGRAY | EFI_BACKGROUND_BLACK);
}

static BOOLEAN
PollKey (
  OUT EFI_INPUT_KEY *Key
  )
{
  if (gIn == NULL) {
    return FALSE;
  }
  return (gIn->ReadKeyStroke (gIn, Key) == EFI_SUCCESS);
}

static VOID
WaitForAnyKey (
  VOID
  )
{
  EFI_INPUT_KEY Key;
  PrintLine (L"Press any button ([Vol+] / [Vol-] / [Power]) to continue...");
  while (!PollKey (&Key)) {
    gBS->Stall (50000);
  }
}

static BOOLEAN
IsSelectKey (
  IN CONST EFI_INPUT_KEY *Key
  )
{
  return (Key->UnicodeChar == L'\r' ||
          Key->UnicodeChar == L'\n' ||
          Key->UnicodeChar == L' ' ||
          Key->ScanCode == SCAN_RIGHT);
}

static UINTN
DevicePathLengthBeforeEnd (
  IN EFI_DEVICE_PATH_PROTOCOL *Dp
  )
{
  UINT8 *Ptr = (UINT8 *)Dp;
  UINTN Offset = 0;

  while (TRUE) {
    EFI_DEVICE_PATH_PROTOCOL *Node = (EFI_DEVICE_PATH_PROTOCOL *)(Ptr + Offset);
    if (Node->Type == END_DEVICE_PATH_TYPE && Node->SubType == END_ENTIRE_DEVICE_PATH_SUBTYPE) {
      return Offset;
    }
    UINTN NodeLen = (UINTN)Node->Length[0] | ((UINTN)Node->Length[1] << 8);
    if (NodeLen < sizeof (EFI_DEVICE_PATH_PROTOCOL)) {
      return 0;
    }
    Offset += NodeLen;
  }
}

static EFI_STATUS
ChainloadOnSameVolume (
  IN EFI_HANDLE   ImageHandle,
  IN CONST CHAR16 *RelPath
  )
{
  EFI_LOADED_IMAGE_PROTOCOL *LoadedImage = NULL;
  EFI_DEVICE_PATH_PROTOCOL  *VolDp       = NULL;
  UINT8                     *FullDpBuf   = NULL;
  EFI_HANDLE                ChildHandle  = NULL;
  EFI_STATUS                Status;

  Status = gBS->HandleProtocol (ImageHandle, &gLocalLoadedImageGuid, (VOID **)&LoadedImage);
  if (EFI_ERROR (Status) || LoadedImage->DeviceHandle == NULL) {
    return EFI_NOT_FOUND;
  }

  Status = gBS->HandleProtocol (LoadedImage->DeviceHandle, &gLocalDevicePathGuid, (VOID **)&VolDp);
  if (EFI_ERROR (Status) || VolDp == NULL) {
    return EFI_NOT_FOUND;
  }

  UINTN VolLen     = DevicePathLengthBeforeEnd (VolDp);
  UINTN StrBytes   = (StrLen16 (RelPath) + 1U) * sizeof (CHAR16);
  UINTN FileNodeSz = sizeof (EFI_DEVICE_PATH_PROTOCOL) + StrBytes;
  UINTN EndNodeSz  = sizeof (EFI_DEVICE_PATH_PROTOCOL);
  UINTN TotalSz    = VolLen + FileNodeSz + EndNodeSz;

  Status = gBS->AllocatePool (EfiLoaderData, TotalSz, (VOID **)&FullDpBuf);
  if (EFI_ERROR (Status) || FullDpBuf == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  CopyMemoryBytes (FullDpBuf, VolDp, VolLen);

  EFI_DEVICE_PATH_PROTOCOL *FileNode = (EFI_DEVICE_PATH_PROTOCOL *)(FullDpBuf + VolLen);
  FileNode->Type      = MEDIA_DEVICE_PATH;
  FileNode->SubType   = MEDIA_FILEPATH_DP;
  FileNode->Length[0] = (UINT8)(FileNodeSz & 0xFFU);
  FileNode->Length[1] = (UINT8)((FileNodeSz >> 8) & 0xFFU);
  CopyMemoryBytes (FullDpBuf + VolLen + sizeof (EFI_DEVICE_PATH_PROTOCOL), RelPath, StrBytes);

  EFI_DEVICE_PATH_PROTOCOL *EndNode = (EFI_DEVICE_PATH_PROTOCOL *)(FullDpBuf + VolLen + FileNodeSz);
  EndNode->Type      = END_DEVICE_PATH_TYPE;
  EndNode->SubType   = END_ENTIRE_DEVICE_PATH_SUBTYPE;
  EndNode->Length[0] = (UINT8)EndNodeSz;
  EndNode->Length[1] = 0;

  Status = gBS->LoadImage (
                  FALSE,
                  ImageHandle,
                  (EFI_DEVICE_PATH_PROTOCOL *)FullDpBuf,
                  NULL,
                  0,
                  &ChildHandle
                  );
  gBS->FreePool (FullDpBuf);

  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = gBS->StartImage (ChildHandle, NULL, NULL);
  return Status;
}

typedef struct {
  EFI_BLOCK_IO_PROTOCOL      *BlockIo;
  EFI_PARTITION_TABLE_HEADER PrimaryHdr;
  EFI_PARTITION_TABLE_HEADER BackupHdr;
  EFI_PARTITION_ENTRY        *Entries;
  UINTN                      EntriesBufBytes;
  UINT64                     MiscStartingLba;
  UINT8                      BootAAttrByte;
  UINT8                      BootBAttrByte;
  BOOLEAN                    BootAGuidActive;
  BOOLEAN                    BootBGuidActive;
  BOOLEAN                    Found;
} XUN_DISK_CTX;

static BOOLEAN
SameSlotPartnerName (
  IN CONST CHAR16 *NameA,
  IN CONST CHAR16 *NameB
  )
{
  UINTN LenA = StrLen16 (NameA);
  UINTN LenB = StrLen16 (NameB);
  if (LenA != LenB || LenA < 3 || NameA[LenA - 2] != L'_' || NameB[LenB - 2] != L'_') {
    return FALSE;
  }
  if (NameA[LenA - 1] != L'a' || NameB[LenB - 1] != L'b') {
    return FALSE;
  }
  for (UINTN i = 0; i < LenA - 2U; i++) {
    if (NameA[i] != NameB[i]) {
      return FALSE;
    }
  }
  return TRUE;
}

static BOOLEAN
VerifyGptHeader (
  IN CONST EFI_PARTITION_TABLE_HEADER *Hdr,
  IN UINT64                           ExpectedMyLba
  )
{
  if (Hdr->Header.Signature != EFI_PTAB_HEADER_ID ||
      Hdr->Header.HeaderSize < sizeof (EFI_PARTITION_TABLE_HEADER) ||
      Hdr->Header.HeaderSize > BLOCK_SIZE_512 ||
      Hdr->MyLBA != ExpectedMyLba ||
      Hdr->SizeOfPartitionEntry != GPT_ENTRY_SIZE ||
      Hdr->NumberOfPartitionEntries == 0 ||
      Hdr->NumberOfPartitionEntries > GPT_MAX_ENTRIES) {
    return FALSE;
  }

  EFI_PARTITION_TABLE_HEADER Tmp;
  CopyMemoryBytes (&Tmp, Hdr, sizeof (Tmp));
  Tmp.Header.CRC32 = 0;
  return (ComputeCrc32 (&Tmp, Hdr->Header.HeaderSize) == Hdr->Header.CRC32);
}

static EFI_STATUS
OpenInternalEmmc (
  OUT XUN_DISK_CTX *Ctx
  )
{
  EFI_HANDLE *Handles = NULL;
  UINTN      Count    = 0;
  EFI_STATUS Status;

  ZeroMemoryBytes (Ctx, sizeof (*Ctx));

  Status = gBS->LocateHandleBuffer (ByProtocol, &gLocalBlockIoGuid, NULL, &Count, &Handles);
  if (EFI_ERROR (Status) || Count == 0) {
    return EFI_NOT_FOUND;
  }

  UINT8 *Sec = NULL;
  if (EFI_ERROR (AllocDmaPages (BLOCK_SIZE_512, (VOID **)&Sec))) {
    gBS->FreePool (Handles);
    return EFI_OUT_OF_RESOURCES;
  }

  for (UINTN i = 0; i < Count; i++) {
    EFI_BLOCK_IO_PROTOCOL *Bio = NULL;
    if (EFI_ERROR (gBS->HandleProtocol (Handles[i], &gLocalBlockIoGuid, (VOID **)&Bio)) || Bio == NULL) {
      continue;
    }
    if (Bio->Media == NULL ||
        Bio->Media->LogicalPartition ||
        !Bio->Media->MediaPresent ||
        Bio->Media->ReadOnly ||
        Bio->Media->BlockSize != BLOCK_SIZE_512 ||
        Bio->Media->LastBlock < MIN_EMMC_BLOCKS) {
      continue;
    }

    if (EFI_ERROR (Bio->ReadBlocks (Bio, Bio->Media->MediaId, PRIMARY_PART_HEADER_LBA, BLOCK_SIZE_512, Sec))) {
      continue;
    }

    EFI_PARTITION_TABLE_HEADER Prim;
    CopyMemoryBytes (&Prim, Sec, sizeof (Prim));
    if (!VerifyGptHeader (&Prim, PRIMARY_PART_HEADER_LBA)) {
      continue;
    }

    UINTN EntryArrayBytes = Prim.NumberOfPartitionEntries * Prim.SizeOfPartitionEntry;
    UINTN AlignedBytes    = (EntryArrayBytes + BLOCK_SIZE_512 - 1U) & ~(BLOCK_SIZE_512 - 1U);
    EFI_PARTITION_ENTRY *Entries = NULL;
    if (EFI_ERROR (AllocDmaPages (AlignedBytes, (VOID **)&Entries)) || Entries == NULL) {
      continue;
    }

    if (EFI_ERROR (Bio->ReadBlocks (Bio, Bio->Media->MediaId, Prim.PartitionEntryLBA, AlignedBytes, Entries))) {
      FreeDmaPages (Entries, AlignedBytes);
      continue;
    }

    if (ComputeCrc32 (Entries, EntryArrayBytes) != Prim.PartitionEntryArrayCRC32) {
      FreeDmaPages (Entries, AlignedBytes);
      continue;
    }

    BOOLEAN HasBootA   = FALSE;
    BOOLEAN HasBootB   = FALSE;
    BOOLEAN HasMisc    = FALSE;
    BOOLEAN BootAAct   = FALSE;
    BOOLEAN BootBAct   = FALSE;
    UINT64  MiscLba    = 0;
    UINT8   AttrA      = 0;
    UINT8   AttrB      = 0;

    for (UINT32 p = 0; p < Prim.NumberOfPartitionEntries; p++) {
      if (StrEq16 (Entries[p].PartitionName, L"boot_a")) {
        HasBootA = TRUE;
        AttrA    = (UINT8)((Entries[p].Attributes >> 48) & 0xFFU);
        BootAAct = !IsGuidEq (&Entries[p].PartitionTypeGUID, &gQcomInactiveSlotGuid);
      } else if (StrEq16 (Entries[p].PartitionName, L"boot_b")) {
        HasBootB = TRUE;
        AttrB    = (UINT8)((Entries[p].Attributes >> 48) & 0xFFU);
        BootBAct = !IsGuidEq (&Entries[p].PartitionTypeGUID, &gQcomInactiveSlotGuid);
      } else if (StrEq16 (Entries[p].PartitionName, L"misc")) {
        HasMisc = TRUE;
        MiscLba = Entries[p].StartingLBA;
      }
    }

    if (!HasBootA || !HasBootB || !HasMisc) {
      FreeDmaPages (Entries, AlignedBytes);
      continue;
    }

    if (EFI_ERROR (Bio->ReadBlocks (Bio, Bio->Media->MediaId, Prim.AlternateLBA, BLOCK_SIZE_512, Sec))) {
      FreeDmaPages (Entries, AlignedBytes);
      continue;
    }

    EFI_PARTITION_TABLE_HEADER Bak;
    CopyMemoryBytes (&Bak, Sec, sizeof (Bak));
    if (!VerifyGptHeader (&Bak, Prim.AlternateLBA) ||
        Bak.PartitionEntryLBA <= Bak.LastUsableLBA ||
        Bak.PartitionEntryLBA >= Bak.MyLBA) {
      FreeDmaPages (Entries, AlignedBytes);
      continue;
    }

    Ctx->BlockIo         = Bio;
    Ctx->PrimaryHdr      = Prim;
    Ctx->BackupHdr       = Bak;
    Ctx->Entries         = Entries;
    Ctx->EntriesBufBytes = AlignedBytes;
    Ctx->MiscStartingLba = MiscLba;
    Ctx->BootAAttrByte   = AttrA;
    Ctx->BootBAttrByte   = AttrB;
    Ctx->BootAGuidActive = BootAAct;
    Ctx->BootBGuidActive = BootBAct;
    Ctx->Found           = TRUE;
    FreeDmaPages (Sec, BLOCK_SIZE_512);
    gBS->FreePool (Handles);
    return EFI_SUCCESS;
  }

  FreeDmaPages (Sec, BLOCK_SIZE_512);
  gBS->FreePool (Handles);
  return EFI_NOT_FOUND;
}

static VOID
CloseInternalEmmc (
  IN OUT XUN_DISK_CTX *Ctx
  )
{
  if (Ctx->Entries != NULL) {
    FreeDmaPages (Ctx->Entries, Ctx->EntriesBufBytes);
    Ctx->Entries = NULL;
  }
}

static VOID
SetSlotByte (
  IN OUT UINT64 *Attributes,
  IN     UINT64 ByteVal
  )
{
  UINT64 Mask = ~(0xFFULL << 48);
  *Attributes = (*Attributes & Mask) | ((ByteVal & 0xFFULL) << 48);
}

static EFI_STATUS
SwapSlotTypeGuidsIfNeeded (
  IN OUT EFI_PARTITION_ENTRY *Entries,
  IN     UINT32              Count,
  IN     CHAR16              TargetSlot
  )
{
  INTN IdxBootA = -1;
  INTN IdxBootB = -1;

  for (UINT32 p = 0; p < Count; p++) {
    if (StrEq16 (Entries[p].PartitionName, L"boot_a")) {
      IdxBootA = (INTN)p;
    } else if (StrEq16 (Entries[p].PartitionName, L"boot_b")) {
      IdxBootB = (INTN)p;
    }
  }

  if (IdxBootA < 0 || IdxBootB < 0) {
    return EFI_NOT_FOUND;
  }

  BOOLEAN BootAIsDead = IsGuidEq (&Entries[IdxBootA].PartitionTypeGUID, &gQcomInactiveSlotGuid);
  BOOLEAN BootBIsDead = IsGuidEq (&Entries[IdxBootB].PartitionTypeGUID, &gQcomInactiveSlotGuid);

  /* Exactly one of boot_a/boot_b must hold the Qualcomm inactive TypeGUID. */
  if (BootAIsDead == BootBIsDead) {
    return EFI_VOLUME_CORRUPTED;
  }

  BOOLEAN NeedSwap = (TargetSlot == L'b') ? BootBIsDead : BootAIsDead;
  if (!NeedSwap) {
    return EFI_SUCCESS;
  }

  for (UINT32 i = 0; i < Count; i++) {
    if (EndsWithSlotSuffix (Entries[i].PartitionName) != L'a') {
      continue;
    }
    for (UINT32 j = 0; j < Count; j++) {
      if (SameSlotPartnerName (Entries[i].PartitionName, Entries[j].PartitionName)) {
        EFI_GUID Tmp = Entries[i].PartitionTypeGUID;
        Entries[i].PartitionTypeGUID = Entries[j].PartitionTypeGUID;
        Entries[j].PartitionTypeGUID = Tmp;
        break;
      }
    }
  }

  return EFI_SUCCESS;
}

static EFI_STATUS
SwitchGptActiveSlot (
  IN OUT XUN_DISK_CTX *Ctx,
  IN     CHAR16       TargetSlot
  )
{
  EFI_BLOCK_IO_PROTOCOL *Bio     = Ctx->BlockIo;
  UINT32                MediaId  = Bio->Media->MediaId;
  UINT32                Count    = Ctx->PrimaryHdr.NumberOfPartitionEntries;
  UINTN                 EntBytes = Count * Ctx->PrimaryHdr.SizeOfPartitionEntry;

  EFI_STATUS Status = SwapSlotTypeGuidsIfNeeded (Ctx->Entries, Count, TargetSlot);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  for (UINT32 p = 0; p < Count; p++) {
    CHAR16 Suffix = EndsWithSlotSuffix (Ctx->Entries[p].PartitionName);
    if (Suffix == 0) {
      continue;
    }

    BOOLEAN IsBoot = StrEq16 (Ctx->Entries[p].PartitionName, L"boot_a") ||
                     StrEq16 (Ctx->Entries[p].PartitionName, L"boot_b");

    if (TargetSlot == L'b') {
      if (IsBoot) {
        SetSlotByte (&Ctx->Entries[p].Attributes,
                     (Suffix == L'b') ? ATTR_SLOT_B_BOOT_ACTIVE : ATTR_SLOT_A_BOOT_WITH_B);
      } else {
        SetSlotByte (&Ctx->Entries[p].Attributes,
                     (Suffix == L'b') ? ATTR_SLOT_OTHER_B : ATTR_SLOT_OTHER_A_WITH_B);
      }
    } else {
      if (IsBoot) {
        SetSlotByte (&Ctx->Entries[p].Attributes,
                     (Suffix == L'a') ? ATTR_SLOT_A_BOOT_ACTIVE : ATTR_SLOT_B_BOOT_WITH_A);
      } else {
        SetSlotByte (&Ctx->Entries[p].Attributes,
                     (Suffix == L'a') ? ATTR_SLOT_OTHER_A_WITH_A : ATTR_SLOT_OTHER_B);
      }
    }
  }

  UINT32 NewEntriesCrc = ComputeCrc32 (Ctx->Entries, EntBytes);

  Ctx->PrimaryHdr.PartitionEntryArrayCRC32 = NewEntriesCrc;
  Ctx->PrimaryHdr.Header.CRC32             = 0;
  Ctx->PrimaryHdr.Header.CRC32             = ComputeCrc32 (&Ctx->PrimaryHdr, Ctx->PrimaryHdr.Header.HeaderSize);

  Ctx->BackupHdr.PartitionEntryArrayCRC32  = NewEntriesCrc;
  Ctx->BackupHdr.Header.CRC32              = 0;
  Ctx->BackupHdr.Header.CRC32              = ComputeCrc32 (&Ctx->BackupHdr, Ctx->BackupHdr.Header.HeaderSize);

  UINT8 *PrimSec = NULL;
  UINT8 *BakSec  = NULL;
  UINT8 *RbSec   = NULL;
  VOID  *RbEnt   = NULL;

  if (EFI_ERROR (AllocDmaPages (BLOCK_SIZE_512, (VOID **)&PrimSec)) ||
      EFI_ERROR (AllocDmaPages (BLOCK_SIZE_512, (VOID **)&BakSec)) ||
      EFI_ERROR (AllocDmaPages (BLOCK_SIZE_512, (VOID **)&RbSec)) ||
      EFI_ERROR (AllocDmaPages (Ctx->EntriesBufBytes, &RbEnt))) {
    FreeDmaPages (PrimSec, BLOCK_SIZE_512);
    FreeDmaPages (BakSec, BLOCK_SIZE_512);
    FreeDmaPages (RbSec, BLOCK_SIZE_512);
    FreeDmaPages (RbEnt, Ctx->EntriesBufBytes);
    return EFI_OUT_OF_RESOURCES;
  }

  CopyMemoryBytes (PrimSec, &Ctx->PrimaryHdr, sizeof (Ctx->PrimaryHdr));
  CopyMemoryBytes (BakSec, &Ctx->BackupHdr, sizeof (Ctx->BackupHdr));

  Status = Bio->WriteBlocks (Bio, MediaId, Ctx->PrimaryHdr.PartitionEntryLBA, Ctx->EntriesBufBytes, Ctx->Entries);
  if (!EFI_ERROR (Status)) {
    Status = Bio->WriteBlocks (Bio, MediaId, Ctx->BackupHdr.PartitionEntryLBA, Ctx->EntriesBufBytes, Ctx->Entries);
  }
  if (!EFI_ERROR (Status)) {
    Status = Bio->WriteBlocks (Bio, MediaId, Ctx->PrimaryHdr.MyLBA, BLOCK_SIZE_512, PrimSec);
  }
  if (!EFI_ERROR (Status)) {
    Status = Bio->WriteBlocks (Bio, MediaId, Ctx->BackupHdr.MyLBA, BLOCK_SIZE_512, BakSec);
  }
  if (!EFI_ERROR (Status)) {
    Status = Bio->FlushBlocks (Bio);
  }

  /* Full readback verification of both Primary and Backup GPT before allowing reboot */
  if (!EFI_ERROR (Status)) {
    Status = Bio->ReadBlocks (Bio, MediaId, Ctx->PrimaryHdr.MyLBA, BLOCK_SIZE_512, RbSec);
    if (!EFI_ERROR (Status) && !CompareMemoryBytes (RbSec, PrimSec, sizeof (Ctx->PrimaryHdr))) {
      Status = EFI_DEVICE_ERROR;
    }
  }
  if (!EFI_ERROR (Status)) {
    Status = Bio->ReadBlocks (Bio, MediaId, Ctx->BackupHdr.MyLBA, BLOCK_SIZE_512, RbSec);
    if (!EFI_ERROR (Status) && !CompareMemoryBytes (RbSec, BakSec, sizeof (Ctx->BackupHdr))) {
      Status = EFI_DEVICE_ERROR;
    }
  }
  if (!EFI_ERROR (Status)) {
    Status = Bio->ReadBlocks (Bio, MediaId, Ctx->PrimaryHdr.PartitionEntryLBA, Ctx->EntriesBufBytes, RbEnt);
    if (!EFI_ERROR (Status) && !CompareMemoryBytes (RbEnt, Ctx->Entries, EntBytes)) {
      Status = EFI_DEVICE_ERROR;
    }
  }
  if (!EFI_ERROR (Status)) {
    Status = Bio->ReadBlocks (Bio, MediaId, Ctx->BackupHdr.PartitionEntryLBA, Ctx->EntriesBufBytes, RbEnt);
    if (!EFI_ERROR (Status) && !CompareMemoryBytes (RbEnt, Ctx->Entries, EntBytes)) {
      Status = EFI_DEVICE_ERROR;
    }
  }

  FreeDmaPages (PrimSec, BLOCK_SIZE_512);
  FreeDmaPages (BakSec, BLOCK_SIZE_512);
  FreeDmaPages (RbSec, BLOCK_SIZE_512);
  FreeDmaPages (RbEnt, Ctx->EntriesBufBytes);
  return Status;
}

static EFI_STATUS
WriteMiscCommand (
  IN XUN_DISK_CTX *Ctx,
  IN CONST CHAR8  *Command,
  IN CONST CHAR8  *RecoveryArg OPTIONAL
  )
{
  UINT8 *Buf = NULL;
  if (EFI_ERROR (AllocDmaPages (MISC_MSG_BYTES, (VOID **)&Buf))) {
    return EFI_OUT_OF_RESOURCES;
  }

  if (Command != NULL && Command[0] != '\0') {
    CopyAsciiToBuffer (Buf, Command);
  }
  if (RecoveryArg != NULL && RecoveryArg[0] != '\0') {
    CopyAsciiToBuffer (Buf + 64U, RecoveryArg);
  }

  EFI_STATUS Status = Ctx->BlockIo->WriteBlocks (
                                      Ctx->BlockIo,
                                      Ctx->BlockIo->Media->MediaId,
                                      Ctx->MiscStartingLba,
                                      MISC_MSG_BYTES,
                                      Buf
                                      );
  FreeDmaPages (Buf, MISC_MSG_BYTES);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  return Ctx->BlockIo->FlushBlocks (Ctx->BlockIo);
}

#define COL_BG          0x000000U
#define COL_SURFACE     0x0D1218U
#define COL_SURFACE_SEL 0x131B24U
#define COL_DOCK        0x11161EU
#define COL_DOCK_SEL    0x18212CU
#define COL_DOCK_PWR    0x1D1013U
#define COL_BORDER      0x222A35U
#define COL_BORDER_PWR  0x4A1D24U
#define COL_TEXT_PRI    0xF8FAFCU
#define COL_TEXT_DIM    0xCBD5E1U
#define COL_TEXT_SUB    0x6E7681U
#define COL_TEXT_MUTE   0x4B5563U
#define COL_WIN_BLUE    0x0078D4U
#define COL_AND_GREEN   0x3DDC84U
#define COL_TRACK       0x1E2530U
#define COL_ERR_BG      0x3B1219U
#define COL_ERR_BORDER  0xF43F5EU

typedef struct {
  CONST CHAR8 *Title;
  CONST CHAR8 *Sub;
  CONST CHAR8 *DockLabel;
  UINT32      AccentRgb;
} XUN_CARD_META;

static CONST XUN_CARD_META mCardMeta[ACTION_COUNT] = {
  { "Windows 11",       "Slot A - Default", "Win 11",    0x0078D4U },
  { "Android",          "Slot B",           "Android",   0x3DDC84U },
  { "PBRP Recovery",    "Slot B Recovery",  "PBRP",      0xF59E0BU },
  { "Fastboot Mode",    "Qualcomm Bootldr", "Fastboot",  0xA78BFAU },
  { "USB Mass Storage", "Expose eMMC UMS",  "UMS",       0x38BDF8U },
  { "Power Off",        "Shut Down",        "Power Off", 0xD9534FU }
};

typedef struct {
  EFI_GRAPHICS_OUTPUT_PROTOCOL   *Gop;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  *TileBuf;
  UINTN                          TileBufBytes;
  UINT32                         FbW;
  UINT32                         FbH;
  UINT32                         CanvasW;
  UINT32                         CanvasX;
  UINT32                         HeaderY;
  UINT32                         HeaderH;
  UINT32                         HeroY;
  UINT32                         HeroW;
  UINT32                         HeroH;
  UINT32                         HeroGap;
  UINT32                         DockY;
  UINT32                         DockW;
  UINT32                         DockBoxH;
  UINT32                         DockH;
  UINT32                         DockGap;
  UINT32                         ToastY;
  UINT32                         FooterY;
  BOOLEAN                        GopReady;
} XUN_UI_CTX;

static UINTN
AsciiStrLen8 (
  IN CONST CHAR8 *Str
  )
{
  UINTN Len = 0;
  while (Str[Len] != '\0') {
    Len++;
  }
  return Len;
}

static EFI_GRAPHICS_OUTPUT_BLT_PIXEL
RgbPixel (
  IN UINT32 Rgb
  )
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL Px;
  Px.Red      = (UINT8)((Rgb >> 16) & 0xFFU);
  Px.Green    = (UINT8)((Rgb >> 8) & 0xFFU);
  Px.Blue     = (UINT8)(Rgb & 0xFFU);
  Px.Reserved = 0;
  return Px;
}

static VOID
TileFill (
  IN OUT EFI_GRAPHICS_OUTPUT_BLT_PIXEL *Buf,
  IN     UINT32                        W,
  IN     UINT32                        H,
  IN     UINT32                        Rgb
  )
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL Px = RgbPixel (Rgb);
  UINTN Total = (UINTN)W * (UINTN)H;
  for (UINTN i = 0; i < Total; i++) {
    Buf[i] = Px;
  }
}

static VOID
TileRect (
  IN OUT EFI_GRAPHICS_OUTPUT_BLT_PIXEL *Buf,
  IN     UINT32                        BufW,
  IN     UINT32                        BufH,
  IN     INT32                         X,
  IN     INT32                         Y,
  IN     INT32                         W,
  IN     INT32                         H,
  IN     UINT32                        Rgb
  )
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL Px = RgbPixel (Rgb);
  INT32 x0 = (X < 0) ? 0 : X;
  INT32 y0 = (Y < 0) ? 0 : Y;
  INT32 x1 = ((X + W) > (INT32)BufW) ? (INT32)BufW : (X + W);
  INT32 y1 = ((Y + H) > (INT32)BufH) ? (INT32)BufH : (Y + H);

  for (INT32 py = y0; py < y1; py++) {
    EFI_GRAPHICS_OUTPUT_BLT_PIXEL *Row = Buf + (UINTN)py * (UINTN)BufW;
    for (INT32 px = x0; px < x1; px++) {
      Row[px] = Px;
    }
  }
}

static VOID
TileRoundBox (
  IN OUT EFI_GRAPHICS_OUTPUT_BLT_PIXEL *Buf,
  IN     UINT32                        BufW,
  IN     UINT32                        BufH,
  IN     INT32                         X,
  IN     INT32                         Y,
  IN     INT32                         W,
  IN     INT32                         H,
  IN     INT32                         Radius,
  IN     INT32                         BorderPx,
  IN     UINT32                        FillRgb,
  IN     UINT32                        BorderRgb
  )
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL FillPx   = RgbPixel (FillRgb);
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL BorderPxC = RgbPixel (BorderRgb);
  INT32 ROuter = Radius * Radius;
  INT32 RInner = (Radius > BorderPx) ? (Radius - BorderPx) * (Radius - BorderPx) : 0;

  for (INT32 dy = 0; dy < H; dy++) {
    INT32 py = Y + dy;
    if (py < 0 || py >= (INT32)BufH) {
      continue;
    }
    EFI_GRAPHICS_OUTPUT_BLT_PIXEL *Row = Buf + (UINTN)py * (UINTN)BufW;

    for (INT32 dx = 0; dx < W; dx++) {
      INT32 px = X + dx;
      if (px < 0 || px >= (INT32)BufW) {
        continue;
      }

      INT32 cx = 0;
      INT32 cy = 0;
      BOOLEAN InCorner = FALSE;
      if (dx < Radius && dy < Radius) {
        cx = Radius - dx;
        cy = Radius - dy;
        InCorner = TRUE;
      } else if (dx >= W - Radius && dy < Radius) {
        cx = dx - (W - 1 - Radius);
        cy = Radius - dy;
        InCorner = TRUE;
      } else if (dx < Radius && dy >= H - Radius) {
        cx = Radius - dx;
        cy = dy - (H - 1 - Radius);
        InCorner = TRUE;
      } else if (dx >= W - Radius && dy >= H - Radius) {
        cx = dx - (W - 1 - Radius);
        cy = dy - (H - 1 - Radius);
        InCorner = TRUE;
      }

      if (InCorner) {
        INT32 D2 = cx * cx + cy * cy;
        if (D2 > ROuter) {
          continue;
        }
        if (BorderPx > 0 && D2 >= RInner) {
          Row[px] = BorderPxC;
        } else {
          Row[px] = FillPx;
        }
      } else {
        BOOLEAN IsEdge = (dx < BorderPx || dx >= W - BorderPx || dy < BorderPx || dy >= H - BorderPx);
        Row[px] = IsEdge ? BorderPxC : FillPx;
      }
    }
  }
}

static VOID
TileCircle (
  IN OUT EFI_GRAPHICS_OUTPUT_BLT_PIXEL *Buf,
  IN     UINT32                        BufW,
  IN     UINT32                        BufH,
  IN     INT32                         Cx,
  IN     INT32                         Cy,
  IN     INT32                         Radius,
  IN     UINT32                        Rgb
  )
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL Px = RgbPixel (Rgb);
  INT32 R2 = Radius * Radius;
  for (INT32 dy = -Radius; dy <= Radius; dy++) {
    INT32 py = Cy + dy;
    if (py < 0 || py >= (INT32)BufH) {
      continue;
    }
    EFI_GRAPHICS_OUTPUT_BLT_PIXEL *Row = Buf + (UINTN)py * (UINTN)BufW;
    for (INT32 dx = -Radius; dx <= Radius; dx++) {
      INT32 px = Cx + dx;
      if (px < 0 || px >= (INT32)BufW) {
        continue;
      }
      if (dx * dx + dy * dy <= R2) {
        Row[px] = Px;
      }
    }
  }
}

static VOID
TileRing (
  IN OUT EFI_GRAPHICS_OUTPUT_BLT_PIXEL *Buf,
  IN     UINT32                        BufW,
  IN     UINT32                        BufH,
  IN     INT32                         Cx,
  IN     INT32                         Cy,
  IN     INT32                         ROuter,
  IN     INT32                         RInner,
  IN     UINT32                        Rgb
  )
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL Px = RgbPixel (Rgb);
  INT32 R2Out = ROuter * ROuter;
  INT32 R2In  = RInner * RInner;
  for (INT32 dy = -ROuter; dy <= ROuter; dy++) {
    INT32 py = Cy + dy;
    if (py < 0 || py >= (INT32)BufH) {
      continue;
    }
    EFI_GRAPHICS_OUTPUT_BLT_PIXEL *Row = Buf + (UINTN)py * (UINTN)BufW;
    for (INT32 dx = -ROuter; dx <= ROuter; dx++) {
      INT32 px = Cx + dx;
      if (px < 0 || px >= (INT32)BufW) {
        continue;
      }
      INT32 D2 = dx * dx + dy * dy;
      if (D2 <= R2Out && D2 >= R2In) {
        Row[px] = Px;
      }
    }
  }
}

static VOID
TileText (
  IN OUT EFI_GRAPHICS_OUTPUT_BLT_PIXEL *Buf,
  IN     UINT32                        BufW,
  IN     UINT32                        BufH,
  IN     INT32                         X,
  IN     INT32                         Y,
  IN     CONST CHAR8                   *Str,
  IN     UINT32                        Scale,
  IN     BOOLEAN                       Bold,
  IN     UINT32                        Rgb
  )
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL Px = RgbPixel (Rgb);
  INT32 CurX = X;

  for (UINTN idx = 0; Str[idx] != '\0'; idx++) {
    UINT8 Ch = (UINT8)Str[idx];
    if (Ch < XUN_FONT_FIRST || Ch > XUN_FONT_LAST) {
      Ch = '?';
    }
    CONST UINT8 *Glyph = mXunFont8x19[Ch - XUN_FONT_FIRST];

    for (UINT32 row = 0; row < XUN_FONT_H; row++) {
      UINT8 Bits = Glyph[row];
      if (Bits == 0) {
        continue;
      }
      for (UINT32 col = 0; col < XUN_FONT_W; col++) {
        if ((Bits & (0x80U >> col)) == 0) {
          continue;
        }
        INT32 BaseX = CurX + (INT32)(col * Scale);
        INT32 BaseY = Y + (INT32)(row * Scale);
        UINT32 DrawW = Bold ? (Scale + 1U) : Scale;

        for (UINT32 sy = 0; sy < Scale; sy++) {
          INT32 py = BaseY + (INT32)sy;
          if (py < 0 || py >= (INT32)BufH) {
            continue;
          }
          EFI_GRAPHICS_OUTPUT_BLT_PIXEL *DstRow = Buf + (UINTN)py * (UINTN)BufW;
          for (UINT32 sx = 0; sx < DrawW; sx++) {
            INT32 px = BaseX + (INT32)sx;
            if (px >= 0 && px < (INT32)BufW) {
              DstRow[px] = Px;
            }
          }
        }
      }
    }
    CurX += (INT32)(XUN_FONT_W * Scale);
  }
}

static VOID
DrawVectorGlyph (
  IN OUT EFI_GRAPHICS_OUTPUT_BLT_PIXEL *Buf,
  IN     UINT32                        BufW,
  IN     UINT32                        BufH,
  IN     INT32                         Cx,
  IN     INT32                         Cy,
  IN     MENU_ACTION                   Action,
  IN     UINT32                        FgRgb,
  IN     UINT32                        BgRgb,
  IN     BOOLEAN                       Large
  )
{
  if (Action == ACTION_WINDOWS) {
    INT32 s = Large ? 72 : 24;
    INT32 g = Large ? 12 : 4;
    INT32 h = g / 2;
    TileRect (Buf, BufW, BufH, Cx - h - s, Cy - h - s, s, s, FgRgb);
    TileRect (Buf, BufW, BufH, Cx + h,     Cy - h - s, s, s, FgRgb);
    TileRect (Buf, BufW, BufH, Cx - h - s, Cy + h,     s, s, FgRgb);
    TileRect (Buf, BufW, BufH, Cx + h,     Cy + h,     s, s, FgRgb);
  } else if (Action == ACTION_ANDROID) {
    if (Large) {
      /* Classic clean Android droid scaled for 480x480 hero card */
      TileCircle (Buf, BufW, BufH, Cx, Cy - 14, 48, FgRgb);
      TileRect (Buf, BufW, BufH, Cx - 48, Cy - 14, 96, 52, BgRgb);
      TileRect (Buf, BufW, BufH, Cx - 48, Cy - 4, 96, 68, FgRgb);
      TileRoundBox (Buf, BufW, BufH, Cx - 48, Cy + 44, 96, 30, 12, 0, FgRgb, FgRgb);
      /* Antennae */
      TileRect (Buf, BufW, BufH, Cx - 28, Cy - 74, 8, 22, FgRgb);
      TileRect (Buf, BufW, BufH, Cx + 20, Cy - 74, 8, 22, FgRgb);
      /* Eyes */
      TileCircle (Buf, BufW, BufH, Cx - 20, Cy - 34, 6, BgRgb);
      TileCircle (Buf, BufW, BufH, Cx + 20, Cy - 34, 6, BgRgb);
      /* Arms */
      TileRoundBox (Buf, BufW, BufH, Cx - 72, Cy - 4, 18, 62, 9, 0, FgRgb, FgRgb);
      TileRoundBox (Buf, BufW, BufH, Cx + 54, Cy - 4, 18, 62, 9, 0, FgRgb, FgRgb);
      /* Legs */
      TileRoundBox (Buf, BufW, BufH, Cx - 32, Cy + 66, 20, 32, 8, 0, FgRgb, FgRgb);
      TileRoundBox (Buf, BufW, BufH, Cx + 12, Cy + 66, 20, 32, 8, 0, FgRgb, FgRgb);
    } else {
      TileCircle (Buf, BufW, BufH, Cx, Cy + 4, 20, FgRgb);
      TileRect (Buf, BufW, BufH, Cx - 20, Cy + 4, 40, 20, BgRgb);
      TileRect (Buf, BufW, BufH, Cx - 20, Cy + 6, 40, 16, FgRgb);
      TileRect (Buf, BufW, BufH, Cx - 13, Cy - 20, 4, 10, FgRgb);
      TileRect (Buf, BufW, BufH, Cx + 9,  Cy - 20, 4, 10, FgRgb);
      TileCircle (Buf, BufW, BufH, Cx - 8, Cy - 2, 3, BgRgb);
      TileCircle (Buf, BufW, BufH, Cx + 8, Cy - 2, 3, BgRgb);
    }
  } else if (Action == ACTION_RECOVERY) {
    /* Circular recovery arrow + center cross */
    TileRing (Buf, BufW, BufH, Cx, Cy, 26, 18, FgRgb);
    TileRect (Buf, BufW, BufH, Cx - 28, Cy - 6, 12, 12, BgRgb);
    TileRect (Buf, BufW, BufH, Cx - 5, Cy - 12, 10, 24, FgRgb);
    TileRect (Buf, BufW, BufH, Cx - 12, Cy - 5, 24, 10, FgRgb);
  } else if (Action == ACTION_FASTBOOT) {
    /* Terminal prompt box + >_ */
    TileRoundBox (Buf, BufW, BufH, Cx - 30, Cy - 22, 60, 44, 8, 3, BgRgb, FgRgb);
    TileText (Buf, BufW, BufH, Cx - 18, Cy - 19, ">_", 2, TRUE, FgRgb);
  } else if (Action == ACTION_UMS) {
    /* Drive + USB link bar */
    TileRoundBox (Buf, BufW, BufH, Cx - 28, Cy - 22, 56, 36, 8, 3, BgRgb, FgRgb);
    TileCircle (Buf, BufW, BufH, Cx + 14, Cy - 4, 4, FgRgb);
    TileRect (Buf, BufW, BufH, Cx - 18, Cy + 20, 36, 5, FgRgb);
    TileRect (Buf, BufW, BufH, Cx - 3, Cy + 12, 6, 12, FgRgb);
  } else {
    /* Power symbol */
    TileRing (Buf, BufW, BufH, Cx, Cy + 3, 24, 17, FgRgb);
    TileRect (Buf, BufW, BufH, Cx - 7, Cy - 24, 14, 18, BgRgb);
    TileRect (Buf, BufW, BufH, Cx - 3, Cy - 26, 6, 26, FgRgb);
  }
}

static VOID
InitUiContext (
  OUT XUN_UI_CTX *Ui
  )
{
  ZeroMemoryBytes (Ui, sizeof (*Ui));

  EFI_STATUS Status = gBS->LocateProtocol (&gLocalGopGuid, NULL, (VOID **)&Ui->Gop);
  if (EFI_ERROR (Status) || Ui->Gop == NULL || Ui->Gop->Mode == NULL || Ui->Gop->Mode->Info == NULL) {
    return;
  }

  Ui->FbW = Ui->Gop->Mode->Info->HorizontalResolution;
  Ui->FbH = Ui->Gop->Mode->Info->VerticalResolution;
  if (Ui->FbW < 960U || Ui->FbH < 1400U) {
    return;
  }

  Ui->CanvasW  = (Ui->FbW >= 1120U) ? 1008U : (Ui->FbW - 96U);
  Ui->CanvasX  = (Ui->FbW - Ui->CanvasW) / 2U;
  Ui->HeaderH  = 296U;
  Ui->HeroGap  = 48U;
  Ui->HeroW    = (Ui->CanvasW - Ui->HeroGap) / 2U;
  Ui->HeroH    = 460U;
  Ui->DockGap  = 24U;
  Ui->DockW    = (Ui->CanvasW - (3U * Ui->DockGap)) / 4U;
  Ui->DockBoxH = 152U;
  Ui->DockH    = 216U;

  UINT32 TotalContentH = Ui->HeaderH + 56U + Ui->HeroH + 76U + Ui->DockH + 190U;
  UINT32 TopMargin = (Ui->FbH > TotalContentH) ? ((Ui->FbH - TotalContentH) / 2U) : 60U;
  if (TopMargin > 120U) {
    TopMargin = 110U;
  }

  Ui->HeaderY = TopMargin;
  Ui->HeroY   = Ui->HeaderY + Ui->HeaderH + 56U;
  Ui->DockY   = Ui->HeroY + Ui->HeroH + 76U;
  Ui->ToastY  = Ui->DockY + Ui->DockH + 42U;
  Ui->FooterY = Ui->FbH - 144U;

  UINTN MaxTileH = 480U;
  Ui->TileBufBytes = (UINTN)Ui->CanvasW * MaxTileH * sizeof (EFI_GRAPHICS_OUTPUT_BLT_PIXEL);
  if (EFI_ERROR (AllocDmaPages (Ui->TileBufBytes, (VOID **)&Ui->TileBuf)) || Ui->TileBuf == NULL) {
    Ui->TileBuf = NULL;
    return;
  }

  Ui->GopReady = TRUE;
}

static VOID
DestroyUiContext (
  IN OUT XUN_UI_CTX *Ui
  )
{
  if (Ui->TileBuf != NULL) {
    FreeDmaPages (Ui->TileBuf, Ui->TileBufBytes);
    Ui->TileBuf = NULL;
  }
  Ui->GopReady = FALSE;
}

static VOID
RenderGopHeader (
  IN XUN_UI_CTX         *Ui,
  IN CONST XUN_DISK_CTX *Ctx
  )
{
  UINT32 W = Ui->CanvasW;
  UINT32 H = Ui->HeaderH;
  TileFill (Ui->TileBuf, W, H, COL_BG);

  CONST CHAR8 *Title = "ARS PROJECT";
  INT32 TitleW = (INT32)(AsciiStrLen8 (Title) * XUN_FONT_W * 4U);
  TileText (Ui->TileBuf, W, H, ((INT32)W - TitleW) / 2, 6, Title, 4, TRUE, COL_TEXT_PRI);

  CONST CHAR8 *Sub = "REDMI PAD SE  -  XUN  -  UEFI";
  INT32 SubW = (INT32)(AsciiStrLen8 (Sub) * XUN_FONT_W * 2U);
  TileText (Ui->TileBuf, W, H, ((INT32)W - SubW) / 2, 100, Sub, 2, FALSE, COL_TEXT_SUB);

  CONST CHAR8 *StatText;
  UINT32 DotRgb;
  if (!Ctx->Found) {
    StatText = "eMMC GPT NOT DETECTED";
    DotRgb   = COL_ERR_BORDER;
  } else if (Ctx->BootAGuidActive == Ctx->BootBGuidActive) {
    StatText = "GPT SLOT MISMATCH GUARD";
    DotRgb   = COL_ERR_BORDER;
  } else if (Ctx->BootAGuidActive) {
    StatText = "SLOT A ACTIVE (WINDOWS)";
    DotRgb   = COL_WIN_BLUE;
  } else {
    StatText = "SLOT B ACTIVE (ANDROID)";
    DotRgb   = COL_AND_GREEN;
  }

  /* Navigation instructions & active slot banner positioned prominently at top */
  INT32 BoxW = (INT32)W - 48;
  INT32 BoxH = 116;
  INT32 BoxX = 24;
  INT32 BoxY = 164;
  TileRoundBox (Ui->TileBuf, W, H, BoxX, BoxY, BoxW, BoxH, 20, 1, 0x0A0E13U, COL_BORDER);

  CONST CHAR8 *HintTop = "[VOL+] Prev   [VOL-] Next   [PWR] Select";
  INT32 HintW = (INT32)(AsciiStrLen8 (HintTop) * XUN_FONT_W * 2U);
  TileText (Ui->TileBuf, W, H, ((INT32)W - HintW) / 2, BoxY + 14, HintTop, 2, TRUE, COL_TEXT_PRI);

  INT32 StatW = (INT32)(AsciiStrLen8 (StatText) * XUN_FONT_W * 2U);
  INT32 StatTotalW = 24 + StatW;
  INT32 StatStartX = ((INT32)W - StatTotalW) / 2;
  TileCircle (Ui->TileBuf, W, H, StatStartX + 6, BoxY + 80, 7, DotRgb);
  TileText (Ui->TileBuf, W, H, StatStartX + 24, BoxY + 62, StatText, 2, FALSE, COL_TEXT_DIM);

  Ui->Gop->Blt (
             Ui->Gop,
             Ui->TileBuf,
             EfiBltBufferToVideo,
             0,
             0,
             Ui->CanvasX,
             Ui->HeaderY,
             W,
             H,
             0
             );
}

static VOID
RenderGopHeroCard (
  IN XUN_UI_CTX *Ui,
  IN UINTN      Index,
  IN BOOLEAN    Selected
  )
{
  CONST XUN_CARD_META *Meta = &mCardMeta[Index];
  UINT32 W = Ui->HeroW;
  UINT32 H = Ui->HeroH;
  TileFill (Ui->TileBuf, W, H, COL_BG);

  UINT32 Fill   = Selected ? COL_SURFACE_SEL : COL_SURFACE;
  UINT32 Border = Selected ? Meta->AccentRgb : COL_BORDER;
  INT32  BWidth = Selected ? 4 : 2;

  TileRoundBox (Ui->TileBuf, W, H, 0, 0, (INT32)W, (INT32)H, 34, BWidth, Fill, Border);

  DrawVectorGlyph (Ui->TileBuf, W, H, (INT32)W / 2, 168, (MENU_ACTION)Index, Meta->AccentRgb, Fill, TRUE);

  INT32 TitleW = (INT32)(AsciiStrLen8 (Meta->Title) * XUN_FONT_W * 3U);
  TileText (
    Ui->TileBuf,
    W,
    H,
    ((INT32)W - TitleW) / 2,
    298,
    Meta->Title,
    3,
    TRUE,
    Selected ? COL_TEXT_PRI : COL_TEXT_DIM
    );

  INT32 SubW = (INT32)(AsciiStrLen8 (Meta->Sub) * XUN_FONT_W * 2U);
  TileText (
    Ui->TileBuf,
    W,
    H,
    ((INT32)W - SubW) / 2,
    376,
    Meta->Sub,
    2,
    FALSE,
    Selected ? COL_TEXT_DIM : COL_TEXT_SUB
    );

  UINTN DestX = Ui->CanvasX + ((Index == ACTION_ANDROID) ? (Ui->HeroW + Ui->HeroGap) : 0U);
  Ui->Gop->Blt (
             Ui->Gop,
             Ui->TileBuf,
             EfiBltBufferToVideo,
             0,
             0,
             DestX,
             Ui->HeroY,
             W,
             H,
             0
             );
}

static VOID
RenderGopDockItem (
  IN XUN_UI_CTX *Ui,
  IN UINTN      Index,
  IN BOOLEAN    Selected
  )
{
  CONST XUN_CARD_META *Meta = &mCardMeta[Index];
  UINT32 W = Ui->DockW;
  UINT32 H = Ui->DockH;
  TileFill (Ui->TileBuf, W, H, COL_BG);

  BOOLEAN IsPwr  = (Index == ACTION_SHUTDOWN);
  UINT32 Fill    = Selected ? (IsPwr ? 0x2B1418U : COL_DOCK_SEL) : (IsPwr ? COL_DOCK_PWR : COL_DOCK);
  UINT32 Border  = Selected ? Meta->AccentRgb : (IsPwr ? COL_BORDER_PWR : COL_BORDER);
  INT32  BWidth  = Selected ? 3 : 1;
  UINT32 IconCol = (Selected || IsPwr) ? Meta->AccentRgb : COL_TEXT_DIM;

  TileRoundBox (Ui->TileBuf, W, H, 0, 0, (INT32)W, (INT32)Ui->DockBoxH, 24, BWidth, Fill, Border);
  DrawVectorGlyph (Ui->TileBuf, W, H, (INT32)W / 2, (INT32)Ui->DockBoxH / 2, (MENU_ACTION)Index, IconCol, Fill, FALSE);

  INT32 LblW = (INT32)(AsciiStrLen8 (Meta->DockLabel) * XUN_FONT_W * 2U);
  INT32 LblX = ((INT32)W - LblW) / 2;
  if (LblX < 0) {
    LblX = 0;
  }
  TileText (
    Ui->TileBuf,
    W,
    H,
    LblX,
    (INT32)Ui->DockBoxH + 18,
    Meta->DockLabel,
    2,
    Selected,
    Selected ? COL_TEXT_PRI : (IsPwr ? Meta->AccentRgb : COL_TEXT_DIM)
    );

  UINTN SlotIdx = Index - ACTION_RECOVERY;
  UINTN DestX = Ui->CanvasX + (SlotIdx * (Ui->DockW + Ui->DockGap));
  Ui->Gop->Blt (
             Ui->Gop,
             Ui->TileBuf,
             EfiBltBufferToVideo,
             0,
             0,
             DestX,
             Ui->DockY,
             W,
             H,
             0
             );
}

static VOID
RenderGopOption (
  IN XUN_UI_CTX *Ui,
  IN UINTN      Index,
  IN BOOLEAN    Selected
  )
{
  if (Index <= ACTION_ANDROID) {
    RenderGopHeroCard (Ui, Index, Selected);
  } else {
    RenderGopDockItem (Ui, Index, Selected);
  }
}

static VOID
RenderGopFooter (
  IN XUN_UI_CTX *Ui,
  IN BOOLEAN    CountdownActive,
  IN UINT32     RemainingMs,
  IN UINTN      Selected
  )
{
  UINT32 W = Ui->CanvasW;
  UINT32 H = 104U;
  CHAR8  Buf[96];
  UINTN  pos = 0;
  UINT32 TextCol = COL_TEXT_DIM;
  TileFill (Ui->TileBuf, W, H, COL_BG);

  if (CountdownActive) {
    UINT32 RemainingSec = (RemainingMs + 999U) / 1000U;
    CONST CHAR8 *Pfx = "Auto-booting Windows 11 in ";
    CONST CHAR8 *Sfx = "s";
    for (UINTN i = 0; Pfx[i] != '\0'; i++) Buf[pos++] = Pfx[i];
    if (RemainingSec >= 10U) {
      Buf[pos++] = (CHAR8)('0' + (RemainingSec / 10U));
      Buf[pos++] = (CHAR8)('0' + (RemainingSec % 10U));
    } else {
      Buf[pos++] = (CHAR8)('0' + RemainingSec);
    }
    for (UINTN i = 0; Sfx[i] != '\0'; i++) Buf[pos++] = Sfx[i];
    Buf[pos] = '\0';
  } else {
    CONST XUN_CARD_META *Meta = &mCardMeta[Selected];
    CONST CHAR8 *Pfx = "Selected: ";
    CONST CHAR8 *Sfx = "  -  Press [PWR] to run";
    for (UINTN i = 0; Pfx[i] != '\0'; i++) Buf[pos++] = Pfx[i];
    for (UINTN i = 0; Meta->Title[i] != '\0'; i++) Buf[pos++] = Meta->Title[i];
    for (UINTN i = 0; Sfx[i] != '\0'; i++) Buf[pos++] = Sfx[i];
    Buf[pos] = '\0';
    TextCol = Meta->AccentRgb;
  }

  INT32 TxtW = (INT32)(AsciiStrLen8 (Buf) * XUN_FONT_W * 2U);
  TileText (Ui->TileBuf, W, H, ((INT32)W - TxtW) / 2, 10, Buf, 2, FALSE, TextCol);

  /* Countdown progress track & bar at the bottom */
  INT32 BarW = (INT32)W - 48;
  INT32 BarX = 24;
  INT32 BarY = 64;
  INT32 BarH = 8;
  TileRoundBox (Ui->TileBuf, W, H, BarX, BarY, BarW, BarH, 4, 0, COL_TRACK, COL_TRACK);
  if (CountdownActive && RemainingMs > 0U) {
    INT32 FillW = (INT32)(((UINT64)BarW * (UINT64)RemainingMs) / 10000ULL);
    if (FillW < 8) {
      FillW = 8;
    }
    if (FillW > BarW) {
      FillW = BarW;
    }
    TileRoundBox (Ui->TileBuf, W, H, BarX, BarY, FillW, BarH, 4, 0, COL_WIN_BLUE, COL_WIN_BLUE);
  }

  Ui->Gop->Blt (
             Ui->Gop,
             Ui->TileBuf,
             EfiBltBufferToVideo,
             0,
             0,
             Ui->CanvasX,
             Ui->FooterY,
             W,
             H,
             0
             );
}

static VOID
RenderGopToast (
  IN XUN_UI_CTX  *Ui,
  IN CONST CHAR8 *Msg,
  IN BOOLEAN     IsError
  )
{
  if (!Ui->GopReady) {
    return;
  }

  UINT32 W = Ui->CanvasW;
  UINT32 H = 84U;
  TileFill (Ui->TileBuf, W, H, COL_BG);

  if (Msg != NULL) {
    UINT32 Fill   = IsError ? COL_ERR_BG : COL_SURFACE_SEL;
    UINT32 Border = IsError ? COL_ERR_BORDER : COL_WIN_BLUE;
    TileRoundBox (Ui->TileBuf, W, H, 0, 0, (INT32)W, (INT32)H, 16, 2, Fill, Border);
    INT32 MsgW = (INT32)(AsciiStrLen8 (Msg) * XUN_FONT_W * 2U);
    INT32 TxtX = ((INT32)W - MsgW) / 2;
    if (TxtX < 24) {
      TxtX = 24;
    }
    TileText (Ui->TileBuf, W, H, TxtX, 23, Msg, 2, IsError, COL_TEXT_PRI);
  }

  Ui->Gop->Blt (
             Ui->Gop,
             Ui->TileBuf,
             EfiBltBufferToVideo,
             0,
             0,
             Ui->CanvasX,
             Ui->ToastY,
             W,
             H,
             0
             );
}

static VOID
DrawFullMenu (
  IN XUN_UI_CTX          *Ui,
  IN UINTN               Selected,
  IN CONST XUN_DISK_CTX  *Ctx
  )
{
  if (Ui->GopReady) {
    EFI_GRAPHICS_OUTPUT_BLT_PIXEL BgPx = RgbPixel (COL_BG);
    Ui->Gop->Blt (Ui->Gop, &BgPx, EfiBltVideoFill, 0, 0, 0, 0, Ui->FbW, Ui->FbH, 0);
    RenderGopHeader (Ui, Ctx);
    for (UINTN i = 0; i < ACTION_COUNT; i++) {
      RenderGopOption (Ui, i, (i == Selected));
    }
    RenderGopFooter (Ui, TRUE, 10000U, Selected);
    return;
  }

  gOut->SetAttribute (gOut, EFI_WHITE | EFI_BACKGROUND_BLACK);
  gOut->ClearScreen (gOut);
  gOut->SetAttribute (gOut, EFI_LIGHTCYAN | EFI_BACKGROUND_BLACK);
  PrintLine (L"  ARS PROJECT - XUN DUAL BOOT");
  PrintLine (L"  [Vol+] Prev  [Vol-] Next  [Power] Boot");
  PrintLine (L"");
  for (UINTN i = 0; i < ACTION_COUNT; i++) {
    if (i == Selected) {
      gOut->SetAttribute (gOut, EFI_BLACK | EFI_BACKGROUND_LIGHTGRAY);
      gOut->OutputString (gOut, L" > ");
      gOut->OutputString (gOut, (CHAR16 *)mMenuLabels[i]);
      gOut->SetAttribute (gOut, EFI_LIGHTGRAY | EFI_BACKGROUND_BLACK);
      PrintLine (L"");
    } else {
      gOut->SetAttribute (gOut, EFI_LIGHTGRAY | EFI_BACKGROUND_BLACK);
      gOut->OutputString (gOut, L"   ");
      PrintLine (mMenuLabels[i]);
    }
  }
}

static VOID
UpdateSelection (
  IN XUN_UI_CTX          *Ui,
  IN UINTN               OldSel,
  IN UINTN               NewSel,
  IN CONST XUN_DISK_CTX  *Ctx
  )
{
  if (Ui->GopReady) {
    RenderGopOption (Ui, OldSel, FALSE);
    RenderGopOption (Ui, NewSel, TRUE);
    RenderGopFooter (Ui, FALSE, 0U, NewSel);
    return;
  }
  DrawFullMenu (Ui, NewSel, Ctx);
}

static VOID
EFIAPI
DummyUsbNotify (
  IN EFI_EVENT Event,
  IN VOID      *Context
  )
{
  (VOID)Event;
  (VOID)Context;
}

static VOID
AppendAscii (
  IN OUT CHAR8       *Dst,
  IN OUT UINTN       *Pos,
  IN     UINTN       MaxLen,
  IN     CONST CHAR8 *Src
  )
{
  while (*Src != '\0' && (*Pos + 1U) < MaxLen) {
    Dst[(*Pos)++] = *Src++;
  }
  Dst[*Pos] = '\0';
}

static VOID
AppendHexU64 (
  IN OUT CHAR8  *Dst,
  IN OUT UINTN  *Pos,
  IN     UINTN  MaxLen,
  IN     UINT64 Val
  )
{
  AppendAscii (Dst, Pos, MaxLen, "0x");
  BOOLEAN Started = FALSE;
  for (INTN shift = 60; shift >= 0; shift -= 4) {
    UINT8 Nib = (UINT8)((Val >> shift) & 0xFU);
    if (Nib != 0U || Started || shift == 0) {
      Started = TRUE;
      if ((*Pos + 1U) < MaxLen) {
        Dst[(*Pos)++] = (Nib < 10U) ? (CHAR8)('0' + Nib) : (CHAR8)('A' + (Nib - 10U));
      }
    }
  }
  Dst[*Pos] = '\0';
}

static VOID
ExecuteUmsAction (
  IN XUN_UI_CTX   *Ui,
  IN XUN_DISK_CTX *Ctx
  )
{
  VOID                 *UsbfnDummy = NULL;
  XUN_USB_MSD_PROTOCOL *UsbMsd     = NULL;
  EFI_INPUT_KEY         Key;
  CHAR8                 Msg[128];
  UINTN                 Pos;

  if (!Ctx->Found || Ctx->BlockIo == NULL) {
    if (Ui->GopReady) {
      RenderGopToast (Ui, "UMS error: eMMC BlockIo not found", TRUE);
    } else {
      PrintLine (L"UMS error: eMMC BlockIo not found");
    }
    WaitForAnyKey ();
    return;
  }

  if (Ui->GopReady) {
    RenderGopToast (Ui, "Initializing USB Mass Storage...", FALSE);
  } else {
    PrintLine (L"Initializing USB Mass Storage...");
  }

  EFI_STATUS FnStatus = gBS->LocateProtocol (&gLocalUsbfnIoGuid, NULL, &UsbfnDummy);
  if (FnStatus == EFI_NOT_FOUND) {
    EFI_EVENT UsbInitEvent = NULL;
    if (!EFI_ERROR (gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, DummyUsbNotify, NULL, &gLocalUsbCtrlInitGuid, &UsbInitEvent))) {
      gBS->SignalEvent (UsbInitEvent);
      gBS->CloseEvent (UsbInitEvent);
      gBS->Stall (200U * 1000U);
      FnStatus = gBS->LocateProtocol (&gLocalUsbfnIoGuid, NULL, &UsbfnDummy);
    }
  }

  /* Read-only connection status check (calling StartController tears down UsbfnIo) */
  XUN_QCOM_USB_CONFIG_PROTOCOL *UsbConfig = NULL;
  EFI_STATUS CfgLoc   = gBS->LocateProtocol (&gLocalQcomUsbConfigGuid, NULL, (VOID **)&UsbConfig);
  BOOLEAN    UsbConn  = FALSE;
  if (!EFI_ERROR (CfgLoc) && UsbConfig != NULL && UsbConfig->GetUsbFnConnStatus != NULL) {
    (VOID)UsbConfig->GetUsbFnConnStatus (UsbConfig, 0U, &UsbConn);
  }

  EFI_STATUS Status = gBS->LocateProtocol (&gLocalUsbMsdGuid, NULL, (VOID **)&UsbMsd);
  if (EFI_ERROR (Status) || UsbMsd == NULL) {
    Pos = 0;
    AppendAscii (Msg, &Pos, sizeof (Msg), "UMS err UsbMsd=");
    AppendHexU64 (Msg, &Pos, sizeof (Msg), (UINT64)Status);
    AppendAscii (Msg, &Pos, sizeof (Msg), " Fn=");
    AppendHexU64 (Msg, &Pos, sizeof (Msg), (UINT64)FnStatus);
    if (Ui->GopReady) {
      RenderGopToast (Ui, Msg, TRUE);
    } else {
      PrintStatusError (L"Locate UsbMsd failed", Status);
    }
    WaitForAnyKey ();
    return;
  }

  UINT8 MaxLun = 1;
  (VOID)UsbMsd->QueryMaxLun (UsbMsd, &MaxLun);

  Status = UsbMsd->AssignBlkIoHandle (UsbMsd, Ctx->BlockIo, 0);
  if (EFI_ERROR (Status)) {
    Pos = 0;
    AppendAscii (Msg, &Pos, sizeof (Msg), "UMS err AssignLUN=");
    AppendHexU64 (Msg, &Pos, sizeof (Msg), (UINT64)Status);
    if (Ui->GopReady) {
      RenderGopToast (Ui, Msg, TRUE);
    } else {
      PrintStatusError (L"AssignBlkIo failed", Status);
    }
    WaitForAnyKey ();
    return;
  }

  Status = UsbMsd->StartDevice (UsbMsd);
  if (Status == EFI_NOT_READY) {
    gBS->Stall (250U * 1000U);
    Status = UsbMsd->StartDevice (UsbMsd);
  }
  if (EFI_ERROR (Status)) {
    (VOID)UsbMsd->AssignBlkIoHandle (UsbMsd, NULL, 0);
    Pos = 0;
    AppendAscii (Msg, &Pos, sizeof (Msg), "UMS err StartDev=");
    AppendHexU64 (Msg, &Pos, sizeof (Msg), (UINT64)Status);
    AppendAscii (Msg, &Pos, sizeof (Msg), " Fn=");
    AppendHexU64 (Msg, &Pos, sizeof (Msg), (UINT64)FnStatus);
    if (Ui->GopReady) {
      RenderGopToast (Ui, Msg, TRUE);
    } else {
      PrintStatusError (L"StartDevice failed", Status);
    }
    WaitForAnyKey ();
    return;
  }

  while (PollKey (&Key)) {
  }

  Pos = 0;
  AppendAscii (Msg, &Pos, sizeof (Msg), "UMS ACTIVE Fn=");
  AppendHexU64 (Msg, &Pos, sizeof (Msg), (UINT64)FnStatus);
  AppendAscii (Msg, &Pos, sizeof (Msg), UsbConn ? " Conn=1" : " Conn=0");
  AppendAscii (Msg, &Pos, sizeof (Msg), " - [VOL+ x3] Reboot");
  if (Ui->GopReady) {
    RenderGopToast (Ui, Msg, FALSE);
  } else {
    PrintLine (L"UMS ACTIVE - Press [Vol+] 3 times to stop and reboot");
  }

  EFI_STATUS LastEv = EFI_SUCCESS;
  BOOLEAN    EvShown = FALSE;
  UINTN      VolUpCount = 0;

  (VOID)gBS->SetWatchdogTimer (0, 0, 0, NULL);

  while (TRUE) {
    Status = UsbMsd->EventHandler (UsbMsd);
    if (EFI_ERROR (Status) && !EvShown && Status != LastEv) {
      LastEv  = Status;
      EvShown = TRUE;
      Pos = 0;
      AppendAscii (Msg, &Pos, sizeof (Msg), "UMS ACTIVE Ev=");
      AppendHexU64 (Msg, &Pos, sizeof (Msg), (UINT64)Status);
      AppendAscii (Msg, &Pos, sizeof (Msg), " - [VOL+ x3] Stop");
      if (Ui->GopReady) {
        RenderGopToast (Ui, Msg, FALSE);
      }
    }
    if (PollKey (&Key)) {
      if (Key.ScanCode == SCAN_UP) {
        VolUpCount++;
        if (VolUpCount >= 3U) {
          break;
        }
        if (Ui->GopReady) {
          RenderGopToast (Ui, (VolUpCount == 1U) ? "UMS: Press [VOL+] 2 more times to reboot" : "UMS: Press [VOL+] 1 more time to reboot", FALSE);
        }
      } else {
        VolUpCount = 0;
      }
    }
  }

  (VOID)UsbMsd->StopDevice (UsbMsd);
  (VOID)UsbMsd->AssignBlkIoHandle (UsbMsd, NULL, 0);
  (VOID)Ctx->BlockIo->FlushBlocks (Ctx->BlockIo);
  if (Ui->GopReady) {
    RenderGopToast (Ui, "UMS Stopped - Rebooting cleanly...", FALSE);
  }
  CloseInternalEmmc (Ctx);
  gBS->Stall (300U * 1000U);
  gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);
}

static VOID
ExecuteAction (
  IN EFI_HANDLE   ImageHandle,
  IN XUN_UI_CTX   *Ui,
  IN XUN_DISK_CTX *Ctx,
  IN MENU_ACTION  Action
  )
{
  EFI_STATUS Status;

  if (Action == ACTION_UMS) {
    ExecuteUmsAction (Ui, Ctx);
    return;
  }

  if (Action == ACTION_WINDOWS) {
    CONST CHAR16 *Path = WINDOWS_BOOTMGFW_PATH;
    if (Ctx->Found && ((Ctx->BootAAttrByte & 0x40U) == 0U || !Ctx->BootAGuidActive)) {
      (VOID)SwitchGptActiveSlot (Ctx, L'a');
    }
    if (Ui->GopReady) {
      RenderGopToast (Ui, "Booting Windows 11...", FALSE);
    } else {
      gOut->SetAttribute (gOut, EFI_LIGHTGRAY | EFI_BACKGROUND_BLACK);
      gOut->OutputString (gOut, L"\r\nBooting ");
      PrintLine (Path);
    }
    CloseInternalEmmc (Ctx);
    /* Clear Dual Boot UI completely before Windows/EFI boots so menu text never overlaps boot spinner. */
    if (Ui->GopReady) {
      EFI_GRAPHICS_OUTPUT_BLT_PIXEL BlackPx = RgbPixel (0x000000U);
      Ui->Gop->Blt (Ui->Gop, &BlackPx, EfiBltVideoFill, 0, 0, 0, 0, Ui->FbW, Ui->FbH, 0);
    }
    gOut->ClearScreen (gOut);
    Status = ChainloadOnSameVolume (ImageHandle, Path);
    if (Ui->GopReady) {
      RenderGopToast (Ui, "Chainload failed - press any key", TRUE);
    } else {
      PrintStatusError (L"Chainload failed", Status);
    }
    WaitForAnyKey ();
    OpenInternalEmmc (Ctx);
    return;
  }

  if (Action == ACTION_SHUTDOWN) {
    CloseInternalEmmc (Ctx);
    gRT->ResetSystem (EfiResetShutdown, EFI_SUCCESS, 0, NULL);
    return;
  }

  if (!Ctx->Found) {
    if (Ui->GopReady) {
      RenderGopToast (Ui, "Internal eMMC GPT not detected", TRUE);
    } else {
      PrintStatusError (L"Internal eMMC GPT not found", EFI_NOT_FOUND);
    }
    WaitForAnyKey ();
    return;
  }

  if (Action == ACTION_FASTBOOT) {
    if (Ui->GopReady) {
      RenderGopToast (Ui, "Rebooting to Fastboot...", FALSE);
    } else {
      PrintLine (L"\r\nRebooting to Fastboot...");
    }
    Status = WriteMiscCommand (Ctx, "bootonce-bootloader", NULL);
    if (EFI_ERROR (Status)) {
      if (Ui->GopReady) {
        RenderGopToast (Ui, "Failed writing misc partition", TRUE);
      } else {
        PrintStatusError (L"Failed writing misc", Status);
      }
      WaitForAnyKey ();
      return;
    }
    CloseInternalEmmc (Ctx);
    gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);
    return;
  }

  /* Android or PBRP Recovery on Slot B */
  if (Ui->GopReady) {
    RenderGopToast (Ui, (Action == ACTION_RECOVERY) ? "Switching to Slot B (Recovery)..." : "Switching to Slot B (Android)...", FALSE);
  } else {
    PrintLine (L"\r\nSwitching to Slot B...");
  }

  Status = SwitchGptActiveSlot (Ctx, L'b');
  if (EFI_ERROR (Status)) {
    if (Ui->GopReady) {
      RenderGopToast (Ui, "GPT switch aborted safely - press any key", TRUE);
    } else {
      PrintStatusError (L"GPT switch aborted safely", Status);
    }
    WaitForAnyKey ();
    CloseInternalEmmc (Ctx);
    OpenInternalEmmc (Ctx);
    return;
  }

  if (Action == ACTION_RECOVERY) {
    Status = WriteMiscCommand (Ctx, "boot-recovery", "recovery\n");
  } else {
    Status = WriteMiscCommand (Ctx, NULL, NULL);
  }
  if (EFI_ERROR (Status)) {
    if (Ui->GopReady) {
      RenderGopToast (Ui, "Failed updating misc - press any key", TRUE);
    } else {
      PrintStatusError (L"Failed updating misc", Status);
    }
    WaitForAnyKey ();
    return;
  }

  CloseInternalEmmc (Ctx);
  gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);
}

EFI_STATUS
EFIAPI
EfiMain (
  IN EFI_HANDLE       ImageHandle,
  IN EFI_SYSTEM_TABLE *SystemTable
  )
{
  EFI_INPUT_KEY Key;

  gBS  = SystemTable->BootServices;
  gRT  = SystemTable->RuntimeServices;
  gOut = SystemTable->ConOut;
  gIn  = SystemTable->ConIn;

  (VOID)gBS->SetWatchdogTimer (0, 0, 0, NULL);
  gOut->EnableCursor (gOut, FALSE);

  /* Brief settle + drain any held hardware button repeat from power-on */
  gBS->Stall (STARTUP_DRAIN_MS * 1000U);
  while (PollKey (&Key)) {
  }

  XUN_DISK_CTX DiskCtx;
  OpenInternalEmmc (&DiskCtx);

  XUN_UI_CTX Ui;
  InitUiContext (&Ui);

  UINTN   Selected        = ACTION_WINDOWS;
  BOOLEAN CountdownActive = TRUE;
  UINT32  CountdownMs     = 10000U;
  UINT32  LastTickBucket  = CountdownMs / 120U;
  DrawFullMenu (&Ui, Selected, &DiskCtx);

  while (TRUE) {
    if (!PollKey (&Key)) {
      gBS->Stall (POLL_INTERVAL_MS * 1000U);
      if (CountdownActive) {
        if (CountdownMs <= POLL_INTERVAL_MS) {
          CountdownActive = FALSE;
          ExecuteAction (ImageHandle, &Ui, &DiskCtx, ACTION_WINDOWS);
          DrawFullMenu (&Ui, Selected, &DiskCtx);
          if (Ui.GopReady) {
            RenderGopFooter (&Ui, FALSE, 0U, Selected);
          }
        } else {
          CountdownMs -= POLL_INTERVAL_MS;
          UINT32 Bucket = CountdownMs / 120U;
          if (Bucket != LastTickBucket) {
            LastTickBucket = Bucket;
            if (Ui.GopReady) {
              RenderGopFooter (&Ui, TRUE, CountdownMs, Selected);
            }
          }
        }
      }
      continue;
    }

    if (CountdownActive) {
      CountdownActive = FALSE;
      if (Ui.GopReady) {
        RenderGopFooter (&Ui, FALSE, 0U, Selected);
      }
    }

    if (Key.ScanCode == SCAN_UP) {
      UINTN Next = (Selected == 0) ? (ACTION_COUNT - 1U) : (Selected - 1U);
      UpdateSelection (&Ui, Selected, Next, &DiskCtx);
      Selected = Next;
    } else if (Key.ScanCode == SCAN_DOWN) {
      UINTN Next = (Selected + 1U) % ACTION_COUNT;
      UpdateSelection (&Ui, Selected, Next, &DiskCtx);
      Selected = Next;
    } else if (IsSelectKey (&Key)) {
      ExecuteAction (ImageHandle, &Ui, &DiskCtx, (MENU_ACTION)Selected);
      DrawFullMenu (&Ui, Selected, &DiskCtx);
      if (Ui.GopReady) {
        RenderGopFooter (&Ui, FALSE, 0U, Selected);
      }
    }
  }

  DestroyUiContext (&Ui);
  CloseInternalEmmc (&DiskCtx);
  return EFI_SUCCESS;
}
