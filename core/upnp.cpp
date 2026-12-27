/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// upnp.cpp - UPnP messages and descriptions, see upnp.h
//
#define _CRT_SECURE_NO_DEPRECATE 1
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "upnp.h"

using std::string;
using std::vector;

#define MAX_HEADER      8192
#define MAX_BODY        65536
#define SERVER_NAME     "WindowsCE/7.0 UPnP/1.0 PiMCX/1.0"

const char UPNP_TRUST_SERVICE[] = "urn:schemas-microsoft-com:service:mstrustagreement:1";
const char UPNP_EXPERIENCE_SERVICE[] = "urn:schemas-microsoft-com:service:msremotedexperience:1";

static string Decimal(unsigned long v)
{
    char text[16];

    sprintf(text, "%lu", v);
    return text;
}

static char Lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static bool SameText(const string &a, const string &b)
{
    size_t i;

    if (a.size() != b.size()) return false;
    for (i = 0; i < a.size(); i++) if (Lower(a[i]) != Lower(b[i])) return false;
    return true;
}

static string Trim(const string &s)
{
    size_t first = s.find_first_not_of(" \t\r\n"), last = s.find_last_not_of(" \t\r\n");

    return first == string::npos ? string() : s.substr(first, last - first + 1);
}

//------------------------------------------------------------------------------
// HTTP

string HeaderValue(const string &message, const char *name)
{
    size_t pos = message.find("\r\n"), end, colon;

    while (pos != string::npos) {
        pos += 2;
        end = message.find("\r\n", pos);
        if (end == pos) break;                  // end of the headers
        string line = message.substr(pos, end == string::npos ? string::npos : end - pos);
        colon = line.find(':');
        if (colon != string::npos && SameText(Trim(line.substr(0, colon)), name))
            return Trim(line.substr(colon + 1));
        pos = end;
    }
    return string();
}

HttpParse HttpParseRequest(const string &data, HttpRequest *request)
{
    size_t head = data.find("\r\n\r\n"), a, b, line;
    unsigned long length = 0;
    string header, text;

    if (head == string::npos) return data.size() > MAX_HEADER ? HTTP_BAD : HTTP_INCOMPLETE;
    if (head > MAX_HEADER) return HTTP_BAD;
    header = data.substr(0, head + 4);

    line = header.find("\r\n");
    a = header.find(' ');
    b = (a == string::npos) ? a : header.find(' ', a + 1);
    if (b == string::npos || b > line || header.compare(b + 1, 5, "HTTP/") != 0) return HTTP_BAD;
    request->method = header.substr(0, a);
    request->path = header.substr(a + 1, b - a - 1);
    request->soapAction = HeaderValue(header, "SOAPAction");

    if (!HeaderValue(header, "Transfer-Encoding").empty()) return HTTP_BAD;     // not needed so far
    text = HeaderValue(header, "Content-Length");
    if (!text.empty()) {
        if (text.size() > 6 || text.find_first_not_of("0123456789") != string::npos) return HTTP_BAD;
        length = strtoul(text.c_str(), NULL, 10);
        if (length > MAX_BODY) return HTTP_BAD;
    }
    if (data.size() - (head + 4) < length) return HTTP_INCOMPLETE;
    request->body = data.substr(head + 4, length);
    return HTTP_COMPLETE;
}

string HttpResponse(int status, const string &body)
{
    const char *reason = status == 200 ? "OK" : status == 400 ? "Bad Request" :
        status == 404 ? "Not Found" : status == 405 ? "Method Not Allowed" : "Internal Server Error";

    return "HTTP/1.1 " + Decimal(status) + " " + reason + "\r\n"
        "Content-Type: text/xml; charset=\"utf-8\"\r\n"
        "Content-Length: " + Decimal((unsigned long)body.size()) + "\r\n"
        "Connection: close\r\nEXT:\r\nServer: " SERVER_NAME "\r\n\r\n" + body;
}

//------------------------------------------------------------------------------
// XML

string XmlEscape(const string &text)
{
    string out;
    size_t i;

    for (i = 0; i < text.size(); i++) {
        switch (text[i]) {
        case '&':  out += "&amp;";  break;
        case '<':  out += "&lt;";   break;
        case '>':  out += "&gt;";   break;
        case '"':  out += "&quot;"; break;
        case '\'': out += "&apos;"; break;
        default:   out += text[i];  break;
        }
    }
    return out;
}

static void AppendUtf8(string *out, unsigned long c)
{
    if (c < 0x80) {
        *out += (char)c;
    } else if (c < 0x800) {
        *out += (char)(0xC0 | (c >> 6));
        *out += (char)(0x80 | (c & 63));
    } else if (c < 0x10000) {
        *out += (char)(0xE0 | (c >> 12));
        *out += (char)(0x80 | ((c >> 6) & 63));
        *out += (char)(0x80 | (c & 63));
    } else {
        *out += (char)(0xF0 | (c >> 18));
        *out += (char)(0x80 | ((c >> 12) & 63));
        *out += (char)(0x80 | ((c >> 6) & 63));
        *out += (char)(0x80 | (c & 63));
    }
}

static bool Unescape(const string &in, string *out)
{
    size_t i, end;
    unsigned long c;
    char *stop;

    out->erase();
    for (i = 0; i < in.size(); i++) {
        if (in[i] != '&') {
            *out += in[i];
            continue;
        }
        end = in.find(';', i);
        if (end == string::npos || end - i > 10) return false;
        string name = in.substr(i + 1, end - i - 1);
        if (name == "amp") *out += '&';
        else if (name == "lt") *out += '<';
        else if (name == "gt") *out += '>';
        else if (name == "quot") *out += '"';
        else if (name == "apos") *out += '\'';
        else if (name.size() > 1 && name[0] == '#') {
            bool hex = name[1] == 'x';
            const char *digits = name.c_str() + (hex ? 2 : 1);
            c = strtoul(digits, &stop, hex ? 16 : 10);
            if (*digits == 0 || *stop != 0 || c == 0 || c > 0x10FFFF) return false;
            AppendUtf8(out, c);
        } else {
            return false;
        }
        i = end;
    }
    return true;
}

bool XmlElement(const string &xml, const char *name, string *text)
{
    size_t pos = 0, end, stop, colon, close;

    while ((pos = xml.find('<', pos)) != string::npos) {
        end = xml.find('>', ++pos);
        if (end == string::npos) return false;
        stop = xml.find_first_of(" \t\r\n/>", pos);
        string tag = xml.substr(pos, stop - pos);
        colon = tag.find(':');
        if ((colon == string::npos ? tag : tag.substr(colon + 1)) != name || tag.empty()) {
            pos = end;
            continue;
        }
        if (xml[end - 1] == '/') {
            text->erase();
            return true;
        }
        close = xml.find('<', end);
        if (close == string::npos || xml.compare(close, tag.size() + 2, "</" + tag) != 0) return false;
        return Unescape(xml.substr(end + 1, close - end - 1), text);
    }
    return false;
}

//------------------------------------------------------------------------------
// SOAP

#define SOAP_START "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n" \
    "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" " \
    "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body>"
#define SOAP_END "</s:Body></s:Envelope>"

bool SoapParseAction(const string &header, string *service, string *action)
{
    size_t size = header.size(), hash;

    if (size < 2 || header[0] != '"' || header[size - 1] != '"') return false;
    hash = header.find('#');
    if (hash == string::npos) return false;
    *service = header.substr(1, hash - 1);
    *action = header.substr(hash + 1, size - hash - 2);
    return true;
}

string SoapResponse(const string &service, const string &action, const SoapArgs &out)
{
    string body = SOAP_START "<u:" + action + "Response xmlns:u=\"" + service + "\">";
    size_t i;

    for (i = 0; i < out.size(); i++)
        body += "<" + out[i].first + ">" + XmlEscape(out[i].second) + "</" + out[i].first + ">";
    return HttpResponse(200, body + "</u:" + action + "Response>" SOAP_END);
}

string SoapFault(int code, const char *description)
{
    return HttpResponse(500, SOAP_START "<s:Fault><faultcode>s:Client</faultcode>"
        "<faultstring>UPnPError</faultstring><detail>"
        "<UPnPError xmlns=\"urn:schemas-upnp-org:control-1-0\"><errorCode>" + Decimal(code) +
        "</errorCode><errorDescription>" + description +
        "</errorDescription></UPnPError></detail></s:Fault>" SOAP_END);
}

//------------------------------------------------------------------------------
// Descriptions ([MS-DTAG] 7 and 8, [MS-RXAD] 7 and 8)

#define DEVICE_ROOT     "urn:schemas-microsoft-com:device:MediaCenterExtenderMFD:1"
#define DEVICE_EXTENDER "urn:schemas-microsoft-com:device:MediaCenterExtender:1"
#define SERVICE_NULL    "urn:schemas-microsoft-com:service:NULL:1"
#define XML_START       "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n"
#define SPEC_VERSION    "<specVersion><major>1</major><minor>0</minor></specVersion>"

static string ServiceEntry(const char *type, const char *id, const char *path)
{
    return string("<service><serviceType>") + type + "</serviceType><serviceId>" + id +
        "</serviceId><SCPDURL>" + path + ".xml</SCPDURL><controlURL>" + path +
        ".control</controlURL><eventSubURL>" + path + ".event</eventSubURL></service>";
}

static string DeviceInfo(const char *type, const string &name, const string &uuid)
{
    return string("<deviceType>") + type + "</deviceType><friendlyName>" + XmlEscape(name) +
        "</friendlyName><manufacturer>PiMCX</manufacturer>"
        "<modelDescription>PiMCX Media Center Extender</modelDescription>"
        "<modelName>PiMCX</modelName><UDN>" + XmlEscape(uuid) + "</UDN>";
}

string UpnpDeviceDescription(const UpnpIdentity &id)
{
    return XML_START "<root xmlns=\"urn:schemas-upnp-org:device-1-0\" "
        "xmlns:pnpx=\"http://schemas.microsoft.com/windows/pnpx/2005/11\" "
        "xmlns:mcx=\"http://schemas.microsoft.com/windows/mcx/2007/06\">" SPEC_VERSION
        "<device><pnpx:X_deviceCategory>MediaDevices</pnpx:X_deviceCategory>" +
        DeviceInfo(DEVICE_ROOT, id.friendlyName, id.rootUuid) + "<serviceList>" +
        ServiceEntry(SERVICE_NULL, "urn:microsoft-com:serviceId:NULL", UPNP_PATH_NULL) +
        "</serviceList><deviceList><device>"
        "<pnpx:X_compatibleId>MICROSOFT_MCX_0001</pnpx:X_compatibleId>"
        "<pnpx:X_deviceCategory>MediaDevices</pnpx:X_deviceCategory>"
        "<mcx:pakVersion>dv2.0.0</mcx:pakVersion>"
        "<mcx:supportedHostVersions>pc2.0.0</mcx:supportedHostVersions>" +
        DeviceInfo(DEVICE_EXTENDER, id.friendlyName, id.deviceUuid) + "<serviceList>" +
        ServiceEntry(UPNP_EXPERIENCE_SERVICE, "urn:schemas-microsoft-com:serviceId:MSRX", UPNP_PATH_EXPERIENCE) +
        ServiceEntry(UPNP_TRUST_SERVICE, "urn:microsoft-com:serviceId:MSTA", UPNP_PATH_TRUST) +
        "</serviceList></device></deviceList></device></root>";
}

// Actions: "Name" then "argument direction type" ... ; types without the
// common prefix A_ARG_TYPE_
static const char * const s_trust[] = {
    "Exchange", "HostID in EndpointID", "HostCertificate in Certificate",
        "IterationsRequired in Rounds", "HostConfirmAuthenticator in Authenticator",
        "DeviceID out EndpointID", "DeviceCertificate out Certificate",
        "DeviceConfirmAuthenticator out Authenticator", NULL,
    "Commit", "HostID in EndpointID", "Iteration in Iteration",
        "HostValidateAuthenticator in Authenticator", "DeviceValidateAuthenticator out Authenticator", NULL,
    "Validate", "HostID in EndpointID", "Iteration in Iteration", "HostValidateNonce in Nonce",
        "DeviceValidateNonce out Nonce", NULL,
    "Confirm", "HostID in EndpointID", "IterationsRequired in Rounds", "HostConfirmNonce in Nonce",
        "DeviceConfirmNonce out Nonce", NULL,
    NULL
};
static const char * const s_experience[] = {
    "AcquireNonce", "HostId in EndpointID", "Nonce out Nonce",
        "SupportedSignatureAlgorithms out SignAlgorithmList", "AttachCertificate out Bool", NULL,
    "Advertise", "Nonce in Nonce", "HostId in EndpointID", "ApplicationId in EndpointID",
        "ApplicationVersion in Version", "ApplicationData in AnyString", "HostFriendlyName in Name",
        "ExperienceFriendlyName in Name", "ExperienceIconUri in Uri", "ExperienceEndpointUri in Uri",
        "ExperienceEndpointData in AnyString", "SignatureAlgorithm in SignAlgorithm",
        "Signature in Signature", "HostCertificate in Certificate", NULL,
    "Inhibit", "Nonce in Nonce", "HostId in EndpointID", "ApplicationId in EndpointID",
        "ApplicationVersion in Version", "ApplicationData in AnyString", "ReasonCode in ReasonCode",
        "ReasonMessage in AnyString", "SignatureAlgorithm in SignAlgorithm",
        "Signature in Signature", "HostCertificate in Certificate", NULL,
    NULL
};

static string Variable(const string &name, const char *type, const char *low, const char *high)
{
    string s = "<stateVariable sendEvents=\"no\"><name>" + name + "</name><dataType>" + type + "</dataType>";

    if (low != NULL)
        s += string("<allowedValueRange><minimum>") + low + "</minimum><maximum>" + high +
            "</maximum></allowedValueRange>";
    return s + "</stateVariable>";
}

static string Scpd(const char * const *p, bool trust)
{
    string xml = XML_START "<scpd xmlns=\"urn:schemas-upnp-org:service-1-0\">" SPEC_VERSION "<actionList>";
    string table, seen = " ";

    if (trust) table = Variable("TrustState", "ui1", "0", "4");
    while (*p != NULL) {
        xml += string("<action><name>") + *p++ + "</name><argumentList>";
        for (; *p != NULL; p++) {
            string arg = *p, type;
            size_t a = arg.find(' '), b = arg.rfind(' ');
            type = arg.substr(b + 1);
            xml += "<argument><name>" + arg.substr(0, a) + "</name><direction>" +
                arg.substr(a + 1, b - a - 1) + "</direction><relatedStateVariable>A_ARG_TYPE_" + type +
                "</relatedStateVariable></argument>";
            if (seen.find(" " + type + " ") != string::npos) continue;
            seen += type + " ";
            string name = "A_ARG_TYPE_" + type;
            if (type == "Rounds") table += Variable(name, "ui1", "2", "20");
            else if (type == "Iteration") table += Variable(name, "ui1", "1", "20");
            else if (type == "Bool") table += Variable(name, "boolean", NULL, NULL);
            else if (type == "ReasonCode" || (type == "Nonce" && !trust)) table += Variable(name, "ui4", NULL, NULL);
            else table += Variable(name, "string", NULL, NULL);
        }
        p++;
        xml += "</argumentList></action>";
    }
    return xml + "</actionList><serviceStateTable>" + table + "</serviceStateTable></scpd>";
}

string UpnpServiceDescription(const string &path)
{
    if (path == UPNP_PATH_TRUST ".xml") return Scpd(s_trust, true);
    if (path == UPNP_PATH_EXPERIENCE ".xml") return Scpd(s_experience, false);
    if (path == UPNP_PATH_NULL ".xml")
        return XML_START "<scpd xmlns=\"urn:schemas-upnp-org:service-1-0\">" SPEC_VERSION
            "<serviceStateTable>" + Variable("NULL", "string", NULL, NULL) + "</serviceStateTable></scpd>";
    return string();
}

//------------------------------------------------------------------------------
// SSDP

struct SsdpTarget {
    string type, usn;
};

static void AddTarget(vector<SsdpTarget> *list, const string &type, const string &uuid)
{
    SsdpTarget t;

    t.type = type;
    t.usn = (type == uuid) ? uuid : uuid + "::" + type;
    list->push_back(t);
}

static vector<SsdpTarget> Targets(const UpnpIdentity &id)
{
    vector<SsdpTarget> list;

    AddTarget(&list, "upnp:rootdevice", id.rootUuid);
    AddTarget(&list, id.rootUuid, id.rootUuid);
    AddTarget(&list, DEVICE_ROOT, id.rootUuid);
    AddTarget(&list, SERVICE_NULL, id.rootUuid);
    AddTarget(&list, id.deviceUuid, id.deviceUuid);
    AddTarget(&list, DEVICE_EXTENDER, id.deviceUuid);
    AddTarget(&list, UPNP_EXPERIENCE_SERVICE, id.deviceUuid);
    AddTarget(&list, UPNP_TRUST_SERVICE, id.deviceUuid);
    return list;
}

vector<string> SsdpNotifications(const UpnpIdentity &id, const string &location, bool alive)
{
    vector<SsdpTarget> targets = Targets(id);
    vector<string> out;
    size_t i;

    for (i = 0; i < targets.size(); i++) {
        string s = "NOTIFY * HTTP/1.1\r\nHost: 239.255.255.250:1900\r\nNT: " + targets[i].type +
            "\r\nNTS: " + (alive ? "ssdp:alive" : "ssdp:byebye") + "\r\nUSN: " + targets[i].usn + "\r\n";
        if (alive)
            s += "Location: " + location + "\r\nCache-Control: max-age=1800\r\nServer: " SERVER_NAME "\r\n";
        out.push_back(s + "\r\n");
    }
    return out;
}

vector<string> SsdpReplies(const UpnpIdentity &id, const string &location, const string &datagram)
{
    vector<SsdpTarget> targets = Targets(id);
    vector<string> out;
    string wanted;
    size_t i;

    if (datagram.compare(0, 9, "M-SEARCH ") != 0) return out;
    if (HeaderValue(datagram, "MAN") != "\"ssdp:discover\"") return out;
    wanted = HeaderValue(datagram, "ST");
    for (i = 0; i < targets.size(); i++) {
        if (wanted != "ssdp:all" && !SameText(wanted, targets[i].type)) continue;
        out.push_back("HTTP/1.1 200 OK\r\nCache-Control: max-age=1800\r\nEXT:\r\nLocation: " + location +
            "\r\nServer: " SERVER_NAME "\r\nST: " + targets[i].type + "\r\nUSN: " + targets[i].usn +
            "\r\nContent-Length: 0\r\n\r\n");
    }
    return out;
}
