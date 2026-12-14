# PROJECT:     LiberNT host-native tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     A firmware download whose request cannot be sent is cleaned up once
# COPYRIGHT:   Copyright 2026 LiberNT

import argparse
from pathlib import Path
import subprocess
import tempfile


parser = argparse.ArgumentParser()
parser.add_argument("--root", type=Path, required=True)
parser.add_argument("--cc", required=True)
args = parser.parse_args()
utils = (args.root / "drivers/storage/class/classpnp/utils.c").read_text()

start = utils.index("NTSTATUS\nNTAPI\nClassHwFirmwareDownloadComplete (")
complete = utils[start:utils.index("} // end ClassHwFirmwareDownloadComplete()", start) + 1] + "\n"
download = utils.index("\nClassDeviceHwFirmwareDownloadProcess(")
send = utils.index("ClassSendSrbAsynchronous(DeviceObject,", utils.index("irp2 = IoAllocateIrp", download))
send = utils.rindex("\n", 0, send) + 1
tail = utils[send:utils.index("\n}\n", send) + 3]

fixture = r"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NTAPI
#define _In_
#define _In_reads_opt_(x)
#define _Inexpressible_(x)
typedef void VOID, *PVOID;
typedef unsigned char BOOLEAN;
typedef uint32_t ULONG;
typedef uintptr_t ULONG_PTR;
typedef int32_t NTSTATUS;
typedef struct { int Dummy; } DEVICE_OBJECT, *PDEVICE_OBJECT;
typedef struct { struct { struct { PVOID Argument1; } Others; } Parameters; } IO_STACK_LOCATION, *PIO_STACK_LOCATION;
typedef struct { struct { NTSTATUS Status; ULONG_PTR Information; } IoStatus; IO_STACK_LOCATION Stack; int Completions, Frees, LockReleases; } IRP, *PIRP;
typedef struct { int Dummy; } KLOCK_QUEUE_HANDLE;
typedef struct { PVOID ImageBuffer; } STORAGE_HW_FIRMWARE_DOWNLOAD, *PSTORAGE_HW_FIRMWARE_DOWNLOAD;
typedef struct { int Dummy; } STORAGE_REQUEST_BLOCK, *PSTORAGE_REQUEST_BLOCK;
typedef NTSTATUS (*PIO_COMPLETION_ROUTINE)(PDEVICE_OBJECT, PIRP, PVOID);
#define TRUE 1
#define FALSE 0
#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)
#define STATUS_SUCCESS ((NTSTATUS)0)
#define STATUS_PENDING ((NTSTATUS)0x103)
#define STATUS_MORE_PROCESSING_REQUIRED ((NTSTATUS)0xC0000016)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC000009A)
#define STATUS_NOT_IMPLEMENTED ((NTSTATUS)0xC0000002)
#define IO_NO_INCREMENT 0
#define IO_DISK_INCREMENT 1
#define NT_ASSERT(x) ((void)0)

static int Checks, Failures;
static const char *Case;
#define CHECK(x) do { Checks++; if (!(x)) { \
    Failures++; fprintf(stderr, "%s: line %d: %s\n", Case, __LINE__, #x); \
} } while (0)

static int BufferFrees, SrbFrees;
static PVOID FirmwareBuffer;
static VOID ExFreePool(PVOID p) { if (p == FirmwareBuffer) BufferFrees++; else SrbFrees++; }
#define FREE_POOL(p) { if ((p) != NULL) { ExFreePool(p); (p) = NULL; } }
static PIO_STACK_LOCATION IoGetCurrentIrpStackLocation(PIRP Irp) { return &Irp->Stack; }
static VOID ClassReleaseRemoveLock(PDEVICE_OBJECT Device, PIRP Tag) { (void)Device; Tag->LockReleases++; }
static VOID IoFreeIrp(PIRP Irp) { Irp->Frees++; }
static VOID KeReleaseInStackQueuedSpinLock(KLOCK_QUEUE_HANDLE *Handle) { (void)Handle; }

static PIO_COMPLETION_ROUTINE Irp2Routine;
static PVOID Irp2Context;
static VOID ClassCompleteRequest(PDEVICE_OBJECT Device, PIRP Irp, int Boost)
{
    (void)Boost;
    Irp->Completions++;
    if (Irp->Completions == 1 && Irp->Stack.Parameters.Others.Argument1 != NULL && Irp2Routine)
        Irp2Routine(Device, Irp, Irp2Context);
}
static NTSTATUS ClassSendSrbAsynchronous(PDEVICE_OBJECT Fdo, PSTORAGE_REQUEST_BLOCK Srb, PIRP Irp, PVOID Buffer, ULONG Length, BOOLEAN Write)
{
    (void)Srb; (void)Buffer; (void)Length; (void)Write;
    Irp->IoStatus.Status = STATUS_INSUFFICIENT_RESOURCES;
    SrbFrees++;
    ClassReleaseRemoveLock(Fdo, Irp);
    ClassCompleteRequest(Fdo, Irp, IO_NO_INCREMENT);
    return STATUS_INSUFFICIENT_RESOURCES;
}
"""
fixture += complete + r"""
static NTSTATUS SendDownload(PDEVICE_OBJECT DeviceObject, PIRP Irp, PIRP irp2, PSTORAGE_REQUEST_BLOCK Srb,
                             PSTORAGE_HW_FIRMWARE_DOWNLOAD firmwareDownload, PVOID firmwareImageBuffer, ULONG bufferSize)
{
    NTSTATUS status = STATUS_SUCCESS;
    BOOLEAN lockHeld = FALSE;
    KLOCK_QUEUE_HANDLE lockHandle;

#if 1
""" + tail
fixture += r"""
int main(void)
{
    DEVICE_OBJECT Fdo;
    IRP Master, Irp2;
    STORAGE_REQUEST_BLOCK Srb;
    STORAGE_HW_FIRMWARE_DOWNLOAD Download = { NULL };
    static char Image[64];
    NTSTATUS Status;

    Case = "firmware request that cannot be sent";
    memset(&Master, 0, sizeof(Master));
    memset(&Irp2, 0, sizeof(Irp2));
    FirmwareBuffer = Image;
    Irp2.Stack.Parameters.Others.Argument1 = &Master;
    Irp2Routine = ClassHwFirmwareDownloadComplete;
    Irp2Context = Image;
    Status = SendDownload(&Fdo, &Master, &Irp2, &Srb, &Download, Image, sizeof(Image));
    CHECK(Status == STATUS_PENDING);
    CHECK(BufferFrees == 1);
    CHECK(Irp2.Frees == 1);
    CHECK(Irp2.LockReleases == 1);
    CHECK(Master.Completions == 1 && Master.IoStatus.Status == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(Master.LockReleases == 1);

    printf("classpnp firmware download send: %d checks, %d failures\n", Checks, Failures);
    return Failures ? 1 : 0;
}
"""

with tempfile.TemporaryDirectory() as directory:
    source = Path(directory) / "test.c"
    program = Path(directory) / "test"
    source.write_text(fixture)
    subprocess.run([args.cc, "-std=c11", "-Wall", "-Wno-unused-function", "-Wno-unused-label", "-Wno-unused-variable",
                    "-Wno-unused-but-set-variable", "-o", str(program), str(source)], check=True)
    raise SystemExit(subprocess.run([str(program)]).returncode)
