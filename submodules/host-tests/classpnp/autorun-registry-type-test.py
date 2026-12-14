# PROJECT:     LiberNT host-native tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     The Autorun value of the class driver is read only as a REG_DWORD
# COPYRIGHT:   Copyright 2026 LiberNT
#
# The stand-in RtlQueryRegistryValues follows the Microsoft Learn page
# "RtlQueryRegistryValues function (wdm.h)" for RTL_QUERY_REGISTRY_DIRECT and
# RTL_QUERY_REGISTRY_TYPECHECK.

import argparse
from pathlib import Path
import subprocess
import tempfile

STANDIN = r"""
/*
 * Stand-in for RtlQueryRegistryValues, following the Microsoft Learn page
 * "RtlQueryRegistryValues function (wdm.h)" for RTL_QUERY_REGISTRY_DIRECT
 * and RTL_QUERY_REGISTRY_TYPECHECK: with DIRECT, a string value is stored in
 * the UNICODE_STRING that EntryContext points to (allocated when its Buffer
 * is NULL), other data of up to sizeof(ULONG) bytes is stored at EntryContext,
 * and larger data uses the signed LONG at EntryContext as the buffer size.
 * With TYPECHECK, the type in the high byte of DefaultType must match the
 * stored value or the call fails without storing anything.
 */
#define RTL_QUERY_REGISTRY_REQUIRED 0x00000004
#define RTL_QUERY_REGISTRY_NOEXPAND 0x00000010
#define RTL_QUERY_REGISTRY_DIRECT 0x00000020
#define RTL_QUERY_REGISTRY_TYPECHECK 0x00000100
#define RTL_QUERY_REGISTRY_TYPECHECK_SHIFT 24
#define RTL_REGISTRY_ABSOLUTE 0
#define RTL_REGISTRY_SERVICES 1
#define RTL_REGISTRY_CONTROL 2
#define RTL_REGISTRY_HANDLE 0x40000000
#define RTL_REGISTRY_OPTIONAL 0x80000000
#define REG_NONE 0
#define REG_SZ 1
#define REG_EXPAND_SZ 2
#define REG_BINARY 3
#define REG_DWORD 4
#define REG_MULTI_SZ 7
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xC0000034)
#define STATUS_OBJECT_TYPE_MISMATCH ((NTSTATUS)0xC0000024)
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xC0000023)
typedef NTSTATUS (*PRTL_QUERY_REGISTRY_ROUTINE)(PWSTR, ULONG, PVOID, ULONG, PVOID, PVOID);
typedef struct { PRTL_QUERY_REGISTRY_ROUTINE QueryRoutine; ULONG Flags; PWSTR Name; PVOID EntryContext; ULONG DefaultType; PVOID DefaultData; ULONG DefaultLength; } RTL_QUERY_REGISTRY_TABLE, *PRTL_QUERY_REGISTRY_TABLE;

typedef struct { const WCHAR *Name; ULONG Type; const void *Data; ULONG Length; } STAND_IN_VALUE;
static STAND_IN_VALUE StandInValues[8];
static int StandInIsString(ULONG Type) { return Type == REG_SZ || Type == REG_EXPAND_SZ || Type == REG_MULTI_SZ; }
static int StandInNameEqual(const WCHAR *a, const WCHAR *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }

static NTSTATUS StandInStore(PVOID Context, ULONG Type, const void *Data, ULONG Length)
{
    if (StandInIsString(Type))
    {
        PUNICODE_STRING String = Context;
        if (String->Buffer == NULL)
        {
            String->Buffer = malloc(Length);
            String->MaximumLength = (USHORT)Length;
        }
        else if (String->MaximumLength < Length)
        {
            return STATUS_BUFFER_TOO_SMALL;
        }
        memcpy(String->Buffer, Data, Length);
        String->Length = (USHORT)(Length >= sizeof(WCHAR) ? Length - sizeof(WCHAR) : 0);
        return STATUS_SUCCESS;
    }
    if (Length <= sizeof(ULONG))
    {
        memcpy(Context, Data, Length);
        return STATUS_SUCCESS;
    }
    {
        LONG Size;
        memcpy(&Size, Context, sizeof(Size));
        if (Size < 0)
        {
            if ((ULONG)-Size < Length)
                return STATUS_BUFFER_TOO_SMALL;
            memcpy(Context, Data, Length);
            return STATUS_SUCCESS;
        }
        if ((ULONG)Size < Length + 2 * sizeof(ULONG))
            return STATUS_BUFFER_TOO_SMALL;
        ((ULONG *)Context)[0] = Length;
        ((ULONG *)Context)[1] = Type;
        memcpy((ULONG *)Context + 2, Data, Length);
        return STATUS_SUCCESS;
    }
}

static NTSTATUS RtlQueryRegistryValues(ULONG RelativeTo, const WCHAR *Path, PRTL_QUERY_REGISTRY_TABLE Table, PVOID Context, PVOID Environment)
{
    (void)RelativeTo; (void)Path; (void)Context; (void)Environment;
    for (; Table->QueryRoutine != NULL || Table->Name != NULL; Table++)
    {
        STAND_IN_VALUE *Value = NULL;
        unsigned i;

        if (!(Table->Flags & RTL_QUERY_REGISTRY_DIRECT))
            continue;
        for (i = 0; i < sizeof(StandInValues) / sizeof(StandInValues[0]); i++)
        {
            if (StandInValues[i].Name && StandInNameEqual(StandInValues[i].Name, Table->Name))
                Value = &StandInValues[i];
        }
        if (Value == NULL)
        {
            ULONG Type = Table->DefaultType & 0xFFFFFF;
            NTSTATUS Status;
            if (Type == REG_NONE)
            {
                if (Table->Flags & RTL_QUERY_REGISTRY_REQUIRED)
                    return STATUS_OBJECT_NAME_NOT_FOUND;
                continue;
            }
            Status = StandInStore(Table->EntryContext, Type, Table->DefaultData, Table->DefaultLength);
            if (Status < 0)
                return Status;
            continue;
        }
        if ((Table->Flags & RTL_QUERY_REGISTRY_TYPECHECK) &&
            (Table->DefaultType >> RTL_QUERY_REGISTRY_TYPECHECK_SHIFT) != Value->Type)
        {
            return STATUS_OBJECT_TYPE_MISMATCH;
        }
        {
            NTSTATUS Status = StandInStore(Table->EntryContext, Value->Type, Value->Data, Value->Length);
            if (Status < 0)
                return Status;
        }
    }
    return STATUS_SUCCESS;
}
"""

parser = argparse.ArgumentParser()
parser.add_argument("--root", type=Path, required=True)
parser.add_argument("--cc", required=True)
args = parser.parse_args()
autorun = (args.root / "drivers/storage/class/classpnp/autorun.c").read_text()
end = autorun.index("} // end ClasspIsMediaChangeDisabledForClass()")
start = autorun.rindex("\nBOOLEAN\nClasspIsMediaChangeDisabledForClass(\n", 0, end) + 1
routine = autorun[start:end + 1] + "\n"
declaration = "    ULONG mcnRegistryValue = 1;\n"
assert routine.count(declaration) == 1
routine = routine.replace(declaration, "    Guarded.Value = 1;\n")

fixture = r"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define IN
typedef void VOID, *PVOID, *HANDLE;
typedef unsigned char BOOLEAN, UCHAR;
typedef uint16_t USHORT;
typedef uint32_t ULONG;
typedef int32_t LONG, NTSTATUS;
typedef wchar_t WCHAR, *PWSTR;
typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } UNICODE_STRING, *PUNICODE_STRING;
typedef struct { PUNICODE_STRING ObjectName; ULONG Attributes; HANDLE RootDirectory; } OBJECT_ATTRIBUTES;
typedef struct { int Dummy; } DEVICE_OBJECT, *PDEVICE_OBJECT;
typedef struct { PDEVICE_OBJECT DeviceObject; } FUNCTIONAL_DEVICE_EXTENSION, *PFUNCTIONAL_DEVICE_EXTENSION;
#define TRUE 1
#define FALSE 0
#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)
#define STATUS_SUCCESS ((NTSTATUS)0)
#define OBJ_CASE_INSENSITIVE 0x40
#define OBJ_KERNEL_HANDLE 0x200
#define KEY_READ 0x20019
#define PAGED_CODE() ((void)0)
#define NT_ASSERT(x) ((void)0)
#define TracePrint(x) ((void)0)
#define InitializeObjectAttributes(p, n, a, r, s) ((p)->ObjectName = (n), (p)->Attributes = (a), (p)->RootDirectory = (r))
static NTSTATUS ZwOpenKey(HANDLE *Key, ULONG Access, OBJECT_ATTRIBUTES *Attributes) { (void)Access; (void)Attributes; *Key = (HANDLE)1; return STATUS_SUCCESS; }
static NTSTATUS ZwClose(HANDLE Key) { (void)Key; return STATUS_SUCCESS; }
static VOID RtlInitUnicodeString(PUNICODE_STRING String, PWSTR Source) { String->Buffer = Source; String->Length = String->MaximumLength = (USHORT)(wcslen(Source) * sizeof(WCHAR)); }
""" + STANDIN + r"""
static int Checks, Failures;
static const char *Case;
#define CHECK(x) do { Checks++; if (!(x)) { \
    Failures++; fprintf(stderr, "%s: line %d: %s\n", Case, __LINE__, #x); \
} } while (0)

static struct { ULONG Value; UCHAR Guard[32]; } Guarded;
#define mcnRegistryValue Guarded.Value
""" + routine + r"""
static int GuardsIntact(void)
{
    unsigned i;
    for (i = 0; i < sizeof(Guarded.Guard); i++)
        if (Guarded.Guard[i] != 0)
            return 0;
    return 1;
}

int main(void)
{
    FUNCTIONAL_DEVICE_EXTENSION Fdo = { NULL };
    UNICODE_STRING Path = { 0, 0, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\cdrom" };
    static const WCHAR Text[] = L"0";
    static const ULONG Zero = 0;
    BOOLEAN Disabled;

    Case = "Autorun stored as REG_SZ";
    StandInValues[0] = (STAND_IN_VALUE){ L"Autorun", REG_SZ, Text, sizeof(Text) };
    Disabled = ClasspIsMediaChangeDisabledForClass(&Fdo, &Path);
    CHECK(GuardsIntact());
    CHECK(Guarded.Value == 1 && Disabled == FALSE);

    Case = "Autorun stored as REG_DWORD";
    memset(&Guarded, 0, sizeof(Guarded));
    StandInValues[0] = (STAND_IN_VALUE){ L"Autorun", REG_DWORD, &Zero, sizeof(Zero) };
    Disabled = ClasspIsMediaChangeDisabledForClass(&Fdo, &Path);
    CHECK(GuardsIntact() && Disabled == TRUE);

    printf("classpnp autorun registry type: %d checks, %d failures\n", Checks, Failures);
    return Failures ? 1 : 0;
}
"""

with tempfile.TemporaryDirectory() as directory:
    source = Path(directory) / "test.c"
    program = Path(directory) / "test"
    source.write_text(fixture)
    subprocess.run([args.cc, "-std=c11", "-Wall", "-Wno-unused-function", "-o", str(program), str(source)], check=True)
    raise SystemExit(subprocess.run([str(program)]).returncode)
