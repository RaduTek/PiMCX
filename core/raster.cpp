/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// raster.cpp - software drawing, see raster.h
//
#include <math.h>
#include <string.h>
#include "raster.h"

#pragma optimize("t", on)                   // runs for every frame; the rest of the program is built small

#define NEARLY(a, b)        (fabs((double)(a) - (double)(b)) < 0.002)
#define ONE                 65536.0
#define MAX_POSITION        16000.0
#define NEAREST             0.1             // for w
#define SPAN                16              // pixels between exact positions on a tilted plane
#define CACHE_AFTER         3               // equal uses before a scaled image is kept

// The frame shows the screen from (originX, originY) on
static void Draw(RasterFrame *frame, const RasterRect &clip, const RasterItem &item, int originX,
    int originY, bool cached, RasterScratch *scratch);

void RasterRect::Add(const RasterRect &r)
{
    if (r.Empty()) return;
    if (Empty()) {
        *this = r;
        return;
    }
    if (r.left < left) left = r.left;
    if (r.top < top) top = r.top;
    if (r.right > right) right = r.right;
    if (r.bottom > bottom) bottom = r.bottom;
}

void RasterRect::Clip(const RasterRect &r)
{
    if (r.left > left) left = r.left;
    if (r.top > top) top = r.top;
    if (r.right < right) right = r.right;
    if (r.bottom < bottom) bottom = r.bottom;
}

bool RasterMatrix::Invert(RasterMatrix *inverse) const
{
    double det = (double)a * d - (double)b * c;

    if (Tilted()) {
        det = a * ((double)d * i - (double)f * h) - c * ((double)b * i - (double)f * g) + e * ((double)b * h - (double)d * g);
        if (fabs(det) < 1e-9) return false;
        inverse->a = (float)(((double)d * i - (double)f * h) / det);
        inverse->b = (float)(((double)f * g - (double)b * i) / det);
        inverse->c = (float)(((double)e * h - (double)c * i) / det);
        inverse->d = (float)(((double)a * i - (double)e * g) / det);
        inverse->e = (float)(((double)c * f - (double)e * d) / det);
        inverse->f = (float)(((double)e * b - (double)a * f) / det);
        inverse->g = (float)(((double)b * h - (double)d * g) / det);
        inverse->h = (float)(((double)c * g - (double)a * h) / det);
        inverse->i = (float)(((double)a * d - (double)c * b) / det);
        return true;
    }
    inverse->g = inverse->h = 0;
    inverse->i = 1;
    if (fabs(det) < 1e-9) return false;
    inverse->a = (float)(d / det);
    inverse->b = (float)(-b / det);
    inverse->c = (float)(-c / det);
    inverse->d = (float)(a / det);
    inverse->e = (float)(((double)c * f - (double)d * e) / det);
    inverse->f = (float)(((double)b * e - (double)a * f) / det);
    return true;
}

// Room for the pixels; returns where the data starts
char *RasterPixels::Align()
{
    char *start = &m_data[0];

    m_at = (unsigned int *)(((size_t)start + SPARE) & ~(size_t)SPARE);
    return start;
}

void RasterPixels::resize(size_t count)
{
    Free();
    if (count == 0) return;
    m_data.resize(count * 4 + SPARE);
    m_count = count;
    Align();
}

void RasterPixels::assign(size_t count, unsigned int value)
{
    resize(count);
    for (size_t i = 0; i < count; i++) m_at[i] = value;
}

void RasterPixels::Take(std::string &data)
{
    size_t bytes = data.size() & ~(size_t)3;
    char *start;

    Free();
    if (bytes == 0) return;
    m_data.swap(data);
    m_data.resize(bytes + SPARE);
    m_count = bytes / 4;
    start = Align();
    if ((char *)m_at != start) memmove(m_at, start, bytes);
}

void RasterPixels::Free()
{
    std::string().swap(m_data);
    m_at = NULL;
    m_count = 0;
}

RasterImage::RasterImage()
    : width(0), height(0), opaque(false), movable(false), m_refs(1), m_uses(0)
{
    static unsigned long s_last;            // all images are made in one thread

    id = ++s_last;
}

RasterItem::RasterItem()
    : image(NULL), x(0), y(0), width(0), height(0), srcX(0), srcY(0), srcWidth(0), srcHeight(0),
      color(0xFFFFFFFFu), alpha(1), hole(false)
{
}

RasterItem::RasterItem(const RasterItem &item)
    : image(NULL)
{
    *this = item;
}

RasterItem &RasterItem::operator=(const RasterItem &item)
{
    SetImage(item.image);
    matrix = item.matrix;
    x = item.x;
    y = item.y;
    width = item.width;
    height = item.height;
    srcX = item.srcX;
    srcY = item.srcY;
    srcWidth = item.srcWidth;
    srcHeight = item.srcHeight;
    color = item.color;
    alpha = item.alpha;
    hole = item.hole;
    gradients = item.gradients;
    bounds = item.bounds;
    return *this;
}

RasterItem::~RasterItem()
{
    SetImage(NULL);
}

void RasterItem::Reset()
{
    SetImage(NULL);
    matrix = RasterMatrix();
    x = y = width = height = srcX = srcY = srcWidth = srcHeight = 0;
    color = 0xFFFFFFFFu;
    alpha = 1;
    hole = false;
    if (!gradients.empty()) gradients.clear();
    bounds = RasterRect();
}

void RasterItem::SetImage(RasterImage *other)
{
    if (other != NULL) other->AddRef();
    if (image != NULL) image->Release();
    image = other;
}

bool RasterItem::operator==(const RasterItem &i) const
{
    return image == i.image && matrix == i.matrix && x == i.x && y == i.y && width == i.width &&
        height == i.height && srcX == i.srcX && srcY == i.srcY && srcWidth == i.srcWidth &&
        srcHeight == i.srcHeight && color == i.color && alpha == i.alpha && hole == i.hole && gradients == i.gradients;
}

// First pixel whose centre is at or after v
static int Edge(double v)
{
    if (v < -30000) return -30000;
    if (v > 30000) return 30000;
    return RasterCeil(v - 0.5);
}

bool RasterItem::AtOwnSize() const
{
    return image != NULL && matrix.Straight() && srcWidth > 0 && srcHeight > 0 &&
        NEARLY(matrix.a * width / srcWidth, 1) && NEARLY(matrix.d * height / srcHeight, 1);
}

void RasterItem::Prepare(const RasterRect &screen)
{
    double px[4], py[4], l, t, r, b, sx, sy, w;
    int i;

    // Images at their own size go to whole pixels, or text would be blurred
    if (AtOwnSize()) {
        l = matrix.a * x + matrix.e;
        t = matrix.d * y + matrix.f;
        if (fabs(l) < MAX_POSITION && fabs(t) < MAX_POSITION) {
            matrix.e += (float)(RasterFloor(l + 0.5) - l);
            matrix.f += (float)(RasterFloor(t + 0.5) - t);
        }
    }
    if (matrix.Straight()) {
        l = matrix.a * x + matrix.e;
        r = matrix.a * (x + width) + matrix.e;
        t = matrix.d * y + matrix.f;
        b = matrix.d * (y + height) + matrix.f;
        bounds = RasterRect(Edge(l < r ? l : r), Edge(t < b ? t : b), Edge(l < r ? r : l), Edge(t < b ? b : t));
        bounds.Clip(screen);
        if (width <= 0 || height <= 0 || alpha <= 0) bounds = RasterRect();
        return;
    }
    for (i = 0; i < 4; i++) {
        sx = (i & 1) ? x + width : x;
        sy = (i & 2) ? y + height : y;
        px[i] = matrix.a * sx + matrix.c * sy + matrix.e;
        py[i] = matrix.b * sx + matrix.d * sy + matrix.f;
        if (matrix.Tilted()) {
            w = matrix.g * sx + matrix.h * sy + matrix.i;
            if (w < NEAREST) {              // reaches behind the viewer
                bounds = RasterRect();
                return;
            }
            px[i] /= w;
            py[i] /= w;
        }
    }
    l = r = px[0];
    t = b = py[0];
    for (i = 1; i < 4; i++) {
        if (px[i] < l) l = px[i];
        if (px[i] > r) r = px[i];
        if (py[i] < t) t = py[i];
        if (py[i] > b) b = py[i];
    }
    bounds = RasterRect(Edge(l), Edge(t), Edge(r), Edge(b));
    bounds.Clip(screen);
    if (width <= 0 || height <= 0 || alpha <= 0) bounds = RasterRect();
}

bool RasterItem::Covers(const RasterRect &r) const
{
    return (image == NULL || image->opaque) && (color >> 24) == 255 && alpha >= 1 && gradients.empty() &&
        matrix.Straight() && !bounds.Empty() && bounds.left <= r.left && bounds.top <= r.top &&
        bounds.right >= r.right && bounds.bottom >= r.bottom;
}

// v * m / 255 for all four parts; m is 0..256
static unsigned int Scale(unsigned int v, unsigned int m)
{
    return ((((v >> 8) & 0x00FF00FFu) * m) & 0xFF00FF00u) | ((((v & 0x00FF00FFu) * m) >> 8) & 0x00FF00FFu);
}

static unsigned int Over(unsigned int src, unsigned int dst)
{
    return src + Scale(dst, 256 - (src >> 24));
}

// Pixels with a common factor (0..256) over what is there
static void BlendRow(unsigned int *out, const unsigned int *in, int count, unsigned int factor)
{
    const unsigned int *end = in + count;

    if (factor == 256) {
        for (; in < end; in++, out++) {
            unsigned int s = *in;
            if (s >= 0xFF000000u) *out = s;
            else if (s != 0) *out = Over(s, *out);
        }
    } else {
        for (; in < end; in++, out++) {
            unsigned int s = *in;
            if (s == 0) continue;
            s = Scale(s, factor);
            if (s != 0) *out = Over(s, *out);
        }
    }
}

// Every part has its own factor (0..256)
static unsigned int Tint(unsigned int v, const unsigned int *m)
{
    return (((v >> 24) * m[0]) >> 8 << 24) | ((((v >> 16) & 255) * m[1]) >> 8 << 16) |
        ((((v >> 8) & 255) * m[2]) >> 8 << 8) | (((v & 255) * m[3]) >> 8);
}

static unsigned int Mix(unsigned int a, unsigned int b, unsigned int f)
{
    unsigned int rb = a & 0x00FF00FFu, ag = (a >> 8) & 0x00FF00FFu;

    rb = (rb * (256 - f) + (b & 0x00FF00FFu) * f) >> 8;
    ag = ag * (256 - f) + ((b >> 8) & 0x00FF00FFu) * f;
    return (rb & 0x00FF00FFu) | (ag & 0xFF00FF00u);
}

static float Value(const RasterGradient &g, float t)
{
    size_t i;

    if (g.points.empty()) return 1;
    if (t <= g.points[0].position) return g.points[0].value;
    for (i = 1; i < g.points.size(); i++) {
        const RasterGradient::Point &p = g.points[i - 1], &q = g.points[i];
        if (t < q.position)
            return q.position > p.position ? p.value + (q.value - p.value) * (t - p.position) / (q.position - p.position)
                : q.value;
    }
    return g.points.back().value;
}

static float Position(const RasterGradient &g, float x, float y)
{
    float t = g.u * x + g.v * y + g.w;

    return g.p == 0 && g.q == 0 ? t / g.r : t / (g.p * x + g.q * y + g.r);
}

void RasterGradient::Range(const RasterRect &area, float *low, float *high) const
{
    float t, from = 0, to = 0, value, x, y;
    size_t i;

    for (i = 0; i < 4; i++) {               // extremes are at corners and stops
        x = (float)((i & 1) ? area.right : area.left);
        y = (float)((i & 2) ? area.bottom : area.top);
        if (p * x + q * y + r <= 0) {       // beyond the horizon: could be anything
            *low = 0;
            *high = 1;
            return;
        }
        t = Position(*this, x, y);
        value = Value(*this, t);
        if (i == 0 || t < from) from = t;
        if (i == 0 || t > to) to = t;
        if (i == 0 || value < *low) *low = value;
        if (i == 0 || value > *high) *high = value;
    }
    for (i = 0; i < points.size(); i++) {
        if (points[i].position < from || points[i].position > to) continue;
        if (points[i].value < *low) *low = points[i].value;
        if (points[i].value > *high) *high = points[i].value;
    }
}

static int Bound(double v, int low, int high)
{
    return v < low ? low : v > high ? high : (int)v;
}

static int ToFactor(float v)
{
    return v <= 0 ? 0 : v >= 1 ? 256 : (int)(v * 256 + 0.5f);
}

// Pixels of an image along a line, from position u, v (16.16) on
static void Sample(unsigned int *out, int count, const RasterImage &image, int u, int v, int stepU, int stepV,
    int minU, int maxU, int minV, int maxV)
{
    const unsigned int *pixels = &image.pixels[0], *top, *bottom, *end = out + count;
    int width = image.width;

    for (; out < end; out++, u += stepU, v += stepV) {
        int u1 = u >> 16, v1 = v >> 16, u2 = u1 + 1, v2 = v1 + 1;
        if (u1 < minU) u1 = minU;
        if (u1 > maxU) u1 = maxU;
        if (u2 < minU) u2 = minU;
        if (u2 > maxU) u2 = maxU;
        if (v1 < minV) v1 = minV;
        if (v1 > maxV) v1 = maxV;
        if (v2 < minV) v2 = minV;
        if (v2 > maxV) v2 = maxV;
        top = pixels + v1 * width;
        bottom = pixels + v2 * width;
        *out = Mix(Mix(top[u1], top[u2], (u >> 8) & 255), Mix(bottom[u1], bottom[u2], (u >> 8) & 255), (v >> 8) & 255);
    }
}

static int Fixed(double v)
{
    return (int)floor((v < -MAX_POSITION ? -MAX_POSITION : v > MAX_POSITION ? MAX_POSITION : v) * ONE);
}

// Part of a row (left to right) that is inside of a tilted item
static void TiltedSpan(const RasterItem &item, const RasterMatrix &inverse, int y, int *left, int *right)
{
    double from = *left, to = *right, at, step, w, sy = y + 0.5;
    int k;

    w = 0.5 * inverse.g + sy * inverse.h + inverse.i;
    for (k = 0; k < 4; k++) {       // each edge: at + x * step >= 0 inside
        if (k < 2) {
            at = 0.5 * inverse.a + sy * inverse.c + inverse.e - w * (k == 0 ? item.x : item.x + item.width);
            step = inverse.a - (double)inverse.g * (k == 0 ? item.x : item.x + item.width);
        } else {
            at = 0.5 * inverse.b + sy * inverse.d + inverse.f - w * (k == 2 ? item.y : item.y + item.height);
            step = inverse.b - (double)inverse.g * (k == 2 ? item.y : item.y + item.height);
        }
        if (k & 1) {
            at = -at;
            step = -step;
        }
        if (fabs(step) < 1e-9) {
            if (at < 0) to = from;
        } else if (step > 0) {
            if (-at / step > from) from = -at / step;
        } else if (-at / step < to) to = -at / step;
    }
    *right = from < to ? (int)ceil(to) : *left;
    *left = from < to ? (int)ceil(from) : *left;
}

// One row of a tilted image. The exact position is computed at fixed columns
// of the screen, so that the result does not depend on the clipping.
static void SampleTilted(unsigned int *out, const RasterItem &item, const RasterMatrix &inverse, int y, int left,
    int right, int minU, int maxU, int minV, int maxV)
{
    double sx, w, u[2], v[2], scaleU = item.srcWidth / item.width, scaleV = item.srcHeight / item.height;
    int start, end, from, to, k, stepU, stepV;

    for (start = left - left % SPAN; start < right; start = end) {
        end = start + SPAN;
        for (k = 0; k < 2; k++) {
            sx = (k == 0 ? start : end) + 0.5;
            w = sx * inverse.g + (y + 0.5) * inverse.h + inverse.i;
            if (w < 1e-6) w = 1e-6;
            u[k] = ((sx * inverse.a + (y + 0.5) * inverse.c + inverse.e) / w - item.x) * scaleU + item.srcX - 0.5;
            v[k] = ((sx * inverse.b + (y + 0.5) * inverse.d + inverse.f) / w - item.y) * scaleV + item.srcY - 0.5;
        }
        stepU = (Fixed(u[1]) - Fixed(u[0])) / SPAN;
        stepV = (Fixed(v[1]) - Fixed(v[0])) / SPAN;
        from = start < left ? left : start;
        to = end > right ? right : end;
        Sample(out + (from - left), to - from, *item.image, Fixed(u[0]) + (from - start) * stepU,
            Fixed(v[0]) + (from - start) * stepV, stepU, stepV, minU, maxU, minV, maxV);
    }
}

void RasterFill(RasterFrame *frame, const RasterRect &area, unsigned int color)
{
    RasterRect r = area;
    int x, y;

    r.Clip(RasterRect(0, 0, frame->width, frame->height));
    for (y = r.top; y < r.bottom; y++) {
        unsigned int *p = frame->pixels + (size_t)y * frame->stride;
        for (x = r.left; x < r.right; x++) p[x] = color;
    }
}

static void ScaledKey(const RasterItem &item, float *key)
{
    key[0] = item.matrix.a;
    key[1] = item.matrix.d;
    key[2] = item.matrix.a * item.x + item.matrix.e;
    key[3] = item.matrix.d * item.y + item.matrix.f;
    key[4] = item.width;
    key[5] = item.height;
    key[6] = item.srcX;
    key[7] = item.srcY;
    key[8] = item.srcWidth;
    key[9] = item.srcHeight;
}

const unsigned int *RasterImage::Scaled(const RasterItem &item) const
{
    float key[10];

    if (m_scaled.empty() || !(m_area == item.bounds)) return NULL;
    ScaledKey(item, key);
    return memcmp(m_key, key, sizeof(key)) == 0 ? &m_scaled[0] : NULL;
}

void RasterImage::Use(const RasterItem &item, RasterScratch *scratch)
{
    float key[10];
    RasterFrame frame;
    RasterItem plain;

    ScaledKey(item, key);
    if (m_uses == 0 || !(m_area == item.bounds) || memcmp(m_key, key, sizeof(key)) != 0) {
        // Something new; worth keeping only if it comes again
        memcpy(m_key, key, sizeof(key));
        m_area = item.bounds;
        m_uses = 1;
        std::vector<unsigned int>().swap(m_scaled);
        return;
    }
    if (m_uses < CACHE_AFTER) {
        m_uses++;
        return;
    }
    if (m_scaled.empty()) {
        frame.width = frame.stride = m_area.right - m_area.left;
        frame.height = m_area.bottom - m_area.top;
        m_scaled.assign((size_t)frame.width * frame.height, 0);
        frame.pixels = &m_scaled[0];
        plain = item;
        plain.color = 0xFFFFFFFFu;
        plain.alpha = 1;
        plain.gradients.clear();
        Draw(&frame, m_area, plain, m_area.left, m_area.top, false, scratch);
    }
}

void RasterPrepare(const RasterItem &item, RasterScratch *scratch)
{
    if (item.image == NULL || !item.matrix.Straight() || item.bounds.Empty() || item.srcWidth <= 0 || item.srcHeight <= 0)
        return;
    // At its own size there is nothing to scale
    if (NEARLY(item.srcWidth / (item.matrix.a * item.width), 1) && NEARLY(item.srcHeight / (item.matrix.d * item.height), 1))
        return;
    item.image->Use(item, scratch);
}

void RasterDraw(RasterFrame *frame, const RasterRect &clip, const RasterItem &item, RasterScratch *scratch)
{
    Draw(frame, clip, item, 0, 0, true, scratch);
}

static void Draw(RasterFrame *frame, const RasterRect &clip, const RasterItem &item, int originX,
    int originY, bool cached, RasterScratch *scratch)
{
    RasterRect r = item.bounds;
    RasterMatrix inverse;
    std::vector<int> &columns = scratch->columns, &rows = scratch->rows;
    std::vector<const RasterGradient *> &slanted = scratch->slanted;
    std::vector<unsigned int> &line = scratch->line;
    unsigned int tint[4], solid = 0;
    float alpha = item.alpha > 1 ? 1 : item.alpha, f;
    double du, dv, eu, ev, u0, v0;
    size_t i;
    int x, y, left, right, factor, minU = 0, minV = 0, maxU, maxV;
    bool faded = false, tinted, straight, copy, uniform;
    const unsigned int *scaled = NULL;

    r.Clip(clip);
    r.Clip(RasterRect(originX, originY, originX + frame->width, originY + frame->height));
    if (r.Empty() || !item.matrix.Invert(&inverse)) return;

    columns.clear();
    rows.clear();
    slanted.clear();

    // Gradients along the screen's axes become one factor per column and row
    for (i = 0; i < item.gradients.size(); i++) {
        const RasterGradient &g = item.gradients[i];
        if (g.darken || g.p != 0 || g.q != 0) {
            slanted.push_back(&g);
        } else if (g.v == 0) {
            if (columns.empty()) columns.assign(r.right - r.left, 256);
            for (x = r.left; x < r.right; x++)
                columns[x - r.left] = columns[x - r.left] * ToFactor(Value(g, Position(g, x + 0.5f, 0))) >> 8;
        } else if (g.u == 0) {
            if (rows.empty()) rows.assign(r.bottom - r.top, 256);
            for (y = r.top; y < r.bottom; y++)
                rows[y - r.top] = rows[y - r.top] * ToFactor(Value(g, Position(g, 0, y + 0.5f))) >> 8;
        } else slanted.push_back(&g);
    }
    if (!columns.empty()) {
        // Hidden columns at the sides need no work
        left = r.left;
        while (r.left < r.right && columns[r.left - left] == 0) r.left++;
        while (r.left < r.right && columns[r.right - 1 - left] == 0) r.right--;
        if (r.Empty()) return;
        columns.erase(columns.begin(), columns.begin() + (r.left - left));
        columns.resize(r.right - r.left);
        for (x = 0; x < r.right - r.left && !faded; x++) faded = columns[x] != 256;
        if (!faded) columns.clear();
    }

    f = (float)(item.color >> 24) / 255 * alpha;
    tint[0] = ToFactor(f);
    tint[1] = ToFactor(f * ((item.color >> 16) & 255) / 255);
    tint[2] = ToFactor(f * ((item.color >> 8) & 255) / 255);
    tint[3] = ToFactor(f * (item.color & 255) / 255);
    if (tint[0] == 0) return;
    tinted = tint[0] != tint[1] || tint[0] != tint[2] || tint[0] != tint[3];
    if (item.image == NULL) {
        solid = Tint(0xFFFFFFFFu, tint);
        maxU = maxV = 0;
        du = dv = eu = ev = u0 = v0 = 0;
    } else {
        maxU = item.image->width - 1;
        maxV = item.image->height - 1;
        if (maxU < 0 || maxV < 0 || item.image->pixels.empty()) return;
        // Only this part of the image: its neighbours must not shine in
        minU = Bound(floor(item.srcX + 0.001), 0, maxU);
        minV = Bound(floor(item.srcY + 0.001), 0, maxV);
        maxU = Bound(ceil(item.srcX + item.srcWidth - 0.001) - 1, minU, maxU);
        maxV = Bound(ceil(item.srcY + item.srcHeight - 0.001) - 1, minV, maxV);
        // Position in the image for a pixel: u0 + x * du + y * eu, v0 + x * dv + y * ev
        du = (double)inverse.a * item.srcWidth / item.width;
        eu = (double)inverse.c * item.srcWidth / item.width;
        dv = (double)inverse.b * item.srcHeight / item.height;
        ev = (double)inverse.d * item.srcHeight / item.height;
        u0 = ((double)inverse.e - item.x) * item.srcWidth / item.width + item.srcX;
        v0 = ((double)inverse.f - item.y) * item.srcHeight / item.height + item.srcY;
        // Positions have to fit into 16.16 numbers at every corner
        for (i = 0; i < 4 && !item.matrix.Tilted(); i++) {
            x = (i & 1) ? item.bounds.right : item.bounds.left;
            y = (i & 2) ? item.bounds.bottom : item.bounds.top;
            if (!(fabs(u0 + x * du + y * eu) < MAX_POSITION && fabs(v0 + x * dv + y * ev) < MAX_POSITION)) return;
        }
    }
    straight = item.matrix.Straight();
    uniform = !tinted && columns.empty() && slanted.empty();
    copy = straight && NEARLY(du, 1) && NEARLY(ev, 1);
    if (cached && item.image != NULL && straight && !copy) scaled = item.image->Scaled(item);
    line.resize(r.right - r.left);

    for (y = r.top; y < r.bottom; y++) {
        unsigned int *out = frame->pixels + (size_t)(y - originY) * frame->stride + (r.left - originX);

        factor = rows.empty() ? 256 : rows[y - r.top];
        if (factor == 0) continue;
        left = r.left;
        right = r.right;

        // 1. The image's pixels for this row
        if (item.image == NULL && straight) {
            for (x = left; x < right; x++) line[x - left] = solid;
        } else if (scaled != NULL) {
            const unsigned int *in = scaled + (size_t)(y - item.bounds.top) * (item.bounds.right - item.bounds.left) +
                (left - item.bounds.left);
            if (item.image->opaque && factor == 256 && tint[0] == 256 && !tinted && columns.empty() && slanted.empty()) {
                memcpy(out + (left - r.left), in, (right - left) * 4);
                continue;
            }
            if (uniform) {
                BlendRow(out, in, right - left, factor * tint[0] >> 8);
                continue;
            }
            memcpy(&line[0], in, (right - left) * 4);
        } else if (copy) {
            int su = (int)floor(u0 + 0.5) + left, sv = (int)floor(v0 + 0.5) + y;
            const unsigned int *in;
            if (sv < minV) sv = minV;
            if (sv > maxV) sv = maxV;
            in = &item.image->pixels[(size_t)sv * item.image->width];
            if (su >= minU && su + right - left - 1 <= maxU) {
                if (uniform) {
                    BlendRow(out, in + su, right - left, factor * tint[0] >> 8);
                    continue;
                }
                memcpy(&line[0], in + su, (right - left) * 4);
            }
            else for (x = left; x < right; x++, su++) line[x - left] = in[su < minU ? minU : su > maxU ? maxU : su];
        } else {
            if (item.matrix.Tilted()) {
                TiltedSpan(item, inverse, y, &left, &right);
                if (right > r.right) right = r.right;
                if (left >= right) continue;
            } else if (!straight) {
                // Part of the row that is inside of the rotated rectangle
                double from = left, to = right, at, step, lo, hi;
                int k;
                for (k = 0; k < 2; k++) {
                    step = k == 0 ? inverse.a : inverse.b;
                    at = k == 0 ? inverse.a * 0.5 + inverse.c * (y + 0.5) + inverse.e
                        : inverse.b * 0.5 + inverse.d * (y + 0.5) + inverse.f;
                    lo = (k == 0 ? item.x : item.y) - at;
                    hi = lo + (k == 0 ? item.width : item.height);
                    if (fabs(step) < 1e-7) {
                        if (lo > 0 || hi <= 0) to = from;
                        continue;
                    }
                    lo /= step;
                    hi /= step;
                    if (lo > hi) { at = lo; lo = hi; hi = at; }
                    if (lo > from) from = lo;
                    if (hi < to) to = hi;
                }
                if (from >= to) continue;
                left = (int)ceil(from);
                right = (int)ceil(to);
                if (right > r.right) right = r.right;
                if (left >= right) continue;
            }
            if (item.image == NULL) {
                for (x = left; x < right; x++) line[x - left] = solid;
            } else if (item.matrix.Tilted()) {
                SampleTilted(&line[0], item, inverse, y, left, right, minU, maxU, minV, maxV);
            } else {
                // Pixel centres are at .5, hence the shift by half a pixel. Counted from
                // the item's edge, so that the result does not depend on the clipping.
                int first = item.bounds.left;
                int stepU = (int)(du * ONE), stepV = (int)(dv * ONE);
                int u = (int)floor((u0 + (first + 0.5) * du + (y + 0.5) * eu - 0.5) * ONE) + (left - first) * stepU;
                int v = (int)floor((v0 + (first + 0.5) * dv + (y + 0.5) * ev - 0.5) * ONE) + (left - first) * stepV;
                Sample(&line[0], right - left, *item.image, u, v, stepU, stepV, minU, maxU, minV, maxV);
            }
        }

        // 2. Colour, alpha and gradients
        if (item.image != NULL) {
            if (tinted) for (x = left; x < right; x++) line[x - left] = Tint(line[x - left], tint);
            else factor = factor * tint[0] >> 8;
        }
        if (!columns.empty() || !slanted.empty()) {
            for (x = left; x < right; x++) {
                int m = columns.empty() ? factor : factor * columns[x - r.left] >> 8, dark = 256;
                for (i = 0; i < slanted.size(); i++) {
                    const RasterGradient &g = *slanted[i];
                    int one = ToFactor(Value(g, Position(g, x + 0.5f, y + 0.5f)));
                    if (g.darken) dark = dark * one >> 8;
                    else m = m * one >> 8;
                }
                line[x - left] = Scale(line[x - left], m);
                if (dark != 256)
                    line[x - left] = (line[x - left] & 0xFF000000u) | (Scale(line[x - left], dark) & 0x00FFFFFFu);
            }
        } else if (factor != 256) {
            for (x = left; x < right; x++) line[x - left] = Scale(line[x - left], factor);
        }

        // 3. Over what is there
        if (item.hole) {
            for (x = left; x < right; x++)
                out[x - r.left] = Scale(out[x - r.left], 256 - (line[x - left] >> 24));
        }
        else BlendRow(out + (left - r.left), &line[0], right - left, 256);
    }
}
