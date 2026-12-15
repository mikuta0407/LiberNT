# PROJECT:     LiberNT host-native tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     The WFP filter match takes the length of a SID without a call that needs IRQL <= APC_LEVEL
# COPYRIGHT:   Copyright 2026 LiberNT
#
# WfpBytes runs while the filter list spin lock is held, at DISPATCH_LEVEL.
# The Microsoft Learn page "RtlLengthSid function (ntifs.h)" gives
# IRQL <= APC_LEVEL for RtlLengthSid.

import argparse
from pathlib import Path
import re
import subprocess
import tempfile

parser = argparse.ArgumentParser()
parser.add_argument("--root", type=Path, required=True)
parser.add_argument("--cc", required=True)
args = parser.parse_args()
engine = (args.root / "drivers/network/netio/wfp/engine.c").read_text()
match = re.search(r"\nWfpBytes\(\n", engine)
start = engine.rindex("\n\n", 0, match.start()) + 2
routine = engine[start:engine.index("\n}\n", match.start()) + 3]

fixture = r"""
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <wchar.h>

#define _In_
#define _Out_
typedef unsigned char UCHAR, BYTE;
typedef uint32_t ULONG, DWORD;
typedef size_t SIZE_T;
typedef wchar_t WCHAR;
typedef struct { BYTE Value[6]; } SID_IDENTIFIER_AUTHORITY;
typedef struct { BYTE Revision; BYTE SubAuthorityCount; SID_IDENTIFIER_AUTHORITY IdentifierAuthority; DWORD SubAuthority[1]; } SID, *PSID;
typedef struct { UCHAR byteArray16[16]; } FWP_BYTE_ARRAY16;
typedef struct { UCHAR byteArray6[6]; } FWP_BYTE_ARRAY6;
typedef struct { ULONG size; UCHAR *data; } FWP_BYTE_BLOB;
typedef enum { FWP_EMPTY, FWP_BYTE_ARRAY16_TYPE = 11, FWP_BYTE_BLOB_TYPE, FWP_SID, FWP_SECURITY_DESCRIPTOR_TYPE,
               FWP_TOKEN_INFORMATION_TYPE, FWP_TOKEN_ACCESS_INFORMATION_TYPE, FWP_UNICODE_STRING_TYPE, FWP_BYTE_ARRAY6_TYPE } FWP_DATA_TYPE;
typedef struct { FWP_DATA_TYPE type; union { FWP_BYTE_ARRAY16 *byteArray16; FWP_BYTE_ARRAY6 *byteArray6; FWP_BYTE_BLOB *byteBlob;
                 SID *sid; WCHAR *unicodeString; }; } FWP_CONDITION_VALUE0;
#define FIELD_OFFSET(t, f) ((ULONG)(size_t)&(((t *)0)->f))
#define PASSIVE_LEVEL 0
#define APC_LEVEL 1
#define DISPATCH_LEVEL 2

static int Checks, Failures;
#define CHECK(x) do { Checks++; if (!(x)) { Failures++; fprintf(stderr, "line %d: %s\n", __LINE__, #x); } } while (0)

static int Irql = PASSIVE_LEVEL, PagedCallsAboveApc;
static ULONG RtlLengthSid(PSID Sid)
{
    if (Irql > APC_LEVEL)
        PagedCallsAboveApc++;
    return FIELD_OFFSET(SID, SubAuthority[Sid->SubAuthorityCount]);
}
""" + routine + r"""
int main(void)
{
    static struct { SID Sid; DWORD More; } Users = { { 1, 2, { { 0, 0, 0, 0, 0, 5 } }, { 32 } }, 545 };
    FWP_CONDITION_VALUE0 Value;
    const UCHAR *Bytes = NULL;
    SIZE_T Size;

    Value.type = FWP_SID;
    Value.sid = &Users.Sid;
    Irql = DISPATCH_LEVEL;
    Size = WfpBytes(FWP_SID, &Value, &Bytes);
    Irql = PASSIVE_LEVEL;
    CHECK(PagedCallsAboveApc == 0);
    CHECK(Size == 16 && Bytes == (const UCHAR *)&Users.Sid);

    printf("netio wfp sid length: %d checks, %d failures\n", Checks, Failures);
    return Failures ? 1 : 0;
}
"""

with tempfile.TemporaryDirectory() as directory:
    source = Path(directory) / "test.c"
    program = Path(directory) / "test"
    source.write_text(fixture)
    subprocess.run([args.cc, "-std=c11", "-Wall", "-Wno-unused-function", "-o", str(program), str(source)], check=True)
    raise SystemExit(subprocess.run([str(program)]).returncode)
