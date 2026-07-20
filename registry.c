/*++
Module Name: registry.c — WDM version
Abstract: Registry target disk list matching.
--*/

#include "Driver.h"

static NTSTATUS RegistryLoadTargetList(_Out_writes_bytes_(BufSize) PWSTR List, _In_ ULONG BufSize, _Out_ PULONG Count)
{
    RTL_QUERY_REGISTRY_TABLE qt[2] = { 0 };
    UNICODE_STRING path;
    NTSTATUS status;
    PWSTR p;
    ULONG n = 0;

    *Count = 0;
    RtlZeroMemory(List, BufSize);
    RtlInitUnicodeString(&path, SSDFILTER_REG_PATH);

    qt[0].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_REQUIRED;
    qt[0].Name = SSDFILTER_REG_VALUE_TARGETS;
    qt[0].EntryContext = List;
    qt[0].DefaultType = REG_MULTI_SZ;
    qt[0].DefaultData = NULL;
    qt[0].DefaultLength = 0;

    status = RtlQueryRegistryValues(RTL_REGISTRY_ABSOLUTE, path.Buffer, qt, NULL, NULL);
    if (!NT_SUCCESS(status)) return status;

    p = List;
    while (*p) { n++; p += wcslen(p) + 1; if (n >= MAX_TARGET_DISKS) break; }
    *Count = n;
    return STATUS_SUCCESS;
}

BOOLEAN RegistryIsDiskTargeted(_In_ PCWSTR DescSubstring, _In_ ULONG DiskNumber)
{
    WCHAR list[4096] = { 0 };
    ULONG count = 0;
    PWSTR p;
    WCHAR diskStr[64];
    NTSTATUS status;


    status = RegistryLoadTargetList(list, sizeof(list), &count);
    if (!NT_SUCCESS(status) || count == 0) return FALSE;

    RtlStringCchPrintfW(diskStr, ARRAYSIZE(diskStr), L"DiskNumber:%lu", DiskNumber);

    p = list;
    while (*p) {
        /* exact match by DiskNumber:N */
        if (_wcsicmp(p, diskStr) == 0) return TRUE;
        /* substring match against device description */
        if (DescSubstring && wcslen(DescSubstring) > 0 && wcsstr(DescSubstring, p) != NULL) return TRUE;
        p += wcslen(p) + 1;
    }
    return FALSE;
}
