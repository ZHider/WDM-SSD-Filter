/*++
Module Name: dispatch.c — WDM IOCTL interception + lazy device identification
--*/

#include "Driver.h"
#include "log.h"

typedef struct _SSDFILTER_COMPLETION_CTX {
    PFILTER_DEVICE_EXTENSION DeviceExt;
    ULONG                    IoControlCode;
    STORAGE_PROPERTY_ID      PropertyId;
    STORAGE_QUERY_TYPE       QueryType;
} SSDFILTER_COMPLETION_CTX, *PSSDFILTER_COMPLETION_CTX;

static BOOLEAN ShouldIntercept(PFILTER_DEVICE_EXTENSION dx, ULONG ioctl)
{
    if (!dx->Matched)
        return (ioctl == IOCTL_STORAGE_QUERY_PROPERTY ||
                ioctl == IOCTL_STORAGE_GET_DEVICE_NUMBER);

    if (!dx->IsTargetDisk) return FALSE;

    switch (ioctl) {
    case IOCTL_STORAGE_QUERY_PROPERTY:
    case IOCTL_ATA_PASS_THROUGH_DIRECT:
    case IOCTL_ATA_PASS_THROUGH:
    case IOCTL_SCSI_PASS_THROUGH_DIRECT:
    case IOCTL_SCSI_PASS_THROUGH:
        return TRUE;
    default: return FALSE;
    }
}

static NTSTATUS IoCompletionRoutine(PDEVICE_OBJECT dev, PIRP Irp, PVOID Context)
{
    PSSDFILTER_COMPLETION_CTX ctx = (PSSDFILTER_COMPLETION_CTX)Context;
    UNREFERENCED_PARAMETER(dev);

    if (NT_SUCCESS(Irp->IoStatus.Status) && Irp->IoStatus.Information > 0) {
        PVOID buf = Irp->AssociatedIrp.SystemBuffer;

        /* === Identification phase === */
        if (!ctx->DeviceExt->Matched) {

            if (ctx->IoControlCode == IOCTL_STORAGE_QUERY_PROPERTY &&
                ctx->PropertyId == StorageDeviceProperty &&
                Irp->IoStatus.Information >= sizeof(STORAGE_DEVICE_DESCRIPTOR)) {

                PSTORAGE_DEVICE_DESCRIPTOR desc = (PSTORAGE_DEVICE_DESCRIPTOR)buf;
                WCHAR ident[256] = L"";
                PCSTR vendor = "", product = "", serial = "";

                if (desc->VendorIdOffset && desc->VendorIdOffset < (ULONG)Irp->IoStatus.Information)
                    vendor = (PCSTR)((PUCHAR)desc + desc->VendorIdOffset);
                if (desc->ProductIdOffset && desc->ProductIdOffset < (ULONG)Irp->IoStatus.Information)
                    product = (PCSTR)((PUCHAR)desc + desc->ProductIdOffset);
                if (desc->SerialNumberOffset && desc->SerialNumberOffset < (ULONG)Irp->IoStatus.Information)
                    serial = (PCSTR)((PUCHAR)desc + desc->SerialNumberOffset);

                LOG_CMP("DescDump: Ver=%lu Sz=%lu Info=%lu BusType=%d Removable=%d",
                        desc->Version, desc->Size, (ULONG)Irp->IoStatus.Information,
                        desc->BusType, desc->RemovableMedia);

                if (desc->Size > (ULONG)Irp->IoStatus.Information) {
                    LOG_CMP("  Buffer truncated, waiting for full %lu bytes", desc->Size);
                } else {
                    LOG_CMP("  Offsets: V=%lu P=%lu R=%lu S=%lu",
                            desc->VendorIdOffset, desc->ProductIdOffset,
                            desc->ProductRevisionOffset, desc->SerialNumberOffset);
                    LOG_CMP("  Vendor='%s' Product='%s' Serial='%s'", vendor, product, serial);

                    CHAR vTrim[128] = "", pTrim[128] = "";
                    if (vendor[0]) {
                        size_t vl = strlen(vendor);
                        while (vl > 0 && vendor[vl - 1] == ' ') vl--;
                        RtlStringCchCopyNA(vTrim, ARRAYSIZE(vTrim), vendor, vl);
                    }
                    if (product[0]) {
                        size_t pl = strlen(product);
                        while (pl > 0 && product[pl - 1] == ' ') pl--;
                        RtlStringCchCopyNA(pTrim, ARRAYSIZE(pTrim), product, pl);
                    }

                    if (vTrim[0] || pTrim[0])
                        RtlStringCchPrintfW(ident, ARRAYSIZE(ident), L"%S %S", vTrim, pTrim);
                    else if (serial[0])
                        RtlStringCchPrintfW(ident, ARRAYSIZE(ident), L"SN:%S", serial);
                    else
                        RtlStringCchPrintfW(ident, ARRAYSIZE(ident), L"BusType_%d", desc->BusType);

                    ctx->DeviceExt->TryCount++;
                    if (RegistryIsDiskTargeted(ident, ctx->DeviceExt->DiskNumber)) {
                        ctx->DeviceExt->Matched = TRUE;
                    }
                    LOG_CMP("Ident: '%ws' -> %s", ident,
                            ctx->DeviceExt->IsTargetDisk ? "TARGET" : "candidate");
                }
            }
            else if (ctx->IoControlCode == IOCTL_STORAGE_GET_DEVICE_NUMBER &&
                     Irp->IoStatus.Information >= sizeof(STORAGE_DEVICE_NUMBER)) {

                PSTORAGE_DEVICE_NUMBER num = (PSTORAGE_DEVICE_NUMBER)buf;
                ctx->DeviceExt->DiskNumber = num->DeviceNumber;
                ctx->DeviceExt->TryCount++;

                LOG_CMP("DeviceNumber: %lu (type=%lu part=%lu)",
                        num->DeviceNumber, num->DeviceType, num->PartitionNumber);

                if (num->DeviceNumber != 0xFFFFFFFF &&
                    RegistryIsDiskTargeted(L"", num->DeviceNumber)) {
                    ctx->DeviceExt->IsTargetDisk = TRUE;
                    ctx->DeviceExt->Matched = TRUE;
                    LOG_CMP("MATCH by DiskNumber: %lu", num->DeviceNumber);
                }
            }

            /* Give up after 2 attempts (both IOCTL types seen) */
            if (!ctx->DeviceExt->IsTargetDisk && ctx->DeviceExt->TryCount >= 2) {
                ctx->DeviceExt->Matched = TRUE;
                LOG_CMP("No match after %lu attempts -> pass", ctx->DeviceExt->TryCount);
            }
        }

        /* === Filtering phase === */
        if (ctx->DeviceExt->IsTargetDisk) {
            switch (ctx->IoControlCode) {
            case IOCTL_STORAGE_QUERY_PROPERTY:
                FilterHandleQueryProperty(ctx->PropertyId, buf, 0, (size_t)Irp->IoStatus.Information);
                break;
            case IOCTL_ATA_PASS_THROUGH_DIRECT:
            case IOCTL_ATA_PASS_THROUGH:
                FilterHandleAtaPassThrough(Irp, buf, 0, (size_t)Irp->IoStatus.Information);
                break;
            case IOCTL_SCSI_PASS_THROUGH_DIRECT:
            case IOCTL_SCSI_PASS_THROUGH:
                FilterHandleScsiPassThrough(Irp, buf, 0, (size_t)Irp->IoStatus.Information);
                break;
            }
        }
    }

    if (Irp->PendingReturned) IoMarkIrpPending(Irp);
    ExFreePoolWithTag(ctx, 'pmCS');
    return STATUS_SUCCESS;
}

NTSTATUS SsdFilterDispatch(_In_ PDEVICE_OBJECT DeviceObject, _Inout_ PIRP Irp)
{
    PFILTER_DEVICE_EXTENSION dx = (PFILTER_DEVICE_EXTENSION)DeviceObject->DeviceExtension;
    PIO_STACK_LOCATION irpSp;
    ULONG ioctl;

    if (DeviceObject == g_ControlDevice)
        return SlogHandleControlIrp(Irp);

    if (!dx->LowerDevice) {
        Irp->IoStatus.Status = STATUS_NO_SUCH_DEVICE;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return STATUS_NO_SUCH_DEVICE;
    }

    irpSp = IoGetCurrentIrpStackLocation(Irp);
    if (irpSp->MajorFunction != IRP_MJ_DEVICE_CONTROL) {
        IoSkipCurrentIrpStackLocation(Irp);
        return IoCallDriver(dx->LowerDevice, Irp);
    }

    ioctl = irpSp->Parameters.DeviceIoControl.IoControlCode;
    if (!ShouldIntercept(dx, ioctl)) {
        IoSkipCurrentIrpStackLocation(Irp);
        return IoCallDriver(dx->LowerDevice, Irp);
    }

    {
        PSSDFILTER_COMPLETION_CTX ctx = (PSSDFILTER_COMPLETION_CTX)
            ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*ctx), 'pmCS');
        if (!ctx) {
            Irp->IoStatus.Status = STATUS_INSUFFICIENT_RESOURCES;
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return STATUS_INSUFFICIENT_RESOURCES;
        }

        ctx->DeviceExt = dx;
        ctx->IoControlCode = ioctl;
        ctx->PropertyId = 0;
        if (ioctl == IOCTL_STORAGE_QUERY_PROPERTY &&
            irpSp->Parameters.DeviceIoControl.InputBufferLength >= sizeof(STORAGE_PROPERTY_QUERY)) {
            PSTORAGE_PROPERTY_QUERY pq = (PSTORAGE_PROPERTY_QUERY)Irp->AssociatedIrp.SystemBuffer;
            ctx->PropertyId = pq->PropertyId;
            ctx->QueryType = pq->QueryType;
        }
        IoCopyCurrentIrpStackLocationToNext(Irp);
        IoSetCompletionRoutine(Irp, IoCompletionRoutine, ctx, TRUE, TRUE, TRUE);
        return IoCallDriver(dx->LowerDevice, Irp);
    }
}
