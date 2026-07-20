/*++
Module Name: Queue.c
Abstract: I/O queue initialization and IOCTL dispatch with completion-
          routine interception. Requests for target disks go through
          a completion routine that patches the output buffer to
          spoof SSD characteristics.
--*/

#include "Driver.h"

/*
 * Completion routine — invoked after the lower driver finishes the
 * IOCTL. We patch the output buffer here so the caller sees SSD
 * characteristics instead of the real HDD values.
 */
static VOID FilterIoCompletion(
    _In_ WDFREQUEST                  Request,
    _In_ WDFIOTARGET                 Target,
    _In_ PWDF_REQUEST_COMPLETION_PARAMS Params,
    _In_ WDFCONTEXT                  Context)
{
    PFILTER_COMPLETION_CONTEXT compCtx;
    NTSTATUS compStatus;
    ULONG_PTR info;
    PVOID  outBuf = NULL;
    size_t outLen = 0;

    UNREFERENCED_PARAMETER(Target);

    compCtx    = (PFILTER_COMPLETION_CONTEXT)Context;
    compStatus = Params->IoStatus.Status;
    info       = Params->IoStatus.Information;

    DBG_TRACE("  CompletionRoutine: status=0x%08X info=%llu IOCTL=0x%08X",
              compStatus, (ULONG64)info, compCtx->IoControlCode);

    if (NT_SUCCESS(compStatus) && info > 0) {
        /* Retrieve the output buffer.  For METHOD_BUFFERED / METHOD_DIRECT
         * IOCTLs this is the buffer the lower driver wrote the response into.
         * We pass 0 for MinimumRequiredLength to avoid failing when the
         * buffer is smaller than expected — the handler checks sizes. */
        if (NT_SUCCESS(WdfRequestRetrieveOutputBuffer(Request, 0,
                                                       &outBuf, &outLen))) {
            switch (compCtx->IoControlCode) {
            case IOCTL_STORAGE_QUERY_PROPERTY:
                FilterHandleQueryProperty(compCtx->DeviceCtx,
                                          compCtx->PropertyId,
                                          compCtx->QueryType,
                                          outBuf, outLen, (size_t)info);
                break;
            case IOCTL_ATA_PASS_THROUGH_DIRECT:
            case IOCTL_ATA_PASS_THROUGH:
                FilterHandleAtaPassThrough(compCtx->DeviceCtx, Request,
                                           outBuf, outLen, (size_t)info);
                break;
            case IOCTL_SCSI_PASS_THROUGH_DIRECT:
            case IOCTL_SCSI_PASS_THROUGH:
                FilterHandleScsiPassThrough(compCtx->DeviceCtx, Request,
                                            outBuf, outLen, (size_t)info);
                break;
            }
        }
    }

    /* Free the completion context allocated in the dispatch routine */
    ExFreePoolWithTag(compCtx, 'pmCS');

    /* Complete the original request with the (possibly unchanged) status */
    WdfRequestCompleteWithInformation(Request, compStatus, info);
}

/* ──── Queue Initialization ──── */

NTSTATUS FilterQueueInitialize(_In_ WDFDEVICE Device)
{
    WDF_IO_QUEUE_CONFIG queueConfig;
    WDFQUEUE queue;
    NTSTATUS status;

    PAGED_CODE();

    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&queueConfig,
                                           WdfIoQueueDispatchParallel);

    queueConfig.EvtIoDeviceControl         = EvtIoDeviceControl;
    queueConfig.EvtIoInternalDeviceControl = EvtIoInternalDeviceControl;
    queueConfig.EvtIoStop                  = EvtIoStop;

    status = WdfIoQueueCreate(Device, &queueConfig,
                              WDF_NO_OBJECT_ATTRIBUTES, &queue);
    if (!NT_SUCCESS(status)) {
        DBG_ERR("FilterQueueInitialize: WdfIoQueueCreate failed 0x%08X", status);
        return status;
    }

    DBG_INFO("FilterQueueInitialize: queue %p created", queue);
    return STATUS_SUCCESS;
}

/* ──── IOCTL Dispatch ──── */

VOID EvtIoDeviceControl(
    _In_ WDFQUEUE   Queue,
    _In_ WDFREQUEST Request,
    _In_ size_t     OutputBufferLength,
    _In_ size_t     InputBufferLength,
    _In_ ULONG      IoControlCode)
{
    WDFDEVICE device = WdfIoQueueGetDevice(Queue);
    PFILTER_DEVICE_CONTEXT ctx = FilterGetContext(device);
    PFILTER_COMPLETION_CONTEXT compCtx = NULL;
    BOOLEAN intercept;

    UNREFERENCED_PARAMETER(InputBufferLength);
    UNREFERENCED_PARAMETER(OutputBufferLength);

    intercept = FilterShouldIntercept(ctx, IoControlCode);

    DBG_TRACE("IoDeviceControl: IOCTL=0x%08X Target=%d Intercept=%d",
              IoControlCode, ctx->IsTargetDisk, intercept);

    if (!intercept) {
        WdfRequestSend(Request, ctx->LowerTarget, WDF_NO_SEND_OPTIONS);
        return;
    }

    /*
     * Intercepted path: allocate a completion context so our completion
     * routine knows which IOCTL and device context to use for patching.
     */
    compCtx = (PFILTER_COMPLETION_CONTEXT)ExAllocatePool2(
        POOL_FLAG_NON_PAGED, sizeof(*compCtx), 'pmCS');
    if (!compCtx) {
        DBG_ERR("IoDeviceControl: failed to allocate completion context");
        WdfRequestComplete(Request, STATUS_INSUFFICIENT_RESOURCES);
        return;
    }

    compCtx->DeviceCtx     = ctx;
    compCtx->IoControlCode = IoControlCode;
    compCtx->PropertyId    = StorageDeviceSeekPenaltyProperty; /* default */
    compCtx->QueryType     = PropertyStandardQuery;

    /*
     * For IOCTL_STORAGE_QUERY_PROPERTY, read the STORAGE_PROPERTY_QUERY
     * from the input buffer NOW — before forwarding.  METHOD_BUFFERED
     * means the lower driver will overwrite the input area with output
     * data, so by the time our completion routine runs, the original
     * query is gone.
     */
    if (IoControlCode == IOCTL_STORAGE_QUERY_PROPERTY) {
        PVOID  queryBuf = NULL;
        size_t queryLen = 0;
        if (NT_SUCCESS(WdfRequestRetrieveInputBuffer(Request, sizeof(STORAGE_PROPERTY_QUERY),
                                                      &queryBuf, &queryLen))) {
            PSTORAGE_PROPERTY_QUERY pq = (PSTORAGE_PROPERTY_QUERY)queryBuf;
            compCtx->PropertyId = pq->PropertyId;
            compCtx->QueryType  = pq->QueryType;
        }
    }

    WdfRequestSetCompletionRoutine(Request, FilterIoCompletion, compCtx);
    DBG_INFO("  -> INTERCEPTING IOCTL 0x%08X", IoControlCode);

    /* Forward to lower driver; completion routine fires on the way back.
     * If WdfRequestSend fails, the completion routine is NOT called,
     * so we free the context here. */
    if (!WdfRequestSend(Request, ctx->LowerTarget, WDF_NO_SEND_OPTIONS)) {
        DBG_ERR("IoDeviceControl: WdfRequestSend failed");
        ExFreePoolWithTag(compCtx, 'pmCS');
    }
}


VOID EvtIoInternalDeviceControl(
    _In_ WDFQUEUE   Queue,
    _In_ WDFREQUEST Request,
    _In_ size_t     OutputBufferLength,
    _In_ size_t     InputBufferLength,
    _In_ ULONG      IoControlCode)
{
    WDFDEVICE device = WdfIoQueueGetDevice(Queue);
    PFILTER_DEVICE_CONTEXT ctx = FilterGetContext(device);
    PFILTER_COMPLETION_CONTEXT compCtx = NULL;
    BOOLEAN intercept;

    UNREFERENCED_PARAMETER(InputBufferLength);
    UNREFERENCED_PARAMETER(OutputBufferLength);

    intercept = FilterShouldIntercept(ctx, IoControlCode);

    DBG_TRACE("InternalIoDeviceControl: IOCTL=0x%08X Target=%d Intercept=%d",
              IoControlCode, ctx->IsTargetDisk, intercept);

    if (!intercept) {
        WdfRequestSend(Request, ctx->LowerTarget, WDF_NO_SEND_OPTIONS);
        return;
    }

    compCtx = (PFILTER_COMPLETION_CONTEXT)ExAllocatePool2(
        POOL_FLAG_NON_PAGED, sizeof(*compCtx), 'pmCS');
    if (!compCtx) {
        DBG_ERR("InternalIoDeviceControl: failed to allocate completion context");
        WdfRequestComplete(Request, STATUS_INSUFFICIENT_RESOURCES);
        return;
    }

    compCtx->DeviceCtx     = ctx;
    compCtx->IoControlCode = IoControlCode;
    compCtx->PropertyId    = StorageDeviceSeekPenaltyProperty;
    compCtx->QueryType     = PropertyStandardQuery;

    if (IoControlCode == IOCTL_STORAGE_QUERY_PROPERTY) {
        PVOID  queryBuf = NULL;
        size_t queryLen = 0;
        if (NT_SUCCESS(WdfRequestRetrieveInputBuffer(Request, sizeof(STORAGE_PROPERTY_QUERY),
                                                      &queryBuf, &queryLen))) {
            PSTORAGE_PROPERTY_QUERY pq = (PSTORAGE_PROPERTY_QUERY)queryBuf;
            compCtx->PropertyId = pq->PropertyId;
            compCtx->QueryType  = pq->QueryType;
        }
    }

    WdfRequestSetCompletionRoutine(Request, FilterIoCompletion, compCtx);
    DBG_INFO("  -> INTERCEPTING internal IOCTL 0x%08X", IoControlCode);

    if (!WdfRequestSend(Request, ctx->LowerTarget, WDF_NO_SEND_OPTIONS)) {
        DBG_ERR("InternalIoDeviceControl: WdfRequestSend failed");
        ExFreePoolWithTag(compCtx, 'pmCS');
    }
}

VOID EvtIoStop(
    _In_ WDFQUEUE   Queue,
    _In_ WDFREQUEST Request,
    _In_ ULONG      ActionFlags)
{
    UNREFERENCED_PARAMETER(Queue);

    DBG_TRACE("EvtIoStop: ActionFlags=0x%08X", ActionFlags);

    /*
     * Acknowledge the stop so the framework can proceed with device
     * power-down or removal.  Requeue=TRUE means the request will be
     * re-delivered when the device restarts.
     */
    WdfRequestStopAcknowledge(Request, TRUE);
}
