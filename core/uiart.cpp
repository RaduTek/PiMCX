/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// uiart.cpp - artwork from formulas, see uiart.h
//
// Shapes are distances to their edge (negative inside), which gives smooth edges at
// any size.
//
#include <math.h>
#include "uiart.h"

struct Pixel { float a, r, g, b; };         // premultiplied, 0..1

static float Clamp(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static float Mix(float a, float b, float t) { return a + (b - a) * t; }
static float Smooth(float from, float to, float v)
{
    v = Clamp((v - from) / (to - from));
    return v * v * (3 - 2 * v);
}
static float Bell(float v) { return (float)exp(-v * v); }

static void Over(Pixel *p, float r, float g, float b, float a)
{
    a = Clamp(a);
    p->r = r * a + p->r * (1 - a);
    p->g = g * a + p->g * (1 - a);
    p->b = b * a + p->b * (1 - a);
    p->a = a + p->a * (1 - a);
}

// An edge is one pixel of the image wide. scale: pixels per unit
static float Inside(float distance, float scale) { return Clamp(0.5f - distance * scale); }
static float Line(float distance, float width, float scale) { return Clamp(0.5f + width * scale / 2 - (float)fabs(distance) * scale); }
static float Length(float x, float y) { return (float)sqrt(x * x + y * y); }

// Rectangle around 0, 0 with round corners
static float Box(float x, float y, float halfWidth, float halfHeight, float radius)
{
    float dx = (float)fabs(x) - halfWidth + radius, dy = (float)fabs(y) - halfHeight + radius;
    float inner = dx > dy ? dx : dy;

    return Length(dx > 0 ? dx : 0, dy > 0 ? dy : 0) + (inner < 0 ? inner : 0) - radius;
}

// Distance to the middle of a line
static float Segment(float x, float y, float x0, float y0, float x1, float y1)
{
    float dx = x1 - x0, dy = y1 - y0;
    float t = Clamp(((x - x0) * dx + (y - y0) * dy) / (dx * dx + dy * dy));

    return Length(x - x0 - t * dx, y - y0 - t * dy);
}

static float Min(float a, float b) { return a < b ? a : b; }

//------------------------------------------------------------------------------

static void Background(Pixel *p, float u, float v)
{
    float t = v, glow, streak, horizon;

    p->a = 1;
    p->r = Mix(0.030f, 0.018f, t);
    p->g = Mix(0.085f, 0.125f, t);
    p->b = Mix(0.235f, 0.390f, t);
    // A wide light right of the middle, and its reflection near the ground
    glow = Bell((u - 0.66f) / 0.27f) * Bell((v - 0.56f) / 0.42f);
    p->g += 0.215f * glow;
    p->b += 0.250f * glow;
    horizon = 0.80f + 0.10f * (u - 0.3f) * (u - 0.3f);
    streak = Bell((v - horizon) / (v < horizon ? 0.055f : 0.016f));
    p->r += 0.030f * streak * Smooth(0, 0.9f, u);
    p->g += 0.105f * streak * Smooth(0, 0.9f, u);
    p->b += 0.085f * streak * Smooth(-0.3f, 0.6f, u);
    // Slanted beams
    t = (u - 0.60f) - (v - 0.80f) * 0.42f;
    streak = Smooth(0, 0.11f, t) * Smooth(0.16f, 0.11f, t) * Smooth(0.35f, 0.80f, v) * Smooth(1.05f, 0.80f, v);
    p->g += 0.050f * streak;
    p->b += 0.065f * streak;
    t = (u - 0.90f) + (v - 0.80f) * 0.22f;
    streak = Smooth(0.15f, 0.03f, t) * Smooth(0, 0.03f, t) * Smooth(0.10f, 0.75f, v) * Smooth(1.0f, 0.78f, v);
    p->r += 0.045f * streak;
    p->g += 0.070f * streak;
    p->b += 0.085f * streak;
    glow = Bell((u - 0.90f) / 0.10f) * Bell((v - 0.81f) / 0.09f);
    p->r += 0.060f * glow;
    p->g += 0.190f * glow;
    p->b += 0.150f * glow;
    // Darker corners at the top
    t = 1 - 0.30f * Smooth(0.45f, 0, v) * Smooth(0.55f, 1, u) - 0.20f * Smooth(0.3f, 0, u) * Smooth(0.6f, 0, v);
    p->r *= t;
    p->g *= t;
    p->b *= t;
}

// Dark above a horizon, light from below the middle, and rays along the ground
static void Start(Pixel *p, float u, float v)
{
    float x = u - 0.5f, ground = Smooth(0.42f, 0.60f, v), glow = Bell(x / 0.27f) * Smooth(0.42f, 1.0f, v), rays, a;

    p->a = 1;
    p->r = Mix(0.003f, 0.010f, ground) + 0.130f * glow;
    p->g = Mix(0.016f, 0.125f, ground) + 0.205f * glow;
    p->b = Mix(0.055f, 0.285f, ground) + 0.215f * glow;
    rays = Smooth(0.42f, 0.47f, v) * Smooth(0.62f, 0.48f, v);
    if (rays <= 0) return;
    a = (float)atan2(v - 0.385f, (float)fabs(x) * 1.78f);
    a = 0.5f + 0.3f * (float)sin(a * 36 + (x < 0 ? 0.6f : 0)) + 0.2f * (float)sin(a * 59 + 1);
    p->r += 0.030f * rays * a;
    p->g += 0.050f * rays * a;
    p->b += 0.055f * rays * a;
}

// The glass: dark, bright at the top left, with a light border
static void Glass(Pixel *p, float d, float u, float v, float scale)
{
    float shine;

    Over(p, 0.02f, 0.07f, 0.20f, Inside(d, scale) * 0.62f);
    shine = (1 - 0.75f * u) * Smooth(0.62f - 0.30f * u, 0.0f, v);
    Over(p, 0.72f, 0.84f, 1, Inside(d + 1, scale) * 0.55f * shine);
    Over(p, 0.55f, 0.75f, 1, Inside(d + 1, scale) * 0.12f * Smooth(0.75f, 1, v));
    Over(p, 0.86f, 0.93f, 1, Line(d + 1.2f, 1.8f, scale) * Mix(0.95f, 0.55f, v));
}

static float Arrow(float x, float y, float s)
{
    return Min(Segment(x, y, -s, 0, s * 0.7f, 0), Min(Segment(x, y, s * 0.1f, -s * 0.72f, s * 0.8f, 0),
        Segment(x, y, s * 0.1f, s * 0.72f, s * 0.8f, 0)));
}

static float CheckMark(float x, float y, float s)
{
    return Min(Segment(x, y, -s * 0.8f, s * 0.05f, -s * 0.22f, s * 0.6f), Segment(x, y, -s * 0.22f, s * 0.6f, s * 0.85f, -s * 0.55f));
}

// Play triangle, round corners
static float Triangle(float x, float y, float s)
{
    float a = -x - s * 0.5f, b = (float)fabs(y) * 0.866f + x * 0.5f - s * 0.5f;

    return a > b ? a : b;
}

// Lying drop: a round tip at x0, a round body at x1, and a smooth outline between them
static float Drop(float x, float y, float x0, float r0, float x1, float r1)
{
    float t = (x - x0) / (x1 - x0);

    if (t <= 0) return Length(x - x0, y) - r0;
    if (t >= 1) return Length(x - x1, y) - r1;
    return (float)fabs(y) - r0 - (r1 - r0) * Smooth(-0.15f, 1, t);
}

static float PanelGlow(float fromEdge) { return Bell((fromEdge - 3) / 9) * Smooth(27, 18, fromEdge); }

// In an image of 132 x 46
static float GleamAlpha(float x, float y, float w)
{
    return 0.72f * Smooth(9, -8, Drop(x, y, 14, 1.5f, w - UIART_GLEAM_HEAD, 20)) * Mix(0.7f, 1, Smooth(0, 0.7f, x / w));
}

static void Draw(UiArtId id, Pixel *p, float px, float py, float w, float h, float scale)
{
    float x = px - w / 2, y = py - h / 2, u = px / w, v = py / h, d, t;

    switch (id) {
    case UIART_BACKGROUND:
        Background(p, u, v);
        break;
    case UIART_START:
        Start(p, u, v);
        break;
    case UIART_FOCUS:
        Glass(p, Box(x, y, w / 2, h / 2, 5), u, v, scale);
        break;
    case UIART_BUTTON:
        d = Box(x, y, w / 2, h / 2, 5);
        Over(p, 0.05f, 0.15f, 0.35f, Inside(d, scale) * 0.25f);
        Over(p, 0.65f, 0.82f, 1, Line(d + 1, 1.4f, scale) * 0.34f);
        break;
    case UIART_PANEL:
        d = Box(x, y, w / 2, h / 2, 6);
        t = Smooth(0, 1, v);
        Over(p, Mix(0.24f, 0.07f, t), Mix(0.47f, 0.25f, t), Mix(0.66f, 0.46f, t), Inside(d, scale) * 0.97f);
        Over(p, 1, 1, 1, Line(d + 1.8f, 3.6f, scale) * 0.26f);
        // Glow from the edge inwards, both directions blend in the corners. It ends at the sharp edge of the contents.
        t = 1 - (1 - PanelGlow(w / 2 - (float)fabs(x))) * (1 - PanelGlow(h / 2 - (float)fabs(y)));
        Over(p, 1, 1, 1, Inside(d + 3.6f, scale) * (1 - Inside(Box(x, y, w / 2 - 8, h / 2 - 8, 3), scale)) * t * 0.30f);
        break;
    case UIART_CHECKBOX:
        d = Box(x, y, 14, 14, 3);
        Over(p, 0.03f, 0.09f, 0.24f, Inside(d, scale) * 0.35f);
        Over(p, 0.65f, 0.82f, 1, Line(d + 1, 1.6f, scale) * 0.55f);
        break;
    case UIART_CHECKBOX_FOCUS:
        Glass(p, Box(x, y, 17, 17, 4), Clamp((x + 17) / 34), Clamp((y + 17) / 34), scale);
        break;
    case UIART_CHECK:
        Over(p, 1, 1, 1, Inside(CheckMark(x, y, 10) - 1.9f, scale));
        break;
    case UIART_RADIO:
        d = Length(x, y) - 14;
        Over(p, 0.03f, 0.09f, 0.24f, Inside(d, scale) * 0.35f);
        Over(p, 0.65f, 0.82f, 1, Line(d + 1, 1.6f, scale) * 0.55f);
        break;
    case UIART_RADIO_FOCUS:
        Glass(p, Length(x, y) - 17, Clamp((x + 17) / 34), Clamp((y + 17) / 34), scale);
        break;
    case UIART_BULLET:
        Over(p, 1, 1, 1, Inside(Length(x, y) - 6, scale));
        break;
    case UIART_BUSY:
        d = Length(x, y) - w * 0.32f;
        Over(p, 0.45f, 0.80f, 1, 0.45f * Bell(d / (w * 0.09f)) * Smooth(w * 0.5f, w * 0.42f, Length(x, y)));
        Over(p, 0.10f, 0.38f, 0.62f, Line(d, w * 0.085f, scale) * 0.9f);
        break;
    case UIART_BUSY_ARC:
        // Fades out along the ring, behind the bright end at the right
        t = (float)atan2(y, x);
        if (t > 0) t -= 6.2831853f;
        t = Clamp(1 + t / 3.6f);
        d = Line(Length(x, y) - w * 0.32f, w * 0.085f, scale) * t * t;
        t = Inside(Length(x - w * 0.32f, y) - w * 0.0425f, scale);
        Over(p, 0.80f, 0.97f, 1, d > t ? d : t);
        break;
    case UIART_GLEAM:
        Over(p, 0.86f, 0.95f, 1, GleamAlpha(px, y, w));     // the blur reaches over the edges
        break;
    case UIART_TAB_GLOW:
        t = Smooth(0, 1, v);
        Over(p, 0.86f, 0.94f, 1, t * t * Smooth(0, 0.42f, u) * Smooth(1, 0.58f, u));
        break;
    case UIART_LOGO:
    case UIART_BIG_LOGO:
        d = Length(x, y) - w * 0.44f;
        Over(p, 0.40f, 0.75f, 1, d > 0 ? 0.5f * Bell(d / (w * 0.03f)) : 0);
        t = Clamp((y + w * 0.44f) / (w * 0.88f));
        Over(p, Mix(0.30f, 0.02f, t), Mix(0.78f, 0.32f, t), Mix(0.98f, 0.66f, t), Inside(d, scale));
        Over(p, 1, 1, 1, 0.38f * Inside(Length(x, y + w * 0.62f) - w * 0.62f, scale) * Inside(d + w * 0.03f, scale));
        Over(p, 1, 1, 1, Inside(Triangle(x - w * 0.02f, y, w * 0.30f), scale));
        break;
    case UIART_GLOW:
        t = Length(x, y) / (w / 2);
        Over(p, 0.60f, 0.76f, 0.92f, 0.36f * Smooth(1, 0, t));
        break;
    case UIART_BIG_ARROW:
        Over(p, 0.75f, 0.88f, 1, Inside(Arrow(x, y, w * 0.42f) - w * 0.055f, scale));
        break;
    case UIART_BIG_CHECK:
        Over(p, 0.75f, 0.88f, 1, Inside(CheckMark(x, y, w * 0.45f) - w * 0.055f, scale));
        break;
    case UIART_BIG_WARNING:
        d = Min(Segment(x, y, 0, -w * 0.38f, 0, w * 0.14f) - w * 0.055f, Length(x, y - w * 0.34f) - w * 0.07f);
        Over(p, 0.75f, 0.88f, 1, Inside(d, scale));
        break;
    case UIART_VOLUME:
    case UIART_NOTICE:
        // A frame of glass, brighter at the left and the top, around a blue area; the volume has a dark bar below it
        d = Box(x, y, w / 2, h / 2, 7);
        t = Clamp(0.5f + (Min(w - px, h - py) - Min(px, py)) / 8);
        Over(p, 1, 1, 1, Inside(d, scale) * (Mix(0.15f, 0.27f, t) + 0.19f * Smooth(-6, 0, d)));
        d = Box(x, y, w / 2 - 10, h / 2 - 10, 4);
        t = Smooth(12, 131, py);
        if (id == UIART_NOTICE || py < h - 30) Over(p, Mix(0.110f, 0.294f, t), Mix(0.259f, 0.529f, t), Mix(0.435f, 0.741f, t), Inside(d, scale));
        else Over(p, 0.063f, 0.147f, 0.257f, Inside(d, scale));
        break;
    case UIART_VOLUME_LEVEL:
        t = Smooth(0.35f, 0.75f, v + 0.25f * (u - 0.5f));
        d = Mix(0.78f, 1, u);
        Over(p, Mix(0.67f, 0.60f, t) * d, Mix(0.68f, 0.78f, t) * d, Mix(0.70f, 0.87f, t) * d, 1);
        Over(p, 1, 1, 1, 0.65f * Inside(py - 2, scale));
        break;
    case UIART_MUTED:
        // A box, a cone that opens to the right with a round front, and a cross
        d = (float)fabs(y) - (px < 8 ? 12 : 12 + 16 * Clamp((px - 8) / 14));
        t = px - 26 - 6 * (1 - y * y / 784);
        d = Min(Inside(d, scale), Inside(t, scale));
        t = Inside(Min(Segment(px, y, 43, -9, 61, 9), Segment(px, y, 43, 9, 61, -9)) - 3, scale);
        Over(p, 1, 1, 1, d > t ? d : t);
        break;
    default:
        break;
    }
}

static unsigned int Byte(float v, float add) { return (unsigned int)(Clamp(v) * 255 + add); }

// The others are soft, or have the pixels for a larger screen anyway
static bool Sharp(UiArtId id)
{
    return (id >= UIART_FOCUS && id <= UIART_BULLET) || id == UIART_LOGO || (id >= UIART_BIG_ARROW && id <= UIART_BIG_WARNING);
}

RasterImage *UiArtMake(UiArtId id, float scale)
{
    static const struct { short width, height; } SIZE[UIART_COUNT] = {
        { 640, 360 }, { 320, 46 }, { 64, 46 }, { 320, 240 }, { UIART_MARK, UIART_MARK }, { UIART_MARK, UIART_MARK },
        { UIART_MARK, UIART_MARK }, { UIART_MARK, UIART_MARK }, { UIART_MARK, UIART_MARK }, { UIART_MARK, UIART_MARK },
        { 88, 88 }, { 88, 88 }, { 132, 46 }, { 320, 128 }, { 40, 40 }, { 256, 256 }, { 256, 256 }, { 256, 256 }, { 256, 256 },
        { 640, 360 }, { 240, 240 }, { 300, 160 }, { 280, 20 }, { 64, 56 }, { 740, 160 }
    };
    RasterImage *image = new RasterImage;
    unsigned long random = 12345;
    float add;
    int x, y;

    if (!Sharp(id)) scale = 1;
    image->width = (int)(SIZE[id].width * scale + 0.5f);
    image->height = (int)(SIZE[id].height * scale + 0.5f);
    image->opaque = id == UIART_BACKGROUND || id == UIART_START;
    image->pixels.resize((size_t)image->width * image->height);
    for (y = 0; y < image->height; y++) {
        for (x = 0; x < image->width; x++) {
            Pixel p = { 0, 0, 0, 0 };
            Draw(id, &p, (x + 0.5f) / scale, (y + 0.5f) / scale, SIZE[id].width, SIZE[id].height, scale);
            add = 0.5f;
            if (image->opaque) {            // noise instead of visible steps in the slow gradients
                random = random * 1103515245 + 12345;
                add = (float)((random >> 16) & 0xFF) / 256;
            }
            image->pixels[(size_t)y * image->width + x] = (image->opaque ? 0xFF000000u : Byte(p.a, 0.5f) << 24) |
                Byte(p.r, add) << 16 | Byte(p.g, add) << 8 | Byte(p.b, add);
        }
    }
    return image;
}

RasterImage *UiArtMarkGleam(bool round, float at, float length, float tint, float scale)
{
    const float W = 132, H = 46, INSET = 2, height = UIART_MARK - 2 * INSET, head = height * UIART_GLEAM_HEAD / H;
    RasterImage *image = new RasterImage;
    int size = (int)(UIART_MARK * scale + 0.5f), i, j;

    image->width = image->height = size;
    image->opaque = false;
    image->pixels.resize(size * size);
    for (j = 0; j < size; j++) for (i = 0; i < size; i++) {
        Pixel p = { 0, 0, 0, 0 };
        float x = (i + 0.5f) / scale - UIART_MARK / 2, y = (j + 0.5f) / scale - UIART_MARK / 2, from = (i + 0.5f) / scale - INSET - at;
        // As UIART_RADIO_FOCUS and UIART_CHECKBOX_FOCUS, without their bright edge
        float mask = Inside((round ? Length(x, y) - 17 : Box(x, y, 17, 17, 4)) + 2, scale);

        Over(&p, 0.75f, 0.89f, 1, tint * mask);
        if (from > 0 && from < length) {
            from = from < length - head ? from * (W - UIART_GLEAM_HEAD) / (length - head) : W - (length - from) * H / height;
            Over(&p, 0.86f, 0.95f, 1, GleamAlpha(from, y * H / height, W) * mask);
        }
        image->pixels[(size_t)j * size + i] = Byte(p.a, 0.5f) << 24 | Byte(p.r, 0.5f) << 16 | Byte(p.g, 0.5f) << 8 | Byte(p.b, 0.5f);
    }
    return image;
}
