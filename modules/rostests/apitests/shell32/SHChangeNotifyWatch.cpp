/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests the file system change notifications of watched folders
 * COPYRIGHT:   Copyright 2026 mikuta0407 <mikuta0407@mikuta0407.net>
 */

#include "shelltest.h"
#include <strsafe.h>

#define WATCH_DIRS      4
#define WATCH_FILES     8
#define WM_WATCH_BASE   (WM_APP + 0x100)

static WCHAR s_szBase[MAX_PATH];
static WCHAR s_szDirs[WATCH_DIRS][MAX_PATH];
static BOOL s_bCreated[WATCH_DIRS][WATCH_FILES];
static BOOL s_bUpdateDir[WATCH_DIRS];

static VOID
GetWatchFilePath(UINT Dir, UINT File, PWSTR Path)
{
    StringCchPrintfW(Path, MAX_PATH, L"%s\\file%u.txt", s_szDirs[Dir], File);
}

static VOID
RecordEvent(UINT Dir, LONG Event, PCIDLIST_ABSOLUTE Pidl)
{
    WCHAR Path[MAX_PATH], Expected[MAX_PATH];

    if (Event == SHCNE_UPDATEDIR)
    {
        s_bUpdateDir[Dir] = TRUE;
        return;
    }
    if (Event != SHCNE_CREATE || !Pidl || !SHGetPathFromIDListW(Pidl, Path))
        return;
    for (UINT File = 0; File < WATCH_FILES; File++)
    {
        GetWatchFilePath(Dir, File, Expected);
        if (!lstrcmpiW(Path, Expected))
            s_bCreated[Dir][File] = TRUE;
    }
}

static LRESULT CALLBACK
WatchWndProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    if (uMsg >= WM_WATCH_BASE && uMsg < WM_WATCH_BASE + WATCH_DIRS)
    {
        PIDLIST_ABSOLUTE *Pidls;
        LONG Event;
        HANDLE hLock = SHChangeNotification_Lock((HANDLE)wParam, (DWORD)lParam, &Pidls, &Event);

        if (hLock)
        {
            RecordEvent(uMsg - WM_WATCH_BASE, Event & ~SHCNE_INTERRUPT, Pidls[0]);
            SHChangeNotification_Unlock(hLock);
        }
        return 0;
    }
    return DefWindowProcW(hwnd, uMsg, wParam, lParam);
}

static BOOL
AllEventsSeen(VOID)
{
    for (UINT Dir = 0; Dir < WATCH_DIRS; Dir++)
    {
        if (s_bUpdateDir[Dir])
            continue;
        for (UINT File = 0; File < WATCH_FILES; File++)
        {
            if (!s_bCreated[Dir][File])
                return FALSE;
        }
    }
    return TRUE;
}

static VOID
PumpUntil(DWORD Timeout, BOOL (*Done)(VOID))
{
    DWORD Start = GetTickCount();
    MSG msg;

    while (GetTickCount() - Start < Timeout && !(Done && Done()))
    {
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        MsgWaitForMultipleObjects(0, NULL, FALSE, 50, QS_ALLINPUT);
    }
}

static VOID
RemoveWatchTree(VOID)
{
    WCHAR Path[MAX_PATH];

    for (UINT Dir = 0; Dir < WATCH_DIRS; Dir++)
    {
        for (UINT File = 0; File < WATCH_FILES; File++)
        {
            GetWatchFilePath(Dir, File, Path);
            DeleteFileW(Path);
        }
        RemoveDirectoryW(s_szDirs[Dir]);
    }
    RemoveDirectoryW(s_szBase);
}

static WCHAR s_szLocalFile[MAX_PATH];
static BOOL s_bLocalSeen;

static LRESULT CALLBACK
LocalWndProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    if (uMsg == WM_WATCH_BASE + WATCH_DIRS)
    {
        PIDLIST_ABSOLUTE *Pidls;
        LONG Event;
        WCHAR Path[MAX_PATH];
        HANDLE hLock = SHChangeNotification_Lock((HANDLE)wParam, (DWORD)lParam, &Pidls, &Event);

        if (hLock)
        {
            Event &= ~SHCNE_INTERRUPT;
            if (Event == SHCNE_UPDATEDIR ||
                (Event == SHCNE_CREATE && Pidls[0] && SHGetPathFromIDListW(Pidls[0], Path) &&
                 !lstrcmpiW(Path, s_szLocalFile)))
            {
                s_bLocalSeen = TRUE;
            }
            SHChangeNotification_Unlock(hLock);
        }
        return 0;
    }
    return DefWindowProcW(hwnd, uMsg, wParam, lParam);
}

static BOOL
LocalEventSeen(VOID)
{
    return s_bLocalSeen;
}

static VOID
TestLocalizedFolder(VOID)
{
    WCHAR Folder[MAX_PATH], Ini[MAX_PATH], Module[MAX_PATH], Value[MAX_PATH + 8];
    PIDLIST_ABSOLUTE Parsed, Simple;
    SHChangeNotifyEntry Entry;
    PWSTR Display = NULL;
    WNDCLASSW wc = { 0 };
    ULONG Registration;
    HANDLE hFile;
    HWND hwnd;

    GetTempPathW(_countof(Folder), Folder);
    GetLongPathNameW(Folder, Folder, _countof(Folder));
    StringCchCatW(Folder, _countof(Folder), L"shcnlocal");
    StringCchPrintfW(Ini, _countof(Ini), L"%s\\desktop.ini", Folder);
    StringCchPrintfW(s_szLocalFile, _countof(s_szLocalFile), L"%s\\file.txt", Folder);
    SetFileAttributesW(Folder, FILE_ATTRIBUTE_NORMAL);
    SetFileAttributesW(Ini, FILE_ATTRIBUTE_NORMAL);
    DeleteFileW(Ini);
    DeleteFileW(s_szLocalFile);
    RemoveDirectoryW(Folder);

    ok(CreateDirectoryW(Folder, NULL), "CreateDirectoryW(%ls) failed with %lu\n", Folder, GetLastError());
    GetModuleFileNameW(NULL, Module, _countof(Module));
    StringCchPrintfW(Value, _countof(Value), L"@%s,-100", Module);
    ok(WritePrivateProfileStringW(L".ShellClassInfo", L"LocalizedResourceName", Value, Ini),
       "WritePrivateProfileStringW failed with %lu\n", GetLastError());
    WritePrivateProfileStringW(NULL, NULL, NULL, Ini);
    SetFileAttributesW(Ini, FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM);
    SetFileAttributesW(Folder, FILE_ATTRIBUTE_READONLY);

    Parsed = ILCreateFromPathW(Folder);
    Simple = SHSimpleIDListFromPath(Folder);
    ok(Parsed != NULL && Simple != NULL, "No pidl for %ls\n", Folder);
    if (Parsed)
    {
        HRESULT hr = SHGetNameFromIDList(Parsed, SIGDN_NORMALDISPLAY, &Display);
        ok(hr == S_OK, "SHGetNameFromIDList failed with 0x%lx\n", hr);
        if (SUCCEEDED(hr))
        {
            ok(!lstrcmpW(Display, L"LiberNT test type"), "Display name '%ls'\n", Display);
            CoTaskMemFree(Display);
        }
    }
    if (Parsed && Simple)
        ok(ILIsEqual(Parsed, Simple), "The parsed and the simple pidl of %ls differ\n", Folder);

    wc.lpfnWndProc = LocalWndProc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"SHChangeNotifyWatchLocal";
    RegisterClassW(&wc);
    hwnd = CreateWindowW(wc.lpszClassName, NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, wc.hInstance, NULL);
    ok(hwnd != NULL, "CreateWindowW failed with %lu\n", GetLastError());
    if (hwnd && Parsed)
    {
        Entry.pidl = Parsed;
        Entry.fRecursive = FALSE;
        Registration = SHChangeNotifyRegister(hwnd, SHCNRF_InterruptLevel | SHCNRF_NewDelivery,
                                              SHCNE_CREATE | SHCNE_UPDATEDIR, WM_WATCH_BASE + WATCH_DIRS, 1, &Entry);
        ok(Registration != 0, "SHChangeNotifyRegister(%ls) failed\n", Folder);
        PumpUntil(1000, NULL);
        s_bLocalSeen = FALSE;
        hFile = CreateFileW(s_szLocalFile, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        ok(hFile != INVALID_HANDLE_VALUE, "CreateFileW(%ls) failed with %lu\n", s_szLocalFile, GetLastError());
        if (hFile != INVALID_HANDLE_VALUE)
            CloseHandle(hFile);
        PumpUntil(10000, LocalEventSeen);
        ok(s_bLocalSeen, "No SHCNE_CREATE or SHCNE_UPDATEDIR for %ls\n", s_szLocalFile);
        if (Registration)
            SHChangeNotifyDeregister(Registration);
    }
    if (hwnd)
        DestroyWindow(hwnd);

    ILFree(Parsed);
    ILFree(Simple);
    SetFileAttributesW(Folder, FILE_ATTRIBUTE_NORMAL);
    SetFileAttributesW(Ini, FILE_ATTRIBUTE_NORMAL);
    DeleteFileW(Ini);
    DeleteFileW(s_szLocalFile);
    RemoveDirectoryW(Folder);
}

START_TEST(SHChangeNotifyWatch)
{
    WNDCLASSW wc = { 0 };
    ULONG Registrations[WATCH_DIRS] = { 0 };
    PIDLIST_ABSOLUTE Pidls[WATCH_DIRS] = { NULL };
    WCHAR Path[MAX_PATH];
    HWND hwnd;

    if (!GetShellWindow())
    {
        skip("No shell window\n");
        return;
    }

    GetTempPathW(_countof(s_szBase), s_szBase);
    GetLongPathNameW(s_szBase, s_szBase, _countof(s_szBase));
    StringCchCatW(s_szBase, _countof(s_szBase), L"shcnwatch");
    for (UINT Dir = 0; Dir < WATCH_DIRS; Dir++)
        StringCchPrintfW(s_szDirs[Dir], MAX_PATH, L"%s\\dir%u", s_szBase, Dir);
    RemoveWatchTree();
    ok(CreateDirectoryW(s_szBase, NULL), "CreateDirectoryW(%ls) failed with %lu\n", s_szBase, GetLastError());
    for (UINT Dir = 0; Dir < WATCH_DIRS; Dir++)
        ok(CreateDirectoryW(s_szDirs[Dir], NULL), "CreateDirectoryW(%ls) failed with %lu\n", s_szDirs[Dir], GetLastError());

    wc.lpfnWndProc = WatchWndProc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"SHChangeNotifyWatch";
    RegisterClassW(&wc);
    hwnd = CreateWindowW(wc.lpszClassName, NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, wc.hInstance, NULL);
    ok(hwnd != NULL, "CreateWindowW failed with %lu\n", GetLastError());
    if (!hwnd)
    {
        RemoveWatchTree();
        return;
    }

    for (UINT Dir = 0; Dir < WATCH_DIRS; Dir++)
    {
        SHChangeNotifyEntry Entry;

        Pidls[Dir] = ILCreateFromPathW(s_szDirs[Dir]);
        ok(Pidls[Dir] != NULL, "ILCreateFromPathW(%ls) failed\n", s_szDirs[Dir]);
        Entry.pidl = Pidls[Dir];
        Entry.fRecursive = FALSE;
        Registrations[Dir] = SHChangeNotifyRegister(hwnd, SHCNRF_InterruptLevel | SHCNRF_NewDelivery,
                                                    SHCNE_CREATE | SHCNE_UPDATEDIR,
                                                    WM_WATCH_BASE + Dir, 1, &Entry);
        ok(Registrations[Dir] != 0, "SHChangeNotifyRegister(%ls) failed\n", s_szDirs[Dir]);
    }

    PumpUntil(1000, NULL);
    ZeroMemory(s_bCreated, sizeof(s_bCreated));
    ZeroMemory(s_bUpdateDir, sizeof(s_bUpdateDir));

    for (UINT File = 0; File < WATCH_FILES; File++)
    {
        for (UINT Dir = 0; Dir < WATCH_DIRS; Dir++)
        {
            HANDLE hFile;

            GetWatchFilePath(Dir, File, Path);
            hFile = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
            ok(hFile != INVALID_HANDLE_VALUE, "CreateFileW(%ls) failed with %lu\n", Path, GetLastError());
            if (hFile != INVALID_HANDLE_VALUE)
                CloseHandle(hFile);
        }
    }

    PumpUntil(10000, AllEventsSeen);

    for (UINT Dir = 0; Dir < WATCH_DIRS; Dir++)
    {
        if (s_bUpdateDir[Dir])
            continue;
        for (UINT File = 0; File < WATCH_FILES; File++)
        {
            GetWatchFilePath(Dir, File, Path);
            ok(s_bCreated[Dir][File], "No SHCNE_CREATE or SHCNE_UPDATEDIR for %ls\n", Path);
        }
    }

    for (UINT Dir = 0; Dir < WATCH_DIRS; Dir++)
    {
        if (Registrations[Dir])
            ok(SHChangeNotifyDeregister(Registrations[Dir]), "SHChangeNotifyDeregister failed\n");
        if (Pidls[Dir])
            ILFree(Pidls[Dir]);
    }
    DestroyWindow(hwnd);
    RemoveWatchTree();

    HRESULT hrCom = CoInitialize(NULL);
    ok(SUCCEEDED(hrCom), "CoInitialize failed with 0x%lx\n", hrCom);
    TestLocalizedFolder();
    if (SUCCEEDED(hrCom))
        CoUninitialize();
}
