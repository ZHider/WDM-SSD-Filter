/*++
Module Name: log.h — Boot-safe ring-buffer logger
--*/

#pragma once

#include "Driver.h"

#define SLOG_MAX_ENTRIES  2048
#define SLOG_MAX_MSG      128

#define SLOG_SRC_DRIVER    0
#define SLOG_SRC_ADDDEV    1
#define SLOG_SRC_DISPATCH  2
#define SLOG_SRC_COMPLETE  3
#define SLOG_SRC_FILTER    4
#define SLOG_SRC_REGISTRY  5

typedef struct _SLOG_ENTRY {
    LARGE_INTEGER Timestamp;
    ULONG         Sequence;
    USHORT        Source;
    USHORT        Line;
    CHAR          Message[SLOG_MAX_MSG];
} SLOG_ENTRY;

typedef struct _SLOG_BUFFER {
    volatile LONG HeadIndex;
    volatile ULONG Sequence;
    SLOG_ENTRY Entries[SLOG_MAX_ENTRIES];
} SLOG_BUFFER;

#define SLOG_DEVICE_NAME     L"\\Device\\SsdFilterLog"
#define SLOG_SYMLINK_NAME    L"\\DosDevices\\SsdFilterLog"
#define IOCTL_SSDFILTER_READ_LOG  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS)

extern SLOG_BUFFER* g_LogBuffer;
extern PDEVICE_OBJECT g_ControlDevice;
extern BOOLEAN g_LogEnabled;

VOID SlogInit(VOID);
VOID SlogCleanup(VOID);
VOID SlogWrite(_In_ USHORT Source, _In_ USHORT Line, _In_ PCSTR Format, ...);
NTSTATUS SlogCreateControlDevice(_In_ PDRIVER_OBJECT DriverObject);
NTSTATUS SlogHandleControlIrp(_Inout_ PIRP Irp);
VOID TrimTrailingSpaceA(_In_ PCSTR Src, _Out_writes_(DstSize) PSTR Dst, _In_ size_t DstSize);
#define LOG_DRV(fmt, ...)     do { if (g_LogEnabled) SlogWrite(SLOG_SRC_DRIVER,   __LINE__, fmt, ##__VA_ARGS__); } while(0)
#define LOG_ADD(fmt, ...)     do { if (g_LogEnabled) SlogWrite(SLOG_SRC_ADDDEV,   __LINE__, fmt, ##__VA_ARGS__); } while(0)
#define LOG_DIS(fmt, ...)     do { if (g_LogEnabled) SlogWrite(SLOG_SRC_DISPATCH, __LINE__, fmt, ##__VA_ARGS__); } while(0)
#define LOG_CMP(fmt, ...)     do { if (g_LogEnabled) SlogWrite(SLOG_SRC_COMPLETE, __LINE__, fmt, ##__VA_ARGS__); } while(0)
#define LOG_FLT(fmt, ...)     do { if (g_LogEnabled) SlogWrite(SLOG_SRC_FILTER,   __LINE__, fmt, ##__VA_ARGS__); } while(0)
#define LOG_REG(fmt, ...)     do { if (g_LogEnabled) SlogWrite(SLOG_SRC_REGISTRY, __LINE__, fmt, ##__VA_ARGS__); } while(0)
