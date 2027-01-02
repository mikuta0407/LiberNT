/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A failed DriverEntry of the named pipe file system releases what it set up
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "drivers/filesystems/npfs/main.c"
#include "drivers/filesystems/npfs/strucsup.c"
#include <hostrt.h>

enum { None, AliasPool, AliasQuery, Device, SecurityDescriptor, RootDcb };

static const struct
{
    const char *Name;
    NTSTATUS Status;
    LONG LockInitializations;
} Steps[] =
{
    { "no failure", STATUS_SUCCESS, 1 },
    { "alias allocation", STATUS_INSUFFICIENT_RESOURCES, 0 },
    { "second alias query", STATUS_NO_MEMORY, 0 },
    { "device creation", STATUS_OBJECT_NAME_COLLISION, 0 },
    { "security descriptor", STATUS_NO_MEMORY, 1 },
    { "root DCB allocation", STATUS_INSUFFICIENT_RESOURCES, 1 },
};

PNP_VCB NpVcb;
static ULONG FailingStep, Queries;
static LONG Allocations, LockInitializations, Devices;
static BOOLEAN LockedAtDelete;

PVOID
ExAllocatePoolWithTag(POOL_TYPE PoolType, SIZE_T NumberOfBytes, ULONG Tag)
{
    if ((FailingStep == AliasPool && Tag == 'sfpN') || (FailingStep == RootDcb && Tag == NPFS_DCB_TAG))
        return NULL;
    Allocations++;
    return calloc(1, NumberOfBytes);
}

VOID
ExFreePoolWithTag(PVOID P, ULONG Tag)
{
    HOST_CHECK(P != NULL);
    Allocations--;
    free(P);
}

VOID
ExInitializePushLock(PULONG_PTR PushLock)
{
    HOST_CHECK(NpVcb != NULL && PushLock == &NpVcb->Lock);
    LockInitializations++;
    *PushLock = 0;
}

NTSTATUS
RtlQueryRegistryValues(ULONG RelativeTo, PCWSTR Path, PRTL_QUERY_REGISTRY_TABLE QueryTable, PVOID Context, PVOID Environment)
{
    static WCHAR Aliases[] = L"lsarpc\0samr\0netlogonx\0";

    if (++Queries == 2 && FailingStep == AliasQuery)
        return STATUS_NO_MEMORY;
    return QueryTable->QueryRoutine(L"lsass", REG_MULTI_SZ, Aliases, sizeof(Aliases), Context, QueryTable->EntryContext);
}

NTSTATUS
IoCreateDevice(PDRIVER_OBJECT DriverObject, ULONG DeviceExtensionSize, PUNICODE_STRING DeviceName, ULONG DeviceType,
               ULONG DeviceCharacteristics, BOOLEAN Exclusive, PDEVICE_OBJECT *DeviceObject)
{
    if (FailingStep == Device)
        return STATUS_OBJECT_NAME_COLLISION;
    *DeviceObject = calloc(1, sizeof(DEVICE_OBJECT));
    (*DeviceObject)->DeviceExtension = calloc(1, DeviceExtensionSize);
    Devices++;
    return STATUS_SUCCESS;
}

VOID
IoDeleteDevice(PDEVICE_OBJECT DeviceObject)
{
    HOST_CHECK(NpVcb != NULL && DeviceObject->DeviceExtension == NpVcb);
    LockedAtDelete = NpVcb->Lock != 0 || NpVcb->LockOwner != NULL;
    Devices--;
    free(DeviceObject->DeviceExtension);
    free(DeviceObject);
}

NTSTATUS
NTAPI
NpCreateDefaultPipeSecurityDescriptor(PVOID ObjectType, PSECURITY_DESCRIPTOR *Descriptor)
{
    if (FailingStep == SecurityDescriptor)
        return STATUS_NO_MEMORY;
    *Descriptor = ExAllocatePoolWithTag(PagedPool, sizeof(SECURITY_DESCRIPTOR), NPFS_CCB_TAG);
    return STATUS_SUCCESS;
}

VOID NTAPI NpInitializeWaitQueue(PNP_WAIT_QUEUE WaitQueue) { }
VOID RtlInitializeUnicodePrefix(PUNICODE_PREFIX_TABLE PrefixTable) { }
BOOLEAN RtlInsertUnicodePrefix(PUNICODE_PREFIX_TABLE PrefixTable, PUNICODE_STRING Prefix, PUNICODE_PREFIX_TABLE_ENTRY Entry) { return TRUE; }
VOID RtlInitializeGenericTable(PRTL_GENERIC_TABLE Table, PRTL_GENERIC_COMPARE_ROUTINE Compare, PRTL_GENERIC_ALLOCATE_ROUTINE Allocate,
                               PRTL_GENERIC_FREE_ROUTINE Free, PVOID Context) { }

static void
TestStep(ULONG Step)
{
    const char *Name = Steps[Step].Name;
    const BOOLEAN Success = Step == None;
    DRIVER_OBJECT DriverObject = { 0 };
    UNICODE_STRING RegistryPath = { 0 };
    ULONG Index, Lists;
    NTSTATUS Status;

    FailingStep = Step;
    Queries = 0;
    Allocations = LockInitializations = Devices = 0;
    LockedAtDelete = FALSE;
    NpAliases = NULL;
    NpAliasList = NULL;
    NpVcb = NULL;
    RtlZeroMemory(NpAliasListByLength, sizeof(NpAliasListByLength));

    Status = DriverEntry(&DriverObject, &RegistryPath);

    Lists = NpAliasList != NULL;
    for (Index = 0; Index < ARRAYSIZE(NpAliasListByLength); Index++)
        Lists += NpAliasListByLength[Index] != NULL;
    HOST_CHECK_MSG(Status == Steps[Step].Status, "%s: status %08x, expected %08x", Name, (unsigned)Status, (unsigned)Steps[Step].Status);
    HOST_CHECK_MSG(Devices == Success, "%s: %ld devices", Name, (long)Devices);
    HOST_CHECK_MSG(Allocations == (Success ? 3 : 0), "%s: %ld allocations", Name, (long)Allocations);
    HOST_CHECK_MSG(LockInitializations == Steps[Step].LockInitializations, "%s: %ld lock initializations", Name,
                   (long)LockInitializations);
    HOST_CHECK_MSG(!LockedAtDelete, "%s: the device went away with its lock held", Name);
    HOST_CHECK_MSG((NpAliases != NULL) == Success, "%s: alias block %p", Name, NpAliases);
    HOST_CHECK_MSG(Lists == (Success ? 3 : 0), "%s: %lu alias lists", Name, (unsigned long)Lists);
    HOST_CHECK_MSG(!Success || NpVcb->RootDcb != NULL, "%s: no root DCB", Name);
}

int
main(void)
{
    ULONG Step;

    for (Step = None; Step < ARRAYSIZE(Steps); Step++)
        TestStep(Step);
    return HOST_CHECK_DONE();
}
