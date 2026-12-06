/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test that an image section whose relocations touch more pages than the paged pool holds maps relocated
 * COPYRIGHT:   Copyright 2026 mikuta0407 <mikuta0407@mikuta0407.net>
 */

#include "precomp.h"

#define LARGE_RELOC_PAGES 49152
#define LARGE_RELOC_RELOC_RVA 0x1000
#define LARGE_RELOC_HEADERS 0x200
#define LARGE_RELOC_STRADDLE_EVERY 97

#if defined(_M_IX86)
#define LARGE_RELOC_MACHINE IMAGE_FILE_MACHINE_I386
#elif defined(_M_AMD64)
#define LARGE_RELOC_MACHINE IMAGE_FILE_MACHINE_AMD64
#elif defined(_M_ARM64)
#define LARGE_RELOC_MACHINE IMAGE_FILE_MACHINE_ARM64
#endif

#define LARGE_RELOC_TYPE ((sizeof(ULONG_PTR) == sizeof(ULONG64)) ? IMAGE_REL_BASED_DIR64 : IMAGE_REL_BASED_HIGHLOW)
#define LARGE_RELOC_IMAGE_BASE ((sizeof(ULONG_PTR) == sizeof(ULONG64)) ? (ULONG_PTR)0x180000000ULL : (ULONG_PTR)0x10000000)

static
ULONG
SlotOffset(
    _In_ ULONG Page)
{
    return 0x10 + ((Page * 0x48) % 0xF00);
}

static
BOOLEAN
Straddles(
    _In_ ULONG Page)
{
    return (Page % LARGE_RELOC_STRADDLE_EVERY) == 0 && Page + 1 < LARGE_RELOC_PAGES;
}

static
ULONG
DataRva(
    _In_ ULONG RelocBytes)
{
    return ALIGN_UP_BY(LARGE_RELOC_RELOC_RVA + RelocBytes, PAGE_SIZE);
}

static
PUCHAR
BuildImage(
    _Out_ PULONG FileBytes)
{
    ULONG RelocBytes = LARGE_RELOC_PAGES * (sizeof(IMAGE_BASE_RELOCATION) + 2 * sizeof(USHORT));
    ULONG RelocRaw = ALIGN_UP_BY(RelocBytes, 0x200);
    ULONG Size = LARGE_RELOC_HEADERS + RelocRaw;
    ULONG Rva = DataRva(RelocBytes);
    PUCHAR Image;
    PIMAGE_DOS_HEADER Dos;
    PIMAGE_NT_HEADERS Nt;
    PIMAGE_SECTION_HEADER Section;
    PUCHAR Reloc;
    ULONG Page;

    Image = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Size);
    if (Image == NULL)
        return NULL;

    Dos = (PIMAGE_DOS_HEADER)Image;
    Dos->e_magic = IMAGE_DOS_SIGNATURE;
    Dos->e_lfanew = 0x40;
    Nt = (PIMAGE_NT_HEADERS)(Image + Dos->e_lfanew);
    Nt->Signature = IMAGE_NT_SIGNATURE;
    Nt->FileHeader.Machine = LARGE_RELOC_MACHINE;
    Nt->FileHeader.NumberOfSections = 2;
    Nt->FileHeader.SizeOfOptionalHeader = sizeof(Nt->OptionalHeader);
    Nt->FileHeader.Characteristics = IMAGE_FILE_DLL | IMAGE_FILE_EXECUTABLE_IMAGE |
                                     ((sizeof(ULONG_PTR) == sizeof(ULONG64)) ? IMAGE_FILE_LARGE_ADDRESS_AWARE : IMAGE_FILE_32BIT_MACHINE);
    Nt->OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR_MAGIC;
    Nt->OptionalHeader.ImageBase = LARGE_RELOC_IMAGE_BASE;
    Nt->OptionalHeader.SectionAlignment = PAGE_SIZE;
    Nt->OptionalHeader.FileAlignment = 0x200;
    Nt->OptionalHeader.MajorOperatingSystemVersion = 6;
    Nt->OptionalHeader.MajorSubsystemVersion = 6;
    Nt->OptionalHeader.SizeOfImage = Rva + LARGE_RELOC_PAGES * PAGE_SIZE;
    Nt->OptionalHeader.SizeOfHeaders = LARGE_RELOC_HEADERS;
    Nt->OptionalHeader.SizeOfInitializedData = RelocRaw;
    Nt->OptionalHeader.SizeOfUninitializedData = LARGE_RELOC_PAGES * PAGE_SIZE;
    Nt->OptionalHeader.Subsystem = IMAGE_SUBSYSTEM_WINDOWS_CUI;
    Nt->OptionalHeader.DllCharacteristics = IMAGE_DLLCHARACTERISTICS_DYNAMIC_BASE | IMAGE_DLLCHARACTERISTICS_NX_COMPAT;
    Nt->OptionalHeader.SizeOfStackReserve = Nt->OptionalHeader.SizeOfHeapReserve = 0x100000;
    Nt->OptionalHeader.SizeOfStackCommit = Nt->OptionalHeader.SizeOfHeapCommit = 0x1000;
    Nt->OptionalHeader.NumberOfRvaAndSizes = IMAGE_NUMBEROF_DIRECTORY_ENTRIES;
    Nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC].VirtualAddress = LARGE_RELOC_RELOC_RVA;
    Nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC].Size = RelocBytes;

    Section = IMAGE_FIRST_SECTION(Nt);
    RtlCopyMemory(Section[0].Name, ".reloc", 6);
    Section[0].VirtualAddress = LARGE_RELOC_RELOC_RVA;
    Section[0].Misc.VirtualSize = RelocBytes;
    Section[0].PointerToRawData = LARGE_RELOC_HEADERS;
    Section[0].SizeOfRawData = RelocRaw;
    Section[0].Characteristics = IMAGE_SCN_CNT_INITIALIZED_DATA | IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_DISCARDABLE;
    RtlCopyMemory(Section[1].Name, ".bss", 4);
    Section[1].VirtualAddress = Rva;
    Section[1].Misc.VirtualSize = LARGE_RELOC_PAGES * PAGE_SIZE;
    Section[1].Characteristics = IMAGE_SCN_CNT_UNINITIALIZED_DATA | IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE;

    Reloc = Image + LARGE_RELOC_HEADERS;
    for (Page = 0; Page < LARGE_RELOC_PAGES; Page++)
    {
        PIMAGE_BASE_RELOCATION Block = (PIMAGE_BASE_RELOCATION)Reloc;
        PUSHORT Entries = (PUSHORT)(Block + 1);

        Block->VirtualAddress = Rva + Page * PAGE_SIZE;
        Block->SizeOfBlock = sizeof(*Block) + 2 * sizeof(USHORT);
        Entries[0] = (USHORT)((LARGE_RELOC_TYPE << 12) | SlotOffset(Page));
        Entries[1] = Straddles(Page) ? (USHORT)((LARGE_RELOC_TYPE << 12) | 0xFFE) : (USHORT)(IMAGE_REL_BASED_ABSOLUTE << 12);
        Reloc += Block->SizeOfBlock;
    }

    *FileBytes = Size;
    return Image;
}

START_TEST(NtMapViewOfSection_LargeRelocation)
{
    WCHAR TempPath[MAX_PATH], FileName[MAX_PATH];
    ULONG RelocBytes = LARGE_RELOC_PAGES * (sizeof(IMAGE_BASE_RELOCATION) + 2 * sizeof(USHORT));
    ULONG Rva = DataRva(RelocBytes);
    LARGE_INTEGER Offset = {{0}};
    PVOID Base = NULL;
    SIZE_T ViewSize = 0;
    ULONG_PTR Delta, Value;
    ULONG FileBytes, Written, Page, Wrong = 0, WrongStraddle = 0, Straddled = 0, FirstWrong = MAXULONG;
    PUCHAR Image, View;
    HANDLE File, Section;
    NTSTATUS Status;
    BOOL Success;

    Image = BuildImage(&FileBytes);
    ok(Image != NULL, "Could not allocate the image\n");
    if (Image == NULL)
        return;

    ok(GetTempPathW(MAX_PATH, TempPath) != 0, "GetTempPathW failed %lu\n", GetLastError());
    ok(GetTempFileNameW(TempPath, L"nlr", 0, FileName) != 0, "GetTempFileNameW failed %lu\n", GetLastError());
    File = CreateFileW(FileName, GENERIC_READ | GENERIC_WRITE | GENERIC_EXECUTE, 0, NULL, CREATE_ALWAYS,
                       FILE_ATTRIBUTE_NORMAL, NULL);
    ok(File != INVALID_HANDLE_VALUE, "CreateFileW failed %lu\n", GetLastError());
    if (File == INVALID_HANDLE_VALUE)
    {
        HeapFree(GetProcessHeap(), 0, Image);
        return;
    }
    Success = WriteFile(File, Image, FileBytes, &Written, NULL);
    ok(Success && Written == FileBytes, "WriteFile failed %lu, wrote %lu\n", GetLastError(), Written);
    HeapFree(GetProcessHeap(), 0, Image);

    Status = NtCreateSection(&Section, SECTION_ALL_ACCESS, NULL, NULL, PAGE_EXECUTE_READ, SEC_IMAGE, File);
    ok_ntstatus(Status, STATUS_SUCCESS);
    if (NT_SUCCESS(Status))
    {
        Status = NtMapViewOfSection(Section, NtCurrentProcess(), &Base, 0, 0, &Offset, &ViewSize, ViewShare, 0,
                                    PAGE_READWRITE);
        ok_ntstatus(Status, STATUS_SUCCESS);
        if (NT_SUCCESS(Status))
        {
            View = Base;
            Delta = (ULONG_PTR)Base - LARGE_RELOC_IMAGE_BASE;
            ok(Base != (PVOID)LARGE_RELOC_IMAGE_BASE, "The image was not moved from its preferred base\n");
            ok(ViewSize >= Rva + (SIZE_T)LARGE_RELOC_PAGES * PAGE_SIZE, "ViewSize %lu\n", (ULONG)ViewSize);
            ok(RtlImageNtHeader(Base) != NULL &&
               RtlImageNtHeader(Base)->OptionalHeader.ImageBase == (ULONG_PTR)Base,
               "The mapped header does not hold the new base\n");
            for (Page = 0; Page < LARGE_RELOC_PAGES; Page++)
            {
                RtlCopyMemory(&Value, View + Rva + Page * PAGE_SIZE + SlotOffset(Page), sizeof(Value));
                if (Value != Delta)
                {
                    Wrong++;
                    if (FirstWrong == MAXULONG)
                        FirstWrong = Page;
                }
                if (Straddles(Page))
                {
                    Straddled++;
                    RtlCopyMemory(&Value, View + Rva + Page * PAGE_SIZE + 0xFFE, sizeof(Value));
                    if (Value != Delta)
                        WrongStraddle++;
                }
            }
            ok(Wrong == 0, "%lu of %lu pages were not relocated, first %lu\n", Wrong, (ULONG)LARGE_RELOC_PAGES, FirstWrong);
            ok(Straddled != 0 && WrongStraddle == 0, "%lu of %lu page-straddling slots were not relocated\n",
               WrongStraddle, Straddled);
            Status = NtUnmapViewOfSection(NtCurrentProcess(), Base);
            ok_ntstatus(Status, STATUS_SUCCESS);
        }
        NtClose(Section);
    }

    CloseHandle(File);
    ok(DeleteFileW(FileName), "DeleteFileW failed %lu\n", GetLastError());
}
