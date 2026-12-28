/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// glrender.cpp - OpenGL ES drawing, see glrender.h
//
// Every item is a rectangle: four vertices with position, place in the image,
// limits of that place, and colour. Items that follow each other with the same
// image go into one call. Gradients are computed per pixel from the position on
// the screen, as core/raster does it. The result has premultiplied alpha.
//
#define _CRT_SECURE_NO_DEPRECATE 1
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include "glrender.h"
#include "../../bsp/include/eglwindow.h"
#include "gpumemory.h"

#pragma optimize("t", on)                   // see raster.cpp

// A 1080p video needs 23 MB of the VideoCore's memory. Without them the decoder fails, and the
// firmware's media service answers nobody until the next restart. A texture takes a little
// more than its pixels.
#define TEXTURE_MOST        (32 * 1024 * 1024)
#define TEXTURE_LEAST       (12 * 1024 * 1024)
#define VIDEO_MB            28
#define TEXTURE_BYTES_IN_MB (850 * 1024)
#define MAX_TEXTURE         2048
#define MAX_ITEMS           4096            // per frame; 16-bit indices

//------------------------------------------------------------------------------
// The interfaces, as far as they are used here (EGL 1.4, OpenGL ES 2.0)

#define EGL_FUNCTIONS(X) \
    X(void *, eglGetDisplay, (void *)) \
    X(unsigned int, eglInitialize, (void *, int *, int *)) \
    X(unsigned int, eglChooseConfig, (void *, const int *, void **, int, int *)) \
    X(void *, eglCreateWindowSurface, (void *, void *, HWND, const int *)) \
    X(unsigned int, eglDestroySurface, (void *, void *)) \
    X(void *, eglCreateContext, (void *, void *, void *, const int *)) \
    X(unsigned int, eglDestroyContext, (void *, void *)) \
    X(unsigned int, eglMakeCurrent, (void *, void *, void *, void *)) \
    X(unsigned int, eglSwapBuffers, (void *, void *)) \
    X(BOOL, EglSetWindowOptions, (HWND, int, int, DWORD))

#define GL_FUNCTIONS(X) \
    X(void, glAttachShader, (unsigned int, unsigned int)) \
    X(void, glBindAttribLocation, (unsigned int, unsigned int, const char *)) \
    X(void, glBindBuffer, (unsigned int, unsigned int)) \
    X(void, glBindTexture, (unsigned int, unsigned int)) \
    X(void, glBlendFunc, (unsigned int, unsigned int)) \
    X(void, glBufferData, (unsigned int, long, const void *, unsigned int)) \
    X(void, glClear, (unsigned int)) \
    X(void, glClearColor, (float, float, float, float)) \
    X(void, glCompileShader, (unsigned int)) \
    X(unsigned int, glCreateProgram, (void)) \
    X(unsigned int, glCreateShader, (unsigned int)) \
    X(void, glDeleteShader, (unsigned int)) \
    X(void, glDeleteTextures, (int, const unsigned int *)) \
    X(void, glDrawElements, (unsigned int, int, unsigned int, const void *)) \
    X(void, glEnable, (unsigned int)) \
    X(void, glEnableVertexAttribArray, (unsigned int)) \
    X(void, glGenBuffers, (int, unsigned int *)) \
    X(void, glGenTextures, (int, unsigned int *)) \
    X(unsigned int, glGetError, (void)) \
    X(void, glGetProgramiv, (unsigned int, unsigned int, int *)) \
    X(int, glGetUniformLocation, (unsigned int, const char *)) \
    X(void, glLinkProgram, (unsigned int)) \
    X(void, glReadPixels, (int, int, int, int, unsigned int, unsigned int, void *)) \
    X(void, glShaderSource, (unsigned int, int, const char **, const int *)) \
    X(void, glTexImage2D, (unsigned int, int, int, int, int, int, unsigned int, unsigned int, const void *)) \
    X(void, glTexParameteri, (unsigned int, unsigned int, int)) \
    X(void, glUniform1fv, (int, int, const float *)) \
    X(void, glUniform3fv, (int, int, const float *)) \
    X(void, glUniform4fv, (int, int, const float *)) \
    X(void, glUseProgram, (unsigned int)) \
    X(void, glVertexAttribPointer, (unsigned int, int, unsigned int, unsigned char, int, const void *)) \
    X(void, glViewport, (int, int, int, int))

struct GlApi
{
#define X(result, name, args) result (__cdecl *name) args;
    EGL_FUNCTIONS(X)
    GL_FUNCTIONS(X)
#undef X
};

#define EGL_ALPHA_SIZE              0x3021
#define EGL_BLUE_SIZE               0x3022
#define EGL_GREEN_SIZE              0x3023
#define EGL_RED_SIZE                0x3024
#define EGL_SURFACE_TYPE            0x3033
#define EGL_NONE                    0x3038
#define EGL_RENDERABLE_TYPE         0x3040
#define EGL_CONTEXT_CLIENT_VERSION  0x3098
#define EGL_WINDOW_BIT              4
#define EGL_OPENGL_ES2_BIT          4

#define GL_ZERO                     0
#define GL_ONE                      1
#define GL_TRIANGLES                4
#define GL_ONE_MINUS_SRC_ALPHA      0x0303
#define GL_BLEND                    0x0BE2
#define GL_TEXTURE_2D               0x0DE1
#define GL_UNSIGNED_BYTE            0x1401
#define GL_UNSIGNED_SHORT           0x1403
#define GL_FLOAT                    0x1406
#define GL_RGBA                     0x1908
#define GL_LINEAR                   0x2601
#define GL_TEXTURE_MAG_FILTER       0x2800
#define GL_TEXTURE_MIN_FILTER       0x2801
#define GL_TEXTURE_WRAP_S           0x2802
#define GL_TEXTURE_WRAP_T           0x2803
#define GL_COLOR_BUFFER_BIT         0x4000
#define GL_CLAMP_TO_EDGE            0x812F
#define GL_ARRAY_BUFFER             0x8892
#define GL_ELEMENT_ARRAY_BUFFER     0x8893
#define GL_STREAM_DRAW              0x88E0
#define GL_STATIC_DRAW              0x88E4
#define GL_FRAGMENT_SHADER          0x8B30
#define GL_VERTEX_SHADER            0x8B31
#define GL_LINK_STATUS              0x8B82

static bool Load(GlApi *api)
{
    // They stay loaded: libEGL.dll has a thread of its own
    HMODULE egl = LoadLibrary(L"libEGL.dll"), gl = LoadLibrary(L"libGLESv2.dll");
    bool ok = egl != NULL && gl != NULL;

    if (!ok) return false;
#define X(result, name, args) \
    api->name = (result (__cdecl *) args)GetProcAddressA(egl, #name); \
    ok = ok && api->name != NULL;
    EGL_FUNCTIONS(X)
#undef X
#define X(result, name, args) \
    api->name = (result (__cdecl *) args)GetProcAddressA(gl, #name); \
    ok = ok && api->name != NULL;
    GL_FUNCTIONS(X)
#undef X
    return ok;
}

//------------------------------------------------------------------------------
// Shaders

static const char VERTEX_SHADER[] =
    "attribute vec4 position; attribute vec2 place; attribute vec4 limits; attribute vec4 color;\n"
    "varying vec2 at; varying vec4 inside; varying vec4 tint;\n"
    "void main() { gl_Position = position; at = place; inside = limits; tint = color; }\n";

// The texture holds B, G, R, A. A gradient is a value at its first point plus what
// each segment adds: slope * how far the pixel is in it.
static const char FRAGMENT_SHADER[] =
    "precision highp float;\n"
    "varying vec2 at; varying vec4 inside; varying vec4 tint;\n"
    "uniform sampler2D image;\n"
    "#if N > 0\n"
    "uniform vec3 num[N]; uniform vec3 den[N]; uniform float first[N]; uniform float dark[N];\n"
    "uniform vec4 start[N * 2]; uniform vec4 length_[N * 2]; uniform vec4 slope[N * 2];\n"
    "vec4 fade(vec3 p, vec3 n, vec3 d, float f, float k, vec4 s0, vec4 s1, vec4 l0, vec4 l1, vec4 m0, vec4 m1) {\n"
    "  float t = dot(n, p) / dot(d, p);\n"
    "  float v = clamp(f + dot(m0, clamp(vec4(t) - s0, vec4(0.0), l0)) + dot(m1, clamp(vec4(t) - s1, vec4(0.0), l1)), 0.0, 1.0);\n"
    "  return vec4(v, v, v, mix(v, 1.0, k));\n"
    "}\n"
    "#define FADE(i) c *= fade(p, num[i], den[i], first[i], dark[i], start[i * 2], start[i * 2 + 1], "
    "length_[i * 2], length_[i * 2 + 1], slope[i * 2], slope[i * 2 + 1]);\n"
    "#endif\n"
    "void main() {\n"
    "  vec4 c = texture2D(image, clamp(at, inside.xy, inside.zw)).bgra * tint;\n"
    "#if N > 0\n"
    "  vec3 p = vec3(gl_FragCoord.xy, 1.0);\n"
    "  FADE(0)\n"
    "#endif\n"
    "#if N > 1\n"
    "  FADE(1)\n"
    "#endif\n"
    "#if N > 2\n"
    "  FADE(2)\n"
    "#endif\n"
    "#if N > 3\n"
    "  FADE(3)\n"
    "#endif\n"
    "  gl_FragColor = c;\n"
    "}\n";

//------------------------------------------------------------------------------

static double Milliseconds()
{
    LARGE_INTEGER now, frequency;

    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    return now.QuadPart * 1000.0 / frequency.QuadPart;
}

GlRender::GlRender()
    : m_gl(NULL), m_display(NULL), m_surface(NULL), m_context(NULL), m_width(0), m_height(0), m_white(0),
      m_textureBytes(0), m_textureLimit(TEXTURE_MOST), m_movedBytes(0), m_move(true), m_frame(0), m_notDrawn(0), m_error("")
{
    memset(m_programs, 0, sizeof(m_programs));
    memset(m_buffers, 0, sizeof(m_buffers));
    memset(m_known, 0, sizeof(m_known));
    memset(&m_stats, 0, sizeof(m_stats));
}

GlRender::~GlRender()
{
    Close();
}

bool GlRender::Fail(const char *what)
{
    Close();
    m_error = what;
    return false;
}

unsigned int GlRender::Shader(unsigned int type, const char *text)
{
    unsigned int shader = m_gl->glCreateShader(type);

    m_gl->glShaderSource(shader, 1, &text, NULL);
    m_gl->glCompileShader(shader);          // the firmware reports errors when it links
    return shader;
}

bool GlRender::MakeProgram(int gradients)
{
    static const char *const attributes[] = { "position", "place", "limits", "color" };
    char head[32];
    std::string text;
    unsigned int vertex, fragment;
    Program &p = m_programs[gradients];
    int ok = 0, i;

    sprintf(head, "#define N %d\n", gradients);
    text = head;
    text += FRAGMENT_SHADER;
    vertex = Shader(GL_VERTEX_SHADER, VERTEX_SHADER);
    fragment = Shader(GL_FRAGMENT_SHADER, text.c_str());
    p.id = m_gl->glCreateProgram();
    m_gl->glAttachShader(p.id, vertex);
    m_gl->glAttachShader(p.id, fragment);
    for (i = 0; i < 4; i++) m_gl->glBindAttribLocation(p.id, i, attributes[i]);
    m_gl->glLinkProgram(p.id);
    m_gl->glDeleteShader(vertex);
    m_gl->glDeleteShader(fragment);
    m_gl->glGetProgramiv(p.id, GL_LINK_STATUS, &ok);
    if (!ok) return false;
    if (gradients > 0) {
        p.num = m_gl->glGetUniformLocation(p.id, "num");
        p.den = m_gl->glGetUniformLocation(p.id, "den");
        p.first = m_gl->glGetUniformLocation(p.id, "first");
        p.dark = m_gl->glGetUniformLocation(p.id, "dark");
        p.start = m_gl->glGetUniformLocation(p.id, "start");
        p.length = m_gl->glGetUniformLocation(p.id, "length_");
        p.slope = m_gl->glGetUniformLocation(p.id, "slope");
    }
    return true;
}

bool GlRender::Open(HWND window, int width, int height)
{
    static const int configs[] = { EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE };
    static const int version[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    static const unsigned int white = 0xFFFFFFFFu;
    std::vector<unsigned short> indices(MAX_ITEMS * 6);
    void *config = NULL;
    int count = 0, i, megabytes;

    Close();
    m_error = "";
    m_width = width;
    m_height = height;
    m_gl = new GlApi;
    if (!Load(m_gl)) return Fail("no libEGL.dll and libGLESv2.dll with window options");
    m_display = m_gl->eglGetDisplay(NULL);
    if (m_display == NULL || !m_gl->eglInitialize(m_display, NULL, NULL)) return Fail("the firmware has no OpenGL ES");
    if (!m_gl->eglChooseConfig(m_display, configs, &config, 1, &count) || count == 0) return Fail("no EGL configuration");
    if (!m_gl->EglSetWindowOptions(window, width, height, EGLWINDOW_ALPHA)) return Fail("the window options were refused");
    m_surface = m_gl->eglCreateWindowSurface(m_display, config, window, NULL);
    if (m_surface == NULL) return Fail("no surface for the window");
    m_context = m_gl->eglCreateContext(m_display, config, NULL, version);
    if (m_context == NULL || !m_gl->eglMakeCurrent(m_display, m_surface, m_surface, m_context))
        return Fail("no OpenGL ES context");

    for (i = 0; i <= MAX_GRADIENTS; i++) if (!MakeProgram(i)) return Fail("the firmware refused a shader");
    m_gl->glViewport(0, 0, width, height);
    m_gl->glEnable(GL_BLEND);
    m_gl->glGenTextures(1, &m_white);
    m_gl->glBindTexture(GL_TEXTURE_2D, m_white);
    m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    m_gl->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &white);
    for (i = 0; i < MAX_ITEMS; i++) {
        static const unsigned short corners[] = { 0, 1, 2, 2, 1, 3 };
        for (int k = 0; k < 6; k++) indices[i * 6 + k] = (unsigned short)(i * 4 + corners[k]);
    }
    m_gl->glGenBuffers(VERTEX_BUFFERS + 1, m_buffers);
    m_gl->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_buffers[VERTEX_BUFFERS]);
    m_gl->glBufferData(GL_ELEMENT_ARRAY_BUFFER, (long)(indices.size() * 2), &indices[0], GL_STATIC_DRAW);
    for (i = 0; i < 4; i++) m_gl->glEnableVertexAttribArray(i);
    if (m_gl->glGetError() != 0) return Fail("OpenGL ES reported an error");
    m_textureLimit = TEXTURE_MOST;
    megabytes = GpuMemoryFree();
    if (megabytes >= 0) {
        m_textureLimit = megabytes > VIDEO_MB ? (size_t)(megabytes - VIDEO_MB) * TEXTURE_BYTES_IN_MB : 0;
        if (m_textureLimit < TEXTURE_LEAST) m_textureLimit = TEXTURE_LEAST;
        if (m_textureLimit > TEXTURE_MOST) m_textureLimit = TEXTURE_MOST;
    }
    return true;
}

void GlRender::Close()
{
    Textures::iterator it;

    // The textures, programs and buffers go with the context
    if (m_display != NULL) {
        m_gl->eglMakeCurrent(m_display, NULL, NULL, NULL);
        if (m_context != NULL) m_gl->eglDestroyContext(m_display, m_context);
        if (m_surface != NULL) m_gl->eglDestroySurface(m_display, m_surface);
    }
    delete m_gl;
    m_gl = NULL;
    m_display = m_surface = m_context = NULL;
    for (it = m_textures.begin(); it != m_textures.end(); ++it) it->second.image->Release();
    m_textures.clear();
    memset(m_known, 0, sizeof(m_known));
    m_textureBytes = m_movedBytes = 0;
}

void GlRender::Forget(Textures::iterator it)
{
    m_gl->glDeleteTextures(1, &it->second.id);
    m_textureBytes -= it->second.bytes;
    if (it->second.image->pixels.empty()) m_movedBytes -= it->second.bytes;
    it->second.image->Release();
    m_textures.erase(it);
    memset(m_known, 0, sizeof(m_known));
}

void GlRender::Shrink(size_t limit)
{
    Textures::iterator it, oldest;

    // Images that nobody else has any more
    for (it = m_textures.begin(); it != m_textures.end(); ) {
        oldest = it++;
        if (!oldest->second.image->Shared()) Forget(oldest);
    }
    while (m_textureBytes > limit) {
        oldest = m_textures.end();
        for (it = m_textures.begin(); it != m_textures.end(); ++it)
            if (it->second.used != m_frame && !it->second.image->pixels.empty() && (oldest == m_textures.end() || it->second.used < oldest->second.used)) oldest = it;
        if (oldest == m_textures.end()) return;
        Forget(oldest);
    }
}

// 0: cannot be drawn
unsigned int GlRender::GetTexture(RasterImage *image)
{
    Known &known = m_known[image->id % KNOWN];
    Textures::iterator it;
    Texture t;
    double start;
    int attempt;

    if (known.texture != NULL && known.id == image->id) {
        known.texture->used = m_frame;
        return known.texture->id;
    }
    it = m_textures.find(image->id);
    if (it != m_textures.end()) {
        known.id = image->id;
        known.texture = &it->second;
        it->second.used = m_frame;
        return it->second.id;
    }
    if (image->width > MAX_TEXTURE || image->height > MAX_TEXTURE || image->pixels.empty()) return 0;
    start = Milliseconds();
    t.bytes = image->pixels.size() * 4;
    t.used = m_frame;
    Shrink(t.bytes < m_textureLimit ? m_textureLimit - t.bytes : 0);
    m_gl->glGenTextures(1, &t.id);
    m_gl->glBindTexture(GL_TEXTURE_2D, t.id);
    m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    for (attempt = 0; ; attempt++) {
        m_gl->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, image->width, image->height, 0, GL_RGBA, GL_UNSIGNED_BYTE,
            &image->pixels[0]);
        if (m_gl->glGetError() == 0) break;
        if (attempt > 0) {
            m_gl->glDeleteTextures(1, &t.id);
            return 0;
        }
        Shrink(0);                          // out of memory: everything that this frame does not need
    }
    t.image = image;
    image->AddRef();
    // CE has little memory for a second copy, but some space has to stay for images that
    // can come and go
    if (m_move && image->movable && m_movedBytes + t.bytes <= m_textureLimit / 8 * 7) {
        image->pixels.Free();
        m_movedBytes += t.bytes;
    }
    m_textures[image->id] = t;
    m_textureBytes += t.bytes;
    m_stats.uploads++;
    m_stats.uploadBytes += (unsigned long)t.bytes;
    m_stats.uploadMs += Milliseconds() - start;
    return t.id;
}

static unsigned char Part(float v)
{
    return (unsigned char)(int)(v <= 0 ? 0 : v >= 255 ? 255 : v + 0.5f);
}

void GlRender::AddItem(const RasterItem &item, Vertex *out)
{
    const RasterMatrix &m = item.matrix;
    Vertex v;
    float alpha = (float)(item.color >> 24) * (1 / 255.0f) * (item.alpha > 1 ? 1 : item.alpha), sx, sy, x, y;
    float left = 0, top = 0, right = 1, bottom = 1;
    float scaleX = 2.0f / m_width, scaleY = 2.0f / m_height;
    int i;

    v.z = 0;
    v.minU = v.minV = v.maxU = v.maxV = 0.5f;
    // The texture's red is the image's blue, but the shader has put that right
    v.color[0] = Part(alpha * ((item.color >> 16) & 255));
    v.color[1] = Part(alpha * ((item.color >> 8) & 255));
    v.color[2] = Part(alpha * (item.color & 255));
    v.color[3] = Part(alpha * 255);
    if (item.image != NULL) {
        float width = 1.0f / item.image->width, height = 1.0f / item.image->height;
        left = item.srcX * width;
        top = item.srcY * height;
        right = (item.srcX + item.srcWidth) * width;
        bottom = (item.srcY + item.srcHeight) * height;
        v.minU = (RasterFloor(item.srcX + 0.001f) + 0.5f) * width;
        v.minV = (RasterFloor(item.srcY + 0.001f) + 0.5f) * height;
        v.maxU = (RasterCeil(item.srcX + item.srcWidth - 0.001f) - 0.5f) * width;
        v.maxV = (RasterCeil(item.srcY + item.srcHeight - 0.001f) - 0.5f) * height;
        if (v.maxU < v.minU) v.maxU = v.minU;
        if (v.maxV < v.minV) v.maxV = v.minV;
    }
    for (i = 0; i < 4; i++) {
        sx = (i & 1) ? item.x + item.width : item.x;
        sy = (i & 2) ? item.y + item.height : item.y;
        x = m.a * sx + m.c * sy + m.e;
        y = m.b * sx + m.d * sy + m.f;
        v.w = m.g * sx + m.h * sy + m.i;
        v.x = x * scaleX - v.w;
        v.y = v.w - y * scaleY;
        v.u = (i & 1) ? right : left;
        v.v = (i & 2) ? bottom : top;
        out[i] = v;
    }
}

void GlRender::SetGradients(const Program &p, const RasterItem &item)
{
    float num[MAX_GRADIENTS * 3], den[MAX_GRADIENTS * 3], first[MAX_GRADIENTS], dark[MAX_GRADIENTS];
    float start[MAX_GRADIENTS * MAX_SEGMENTS], length[MAX_GRADIENTS * MAX_SEGMENTS], slope[MAX_GRADIENTS * MAX_SEGMENTS];
    int count = (int)item.gradients.size(), i;
    size_t k;

    memset(start, 0, sizeof(start));
    memset(length, 0, sizeof(length));
    memset(slope, 0, sizeof(slope));
    if (count > MAX_GRADIENTS) count = MAX_GRADIENTS;
    for (i = 0; i < count; i++) {
        const RasterGradient &g = item.gradients[i];
        // The window's y counts from the bottom
        num[i * 3] = g.u;
        num[i * 3 + 1] = -g.v;
        num[i * 3 + 2] = g.w + g.v * m_height;
        den[i * 3] = g.p;
        den[i * 3 + 1] = -g.q;
        den[i * 3 + 2] = g.r + g.q * m_height;
        dark[i] = g.darken ? 1.0f : 0.0f;
        first[i] = g.points.empty() ? 1 : g.points[0].value;
        for (k = 1; k < g.points.size() && k <= MAX_SEGMENTS; k++) {
            float span = g.points[k].position - g.points[k - 1].position;
            if (span < 0.01f) span = 0.01f;     // a jump
            start[i * MAX_SEGMENTS + k - 1] = g.points[k - 1].position;
            length[i * MAX_SEGMENTS + k - 1] = span;
            slope[i * MAX_SEGMENTS + k - 1] = (g.points[k].value - g.points[k - 1].value) / span;
        }
        if (k < g.points.size()) m_notDrawn++;
    }
    m_gl->glUniform3fv(p.num, count, num);
    m_gl->glUniform3fv(p.den, count, den);
    m_gl->glUniform1fv(p.first, count, first);
    m_gl->glUniform1fv(p.dark, count, dark);
    m_gl->glUniform4fv(p.start, count * 2, start);
    m_gl->glUniform4fv(p.length, count * 2, length);
    m_gl->glUniform4fv(p.slope, count * 2, slope);
}

void GlRender::Draw(const std::vector<RasterItem> &items, unsigned long background)
{
    RasterRect screen(0, 0, m_width, m_height);
    size_t first = 0, i, end, count, n;
    std::vector<unsigned int> &textures = m_bound;
    const RasterItem *set[MAX_GRADIENTS + 1] = { NULL };
    unsigned int bound = 0xFFFFFFFFu, program = 0;
    bool hole = false;

    if (m_context == NULL) return;
    m_frame++;
    // Nothing behind the last item that hides everything needs drawing
    for (i = 0; i < items.size(); i++) if (items[i].Covers(screen)) first = i;
    count = items.size() - first;
    if (count > MAX_ITEMS) count = MAX_ITEMS;
    if (textures.size() < count) {
        textures.resize(count);
        m_vertices.resize(count * 4);
    }
    for (i = 0; i < count; i++) {
        const RasterItem &item = items[first + i];
        textures[i] = item.image == NULL ? m_white : GetTexture(item.image);
        if (textures[i] == 0 || item.gradients.size() > MAX_GRADIENTS) m_notDrawn++;
        AddItem(item, &m_vertices[i * 4]);
    }
    m_gl->glClearColor(((background >> 16) & 255) / 255.0f, ((background >> 8) & 255) / 255.0f, (background & 255) / 255.0f,
        (background >> 24) / 255.0f);
    m_gl->glClear(GL_COLOR_BUFFER_BIT);
    if (count == 0) return;
    // Not the one that the frame before is still drawn from: replacing that waits for it
    m_gl->glBindBuffer(GL_ARRAY_BUFFER, m_buffers[m_frame % VERTEX_BUFFERS]);
    m_gl->glVertexAttribPointer(0, 4, GL_FLOAT, 0, sizeof(Vertex), (const void *)0);
    m_gl->glVertexAttribPointer(1, 2, GL_FLOAT, 0, sizeof(Vertex), (const void *)16);
    m_gl->glVertexAttribPointer(2, 4, GL_FLOAT, 0, sizeof(Vertex), (const void *)24);
    m_gl->glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, 1, sizeof(Vertex), (const void *)40);
    m_gl->glBufferData(GL_ARRAY_BUFFER, (long)(count * 4 * sizeof(Vertex)), &m_vertices[0], GL_STREAM_DRAW);
    m_gl->glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    for (i = 0; i < count; i = end) {
        const RasterItem &item = items[first + i];
        n = item.gradients.size() < MAX_GRADIENTS ? item.gradients.size() : MAX_GRADIENTS;
        end = i + 1;
        if (textures[i] == 0) continue;
        while (end < count && textures[end] == textures[i] && items[first + end].hole == item.hole &&
            items[first + end].gradients == item.gradients) end++;
        if (textures[i] != bound) m_gl->glBindTexture(GL_TEXTURE_2D, textures[i]);
        bound = textures[i];
        if (m_programs[n].id != program) m_gl->glUseProgram(m_programs[n].id);
        program = m_programs[n].id;
        if (n != 0 && (set[n] == NULL || !(set[n]->gradients == item.gradients))) SetGradients(m_programs[n], item);
        set[n] = &item;
        // A hole takes away what is there, so that the video can be seen
        if (item.hole != hole) m_gl->glBlendFunc(item.hole ? GL_ZERO : GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        hole = item.hole;
        m_gl->glDrawElements(GL_TRIANGLES, (int)(end - i) * 6, GL_UNSIGNED_SHORT, (const void *)(i * 12));
        m_stats.draws++;
    }
}

void GlRender::Read(std::vector<unsigned int> *pixels)
{
    std::vector<unsigned int> raw((size_t)m_width * m_height);
    int x, y;

    pixels->resize(raw.size());
    if (m_context == NULL) return;
    m_gl->glReadPixels(0, 0, m_width, m_height, GL_RGBA, GL_UNSIGNED_BYTE, &raw[0]);
    for (y = 0; y < m_height; y++) {
        const unsigned int *in = &raw[(size_t)(m_height - 1 - y) * m_width];
        unsigned int *out = &(*pixels)[(size_t)y * m_width];
        for (x = 0; x < m_width; x++) out[x] = (in[x] & 0xFF00FF00u) | ((in[x] & 255) << 16) | ((in[x] >> 16) & 255);
    }
}

bool GlRender::Present()
{
    return m_context != NULL && m_gl->eglSwapBuffers(m_display, m_surface) != 0;
}

GlStats GlRender::TakeStats()
{
    GlStats stats = m_stats;

    stats.textures = m_textures.size();
    stats.textureBytes = m_textureBytes;
    memset(&m_stats, 0, sizeof(m_stats));
    return stats;
}
