/*++
Module Name: Driver.c
Abstract: DriverEntry, EvtDeviceAdd, EvtDevicePrepareHardware,
          and cleanup.  The main entry point — loads as a DiskDrive
          class upper filter, identifies target disks at PnP start,
          and arms IOCTL interception for matching devices.
--*/

#include "Driver.h"

#ifdef ALLOC_PRAGMA
#pragma alloc_text(INIT, DriverEntry)
#pragma alloc_text(PAGE, EvtDeviceAdd)
#pragma alloc_text(PAGE, EvtDevicePrepareHardware)
#pragma alloc_text(PAGE, EvtDriverContextCleanup)
#endif

/* ═══════════════════════════════════════════════════════════════════
 *  DriverEntry
 * ═══════════════════════════════════════════════════════════════════ */
NTSTATUS DriverEntry(
    _In_ PDRIVER_OBJECT  DriverObject,
    _In_ PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG config;
    WDF_OBJECT_ATTRIBUTES attributes;
    WDFDRIVER driver;
    NTSTATUS status;

    DBG_INFO("========================================");
    DBG_INFO("  SsdFilter Driver Loading");
    DBG_INFO("  Build: %s %s", __DATE__, __TIME__);
    DBG_INFO("  RegistryPath: %wZ", RegistryPath);
    DBG_INFO("========================================");

    WDF_OBJECT_ATTRIBUTES_INIT(&attributes);
    attributes.EvtCleanupCallback = EvtDriverContextCleanup;

    WDF_DRIVER_CONFIG_INIT(&config, EvtDeviceAdd);

    status = WdfDriverCreate(DriverObject, RegistryPath,
                             &attributes, &config, &driver);
    if (!NT_SUCCESS(status)) {
        DBG_ERR("WdfDriverCreate failed: 0x%08X", status);
        return status;
    }

    DBG_INFO("DriverEntry: SUCCESS");
    return STATUS_SUCCESS;
}

/* ═══════════════════════════════════════════════════════════════════
 *  EvtDeviceAdd — called for each DiskDrive instance discovered by PnP
 * ═══════════════════════════════════════════════════════════════════ */
NTSTATUS EvtDeviceAdd(
    _In_    WDFDRIVER       Driver,
    _Inout_ PWDFDEVICE_INIT DeviceInit)
{
    UNREFERENCED_PARAMETER(Driver);
    PAGED_CODE();

    DBG_INFO("EvtDeviceAdd: new disk device arriving");
    return FilterDeviceCreate(DeviceInit);
}

/* ═══════════════════════════════════════════════════════════════════
 *  EvtDevicePrepareHardware — hardware resources assigned.
 *  We query the disk identity here and check against the registry
 *  target list to decide whether to spoof this disk as SSD.
 * ═══════════════════════════════════════════════════════════════════ */
NTSTATUS EvtDevicePrepareHardware(
    _In_ WDFDEVICE      Device,
    _In_ WDFCMRESLIST   ResourcesRaw,
    _In_ WDFCMRESLIST   ResourcesTranslated)
{
    PFILTER_DEVICE_CONTEXT ctx = FilterGetContext(Device);
    NTSTATUS status;
    BOOLEAN  hasSeekPenalty = TRUE;
    BOOLEAN  hasTrim        = FALSE;
    WCHAR    serialW[64]    = { 0 };

    UNREFERENCED_PARAMETER(ResourcesRaw);
    UNREFERENCED_PARAMETER(ResourcesTranslated);
    PAGED_CODE();

    DBG_INFO("EvtDevicePrepareHardware: querying disk identity...");

    /* ── Query serial number, model, and original properties ── */
    status = IdentifyQueryDiskInfo(
        ctx->LowerTarget,
        ctx->SerialNumber, sizeof(ctx->SerialNumber),
        ctx->ModelNumber,  sizeof(ctx->ModelNumber),
        &hasSeekPenalty, &hasTrim);

    if (!NT_SUCCESS(status)) {
        DBG_WARN("  IdentifyQueryDiskInfo failed: 0x%08X (will not filter)", status);
        ctx->IsTargetDisk = FALSE;
        return STATUS_SUCCESS;  /* Don't block device start */
    }

    ctx->OriginalSeekPenalty = hasSeekPenalty;
    ctx->OriginalTrimEnabled = hasTrim;

    DBG_INFO("  Disk Info Summary:");
    DBG_INFO("    Model        = \"%s\"", ctx->ModelNumber);
    DBG_INFO("    Serial       = \"%s\"", ctx->SerialNumber);
    DBG_INFO("    SeekPenalty  = %d", hasSeekPenalty);
    DBG_INFO("    TrimEnabled  = %d", hasTrim);

    /* ── Get physical disk number ── */
    {
        STORAGE_DEVICE_NUMBER sdn = { 0 };
        WDF_MEMORY_DESCRIPTOR outDesc;
        ULONG_PTR returned = 0;

        WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&outDesc, &sdn, sizeof(sdn));
        status = WdfIoTargetSendIoctlSynchronously(
            ctx->LowerTarget, NULL,
            IOCTL_STORAGE_GET_DEVICE_NUMBER,
            NULL, &outDesc, NULL, &returned);

        if (NT_SUCCESS(status)) {
            ctx->DiskNumber = sdn.DeviceNumber;
            DBG_INFO("    DiskNumber   = %lu (PhysicalDrive%lu)",
                     sdn.DeviceNumber, sdn.DeviceNumber);
        } else {
            DBG_WARN("    IOCTL_STORAGE_GET_DEVICE_NUMBER failed: 0x%08X", status);
        }
    }

    /* ── Convert ANSI serial to Unicode for registry matching ── */
    {
        ANSI_STRING ansiStr;
        UNICODE_STRING uniStr;
        RtlInitAnsiString(&ansiStr, ctx->SerialNumber);
        uniStr.Buffer = serialW;
        uniStr.MaximumLength = sizeof(serialW);
        uniStr.Length = 0;
        status = RtlAnsiStringToUnicodeString(&uniStr, &ansiStr, FALSE);
        if (!NT_SUCCESS(status)) {
            DBG_WARN("  RtlAnsiStringToUnicodeString failed: 0x%08X", status);
            serialW[0] = L'\0';
        }
    }

    /* ── Check registry: is this disk targeted? ── */
    ctx->IsTargetDisk = RegistryIsDiskTargeted(serialW, ctx->DiskNumber);

    if (ctx->IsTargetDisk) {
        DBG_INFO("  *** THIS DISK IS TARGETED FOR SSD SPOOFING ***");
        DBG_INFO("  *** SeekPenalty will be forced FALSE        ***");
        DBG_INFO("  *** Trim will be forced TRUE                ***");
        DBG_INFO("  *** Rotation Rate will be forced Non-Rotating ***");
    } else {
        DBG_INFO("  This disk is NOT in target list, pass-through mode");
    }

    return STATUS_SUCCESS;
}

/* ═══════════════════════════════════════════════════════════════════
 *  EvtDriverContextCleanup — driver unloading
 * ═══════════════════════════════════════════════════════════════════ */
VOID EvtDriverContextCleanup(_In_ WDFOBJECT DriverObject)
{
    UNREFERENCED_PARAMETER(DriverObject);
    PAGED_CODE();
    DBG_INFO("SsdFilter driver unloaded");
}
