/*++
Module Name: dispatch.c — WDM IOCTL interception
--*/

#include "Driver.h"

typedef struct _SSDFILTER_COMPLETION_CTX {
    PFILTER_DEVICE_EXTENSION DeviceExt;
    ULONG                    IoControlCode;
    STORAGE_PROPERTY_ID      PropertyId;
    STORAGE_QUERY_TYPE       QueryType;
} SSDFILTER_COMPLETION_CTX, *PSSDFILTER_COMPLETION_CTX;
static BOOLEAN ShouldIntercept(PFILTER_DEVICE_EXTENSION dx, ULONG ioctl)
{
    /* One-time lazy match against registry TargetDisks */
    if (!dx->Matched) {
        dx->Matched = TRUE;
        if (dx->DeviceDesc[0]) {
            dx->IsTargetDisk = RegistryIsDiskTargeted(dx->DeviceDesc, 0);
        }
    }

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
    if (Irp->PendingReturned) IoMarkIrpPending(Irp);
    ExFreePoolWithTag(ctx, 'pmCS');
    return STATUS_SUCCESS;
}

NTSTATUS SsdFilterDispatch(_In_ PDEVICE_OBJECT DeviceObject, _Inout_ PIRP Irp)
{
    PFILTER_DEVICE_EXTENSION dx = (PFILTER_DEVICE_EXTENSION)DeviceObject->DeviceExtension;
    PIO_STACK_LOCATION irpSp;
    ULONG ioctl;

    if (!dx->LowerDevice) {
        Irp->IoStatus.Status = STATUS_NO_SUCH_DEVICE;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return STATUS_NO_SUCH_DEVICE;
    }

    irpSp = IoGetCurrentIrpStackLocation(Irp);
    if (irpSp->MajorFunction != IRP_MJ_DEVICE_CONTROL &&
        irpSp->MajorFunction != IRP_MJ_INTERNAL_DEVICE_CONTROL) {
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
        }

        IoCopyCurrentIrpStackLocationToNext(Irp);
        IoSetCompletionRoutine(Irp, IoCompletionRoutine, ctx, TRUE, TRUE, TRUE);
        return IoCallDriver(dx->LowerDevice, Irp);
    }
}
