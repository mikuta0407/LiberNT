# PROJECT:     LiberNT host-native tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Check how a change report joins a normalized parent name with the target, and matches the watcher of that parent
# COPYRIGHT:   Copyright 2026 LiberNT
import argparse
from pathlib import Path
import re
import subprocess
import tempfile

PREFIX = r'''
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#define _In_
#define _Out_
#define _In_reads_bytes_(x)
#define VOID void
#define BOOLEAN int
#define TRUE 1
#define FALSE 0
#define RtlUpcaseUnicodeChar(c) ((c) >= 'a' && (c) <= 'z' ? (c) - 32 : (c))
#define MAXUSHORT 0xffff
#define PagedPool 1
#define FSRTL_NOTIFY_TAG 0
#define RtlCopyMemory(d, s, n) memcpy((d), (s), (n))
typedef char CHAR, *PCHAR;
typedef unsigned short USHORT, WCHAR, *PWCHAR;
typedef const WCHAR *PCWCH;
typedef unsigned int ULONG, *PULONG;
typedef USHORT *PUSHORT;
typedef void *PVOID;
typedef struct { USHORT Length, MaximumLength; PCHAR Buffer; } STRING, *PSTRING;

/* Each block ends on a page boundary, with an inaccessible page after it */
static PVOID ExAllocatePoolWithTag(int Pool, size_t Size, ULONG Tag)
{
    size_t Page = getpagesize(), Pages = (Size + Page - 1) / Page + 1;
    char *Block = mmap(NULL, Pages * Page, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    mprotect(Block + (Pages - 1) * Page, Page, PROT_NONE);
    return Block + (Pages - 1) * Page - ((Size + 1) & ~(size_t)1);
}
'''

MAIN = r'''
static int Checks, Failures;
static void Check(int Ok, const char *What)
{
    Checks++;
    if (!Ok)
    {
        Failures++;
        printf("FAIL %s\n", What);
    }
}

static void Fill(PSTRING String, USHORT Bytes, char Value)
{
    String->Buffer = malloc(Bytes);
    memset(String->Buffer, Value, Bytes);
    String->Length = String->MaximumLength = Bytes;
}

/* A 65,000-byte normalized parent and a 1,000-byte name: 66,002 bytes joined */
static int Child(int Match)
{
    STRING Parent, Target;
    NOTIFY_NAME Joined;
    ULONG Relative = 0;

    Fill(&Parent, 65000, 'p');
    Fill(&Target, 1400, 't');
    FsRtlpJoinNormalizedName(&Parent, &Target, 400, &Joined);
    if (!Joined.Buffer || Joined.Length != 66002 || Joined.Buffer[64999] != 'p' ||
        *(WCHAR *)&Joined.Buffer[65000] != '\\' || Joined.Buffer[66001] != 't')
        return 2;
    if (!Match)
        return 0;
    return FsRtlpNameIsUnder(&Parent, (void *)&Joined, 65002, FALSE, (void *)&Relative) && Relative == 65002 ? 0 : 2;
}

static void Run(int Match, const char *What)
{
    pid_t Pid = fork();
    int Status;

    if (!Pid)
        _exit(Child(Match));
    waitpid(Pid, &Status, 0);
    Check(WIFEXITED(Status) && WEXITSTATUS(Status) == 0, What);
}

int main(void)
{
    STRING Parent, Target;
    NOTIFY_NAME Joined;

    Fill(&Parent, 20, 'p');
    Fill(&Target, 30, 't');
    FsRtlpJoinNormalizedName(&Parent, &Target, 20, &Joined);
    Check(Joined.Buffer && Joined.Length == 32 && Joined.Buffer[0] == 'p' && *(WCHAR *)&Joined.Buffer[20] == '\\' &&
          Joined.Buffer[22] == 't', "a normalized parent name and a target were not joined");

    Run(0, "a normalized parent name and a target longer together than a counted string were not joined whole");
    Run(1, "the watcher of a long normalized parent did not find the target in its own directory");
    printf("checks: %d failures: %d\n", Checks, Failures);
    return Failures != 0;
}
'''


def function(source, name):
    match = re.search(r'(?ms)^' + re.escape(name) + r'\([^;{]*?\)\n(?:/\*.*?\*/\n)?\{', source)
    start = match.start()
    while re.fullmatch(r'[A-Za-z_][\w ]*', source[source.rfind('\n', 0, start - 1) + 1:start].strip()):
        start = source.rfind('\n', 0, start - 1) + 1
    return source[start:source.index('\n}', match.end()) + 2] + '\n'


parser = argparse.ArgumentParser()
parser.add_argument('--root', type=Path, required=True)
parser.add_argument('--cc', required=True)
options = parser.parse_args()
source = (options.root / 'ntos/fsrtl/dirnotify.c').read_text(errors='replace').replace('\r\n', '\n')
name = re.search(r'(?ms)^typedef struct _NOTIFY_NAME\n\{.*?\} NOTIFY_NAME, \*PNOTIFY_NAME;\n', source)
code = (PREFIX + (name.group(0) if name else 'typedef STRING NOTIFY_NAME, *PNOTIFY_NAME;\n') +
        ''.join(function(source, item) for item in ('FsRtlpJoinNormalizedName', 'FsRtlpSameName', 'FsRtlpNameIsUnder')) + MAIN)
with tempfile.TemporaryDirectory() as temp:
    path, binary = Path(temp) / 'test.c', Path(temp) / 'test'
    path.write_text(code)
    subprocess.run([options.cc, '-std=gnu11', '-w', '-fshort-wchar', '-Werror=implicit-function-declaration',
                    '-o', str(binary), str(path)], check=True)
    raise SystemExit(1 if subprocess.run([str(binary)]).returncode else 0)
