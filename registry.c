/*++
Module Name: registry.c — Registry target disk list matching (ZwQueryValueKey)
--*/

#include "Driver.h"
#include "log.h"

static NTSTATUS RegistryLoadTargetList(
    _Out_writes_bytes_(BufSize) PWSTR List,
    _In_  ULONG  BufSize,
    _Out_ PULONG Count)
{
    UNICODE_STRING path;
    OBJECT_ATTRIBUTES oa;
    HANDLE key = NULL;
    NTSTATUS status;
    PWSTR p;
    ULONG n = 0;

    *Count = 0;
    RtlZeroMemory(List, BufSize);

    RtlInitUnicodeString(&path, SSDFILTER_REG_PATH);
    InitializeObjectAttributes(&oa, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);

    status = ZwOpenKey(&key, KEY_READ, &oa);
    if (!NT_SUCCESS(status)) {
        LOG_REG("ZwOpenKey failed: 0x%08X", status);
        return status;
    }

    UNICODE_STRING valName;
    RtlInitUnicodeString(&valName, SSDFILTER_REG_VALUE_TARGETS);

    ULONG dataLen = BufSize;
    status = ZwQueryValueKey(key, &valName, KeyValuePartialInformation,
                             List, BufSize, &dataLen);
    ZwClose(key);

    if (status == STATUS_BUFFER_TOO_SMALL) {
        LOG_REG("Registry value too large: need %lu, have %lu", dataLen, BufSize);
        return status;
    }
    if (!NT_SUCCESS(status)) {
        LOG_REG("ZwQueryValueKey failed: 0x%08X", status);
        return status;
    }

    PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)List;
    if (info->Type != REG_MULTI_SZ) {
        LOG_REG("Unexpected type: %lu (expected REG_MULTI_SZ=7)", info->Type);
        return STATUS_OBJECT_TYPE_MISMATCH;
    }

    /* Move raw string data to beginning of buffer, overwriting the struct */
    ULONG strLen = info->DataLength;
    PWSTR rawData = (PWSTR)info->Data;
    RtlMoveMemory(List, rawData, strLen);

    /* Count entries */
    p = List;
    while (strLen > sizeof(WCHAR) && *p) {
        ULONG slen = (ULONG)wcslen(p);
        LOG_REG("Entry[%lu]: '%ws'", n, p);
        n++;
        if (n >= MAX_TARGET_DISKS) break;
        p += slen + 1;
        strLen -= (ULONG)((slen + 1) * sizeof(WCHAR));
    }

    *Count = n;
    LOG_REG("Loaded %lu target disk entries", n);
    return STATUS_SUCCESS;
}

BOOLEAN RegistryIsDiskTargeted(_In_ PCWSTR DescSubstring, _In_ ULONG DiskNumber)
{
    WCHAR list[4096] = { 0 };
    ULONG count = 0;
    NTSTATUS status;

    status = RegistryLoadTargetList(list, sizeof(list), &count);
    if (!NT_SUCCESS(status) || count == 0)
        return FALSE;

    WCHAR diskStr[64] = L"";
    if (DiskNumber != 0xFFFFFFFF)
        RtlStringCchPrintfW(diskStr, ARRAYSIZE(diskStr), L"DiskNumber:%lu", DiskNumber);

    PWSTR p = list;
    while (*p) {
        LOG_REG("Check '%ws' in '%ws' d#='%ws'", p, DescSubstring, diskStr);
        if (DiskNumber != 0xFFFFFFFF && _wcsicmp(p, diskStr) == 0) {
            LOG_REG("MATCH by DiskNumber");
            return TRUE;
        }
        if (DescSubstring && wcslen(DescSubstring) > 0 &&
            wcsstr(DescSubstring, p) != NULL) {
            LOG_REG("MATCH by substring");
            return TRUE;
        }
        p += wcslen(p) + 1;
    }

    LOG_REG("No match for '%ws' '%ws'", DescSubstring, diskStr);
    return FALSE;
}
