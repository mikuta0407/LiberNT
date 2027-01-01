/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the selected text service and the foreground key event sink of a thread
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include "testtip.h"


static void Pump(void)
{
    MSG msg;
    while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
        DispatchMessageW(&msg);
}

static ITfThreadMgrEx *CreateManager(void)
{
    ITfThreadMgrEx *pMgr = NULL;
    ok_hr(CoCreateInstance(CLSID_TF_ThreadMgr, NULL, CLSCTX_INPROC_SERVER, IID_ITfThreadMgrEx, (void **)&pMgr), S_OK);
    return pMgr;
}

static HWND CreateFocusedWindow(void)
{
    HWND hwnd = CreateWindowExW(0, L"EDIT", L"", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 200, 100, NULL, NULL,
                                GetModuleHandleW(NULL), NULL);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
    Pump();
    ok(GetFocus() == hwnd, "the window has no focus\n");
    return hwnd;
}

static const GUID s_guidNull = {};
static HKL s_hklTip, s_hklOther;

#define ok_profile(fTip) ok_profile_(__LINE__, fTip)
static void ok_profile_(int line, BOOL fTip)
{
    ITfInputProcessorProfileMgr *pMgr = NULL;
    ITfInputProcessorProfiles *pProfiles = NULL;
    TF_INPUTPROCESSORPROFILE profile;
    LANGID langid = 0xdead;
    GUID guid;
    HRESULT hr;

    CoCreateInstance(CLSID_TF_InputProcessorProfiles, NULL, CLSCTX_INPROC_SERVER, IID_ITfInputProcessorProfileMgr,
                     (void **)&pMgr);
    CoCreateInstance(CLSID_TF_InputProcessorProfiles, NULL, CLSCTX_INPROC_SERVER, IID_ITfInputProcessorProfiles,
                     (void **)&pProfiles);
    if (pMgr && pProfiles)
    {
        memset(&profile, 0xcc, sizeof(profile));
        hr = pMgr->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD, &profile);
        ok_(__FILE__, line)(hr == S_OK, "GetActiveProfile returned 0x%lx\n", hr);
        ok_(__FILE__, line)(profile.dwProfileType == (fTip ? TF_PROFILETYPE_INPUTPROCESSOR
                                                           : TF_PROFILETYPE_KEYBOARDLAYOUT),
                            "type %lu\n", profile.dwProfileType);
        ok_(__FILE__, line)(profile.langid == LOWORD(GetKeyboardLayout(0)), "language 0x%x\n", profile.langid);
        ok_(__FILE__, line)(profile.clsid == (fTip ? CLSID_TestTip : s_guidNull), "text service %s\n",
                            wine_dbgstr_guid(&profile.clsid));
        ok_(__FILE__, line)(profile.guidProfile == (fTip ? GUID_TestTipProfile : s_guidNull), "profile %s\n",
                            wine_dbgstr_guid(&profile.guidProfile));
        ok_(__FILE__, line)(profile.catid == GUID_TFCAT_TIP_KEYBOARD, "category %s\n",
                            wine_dbgstr_guid(&profile.catid));
        ok_(__FILE__, line)(profile.hkl == (fTip ? NULL : GetKeyboardLayout(0)), "layout %p\n", profile.hkl);
        ok_(__FILE__, line)(profile.dwFlags == (TF_IPP_FLAG_ACTIVE | TF_IPP_FLAG_ENABLED), "flags 0x%lx\n",
                            profile.dwFlags);

        memset(&guid, 0xcc, sizeof(guid));
        hr = pProfiles->GetActiveLanguageProfile(CLSID_TestTip, &langid, &guid);
        ok_(__FILE__, line)(hr == (fTip ? S_OK : S_FALSE), "GetActiveLanguageProfile returned 0x%lx\n", hr);
        ok_(__FILE__, line)(langid == (fTip ? LOWORD(s_hklTip) : 0), "language 0x%x\n", langid);
        ok_(__FILE__, line)(guid == (fTip ? GUID_TestTipProfile : s_guidNull), "profile %s\n",
                            wine_dbgstr_guid(&guid));
    }
    if (pMgr)
        pMgr->Release();
    if (pProfiles)
        pProfiles->Release();
}

static void TestProfile(BOOL fTip, DWORD dwFlags)
{
    ULONG cActivate = fTip ? g_pTip->cActivate : 0;
    TfClientId tid;

    winetest_push_context("text service %d, flags 0x%lx", fTip, dwFlags);
    ok_profile(fTip);
    ActivateKeyboardLayout(s_hklOther, 0);
    ok_profile(FALSE);
    ActivateKeyboardLayout(s_hklTip, 0);
    ok_profile(fTip);
    ITfThreadMgrEx *pMgr = CreateManager();
    if (pMgr)
    {
        ok_profile(fTip);
        if (fTip)
            ok_long(g_pTip->cActivate - cActivate, 0);
        ok_hr(pMgr->ActivateEx(&tid, dwFlags), S_OK);
        ok_profile(fTip);
        if (fTip)
            ok_long(g_pTip->cActivate - cActivate, dwFlags ? 0 : 1);
        HWND hwnd = CreateFocusedWindow();
        ok_profile(fTip);
        DestroyWindow(hwnd);
        Pump();
        ok_profile(fTip);
        ok_hr(pMgr->Deactivate(), S_OK);
        ok_profile(fTip);
        pMgr->Release();
        ok_profile(fTip);
    }
    winetest_pop_context();
}

static void TestDeselect(void)
{
    ITfInputProcessorProfileMgr *pProfileMgr = NULL;
    ITfThreadMgrEx *pMgr = CreateManager();
    TF_INPUTPROCESSORPROFILE profile = {};
    TfClientId tid;

    CoCreateInstance(CLSID_TF_InputProcessorProfiles, NULL, CLSCTX_INPROC_SERVER, IID_ITfInputProcessorProfileMgr,
                     (void **)&pProfileMgr);
    if (pMgr && pProfileMgr)
    {
        ok_hr(pMgr->ActivateEx(&tid, 0), S_OK);
        ok_profile(TRUE);
        ok_hr(pProfileMgr->DeactivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, LOWORD(s_hklTip), CLSID_TestTip,
                                             GUID_TestTipProfile, NULL, 0), S_OK);
        ok_hr(pProfileMgr->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD, &profile), S_OK);
        ok(profile.clsid != CLSID_TestTip, "the text service is still selected\n");
        ok_hr(pProfileMgr->ActivateProfile(TF_PROFILETYPE_KEYBOARDLAYOUT, LOWORD(s_hklOther), s_guidNull, s_guidNull,
                                           s_hklOther, TF_IPPMF_DONTCARECURRENTINPUTLANGUAGE), S_OK);
        ok_profile(FALSE);
        ok_hr(pMgr->Deactivate(), S_OK);
    }
    if (pProfileMgr)
        pProfileMgr->Release();
    if (pMgr)
        pMgr->Release();
}

class CKeySink : public ITfKeyEventSink
{
public:
    STDMETHODIMP QueryInterface(REFIID riid, void **ppv) override
    {
        *ppv = (riid == IID_IUnknown || riid == IID_ITfKeyEventSink) ? this : NULL;
        return *ppv ? S_OK : E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 2; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP OnSetFocus(BOOL fForeground) override
    {
        ++(fForeground ? cGained : cLost);
        cDeactivate = g_pTip->cDeactivate;
        return S_OK;
    }
    STDMETHODIMP OnTestKeyDown(ITfContext *, WPARAM, LPARAM, BOOL *pfEaten) override { return Ignore(pfEaten); }
    STDMETHODIMP OnTestKeyUp(ITfContext *, WPARAM, LPARAM, BOOL *pfEaten) override { return Ignore(pfEaten); }
    STDMETHODIMP OnKeyDown(ITfContext *, WPARAM, LPARAM, BOOL *pfEaten) override { return Ignore(pfEaten); }
    STDMETHODIMP OnKeyUp(ITfContext *, WPARAM, LPARAM, BOOL *pfEaten) override { return Ignore(pfEaten); }
    STDMETHODIMP OnPreservedKey(ITfContext *, REFGUID, BOOL *pfEaten) override { return Ignore(pfEaten); }

    ULONG cGained;
    ULONG cLost;
    ULONG cDeactivate;

private:
    HRESULT Ignore(BOOL *pfEaten)
    {
        *pfEaten = FALSE;
        return S_OK;
    }
};

#define ok_foreground(pKeyMgr, fTip) ok_foreground_(__LINE__, pKeyMgr, fTip)
static void ok_foreground_(int line, ITfKeystrokeMgr *pKeyMgr, BOOL fTip)
{
    CLSID clsid;
    memset(&clsid, 0xcc, sizeof(clsid));
    HRESULT hr = pKeyMgr->GetForeground(&clsid);
    ok_(__FILE__, line)(hr == (fTip ? S_OK : S_FALSE), "GetForeground returned 0x%lx\n", hr);
    ok_(__FILE__, line)(clsid == (fTip ? CLSID_TestTip : s_guidNull), "foreground %s\n", wine_dbgstr_guid(&clsid));
}

static void TestForeground(void)
{
    static CKeySink s_sink;
    ITfThreadMgrEx *pMgr = CreateManager();
    ITfKeystrokeMgr *pKeyMgr = NULL;
    TfClientId tid;

    if (!pMgr)
        return;
    pMgr->QueryInterface(IID_ITfKeystrokeMgr, (void **)&pKeyMgr);
    ok_foreground(pKeyMgr, FALSE);
    ok_hr(pMgr->ActivateEx(&tid, 0), S_OK);
    ok_foreground(pKeyMgr, FALSE);
    for (ULONG i = 1; i <= 2; i++)
    {
        winetest_push_context("window %lu", i);
        ULONG cDeactivate = g_pTip->cDeactivate;
        HWND hwnd = CreateFocusedWindow();
        ok_foreground(pKeyMgr, FALSE);
        ok_hr(pKeyMgr->AdviseKeyEventSink(g_pTip->tid, &s_sink, TRUE), S_OK);
        ok_long(s_sink.cGained, i);
        ok_foreground(pKeyMgr, TRUE);
        SetFocus(NULL);
        Pump();
        ok_foreground(pKeyMgr, FALSE);
        SetFocus(hwnd);
        Pump();
        ok_foreground(pKeyMgr, TRUE);
        ok_long(s_sink.cGained, i);
        ok_long(s_sink.cLost, i - 1);
        DestroyWindow(hwnd);
        Pump();
        ok_long(g_pTip->cDeactivate - cDeactivate, 1);
        ok_long(s_sink.cGained, i);
        ok_long(s_sink.cLost, i);
        ok_long(s_sink.cDeactivate, cDeactivate);
        ok_foreground(pKeyMgr, FALSE);
        winetest_pop_context();
    }

    HWND hwnd = CreateFocusedWindow();
    ok_hr(pKeyMgr->AdviseKeyEventSink(g_pTip->tid, &s_sink, TRUE), S_OK);
    ok_hr(pKeyMgr->UnadviseKeyEventSink(g_pTip->tid), S_OK);
    ok_foreground(pKeyMgr, FALSE);
    ok_long(s_sink.cGained, 3);
    ok_long(s_sink.cLost, 2);
    DestroyWindow(hwnd);
    Pump();
    ok_long(s_sink.cLost, 2);
    ok_hr(pMgr->Deactivate(), S_OK);
    pKeyMgr->Release();
    pMgr->Release();
}

static void TestForegroundWithoutWindow(void)
{
    static CKeySink s_sink;
    ITfThreadMgrEx *pMgr = CreateManager();
    ITfKeystrokeMgr *pKeyMgr = NULL;
    ITfDocumentMgr *pDocMgr = NULL;
    TfClientId tid;

    if (!pMgr)
        return;
    pMgr->QueryInterface(IID_ITfKeystrokeMgr, (void **)&pKeyMgr);
    ok_hr(pMgr->ActivateEx(&tid, 0), S_OK);
    ok_hr(pMgr->CreateDocumentMgr(&pDocMgr), S_OK);
    ok_hr(pKeyMgr->AdviseKeyEventSink(g_pTip->tid, &s_sink, TRUE), S_OK);
    ok_foreground(pKeyMgr, TRUE);
    ok_hr(pMgr->SetFocus(pDocMgr), S_OK);
    ok_foreground(pKeyMgr, TRUE);

    HWND hwnd = CreateFocusedWindow();
    SetFocus(NULL);
    Pump();
    ok_foreground(pKeyMgr, FALSE);
    ok_hr(pMgr->SetFocus(pDocMgr), S_OK);
    ok_foreground(pKeyMgr, FALSE);
    SetFocus(hwnd);
    Pump();
    ok_foreground(pKeyMgr, TRUE);
    DestroyWindow(hwnd);
    Pump();
    ok_foreground(pKeyMgr, FALSE);

    ok_hr(pMgr->Deactivate(), S_OK);
    pDocMgr->Release();
    pKeyMgr->Release();
    pMgr->Release();
}

static const GUID s_guidProfile2 = {0x6b3a3f42, 0x51d2, 0x4c1e, {0x9a, 0x37, 0x1f, 0x52, 0x8c, 0x0e, 0x4d, 0x71}};
static const GUID s_guidMissing = {0x6b3a3f43, 0x51d2, 0x4c1e, {0x9a, 0x37, 0x1f, 0x52, 0x8c, 0x0e, 0x4d, 0x71}};

class CActivationSink : public ITfInputProcessorProfileActivationSink
{
public:
    STDMETHODIMP QueryInterface(REFIID riid, void **ppv) override
    {
        *ppv = (riid == IID_IUnknown || riid == IID_ITfInputProcessorProfileActivationSink) ? this : NULL;
        return *ppv ? S_OK : E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 2; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP OnActivated(DWORD dwProfileType, LANGID langid, REFCLSID clsid, REFGUID catid, REFGUID guidProfile,
                             HKL hkl, DWORD dwFlags) override
    {
        ++cCalls;
        guidLast = guidProfile;
        dwLastFlags = dwFlags;
        return S_OK;
    }
    ULONG cCalls;
    GUID guidLast;
    DWORD dwLastFlags;
};

static void SetUpProfile(LANGID langid, REFGUID guidProfile, BOOL fAdd)
{
    typedef BOOL (WINAPI *FN_InstallLayoutOrTip)(LPCWSTR, DWORD);
    HMODULE hInput = LoadLibraryW(L"input.dll");
    FN_InstallLayoutOrTip fnInstall =
        hInput ? (FN_InstallLayoutOrTip)GetProcAddress(hInput, "InstallLayoutOrTip") : NULL;
    ITfInputProcessorProfiles *pProfiles = NULL;
    WCHAR szClsid[40], szProfile[40], szTip[100];

    CoCreateInstance(CLSID_TF_InputProcessorProfiles, NULL, CLSCTX_INPROC_SERVER, IID_ITfInputProcessorProfiles,
                     (void **)&pProfiles);
    if (!pProfiles)
        return;
    StringFromGUID2(CLSID_TestTip, szClsid, _countof(szClsid));
    StringFromGUID2(guidProfile, szProfile, _countof(szProfile));
    StringCchPrintfW(szTip, _countof(szTip), L"%04X:%s%s", langid, szClsid, szProfile);
    if (fAdd)
    {
        ok_hr(pProfiles->AddLanguageProfile(CLSID_TestTip, langid, guidProfile, L"Test TIP 2", 10, NULL, 0, 0), S_OK);
        ok_hr(pProfiles->EnableLanguageProfile(CLSID_TestTip, langid, guidProfile, TRUE), S_OK);
    }
    if (fnInstall)
        fnInstall(szTip, fAdd ? 0 : 1);
    if (!fAdd)
        pProfiles->RemoveLanguageProfile(CLSID_TestTip, langid, guidProfile);
    pProfiles->Release();
}

static BOOL WaitForProfile(LANGID langid, REFGUID guidProfile)
{
    ITfInputProcessorProfileMgr *pProfileMgr = NULL;
    TF_INPUTPROCESSORPROFILE profile = {};

    CoCreateInstance(CLSID_TF_InputProcessorProfiles, NULL, CLSCTX_INPROC_SERVER, IID_ITfInputProcessorProfileMgr,
                     (void **)&pProfileMgr);
    if (!pProfileMgr)
        return FALSE;
    for (UINT i = 0; i < 100 && !(profile.dwFlags & TF_IPP_FLAG_ENABLED); i++)
    {
        Pump();
        if (i)
            MsgWaitForMultipleObjects(0, NULL, FALSE, 100, QS_ALLINPUT);
        if (pProfileMgr->GetProfile(TF_PROFILETYPE_INPUTPROCESSOR, langid, CLSID_TestTip, guidProfile, NULL,
                                    &profile) != S_OK)
        {
            profile.dwFlags = 0;
        }
    }
    pProfileMgr->Release();
    return !!(profile.dwFlags & TF_IPP_FLAG_ENABLED);
}

static ULONG CountEnabledProfiles(ITfInputProcessorProfileMgr *pProfileMgr, LANGID langid)
{
    IEnumTfInputProcessorProfiles *pEnum = NULL;
    TF_INPUTPROCESSORPROFILE profile;
    ULONG cFetched, cEnabled = 0;

    ok_hr(pProfileMgr->EnumProfiles(langid, &pEnum), S_OK);
    if (!pEnum)
        return 0;
    while (pEnum->Next(1, &profile, &cFetched) == S_OK && cFetched)
    {
        if (profile.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR && profile.langid == langid &&
            profile.catid == GUID_TFCAT_TIP_KEYBOARD && (profile.dwFlags & TF_IPP_FLAG_ENABLED))
        {
            ++cEnabled;
        }
    }
    pEnum->Release();
    return cEnabled;
}

#define ok_active(type, langid, guid) ok_active_(__LINE__, pProfileMgr, type, langid, guid)
static void ok_active_(int line, ITfInputProcessorProfileMgr *pProfileMgr, DWORD dwType, LANGID langid, REFGUID guid)
{
    TF_INPUTPROCESSORPROFILE profile = {};
    HRESULT hr = pProfileMgr->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD, &profile);
    ok_(__FILE__, line)(hr == S_OK, "GetActiveProfile returned 0x%lx\n", hr);
    ok_(__FILE__, line)(profile.dwProfileType == dwType, "type %lu\n", profile.dwProfileType);
    ok_(__FILE__, line)(profile.langid == langid, "language 0x%x\n", profile.langid);
    ok_(__FILE__, line)(profile.guidProfile == guid, "profile %s\n", wine_dbgstr_guid(&profile.guidProfile));
}

static void TestNextProfile(BOOL fActivate)
{
    static CActivationSink s_sink;
    LANGID langid = LOWORD(s_hklTip), langidOther = LOWORD(s_hklOther);
    ITfInputProcessorProfileMgr *pProfileMgr = NULL;
    ITfInputProcessorProfiles *pProfiles = NULL;
    ITfThreadMgrEx *pMgr = CreateManager();
    ITfSource *pSource = NULL;
    TF_INPUTPROCESSORPROFILE profile = {}, previous;
    DWORD dwCookie = 0;
    BOOL fEnabled, fFirst = FALSE;
    TfClientId tid;

    CoCreateInstance(CLSID_TF_InputProcessorProfiles, NULL, CLSCTX_INPROC_SERVER, IID_ITfInputProcessorProfileMgr,
                     (void **)&pProfileMgr);
    if (!pMgr || !pProfileMgr)
        return;
    if (!fActivate)
    {
        ok_hr(pProfileMgr->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD, &profile), S_OK);
        ok_long(profile.dwProfileType, TF_PROFILETYPE_INPUTPROCESSOR);
        ok_hr(pProfileMgr->DeactivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, langid, profile.clsid, profile.guidProfile,
                                             NULL, 0), S_OK);
        previous = profile;
        ok_hr(pProfileMgr->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD, &profile), S_OK);
        ok_long(profile.dwProfileType, TF_PROFILETYPE_INPUTPROCESSOR);
        ok(profile.guidProfile != previous.guidProfile, "the profile did not change\n");
        pProfileMgr->Release();
        pMgr->Release();
        return;
    }

    pProfileMgr->QueryInterface(IID_ITfInputProcessorProfiles, (void **)&pProfiles);
    pMgr->QueryInterface(IID_ITfSource, (void **)&pSource);
    ok_hr(pMgr->ActivateEx(&tid, 0), S_OK);
    ok_active(TF_PROFILETYPE_INPUTPROCESSOR, langid, GUID_TestTipProfile);
    ok_hr(pSource->AdviseSink(IID_ITfInputProcessorProfileActivationSink, &s_sink, &dwCookie), S_OK);

    ok_hr(pProfileMgr->DeactivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, langid, CLSID_TestTip, s_guidMissing, NULL, 0),
          E_FAIL);
    ok_hr(pProfileMgr->DeactivateProfile(TF_PROFILETYPE_KEYBOARDLAYOUT, langid, s_guidNull, s_guidNull, s_hklTip, 0),
          E_INVALIDARG);
    ok_hr(pProfileMgr->DeactivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, langid, CLSID_TestTip, s_guidProfile2, NULL, 0),
          S_OK);
    ok_active(TF_PROFILETYPE_INPUTPROCESSOR, langid, GUID_TestTipProfile);
    ok_long(s_sink.cCalls, 0);

    ULONG cActivate = g_pTip->cActivate, cDeactivate = g_pTip->cDeactivate;
    ok_hr(pProfileMgr->ActivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, langid, CLSID_TestTip, s_guidMissing, NULL, 0),
          E_FAIL);
    ok_hr(pProfileMgr->ActivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, langid, CLSID_TestTip, s_guidProfile2, NULL, 0),
          S_OK);
    ok_active(TF_PROFILETYPE_INPUTPROCESSOR, langid, s_guidProfile2);
    ok_long(g_pTip->cActivate - cActivate, 0);
    ok_long(g_pTip->cDeactivate - cDeactivate, 0);
    ok_long(s_sink.cCalls, 1);
    ok(s_sink.guidLast == s_guidProfile2, "profile %s\n", wine_dbgstr_guid(&s_sink.guidLast));
    ok(s_sink.dwLastFlags & TF_IPSINK_FLAG_ACTIVE, "flags 0x%lx\n", s_sink.dwLastFlags);

    ULONG cEnabled = CountEnabledProfiles(pProfileMgr, langid);
    ok(cEnabled >= 2, "%lu profiles\n", cEnabled);
    pProfileMgr->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD, &profile);
    for (ULONG i = 0; i < cEnabled; i++)
    {
        previous = profile;
        ok_hr(pProfileMgr->DeactivateProfile(previous.dwProfileType, previous.langid, previous.clsid,
                                             previous.guidProfile, NULL, 0), S_OK);
        ok_hr(pProfileMgr->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD, &profile), S_OK);
        ok_long(profile.dwProfileType, TF_PROFILETYPE_INPUTPROCESSOR);
        ok_int(profile.langid, langid);
        ok(profile.guidProfile != previous.guidProfile, "step %lu: the profile did not change\n", i);
        fFirst = fFirst || profile.guidProfile == GUID_TestTipProfile;
    }
    ok(fFirst, "the first profile was left out\n");
    ok_active(TF_PROFILETYPE_INPUTPROCESSOR, langid, s_guidProfile2);

    ok_hr(pProfileMgr->DeactivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, langid, CLSID_TestTip, s_guidProfile2, NULL,
                                         TF_IPPMF_DISABLEPROFILE), S_OK);
    fEnabled = TRUE;
    ok_hr(pProfiles->IsEnabledLanguageProfile(CLSID_TestTip, langid, s_guidProfile2, &fEnabled), S_OK);
    ok_int(fEnabled, FALSE);
    ok_hr(pProfileMgr->ActivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, langid, CLSID_TestTip, s_guidProfile2, NULL, 0),
          E_FAIL);
    ok_hr(pProfileMgr->ActivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, langid, CLSID_TestTip, s_guidProfile2, NULL,
                                       TF_IPPMF_ENABLEPROFILE), S_OK);
    ok_hr(pProfiles->IsEnabledLanguageProfile(CLSID_TestTip, langid, s_guidProfile2, &fEnabled), S_OK);
    ok_int(!!fEnabled, TRUE);
    ok_active(TF_PROFILETYPE_INPUTPROCESSOR, langid, s_guidProfile2);

    ok_hr(pProfileMgr->ActivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, langidOther, CLSID_TestTip, GUID_TestTipProfile,
                                       NULL, 0), E_INVALIDARG);
    ok_active(TF_PROFILETYPE_INPUTPROCESSOR, langid, s_guidProfile2);
    ok_hr(pProfileMgr->ActivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, langidOther, CLSID_TestTip, GUID_TestTipProfile,
                                       NULL, TF_IPPMF_DONTCARECURRENTINPUTLANGUAGE), S_OK);
    ok_active(TF_PROFILETYPE_INPUTPROCESSOR, langidOther, GUID_TestTipProfile);
    ok_int(LOWORD(GetKeyboardLayout(0)), langidOther);
    ok_hr(pProfileMgr->DeactivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, langidOther, CLSID_TestTip,
                                         GUID_TestTipProfile, NULL, 0), S_OK);
    ok_active(TF_PROFILETYPE_KEYBOARDLAYOUT, langidOther, s_guidNull);

    ok_hr(pSource->UnadviseSink(dwCookie), S_OK);
    ok_hr(pMgr->Deactivate(), S_OK);
    pSource->Release();
    pProfiles->Release();
    pProfileMgr->Release();
    pMgr->Release();
}

static DWORD WINAPI TestThread(LPVOID pv)
{
    CoInitialize(NULL);
    switch ((UINT_PTR)pv)
    {
        case 1: TestProfile(TRUE, 0); break;
        case 2: TestProfile(TRUE, TF_TMAE_NOACTIVATETIP); break;
        case 3: TestDeselect(); break;
        case 4: TestForeground(); break;
        case 5: TestForegroundWithoutWindow(); break;
        case 6: TestNextProfile(FALSE); break;
        case 7: TestNextProfile(TRUE); break;
    }
    CoUninitialize();
    return 0;
}

static void RunThread(UINT_PTR iTest)
{
    HANDLE hThread = CreateThread(NULL, 0, TestThread, (LPVOID)iTest, 0, NULL);
    ok(WaitForSingleObject(hThread, 30000) == WAIT_OBJECT_0, "test %u hangs\n", (UINT)iTest);
    CloseHandle(hThread);
}

static DWORD WINAPI IsSelectedThread(LPVOID pv)
{
    ITfInputProcessorProfileMgr *pProfileMgr = NULL;
    TF_INPUTPROCESSORPROFILE profile = { 0 };
    TfClientId tid;

    CoInitialize(NULL);
    ITfThreadMgrEx *pMgr = CreateManager();
    if (pMgr)
        pMgr->ActivateEx(&tid, 0);
    CoCreateInstance(CLSID_TF_InputProcessorProfiles, NULL, CLSCTX_INPROC_SERVER, IID_ITfInputProcessorProfileMgr,
                     (void **)&pProfileMgr);
    if (pProfileMgr)
    {
        pProfileMgr->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD, &profile);
        pProfileMgr->Release();
    }
    *(BOOL *)pv = !!IsEqualGUID(profile.clsid, CLSID_TestTip);
    if (pMgr)
    {
        pMgr->Deactivate();
        pMgr->Release();
    }
    CoUninitialize();
    return 0;
}

static BOOL IsSelected(void)
{
    BOOL fSelected = FALSE;
    HANDLE hThread = CreateThread(NULL, 0, IsSelectedThread, &fSelected, 0, NULL);
    WaitForSingleObject(hThread, 30000);
    CloseHandle(hThread);
    return fSelected;
}

static BOOL SelectTestTip(void)
{
    ITfThreadMgr *pMgr = NULL;
    ITfInputProcessorProfileMgr *pProfileMgr = NULL;
    TfClientId tid;

    CoCreateInstance(CLSID_TF_ThreadMgr, NULL, CLSCTX_INPROC_SERVER, IID_ITfThreadMgr, (void **)&pMgr);
    CoCreateInstance(CLSID_TF_InputProcessorProfiles, NULL, CLSCTX_INPROC_SERVER, IID_ITfInputProcessorProfileMgr,
                     (void **)&pProfileMgr);
    if (pMgr && pProfileMgr && SUCCEEDED(pMgr->Activate(&tid)))
    {
        TestTip_Activate();
        pProfileMgr->ActivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, LOWORD(GetKeyboardLayout(0)), CLSID_TestTip,
                                     GUID_TestTipProfile, NULL,
                                     TF_IPPMF_FORSESSION | TF_IPPMF_DONTCARECURRENTINPUTLANGUAGE);
        for (UINT i = 0; i < 50 && !IsSelected(); i++)
        {
            Pump();
            MsgWaitForMultipleObjects(0, NULL, FALSE, 100, QS_ALLINPUT);
        }
        pMgr->Deactivate();
    }
    if (pProfileMgr)
        pProfileMgr->Release();
    if (pMgr)
        pMgr->Release();
    return IsSelected();
}

START_TEST(activeprofile)
{
    CoInitialize(NULL);
    s_hklTip = GetKeyboardLayout(0);
    s_hklOther = LoadKeyboardLayoutW(LOWORD(s_hklTip) == 0x409 ? L"00000407" : L"00000409", KLF_NOTELLSHELL);
    if (TestTip_Register())
    {
        BOOL fSelected = SelectTestTip();
        ok(fSelected, "the test text service is not selected\n");
        for (UINT_PTR i = 1; fSelected && i < 6; i++)
            RunThread(i);
        if (fSelected)
        {
            SetUpProfile(LOWORD(s_hklTip), s_guidProfile2, TRUE);
            SetUpProfile(LOWORD(s_hklOther), GUID_TestTipProfile, TRUE);
            ok(WaitForProfile(LOWORD(s_hklTip), s_guidProfile2), "the second profile is not enabled\n");
            ok(WaitForProfile(LOWORD(s_hklOther), GUID_TestTipProfile), "the other language is not enabled\n");
            ok(SelectTestTip(), "the test text service is not selected\n");
            RunThread(6);
            RunThread(7);
            SetUpProfile(LOWORD(s_hklOther), GUID_TestTipProfile, FALSE);
            SetUpProfile(LOWORD(s_hklTip), s_guidProfile2, FALSE);
        }
    }
    else
    {
        skip("Cannot register the test text service; run as administrator\n");
    }
    TestTip_Unregister();
    CoUninitialize();
}
