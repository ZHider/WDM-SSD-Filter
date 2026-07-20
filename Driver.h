/*++
Module Name: Driver.h — WDM Boot-Start filter
--*/

#pragma once

#include <ntddk.h>
#include <ntddstor.h>
#include <ntdddisk.h>
#include <ntddscsi.h>
#include <ata.h>
#include <ntstrsafe.h>

#define SSDFILTER_REG_PATH \
    L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\SsdFilter\\Parameters"
#define SSDFILTER_REG_VALUE_TARGETS  L"TargetDisks"
#define MAX_TARGET_DISKS  32

#define DBG_ERR(fmt, ...)
#define DBG_WARN(fmt, ...)
#define DBG_INFO(fmt, ...)
#define DBG_TRACE(fmt, ...)

typedef struct _FILTER_DEVICE_EXTENSION {
    PDEVICE_OBJECT  SelfDevice;
    PDEVICE_OBJECT  LowerDevice;
    BOOLEAN         IsTargetDisk;
    BOOLEAN         Matched;
    WCHAR           DeviceDesc[128];
} FILTER_DEVICE_EXTENSION, *PFILTER_DEVICE_EXTENSION;

DRIVER_INITIALIZE DriverEntry;
DRIVER_ADD_DEVICE SsdFilterAddDevice;
DRIVER_UNLOAD     SsdFilterUnload;
NTSTATUS SsdFilterPassThrough(_In_ PDEVICE_OBJECT, _Inout_ PIRP);
NTSTATUS SsdFilterDispatch(_In_ PDEVICE_OBJECT, _Inout_ PIRP);
NTSTATUS FilterHandleQueryProperty(_In_ STORAGE_PROPERTY_ID, _In_ PVOID, _In_ size_t, _In_ size_t);
NTSTATUS FilterHandleAtaPassThrough(_In_ PIRP, _In_ PVOID, _In_ size_t, _In_ size_t);
NTSTATUS FilterHandleScsiPassThrough(_In_ PIRP, _In_ PVOID, _In_ size_t, _In_ size_t);
PCSTR  DebugPropertyIdToString(_In_ STORAGE_PROPERTY_ID);
BOOLEAN RegistryIsDiskTargeted(_In_ PCWSTR, _In_ ULONG);
