/*++
Module Name: log.c — Ring-buffer logger, PASSIVE_LEVEL safe
--*/

#include "log.h"
#include <stdarg.h>

SLOG_BUFFER* g_LogBuffer = NULL;
PDEVICE_OBJECT g_ControlDevice = NULL;
BOOLEAN g_LogEnabled = FALSE;

VOID SlogInit(VOID)
{
    /* Check registry LogEnabled (REG_DWORD) */
    UNICODE_STRING path;
    OBJECT_ATTRIBUTES oa;
    HANDLE key = NULL;
    RtlInitUnicodeString(&path, SSDFILTER_REG_PATH);
    InitializeObjectAttributes(&oa, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&key, KEY_READ, &oa))) {
        UNICODE_STRING valName;
        RtlInitUnicodeString(&valName, L"LogEnabled");
        UCHAR buf[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + sizeof(ULONG)];
        ULONG bufLen = sizeof(buf);
        RtlZeroMemory(buf, sizeof(buf));

        if (NT_SUCCESS(ZwQueryValueKey(key, &valName, KeyValuePartialInformation,
                                        buf, sizeof(buf), &bufLen))) {
            PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)buf;
            if (info->Type == REG_DWORD && info->DataLength >= sizeof(ULONG))
                g_LogEnabled = (*(PULONG)info->Data) != 0;
        }
        ZwClose(key);
    }

    if (!g_LogEnabled) return;

    g_LogBuffer = (SLOG_BUFFER*)ExAllocatePool2(POOL_FLAG_NON_PAGED,
        sizeof(SLOG_BUFFER), 'goLS');
    if (!g_LogBuffer) { g_LogEnabled = FALSE; return; }
    RtlZeroMemory(g_LogBuffer, sizeof(*g_LogBuffer));
    LOG_DRV("Ring-buffer logger initialized");
}

VOID TrimTrailingSpaceA(_In_ PCSTR Src, _Out_writes_(DstSize) PSTR Dst, _In_ size_t DstSize)
{
    size_t len = strlen(Src);
    while (len > 0 && Src[len - 1] == ' ') len--;
    RtlStringCchCopyNA(Dst, DstSize, Src, len);
}

VOID SlogCleanup(VOID)
{
    if (g_ControlDevice) {
        UNICODE_STRING sym;
        RtlInitUnicodeString(&sym, SLOG_SYMLINK_NAME);
        IoDeleteSymbolicLink(&sym);
        IoDeleteDevice(g_ControlDevice);
        g_ControlDevice = NULL;
    }
    if (g_LogBuffer) {
        ExFreePoolWithTag(g_LogBuffer, 'goLS');
        g_LogBuffer = NULL;
    }
}

VOID SlogWrite(
    _In_ USHORT Source,
    _In_ USHORT Line,
    _In_ PCSTR  Format,
    ...)
{
    SLOG_BUFFER* buf = g_LogBuffer;
    if (!buf) return;

    LONG idx = InterlockedIncrement(&buf->HeadIndex) - 1;
    idx = idx % SLOG_MAX_ENTRIES;
    if (idx < 0) idx += SLOG_MAX_ENTRIES;

    SLOG_ENTRY* entry = &buf->Entries[idx];
    entry->Timestamp = KeQueryPerformanceCounter(NULL);
    entry->Sequence  = InterlockedIncrement((volatile LONG*)&buf->Sequence);
    entry->Source    = Source;
    entry->Line      = Line;

    va_list args;
    va_start(args, Format);
    RtlStringCchVPrintfA(entry->Message, SLOG_MAX_MSG, Format, args);
    va_end(args);
}

NTSTATUS SlogHandleControlIrp(_Inout_ PIRP Irp)
{
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;
    ULONG info = 0;

    switch (sp->MajorFunction) {
    case IRP_MJ_CREATE:
    case IRP_MJ_CLOSE:
        status = STATUS_SUCCESS;
        break;

    case IRP_MJ_DEVICE_CONTROL:
        if (sp->Parameters.DeviceIoControl.IoControlCode == IOCTL_SSDFILTER_READ_LOG) {
            SLOG_BUFFER* buf = g_LogBuffer;
            ULONG outLen = sp->Parameters.DeviceIoControl.OutputBufferLength;

            if (buf && outLen >= sizeof(*buf)) {
                RtlCopyMemory(Irp->AssociatedIrp.SystemBuffer, buf, sizeof(*buf));
                info = sizeof(*buf);
                status = STATUS_SUCCESS;
            } else if (!buf) {
                status = STATUS_NOT_FOUND;
            } else {
                status = STATUS_BUFFER_TOO_SMALL;
            }
        }
        break;
    }

    Irp->IoStatus.Status = status;
    Irp->IoStatus.Information = info;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return status;
}

NTSTATUS SlogCreateControlDevice(_In_ PDRIVER_OBJECT DriverObject)
{
    if (!g_LogEnabled) return STATUS_SUCCESS;
    UNICODE_STRING devName, symName;
    NTSTATUS status;

    RtlInitUnicodeString(&devName, SLOG_DEVICE_NAME);
    status = IoCreateDevice(DriverObject, 0,
        &devName, FILE_DEVICE_UNKNOWN, 0, FALSE, &g_ControlDevice);
    if (!NT_SUCCESS(status)) {
        LOG_DRV("Control device creation failed: 0x%08X", status);
        return status;
    }

    g_ControlDevice->Flags |= DO_BUFFERED_IO;
    g_ControlDevice->Flags &= ~DO_DEVICE_INITIALIZING;

    RtlInitUnicodeString(&symName, SLOG_SYMLINK_NAME);
    status = IoCreateSymbolicLink(&symName, &devName);

    LOG_DRV("Control device created: symlink status=0x%08X", status);
    return STATUS_SUCCESS;
}
