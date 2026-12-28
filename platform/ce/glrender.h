/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// glrender.h - draws the scene's items with OpenGL ES 2.0, on a transparent
// surface that the display scales to a window, above the video
//
// All calls in one thread. The two DLLs are loaded at run time, so the program
// also starts without them.
//
#ifndef PIMCX_GLRENDER_H
#define PIMCX_GLRENDER_H

#include <windows.h>
#include <map>
#include <vector>
#include "../../core/raster.h"

struct GlApi;

struct GlStats
{
    unsigned long draws, uploads, uploadBytes;  // since the last call
    double uploadMs;
    size_t textures, textureBytes;              // now
};

class GlRender
{
public:
    GlRender();
    ~GlRender();
    // The window has to belong to this process and has no other surface
    bool Open(HWND window, int width, int height);
    void Close();
    void KeepPixels() { m_move = false; }       // the images are needed for something else, too
    const char *Error() const { return m_error; }

    void Draw(const std::vector<RasterItem> &items, unsigned long background);
    // The picture as RasterFrame has it; between Draw and Present
    void Read(std::vector<unsigned int> *pixels);
    bool Present();                             // waits for the display
    GlStats TakeStats();
    unsigned long NotDrawn() const { return m_notDrawn; }   // too large, or without memory

private:
    GlRender(const GlRender &);
    void operator=(const GlRender &);

    enum { VERTEX_BUFFERS = 4 };
    enum { MAX_GRADIENTS = 4, MAX_SEGMENTS = 8 };
    struct Vertex
    {
        float x, y, z, w;
        float u, v;
        float minU, minV, maxU, maxV;           // neighbours in the image must not shine in
        unsigned char color[4];                 // premultiplied
    };
    struct Program { unsigned int id; int num, den, first, dark, start, length, slope; };
    struct Texture { unsigned int id; size_t bytes; unsigned long used; RasterImage *image; };
    typedef std::map<unsigned long, Texture> Textures;

    bool Fail(const char *what);
    bool MakeProgram(int gradients);
    unsigned int Shader(unsigned int type, const char *text);
    unsigned int GetTexture(RasterImage *image);
    void Shrink(size_t limit);                  // forgets what was not used for the longest time
    void Forget(Textures::iterator it);
    void AddItem(const RasterItem &item, Vertex *out);
    void SetGradients(const Program &p, const RasterItem &item);

    GlApi *m_gl;
    void *m_display, *m_surface, *m_context;
    int m_width, m_height;
    Program m_programs[MAX_GRADIENTS + 1];      // by the number of gradients
    unsigned int m_white, m_buffers[VERTEX_BUFFERS + 1];     // vertices, indices
    std::vector<Vertex> m_vertices;             // of the frame; only grow
    std::vector<unsigned int> m_bound;
    Textures m_textures;
    enum { KNOWN = 256 };
    struct Known { unsigned long id; Texture *texture; } m_known[KNOWN];    // found without a search
    size_t m_textureBytes, m_textureLimit;
    size_t m_movedBytes;                        // of images that exist only as textures now
    bool m_move;
    unsigned long m_frame, m_notDrawn;
    GlStats m_stats;
    const char *m_error;
};

#endif
