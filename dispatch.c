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
    /* Before matching: always intercept StorageDeviceProperty to ID the disk */
    if (!dx->Matched)
        return (ioctl == IOCTL_STORAGE_QUERY_PROPERTY);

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

        if (ctx->IoControlCode == IOCTL_STORAGE_QUERY_PROPERTY &&
            ctx->PropertyId == StorageDeviceProperty &&
            !ctx->DeviceExt->Matched &&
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

            /* Skip if truncated — wait for full buffer query */
            if (desc->Size > (ULONG)Irp->IoStatus.Information) {
                LOG_CMP("  Buffer truncated, waiting for full %lu bytes", desc->Size);
            } else {
                LOG_CMP("  Offsets: Vendor=%lu Product=%lu Revision=%lu Serial=%lu",
                        desc->VendorIdOffset, desc->ProductIdOffset,
                        desc->ProductRevisionOffset, desc->SerialNumberOffset);
                LOG_CMP("  Vendor='%s' Product='%s' Serial='%s'", vendor, product, serial);
                /* Trim trailing whitespace from vendor to avoid double spaces */
                CHAR vendorTrim[128] = "";
                CHAR productTrim[128] = "";
                if (vendor[0]) {
                    size_t vlen = strlen(vendor);
                    while (vlen > 0 && vendor[vlen - 1] == ' ') vlen--;
                    RtlStringCchCopyNA(vendorTrim, ARRAYSIZE(vendorTrim), vendor, vlen);
                }
                if (product[0]) {
                    size_t plen = strlen(product);
                    while (plen > 0 && product[plen - 1] == ' ') plen--;
                    RtlStringCchCopyNA(productTrim, ARRAYSIZE(productTrim), product, plen);
                }

                if (vendorTrim[0] || productTrim[0]) {
                    RtlStringCchPrintfW(ident, ARRAYSIZE(ident), L"%S %S", vendorTrim, productTrim);
                } else if (serial[0]) {
                    RtlStringCchPrintfW(ident, ARRAYSIZE(ident), L"SN:%S", serial);
                } else {
                    RtlStringCchPrintfW(ident, ARRAYSIZE(ident), L"BusType_%d", desc->BusType);
                }

                ctx->DeviceExt->Matched = TRUE;
                ctx->DeviceExt->IsTargetDisk = RegistryIsDiskTargeted(ident, ctx->DeviceExt->DiskNumber);

                LOG_CMP("Ident: '%ws' -> %s",
                        ident, ctx->DeviceExt->IsTargetDisk ? "TARGET" : "pass");
            }
        }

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
        ctx->QueryType = PropertyStandardQuery;
        if (ioctl == IOCTL_STORAGE_QUERY_PROPERTY &&
            irpSp->Parameters.DeviceIoControl.InputBufferLength >= sizeof(STORAGE_PROPERTY_QUERY)) {
            PSTORAGE_PROPERTY_QUERY pq = (PSTORAGE_PROPERTY_QUERY)Irp->AssociatedIrp.SystemBuffer;
            ctx->PropertyId = pq->PropertyId;
            ctx->QueryType = pq->QueryType;

            /* One-time: query disk number for DiskNumber:N matching */
            if (!dx->Matched) {
                STORAGE_DEVICE_NUMBER dnum = { 0 };
                KEVENT event;
                PIRP numIrp;
                IO_STATUS_BLOCK iosb;

                KeInitializeEvent(&event, NotificationEvent, FALSE);
                numIrp = IoBuildDeviceIoControlRequest(
                    IOCTL_STORAGE_GET_DEVICE_NUMBER,
                    dx->LowerDevice, NULL, 0,
                    &dnum, sizeof(dnum), TRUE, &event, &iosb);
                if (numIrp) {
                    NTSTATUS s = IoCallDriver(dx->LowerDevice, numIrp);
                    if (s == STATUS_PENDING)
                        KeWaitForSingleObject(&event, Executive, KernelMode, FALSE, NULL);
                    if (NT_SUCCESS(iosb.Status)) {
                        dx->DiskNumber = dnum.DeviceNumber;
                    }
                }
            }
        }
        IoCopyCurrentIrpStackLocationToNext(Irp);
        IoSetCompletionRoutine(Irp, IoCompletionRoutine, ctx, TRUE, TRUE, TRUE);
        return IoCallDriver(dx->LowerDevice, Irp);
    }
}
