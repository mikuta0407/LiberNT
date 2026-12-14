# PROJECT:     LiberNT host-native tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Check where an OHCI endpoint resumes after a short packet in one part of a split transfer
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
#include <sys/wait.h>
#include <unistd.h>
#define IN
#define VOID void
#define NTAPI
#define TRUE 1
#define FALSE 0
#define DPRINT(...) ((void)0)
#define DPRINT1(...) ((void)0)
#define DPRINT_OHCI(...) ((void)0)
#define CONTAINING_RECORD(p, t, f) ((t *)((char *)(p) - offsetof(t, f)))
typedef unsigned char UCHAR, BOOLEAN;
typedef unsigned int ULONG;
typedef unsigned long ULONG_PTR;
typedef void *PVOID;
typedef struct _LIST_ENTRY { struct _LIST_ENTRY *Flink, *Blink; } LIST_ENTRY, *PLIST_ENTRY;
static void InitializeListHead(PLIST_ENTRY Head) { Head->Flink = Head->Blink = Head; }
static BOOLEAN IsListEmpty(PLIST_ENTRY Head) { return Head->Flink == Head; }
static void InsertTailList(PLIST_ENTRY Head, PLIST_ENTRY Entry)
{
    Entry->Flink = Head;
    Entry->Blink = Head->Blink;
    Head->Blink->Flink = Entry;
    Head->Blink = Entry;
}
static PLIST_ENTRY RemoveHeadList(PLIST_ENTRY Head)
{
    PLIST_ENTRY Entry = Head->Flink;
    Head->Flink = Entry->Flink;
    Entry->Flink->Blink = Head;
    return Entry;
}
'''

DEFINES = ('OHCI_TD_CONDITION_NO_ERROR', 'OHCI_TD_CONDITION_DATA_UNDERRUN', 'OHCI_TD_CONDITION_NOT_ACCESSED',
           'OHCI_ED_HEAD_POINTER_HALT', 'OHCI_ED_HEAD_POINTER_MASK', 'OHCI_ED_HEAD_POINTER_FLAGS_MASK',
           'OHCI_HCD_ED_FLAG_RESET_ON_HALT', 'OHCI_HCD_TD_FLAG_PROCESSED', 'OHCI_HCD_TD_FLAG_CONTROL_STATUS',
           'OHCI_HCD_TD_FLAG_DONE', 'OHCI_HCD_TD_FLAG_NOT_ACCESSED', 'OHCI_TRANSFER_FLAGS_SHORT_TRANSFER_OK')

TYPES = r'''
typedef struct { BOOLEAN IsTransferSplited; ULONG TransferCounter; } USBPORT_TRANSFER_PARAMETERS, *PUSBPORT_TRANSFER_PARAMETERS;
typedef struct _OHCI_TRANSFER OHCI_TRANSFER, *POHCI_TRANSFER;
typedef struct _OHCI_HCD_TD
{
    struct { struct { struct { ULONG ConditionCode; } Control; } gTD; } HwTD;
    ULONG_PTR PhysicalAddress;
    ULONG Flags;
    POHCI_TRANSFER OhciTransfer;
    struct _OHCI_HCD_TD *NextTDVa;
    LIST_ENTRY DoneLink;
} OHCI_HCD_TD, *POHCI_HCD_TD;
struct _OHCI_TRANSFER { ULONG Flags; POHCI_HCD_TD ControlStatusTD; PUSBPORT_TRANSFER_PARAMETERS TransferParameters; POHCI_HCD_TD NextTD; };
typedef struct { struct { ULONG HeadPointer, TailPointer; } HwED; ULONG Flags; } OHCI_HCD_ED, *POHCI_HCD_ED;
typedef struct { POHCI_HCD_ED HcdED; POHCI_HCD_TD HcdHeadP; LIST_ENTRY TDList; } OHCI_ENDPOINT, *POHCI_ENDPOINT;
typedef struct { int Unused; } OHCI_EXTENSION, *POHCI_EXTENSION;

static OHCI_HCD_TD Tds[5];
static PVOID MapAddress(ULONG_PTR Address, PVOID Extension, PVOID Endpoint) { return &Tds[Address / 0x100 - 1]; }
static struct { PVOID (*UsbPortGetMappedVirtualAddress)(ULONG_PTR, PVOID, PVOID); } RegPacket = { MapAddress };
static void OHCI_DumpHcdED(POHCI_HCD_ED ED) { }
static void OHCI_DumpHcdTD(POHCI_HCD_TD TD) { }
static void OHCI_ProcessDoneTD(POHCI_EXTENSION Extension, POHCI_HCD_TD TD, BOOLEAN Complete) { }
'''

MAIN = r'''
static USBPORT_TRANSFER_PARAMETERS Urb[2];
static OHCI_TRANSFER Transfers[3];

static int Scenario(int Parts, int Others)
{
    OHCI_EXTENSION Extension;
    OHCI_HCD_ED ED = { { 0 } };
    OHCI_ENDPOINT Endpoint = { &ED };
    int i, Count = Parts + Others;
    POHCI_HCD_TD Tail = &Tds[Count];

    for (i = 0; i <= Count; i++)
    {
        Tds[i].PhysicalAddress = 0x100 * (i + 1);
        Tds[i].NextTDVa = i < Count ? &Tds[i + 1] : NULL;
        Tds[i].HwTD.gTD.Control.ConditionCode = OHCI_TD_CONDITION_NOT_ACCESSED;
        Tds[i].OhciTransfer = i < Count ? &Transfers[i] : NULL;
    }
    for (i = 0; i < Count; i++)
    {
        Transfers[i].Flags = OHCI_TRANSFER_FLAGS_SHORT_TRANSFER_OK;
        Transfers[i].TransferParameters = &Urb[i < Parts ? 0 : 1];
        Transfers[i].NextTD = &Tds[i + 1];
    }
    Urb[0].IsTransferSplited = TRUE;
    Urb[0].TransferCounter = 7;
    Urb[1].TransferCounter = 8;
    Tds[0].HwTD.gTD.Control.ConditionCode = OHCI_TD_CONDITION_DATA_UNDERRUN;
    ED.HwED.HeadPointer = Tds[1].PhysicalAddress | OHCI_ED_HEAD_POINTER_HALT;
    ED.Flags = OHCI_HCD_ED_FLAG_RESET_ON_HALT;
    Endpoint.HcdHeadP = &Tds[0];
    InitializeListHead(&Endpoint.TDList);

    OHCI_PollAsyncEndpoint(&Extension, &Endpoint);

    {
        POHCI_HCD_TD Resume = &Tds[Parts];

        if ((ED.HwED.HeadPointer & OHCI_ED_HEAD_POINTER_MASK) != Resume->PhysicalAddress || Endpoint.HcdHeadP != Resume)
            return 2;
        for (i = 1; i < Parts; i++)
        {
            if (!(Tds[i].Flags & OHCI_HCD_TD_FLAG_DONE))
                return 3;
        }
        if (Resume->Flags & OHCI_HCD_TD_FLAG_DONE)
            return 4;
    }
    return 0;
}

static int Checks, Failures;
static void Check(const char *Name, int Parts, int Others)
{
    pid_t Child = fork();
    int Status, Code;

    Checks++;
    if (!Child)
        _exit(Scenario(Parts, Others));
    waitpid(Child, &Status, 0);
    Code = WIFEXITED(Status) ? WEXITSTATUS(Status) : -1;
    if (Code == 0)
        return;
    Failures++;
    if (Code < 0)
        printf("FAIL %s: the poll crashed\n", Name);
    else if (Code == 2)
        printf("FAIL %s: the endpoint does not resume at the first descriptor after the split transfer\n", Name);
    else if (Code == 3)
        printf("FAIL %s: a later part of the split transfer was not retired\n", Name);
    else
        printf("FAIL %s: the descriptor of the next request was retired with the split transfer\n", Name);
}

int main(void)
{
    Check("short packet in the last part queued", 1, 0);
    Check("short packet in the first of two parts, nothing after them", 2, 0);
    Check("short packet in the first of two parts, another request after them", 2, 1);
    printf("checks: %d failures: %d\n", Checks, Failures);
    return Failures != 0;
}
'''


def function(source, name):
    match = re.search(r'(?m)^' + re.escape(name) + r'\([^;{]*?\)\n\{', source)
    start = match.start()
    while re.fullmatch(r'[A-Za-z_]\w*', source[source.rfind('\n', 0, start - 1) + 1:start].strip()):
        start = source.rfind('\n', 0, start - 1) + 1
    return source[start:source.index('\n}', match.end()) + 2] + '\n'


parser = argparse.ArgumentParser()
parser.add_argument('--root', type=Path, required=True)
parser.add_argument('--cc', required=True)
options = parser.parse_args()
driver = options.root / 'drivers/usb/usbohci'
read = lambda name: (driver / name).read_text(errors='replace').replace('\r\n', '\n')
headers = read('hardware.h') + read('usbohci.h')
defines = ''.join(re.search(r'(?m)^#define ' + name + r'\s.*$', headers).group(0) + '\n' for name in DEFINES)
code = PREFIX + defines + TYPES + function(read('usbohci.c'), 'OHCI_PollAsyncEndpoint') + MAIN
with tempfile.TemporaryDirectory() as temp:
    path, binary = Path(temp) / 'test.c', Path(temp) / 'test'
    path.write_text(code)
    subprocess.run([options.cc, '-std=gnu11', '-w', '-Werror=implicit-function-declaration',
                    '-o', str(binary), str(path)], check=True)
    raise SystemExit(1 if subprocess.run([str(binary)]).returncode else 0)
