/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// rdpcontrol.cpp - the connection to the PC through CE's RDP control, see app.h
//
// Hosts mstscax.dll, connects to the PC's extender port and opens the extender's virtual
// channels.
//
#define _CRT_SECURE_NO_DEPRECATE 1
#include "app.h"
#include <ole2.h>
#include <olectl.h>
#include <mstsax.h>
#include <string.h>

static HWND s_hView;
static BOOL s_fActive;
static IUnknown *s_pControl;
static IMsRdpClient *s_pClient;
static IMsRdpClientNonScriptable *s_pKeys;
static IOleObject *s_pOle;
static IOleInPlaceObject *s_pInPlace;
static IConnectionPoint *s_pPoint;
static DWORD s_cookie;
static LONG s_reason;
static BOOL s_fLoggedOn;

static void ChannelData(BSTR name, BSTR data)
{
    char channel[16];

    channel[0] = 0;
    if (name != NULL) WideCharToMultiByte(CP_ACP, 0, name, -1, channel, sizeof(channel), NULL, NULL);
    channel[15] = 0;
    SessionData(channel, (const BYTE *)data, SysStringByteLen(data));
}

//------------------------------------------------------------------------------
// Control events. IDs from the type library in mstscax.dll; arguments arrive
// in reverse order.

static const char *EventName(DISPID id)
{
    switch (id) {
    case 1:  return "OnConnecting";
    case 2:  return "OnConnected";
    case 5:  return "OnEnterFullScreenMode";
    case 6:  return "OnLeaveFullScreenMode";
    case 8:  return "OnRequestGoFullScreen";
    case 9:  return "OnRequestLeaveFullScreen";
    case 12: return "OnRemoteDesktopSizeChange";
    case 13: return "OnIdleTimeoutNotification";
    case 14: return "OnRequestContainerMinimize";
    case 18: return "OnAuthenticationWarningDisplayed";
    case 19: return "OnAuthenticationWarningDismissed";
    case 24: return "OnUserNameAcquired";
    case 26: return "OnMouseInputModeChanged";
    case 28: return "OnServiceMessageReceived";
    }
    return "unknown event";
}

static LONG ArgLong(const DISPPARAMS *p, UINT i)
{
    if (p == NULL || i >= p->cArgs) return 0;
    if (V_VT(&p->rgvarg[i]) == VT_I2) return V_I2(&p->rgvarg[i]);
    return V_I4(&p->rgvarg[i]);
}

static void SetBoolArg(const DISPPARAMS *p, UINT i, VARIANT_BOOL value)
{
    if (p != NULL && i < p->cArgs && V_VT(&p->rgvarg[i]) == (VT_BYREF | VT_BOOL) &&
        V_BOOLREF(&p->rgvarg[i]) != NULL) {
        *V_BOOLREF(&p->rgvarg[i]) = value;
    }
}

static void Disconnected(LONG reason)
{
    ExtendedDisconnectReasonCode ext = (ExtendedDisconnectReasonCode)0;

    if (s_pClient != NULL) s_pClient->get_ExtendedDisconnectReason(&ext);
    Log("*** OnDisconnected: reason=%ld (0x%lX) extended=%d, session lasted %lu s", reason, reason,
        (int)ext, SessionSeconds());
    s_fActive = FALSE;
    s_reason = reason;
    SessionDisconnected();
    PostMessage(g_hMain, WM_APP_ENDED, 0, 0);
}

class CEvents : public IDispatch
{
public:
    // The one instance is static, so it is not reference counted
    STDMETHODIMP QueryInterface(REFIID riid, void **ppv)
    {
        if (riid == IID_IUnknown || riid == IID_IDispatch || riid == __uuidof(IMsTscAxEvents)) {
            *ppv = static_cast<IDispatch *>(this);
            return S_OK;
        }
        *ppv = NULL;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() { return 2; }
    STDMETHODIMP_(ULONG) Release() { return 1; }

    STDMETHODIMP GetTypeInfoCount(UINT *p) { *p = 0; return S_OK; }
    STDMETHODIMP GetTypeInfo(UINT, LCID, ITypeInfo **) { return E_NOTIMPL; }
    STDMETHODIMP GetIDsOfNames(REFIID, LPOLESTR *, UINT, LCID, DISPID *) { return E_NOTIMPL; }

    STDMETHODIMP Invoke(DISPID id, REFIID, LCID, WORD, DISPPARAMS *p, VARIANT *, EXCEPINFO *, UINT *)
    {
        switch (id) {
        case 2:
            Log("*** OnConnected");
            SessionConnected();
            break;
        case 3:
            Log("OnLoginComplete");
            s_fLoggedOn = TRUE;
            SetupTell(EVENT_PHASE, "", PHASE_MEDIA_CENTER);
            break;
        case 4:
            Disconnected(ArgLong(p, 0));
            break;
        case 7:     // chanName, data
            if (p != NULL && p->cArgs == 2 && V_VT(&p->rgvarg[1]) == VT_BSTR &&
                V_VT(&p->rgvarg[0]) == VT_BSTR) {
                ChannelData(V_BSTR(&p->rgvarg[1]), V_BSTR(&p->rgvarg[0]));
            } else {
                Log("ERROR OnChannelReceivedData with unexpected arguments");
            }
            break;
        case 10:
            Log("ERROR OnFatalError: %ld", ArgLong(p, 0));
            break;
        case 11:
            Log("OnWarning: %ld", ArgLong(p, 0));
            break;
        case 15:    // pfAllowClose
            SetBoolArg(p, 0, VARIANT_TRUE);
            break;
        case 16:    // publicKey, pfContinueLogon
            Log("OnReceivedTSPublicKey: continuing");
            SetBoolArg(p, 0, VARIANT_TRUE);
            break;
        case 17:    // disconnectReason, attemptCount, pArcContinueStatus
            Log("OnAutoReconnecting: reason=%ld attempt=%ld, stopping it", ArgLong(p, 2), ArgLong(p, 1));
            if (p != NULL && p->cArgs == 3 && (V_VT(&p->rgvarg[0]) & VT_BYREF) &&
                V_I4REF(&p->rgvarg[0]) != NULL) {
                *V_I4REF(&p->rgvarg[0]) = 1;    // autoReconnectContinueStop
            }
            break;
        default:
            Log("%s (%ld)", EventName(id), id);
            break;
        }
        return S_OK;
    }
};

//------------------------------------------------------------------------------
// Minimal ActiveX container: one control filling s_hView, no menus or toolbars

class CFrame : public IOleInPlaceFrame
{
public:
    STDMETHODIMP QueryInterface(REFIID riid, void **ppv)
    {
        if (riid == IID_IUnknown || riid == IID_IOleWindow || riid == IID_IOleInPlaceUIWindow ||
            riid == IID_IOleInPlaceFrame) {
            *ppv = static_cast<IOleInPlaceFrame *>(this);
            return S_OK;
        }
        *ppv = NULL;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() { return 2; }
    STDMETHODIMP_(ULONG) Release() { return 1; }
    STDMETHODIMP GetWindow(HWND *p) { *p = g_hMain; return S_OK; }
    STDMETHODIMP ContextSensitiveHelp(BOOL) { return E_NOTIMPL; }
    STDMETHODIMP GetBorder(LPRECT) { return INPLACE_E_NOTOOLSPACE; }
    STDMETHODIMP RequestBorderSpace(LPCBORDERWIDTHS) { return INPLACE_E_NOTOOLSPACE; }
    STDMETHODIMP SetBorderSpace(LPCBORDERWIDTHS) { return S_OK; }
    STDMETHODIMP SetActiveObject(IOleInPlaceActiveObject *, LPCOLESTR) { return S_OK; }
    STDMETHODIMP InsertMenus(HMENU, LPOLEMENUGROUPWIDTHS) { return E_NOTIMPL; }
    STDMETHODIMP SetMenu(HMENU, HOLEMENU, HWND) { return S_OK; }
    STDMETHODIMP RemoveMenus(HMENU) { return E_NOTIMPL; }
    STDMETHODIMP SetStatusText(LPCOLESTR) { return S_OK; }
    STDMETHODIMP EnableModeless(BOOL) { return S_OK; }
    STDMETHODIMP TranslateAccelerator(LPMSG, WORD) { return S_FALSE; }
};

static CEvents s_events;
static CFrame s_frame;

class CSite : public IOleClientSite, public IOleInPlaceSite
{
public:
    STDMETHODIMP QueryInterface(REFIID riid, void **ppv)
    {
        if (riid == IID_IUnknown || riid == IID_IOleClientSite) {
            *ppv = static_cast<IOleClientSite *>(this);
        } else if (riid == IID_IOleWindow || riid == IID_IOleInPlaceSite) {
            *ppv = static_cast<IOleInPlaceSite *>(this);
        } else {
            *ppv = NULL;
            return E_NOINTERFACE;
        }
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() { return 2; }
    STDMETHODIMP_(ULONG) Release() { return 1; }

    STDMETHODIMP SaveObject() { return E_NOTIMPL; }
    STDMETHODIMP GetMoniker(DWORD, DWORD, IMoniker **pp) { *pp = NULL; return E_NOTIMPL; }
    STDMETHODIMP GetContainer(IOleContainer **pp) { *pp = NULL; return E_NOINTERFACE; }
    STDMETHODIMP ShowObject() { return S_OK; }
    STDMETHODIMP OnShowWindow(BOOL) { return S_OK; }
    STDMETHODIMP RequestNewObjectLayout() { return E_NOTIMPL; }

    STDMETHODIMP GetWindow(HWND *p) { *p = s_hView; return S_OK; }
    STDMETHODIMP ContextSensitiveHelp(BOOL) { return E_NOTIMPL; }
    STDMETHODIMP CanInPlaceActivate() { return S_OK; }
    STDMETHODIMP OnInPlaceActivate() { return S_OK; }
    STDMETHODIMP OnUIActivate() { return S_OK; }
    STDMETHODIMP GetWindowContext(IOleInPlaceFrame **ppFrame, IOleInPlaceUIWindow **ppDoc,
        LPRECT prcPos, LPRECT prcClip, LPOLEINPLACEFRAMEINFO pInfo)
    {
        *ppFrame = &s_frame;
        *ppDoc = NULL;
        GetClientRect(s_hView, prcPos);
        *prcClip = *prcPos;
        pInfo->fMDIApp = FALSE;
        pInfo->hwndFrame = g_hMain;
        pInfo->haccel = NULL;
        pInfo->cAccelEntries = 0;
        return S_OK;
    }
    STDMETHODIMP Scroll(SIZE) { return S_FALSE; }
    STDMETHODIMP OnUIDeactivate(BOOL) { return S_OK; }
    STDMETHODIMP OnInPlaceDeactivate() { return S_OK; }
    STDMETHODIMP DiscardUndoState() { return E_NOTIMPL; }
    STDMETHODIMP DeactivateAndUndo() { return E_NOTIMPL; }
    STDMETHODIMP OnPosRectChange(LPCRECT) { return S_OK; }
};

static CSite s_site;

typedef HRESULT (STDAPICALLTYPE *PFN_GETCLASSOBJECT)(REFCLSID, REFIID, LPVOID *);

// Takes the control straight from mstscax.dll, as cetsc.exe does:
// CoCreateInstance fails with REGDB_E_CLASSNOTREG on the device, although the
// image registers the class. The DLL stays loaded until the process ends.
static HRESULT CreateFromDll(IUnknown **ppControl)
{
    HMODULE hDll;
    PFN_GETCLASSOBJECT pfnGetClassObject;
    IClassFactory *pFactory = NULL;
    HRESULT hr;
    DWORD error;

    hDll = LoadLibraryW(L"mstscax.dll");
    if (hDll == NULL) {
        error = GetLastError();
        Log("ERROR loading mstscax.dll: %lu", error);
        return error != 0 ? HRESULT_FROM_WIN32(error) : E_FAIL;
    }
    pfnGetClassObject = (PFN_GETCLASSOBJECT)GetProcAddressW(hDll, L"DllGetClassObject");
    if (pfnGetClassObject == NULL) {
        Log("ERROR: mstscax.dll has no DllGetClassObject");
        return E_NOINTERFACE;
    }
    hr = pfnGetClassObject(__uuidof(MsRdpClientNotSafeForScripting), IID_IClassFactory,
        (void **)&pFactory);
    if (!LogHr("getting the RDP control's class factory", hr)) return hr;
    hr = pFactory->CreateInstance(NULL, IID_IUnknown, (void **)ppControl);
    pFactory->Release();
    return hr;
}

BOOL RdpCreate(HWND hView)
{
    IPersistStreamInit *pInit = NULL;
    IConnectionPointContainer *pCpc = NULL;
    BSTR version = NULL;
    RECT rc;
    HRESULT hr;

    s_hView = hView;
    hr = CreateFromDll(&s_pControl);
    if (!LogHr("creating the RDP control", hr)) return FALSE;

    hr = s_pControl->QueryInterface(__uuidof(IMsRdpClient), (void **)&s_pClient);
    if (!LogHr("IMsRdpClient", hr)) return FALSE;
    if (SUCCEEDED(s_pClient->get_Version(&version))) Log("RDP control version %ls", version);
    SysFreeString(version);

    hr = s_pControl->QueryInterface(IID_IOleObject, (void **)&s_pOle);
    if (!LogHr("IOleObject", hr)) return FALSE;
    if (!LogHr("SetClientSite", s_pOle->SetClientSite(&s_site))) return FALSE;

    if (SUCCEEDED(s_pControl->QueryInterface(IID_IPersistStreamInit, (void **)&pInit))) {
        LogHr("InitNew", pInit->InitNew());
        pInit->Release();
    }

    hr = s_pControl->QueryInterface(IID_IConnectionPointContainer, (void **)&pCpc);
    if (SUCCEEDED(hr)) {
        hr = pCpc->FindConnectionPoint(__uuidof(IMsTscAxEvents), &s_pPoint);
        pCpc->Release();
    }
    if (SUCCEEDED(hr)) hr = s_pPoint->Advise(&s_events, &s_cookie);
    if (!LogHr("connecting the events", hr)) return FALSE;

    GetClientRect(s_hView, &rc);
    hr = s_pOle->DoVerb(OLEIVERB_INPLACEACTIVATE, NULL, &s_site, 0, s_hView, &rc);
    if (!LogHr("activating the control", hr)) return FALSE;
    if (SUCCEEDED(s_pControl->QueryInterface(IID_IOleInPlaceObject, (void **)&s_pInPlace)))
        s_pInPlace->SetObjectRects(&rc, &rc);
    return TRUE;
}

void RdpDestroy(void)
{
    if (s_pPoint != NULL) {
        if (s_cookie != 0) s_pPoint->Unadvise(s_cookie);
        s_pPoint->Release();
        s_pPoint = NULL;
        s_cookie = 0;
    }
    if (s_pInPlace != NULL) {
        s_pInPlace->InPlaceDeactivate();
        s_pInPlace->Release();
        s_pInPlace = NULL;
    }
    if (s_pOle != NULL) {
        s_pOle->Close(OLECLOSE_NOSAVE);
        s_pOle->SetClientSite(NULL);
        s_pOle->Release();
        s_pOle = NULL;
    }
    if (s_pKeys != NULL) {
        s_pKeys->Release();
        s_pKeys = NULL;
    }
    if (s_pClient != NULL) {
        s_pClient->Release();
        s_pClient = NULL;
    }
    if (s_pControl != NULL) {
        s_pControl->Release();
        s_pControl = NULL;
    }
}

//------------------------------------------------------------------------------
// Connection

static BOOL PutString(const char *what, HRESULT (STDMETHODCALLTYPE IMsTscAx::*pfn)(BSTR),
    const WCHAR *value)
{
    BSTR b = SysAllocString(value);
    HRESULT hr = (b != NULL) ? (s_pClient->*pfn)(b) : E_OUTOFMEMORY;

    SysFreeString(b);
    return LogHr(what, hr);
}

BOOL RdpConnect(void)
{
    IMsTscAdvancedSettings *pBase = NULL;
    IMsRdpClientAdvancedSettings7 *pAdv = NULL;
    IMsRdpClientNonScriptable3 *pNs = NULL;
    WCHAR channels[128];
    BSTR b;
    HRESULT hr;
    int i, n;

    SessionStart();
    channels[0] = 0;
    for (i = 0; i < CHANNEL_COUNT; i++) {
        if (i != 0) wcscat(channels, L",");
        n = (int)wcslen(channels);
        MultiByteToWideChar(CP_ACP, 0, SESSION_CHANNEL_NAMES[i], -1, channels + n, 128 - n);
    }

    if (!PutString("Server", &IMsTscAx::put_Server, g_settings.host)) return FALSE;
    if (!PutString("UserName", &IMsTscAx::put_UserName, g_settings.user)) return FALSE;
    if (g_settings.domain[0] != 0 && !PutString("Domain", &IMsTscAx::put_Domain, g_settings.domain)) return FALSE;
    LogHr("DesktopWidth", s_pClient->put_DesktopWidth(g_settings.width));
    LogHr("DesktopHeight", s_pClient->put_DesktopHeight(g_settings.height));
    LogHr("ColorDepth", s_pClient->put_ColorDepth(16));

    hr = s_pClient->get_AdvancedSettings(&pBase);
    if (SUCCEEDED(hr)) {
        hr = pBase->QueryInterface(__uuidof(IMsRdpClientAdvancedSettings7), (void **)&pAdv);
        pBase->Release();
    }
    if (!LogHr("IMsRdpClientAdvancedSettings7", hr)) return FALSE;
    hr = pAdv->put_RDPPort(g_settings.port);
    LogHr("EnableAutoReconnect", pAdv->put_EnableAutoReconnect(VARIANT_FALSE));
    if (g_settings.compress >= 0) LogHr("Compress", pAdv->put_Compress(g_settings.compress));
    {
        LONG compress = -1;
        pAdv->get_Compress(&compress);
        Log("RDP compression: %ld", compress);
    }
    LogHr("AuthenticationLevel", pAdv->put_AuthenticationLevel(0));
    LogHr("AudioRedirectionMode", pAdv->put_AudioRedirectionMode(2));      // no sound
    LogHr("RedirectClipboard", pAdv->put_RedirectClipboard(VARIANT_FALSE));
    LogHr("RedirectDrives", pAdv->put_RedirectDrives(VARIANT_FALSE));
    pAdv->Release();
    if (!LogHr("RDPPort", hr)) return FALSE;

    hr = s_pControl->QueryInterface(__uuidof(IMsRdpClientNonScriptable3), (void **)&pNs);
    if (!LogHr("IMsRdpClientNonScriptable3", hr)) return FALSE;
    // CE's control rejects put_NegotiateSecurityLayer(VARIANT_FALSE) with
    // E_INVALIDARG; the session connects without it
    LogHr("EnableCredSspSupport", pNs->put_EnableCredSspSupport(VARIANT_FALSE));
    LogHr("PromptForCredentials", pNs->put_PromptForCredentials(VARIANT_FALSE));
    LogHr("WarnAboutSendingCredentials", pNs->put_WarnAboutSendingCredentials(VARIANT_FALSE));
    LogHr("IMsRdpClientNonScriptable", s_pControl->QueryInterface(__uuidof(IMsRdpClientNonScriptable), (void **)&s_pKeys));
    b = SysAllocString(g_settings.password);
    hr = (b != NULL) ? pNs->put_ClearTextPassword(b) : E_OUTOFMEMORY;
    if (b != NULL) memset(b, 0, SysStringByteLen(b));
    SysFreeString(b);
    memset(g_settings.password, 0, sizeof(g_settings.password));
    pNs->Release();
    if (!LogHr("ClearTextPassword", hr)) return FALSE;

    b = SysAllocString(channels);
    hr = (b != NULL) ? s_pClient->CreateVirtualChannels(b) : E_OUTOFMEMORY;
    SysFreeString(b);
    if (!LogHr("CreateVirtualChannels", hr)) return FALSE;
    Log("channels registered: %ls", channels);

    s_reason = 0;
    s_fLoggedOn = FALSE;
    s_fActive = TRUE;
    if (!LogHr("Connect", s_pClient->Connect())) {
        s_fActive = FALSE;
        return FALSE;
    }
    return TRUE;
}


void RdpDisconnect(void) { if (s_pClient != NULL) s_pClient->Disconnect(); }
BOOL RdpLoggedOn(void) { return s_fLoggedOn; }
LONG RdpEndReason(void) { return s_reason; }
BOOL RdpActive(void) { return s_fActive && s_pClient != NULL; }

void RdpLayout(void)
{
    RECT rc;

    if (s_pInPlace == NULL) return;
    GetClientRect(s_hView, &rc);
    s_pInPlace->SetObjectRects(&rc, &rc);
}

HRESULT RdpSend(const char *name, const std::string &text)
{
    WCHAR wide[16];
    BSTR channel, data;
    HRESULT hr = E_OUTOFMEMORY;

    if (s_pClient == NULL) return E_ABORT;
    MultiByteToWideChar(CP_ACP, 0, name, -1, wide, 16);
    channel = SysAllocString(wide);
    data = SysAllocStringByteLen(text.data(), (UINT)text.size());
    if (channel != NULL && data != NULL) hr = s_pClient->SendOnVirtualChannel(channel, data);
    SysFreeString(channel);
    SysFreeString(data);
    return hr;
}

// CE's SendKeys takes plain scan codes, + 0x100 for extended keys; its documentation
// says the lParam of WM_KEYDOWN, but with that the PC gets the repeat count as the
// scan code.
HRESULT RdpSendKeys(int count, VARIANT_BOOL *up, LONG *codes)
{
    return s_pKeys != NULL ? s_pKeys->SendKeys(count, up, codes) : E_NOINTERFACE;
}
