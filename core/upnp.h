/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// upnp.h - the parts of UPnP 1.0 that an extender needs: HTTP and SOAP
// messages, XML text, discovery (SSDP) and the description documents
//
#ifndef PIMCX_UPNP_H
#define PIMCX_UPNP_H

#include <stddef.h>
#include <string>
#include <utility>
#include <vector>

#define UPNP_ERROR_INVALID_ACTION   401
#define UPNP_ERROR_INVALID_ARGS     402
#define UPNP_ERROR_ACTION_FAILED    501

struct HttpRequest {
    std::string method, path, soapAction, body;
};

enum HttpParse { HTTP_INCOMPLETE, HTTP_COMPLETE, HTTP_BAD };

// Reads one request from what has been received so far
HttpParse HttpParseRequest(const std::string &data, HttpRequest *request);
std::string HttpResponse(int status, const std::string &body);

// Value of a header ("name: value" lines, name in any case), or ""
std::string HeaderValue(const std::string &message, const char *name);

std::string XmlEscape(const std::string &text);
// Text of the first element with this local name. Fails if it is missing or
// contains other elements.
bool XmlElement(const std::string &xml, const char *name, std::string *text);

typedef std::vector<std::pair<std::string, std::string> > SoapArgs;
// Splits a SOAPAction header into service type and action
bool SoapParseAction(const std::string &header, std::string *service, std::string *action);
std::string SoapResponse(const std::string &service, const std::string &action, const SoapArgs &out);
std::string SoapFault(int code, const char *description);

struct UpnpIdentity {
    std::string rootUuid;           // "uuid:...", the outer device
    std::string deviceUuid;         // "uuid:...", the extender; as in its certificate
    std::string friendlyName;
};

extern const char UPNP_TRUST_SERVICE[];         // [MS-DTAG]
extern const char UPNP_EXPERIENCE_SERVICE[];    // [MS-RXAD]

#define UPNP_PATH_DEVICE        "/device.xml"
#define UPNP_PATH_TRUST         "/trust"        // + .xml, .control
#define UPNP_PATH_EXPERIENCE    "/experience"
#define UPNP_PATH_NULL          "/null"

std::string UpnpDeviceDescription(const UpnpIdentity &id);
// Service description for one of the .xml paths above, or ""
std::string UpnpServiceDescription(const std::string &path);

// Discovery. location is the address of the device description.
std::vector<std::string> SsdpNotifications(const UpnpIdentity &id, const std::string &location,
    bool alive);
// Replies to a received datagram; empty if it is not a search for us
std::vector<std::string> SsdpReplies(const UpnpIdentity &id, const std::string &location,
    const std::string &datagram);

#endif
