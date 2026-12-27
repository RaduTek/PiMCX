/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// netdevice.cpp - IP Helper and the registry, see netdevice.h. The values under
// Comm\\<adapter>\\Parms\\TcpIp are those of CE's own dialog (netui).
//
#define _CRT_SECURE_NO_DEPRECATE 1
#include <winsock2.h>
#include "netdevice.h"
#include <iphlpapi.h>
#include <ipifcons.h>
#include <winioctl.h>
#include <ntddndis.h>

using std::string;

#define DEFAULT_ADAPTER L"SMSC95XX1"        // CEonPi's, while there is no cable

CeNetwork::CeNetwork(HWND window, UINT message) : m_index(0), m_rebind(NULL), m_window(window), m_message(message)
{
    wcscpy(m_name, DEFAULT_ADAPTER);
}

CeNetwork::~CeNetwork()
{
    if (m_rebind == NULL) return;
    WaitForSingleObject(m_rebind, INFINITE);
    CloseHandle(m_rebind);
}

static string Known(const char *address)
{
    return strcmp(address, "0.0.0.0") == 0 ? string() : string(address);
}

// The first Ethernet adapter
bool CeNetwork::Adapter(string *address, string *mask, string *gateway)
{
    ULONG size = 0;
    IP_ADAPTER_INFO *all, *a;

    m_index = 0;
    if (GetAdaptersInfo(NULL, &size) != ERROR_BUFFER_OVERFLOW || size == 0) return false;
    all = (IP_ADAPTER_INFO *)malloc(size);
    if (all == NULL) return false;
    if (GetAdaptersInfo(all, &size) == NO_ERROR) {
        for (a = all; a != NULL && a->Type != MIB_IF_TYPE_ETHERNET; a = a->Next) {}
        if (a != NULL) {
            m_index = a->Index;
            MultiByteToWideChar(CP_ACP, 0, a->AdapterName, -1, m_name, sizeof(m_name) / sizeof(m_name[0]));
            m_name[sizeof(m_name) / sizeof(m_name[0]) - 1] = 0;
            *address = Known(a->IpAddressList.IpAddress.String);
            *mask = Known(a->IpAddressList.IpMask.String);
            *gateway = Known(a->GatewayList.IpAddress.String);
        }
    }
    free(all);
    return m_index != 0;
}

bool CeNetwork::WiredConnected()
{
    MIB_IFROW row;
    string address, mask, gateway;

    if (!Adapter(&address, &mask, &gateway)) return false;
    memset(&row, 0, sizeof(row));
    row.dwIndex = m_index;
    if (GetIfEntry(&row) != NO_ERROR) return !address.empty();
    return row.dwOperStatus == MIB_IF_OPER_STATUS_OPERATIONAL || row.dwOperStatus == MIB_IF_OPER_STATUS_CONNECTED;
}

static HKEY OpenTcpIp(const WCHAR *adapter)
{
    WCHAR path[128];
    HKEY key = NULL;

    _snwprintf(path, 127, L"Comm\\%s\\Parms\\TcpIp", adapter);
    path[127] = 0;
    return RegOpenKeyEx(HKEY_LOCAL_MACHINE, path, 0, 0, &key) == ERROR_SUCCESS ? key : NULL;
}

// Up to two addresses; REG_SZ or REG_MULTI_SZ
static void Read(HKEY key, const WCHAR *name, string *first, string *second)
{
    WCHAR text[64];
    char narrow[64];
    DWORD size = sizeof(text) - 2 * sizeof(WCHAR), type;
    const WCHAR *next;

    memset(text, 0, sizeof(text));
    if (RegQueryValueEx(key, name, NULL, &type, (BYTE *)text, &size) != ERROR_SUCCESS || (type != REG_SZ && type != REG_MULTI_SZ)) return;
    WideCharToMultiByte(CP_ACP, 0, text, -1, narrow, sizeof(narrow), NULL, NULL);
    *first = Known(narrow);
    next = text + wcslen(text) + 1;
    if (second == NULL || type != REG_MULTI_SZ) return;
    WideCharToMultiByte(CP_ACP, 0, next, -1, narrow, sizeof(narrow), NULL, NULL);
    *second = Known(narrow);
}

static LONG Write(HKEY key, const WCHAR *name, const string &first, const string &second)
{
    WCHAR text[64];
    int length;

    memset(text, 0, sizeof(text));
    if (first.empty()) return RegSetValueEx(key, name, 0, REG_MULTI_SZ, (const BYTE *)text, 2 * sizeof(WCHAR));
    length = MultiByteToWideChar(CP_ACP, 0, first.c_str(), -1, text, 30);
    if (!second.empty()) length += MultiByteToWideChar(CP_ACP, 0, second.c_str(), -1, text + length, 30);
    return RegSetValueEx(key, name, 0, REG_MULTI_SZ, (const BYTE *)text, (length + 1) * sizeof(WCHAR));
}

static void DnsServers(string *first, string *second)
{
    ULONG size = 0;
    FIXED_INFO *info;

    if (GetNetworkParams(NULL, &size) != ERROR_BUFFER_OVERFLOW || size == 0) return;
    info = (FIXED_INFO *)malloc(size);
    if (info == NULL) return;
    if (GetNetworkParams(info, &size) == NO_ERROR) {
        *first = Known(info->DnsServerList.IpAddress.String);
        if (info->DnsServerList.Next != NULL) *second = Known(info->DnsServerList.Next->IpAddress.String);
    }
    free(info);
}

IpSettings CeNetwork::Ip(bool)
{
    IpSettings s;
    DWORD dhcp = 1, size = sizeof(dhcp);
    bool found = Adapter(&s.address, &s.mask, &s.gateway);
    HKEY key = OpenTcpIp(m_name);

    if (key != NULL && RegQueryValueEx(key, L"EnableDHCP", NULL, NULL, (BYTE *)&dhcp, &size) != ERROR_SUCCESS) dhcp = 1;
    s.automatic = dhcp != 0;
    if (!s.automatic) {
        Read(key, L"IpAddress", &s.address, NULL);
        Read(key, L"Subnetmask", &s.mask, NULL);
        Read(key, L"DefaultGateway", &s.gateway, NULL);
        Read(key, L"DNS", &s.dns1, &s.dns2);
    }
    else if (found) DnsServers(&s.dns1, &s.dns2);
    if (key != NULL) RegCloseKey(key);
    return s;
}

DWORD WINAPI CeNetwork::RebindThread(LPVOID param)
{
    CeNetwork *self = (CeNetwork *)param;
    WCHAR names[66];
    DWORD done, error = 0;
    HANDLE ndis = CreateFile(DD_NDIS_DEVICE_NAME, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);

    memset(names, 0, sizeof(names));
    wcscpy(names, self->m_name);
    if (ndis == INVALID_HANDLE_VALUE) error = GetLastError();
    else if (!DeviceIoControl(ndis, IOCTL_NDIS_REBIND_ADAPTER, names, (DWORD)(wcslen(names) + 2) * sizeof(WCHAR), NULL, 0, &done, NULL))
        error = GetLastError();
    if (ndis != INVALID_HANDLE_VALUE) CloseHandle(ndis);
    PostMessage(self->m_window, self->m_message, error, 0);
    return 0;
}

void CeNetwork::SetIp(bool, const IpSettings &s)
{
    DWORD dhcp = s.automatic ? 1 : 0;
    string none;
    HKEY key;

    if (m_rebind != NULL) {
        WaitForSingleObject(m_rebind, INFINITE);
        CloseHandle(m_rebind);
        m_rebind = NULL;
    }
    key = OpenTcpIp(m_name);
    if (key == NULL) {
        PostMessage(m_window, m_message, ERROR_FILE_NOT_FOUND, 0);
        return;
    }
    RegSetValueEx(key, L"EnableDHCP", 0, REG_DWORD, (const BYTE *)&dhcp, sizeof(dhcp));
    Write(key, L"IpAddress", s.automatic ? string("0.0.0.0") : s.address, none);
    Write(key, L"Subnetmask", s.automatic ? string("0.0.0.0") : s.mask, none);
    Write(key, L"DefaultGateway", s.automatic || s.gateway.empty() ? string("0.0.0.0") : s.gateway, none);
    // With DHCP these would replace the servers that it gives
    Write(key, L"DNS", s.automatic ? none : s.dns1.empty() ? s.dns2 : s.dns1, s.automatic || s.dns1.empty() ? none : s.dns2);
    RegFlushKey(key);
    RegCloseKey(key);
    m_rebind = CreateThread(NULL, 0, RebindThread, this, 0, NULL);
}
