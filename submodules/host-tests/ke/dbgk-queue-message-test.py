# PROJECT:     LiberNT host-native tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Check that DbgkpQueueMessage does not read an event the debugger may already have freed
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
#define _In_opt_
#define _Inout_
#define NTAPI
#define TRUE 1
#define FALSE 0
#define PAGED_CODE() ((void)0)
#define RtlZeroMemory(p, n) memset((p), 0, (n))
#define CONTAINING_RECORD(p, t, f) ((t *)((char *)(p) - offsetof(t, f)))
#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)
#define STATUS_SUCCESS 0
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC000009A)
#define STATUS_PORT_NOT_SET ((NTSTATUS)0xC0000353)
#define STATUS_DEBUGGER_INACTIVE ((NTSTATUS)0xC0000354)
#define DEBUG_EVENT_READ 0x01
#define DEBUG_EVENT_NOWAIT 0x02
#define DEBUG_EVENT_INACTIVE 0x04
#define DEBUG_EVENT_RELEASE 0x08
#define NonPagedPool 0
#define TAG_DEBUG_EVENT 0
#define SynchronizationEvent 1
#define IO_NO_INCREMENT 0
#define Executive 0
#define KernelMode 0
typedef int NTSTATUS, BOOLEAN, LONG;
typedef unsigned int ULONG;
typedef unsigned char UCHAR;
typedef void *PVOID;
typedef struct _LIST_ENTRY { struct _LIST_ENTRY *Flink, *Blink; } LIST_ENTRY, *PLIST_ENTRY;
typedef struct { int Signaled; } KEVENT;
typedef struct { int Owned; } FAST_MUTEX;
typedef struct { PVOID UniqueProcess, UniqueThread; } CLIENT_ID;
typedef struct { int ApiNumber; char Data[64]; } DBGKM_MSG, *PDBGKM_MSG;
typedef struct _ETHREAD { CLIENT_ID Cid; } ETHREAD, *PETHREAD;
typedef struct _DEBUG_OBJECT { KEVENT EventsPresent; FAST_MUTEX Mutex; LIST_ENTRY EventList;
                               union { ULONG Flags; struct { UCHAR DebuggerInactive:1; UCHAR KillProcessOnExit:1; }; }; } DEBUG_OBJECT, *PDEBUG_OBJECT;
typedef struct _EPROCESS { PDEBUG_OBJECT DebugPort; } EPROCESS, *PEPROCESS;
typedef struct _DEBUG_EVENT { LIST_ENTRY EventList; KEVENT ContinueEvent; CLIENT_ID ClientId; PEPROCESS Process; PETHREAD Thread;
                              NTSTATUS Status; ULONG Flags; PETHREAD BackoutThread; DBGKM_MSG ApiMsg; } DEBUG_EVENT, *PDEBUG_EVENT;

static FAST_MUTEX DbgkpProcessDebugPortMutex;
static ETHREAD CurrentThread;
static PDEBUG_OBJECT Debugger;
static int Answered, WaitedUnsignaled, LeftReferences;

static void InsertTailList(PLIST_ENTRY Head, PLIST_ENTRY Entry)
{
    Entry->Flink = Head;
    Entry->Blink = Head->Blink;
    Head->Blink->Flink = Entry;
    Head->Blink = Entry;
}
static PVOID ExAllocatePoolWithTag(int Type, size_t Size, ULONG Tag)
{
    void *Block = mmap(NULL, getpagesize(), PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    return Block == MAP_FAILED ? NULL : Block;
}
static void ExFreePoolWithTag(PVOID Block, ULONG Tag) { mprotect(Block, getpagesize(), PROT_NONE); }
static void KeInitializeEvent(KEVENT *Event, int Type, BOOLEAN State) { Event->Signaled = State; }
static LONG KeSetEvent(KEVENT *Event, int Increment, BOOLEAN Wait) { Event->Signaled = 1; return 0; }
static NTSTATUS KeWaitForSingleObject(PVOID Object, int Reason, int Mode, BOOLEAN Alertable, PVOID Timeout)
{
    if (!((KEVENT *)Object)->Signaled)
        WaitedUnsignaled++;
    return STATUS_SUCCESS;
}
static PETHREAD PsGetCurrentThread(void) { return &CurrentThread; }
static void ObReferenceObject(PVOID Object) { LeftReferences++; }
static void ObDereferenceObject(PVOID Object) { LeftReferences--; }
static void ExAcquireFastMutex(FAST_MUTEX *Mutex) { Mutex->Owned = 1; }
static void DbgkpFreeDebugEvent(PDEBUG_EVENT Event)
{
    ObDereferenceObject(Event->Process);
    ObDereferenceObject(Event->Thread);
    ExFreePoolWithTag(Event, TAG_DEBUG_EVENT);
}
static void ExReleaseFastMutex(FAST_MUTEX *Mutex)
{
    PLIST_ENTRY Entry;
    PDEBUG_EVENT Event;

    Mutex->Owned = 0;
    if (!Debugger || Mutex != &Debugger->Mutex || Debugger->EventList.Flink == &Debugger->EventList)
        return;
    Entry = Debugger->EventList.Flink;
    Debugger->EventList.Flink = Entry->Flink;
    Entry->Flink->Blink = &Debugger->EventList;
    Event = CONTAINING_RECORD(Entry, DEBUG_EVENT, EventList);
    Answered++;
    if (Event->Flags & DEBUG_EVENT_NOWAIT)
    {
        DbgkpFreeDebugEvent(Event);
        return;
    }
    Event->Status = 0x10001;
    KeSetEvent(&Event->ContinueEvent, IO_NO_INCREMENT, FALSE);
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

static int Child(int Case)
{
    static DEBUG_OBJECT Object;
    static EPROCESS Process;
    static ETHREAD Thread;
    DBGKM_MSG Message = { 1 };
    NTSTATUS Status;

    Object.EventList.Flink = Object.EventList.Blink = &Object.EventList;
    Process.DebugPort = &Object;
    Debugger = &Object;
    if (Case == 0)
        Status = DbgkpQueueMessage(&Process, &Thread, &Message, 0, &Object);
    else if (Case == 1)
        Status = DbgkpQueueMessage(&Process, &Thread, &Message, DEBUG_EVENT_NOWAIT | DEBUG_EVENT_RELEASE, NULL);
    else
        Status = DbgkpQueueMessage(&Process, &Thread, &Message, 0, NULL);
    if (Answered != 1 || WaitedUnsignaled || LeftReferences != 0)
        return 2;
    return Status == (Case == 2 ? 0x10001 : STATUS_SUCCESS) ? 0 : 3;
}

static void Run(int Case, const char *Crash, const char *Wrong)
{
    pid_t Pid = fork();
    int Status;

    if (!Pid)
        _exit(Child(Case));
    waitpid(Pid, &Status, 0);
    if (!WIFEXITED(Status))
        Check(0, Crash);
    else
        Check(WEXITSTATUS(Status) == 0, Wrong);
}

int main(void)
{
    Run(0, "a catch-up event the debugger had already taken and freed was read again",
        "a catch-up event was not handed to the debugger once with its references given back");
    Run(1, "a no-wait event the debugger had already taken and freed was read again",
        "a no-wait event was not handed to the debugger once with its references given back");
    Run(2, "a waiting event crashed", "a waiting event did not return the debugger's answer");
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
source = (options.root / 'ntos/dbgk/dbgobject.c').read_text(errors='replace').replace('\r\n', '\n')
code = PREFIX + function(source, 'DbgkpQueueMessage') + MAIN
with tempfile.TemporaryDirectory() as temp:
    path, binary = Path(temp) / 'test.c', Path(temp) / 'test'
    path.write_text(code)
    subprocess.run([options.cc, '-std=gnu11', '-w', '-Werror=implicit-function-declaration',
                    '-o', str(binary), str(path)], check=True)
    raise SystemExit(1 if subprocess.run([str(binary)]).returncode else 0)
