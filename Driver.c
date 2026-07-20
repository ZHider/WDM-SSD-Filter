/*++
Module Name: Driver.c — Boot-start WDM filter entry + control device
--*/

#include "Driver.h"
#include "log.h"

NTSTATUS DriverEntry(
    _In_ PDRIVER_OBJECT  DriverObject,
    _In_ PUNICODE_STRING RegistryPath);

#ifdef ALLOC_PRAGMA
#pragma alloc_text(INIT, DriverEntry)
#endif

NTSTATUS DriverEntry(
    _In_ PDRIVER_OBJECT  DriverObject,
    _In_ PUNICODE_STRING RegistryPath)
{
    UNREFERENCED_PARAMETER(RegistryPath);

    SlogInit();

    DriverObject->DriverExtension->AddDevice = SsdFilterAddDevice;
    DriverObject->DriverUnload = SsdFilterUnload;
    for (ULONG i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; i++)
        DriverObject->MajorFunction[i] = SsdFilterPassThrough;
    DriverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] = SsdFilterDispatch;

    SlogCreateControlDevice(DriverObject);

    return STATUS_SUCCESS;
}

NTSTATUS SsdFilterAddDevice(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PDEVICE_OBJECT Pdo)
{
    PDEVICE_OBJECT filterDev = NULL;
    NTSTATUS status;

    status = IoCreateDevice(DriverObject, sizeof(FILTER_DEVICE_EXTENSION),
                            NULL, FILE_DEVICE_DISK, 0, FALSE, &filterDev);
    if (!NT_SUCCESS(status)) {
        LOG_ADD("IoCreateDevice failed: 0x%08X", status);
        return STATUS_SUCCESS;
    }

    PFILTER_DEVICE_EXTENSION dx = (PFILTER_DEVICE_EXTENSION)filterDev->DeviceExtension;
    RtlZeroMemory(dx, sizeof(*dx));
    dx->DiskNumber = 0xFFFFFFFF;

    dx->LowerDevice = IoAttachDeviceToDeviceStack(filterDev, Pdo);
    if (!dx->LowerDevice) {
        LOG_ADD("IoAttachDeviceToDeviceStack failed");
        IoDeleteDevice(filterDev);
        return STATUS_SUCCESS;
    }

    filterDev->Flags |= (dx->LowerDevice->Flags & (DO_BUFFERED_IO | DO_DIRECT_IO | DO_POWER_PAGABLE));
    filterDev->Flags &= ~DO_DEVICE_INITIALIZING;

    {
        WCHAR desc[128] = { 0 };
        ULONG len = 0;
        if (NT_SUCCESS(IoGetDeviceProperty(Pdo, DevicePropertyDeviceDescription,
                sizeof(desc) - sizeof(WCHAR), desc, &len)) && len > 0) {
            RtlStringCchCopyW(dx->DeviceDesc, ARRAYSIZE(dx->DeviceDesc), desc);
            LOG_ADD("Attached '%ws'", desc);
        } else {
            LOG_ADD("Attached <no description>");
        }
    }

    return STATUS_SUCCESS;
}

NTSTATUS SsdFilterPassThrough(_In_ PDEVICE_OBJECT DeviceObject, _Inout_ PIRP Irp)
{
    if (DeviceObject == g_ControlDevice)
        return SlogHandleControlIrp(Irp);

    PFILTER_DEVICE_EXTENSION dx = (PFILTER_DEVICE_EXTENSION)DeviceObject->DeviceExtension;
    if (!dx->LowerDevice) {
        Irp->IoStatus.Status = STATUS_NO_SUCH_DEVICE;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return STATUS_NO_SUCH_DEVICE;
    }
    IoSkipCurrentIrpStackLocation(Irp);
    return IoCallDriver(dx->LowerDevice, Irp);
}

VOID SsdFilterUnload(_In_ PDRIVER_OBJECT DriverObject)
{
    UNREFERENCED_PARAMETER(DriverObject);
    SlogCleanup();
}
