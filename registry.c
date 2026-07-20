/*++
Module Name: registry.c
Abstract: Reads the target disk list from registry (REG_MULTI_SZ).
Matching supports: serial number, "DiskNumber:N", and "Model_Serial".
--*/

#include "Driver.h"

#ifdef ALLOC_PRAGMA
#pragma alloc_text(PAGE, RegistryLoadTargetList)
#pragma alloc_text(PAGE, RegistryIsDiskTargeted)
#endif

NTSTATUS RegistryLoadTargetList(
    _Out_writes_bytes_(TargetListSize) PWSTR  TargetList,
    _In_                                ULONG  TargetListSize,
    _Out_                               PULONG Count)
{
    NTSTATUS status;
    RTL_QUERY_REGISTRY_TABLE qtable[2] = { 0 };
    UNICODE_STRING regPath;
    PWSTR p;
    ULONG count = 0;

    PAGED_CODE();

    *Count = 0;
    RtlZeroMemory(TargetList, TargetListSize);

    RtlInitUnicodeString(&regPath, SSDFILTER_REG_PATH);
    DBG_INFO("Registry: opening key %wZ", &regPath);

    qtable[0].Flags         = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_REQUIRED;
    qtable[0].Name          = SSDFILTER_REG_VALUE_TARGETS;
    qtable[0].EntryContext  = TargetList;
    qtable[0].DefaultType   = REG_MULTI_SZ;
    qtable[0].DefaultData   = NULL;
    qtable[0].DefaultLength = 0;

    status = RtlQueryRegistryValues(
        RTL_REGISTRY_ABSOLUTE,
        regPath.Buffer,
        qtable,
        NULL,
        NULL);

    if (!NT_SUCCESS(status)) {
        DBG_WARN("Registry: RtlQueryRegistryValues failed 0x%08X (key/value may not exist)", status);
        return status;
    }

    /* Count entries and log them */
    p = TargetList;
    while (*p) {
        count++;
        if (count >= MAX_TARGET_DISKS) break;
        DBG_INFO("Registry: target entry [%lu] = \"%ws\"", count - 1, p);
        p += wcslen(p) + 1;
    }

    *Count = count;
    DBG_INFO("Registry: loaded %lu target disk(s)", count);
    return STATUS_SUCCESS;
}

BOOLEAN RegistryIsDiskTargeted(
    _In_ PCWSTR SerialNumber,
    _In_ ULONG  DiskNumber)
{
    WCHAR   list[4096] = { 0 };
    ULONG   count = 0;
    PWSTR   p;
    BOOLEAN found = FALSE;
    WCHAR   diskNumStr[64];
    NTSTATUS status;

    PAGED_CODE();

    status = RegistryLoadTargetList(list, sizeof(list), &count);
    if (!NT_SUCCESS(status) || count == 0) {
        DBG_TRACE("RegistryIsDiskTargeted: no target list or empty");
        return FALSE;
    }

    RtlStringCchPrintfW(diskNumStr, ARRAYSIZE(diskNumStr), L"DiskNumber:%lu", DiskNumber);

    p = list;
    while (*p && !found) {
        DBG_TRACE("  comparing entry \"%ws\" vs serial=\"%ws\" diskNum=\"%ws\"",
                  p,
                  SerialNumber ? SerialNumber : L"(null)",
                  diskNumStr);

        /* Match by DiskNumber:N */
        if (_wcsicmp(p, diskNumStr) == 0) {
            DBG_INFO("  MATCH by DiskNumber: %lu", DiskNumber);
            found = TRUE;
            break;
        }

        /* Match by SerialNumber */
        if (SerialNumber && wcslen(SerialNumber) > 0) {
            if (_wcsicmp(p, SerialNumber) == 0) {
                DBG_INFO("  MATCH by SerialNumber: \"%ws\"", p);
                found = TRUE;
                break;
            }
        }

        p += wcslen(p) + 1;
    }

    DBG_INFO("RegistryIsDiskTargeted: Disk#%lu Serial=\"%ws\" => %s",
             DiskNumber,
             SerialNumber ? SerialNumber : L"(null)",
             found ? "TARGETED" : "not targeted");

    return found;
}
