/*
 * XunButtons - Power, Vol+/-, and Hall lid keys of Redmi Pad SE (xun, SM6225)
 * as HID.
 *
 * Power and Vol- are PM6125 PON inputs (KPDPWR, RESIN): PON INT_RT_STS (SID 0,
 * 0x810), bit0 KPDPWR, bit1 RESIN. Vol+ is PM6125 GPIO5 (stock DT
 * gpio_keys/vol_up, active low, pull-up): GPIO5 RT_STS (SID 0, 0xC410) bit0 =
 * input level. Hall cover sensor (dtbo_b.img hall_key) is TLMM GPIO 66 WEST
 * (0x00542000, active low, pull-up). Reports: Power/Sleep -> Generic Desktop
 * System Control (Report 1), Vol+/Vol-   -> Consumer Volume Increment/Decrement
 * (Report 2).
 */
#include "driver.h"
#include "../common/xun_accel.h"

#define SPMI_CORE_BASE 0x01C40000ULL
#define SPMI_CORE_SIZE 0x1100
#define SPMI_APID_MAP 0x900
#define SPMI_OBSRVR_BASE 0x03E00000ULL
#define SPMI_OBS_STRIDE 0x80ULL

#define ARB_CMD 0x00
#define ARB_STATUS 0x08
#define ARB_RDATA0 0x18
#define ARB_DONE (1u << 0)
#define ARB_ERR (7u << 1)

#define PON_PPID 0x0008
#define PON_INT_RT_STS 0x10
#define RT_KPDPWR (1u << 0)
#define RT_RESIN (1u << 1)

#define GPIO5_PPID 0x00C4
#define GPIO_RT_STS 0x10

#define TLMM_HALL_PA (0x00400000ULL + 0x00100000ULL + 66ULL * 0x1000ULL)
#define TLMM_IO 0x4

#define POLL_MS 30

static BOOLEAN IsPanelOff(VOID) {
  ULONG val = 0;
  RTL_QUERY_REGISTRY_TABLE q[2];
  RtlZeroMemory(q, sizeof(q));
  q[0].Flags = RTL_QUERY_REGISTRY_DIRECT;
  q[0].Name = L"XunPanelOff";
  q[0].EntryContext = &val;
  q[0].DefaultType = REG_DWORD;
  q[0].DefaultData = &val;
  q[0].DefaultLength = sizeof(val);
  RtlQueryRegistryValues(RTL_REGISTRY_ABSOLUTE,
                         L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Control",
                         q, NULL, NULL);
  return val != 0;
}

static VOID SetPanelOff(BOOLEAN Off) {
  ULONG val = Off ? 1u : 0u;
  (VOID)RtlWriteRegistryValue(
      RTL_REGISTRY_ABSOLUTE,
      L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Control",
      L"XunPanelOff", REG_DWORD, &val, sizeof(val));
}

static BOOLEAN PwrOffExists(VOID) {
  UNICODE_STRING name;
  OBJECT_ATTRIBUTES oa;
  IO_STATUS_BLOCK iosb;
  HANDLE h = NULL;
  NTSTATUS st;
  RtlInitUnicodeString(&name, L"\\??\\C:\\xun\\pwr.off");
  InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                             NULL, NULL);
  st = ZwCreateFile(&h, FILE_READ_ATTRIBUTES, &oa, &iosb, NULL,
                    FILE_ATTRIBUTE_NORMAL,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    FILE_OPEN, FILE_NON_DIRECTORY_FILE, NULL, 0);
  if (NT_SUCCESS(st)) {
    ZwClose(h);
    return TRUE;
  }
  return FALSE;
}

typedef struct _DEVICE_CONTEXT {
  WDFDEVICE Device;
  VHFHANDLE Vhf;
  volatile UCHAR *Obs;
  volatile UCHAR *GpioObs;
  volatile UCHAR *HallGpio; /* TLMM GPIO 66 WEST (hall_key), active low */
  BOOLEAN VolUpSeenHigh;
  BOOLEAN HallEnabled;
  BOOLEAN HallSeenHigh;
  BOOLEAN LastHallClosed;
  UCHAR LastVol;
  UCHAR PendingVol;
  UCHAR VolDebounce;
  BOOLEAN HwReady;
  PKTHREAD Thread;
  KEVENT StopEvent;
  UCHAR LastRt;
  UCHAR PwrDebounce;
  BOOLEAN PwrReported;
  ULONG PwrHoldTicks;
  BOOLEAN PwrLongSent;
  PCALLBACK_OBJECT AccelCbObj;
  PVOID AccelCbReg;
  UCHAR SensorReportState;
  UCHAR SensorPowerState;
  ULONG SensorInterval;
  USHORT SensorSensitivity;
  SHORT LastAxMg, LastAyMg, LastAzMg;
} DEVICE_CONTEXT, *PDEVICE_CONTEXT;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(DEVICE_CONTEXT, DeviceGetContext)

DRIVER_INITIALIZE DriverEntry;
static EVT_WDF_DRIVER_UNLOAD EvtDriverUnload;
static volatile LONG g_DeviceCount;
static EVT_WDF_DRIVER_DEVICE_ADD EvtDeviceAdd;
static EVT_WDF_DEVICE_PREPARE_HARDWARE EvtPrepareHardware;
static EVT_WDF_DEVICE_RELEASE_HARDWARE EvtReleaseHardware;
static EVT_WDF_DEVICE_D0_ENTRY EvtD0Entry;
static EVT_WDF_DEVICE_D0_EXIT EvtD0Exit;

/* Report 1: bit0 System Power Down, bit1 System Sleep (Hall lid). Report 2:
 * Volume Increment/Decrement. */
static const UCHAR g_ReportDescriptor[] = {
    0x05, 0x01, /* Usage Page (Generic Desktop) */
    0x09, 0x80, /* Usage (System Control) */
    0xA1, 0x01, /* Collection (Application) */
    0x85, 0x01, /*   Report ID 1 */
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95,
    0x02, 0x09, 0x81,                         /*   Usage (System Power Down) */
    0x09, 0x82,                               /*   Usage (System Sleep)      */
    0x81, 0x02,                               /*   Input (Data,Var,Abs)      */
    0x95, 0x06, 0x81, 0x03, 0xC0, 0x05, 0x0C, /* Usage Page (Consumer) */
    0x09, 0x01,                               /* Usage (Consumer Control) */
    0xA1, 0x01, 0x85, 0x02,                   /*   Report ID 2 */
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95,
    0x02, 0x09, 0xE9, /*   Volume Increment */
    0x09, 0xEA,       /*   Volume Decrement */
    0x81, 0x02, 0x95, 0x06, 0x81, 0x03, 0xC0,
    0x05, 0x01,       /* Usage Page (Generic Desktop) */
    0x09, 0x06,       /* Usage (Keyboard) */
    0xA1, 0x01,       /* Collection (Application) */
    0x85, 0x03,       /*   Report ID 3 */
    0x05, 0x07,       /*   Usage Page (Keyboard/Keypad) */
    0x19, 0xE0, 0x29, 0xE7, /* Modifiers */
    0x15, 0x00, 0x25, 0x01,
    0x75, 0x01, 0x95, 0x08,
    0x81, 0x02,       /*   Input (Data,Var,Abs) */
    0x95, 0x01, 0x75, 0x08, 0x81, 0x01, /* Reserved byte */
    0x19, 0x00, 0x29, 0xE7, /* Key array (1 key) */
    0x15, 0x00, 0x26, 0xE7, 0x00,
    0x75, 0x08, 0x95, 0x01,
    0x81, 0x00,       /*   Input (Data,Array) */
    0xC0,
    /* Report ID 4: HID Sensor Accelerometer 3D (Usage Page 0x20, Usage 0x73) */
    0x05, 0x20,       /* Usage Page (Sensor) */
    0x09, 0x73,       /* Usage (Motion: Accelerometer 3D) */
    0xA1, 0x01,       /* Collection (Application) */
    0x85, 0x04,       /*   Report ID 4 */
    /* Feature Report (9 bytes): ReportingState(1), PowerState(1), SensorState(1), ReportInterval(4), ChangeSens(2) */
    0x0A, 0x16, 0x03, /*   Usage (Property: Reporting State) */
    0xA1, 0x02,       /*   Collection (Logical) */
    0x0A, 0x40, 0x08, /*     Usage (No Events) */
    0x0A, 0x41, 0x08, /*     Usage (All Events) */
    0x0A, 0x42, 0x08, /*     Usage (Threshold Events) */
    0x0A, 0x43, 0x08, /*     Usage (Wake On No Events) */
    0x0A, 0x44, 0x08, /*     Usage (Wake On All Events) */
    0x0A, 0x45, 0x08, /*     Usage (Wake On Threshold Events) */
    0x15, 0x00, 0x25, 0x05, 0x75, 0x08, 0x95, 0x01, 0xB1, 0x00,
    0xC0,             /*   End Collection */
    0x0A, 0x19, 0x03, /*   Usage (Property: Power State) */
    0xA1, 0x02,       /*   Collection (Logical) */
    0x0A, 0x50, 0x08, /*     Usage (Undefined) */
    0x0A, 0x51, 0x08, /*     Usage (D0 Full Power) */
    0x0A, 0x52, 0x08, /*     Usage (D1 Low Power) */
    0x0A, 0x53, 0x08, /*     Usage (D2 Standby Power With Wake) */
    0x0A, 0x54, 0x08, /*     Usage (D3 Sleep With Wake) */
    0x0A, 0x55, 0x08, /*     Usage (D4 Power Off) */
    0x15, 0x00, 0x25, 0x05, 0x75, 0x08, 0x95, 0x01, 0xB1, 0x00,
    0xC0,             /*   End Collection */
    0x0A, 0x01, 0x02, /*   Usage (Property: Sensor State) */
    0xA1, 0x02,       /*   Collection (Logical) */
    0x0A, 0x00, 0x08, /*     Usage (Unknown) */
    0x0A, 0x01, 0x08, /*     Usage (Ready) */
    0x0A, 0x02, 0x08, /*     Usage (Not Available) */
    0x0A, 0x03, 0x08, /*     Usage (No Data) */
    0x0A, 0x04, 0x08, /*     Usage (Initializing) */
    0x0A, 0x05, 0x08, /*     Usage (Access Denied) */
    0x0A, 0x06, 0x08, /*     Usage (Error) */
    0x15, 0x00, 0x25, 0x06, 0x75, 0x08, 0x95, 0x01, 0xB1, 0x00,
    0xC0,             /*   End Collection */
    0x0A, 0x0E, 0x03, /*   Usage (Property: Report Interval) */
    0x15, 0x00, 0x27, 0xFF, 0xFF, 0xFF, 0x7F, 0x55, 0x00, 0x75, 0x20, 0x95, 0x01, 0xB1, 0x02,
    0x0A, 0x0F, 0x03, /*   Usage (Property: Change Sensitivity Abs) */
    0x15, 0x00, 0x26, 0xFF, 0x7F, 0x55, 0xFD, 0x75, 0x10, 0x95, 0x01, 0xB1, 0x02,
    /* Input Report (8 bytes): SensorState(1), SensorEvent(1), AccelX/Y/Z(6) */
    0x55, 0x00,       /*   Unit Exponent (0) */
    0x0A, 0x01, 0x02, /*   Usage (Property: Sensor State) */
    0xA1, 0x02,       /*   Collection (Logical) */
    0x0A, 0x00, 0x08, /*     Usage (Unknown) */
    0x0A, 0x01, 0x08, /*     Usage (Ready) */
    0x0A, 0x02, 0x08, /*     Usage (Not Available) */
    0x0A, 0x03, 0x08, /*     Usage (No Data) */
    0x0A, 0x04, 0x08, /*     Usage (Initializing) */
    0x0A, 0x05, 0x08, /*     Usage (Access Denied) */
    0x0A, 0x06, 0x08, /*     Usage (Error) */
    0x15, 0x00, 0x25, 0x06, 0x75, 0x08, 0x95, 0x01, 0x81, 0x00,
    0xC0,             /*   End Collection */
    0x0A, 0x02, 0x02, /*   Usage (Property: Sensor Event) */
    0xA1, 0x02,       /*   Collection (Logical) */
    0x0A, 0x10, 0x08, /*     Usage (Unknown) */
    0x0A, 0x11, 0x08, /*     Usage (State Changed) */
    0x0A, 0x12, 0x08, /*     Usage (Property Changed) */
    0x0A, 0x13, 0x08, /*     Usage (Data Updated) */
    0x0A, 0x14, 0x08, /*     Usage (Poll Response) */
    0x0A, 0x15, 0x08, /*     Usage (Change Sensitivity) */
    0x15, 0x00, 0x25, 0x05, 0x75, 0x08, 0x95, 0x01, 0x81, 0x00,
    0xC0,             /*   End Collection */
    0x0A, 0x53, 0x04, /*   Usage (Data Field: Acceleration Axis X) */
    0x0A, 0x54, 0x04, /*   Usage (Data Field: Acceleration Axis Y) */
    0x0A, 0x55, 0x04, /*   Usage (Data Field: Acceleration Axis Z) */
    0x16, 0x00, 0x80, /*   Logical Min (-32768) */
    0x26, 0xFF, 0x7F, /*   Logical Max (32767) */
    0x55, 0xFD,       /*   Unit Exponent (-3, milli-G) */
    0x75, 0x10, 0x95, 0x03, 0x81, 0x02,
    0xC0,
};

/* ---- SPMI (read only) ------------------------------------------------------
 */

/*
 * Arbiter v5: APID map in core space, core + 0x900 + 4*apid, PPID in bits
 * [19:8]. (The bit-tree mapping table of v1-v3 reads as zeros here.)
 */
static ULONG FindChannel(volatile UCHAR *Core, ULONG Ppid) {
  ULONG n, v;

  for (n = 0; n < (SPMI_CORE_SIZE - SPMI_APID_MAP) / 4; n++) {
    v = READ_REGISTER_ULONG((volatile ULONG *)(Core + SPMI_APID_MAP + 4 * n));
    if (v != 0 && ((v >> 8) & 0xFFF) == Ppid) {
      return n;
    }
  }
  return MAXULONG;
}

static NTSTATUS ObsRead(volatile UCHAR *Obs, UCHAR Offset, PUCHAR Value) {
  ULONG i, st;

  /* Clear stale ARB status before dispatching new command */
  WRITE_REGISTER_ULONG((volatile ULONG *)(Obs + ARB_STATUS), ARB_DONE | ARB_ERR);
  WRITE_REGISTER_ULONG((volatile ULONG *)(Obs + ARB_CMD),
                       (1u << 27) | ((ULONG)Offset << 4));
  for (i = 0; i < 2000; i++) {
    st = READ_REGISTER_ULONG((volatile ULONG *)(Obs + ARB_STATUS));
    if (st & ARB_DONE) {
      if (st & ARB_ERR) {
        return STATUS_DEVICE_PROTOCOL_ERROR;
      }
      *Value = (UCHAR)READ_REGISTER_ULONG((volatile ULONG *)(Obs + ARB_RDATA0));
      return STATUS_SUCCESS;
    }
    KeStallExecutionProcessor(2);
  }
  return STATUS_IO_TIMEOUT;
}

static NTSTATUS PonRead(PDEVICE_CONTEXT Ctx, UCHAR Offset, PUCHAR Value) {
  return ObsRead(Ctx->Obs, Offset, Value);
}

static volatile UCHAR *MapChannel(ULONG Apid) {
  PHYSICAL_ADDRESS pa;

  pa.QuadPart = (LONGLONG)(SPMI_OBSRVR_BASE + Apid * SPMI_OBS_STRIDE);
  return (volatile UCHAR *)MmMapIoSpaceEx(pa, SPMI_OBS_STRIDE,
                                          PAGE_READWRITE | PAGE_NOCACHE);
}

static NTSTATUS HwInit(PDEVICE_CONTEXT Ctx) {
  PHYSICAL_ADDRESS pa;
  volatile UCHAR *core;
  ULONG ch, gch;
  UCHAR rt = 0, lvl = 0;
  NTSTATUS status;

  pa.QuadPart = (LONGLONG)SPMI_CORE_BASE;
  core = (volatile UCHAR *)MmMapIoSpaceEx(pa, SPMI_CORE_SIZE,
                                          PAGE_READWRITE | PAGE_NOCACHE);
  if (core == NULL) {
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  LogPrint("arbiter version %08x\n",
           READ_REGISTER_ULONG((volatile ULONG *)core));
  ch = FindChannel(core, PON_PPID);
  gch = FindChannel(core, GPIO5_PPID);
  MmUnmapIoSpace((PVOID)core, SPMI_CORE_SIZE);
  LogPrint("PON channel %u, GPIO5 (Vol+) channel %u\n", ch, gch);
  if (ch > 511) {
    return STATUS_NOT_FOUND;
  }

  Ctx->Obs = MapChannel(ch);
  if (Ctx->Obs == NULL) {
    return STATUS_INSUFFICIENT_RESOURCES;
  }

  /* Vol+ is optional: without it Power/Vol- still work */
  Ctx->GpioObs = gch <= 511 ? MapChannel(gch) : NULL;
  if (Ctx->GpioObs != NULL) {
    UCHAR regs[0x50];
    ULONG i;
    for (i = 0; i < sizeof(regs); i++) {
      regs[i] = 0xEE;
      ObsRead(Ctx->GpioObs, (UCHAR)i, &regs[i]);
    }
    /* 0x04 TYPE 0x10 = GPIO, 0x05 subtype, 0x08 STATUS1, 0x10 RT_STS, 0x40
       MODE_CTL, 0x41 DIG_VIN, 0x42 DIG_PULL, 0x43 DIG_IN_CTL, 0x46 EN_CTL */
    LogHex("GPIO5 00-0f:", regs, 0x10);
    LogHex("GPIO5 10-1f:", regs + 0x10, 0x10);
    LogHex("GPIO5 40-4f:", regs + 0x40, 0x10);
    if (NT_SUCCESS(ObsRead(Ctx->GpioObs, GPIO_RT_STS, &lvl))) {
      Ctx->VolUpSeenHigh = (lvl & 1) != 0;
    }
    LogPrint("Vol+ level=%u (1 = released), reporting %s\n", lvl & 1,
             Ctx->VolUpSeenHigh ? "now" : "after the first released level");
  }
  {
    UCHAR regs[0x20];
    ULONG i;
    for (i = 0; i < sizeof(regs); i++) {
      regs[i] = 0xEE;
      PonRead(Ctx, (UCHAR)i, &regs[i]);
    }
    LogHex("PON 00-1f:", regs, sizeof(regs)); /* 0x04 TYPE should be 01 (PON) */
  }
  status = PonRead(Ctx, PON_INT_RT_STS, &rt);
  LogPrint("PON INT_RT_STS=%02x (%08x)\n", rt, status);
  if (!NT_SUCCESS(status)) {
    return status;
  }
  Ctx->LastRt = rt & (RT_KPDPWR | RT_RESIN);
  Ctx->LastVol = (rt & RT_RESIN) ? 2 : 0;
  Ctx->PendingVol = Ctx->LastVol;
  Ctx->VolDebounce = 0;

  /* Hall cover switch (dtbo_b.img hall_key: TLMM GPIO 66 WEST, active low).
   * Disabled by default to prevent false sleep during boot. Opt-in via C:\xun\hall.on */
  pa.QuadPart = (LONGLONG)TLMM_HALL_PA;
  Ctx->HallGpio = (volatile UCHAR *)MmMapIoSpaceEx(
      pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
  if (Ctx->HallGpio != NULL) {
    UNICODE_STRING hOn = RTL_CONSTANT_STRING(L"\\??\\C:\\xun\\hall.on");
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK iosb;
    HANDLE hf;
    ULONG io;
    Ctx->HallEnabled = FALSE;
    InitializeObjectAttributes(
        &oa, &hOn, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwCreateFile(
            &hf, FILE_READ_ATTRIBUTES | SYNCHRONIZE, &oa, &iosb, NULL,
            FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, FILE_OPEN,
            FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0))) {
      ZwClose(hf);
      Ctx->HallEnabled = TRUE;
    }
    io = READ_REGISTER_ULONG((volatile ULONG *)(Ctx->HallGpio + TLMM_IO)) & 1u;
    Ctx->HallSeenHigh = (io != 0);
    Ctx->LastHallClosed = FALSE;
    LogPrint("Hall GPIO 66 WEST: io=%u (%s)\n", io,
             Ctx->HallEnabled ? "enabled (hall.on)" : "disabled (default)");
  }

  Ctx->HwReady = TRUE;
  return STATUS_SUCCESS;
}

static VOID HwDeinit(PDEVICE_CONTEXT Ctx) {
  Ctx->HwReady = FALSE;
  if (Ctx->HallGpio != NULL) {
    MmUnmapIoSpace((PVOID)Ctx->HallGpio, 0x1000);
    Ctx->HallGpio = NULL;
  }
  if (Ctx->Obs != NULL) {
    MmUnmapIoSpace((PVOID)Ctx->Obs, SPMI_OBS_STRIDE);
    Ctx->Obs = NULL;
  }
  if (Ctx->GpioObs != NULL) {
    MmUnmapIoSpace((PVOID)Ctx->GpioObs, SPMI_OBS_STRIDE);
    Ctx->GpioObs = NULL;
  }
}

/* ---- Reports ----------------------------------------------------------------
 */

static VOID SendReport(PDEVICE_CONTEXT Ctx, UCHAR Id, UCHAR Bits) {
  UCHAR buf[2] = {Id, Bits};
  HID_XFER_PACKET pkt;

  if (Ctx->Vhf == NULL) {
    return;
  }
  pkt.reportBuffer = buf;
  pkt.reportBufferLen = sizeof(buf);
  pkt.reportId = Id;
  VhfReadReportSubmit(Ctx->Vhf, &pkt);
}

static VOID SendKeyReport(PDEVICE_CONTEXT Ctx, UCHAR Mod, UCHAR Key) {
  UCHAR buf[4] = {3, Mod, 0, Key};
  HID_XFER_PACKET pkt;

  if (Ctx->Vhf == NULL) {
    return;
  }
  pkt.reportBuffer = buf;
  pkt.reportBufferLen = sizeof(buf);
  pkt.reportId = 3;
  VhfReadReportSubmit(Ctx->Vhf, &pkt);
}

static KSTART_ROUTINE PollThread;

static VOID PollThread(PVOID Context) {
  PDEVICE_CONTEXT ctx = (PDEVICE_CONTEXT)Context;
  LARGE_INTEGER period;
  UCHAR rt, lvl, vol, changed;
  ULONG errors = 0;

  period.QuadPart = -10000LL * POLL_MS;
  LogPrint("poll thread started, rt=%02x vol=%02x\n", ctx->LastRt,
           ctx->LastVol);
  while (KeWaitForSingleObject(&ctx->StopEvent, Executive, KernelMode, FALSE,
                               &period) == STATUS_TIMEOUT) {
    UCHAR pwrRpt = 0;
    BOOLEAN hallClosed = FALSE;

    rt = 0;
    if (!NT_SUCCESS(PonRead(ctx, PON_INT_RT_STS, &rt))) {
      if (errors++ < 10) {
        LogPrint("PON read failed\n");
      }
      continue;
    }
    rt &= RT_KPDPWR | RT_RESIN;

    /* Vol+: GPIO5 level, active low. Ignore it until a released (high) level
     * was seen once. */
    vol = (rt & RT_RESIN) ? 2 : 0;
    lvl = 1;
    if (ctx->GpioObs != NULL &&
        NT_SUCCESS(ObsRead(ctx->GpioObs, GPIO_RT_STS, &lvl))) {
      if (lvl & 1) {
        if (!ctx->VolUpSeenHigh) {
          LogPrint("Vol+ released level seen, Vol+ enabled\n");
        }
        ctx->VolUpSeenHigh = TRUE;
      } else if (ctx->VolUpSeenHigh) {
        vol |= 1;
      }
    }

    /* Hall cover switch: TLMM GPIO 66 WEST (active low). Trigger System Sleep
     * on open -> close edge. */
    if (ctx->HallGpio != NULL && ctx->HallEnabled) {
      ULONG hio =
          READ_REGISTER_ULONG((volatile ULONG *)(ctx->HallGpio + TLMM_IO)) & 1u;
      if (hio != 0) {
        if (!ctx->HallSeenHigh) {
          LogPrint("Hall open level seen, Hall lid enabled\n");
        }
        ctx->HallSeenHigh = TRUE;
        hallClosed = FALSE;
      } else if (ctx->HallSeenHigh) {
        hallClosed = TRUE;
      }
    }

    changed = rt ^ ctx->LastRt;
    pwrRpt = (rt & RT_KPDPWR) ? 1 : 0;
    if (pwrRpt != ctx->PwrReported) {
      if (ctx->PwrDebounce < 3) {
        ctx->PwrDebounce++;
      }
      if (ctx->PwrDebounce >= 3) {
        ctx->PwrReported = pwrRpt ? TRUE : FALSE;
        ctx->PwrDebounce = 0;
        if (!PwrOffExists()) {
          if (ctx->PwrReported) {
            ctx->PwrHoldTicks = 0;
            ctx->PwrLongSent = FALSE;
            LogPrint("keys: power=1 (press)\n");
          } else {
            LogPrint("keys: power=0 (release, ticks=%u)\n", ctx->PwrHoldTicks);
            if (!ctx->PwrLongSent) {
              LARGE_INTEGER d;
              if (IsPanelOff()) {
                LogPrint("keys: short press (panel off) -> wake (panel on + Shift)\n");
                SetPanelOff(FALSE);
                SendKeyReport(ctx, 0x02, 0x00); /* Left Shift wake */
                d.QuadPart = -500000LL;
                KeDelayExecutionThread(KernelMode, FALSE, &d);
                SendKeyReport(ctx, 0x00, 0x00);
              } else {
                LogPrint("keys: short press -> Win+L (Lock) + Panel Off\n");
                SendKeyReport(ctx, 0x08, 0x0F); /* Left GUI + L */
                d.QuadPart = -500000LL;         /* 50 ms */
                KeDelayExecutionThread(KernelMode, FALSE, &d);
                SendKeyReport(ctx, 0x00, 0x00);
                d.QuadPart = -4000000LL;        /* 400 ms for lock screen */
                KeDelayExecutionThread(KernelMode, FALSE, &d);
                SetPanelOff(TRUE);              /* Signal XunGpuW to turn panel off */
              }
            }
          }
        }
      }
    } else {
      ctx->PwrDebounce = 0;
      if (ctx->PwrReported && !PwrOffExists()) {
        ctx->PwrHoldTicks++;
        if (ctx->PwrHoldTicks == 50 && !ctx->PwrLongSent) { /* ~1.5s hold */
          LARGE_INTEGER d;
          ctx->PwrLongSent = TRUE;
          LogPrint("keys: long press -> System Power Down\n");
          SendReport(ctx, 1, 1);
          d.QuadPart = -500000LL;
          KeDelayExecutionThread(KernelMode, FALSE, &d);
          SendReport(ctx, 1, 0);
        }
      }
    }
    if (hallClosed != ctx->LastHallClosed) {
      LogPrint("hall: lid=%s\n", hallClosed ? "closed" : "open");
      if (hallClosed) {
        SendReport(ctx, 1, (UCHAR)(pwrRpt | 2));
        {
          LARGE_INTEGER d;
          d.QuadPart = -300000LL;
          KeDelayExecutionThread(KernelMode, FALSE, &d);
        }
        SendReport(ctx, 1, pwrRpt);
      }
      ctx->LastHallClosed = hallClosed;
    }
    ctx->LastRt = rt;
    if (vol != ctx->PendingVol) {
      ctx->PendingVol = vol;
      ctx->VolDebounce = 1;
    } else if (ctx->VolDebounce > 0) {
      ctx->VolDebounce++;
      if (ctx->VolDebounce >= 2 && vol != ctx->LastVol) {
        LogPrint("keys: vol+=%u vol-=%u\n", vol & 1, (vol >> 1) & 1);
        SendReport(ctx, 2,
                   vol); /* report 2: bit0 Volume Increment, bit1 Decrement */
        ctx->LastVol = vol;
        ctx->VolDebounce = 0;
      }
    }
  }
  LogPrint("poll thread exit\n");
  PsTerminateSystemThread(STATUS_SUCCESS);
}

/* ---- WDF --------------------------------------------------------------------
 */

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject,
                     PUNICODE_STRING RegistryPath) {
  WDF_DRIVER_CONFIG config;
  NTSTATUS status;

  LogOpen();
  LogPrint("==== XunButtons v0.5 (Vol+ & Debounced) ====\n");
  WDF_DRIVER_CONFIG_INIT(&config, EvtDeviceAdd);
  config.EvtDriverUnload = EvtDriverUnload;
  status = WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES,
                           &config, WDF_NO_HANDLE);
  if (!NT_SUCCESS(status)) {
    LogClose();
  }
  return status;
}

static VOID EvtDriverUnload(WDFDRIVER Driver) {
  UNREFERENCED_PARAMETER(Driver);
  LogClose();
}

static VOID OnVhfGetFeature(PVOID VhfClientContext,
                            VHFOPERATIONHANDLE VhfOperationHandle,
                            PVOID VhfOperationContext,
                            PHID_XFER_PACKET HidTransferPacket) {
  PDEVICE_CONTEXT ctx = (PDEVICE_CONTEXT)VhfClientContext;
  NTSTATUS st = STATUS_INVALID_PARAMETER;
  UNREFERENCED_PARAMETER(VhfOperationContext);

  if (HidTransferPacket->reportId == 4 && HidTransferPacket->reportBufferLen >= 10) {
    PUCHAR b = HidTransferPacket->reportBuffer;
    b[0] = 4;
    b[1] = ctx->SensorReportState;
    b[2] = ctx->SensorPowerState;
    b[3] = 1; /* Sensor State: Ready (0x0801 = idx 1) */
    RtlCopyMemory(b + 4, &ctx->SensorInterval, 4);
    RtlCopyMemory(b + 8, &ctx->SensorSensitivity, 2);
    st = STATUS_SUCCESS;
  }
  VhfAsyncOperationComplete(VhfOperationHandle, st);
}

static VOID OnVhfSetFeature(PVOID VhfClientContext,
                            VHFOPERATIONHANDLE VhfOperationHandle,
                            PVOID VhfOperationContext,
                            PHID_XFER_PACKET HidTransferPacket) {
  PDEVICE_CONTEXT ctx = (PDEVICE_CONTEXT)VhfClientContext;
  NTSTATUS st = STATUS_INVALID_PARAMETER;
  UNREFERENCED_PARAMETER(VhfOperationContext);

  if (HidTransferPacket->reportId == 4 && HidTransferPacket->reportBufferLen >= 10) {
    PUCHAR b = HidTransferPacket->reportBuffer;
    ctx->SensorReportState = b[1];
    ctx->SensorPowerState = b[2];
    RtlCopyMemory(&ctx->SensorInterval, b + 4, 4);
    RtlCopyMemory(&ctx->SensorSensitivity, b + 8, 2);
    st = STATUS_SUCCESS;
  }
  VhfAsyncOperationComplete(VhfOperationHandle, st);
}

static VOID OnAccelSample(PVOID CallbackContext, PVOID Argument1, PVOID Argument2) {
  PDEVICE_CONTEXT ctx = (PDEVICE_CONTEXT)CallbackContext;
  PXUN_ACCEL_SAMPLE s = (PXUN_ACCEL_SAMPLE)Argument1;
  SHORT ax, ay, az;
  UCHAR buf[9];
  HID_XFER_PACKET pkt;

  UNREFERENCED_PARAMETER(Argument2);
  if (ctx == NULL || s == NULL || ctx->Vhf == NULL || ctx->SensorReportState == 0) {
    return;
  }
  ax = (SHORT)(s->AxMg < -32767 ? -32767 : (s->AxMg > 32767 ? 32767 : s->AxMg));
  ay = (SHORT)(s->AyMg < -32767 ? -32767 : (s->AyMg > 32767 ? 32767 : s->AyMg));
  az = (SHORT)(s->AzMg < -32767 ? -32767 : (s->AzMg > 32767 ? 32767 : s->AzMg));

  ctx->LastAxMg = ax;
  ctx->LastAyMg = ay;
  ctx->LastAzMg = az;

  buf[0] = 4; /* Report ID 4 */
  buf[1] = 1; /* Sensor State: Ready (0x0801 = idx 1) */
  buf[2] = 3; /* Sensor Event: Data Updated (0x0813 = idx 3) */
  RtlCopyMemory(buf + 3, &ax, 2);
  RtlCopyMemory(buf + 5, &ay, 2);
  RtlCopyMemory(buf + 7, &az, 2);

  pkt.reportBuffer = buf;
  pkt.reportBufferLen = sizeof(buf);
  pkt.reportId = 4;
  {
    NTSTATUS st = VhfReadReportSubmit(ctx->Vhf, &pkt);
    static ULONG s_cnt;
    if (s_cnt++ < 3) {
      LogPrint("accel: submit #%u x=%d y=%d z=%d mG -> %08x\n", s_cnt, ax, ay, az, st);
    }
  }
}

static NTSTATUS EvtDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit) {
  WDF_PNPPOWER_EVENT_CALLBACKS pnp;
  WDF_OBJECT_ATTRIBUTES attrs;
  WDFDEVICE device;
  PDEVICE_CONTEXT ctx;
  VHF_CONFIG cfg;
  NTSTATUS status;

  UNREFERENCED_PARAMETER(Driver);
  if (InterlockedIncrement(&g_DeviceCount) > 1) {
    InterlockedDecrement(&g_DeviceCount);
    LogPrint("XunButtons: duplicate device node detected, rejecting duplicate instance\n");
    return STATUS_DEVICE_ALREADY_ATTACHED;
  }
  WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
  pnp.EvtDevicePrepareHardware = EvtPrepareHardware;
  pnp.EvtDeviceReleaseHardware = EvtReleaseHardware;
  pnp.EvtDeviceD0Entry = EvtD0Entry;
  pnp.EvtDeviceD0Exit = EvtD0Exit;
  WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &pnp);

  WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attrs, DEVICE_CONTEXT);
  status = WdfDeviceCreate(&DeviceInit, &attrs, &device);
  if (!NT_SUCCESS(status)) {
    InterlockedDecrement(&g_DeviceCount);
    return status;
  }
  ctx = DeviceGetContext(device);
  RtlZeroMemory(ctx, sizeof(*ctx));
  ctx->Device = device;

  ctx->SensorReportState = 1; /* All Events (0x0841 = idx 1) */
  ctx->SensorPowerState = 1;  /* D0 Full Power (0x0851 = idx 1) */
  ctx->SensorInterval = 100;  /* 100 ms */
  ctx->SensorSensitivity = 10;/* 10 mG */

  VHF_CONFIG_INIT(&cfg, WdfDeviceWdmGetDeviceObject(device),
                  (USHORT)sizeof(g_ReportDescriptor),
                  (PUCHAR)g_ReportDescriptor);
  cfg.VhfClientContext = ctx;
  cfg.VendorID = 0x05C6; /* Qualcomm */
  cfg.ProductID = 0x6125;
  cfg.EvtVhfAsyncOperationGetFeature = OnVhfGetFeature;
  cfg.EvtVhfAsyncOperationSetFeature = OnVhfSetFeature;
  status = VhfCreate(&cfg, &ctx->Vhf);
  LogPrint("VhfCreate: %08x\n", status);
  if (NT_SUCCESS(status)) {
    status = VhfStart(ctx->Vhf);
    LogPrint("VhfStart: %08x\n", status);
  }
  return STATUS_SUCCESS;
}

static NTSTATUS EvtPrepareHardware(WDFDEVICE Device, WDFCMRESLIST Raw,
                                   WDFCMRESLIST Translated) {
  PDEVICE_CONTEXT ctx = DeviceGetContext(Device);
  UNICODE_STRING cbName;
  OBJECT_ATTRIBUTES oa;

  UNREFERENCED_PARAMETER(Raw);
  UNREFERENCED_PARAMETER(Translated);
  LogPrint("HwInit: %08x\n", HwInit(ctx));
  RtlInitUnicodeString(&cbName, XUN_ACCEL_CALLBACK_NAME);
  InitializeObjectAttributes(&oa, &cbName, OBJ_CASE_INSENSITIVE | OBJ_PERMANENT, NULL, NULL);
  if (NT_SUCCESS(ExCreateCallback(&ctx->AccelCbObj, &oa, TRUE, TRUE))) {
    ctx->AccelCbReg = ExRegisterCallback(ctx->AccelCbObj, OnAccelSample, ctx);
  }
  return STATUS_SUCCESS;
}

static NTSTATUS EvtReleaseHardware(WDFDEVICE Device, WDFCMRESLIST Translated) {
  PDEVICE_CONTEXT ctx = DeviceGetContext(Device);

  UNREFERENCED_PARAMETER(Translated);
  if (ctx->AccelCbReg != NULL) {
    ExUnregisterCallback(ctx->AccelCbReg);
    ctx->AccelCbReg = NULL;
  }
  if (ctx->AccelCbObj != NULL) {
    ObDereferenceObject(ctx->AccelCbObj);
    ctx->AccelCbObj = NULL;
  }
  if (ctx->Vhf != NULL) {
    VhfDelete(ctx->Vhf, TRUE);
    ctx->Vhf = NULL;
  }
  HwDeinit(ctx);
  InterlockedDecrement(&g_DeviceCount);
  return STATUS_SUCCESS;
}

static NTSTATUS EvtD0Entry(WDFDEVICE Device,
                           WDF_POWER_DEVICE_STATE PreviousState) {
  PDEVICE_CONTEXT ctx = DeviceGetContext(Device);
  HANDLE h;
  NTSTATUS status;

  UNREFERENCED_PARAMETER(PreviousState);
  if (!ctx->HwReady) {
    return STATUS_SUCCESS;
  }
  KeInitializeEvent(&ctx->StopEvent, NotificationEvent, FALSE);
  status = PsCreateSystemThread(&h, THREAD_ALL_ACCESS, NULL, NULL, NULL,
                                PollThread, ctx);
  if (!NT_SUCCESS(status)) {
    return status;
  }
  status = ObReferenceObjectByHandle(h, THREAD_ALL_ACCESS, *PsThreadType,
                                     KernelMode, (PVOID *)&ctx->Thread, NULL);
  ZwClose(h);
  return status;
}

static NTSTATUS EvtD0Exit(WDFDEVICE Device,
                          WDF_POWER_DEVICE_STATE TargetState) {
  PDEVICE_CONTEXT ctx = DeviceGetContext(Device);

  UNREFERENCED_PARAMETER(TargetState);
  if (ctx->Thread != NULL) {
    KeSetEvent(&ctx->StopEvent, IO_NO_INCREMENT, FALSE);
    KeWaitForSingleObject(ctx->Thread, Executive, KernelMode, FALSE, NULL);
    ObDereferenceObject(ctx->Thread);
    ctx->Thread = NULL;
  }
  return STATUS_SUCCESS;
}
