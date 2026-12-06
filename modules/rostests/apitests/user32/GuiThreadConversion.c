/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test that threads keep their state across their first windowing call while kernel stacks are reused
 * COPYRIGHT:   Copyright 2026 mikuta0407 <mikuta0407@mikuta0407.net>
 */

#include "precomp.h"

#define GUI_ROUNDS 16
#define GUI_BATCH 16
#define GUI_CANARIES 32
#define GUI_EXIT_OK 0x600D

static volatile LONG StopChurn;
static volatile LONG NotGuiBeforeCall;

static
DWORD
WINAPI
EmptyThread(
    _In_ LPVOID Parameter)
{
    UNREFERENCED_PARAMETER(Parameter);
    return 0;
}

static
DWORD
WINAPI
ChurnThread(
    _In_ LPVOID Parameter)
{
    HANDLE Thread;

    UNREFERENCED_PARAMETER(Parameter);

    while (!StopChurn)
    {
        Thread = CreateThread(NULL, 0, EmptyThread, NULL, 0, NULL);
        if (Thread == NULL)
            continue;
        WaitForSingleObject(Thread, INFINITE);
        CloseHandle(Thread);
    }
    return 0;
}

static
DWORD
WINAPI
GuiThread(
    _In_ LPVOID Parameter)
{
    volatile ULONG Canary[GUI_CANARIES];
    ULONG Seed = (ULONG)(ULONG_PTR)Parameter;
    ULONG Index;

    for (Index = 0; Index < GUI_CANARIES; Index++)
        Canary[Index] = Seed * 0x9E3779B1u + Index;

    if (!IsGUIThread(FALSE))
        InterlockedIncrement(&NotGuiBeforeCall);

    GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);

    for (Index = 0; Index < GUI_CANARIES; Index++)
    {
        if (Canary[Index] != Seed * 0x9E3779B1u + Index)
            return 1;
    }

    if (!IsGUIThread(FALSE))
        return 2;

    return GUI_EXIT_OK;
}

START_TEST(GuiThreadConversion)
{
    HANDLE Churn[4], Threads[GUI_BATCH];
    SYSTEM_INFO Info;
    ULONG ChurnCount, Round, Index, Bad = 0, Started = 0;
    DWORD ExitCode;

    GetSystemInfo(&Info);
    ChurnCount = min(Info.dwNumberOfProcessors, RTL_NUMBER_OF(Churn));
    StopChurn = 0;
    for (Index = 0; Index < ChurnCount; Index++)
    {
        Churn[Index] = CreateThread(NULL, 0, ChurnThread, NULL, 0, NULL);
        ok(Churn[Index] != NULL, "CreateThread failed %lu\n", GetLastError());
    }

    for (Round = 0; Round < GUI_ROUNDS; Round++)
    {
        for (Index = 0; Index < GUI_BATCH; Index++)
        {
            Threads[Index] = CreateThread(NULL, 0, GuiThread, (LPVOID)(ULONG_PTR)(Round * GUI_BATCH + Index + 1), 0, NULL);
            ok(Threads[Index] != NULL, "CreateThread failed %lu\n", GetLastError());
        }

        for (Index = 0; Index < GUI_BATCH; Index++)
        {
            if (Threads[Index] == NULL)
                continue;
            ok(WaitForSingleObject(Threads[Index], 30000) == WAIT_OBJECT_0, "Thread %lu did not end\n", Index);
            ok(GetExitCodeThread(Threads[Index], &ExitCode), "GetExitCodeThread failed %lu\n", GetLastError());
            if (ExitCode != GUI_EXIT_OK)
                Bad++;
            Started++;
            CloseHandle(Threads[Index]);
        }
    }

    InterlockedExchange(&StopChurn, 1);
    for (Index = 0; Index < ChurnCount; Index++)
    {
        if (Churn[Index] == NULL)
            continue;
        WaitForSingleObject(Churn[Index], INFINITE);
        CloseHandle(Churn[Index]);
    }

    ok(Started == GUI_ROUNDS * GUI_BATCH, "%lu of %u threads ran\n", Started, GUI_ROUNDS * GUI_BATCH);
    ok(Bad == 0, "%lu threads lost their state across their first windowing call\n", Bad);
    trace("%ld threads were not GUI threads before their first windowing call\n", NotGuiBeforeCall);
}
