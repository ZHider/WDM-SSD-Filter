/*++
Module Name: readlog.c — User-mode ring-buffer reader
Usage:   readlog.exe [save.txt]
--*/

#include <windows.h>
#include <stdio.h>
#include <winioctl.h>

#define SLOG_MAX_ENTRIES  2048
#define SLOG_MAX_MSG      128

#define IOCTL_SSDFILTER_READ_LOG  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS)

typedef struct {
    LARGE_INTEGER Timestamp;
    ULONG         Sequence;
    USHORT        Source;
    USHORT        Line;
    CHAR          Message[SLOG_MAX_MSG];
} SLOG_ENTRY;

typedef struct {
    volatile LONG HeadIndex;
    volatile ULONG Sequence;
    SLOG_ENTRY Entries[SLOG_MAX_ENTRIES];
} SLOG_BUFFER;

static const char* SourceNames[] = {
    "DRIVER", "ADDDEV", "DISPATCH", "COMPLETE", "FILTER", "REGISTRY"
};

int wmain(int argc, wchar_t* argv[])
{
    HANDLE h = CreateFileW(L"\\\\.\\SsdFilterLog",
        GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        printf("Error: Cannot open \\\\.\\SsdFilterLog (0x%08X)\n", GetLastError());
        printf("Is the driver loaded?\n");
        return 1;
    }

    SLOG_BUFFER buf = { 0 };
    DWORD bytes = 0;
    BOOL ok = DeviceIoControl(h, IOCTL_SSDFILTER_READ_LOG,
        NULL, 0, &buf, sizeof(buf), &bytes, NULL);
    CloseHandle(h);

    if (!ok) {
        printf("Error: DeviceIoControl failed (0x%08X)\n", GetLastError());
        return 1;
    }

    FILE* file = NULL;
    if (argc >= 2) {
        _wfopen_s(&file, argv[1], L"w");
        if (!file) printf("Warning: Cannot open '%ws' for writing\n", argv[1]);
    }

    LONG count = (LONG)buf.HeadIndex;
    if (count > SLOG_MAX_ENTRIES) count = SLOG_MAX_ENTRIES;

    printf("=== SsdFilter Ring Buffer: %ld entries (seq %lu) ===\n\n", count, buf.Sequence);

    for (LONG i = 0; i < count; i++) {
        /* Start from the oldest entry */
        LONG idx = (buf.HeadIndex - count + i) % SLOG_MAX_ENTRIES;
        if (idx < 0) idx += SLOG_MAX_ENTRIES;

        SLOG_ENTRY* e = &buf.Entries[idx];
        if (e->Sequence == 0) continue;

        char line[256];
        snprintf(line, sizeof(line), "[%6lu] %-8s:%4hu | %s\n",
            e->Sequence,
            (e->Source < 6) ? SourceNames[e->Source] : "???",
            e->Line, e->Message);

        printf("%s", line);
        if (file) fputs(line, file);
    }

    if (file) {
        fclose(file);
        printf("\nSaved to '%ws'\n", argv[1]);
    }

    return 0;
}
