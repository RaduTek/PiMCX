/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// yuvrender.cpp - see yuvrender.h. Uses CE's DirectShow base classes, see feedsource.cpp.
//
#define _CRT_SECURE_NO_DEPRECATE 1
#include "yuvrender.h"
#ifndef min
#define min(a, b)       ((a) < (b) ? (a) : (b))
#endif
#ifndef max
#define max(a, b)       ((a) > (b) ? (a) : (b))
#endif
#include <streams.h>
#include <stdio.h>
#include "../../bsp/include/vc4ovl.h"

using std::string;

#define BUFFERS         3                   // one is shown, one may still be read, one is free

static const GUID CLSID_PiMcxYuv = { 0x6d0b3a52, 0x1f0e, 0x4c57, { 0x9a, 0x3d, 0x52, 0x8e, 0x71, 0xc4, 0x06, 0xb9 } };

class YuvFilter : public CBaseVideoRenderer
{
public:
    YuvFilter(HRESULT *hr)
        : CBaseVideoRenderer(CLSID_PiMcxYuv, NAME("PiMCX YUV"), NULL, hr), m_dc(NULL), m_width(0), m_height(0),
          m_stride(0), m_lines(0), m_next(0), m_shown(0), m_created(false)
    {
        InitializeCriticalSection(&m_ovl);
        memset(&m_info, 0, sizeof(m_info));
    }
    ~YuvFilter()
    {
        VC4OVL_REQUEST req;

        memset(&req, 0, sizeof(req));
        if (m_created) Command(VC4OVL_CMD_DESTROY, &req);
        if (m_dc != NULL) ReleaseDC(NULL, m_dc);
        DeleteCriticalSection(&m_ovl);
    }

    HRESULT CheckMediaType(const CMediaType *type)
    {
        long width, height, stride, lines;

        if (!Read(type, &width, &height, &stride, &lines)) return VFW_E_TYPE_NOT_ACCEPTED;
        if (m_created && (width != m_width || height != m_height)) return VFW_E_TYPE_NOT_ACCEPTED;
        return S_OK;
    }
    HRESULT SetMediaType(const CMediaType *type)        // also in between, with a frame
    {
        long width, height, stride, lines;

        if (!Read(type, &width, &height, &stride, &lines)) return VFW_E_TYPE_NOT_ACCEPTED;
        EnterCriticalSection(&m_ovl);
        m_width = width;
        m_height = height;
        m_stride = stride;
        m_lines = lines;
        LeaveCriticalSection(&m_ovl);
        return CBaseVideoRenderer::SetMediaType(type);
    }
    // The picture of a paused graph, after a seek
    void OnReceiveFirstSample(IMediaSample *sample) { Show(sample); }
    HRESULT DoRenderSample(IMediaSample *sample) { return Show(sample); }

    bool Create()
    {
        VC4OVL_REQUEST req;
        int i;

        if (m_dc == NULL) m_dc = GetDC(NULL);
        memset(&req, 0, sizeof(req));
        req.dwFourCC = VC4OVL_FOURCC_YV12;
        req.dwWidth = m_width;
        req.dwHeight = m_height;
        req.dwBuffers = BUFFERS;
        if (!Command(VC4OVL_CMD_CREATE, &req)) return false;
        m_created = true;
        for (i = 0; i < BUFFERS; i++) {
            m_frames[i] = m_info.pFrame[i];             // only this command gives them
            if (m_frames[i] == NULL) return false;
        }
        m_next = 1;
        return true;
    }
    bool Place(const RECT &source, const RECT &area)
    {
        VC4OVL_REQUEST req;

        memset(&req, 0, sizeof(req));
        req.dwFlags = VC4OVL_FLAG_WAIT;
        req.rcSrc = source;
        req.rcDst = area;
        req.fShow = TRUE;
        return Command(VC4OVL_CMD_SHOW, &req);
    }
    long Width() const { return m_width; }
    long Height() const { return m_height; }
    unsigned long Shown() const { return m_shown; }

private:
    // YV12 has whole lines of biWidth pixels; the picture can be narrower
    static bool Read(const CMediaType *type, long *width, long *height, long *stride, long *lines)
    {
        const BITMAPINFOHEADER *b;
        const RECT *part;

        if (*type->Type() != MEDIATYPE_Video || type->Subtype()->Data1 != VC4OVL_FOURCC_YV12) return false;
        if (type->Format() == NULL) return false;
        if (*type->FormatType() == FORMAT_VideoInfo && type->FormatLength() >= sizeof(VIDEOINFOHEADER)) {
            b = &((const VIDEOINFOHEADER *)type->Format())->bmiHeader;
            part = &((const VIDEOINFOHEADER *)type->Format())->rcSource;
        } else if (*type->FormatType() == FORMAT_VideoInfo2 && type->FormatLength() >= sizeof(VIDEOINFOHEADER2)) {
            b = &((const VIDEOINFOHEADER2 *)type->Format())->bmiHeader;
            part = &((const VIDEOINFOHEADER2 *)type->Format())->rcSource;
        } else return false;
        *stride = *width = b->biWidth;
        *lines = *height = b->biHeight < 0 ? -b->biHeight : b->biHeight;
        if (*stride <= 0 || *lines <= 0 || (*stride & 1) || (*lines & 1)) return false;
        if (part->left == 0 && part->top == 0 && part->right > 0 && part->bottom > 0 && part->right <= *stride &&
            part->bottom <= *lines) {
            *width = part->right & ~1;
            *height = part->bottom & ~1;
        }
        return *width >= 16 && *height >= 16 && *width <= VC4OVL_MAX_WIDTH && *height <= VC4OVL_MAX_HEIGHT;
    }
    bool Command(DWORD command, VC4OVL_REQUEST *req)
    {
        bool ok;

        EnterCriticalSection(&m_ovl);
        req->dwSize = sizeof(*req);
        req->dwCommand = command;
        memset(&m_info, 0, sizeof(m_info));
        m_info.dwSize = sizeof(m_info);
        ok = ExtEscape(m_dc, VC4OVL_ESCAPE, sizeof(*req), (LPCSTR)req, sizeof(m_info), (LPSTR)&m_info) > 0;
        if (ok && command == VC4OVL_CMD_CREATE) m_layout = m_info;
        LeaveCriticalSection(&m_ovl);
        return ok;
    }
    static void Copy(BYTE *to, long toStride, const BYTE *from, long fromStride, long width, long height)
    {
        for (; height > 0; height--) {
            memcpy(to, from, width);
            to += toStride;
            from += fromStride;
        }
    }
    HRESULT Show(IMediaSample *sample)
    {
        VC4OVL_REQUEST req;
        BYTE *from, *to;
        long luma, chroma;
        HRESULT hr = sample->GetPointer(&from);

        if (FAILED(hr) || !m_created) return hr;
        EnterCriticalSection(&m_ovl);
        luma = m_stride * m_lines;
        chroma = luma / 4;
        if (sample->GetActualDataLength() >= luma + 2 * chroma) {
            to = m_frames[m_next];
            Copy(to + m_layout.dwOffset[0], m_layout.dwPitch, from, m_stride, m_width, m_height);
            Copy(to + m_layout.dwOffset[1], m_layout.dwChromaPitch, from + luma, m_stride / 2, m_width / 2, m_height / 2);
            Copy(to + m_layout.dwOffset[2], m_layout.dwChromaPitch, from + luma + chroma, m_stride / 2, m_width / 2,
                m_height / 2);
            memset(&req, 0, sizeof(req));
            req.dwFlags = VC4OVL_FLAG_WAIT;
            req.dwBuffer = m_next;
            if (Command(VC4OVL_CMD_FLIP, &req)) {
                m_next = (m_next + 1) % BUFFERS;
                m_shown++;
            }
        }
        LeaveCriticalSection(&m_ovl);
        return S_OK;
    }

    CRITICAL_SECTION m_ovl;                 // the graph's thread places, the decoder's shows
    HDC m_dc;
    VC4OVL_INFO m_info, m_layout;
    BYTE *m_frames[BUFFERS];
    long m_width, m_height;                 // of the picture
    long m_stride, m_lines;                 // of the decoder's frames
    int m_next;
    unsigned long m_shown;
    bool m_created;
};

// The input of a renderer that gets YV12
static IPin *FindInput(IGraphBuilder *graph, IBaseFilter **renderer)
{
    IEnumFilters *filters = NULL;
    IBaseFilter *filter;
    IEnumPins *pins;
    IPin *pin, *found = NULL;
    AM_MEDIA_TYPE type;
    PIN_DIRECTION direction;
    bool out;

    if (FAILED(graph->EnumFilters(&filters))) return NULL;
    while (found == NULL && filters->Next(1, &filter, NULL) == S_OK) {
        out = false;
        if (SUCCEEDED(filter->EnumPins(&pins))) {
            while (pins->Next(1, &pin, NULL) == S_OK) {
                if (FAILED(pin->QueryDirection(&direction)) || direction == PINDIR_OUTPUT) out = true;
                else if (found == NULL && SUCCEEDED(pin->ConnectionMediaType(&type))) {
                    if (type.majortype == MEDIATYPE_Video && type.subtype.Data1 == VC4OVL_FOURCC_YV12) {
                        found = pin;
                        found->AddRef();
                    }
                    FreeMediaType(type);
                }
                pin->Release();
            }
            pins->Release();
        }
        if (out && found != NULL) {
            found->Release();
            found = NULL;
        }
        if (found != NULL) *renderer = filter;
        else filter->Release();
    }
    filters->Release();
    return found;
}

bool YuvRenderer::Replace(IGraphBuilder *graph, string *log)
{
    IBaseFilter *old = NULL;
    IPin *input = FindInput(graph, &old), *output = NULL;
    char text[120];
    HRESULT hr = S_OK, back;

    Release();
    log->erase();
    if (input == NULL) return false;
    m_filter = new YuvFilter(&hr);
    if (m_filter != NULL) m_filter->AddRef();
    if (m_filter != NULL && SUCCEEDED(hr)) hr = input->ConnectedTo(&output);
    if (output != NULL) {
        graph->Disconnect(output);
        graph->Disconnect(input);
        graph->RemoveFilter(old);           // it has the overlay
        hr = graph->AddFilter(m_filter, L"PiMCX video renderer");
        if (SUCCEEDED(hr)) hr = graph->ConnectDirect(output, m_filter->GetPin(0), NULL);
        input->Release();                   // the last of the old one
        input = NULL;
        old->Release();
        old = NULL;
        if (SUCCEEDED(hr) && !m_filter->Create()) {
            sprintf(text, "ERROR no overlay of %ldx%ld (%lu)", m_filter->Width(), m_filter->Height(), GetLastError());
            hr = E_FAIL;
        } else if (FAILED(hr)) sprintf(text, "ERROR own renderer: 0x%08lX", hr);
        if (FAILED(hr)) {
            graph->Disconnect(output);
            graph->RemoveFilter(m_filter);
            Release();
            back = graph->Render(output);
            *log = text;
            sprintf(text, "; back to CE's: 0x%08lX", back);
            *log += text;
        }
        output->Release();
    }
    if (input != NULL) input->Release();
    if (old != NULL) old->Release();
    if (m_filter != NULL && FAILED(hr)) Release();
    return m_filter != NULL;
}

void YuvRenderer::Release()
{
    if (m_filter != NULL) m_filter->Release();
    m_filter = NULL;
}

long YuvRenderer::Width() const
{
    return m_filter->Width();
}

long YuvRenderer::Height() const
{
    return m_filter->Height();
}

bool YuvRenderer::Place(const RECT &source, const RECT &area)
{
    return m_filter->Place(source, area);
}

unsigned long YuvRenderer::Shown() const
{
    return m_filter != NULL ? m_filter->Shown() : 0;
}
