/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// raster.h - items to draw (scaled, rotated and faded images and rectangles), and
// drawing them into a 32-bit frame in software
//
// Pixels are 0xAARRGGBB with premultiplied alpha, as the UI plane wants them.
//
#ifndef PIMCX_RASTER_H
#define PIMCX_RASTER_H

#include <stddef.h>
#include <vector>

struct RasterRect
{
    int left, top, right, bottom;

    RasterRect() : left(0), top(0), right(0), bottom(0) {}
    RasterRect(int l, int t, int r, int b) : left(l), top(t), right(r), bottom(b) {}
    bool Empty() const { return left >= right || top >= bottom; }
    void Add(const RasterRect &r);          // smallest rectangle around both
    void Clip(const RasterRect &r);
    bool operator==(const RasterRect &r) const
        { return left == r.left && top == r.top && right == r.right && bottom == r.bottom; }
};

struct RasterFrame
{
    unsigned int *pixels;
    int width, height, stride;              // stride in pixels
};

// x' = (a * x + c * y + e) / w;  y' = (b * x + d * y + f) / w;
// w = g * x + h * y + i, which is 1 unless the plane is tilted in space
struct RasterMatrix
{
    float a, b, c, d, e, f, g, h, i;

    RasterMatrix() : a(1), b(0), c(0), d(1), e(0), f(0), g(0), h(0), i(1) {}
    RasterMatrix(float a_, float b_, float c_, float d_, float e_, float f_)
        : a(a_), b(b_), c(c_), d(d_), e(e_), f(f_), g(0), h(0), i(1) {}
    bool Tilted() const { return g != 0 || h != 0; }
    bool Straight() const { return b == 0 && c == 0 && !Tilted(); }     // only moved and scaled
    bool Invert(RasterMatrix *inverse) const;       // w of the inverse is 1 / w
    bool operator==(const RasterMatrix &m) const
        { return a == m.a && b == m.b && c == m.c && d == m.d && e == m.e && f == m.f && g == m.g && h == m.h && i == m.i; }
};

// An image shared by everything that draws it
class RasterImage
{
public:
    RasterImage();
    void AddRef() { m_refs++; }
    void Release() { if (--m_refs == 0) delete this; }

    unsigned long id;                       // never used again, for copies kept elsewhere
    int width, height;
    bool opaque;
    std::vector<unsigned int> pixels;       // do not change once it has been drawn

    // The image as the item shows it (without colour, alpha and gradients), if
    // it is scaled the same way every time; NULL if not. One row is as wide as
    // the item's bounds.
    const unsigned int *Scaled(const struct RasterItem &item) const;
    // Before an item is drawn: makes the scaled image if it is worth it
    void Use(const struct RasterItem &item, struct RasterScratch *scratch);

private:
    ~RasterImage() {}
    long m_refs;
    int m_uses;
    float m_key[10];
    RasterRect m_area;
    std::vector<unsigned int> m_scaled;
};

// Multiplies what is drawn by a value that changes along one direction:
// t = (u * x + v * y + w) / (p * x + q * y + r) on the screen, looked up in the stops
struct RasterGradient
{
    struct Point
    {
        float position, value;              // value 0..1
        bool operator==(const Point &p) const { return position == p.position && value == p.value; }
    };
    RasterGradient() : u(0), v(0), w(0), p(0), q(0), r(1), darken(false) {}
    // Lowest and highest value inside of the area
    void Range(const RasterRect &area, float *low, float *high) const;

    float u, v, w, p, q, r;
    bool darken;                            // changes the colours, but not the alpha
    std::vector<Point> points;              // by position

    bool operator==(const RasterGradient &g) const
        { return u == g.u && v == g.v && w == g.w && p == g.p && q == g.q && r == g.r &&
            darken == g.darken && points == g.points; }
};

struct RasterItem
{
    RasterItem();
    RasterItem(const RasterItem &item);
    RasterItem &operator=(const RasterItem &item);
    ~RasterItem();
    bool operator==(const RasterItem &item) const;

    void SetImage(RasterImage *image);
    void Prepare(const RasterRect &screen);     // computes bounds; last step

    RasterImage *image;                     // NULL: solid colour
    RasterMatrix matrix;                    // from the target rectangle's space to the screen
    float x, y, width, height;              // target rectangle
    float srcX, srcY, srcWidth, srcHeight;  // part of the image
    unsigned long color;                    // multiplies the image; not premultiplied
    float alpha;
    bool hole;                              // makes what is there transparent instead: video lies below the frame
    std::vector<RasterGradient> gradients;
    RasterRect bounds;                      // on the screen

    bool Covers(const RasterRect &r) const;     // hides everything behind it there
};

// Adds something of its own above the items of a picture, prepared for this size of the screen
class RasterOverlay
{
public:
    virtual ~RasterOverlay() {}
    virtual void Add(std::vector<RasterItem> *items, int width, int height) = 0;
};

void RasterFill(RasterFrame *frame, const RasterRect &r, unsigned int color);
// Memory for drawing that is used again and again, one for every thread: a heap
// that several threads use at the same time can be very slow
struct RasterScratch
{
    std::vector<int> columns, rows;
    std::vector<unsigned int> line;
    std::vector<const RasterGradient *> slanted;
};

// Once per frame for every item, before any is drawn
void RasterPrepare(const RasterItem &item, RasterScratch *scratch);
// Changes only the pixels inside of clip, so different threads can draw
// different parts of a frame
void RasterDraw(RasterFrame *frame, const RasterRect &clip, const RasterItem &item, RasterScratch *scratch);

#endif
