/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test a single non-cached write larger than the system address space can map at once
 * COPYRIGHT:   Copyright 2026 mikuta0407 <mikuta0407@mikuta0407.net>
 */

#include "precomp.h"

#define LARGE_NC_BYTES (456UL * 1024 * 1024)
#define LARGE_NC_TRIM 1000
#define LARGE_NC_STRIDE (16UL * 1024 * 1024)

static
ULONG
PageStamp(
    _In_ ULONG Offset)
{
    return (Offset >> 12) * 0x9E3779B1UL + 0x5A5A5A5A;
}

START_TEST(NtWriteFileNonCachedLarge)
{
    WCHAR TempPath[MAX_PATH], FileName[MAX_PATH];
    FILE_END_OF_FILE_INFO EndOfFile;
    LARGE_INTEGER Position, Size;
    ULONG Offset, Stamp, Wrong = 0, Checked = 0;
    DWORD Bytes = 0;
    PUCHAR Buffer;
    HANDLE File;
    BOOL Ok;

    Buffer = VirtualAlloc(NULL, LARGE_NC_BYTES, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    ok(Buffer != NULL, "VirtualAlloc failed: %lu\n", GetLastError());
    if (Buffer == NULL)
        return;
    for (Offset = 0; Offset < LARGE_NC_BYTES; Offset += PAGE_SIZE)
    {
        Stamp = PageStamp(Offset);
        RtlCopyMemory(Buffer + Offset, &Stamp, sizeof(Stamp));
        RtlCopyMemory(Buffer + Offset + PAGE_SIZE - sizeof(Stamp), &Stamp, sizeof(Stamp));
    }

    ok(GetTempPathW(MAX_PATH, TempPath) != 0, "GetTempPathW failed: %lu\n", GetLastError());
    ok(GetTempFileNameW(TempPath, L"ncl", 0, FileName) != 0, "GetTempFileNameW failed: %lu\n", GetLastError());
    ok(DeleteFileW(FileName), "DeleteFileW failed: %lu\n", GetLastError());

    File = CreateFileW(FileName, GENERIC_WRITE | DELETE, FILE_SHARE_DELETE, NULL, CREATE_NEW,
                       FILE_ATTRIBUTE_NORMAL | FILE_FLAG_NO_BUFFERING | FILE_FLAG_WRITE_THROUGH, NULL);
    ok(File != INVALID_HANDLE_VALUE, "CreateFileW failed: %lu\n", GetLastError());
    if (File == INVALID_HANDLE_VALUE)
    {
        VirtualFree(Buffer, 0, MEM_RELEASE);
        return;
    }

    Ok = WriteFile(File, Buffer, LARGE_NC_BYTES, &Bytes, NULL);
    ok(Ok, "WriteFile of %lu bytes failed: %lu\n", LARGE_NC_BYTES, GetLastError());
    ok(Bytes == LARGE_NC_BYTES, "WriteFile wrote %lu bytes, expected %lu\n", Bytes, LARGE_NC_BYTES);
    Position.QuadPart = 0;
    Size.QuadPart = -1;
    ok(SetFilePointerEx(File, Position, &Size, FILE_CURRENT), "SetFilePointerEx failed: %lu\n", GetLastError());
    ok(Size.QuadPart == LARGE_NC_BYTES, "File pointer after write %I64d\n", Size.QuadPart);

    EndOfFile.EndOfFile.QuadPart = LARGE_NC_BYTES - LARGE_NC_TRIM;
    ok(SetFileInformationByHandle(File, FileEndOfFileInfo, &EndOfFile, sizeof(EndOfFile)),
       "SetFileInformationByHandle failed: %lu\n", GetLastError());
    CloseHandle(File);

    File = CreateFileW(FileName, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL, NULL);
    ok(File != INVALID_HANDLE_VALUE, "CreateFileW for reading failed: %lu\n", GetLastError());
    if (File != INVALID_HANDLE_VALUE)
    {
        ok(GetFileSizeEx(File, &Size), "GetFileSizeEx failed: %lu\n", GetLastError());
        ok(Size.QuadPart == LARGE_NC_BYTES - LARGE_NC_TRIM, "File size %I64d\n", Size.QuadPart);
        for (Offset = 0; Offset + PAGE_SIZE <= LARGE_NC_BYTES - LARGE_NC_TRIM; Offset += LARGE_NC_STRIDE)
        {
            UCHAR Page[PAGE_SIZE];
            ULONG Head, Tail;

            Position.QuadPart = Offset;
            Bytes = 0;
            if (!SetFilePointerEx(File, Position, NULL, FILE_BEGIN) ||
                !ReadFile(File, Page, sizeof(Page), &Bytes, NULL) || Bytes != sizeof(Page))
            {
                Wrong++;
                continue;
            }
            RtlCopyMemory(&Head, Page, sizeof(Head));
            RtlCopyMemory(&Tail, Page + PAGE_SIZE - sizeof(Tail), sizeof(Tail));
            if (Head != PageStamp(Offset) || Tail != PageStamp(Offset))
                Wrong++;
            Checked++;
        }
        ok(Checked != 0 && Wrong == 0, "%lu of %lu sampled pages read back wrong\n", Wrong, Checked);
        CloseHandle(File);
    }

    ok(DeleteFileW(FileName), "DeleteFileW failed: %lu\n", GetLastError());
    VirtualFree(Buffer, 0, MEM_RELEASE);
}
