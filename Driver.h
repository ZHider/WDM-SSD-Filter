/*++
Module Name: Driver.h
Abstract: Public header for SsdFilter — SSD spoofing upper filter driver.
Environment: Kernel-mode Driver Framework (KMDF), Windows 11
--*/

#pragma once

#include <ntddk.h>
#include <wdf.h>
#include <ntddstor.h>
#include <ntdddisk.h>
#include <ntddscsi.h>
#include <ata.h>
#include <initguid.h>
#include <devguid.h>
#include <ntstrsafe.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ───────── Debug Macros (DbgPrintEx) ───────── */
#define SSDFILTER_DBG_COMPONENT   0x00001000
#define SSDFILTER_DBG_LEVEL_ERR   0
#define SSDFILTER_DBG_LEVEL_WARN  1
#define SSDFILTER_DBG_LEVEL_INFO  2
#define SSDFILTER_DBG_LEVEL_TRACE 3

#if DBG
#define SSDFILTER_DBG_LEVEL       SSDFILTER_DBG_LEVEL_TRACE
#else
#define SSDFILTER_DBG_LEVEL       SSDFILTER_DBG_LEVEL_INFO
#endif

#define DBG_PRINT(level, fmt, ...) \
    do { \
        if ((level) <= SSDFILTER_DBG_LEVEL) { \
            DbgPrintEx(DPFLTR_IHVDRIVER_ID, (level), \
                "[SsdFilter] " fmt "\n", ##__VA_ARGS__); \
        } \
    } while (0)

#define DBG_ERR(fmt, ...)   DBG_PRINT(SSDFILTER_DBG_LEVEL_ERR,   "ERR   " fmt, ##__VA_ARGS__)
#define DBG_WARN(fmt, ...)  DBG_PRINT(SSDFILTER_DBG_LEVEL_WARN,  "WARN  " fmt, ##__VA_ARGS__)
#define DBG_INFO(fmt, ...)  DBG_PRINT(SSDFILTER_DBG_LEVEL_INFO,  "INFO  " fmt, ##__VA_ARGS__)
#define DBG_TRACE(fmt, ...) DBG_PRINT(SSDFILTER_DBG_LEVEL_TRACE, "TRACE " fmt, ##__VA_ARGS__)

/* ───────── Registry ───────── */
#define SSDFILTER_REG_PATH \
    L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\SsdFilter\\Parameters"
#define SSDFILTER_REG_VALUE_TARGETS  L"TargetDisks"
#define MAX_TARGET_DISKS  32

/* ───────── Device Context ───────── */
typedef struct _FILTER_DEVICE_CONTEXT {
    WDFDEVICE       Device;
    WDFIOTARGET     LowerTarget;
    BOOLEAN         IsTargetDisk;
    ULONG           DiskNumber;
    CHAR            SerialNumber[64];
    CHAR            ModelNumber[128];
    BOOLEAN         OriginalSeekPenalty;
    BOOLEAN         OriginalTrimEnabled;
} FILTER_DEVICE_CONTEXT, *PFILTER_DEVICE_CONTEXT;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(FILTER_DEVICE_CONTEXT, FilterGetContext)

/* ───────── Completion Context ─────────
 * Passed to the I/O completion routine so it knows which IOCTL
 * was intercepted and which device context to patch.
 */
typedef struct _FILTER_COMPLETION_CONTEXT {
    PFILTER_DEVICE_CONTEXT DeviceCtx;
    ULONG                  IoControlCode;
    STORAGE_PROPERTY_ID    PropertyId;    /* Pre-read before forward (METHOD_BUFFERED overwrites input) */
    STORAGE_QUERY_TYPE     QueryType;
} FILTER_COMPLETION_CONTEXT, *PFILTER_COMPLETION_CONTEXT;

/* ═══════════════════════════════════════════
 *  Function Declarations
 * ═══════════════════════════════════════════ */

/* debug.c */
PCSTR DebugPropertyIdToString(_In_ STORAGE_PROPERTY_ID Id);
VOID  DebugDumpDeviceDescriptor(_In_ PSTORAGE_DEVICE_DESCRIPTOR Desc);
VOID  DebugDumpSeekPenalty(_In_ PDEVICE_SEEK_PENALTY_DESCRIPTOR Desc);
VOID  DebugDumpTrim(_In_ PDEVICE_TRIM_DESCRIPTOR Desc);

/* registry.c */
NTSTATUS RegistryLoadTargetList(
    _Out_writes_bytes_(TargetListSize) PWSTR  TargetList,
    _In_                                ULONG  TargetListSize,
    _Out_                               PULONG Count);
BOOLEAN RegistryIsDiskTargeted(
    _In_ PCWSTR SerialNumber,
    _In_ ULONG  DiskNumber);

/* identify.c */
NTSTATUS IdentifyQueryDiskInfo(
    _In_  WDFIOTARGET LowerTarget,
    _Out_writes_z_(SerialSize) PCHAR    SerialNumber,
    _In_                        ULONG   SerialSize,
    _Out_writes_z_(ModelSize)  PCHAR    ModelNumber,
    _In_                        ULONG   ModelSize,
    _Out_                       PBOOLEAN HasSeekPenalty,
    _Out_                       PBOOLEAN HasTrim);

/* filter.c */
BOOLEAN  FilterShouldIntercept(_In_ PFILTER_DEVICE_CONTEXT ctx, _In_ ULONG IoControlCode);
NTSTATUS FilterHandleQueryProperty(
    _In_ PFILTER_DEVICE_CONTEXT ctx,
    _In_ STORAGE_PROPERTY_ID    PropertyId,
    _In_ STORAGE_QUERY_TYPE     QueryType,
    _In_ PVOID                  OutputBuffer,
    _In_ size_t                 OutputLength,
    _In_ size_t                 Information);
NTSTATUS FilterHandleAtaPassThrough(
    _In_ PFILTER_DEVICE_CONTEXT ctx,
    _In_ WDFREQUEST             Request,
    _In_ PVOID                  OutputBuffer,
    _In_ size_t                 OutputLength,
    _In_ size_t                 Information);
NTSTATUS FilterHandleScsiPassThrough(
    _In_ PFILTER_DEVICE_CONTEXT ctx,
    _In_ WDFREQUEST             Request,
    _In_ PVOID                  OutputBuffer,
    _In_ size_t                 OutputLength,
    _In_ size_t                 Information);

/* Device.c */
NTSTATUS FilterDeviceCreate(_Inout_ PWDFDEVICE_INIT DeviceInit);

/* Queue.c */
NTSTATUS FilterQueueInitialize(_In_ WDFDEVICE Device);

/* Driver.c */
DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD          EvtDeviceAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE    EvtDevicePrepareHardware;
EVT_WDF_OBJECT_CONTEXT_CLEANUP     EvtDriverContextCleanup;

/* Queue.c — IOCTL dispatch */
EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL          EvtIoDeviceControl;
EVT_WDF_IO_QUEUE_IO_INTERNAL_DEVICE_CONTROL EvtIoInternalDeviceControl;
EVT_WDF_IO_QUEUE_IO_STOP                    EvtIoStop;

#ifdef __cplusplus
}
#endif
