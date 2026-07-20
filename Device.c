/*++
Module Name: Device.c
Abstract: Device creation and PnP initialization for the filter driver.
          Sets up the filter device, configures PnP callbacks, and
          creates the default I/O queue.
--*/

#include "Driver.h"

NTSTATUS FilterDeviceCreate(_Inout_ PWDFDEVICE_INIT DeviceInit)
{
    NTSTATUS                    status;
    WDFDEVICE                   device;
    PFILTER_DEVICE_CONTEXT      ctx;
    WDF_OBJECT_ATTRIBUTES       objAttr;
    WDF_PNPPOWER_EVENT_CALLBACKS pnpCallbacks;

    PAGED_CODE();

    DBG_INFO("FilterDeviceCreate: initializing filter device");

    /* Declare as a filter driver */
    WdfFdoInitSetFilter(DeviceInit);

    /* Register PnP callbacks — PrepareHardware is where we identify the disk */
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnpCallbacks);
    pnpCallbacks.EvtDevicePrepareHardware = EvtDevicePrepareHardware;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &pnpCallbacks);

    /* Create the device object with our context */
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&objAttr, FILTER_DEVICE_CONTEXT);
    status = WdfDeviceCreate(&DeviceInit, &objAttr, &device);
    if (!NT_SUCCESS(status)) {
        DBG_ERR("FilterDeviceCreate: WdfDeviceCreate failed 0x%08X", status);
        return status;
    }

    ctx = FilterGetContext(device);
    RtlZeroMemory(ctx, sizeof(*ctx));
    ctx->Device      = device;
    ctx->DiskNumber  = (ULONG)-1;
    ctx->IsTargetDisk = FALSE;

    /* Acquire the lower I/O target (next driver down the stack) */
    ctx->LowerTarget = WdfDeviceGetIoTarget(device);
    if (!ctx->LowerTarget) {
        DBG_ERR("FilterDeviceCreate: WdfDeviceGetIoTarget returned NULL");
        return STATUS_INVALID_DEVICE_STATE;
    }
    DBG_INFO("  LowerTarget: %p", ctx->LowerTarget);

    /* Create the default I/O queue (handles IOCTLs) */
    status = FilterQueueInitialize(device);
    if (!NT_SUCCESS(status)) {
        DBG_ERR("FilterDeviceCreate: FilterQueueInitialize failed 0x%08X", status);
        return status;
    }

    DBG_INFO("FilterDeviceCreate: SUCCESS, device %p", device);
    return STATUS_SUCCESS;
}
