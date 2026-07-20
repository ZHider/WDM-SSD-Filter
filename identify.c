/*++
Module Name: identify.c
Abstract: Queries the lower disk device for SerialNumber, ModelNumber,
          original SeekPenalty, and original TrimEnabled via
          IOCTL_STORAGE_QUERY_PROPERTY.
--*/

#include "Driver.h"

#ifdef ALLOC_PRAGMA
#pragma alloc_text(PAGE, QueryDeviceProperty)
#pragma alloc_text(PAGE, IdentifyQueryDiskInfo)
#endif

/*
 * Synchronous helper: send a single STORAGE_PROPERTY_QUERY down to the
 * lower target and retrieve the result.
 */
static NTSTATUS QueryDeviceProperty(
    _In_  WDFIOTARGET         LowerTarget,
    _In_  STORAGE_PROPERTY_ID PropertyId,
    _Out_writes_bytes_(OutBufSize) PVOID OutBuf,
    _In_  ULONG               OutBufSize,
    _Out_ PULONG              BytesReturned)
{
    NTSTATUS status;
    WDF_MEMORY_DESCRIPTOR inDesc, outDesc;
    STORAGE_PROPERTY_QUERY query = { 0 };
    ULONG returned = 0;

    PAGED_CODE();

    query.PropertyId = PropertyId;
    query.QueryType  = PropertyStandardQuery;

    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&inDesc, &query, sizeof(query));
    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&outDesc, OutBuf, OutBufSize);

    status = WdfIoTargetSendIoctlSynchronously(
        LowerTarget,
        NULL,                           /* WDFREQUEST  — none needed */
        IOCTL_STORAGE_QUERY_PROPERTY,
        &inDesc,
        &outDesc,
        NULL,                           /* RequestOptions */
        &returned);

    if (BytesReturned) *BytesReturned = returned;
    return status;
}

/* Trims trailing spaces from an ANSI string in-place */
static VOID TrimTrailingSpaces(_Inout_ PCHAR Str)
{
    LONG i = (LONG)strlen(Str) - 1;
    while (i >= 0 && Str[i] == ' ') Str[i--] = '\0';
}

NTSTATUS IdentifyQueryDiskInfo(
    _In_  WDFIOTARGET LowerTarget,
    _Out_writes_z_(SerialSize) PCHAR    SerialNumber,
    _In_                        ULONG   SerialSize,
    _Out_writes_z_(ModelSize)  PCHAR    ModelNumber,
    _In_                        ULONG   ModelSize,
    _Out_                       PBOOLEAN HasSeekPenalty,
    _Out_                       PBOOLEAN HasTrim)
{
    NTSTATUS status;
    PUCHAR   buf = NULL;
    ULONG    bufSize = 1024;

    PAGED_CODE();

    RtlZeroMemory(SerialNumber, SerialSize);
    RtlZeroMemory(ModelNumber, ModelSize);
    *HasSeekPenalty = TRUE;
    *HasTrim        = FALSE;

    buf = (PUCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, bufSize, 'dSfI');
    if (!buf) {
        DBG_ERR("IdentifyQueryDiskInfo: pool allocation failed");
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    /* ── 1. StorageDeviceProperty → SerialNumber & ModelNumber ── */
    {
        PSTORAGE_DEVICE_DESCRIPTOR desc;
        ULONG returned = 0;

        RtlZeroMemory(buf, bufSize);
        status = QueryDeviceProperty(LowerTarget, StorageDeviceProperty,
                                     buf, bufSize, &returned);
        if (NT_SUCCESS(status) && returned >= sizeof(STORAGE_DEVICE_DESCRIPTOR)) {
            desc = (PSTORAGE_DEVICE_DESCRIPTOR)buf;
            DebugDumpDeviceDescriptor(desc);

            if (desc->SerialNumberOffset &&
                desc->SerialNumberOffset < returned) {
                RtlStringCchCopyA(SerialNumber, SerialSize,
                                  (PCSTR)(buf + desc->SerialNumberOffset));
                TrimTrailingSpaces(SerialNumber);
                DBG_INFO("  SerialNumber = \"%s\"", SerialNumber);
            }

            if (desc->ProductIdOffset &&
                desc->ProductIdOffset < returned) {
                RtlStringCchCopyA(ModelNumber, ModelSize,
                                  (PCSTR)(buf + desc->ProductIdOffset));
                TrimTrailingSpaces(ModelNumber);
                DBG_INFO("  ModelNumber  = \"%s\"", ModelNumber);
            }
        } else {
            DBG_WARN("  StorageDeviceProperty query failed: 0x%08X", status);
        }
    }

    /* ── 2. StorageDeviceSeekPenaltyProperty ── */
    {
        DEVICE_SEEK_PENALTY_DESCRIPTOR spd = { 0 };
        ULONG returned = 0;

        status = QueryDeviceProperty(LowerTarget, StorageDeviceSeekPenaltyProperty,
                                     &spd, sizeof(spd), &returned);
        if (NT_SUCCESS(status)) {
            DebugDumpSeekPenalty(&spd);
            *HasSeekPenalty = spd.IncursSeekPenalty;
        } else {
            DBG_WARN("  SeekPenalty query failed: 0x%08X (assume HDD)", status);
        }
    }

    /* ── 3. StorageDeviceTrimProperty ── */
    {
        DEVICE_TRIM_DESCRIPTOR td = { 0 };
        ULONG returned = 0;

        status = QueryDeviceProperty(LowerTarget, StorageDeviceTrimProperty,
                                     &td, sizeof(td), &returned);
        if (NT_SUCCESS(status)) {
            DebugDumpTrim(&td);
            *HasTrim = td.TrimEnabled;
        } else {
            DBG_WARN("  Trim query failed: 0x%08X", status);
        }
    }

    ExFreePoolWithTag(buf, 'dSfI');
    return STATUS_SUCCESS;
}
