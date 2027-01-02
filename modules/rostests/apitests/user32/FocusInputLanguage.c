/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test when a thread takes the input language that was chosen last
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#define CLASSNAME L"FocusInputLanguage"

typedef enum
{
    PeerRead,
    PeerActivate,
    PeerTakeFocus,
    PeerExit
} PEER_ACTION;

typedef struct
{
    UINT Message;
    HKL Layout;
} RECORD;

typedef struct
{
    HANDLE Thread, Command, Done;
    PEER_ACTION Action;
    HKL Layout;
    HWND Wnd;
    DWORD Tid;
} PEER;

static PEER s_Peers[2];
static HWND s_MainWnd;
static RECORD s_Records[8];
static UINT s_Count;
static HWND s_RecordWnd;

static LRESULT CALLBACK
WindowProc(HWND hwnd, UINT Message, WPARAM wParam, LPARAM lParam)
{
    if (hwnd && hwnd == s_RecordWnd && s_Count < _countof(s_Records) &&
        (Message == WM_INPUTLANGCHANGE || Message == WM_SETFOCUS || (Message == WM_IME_SETCONTEXT && wParam)))
    {
        s_Records[s_Count].Message = Message;
        s_Records[s_Count].Layout = GetKeyboardLayout(0);
        s_Count++;
    }
    return DefWindowProcW(hwnd, Message, wParam, lParam);
}

static HWND
CreateTestWindow(int x)
{
    return CreateWindowW(CLASSNAME, CLASSNAME, WS_OVERLAPPEDWINDOW | WS_VISIBLE, x, 50, 200, 150, NULL, NULL,
                         GetModuleHandleW(NULL), NULL);
}

static void
ReadMessages(void)
{
    MSG Msg;

    while (PeekMessageW(&Msg, NULL, 0, 0, PM_REMOVE))
        DispatchMessageW(&Msg);
}

static BOOL
WaitAndReadMessages(HANDLE Object)
{
    DWORD Result;

    do
    {
        Result = MsgWaitForMultipleObjectsEx(1, &Object, 10000, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        ReadMessages();
    } while (Result == WAIT_OBJECT_0 + 1);
    return Result == WAIT_OBJECT_0;
}

static DWORD WINAPI
PeerThread(PVOID Param)
{
    PEER *Peer = Param;

    Peer->Wnd = CreateTestWindow(300 + 50 * (int)(Peer - s_Peers));
    ReadMessages();
    SetEvent(Peer->Done);
    while (WaitAndReadMessages(Peer->Command) && Peer->Action != PeerExit)
    {
        if (Peer->Action == PeerActivate)
            ActivateKeyboardLayout(Peer->Layout, 0);
        else if (Peer->Action == PeerTakeFocus)
            SetForegroundWindow(Peer->Wnd);
        else
            ReadMessages();
        SetEvent(Peer->Done);
    }
    DestroyWindow(Peer->Wnd);
    return 0;
}

static BOOL
StartPeer(PEER *Peer)
{
    Peer->Command = CreateEventW(NULL, FALSE, FALSE, NULL);
    ok(Peer->Command != NULL, "CreateEventW failed with error %lu\n", GetLastError());
    Peer->Done = CreateEventW(NULL, FALSE, FALSE, NULL);
    ok(Peer->Done != NULL, "CreateEventW failed with error %lu\n", GetLastError());
    if (!Peer->Command || !Peer->Done)
        return FALSE;
    Peer->Thread = CreateThread(NULL, 0, PeerThread, Peer, 0, &Peer->Tid);
    ok(Peer->Thread != NULL, "CreateThread failed with error %lu\n", GetLastError());
    if (!Peer->Thread)
        return FALSE;
    if (!WaitAndReadMessages(Peer->Done))
    {
        ok(FALSE, "the peer thread did not start\n");
        return FALSE;
    }
    ok(Peer->Wnd != NULL, "the peer thread has no window\n");
    return Peer->Wnd != NULL;
}

static void
StopPeer(PEER *Peer)
{
    if (Peer->Thread)
    {
        Peer->Action = PeerExit;
        SetEvent(Peer->Command);
        ok(WaitAndReadMessages(Peer->Thread), "the peer thread did not exit\n");
        CloseHandle(Peer->Thread);
    }
    if (Peer->Command)
        CloseHandle(Peer->Command);
    if (Peer->Done)
        CloseHandle(Peer->Done);
}

static void
RunPeer(PEER *Peer, PEER_ACTION Action, HKL Layout)
{
    Peer->Action = Action;
    Peer->Layout = Layout;
    SetEvent(Peer->Command);
    ok(WaitAndReadMessages(Peer->Done), "the peer thread did not answer\n");
}

static BOOL
Prepare(HKL Layout)
{
    UINT i;

    SetForegroundWindow(s_MainWnd);
    ReadMessages();
    for (i = 0; i < _countof(s_Peers); i++)
        RunPeer(&s_Peers[i], PeerActivate, Layout);
    ActivateKeyboardLayout(Layout, 0);
    ReadMessages();
    for (i = 0; i < _countof(s_Peers); i++)
        RunPeer(&s_Peers[i], PeerRead, NULL);
    if (GetForegroundWindow() != s_MainWnd || GetFocus() != s_MainWnd)
    {
        skip("the test window is not the foreground window with the keyboard focus\n");
        return FALSE;
    }
    ok(GetKeyboardLayout(0) == Layout, "the thread has %p, expected %p\n", GetKeyboardLayout(0), Layout);
    for (i = 0; i < _countof(s_Peers); i++)
    {
        ok(GetKeyboardLayout(s_Peers[i].Tid) == Layout, "peer thread %u has %p, expected %p\n", i,
           GetKeyboardLayout(s_Peers[i].Tid), Layout);
    }
    return TRUE;
}

static DWORD WINAPI
LayoutThread(PVOID Param)
{
    *(HKL *)Param = GetKeyboardLayout(0);
    return 0;
}

static void
CheckNewThread(PCSTR Case, HKL Layout)
{
    HKL NewLayout = NULL;
    HANDLE Thread = CreateThread(NULL, 0, LayoutThread, &NewLayout, 0, NULL);

    ok(Thread != NULL, "%s: CreateThread failed with error %lu\n", Case, GetLastError());
    if (!Thread)
        return;
    ok(WaitAndReadMessages(Thread), "%s: the new thread did not end\n", Case);
    CloseHandle(Thread);
    ok(NewLayout == Layout, "%s: a new thread has %p, expected %p\n", Case, NewLayout, Layout);
}

static void
CheckPeerTakesFocus(PCSTR Case, PEER *Peer, BOOL ByPeer, BOOL Change, HKL Layout)
{
    static const UINT Messages[] = { WM_INPUTLANGCHANGE, WM_IME_SETCONTEXT, WM_SETFOCUS };
    const UINT *Expected = Change ? Messages : Messages + 1;
    UINT i, Count = Change ? 3 : 2;

    s_Count = 0;
    s_RecordWnd = Peer->Wnd;
    if (ByPeer)
        RunPeer(Peer, PeerTakeFocus, NULL);
    else
        SetForegroundWindow(Peer->Wnd);
    RunPeer(Peer, PeerRead, NULL);
    s_RecordWnd = NULL;
    ok(GetForegroundWindow() == Peer->Wnd, "%s: the peer window is not the foreground window\n", Case);
    ok(s_Count == Count, "%s: the peer window got %u messages\n", Case, s_Count);
    for (i = 0; i < Count; i++)
    {
        ok(i < s_Count && s_Records[i].Message == Expected[i], "%s: message %u is 0x%x, expected 0x%x\n", Case, i,
           i < s_Count ? s_Records[i].Message : 0, Expected[i]);
        ok(i < s_Count && s_Records[i].Layout == Layout, "%s: the peer thread had %p with message %u, expected %p\n",
           Case, i < s_Count ? s_Records[i].Layout : NULL, i, Layout);
    }
    ok(GetKeyboardLayout(Peer->Tid) == Layout, "%s: the peer thread has %p, expected %p\n", Case,
       GetKeyboardLayout(Peer->Tid), Layout);
}

static void
TestLayouts(HKL First, HKL Second)
{
    if (Prepare(First))
    {
        CheckNewThread("before a change", First);
        ActivateKeyboardLayout(Second, 0);
        CheckNewThread("activated by the focus thread", Second);
        CheckPeerTakesFocus("activated by the focus thread", &s_Peers[0], TRUE, TRUE, Second);
    }
    if (Prepare(First))
    {
        RunPeer(&s_Peers[0], PeerActivate, Second);
        CheckNewThread("activated by the peer thread", Second);
        ok(GetKeyboardLayout(0) == First, "the focus thread has %p, expected %p\n", GetKeyboardLayout(0), First);
        CheckPeerTakesFocus("activated by the peer thread", &s_Peers[1], TRUE, TRUE, Second);
    }
    if (Prepare(First))
    {
        RunPeer(&s_Peers[0], PeerActivate, Second);
        CheckPeerTakesFocus("moved to another thread", &s_Peers[1], FALSE, TRUE, Second);
    }
    if (Prepare(First))
    {
        RunPeer(&s_Peers[0], PeerActivate, Second);
        CheckPeerTakesFocus("moved to the peer thread", &s_Peers[0], FALSE, FALSE, Second);
    }
}

START_TEST(FocusInputLanguage)
{
    WNDCLASSW wc = { 0 };
    HKL OldLayout = GetKeyboardLayout(0);
    HKL English, Japanese;
    UINT i;

    English = LoadKeyboardLayoutW(L"00000409", KLF_NOTELLSHELL);
    Japanese = LoadKeyboardLayoutW(L"00000411", KLF_NOTELLSHELL);
    ok(English != NULL && Japanese != NULL && English != Japanese, "the layouts are %p and %p\n", English, Japanese);

    wc.lpfnWndProc = WindowProc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = CLASSNAME;
    ok(RegisterClassW(&wc) != 0, "RegisterClassW failed with error %lu\n", GetLastError());
    s_MainWnd = CreateTestWindow(50);
    ok(s_MainWnd != NULL, "CreateWindowW failed with error %lu\n", GetLastError());

    for (i = 0; i < _countof(s_Peers) && StartPeer(&s_Peers[i]); i++)
        ;
    if (i == _countof(s_Peers))
    {
        TestLayouts(English, Japanese);
        TestLayouts(Japanese, English);
    }

    for (i = 0; i < _countof(s_Peers); i++)
        StopPeer(&s_Peers[i]);
    SetForegroundWindow(s_MainWnd);
    ActivateKeyboardLayout(OldLayout, 0);
    ReadMessages();
    DestroyWindow(s_MainWnd);
    UnregisterClassW(CLASSNAME, wc.hInstance);
}
