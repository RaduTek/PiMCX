/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// scene.cpp - tree of visuals and animations, see scene.h
//
#define _CRT_SECURE_NO_DEPRECATE 1
#define _CRT_SECURE_NO_WARNINGS
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include "scene.h"

#pragma optimize("t", on)                   // see raster.cpp

using std::string;
using std::vector;

#define CLASS_PREFIX    "Splash::Rendering::"
#define MAX_TREE        200                 // depth
#define MAX_SIDE        4096                // of an image
#define MAX_KEYFRAMES   1000
#define MAX_AREAS       8                   // changed areas that are drawn separately
#define FORMAT_ARGB32   0x00208888
#define FORMAT_RGB32    0x00200888
#define BANDS               3                // per thread that draws
#define MIN_BAND            16              // rows
#define ALL                 -1.0f           // width or height: of the whole visual or image

enum { VISUAL = 1, BUILDER, GRADIENT, SURFACE, ANIMATION };

// Destroying an ID does not end an object that the scene still uses: a visual
// keeps the surfaces it draws, a running animation its visual
struct SceneVisual;

struct SceneObject
{
    SceneObject(int t) : type(t), refs(1), id(0) {}
    virtual ~SceneObject() {}
    void AddRef() { refs++; }
    void Release() { if (--refs == 0) delete this; }
    void TouchUsers();

    int type;
    long refs;
    unsigned long id;
    vector<SceneVisual *> users;            // surface, gradient: the visuals that draw it, once for every time
};

struct SceneGradient : SceneObject
{
    struct Stop { float value, position; long relative; };

    SceneGradient() : SceneObject(GRADIENT), offset(0), vertical(false)
    {
        mask[0] = mask[1] = mask[2] = 0;
        mask[3] = 1;
    }

    vector<Stop> stops;
    float offset;
    float mask[4];                          // how much it changes red, green, blue, alpha
    bool vertical;
};

struct SceneSurface : SceneObject
{
    SceneSurface(size_t *bytes) : SceneObject(SURFACE), image(NULL), video(false), playback(false), empty(0xFF000000u), total(bytes) {}
    ~SceneSurface() { Set(NULL); }
    void Set(RasterImage *i)
    {
        if (image != NULL) {
            *total -= (size_t)image->width * image->height * 4;
            image->Release();
        }
        image = i;
        if (i != NULL) *total += (size_t)i->width * i->height * 4;
    }

    RasterImage *image;
    bool video;                             // of a video pool: the desktop or
    bool playback;                          // a video
    unsigned long empty;                    // colour while there is no video
    size_t *total;
};

struct SceneOperation
{
    SceneOperation() : object(NULL), x(0), y(0), width(0), height(0), srcX(0), srcY(0), srcWidth(0),
        srcHeight(0), grid(false), color(0), stack(0) {}

    SceneObject *object;                    // surface, gradient, or NULL: solid rectangle
    float x, y, width, height, srcX, srcY, srcWidth, srcHeight;
    bool grid;                              // srcX, srcWidth, srcY, srcHeight are the
    unsigned long color;                    // left, right, top and bottom border
    int stack;                              // gradient: 1 push, -1 pop, 0 for this visual
};

struct SceneBuilder : SceneObject
{
    SceneBuilder(int t = BUILDER) : SceneObject(t) {}
    ~SceneBuilder() { Empty(); }
    void Empty()
    {
        size_t i;
        for (i = 0; i < operations.size(); i++) if (operations[i].object != NULL) operations[i].object->Release();
        operations.clear();
    }

    vector<SceneOperation> operations;
};

// Position in space: m[row][3] is the movement. x goes right, y down and z
// away from the viewer.
struct SceneMatrix
{
    SceneMatrix() { memset(m, 0, sizeof(m)); m[0][0] = m[1][1] = m[2][2] = 1; }
    SceneMatrix Times(const SceneMatrix &inner) const       // inner is applied first
    {
        SceneMatrix r;
        int i, k;
        for (i = 0; i < 3; i++) {
            for (k = 0; k < 4; k++) r.m[i][k] = m[i][0] * inner.m[0][k] + m[i][1] * inner.m[1][k] + m[i][2] * inner.m[2][k];
            r.m[i][3] += m[i][3];
        }
        return r;
    }
    // The same for an inner one that only scales and moves
    SceneMatrix Times(float sx, float sy, float sz, float x, float y, float z) const
    {
        SceneMatrix r;
        for (int i = 0; i < 3; i++) {
            r.m[i][0] = m[i][0] * sx;
            r.m[i][1] = m[i][1] * sy;
            r.m[i][2] = m[i][2] * sz;
            r.m[i][3] = m[i][0] * x + m[i][1] * y + m[i][2] * z + m[i][3];
        }
        return r;
    }

    float m[3][4];
};

struct SceneVisual : SceneBuilder
{
    SceneVisual() : SceneBuilder(VISUAL), parent(NULL), x(0), y(0), z(0), width(0), height(0), scaleX(1),
        scaleY(1), scaleZ(1), centerX(0), centerY(0), offsetX(0), offsetY(0), offsetZ(0), alpha(1), layer(0),
        visible(true), sorted(false), changed(true), dirty(true), kept(0), keptStart(0), keptCount(0)
    {
        rotation[0] = rotation[1] = rotation[2] = 0;
        rotation[3] = 1;
        color[0] = color[1] = color[2] = color[3] = 1;
    }
    ~SceneVisual()
    {
        Orphan();
        SetContent(NULL);
    }
    // It looks different now, and with it a part of all that it is in
    void Touch()
    {
        changed = true;
        for (SceneVisual *v = this; v != NULL; v = v->parent) v->dirty = true;
    }
    // Takes the operations out of the builder
    void SetContent(SceneBuilder *builder)
    {
        size_t i;
        for (i = 0; i < operations.size(); i++) {
            if (operations[i].object == NULL) continue;
            vector<SceneVisual *> &list = operations[i].object->users;
            list.erase(std::find(list.begin(), list.end(), this));
        }
        Empty();
        if (builder != NULL) operations.swap(builder->operations);
        for (i = 0; i < operations.size(); i++)
            if (operations[i].object != NULL) operations[i].object->users.push_back(this);
        Touch();
    }
    void Detach()
    {
        SceneVisual *old = parent;
        if (old == NULL) return;
        parent = NULL;
        old->sorted = false;
        old->Touch();
        old->children.erase(std::find(old->children.begin(), old->children.end(), this));
        Release();
    }
    void Orphan()
    {
        size_t i;
        for (i = 0; i < children.size(); i++) {
            children[i]->parent = NULL;
            children[i]->Release();
        }
        children.clear();
        sorted = false;
        Touch();
    }
    // From back to front, by layer
    const vector<SceneVisual *> &Order() const
    {
        size_t i;
        if (!sorted) {
            sorted = true;
            order.clear();
            for (i = 1; i < children.size() && children[i]->layer == children[0]->layer; i++) {}
            if (i < children.size()) {
                order = children;
                std::stable_sort(order.begin(), order.end(), Behind);
            }
        }
        return order.empty() ? children : order;
    }
    static bool Behind(const SceneVisual *a, const SceneVisual *b) { return a->layer < b->layer; }

    SceneVisual *parent;
    vector<SceneVisual *> children;         // in the same layer from back to front
    float x, y, z, width, height, scaleX, scaleY, scaleZ;
    float centerX, centerY;                 // centre of scaling and rotation: part of
    float offsetX, offsetY, offsetZ;        // the size, plus pixels
    float rotation[4];                      // radians, then the axis; around z: clockwise
    float color[4];                         // red, green, blue, alpha
    float alpha;
    unsigned long layer;
    bool visible;
    mutable bool sorted;                    // order is valid; empty: as children
    mutable vector<SceneVisual *> order;
    // For Collect: what has not changed is taken from the list of the frame before
    mutable bool changed;                   // this visual, not only something in it
    mutable bool dirty;                     // this visual or something in it
    mutable unsigned long kept;             // frame that has its items at keptStart; 0: none
    mutable size_t keptStart, keptCount;
};

void SceneObject::TouchUsers()
{
    for (size_t i = 0; i < users.size(); i++) users[i]->Touch();
}

enum { LINEAR, SINE, COSINE, SCURVE, EXPONENTIAL, LOGARITHMIC, EASEIN, EASEOUT, BEZIER };

struct SceneKeyframe
{
    SceneKeyframe() : time(0), curve(LINEAR), weight(1), handle(0), relative(0)
    {
        memset(value, 0, sizeof(value));
    }

    float time;                             // seconds
    int curve;                              // from here to the next keyframe
    float weight, handle;
    int relative;                           // to the value at the start: 1 added, 2 multiplied, 3 the same
    float value[4];
};

struct SceneAnimation : SceneObject
{
    SceneAnimation() : SceneObject(ANIMATION), target(NULL), property(0), next(NULL), repeats(0), command(0),
        callback(0), context(0), playing(false), started(false), start(0) {}
    ~SceneAnimation()
    {
        if (target != NULL) target->Release();
        if (next != NULL) next->Release();
    }

    SceneObject *target;                    // visual or gradient
    long property;                          // number of the AnimationManager message
    SceneAnimation *next;                   // starts when this one is complete
    vector<SceneKeyframe> keys;             // by index, in any order
    vector<SceneKeyframe> run;              // while playing: by time, with absolute values
    long repeats;                           // -1: for ever
    long command;                           // when stopped: 0 stay, 1 to the start, 2 to the end
    unsigned long callback, context;
    bool playing, started;
    unsigned long start;
};

static unsigned long ToBits(float f)
{
    unsigned int bits;

    memcpy(&bits, &f, 4);
    return bits;
}

static void FromColor(unsigned long color, float *rgba)
{
    rgba[0] = ((color >> 16) & 255) / 255.0f;
    rgba[1] = ((color >> 8) & 255) / 255.0f;
    rgba[2] = (color & 255) / 255.0f;
    rgba[3] = ((color >> 24) & 255) / 255.0f;
}

// Angle and axis. Turning around the opposite axis is turning the other way,
// so there is one form for both, or animations could not go from one to the other.
static void ReadRotation(const SplashArgs &args, size_t pos, float *rotation)
{
    double length;
    int i;

    for (i = 0; i < 3; i++) rotation[1 + i] = args.Float(pos + i * 4);
    rotation[0] = args.Float(pos + 12);
    length = sqrt((double)rotation[1] * rotation[1] + (double)rotation[2] * rotation[2] + (double)rotation[3] * rotation[3]);
    if (length < 1e-6) {
        rotation[0] = 0;
        rotation[3] = 1;
        length = 1;
    }
    i = rotation[3] != 0 ? 3 : rotation[1] != 0 ? 1 : 2;
    if (rotation[i] < 0) {
        length = -length;
        rotation[0] = -rotation[0];
    }
    for (i = 1; i < 4; i++) rotation[i] = (float)(rotation[i] / length);
}

Scene::Scene()
    : m_splash(NULL), m_host(NULL), m_workers(NULL), m_overlay(NULL), m_root(NULL), m_eye(4), m_background(0xFF000000u), m_drawnBackground(0), m_now(0),
      m_videoWidth(0), m_videoHeight(0), m_imageBytes(0), m_used(0), m_all(true), m_overlaid(false), m_frame(1), m_blocked(0)
{
}

Scene::~Scene()
{
    Clear();
}

void Scene::Clear()
{
    std::map<unsigned long, SceneObject *>::iterator it;
    size_t i;

    // The tree holds references in one direction only, but take it apart first
    for (it = m_objects.begin(); it != m_objects.end(); ++it)
        if (it->second->type == VISUAL) static_cast<SceneVisual *>(it->second)->Orphan();
    for (i = 0; i < m_playing.size(); i++) m_playing[i]->Release();
    m_playing.clear();
    for (it = m_objects.begin(); it != m_objects.end(); ++it) {
        if (it->second->type == ANIMATION) {
            SceneAnimation *a = static_cast<SceneAnimation *>(it->second);
            if (a->next != NULL) a->next->Release();    // could be a ring
            a->next = NULL;
        }
    }
    for (it = m_objects.begin(); it != m_objects.end(); ++it) it->second->Release();
    m_objects.clear();
    if (m_root != NULL) m_root->Release();
    m_root = NULL;
    m_all = true;
    m_items.clear();
    m_last.clear();
}

void Scene::Init(Splash *splash, SplashHost *host)
{
    Clear();
    m_splash = splash;
    m_host = host;
    m_unknown.clear();
    m_pools.clear();
    m_cursorVisuals.clear();
    m_cursorShow.clear();
    m_cursorHide.clear();
    m_background = 0xFF000000u;
}

SceneObject *Scene::Find(unsigned long id, int type) const
{
    std::map<unsigned long, SceneObject *>::const_iterator it = m_objects.find(id);

    return it == m_objects.end() || it->second->type != type ? NULL : it->second;
}

size_t Scene::Visuals() const
{
    std::map<unsigned long, SceneObject *>::const_iterator it;
    size_t n = 0;

    for (it = m_objects.begin(); it != m_objects.end(); ++it) if (it->second->type == VISUAL) n++;
    return n;
}

void Scene::Unknown(const string &name, long number)
{
    char text[24];
    int i = 0;
    long v = number < 0 ? 0 : number;

    if (!m_unknown.insert(std::make_pair(name, number)).second) return;
    do text[i++] = (char)('0' + v % 10); while ((v /= 10) != 0 && i < 20);
    text[i] = 0;
    std::reverse(text, text + i);
    m_host->OnSplashLog("not drawn: " + name + " " + text);
}

void Scene::OnCreate(unsigned long id, const string &name)
{
    SceneObject *object;

    if (name == CLASS_PREFIX "Visual") object = new SceneVisual;
    else if (name == CLASS_PREFIX "RenderBuilder") object = new SceneBuilder;
    else if (name == CLASS_PREFIX "Gradient") object = new SceneGradient;
    else if (name == CLASS_PREFIX "Surface") object = new SceneSurface(&m_imageBytes);
    else if (name == CLASS_PREFIX "Animation") object = new SceneAnimation;
    else return;
    OnDestroy(id);
    object->id = id;
    m_objects[id] = object;
}

void Scene::OnDestroy(unsigned long id)
{
    std::map<unsigned long, SceneObject *>::iterator it = m_objects.find(id);
    SceneObject *object;

    m_pools.erase(id);
    if (it == m_objects.end()) return;
    object = it->second;
    m_objects.erase(it);
    if (object->type == VISUAL) {
        // Media Center destroys pages without taking them out of the tree first
        static_cast<SceneVisual *>(object)->Detach();
        static_cast<SceneVisual *>(object)->Orphan();
    }
    object->Release();
}

void Scene::OnImage(const SplashArgs &args, string &data)
{
    // surface, buffer, size with border, original size, bytes per row, format, position
    SceneSurface *surface = static_cast<SceneSurface *>(Find(args.Get(0), SURFACE));
    unsigned long width = args.Get(8), height = args.Get(12), stride = args.Get(24), format = args.Get(28);
    RasterImage *image;
    const unsigned char *p;
    unsigned long x, y;
    unsigned int a, r, g, b;
    bool big = args.BigEndian();

    if (surface == NULL) return;
    if (width == 0 || height == 0 || width > MAX_SIDE || height > MAX_SIDE || stride < width * 4 ||
        stride > MAX_SIDE * 16 || data.size() < stride * (height - 1) + width * 4 ||
        (format != FORMAT_ARGB32 && format != FORMAT_RGB32)) {
        m_host->OnSplashLog("ERROR image of unknown format");
        return;
    }
    if (args.Get(32) != 0 || args.Get(36) != 0) m_host->OnSplashLog("not drawn: position of an image in its surface");
    image = new RasterImage;
    image->width = (int)width;
    image->height = (int)height;
    image->opaque = true;
    image->movable = true;
    image->pixels.Take(data);                                       // and convert them in place
    for (y = 0; y < height; y++) {
        unsigned int *out = &image->pixels[y * width];
        p = (const unsigned char *)&image->pixels[0] + y * stride;  // never behind out
        for (x = 0; x < width; x++, p += 4) {
            // 0xAARRGGBB in the byte order of the messages; not premultiplied
            b = p[big ? 3 : 0];
            g = p[big ? 2 : 1];
            r = p[big ? 1 : 2];
            a = format == FORMAT_RGB32 ? 255 : p[big ? 0 : 3];
            if (a != 255) {
                image->opaque = false;
                b = (b * a + 127) / 255;
                g = (g * a + 127) / 255;
                r = (r * a + 127) / 255;
            }
            out[x] = (a << 24) | (r << 16) | (g << 8) | b;
        }
    }
    image->pixels.Cut(width * height);
    surface->Set(image);
    surface->TouchUsers();
}

void Scene::OnMessage(const string &name, long number, unsigned long subject, const SplashArgs &args)
{
    std::map<unsigned long, SceneObject *>::iterator it = m_objects.find(subject);
    SceneBuilder *builder;
    SceneOperation op;
    SceneObject *target;
    SceneAnimation *animation;

    if (it != m_objects.end()) {
        switch (it->second->type) {
        case VISUAL:
            VisualMessage(static_cast<SceneVisual *>(it->second), number, args);
            return;
        case ANIMATION:
            AnimationMessage(static_cast<SceneAnimation *>(it->second), number, args);
            return;
        case GRADIENT:
            GradientMessage(static_cast<SceneGradient *>(it->second), number, args);
            return;
        case BUILDER:
            if (number == 0) static_cast<SceneBuilder *>(it->second)->Empty();
            return;
        case SURFACE:
            if (number > 1) {
                if (number != 4 && number != 11) Unknown(name, number);     // MarkContentValid, SetStorageSize
                return;
            }
            // 0 DrawGrid: builder, borders, target; 1 Draw: builder, source, target
            builder = static_cast<SceneBuilder *>(Find(args.Get(0), BUILDER));
            if (builder == NULL) return;
            op.object = it->second;
            op.object->AddRef();
            op.grid = number == 0;
            op.srcX = args.Float(4);
            op.srcY = args.Float(op.grid ? 12 : 8);
            op.srcWidth = args.Float(op.grid ? 8 : 12);
            op.srcHeight = args.Float(16);
            op.x = args.Float(20);
            op.y = args.Float(24);
            op.width = args.Float(28);
            op.height = args.Float(32);
            builder->operations.push_back(op);
            return;
        }
    }
    if (name == CLASS_PREFIX "Xenon::XeDevice") {
        if (number == 4) {      // DrawSolid: builder, colour, rectangle
            builder = static_cast<SceneBuilder *>(Find(args.Get(0), BUILDER));
            if (builder == NULL) return;
            op.color = args.Get(4);
            op.x = args.Float(8);
            op.y = args.Float(12);
            op.width = args.Float(16);
            op.height = args.Float(20);
            builder->operations.push_back(op);
        } else if (number == 7) {       // CreateVideoPool: callback, its context, pool
            ScenePool pool;
            pool.callback = args.Get(0);
            pool.context = args.Get(4);
            pool.video = false;
            m_pools[args.Get(8)] = pool;
        } else if (number == 2 || number == 3 || number == 13) Unknown(name, number);
    } else if (name == CLASS_PREFIX "DynamicSurfaceFactory") {
        if (number != 1) return;        // CreateVideoInstance: number, context, device, surface, pool
        m_all = true;
        target = Find(args.Get(12), SURFACE);
        if (target != NULL) static_cast<SceneSurface *>(target)->playback = true;
        if (m_pools.find(args.Get(16)) == m_pools.end()) return;
        m_pools[args.Get(16)].video = true;
        if (m_videoWidth != 0) TellVideo(args.Get(16));
    } else if (name == CLASS_PREFIX "AnimationManager") {
        if (number < 3 || number > 10) return;
        target = Find(args.Get(0), number < 5 ? GRADIENT : VISUAL);
        animation = static_cast<SceneAnimation *>(Find(args.Get(4), ANIMATION));
        if (target == NULL || animation == NULL || animation->target != NULL) return;
        target->AddRef();
        animation->target = target;
        animation->property = number;
    } else if (name == CLASS_PREFIX "Xenon::HostWindow") {
        m_all = true;
        if (number == 0) m_background = args.Get(0);
        else if (number == 1) {     // SetPerspectiveSettings: nearest plane, eye
            m_eye = (float)fabs(args.Float(4));
            if (m_eye < 0.5f) m_eye = 0.5f;
        }
        else if (number == 8) {
            target = Find(args.Get(0), VISUAL);
            if (target != NULL) target->AddRef();
            if (m_root != NULL) m_root->Release();
            m_root = static_cast<SceneVisual *>(target);
        } else if (number == 7) Unknown(name, number);
    } else if (name == CLASS_PREFIX "VideoPool") {
        m_all = true;
        if (number == 1) {
            target = Find(args.Get(0), SURFACE);
            if (target != NULL) static_cast<SceneSurface *>(target)->video = true;
        } else if (number == 0) Unknown(name, number);
    } else if (name == CLASS_PREFIX "SurfacePool") {
        if (number == 0) Unknown(name, number);
    } else if (name == CLASS_PREFIX "WaitCursor") {
        CursorMessage(number, args);
    } else if (name == CLASS_PREFIX "Line") {
        Unknown(name, number);
    }
}

void Scene::CursorMessage(long number, const SplashArgs &args)
{
    vector<unsigned long> *list = number == 2 ? &m_cursorVisuals : number == 3 ? &m_cursorShow : &m_cursorHide;
    SceneObject *object;
    size_t i;

    if (number >= 2 && number <= 4) {
        *list = args.List(0);
        return;
    }
    if (number > 1) return;
    list = number == 0 ? &m_cursorShow : &m_cursorHide;
    for (i = 0; i < m_cursorVisuals.size() && number == 0; i++) {
        object = Find(m_cursorVisuals[i], VISUAL);
        if (object == NULL) continue;
        static_cast<SceneVisual *>(object)->visible = true;
        static_cast<SceneVisual *>(object)->Touch();
    }
    // The animations of the other direction would work against these
    for (i = 0; i < (number == 0 ? m_cursorHide : m_cursorShow).size(); i++) {
        object = Find((number == 0 ? m_cursorHide : m_cursorShow)[i], ANIMATION);
        if (object != NULL) Stop(static_cast<SceneAnimation *>(object), 0, 0);
    }
    for (i = 0; i < list->size(); i++) {
        object = Find((*list)[i], ANIMATION);
        if (object != NULL) Play(static_cast<SceneAnimation *>(object));
    }
}

void Scene::VisualMessage(SceneVisual *v, long number, const SplashArgs &args)
{
    SceneVisual *parent, *sibling, *up;
    vector<SceneVisual *>::iterator at;
    unsigned long color;
    long order;

    if (number != 0) v->Touch();
    switch (number) {
    case 0:         // ChangeDataBits: only for the application
    case 26:        // Create
        break;
    case 1:         // ChangeParent: parent, sibling, order
        parent = static_cast<SceneVisual *>(Find(args.Get(0), VISUAL));
        sibling = static_cast<SceneVisual *>(Find(args.Get(4), VISUAL));
        order = (long)args.Get(8);
        for (up = parent; up != NULL; up = up->parent) if (up == v) return;     // no loops
        v->Detach();
        if (parent == NULL) break;
        at = parent->children.end();
        if (order == 4) at = parent->children.begin();
        else if (order == 1 || order == 2) {
            at = std::find(parent->children.begin(), parent->children.end(), sibling);
            if (at != parent->children.end() && order == 1) ++at;
        }
        parent->children.insert(at, v);
        parent->sorted = false;
        parent->Touch();
        v->parent = parent;
        v->AddRef();
        break;
    case 4:
        color = args.Get(0);
        FromColor(color, v->color);
        break;
    case 6:
        v->alpha = args.Byte(0) / 255.0f;
        break;
    case 8:
        v->layer = args.Get(0);
        if (v->parent != NULL) {
            v->parent->sorted = false;
            v->parent->Touch();
        }
        break;
    case 10:        // SetRotation: axis, angle
        ReadRotation(args, 0, v->rotation);
        break;
    case 12:
        v->centerX = args.Float(0);
        v->centerY = args.Float(4);
        break;
    case 14:
        v->offsetX = args.Float(0);
        v->offsetY = args.Float(4);
        v->offsetZ = args.Float(8);
        break;
    case 16:
        v->scaleX = args.Float(0);
        v->scaleY = args.Float(4);
        v->scaleZ = args.Float(8);
        break;
    case 18:
        v->width = args.Float(0);
        v->height = args.Float(4);
        break;
    case 20:
        v->x = args.Float(0);
        v->y = args.Float(4);
        v->z = args.Float(8);
        break;
    case 23:        // SetContent: takes the operations out of the builder
        v->SetContent(static_cast<SceneBuilder *>(Find(args.Get(0), BUILDER)));
        break;
    case 24:
        v->visible = args.Get(0) != 0;
        break;
    default:
        Unknown(CLASS_PREFIX "Visual", number);
    }
}

void Scene::GradientMessage(SceneGradient *g, long number, const SplashArgs &args)
{
    SceneBuilder *builder;
    SceneGradient::Stop stop;
    SceneOperation op;

    if (number > 2) g->TouchUsers();
    switch (number) {
    case 0:         // Pop: ends Push, usually in another visual
    case 1:         // Push: for everything that is drawn from here on
    case 2:         // Draw: for the rest of the visual and its children
        builder = static_cast<SceneBuilder *>(Find(args.Get(0), BUILDER));
        if (builder == NULL) break;
        op.object = g;
        op.stack = number == 1 ? 1 : number == 0 ? -1 : 0;
        g->AddRef();
        builder->operations.push_back(op);
        break;
    case 3:
        g->stops.clear();
        break;
    case 4:
        stop.value = args.Float(0);
        stop.position = args.Float(4);
        stop.relative = (long)args.Get(8);
        g->stops.push_back(stop);
        if (stop.relative > 1) Unknown(CLASS_PREFIX "Gradient relative to something else", stop.relative);
        break;
    case 5:
        g->offset = args.Float(0);
        break;
    case 7:         // SetColorMask
        FromColor(args.Get(0), g->mask);
        break;
    case 9:
        g->vertical = args.Get(0) != 0;
        break;
    default:
        Unknown(CLASS_PREFIX "Gradient", number);
    }
}

void Scene::AnimationMessage(SceneAnimation *a, long number, const SplashArgs &args)
{
    SceneKeyframe none, *key = &none;
    SceneAnimation *next;
    unsigned long index = args.Get(0), color;
    int i;

    if (number == 23) {     // AddKeyframe: index, time
        none.time = args.Float(4);
        if (index <= a->keys.size() && a->keys.size() < MAX_KEYFRAMES)
            a->keys.insert(a->keys.begin() + index, none);
        return;
    }
    if (index < a->keys.size()) key = &a->keys[index];
    if (number >= 1 && number <= 9) {
        static const int curves[] = { LINEAR, EASEOUT, EASEIN, BEZIER, COSINE, SINE, SCURVE, LOGARITHMIC, LINEAR,
            EXPONENTIAL };
        key->curve = curves[number];
        key->weight = args.Float(4);
        key->handle = args.Float(8);
        return;
    }
    switch (number) {
    case 0:         // AddCompletionLink
        next = static_cast<SceneAnimation *>(Find(index, ANIMATION));
        if (next != NULL) next->AddRef();
        if (a->next != NULL) a->next->Release();
        a->next = next;
        break;
    case 11:        // SetRotation: axis, angle
        ReadRotation(args, 4, key->value);
        break;
    case 10:        // SetDynamicRotation, ...ARGBColor: the value at the start
    case 13:
        key->relative = 3;
        break;
    case 14:        // SetDynamic...: relative to the value at the start
    case 17:
    case 19:
        key->relative = args.Get(4) != 0 ? 2 : 1;
        break;
    case 15:        // SetARGBColor, SetRGBColor
    case 16:
        color = args.Get(4);
        FromColor(number == 15 ? color : color | 0xFF000000u, key->value);
        break;
    case 18:        // SetVector3, SetFloat
        for (i = 0; i < 3; i++) key->value[i] = args.Float(4 + i * 4);
        break;
    case 20:
        key->value[0] = args.Float(4);
        break;
    case 21:
        if (a->callback == args.Get(0)) a->callback = 0;
        break;
    case 22:        // AddCallback: object, context
        a->callback = args.Get(0);
        a->context = args.Get(4);
        break;
    case 24:
        Stop(a, (long)args.Get(0), -1);
        break;
    case 25:        // not in the specification; ends animations that repeat for ever
        Stop(a, a->command, -1);
        break;
    case 26:
        Play(a);
        break;
    case 27:
        a->command = (long)args.Get(0);
        break;
    case 31:        // number of repeats; the specification says 30
        a->repeats = args.Get(0) == 0xFFFFFFFFu ? -1 : (long)args.Get(0);
        break;
    default:
        Unknown(CLASS_PREFIX "Animation", number);
    }
}

static int Current(const SceneAnimation *a, float *value)
{
    const SceneVisual *v = static_cast<const SceneVisual *>(a->target);

    switch (a->property) {
    case 3: memcpy(value, static_cast<const SceneGradient *>(a->target)->mask, 4 * sizeof(float)); return 4;
    case 4: value[0] = static_cast<const SceneGradient *>(a->target)->offset; return 1;
    case 5: memcpy(value, v->rotation, sizeof(v->rotation)); return 4;
    case 6: value[0] = v->width; value[1] = v->height; return 2;
    case 7: value[0] = v->scaleX; value[1] = v->scaleY; value[2] = v->scaleZ; return 3;
    case 8: value[0] = v->x; value[1] = v->y; value[2] = v->z; return 3;
    case 9: memcpy(value, v->color, sizeof(v->color)); return 4;
    case 10: value[0] = v->alpha; return 1;
    }
    return 0;
}

static bool Sooner(const SceneKeyframe &a, const SceneKeyframe &b)
{
    return a.time < b.time;
}

void Scene::Play(SceneAnimation *a)
{
    float now[4] = { 0, 0, 0, 0 };
    size_t i;
    int k;

    if (a->target == NULL || a->keys.empty()) return;
    Current(a, now);
    a->run = a->keys;
    for (i = 0; i < a->run.size(); i++) {
        SceneKeyframe &key = a->run[i];
        for (k = 0; k < 4; k++) {
            if (key.relative == 1) key.value[k] += now[k];
            else if (key.relative == 2) key.value[k] *= now[k];
            else if (key.relative == 3) key.value[k] = now[k];
        }
    }
    std::stable_sort(a->run.begin(), a->run.end(), Sooner);
    a->started = false;                     // the clock starts with the next frame
    if (a->playing) return;
    a->playing = true;
    a->AddRef();
    m_playing.push_back(a);
}

// progress: 0..1, or -1 to compute it
void Scene::Stop(SceneAnimation *a, long command, float progress)
{
    vector<SceneAnimation *>::iterator at;
    float length;

    if (!a->playing) return;
    length = a->run.back().time;
    if (progress < 0) {
        progress = a->started && length > 0 ? (float)(m_now - a->start) / 1000 / length : 0;
        if (progress > 1) progress = 1;
    }
    if (command == 1) Apply(a, 0);
    else if (command == 2) Apply(a, length);
    a->playing = false;
    if (a->callback != 0)       // LocalAnimationCallback_OnComplete
        m_splash->Reply(a->context, a->callback, 0, a->id, ToBits(progress));
    at = std::find(m_playing.begin(), m_playing.end(), a);
    m_playing.erase(at);
    a->Release();
}

// How far between two keyframes the value is at time t (both 0..1). The
// specification only names the curves, so their exact shape is assumed.
static float Curve(const SceneKeyframe &k, float t)
{
    const double half = 1.57079632679;
    double w = k.weight, x = t, low, high, h;

    if (t <= 0 || t >= 1) return t;
    switch (k.curve) {
    case SINE: return (float)sin(x * half);
    case COSINE: return (float)(1 - cos(x * half));
    case SCURVE:
        if (fabs(w) < 0.01) return t;
        low = 1 / (1 + exp(6 * w * 0.5));
        high = 1 - low;
        return (float)((1 / (1 + exp(-6 * w * (x - 0.5))) - low) / (high - low));
    case EXPONENTIAL:
        if (fabs(w) < 0.01) return t;
        return (float)((exp(w * x) - 1) / (exp(w) - 1));
    case LOGARITHMIC:
        if (fabs(w) < 0.01) return t;
        return (float)(log(1 + x * (exp(w) - 1)) / w);
    case EASEOUT:               // slow start up to the handle, then linear
    case EASEIN:                // linear up to the handle, then a slow end
        h = k.handle;
        if (h <= 0 || h >= 1) return t;
        if (k.curve == EASEIN) {
            h = 1 - h;
            x = 1 - x;
        }
        low = x < h ? x * x / (2 * h) : x - h / 2;      // the same speed at the handle
        low /= 1 - h / 2;
        return (float)(k.curve == EASEIN ? 1 - low : low);
    case BEZIER:
        return (float)(3 * (1 - x) * (1 - x) * x * w + 3 * (1 - x) * x * x * k.handle + x * x * x);
    }
    return t;
}

void Scene::Apply(SceneAnimation *a, float seconds)
{
    SceneVisual *v = static_cast<SceneVisual *>(a->target);
    const vector<SceneKeyframe> &keys = a->run;
    float value[4], before[4], t;
    size_t i = 0;
    int k, count = Current(a, before);

    while (i + 1 < keys.size() && seconds >= keys[i + 1].time) i++;
    memcpy(value, keys[i].value, sizeof(value));
    if (i + 1 < keys.size() && seconds > keys[i].time) {
        t = Curve(keys[i], (seconds - keys[i].time) / (keys[i + 1].time - keys[i].time));
        // Without an angle the axis says nothing: take the other one's
        if (a->property == 5 && value[0] == 0) memcpy(value + 1, keys[i + 1].value + 1, 3 * sizeof(float));
        for (k = 0; k < 4; k++) {
            if (a->property == 5 && k > 0 && keys[i + 1].value[0] == 0) break;
            value[k] += (keys[i + 1].value[k] - value[k]) * t;
        }
    }
    if (memcmp(value, before, count * sizeof(float)) == 0) return;      // a pause between two movements
    if (a->property == 3 || a->property == 4) a->target->TouchUsers();
    else v->Touch();
    switch (a->property) {
    case 3: memcpy(static_cast<SceneGradient *>(a->target)->mask, value, sizeof(value)); break;
    case 4: static_cast<SceneGradient *>(a->target)->offset = value[0]; break;
    case 5: memcpy(v->rotation, value, sizeof(value)); break;
    case 6: v->width = value[0]; v->height = value[1]; break;
    case 7: v->scaleX = value[0]; v->scaleY = value[1]; v->scaleZ = value[2]; break;
    case 8: v->x = value[0]; v->y = value[1]; v->z = value[2]; break;
    case 9: memcpy(v->color, value, sizeof(value)); break;
    case 10: v->alpha = value[0]; break;
    }
}

bool Scene::Tick(unsigned long ms)
{
    vector<SceneAnimation *> playing = m_playing;
    SceneAnimation *a, *next;
    SceneObject *object;
    float seconds, length;
    bool hiding = false, wasHiding = false;
    size_t i;
    unsigned long plays;

    m_now = ms;
    for (i = 0; i < m_cursorHide.size(); i++) {
        object = Find(m_cursorHide[i], ANIMATION);
        if (object != NULL && static_cast<SceneAnimation *>(object)->playing) wasHiding = true;
    }
    for (i = 0; i < playing.size(); i++) playing[i]->AddRef();
    for (i = 0; i < playing.size(); i++) {
        a = playing[i];
        if (a->playing) {
            if (!a->started) {
                a->started = true;
                a->start = ms;
            }
            seconds = (float)(ms - a->start) / 1000;
            length = a->run.back().time;
            plays = length > 0 ? (unsigned long)(seconds / length) : 1;
            if (a->repeats < 0 && length <= 0) {
                Apply(a, 0);                    // nothing moves
            } else if (a->repeats >= 0 && plays > (unsigned long)a->repeats) {
                Apply(a, length);
                Stop(a, a->command, 1);
                next = a->next;
                if (next != NULL) Play(next);
            } else {
                Apply(a, seconds - plays * length);
            }
        }
    }
    for (i = 0; i < playing.size(); i++) playing[i]->Release();

    // The wait cursor disappears when its last animation is over
    for (i = 0; i < m_cursorHide.size(); i++) {
        object = Find(m_cursorHide[i], ANIMATION);
        if (object != NULL && static_cast<SceneAnimation *>(object)->playing) hiding = true;
    }
    for (i = 0; i < m_cursorVisuals.size() && wasHiding && !hiding; i++) {
        object = Find(m_cursorVisuals[i], VISUAL);
        if (object == NULL) continue;
        static_cast<SceneVisual *>(object)->visible = false;
        static_cast<SceneVisual *>(object)->Touch();
    }
    return !m_playing.empty();
}

static unsigned long ToColor(const float *c)
{
    unsigned long v = 0;
    int i, k;

    for (i = 0; i < 4; i++) {
        k = (int)(c[(i + 3) % 4] * 255 + 0.5f);     // alpha comes first
        v = (v << 8) | (unsigned long)(k < 0 ? 0 : k > 255 ? 255 : k);
    }
    return v;
}

static unsigned long Multiply(unsigned long a, unsigned long b)
{
    unsigned long v = 0;
    int i;

    for (i = 24; i >= 0; i -= 8) v = (v << 8) | (((a >> i) & 255) * ((b >> i) & 255) + 127) / 255;
    return v;
}

// The plane of a visual as the viewer sees it. What is at depth 0 keeps its
// place and size. False if all of it is at or behind the viewer.
static bool Project(const SceneMatrix &space, const RasterRect &screen, float eye, RasterMatrix *flat)
{
    // The specification has no unit for the eye. Half the height of the screen
    // is the usual one for a field of view, but this is an assumption.
    double distance = eye * screen.bottom / 2, x = screen.right / 2.0, y = screen.bottom / 2.0, w;
    const float (*m)[4] = space.m;

    *flat = RasterMatrix(m[0][0], m[1][0], m[0][1], m[1][1], m[0][3], m[1][3]);
    if (m[2][0] == 0 && m[2][1] == 0 && m[2][3] == 0) return true;
    w = 1 + m[2][3] / distance;
    if (w < 0.01) return false;
    flat->g = (float)(m[2][0] / distance / w);
    flat->h = (float)(m[2][1] / distance / w);
    flat->a = (float)((m[0][0] + x * m[2][0] / distance) / w);
    flat->b = (float)((m[1][0] + y * m[2][0] / distance) / w);
    flat->c = (float)((m[0][1] + x * m[2][1] / distance) / w);
    flat->d = (float)((m[1][1] + y * m[2][1] / distance) / w);
    flat->e = (float)((m[0][3] + x * m[2][3] / distance) / w);
    flat->f = (float)((m[1][3] + y * m[2][3] / distance) / w);
    return true;
}

// A new item at the end. Those of an earlier picture are used again with their memory.
RasterItem &Scene::NewItem()
{
    if (m_used < m_items.size()) m_items[m_used].Reset();
    else m_items.push_back(RasterItem());
    return m_items[m_used++];
}

// Adds what a visual and its children draw to m_items, from back to front.
// same: nothing has changed in what it is in since the frame before
void Scene::Collect(const SceneVisual *v, const SceneMatrix &parent, float alpha, vector<RasterGradient> *gradients,
    int depth, bool same)
{
    size_t i, k, before = gradients->size(), start = m_used;
    unsigned long blocked = m_blocked;
    bool plain = m_pushed.empty();
    RasterMatrix matrix, inverse;
    SceneMatrix space;
    float cx, cy, c, s, low, high;
    const float *axis = v->rotation + 1;
    bool hidden, seen;

    alpha *= v->alpha;
    if (!v->visible || alpha <= 0.001f || depth > MAX_TREE) return;
    if (v->changed) same = false;
    if (same && !v->dirty && plain && v->kept == m_frame - 1) {
        for (i = 0; i < v->keptCount; i++) {
            const RasterItem &old = m_last[v->keptStart + i];
            if (m_used < m_items.size()) m_items[m_used] = old;
            else m_items.push_back(old);
            m_used++;
        }
        v->kept = m_frame;
        v->keptStart = start;
        return;
    }
    v->changed = v->dirty = false;
    cx = v->width * v->centerX + v->offsetX;
    cy = v->height * v->centerY + v->offsetY;
    if (v->rotation[0] == 0) {
        space = parent.Times(v->scaleX, v->scaleY, v->scaleZ, v->x + cx - v->scaleX * cx, v->y + cy - v->scaleY * cy,
            v->z + v->offsetZ - v->scaleZ * v->offsetZ);
    } else {
        c = (float)cos(v->rotation[0]);
        s = (float)sin(v->rotation[0]);
        space.m[0][0] = (c + axis[0] * axis[0] * (1 - c)) * v->scaleX;
        space.m[1][0] = (axis[0] * axis[1] * (1 - c) + axis[2] * s) * v->scaleX;
        space.m[2][0] = (axis[0] * axis[2] * (1 - c) - axis[1] * s) * v->scaleX;
        space.m[0][1] = (axis[0] * axis[1] * (1 - c) - axis[2] * s) * v->scaleY;
        space.m[1][1] = (c + axis[1] * axis[1] * (1 - c)) * v->scaleY;
        space.m[2][1] = (axis[1] * axis[2] * (1 - c) + axis[0] * s) * v->scaleY;
        space.m[0][2] = (axis[0] * axis[2] * (1 - c) + axis[1] * s) * v->scaleZ;
        space.m[1][2] = (axis[1] * axis[2] * (1 - c) - axis[0] * s) * v->scaleZ;
        space.m[2][2] = (c + axis[2] * axis[2] * (1 - c)) * v->scaleZ;
        space.m[0][3] = v->x + cx - (space.m[0][0] * cx + space.m[0][1] * cy + space.m[0][2] * v->offsetZ);
        space.m[1][3] = v->y + cy - (space.m[1][0] * cx + space.m[1][1] * cy + space.m[1][2] * v->offsetZ);
        space.m[2][3] = v->z + v->offsetZ - (space.m[2][0] * cx + space.m[2][1] * cy + space.m[2][2] * v->offsetZ);
        space = parent.Times(space);
    }
    seen = Project(space, m_screen, m_eye, &matrix);

    for (i = 0; i < v->operations.size(); i++) {
        const SceneOperation &op = v->operations[i];
        if (op.object != NULL && op.object->type == GRADIENT) {
            const SceneGradient *g = static_cast<const SceneGradient *>(op.object);
            RasterGradient fade;
            RasterGradient::Point point;
            if (op.stack != 0) m_blocked++;             // others depend on it
            if (op.stack < 0) {
                for (k = m_pushed.size(); k-- > 0; ) if (m_pushed[k].first == g) m_pushed.erase(m_pushed.begin() + k);
                continue;
            }
            if (g->stops.empty() || !matrix.Invert(&inverse)) continue;
            fade.p = inverse.g;
            fade.q = inverse.h;
            fade.r = inverse.i;
            fade.u = (g->vertical ? inverse.b : inverse.a) - g->offset * fade.p;
            fade.v = (g->vertical ? inverse.d : inverse.c) - g->offset * fade.q;
            fade.w = (g->vertical ? inverse.f : inverse.e) - g->offset * fade.r;
            for (k = 0; k < g->stops.size(); k++) {
                point.position = g->stops[k].position;
                if (g->stops[k].relative == 1) point.position += g->vertical ? v->height : v->width;
                point.value = g->stops[k].value;
                fade.points.Insert(point);
            }
            if (g->stops.size() > RasterGradient::Points::MAX) Unknown(CLASS_PREFIX "Gradient with many stops", 0);
            // The mask weakens the effect: 0 = none. Red stands for all colours.
            for (int part = 0; part < 2; part++) {
                float strength = g->mask[part == 0 ? 3 : 0];
                RasterGradient one = fade;
                if (strength <= 0) continue;
                for (k = 0; k < one.points.size(); k++) one.points[k].value = 1 - strength * (1 - one.points[k].value);
                one.darken = part == 1;
                if (op.stack != 0) m_pushed.push_back(std::make_pair(op.object, one));
                else gradients->push_back(one);
            }
            continue;
        }
        if (!seen) continue;
        RasterItem &item = NewItem();
        item.matrix = matrix;
        item.x = op.x;
        item.y = op.y;
        item.width = op.width == ALL ? v->width : op.width;
        item.height = op.height == ALL ? v->height : op.height;
        item.color = ToColor(v->color);
        item.alpha = (float)RasterFloor(alpha * 256 + 0.5f) / 256;    // smaller steps are not visible
        item.Prepare(m_screen);
        if (item.bounds.Empty()) {
            m_used--;
            continue;
        }
        hidden = false;
        for (k = 0; k < gradients->size() + m_pushed.size() && !hidden; k++) {
            const RasterGradient &fade = k < gradients->size() ? (*gradients)[k] : m_pushed[k - gradients->size()].second;
            // Most fades are at the edges of something much larger
            fade.Range(item.bounds, &low, &high);
            if (high <= 0 && !fade.darken) hidden = true;
            else if (low < 1) item.gradients.push_back(fade);
        }
        if (hidden) {
            m_used--;
            continue;
        }
        if (op.object == NULL) {
            item.color = Multiply(item.color, op.color);
        } else {
            const SceneSurface *surface = static_cast<const SceneSurface *>(op.object);
            if (surface->video) {
                m_blocked++;                            // m_videoArea
                item.hole = surface->playback && m_videoWidth != 0;
                if (item.hole) {
                    const RasterRect &b = item.bounds;
                    float sw = op.srcWidth == ALL ? m_videoWidth - op.srcX : op.srcWidth;
                    float sh = op.srcHeight == ALL ? m_videoHeight - op.srcY : op.srcHeight;
                    m_videoArea = !matrix.Straight() ? b : RasterRect(
                        (int)floor(matrix.a * item.x + matrix.e + 0.5f), (int)floor(matrix.d * item.y + matrix.f + 0.5f),
                        (int)floor(matrix.a * (item.x + item.width) + matrix.e + 0.5f),
                        (int)floor(matrix.d * (item.y + item.height) + matrix.f + 0.5f));
                    m_videoSource = RasterRect((int)(op.srcX + 0.5f), (int)(op.srcY + 0.5f),
                        (int)(op.srcX + sw + 0.5f), (int)(op.srcY + sh + 0.5f));
                    m_videoSource.Clip(RasterRect(0, 0, m_videoWidth, m_videoHeight));
                }
                item.color = Multiply(item.color, surface->empty);
            }
            else if (surface->image == NULL) {
                m_used--;
                continue;
            } else {
                item.SetImage(surface->image);
                item.srcX = op.srcX;
                item.srcY = op.srcY;
                item.srcWidth = op.srcWidth == ALL ? surface->image->width - op.srcX : op.srcWidth;
                item.srcHeight = op.srcHeight == ALL ? surface->image->height - op.srcY : op.srcHeight;
                if (op.grid) {
                    // Corners keep their size, the rest is stretched
                    float iw = (float)surface->image->width, ih = (float)surface->image->height;
                    float w = item.width, h = item.height, left = op.srcX, right = op.srcWidth, top = op.srcY;
                    float bottom = op.srcHeight, sx[4], sy[4], dx[4], dy[4], f;
                    int gx, gy;
                    m_whole = item;
                    m_used--;
                    if (left + right > iw || top + bottom > ih) {
                        Unknown(CLASS_PREFIX "Surface with borders larger than the image", 0);
                        continue;
                    }
                    f = left + right > w && left + right > 0 ? w / (left + right) : 1;
                    sx[0] = 0; sx[1] = left; sx[2] = iw - right; sx[3] = iw;
                    dx[0] = 0; dx[1] = left * f; dx[2] = w - right * f; dx[3] = w;
                    f = top + bottom > h && top + bottom > 0 ? h / (top + bottom) : 1;
                    sy[0] = 0; sy[1] = top; sy[2] = ih - bottom; sy[3] = ih;
                    dy[0] = 0; dy[1] = top * f; dy[2] = h - bottom * f; dy[3] = h;
                    for (gy = 0; gy < 3; gy++) for (gx = 0; gx < 3; gx++) {
                        if (dx[gx + 1] - dx[gx] <= 0 || dy[gy + 1] - dy[gy] <= 0 || sx[gx + 1] - sx[gx] <= 0 ||
                            sy[gy + 1] - sy[gy] <= 0) continue;
                        RasterItem &part = NewItem();
                        part = m_whole;
                        part.srcX = sx[gx];
                        part.srcWidth = sx[gx + 1] - sx[gx];
                        part.srcY = sy[gy];
                        part.srcHeight = sy[gy + 1] - sy[gy];
                        part.x = op.x + dx[gx];
                        part.width = dx[gx + 1] - dx[gx];
                        part.y = op.y + dy[gy];
                        part.height = dy[gy + 1] - dy[gy];
                        part.Prepare(m_screen);
                        if (part.bounds.Empty()) m_used--;
                    }
                    m_whole.SetImage(NULL);
                    continue;
                }
                item.PrepareImage(m_screen);
                if (item.bounds.Empty()) m_used--;
            }
        }
    }

    if (!v->children.empty()) {
        const vector<SceneVisual *> &children = v->Order();
        for (i = 0; i < children.size(); i++) {
            Collect(children[i], space, alpha, gradients, depth + 1, same);
        }
    }
    gradients->resize(before);
    v->kept = plain && m_blocked == blocked ? m_frame : 0;
    v->keptStart = start;
    v->keptCount = m_used - start;
}

static void AddArea(vector<RasterRect> *areas, RasterRect r)
{
    size_t i;

    if (r.Empty()) return;
    for (i = 0; i < areas->size(); ) {
        RasterRect common = (*areas)[i];
        common.Clip(r);
        if (common.Empty() && areas->size() < MAX_AREAS) {
            i++;
            continue;
        }
        r.Add((*areas)[i]);
        areas->erase(areas->begin() + i);
        i = 0;
    }
    areas->push_back(r);
}

struct SceneBand
{
    RasterFrame *frame;
    const vector<RasterItem> *items;
    size_t first;
    RasterRect area;
    int rows;                               // per band
    bool fill;
    unsigned int background;
    RasterScratch *scratch;                 // for every band
};

static void DrawBand(void *context, int part)
{
    const SceneBand &b = *(const SceneBand *)context;
    RasterRect r = b.area;
    size_t i;

    r.top += part * b.rows;
    if (r.top + b.rows < r.bottom) r.bottom = r.top + b.rows;
    if (b.fill) RasterFill(b.frame, r, b.background);
    for (i = b.first; i < b.items->size(); i++) RasterDraw(b.frame, r, (*b.items)[i], &b.scratch[part]);
}

// LocalVideoPoolCallback_OnInputChanged, which the specification does not have
// (docs/protocol.md): pool, size, shape, frames per second as a fraction, format
void Scene::TellVideo(unsigned long id)
{
    const ScenePool &pool = m_pools[id];
    unsigned long args[8] = { 0 };
    bool playing = m_videoWidth != 0;

    if (pool.callback == 0) return;
    args[0] = id;
    args[1] = m_videoWidth;
    args[2] = m_videoHeight;
    args[3] = playing ? m_videoWidth : 1;
    args[4] = playing ? m_videoHeight : 1;
    args[6] = 1;                            // Media Center does not use these three
    m_splash->Reply(pool.context, pool.callback, 1, args, 8);
    m_host->OnSplashLog(playing ? "told Media Center the size of the video" : "told Media Center that the video is gone");
}

void Scene::SetVideo(int width, int height)
{
    std::map<unsigned long, ScenePool>::iterator it;

    if (width <= 0 || height <= 0) width = height = 0;
    if (width == m_videoWidth && height == m_videoHeight) return;
    m_videoWidth = width;
    m_videoHeight = height;
    for (it = m_pools.begin(); it != m_pools.end(); ++it) if (it->second.video) TellVideo(it->first);
}

// The list before goes to m_last
void Scene::MakeItems(int width, int height)
{
    RasterRect screen(0, 0, width, height);
    vector<RasterGradient> gradients;
    size_t i, n;

    if (!(m_screen == screen)) m_all = true;
    m_last.swap(m_items);
    m_used = 0;
    m_frame++;
    m_screen = screen;
    m_pushed.clear();
    m_videoArea = m_videoSource = RasterRect();
    if (m_root != NULL) Collect(m_root, SceneMatrix(), 1, &gradients, 0, !m_all);
    m_all = false;
    m_items.resize(m_used);
    if (m_overlay != NULL) m_overlay->Add(&m_items, width, height);
    m_overlaid = m_items.size() > m_used;
    n = m_used;                             // the overlay's
    for (i = n; i < m_items.size(); i++) {
        m_items[i].Prepare(screen);
        if (m_items[i].bounds.Empty()) continue;
        if (n != i) m_items[n] = m_items[i];
        n++;
    }
    m_items.resize(n);
}

bool Scene::Layout(int width, int height)
{
    bool same;

    // Nothing has happened: no need to look at every object
    if (!m_all && (m_root == NULL || !m_root->dirty) && m_screen == RasterRect(0, 0, width, height)) {
        m_extra.clear();
        if (m_overlay != NULL) m_overlay->Add(&m_extra, width, height);
        if (m_extra.empty() && !m_overlaid) return false;
    }
    MakeItems(width, height);
    same = m_background == m_drawnBackground && m_items == m_last;
    m_drawnBackground = m_background;
    return !same;                           // m_last stays: the next picture uses its memory again
}

void Scene::Render(RasterFrame *frame)
{
    DrawAreas(frame, vector<RasterRect>(1, RasterRect(0, 0, frame->width, frame->height)));
}

RasterRect Scene::Draw(RasterFrame *frame, bool all)
{
    RasterRect screen(0, 0, frame->width, frame->height), changed;
    vector<RasterRect> areas;
    size_t i, first, n, m;

    MakeItems(frame->width, frame->height);
    if (all || m_background != m_drawnBackground) AddArea(&areas, screen);
    else {
        // Skip what is the same at the start and at the end, compare the rest in order
        for (first = 0; first < m_items.size() && first < m_last.size(); first++)
            if (!(m_items[first] == m_last[first])) break;
        n = m_items.size();
        m = m_last.size();
        while (n > first && m > first && m_items[n - 1] == m_last[m - 1]) {
            n--;
            m--;
        }
        for (i = first; i < n || i < m; i++) {
            if (n == m && m_items[i] == m_last[i]) continue;
            if (i < m) AddArea(&areas, m_last[i].bounds);
            if (i < n) AddArea(&areas, m_items[i].bounds);
        }
    }
    m_drawnBackground = m_background;
    DrawAreas(frame, areas);
    for (i = 0; i < areas.size(); i++) changed.Add(areas[i]);
    m_last.clear();
    return changed;
}

void Scene::DrawAreas(RasterFrame *frame, const vector<RasterRect> &areas)
{
    size_t i, k, first;
    SceneBand band;
    int height, parts;

    if (m_scratch.empty()) m_scratch.resize(1);
    for (i = 0; i < m_items.size(); i++) {
        for (k = 0; k < areas.size(); k++) {
            RasterRect common = areas[k];
            common.Clip(m_items[i].bounds);
            if (common.Empty()) continue;
            RasterPrepare(m_items[i], &m_scratch[0]);
            break;
        }
    }
    band.frame = frame;
    band.items = &m_items;
    band.background = (unsigned int)m_background;
    for (k = 0; k < areas.size(); k++) {
        // Nothing behind the last item that hides everything needs drawing
        for (first = m_items.size(); first > 0; first--) if (m_items[first - 1].Covers(areas[k])) break;
        band.fill = first == 0;
        band.first = first == 0 ? 0 : first - 1;
        band.area = areas[k];
        height = areas[k].bottom - areas[k].top;
        band.rows = height;
        if (m_workers != NULL && m_workers->Count() > 1) {
            // More bands than threads, because some have more to draw
            band.rows = height / (m_workers->Count() * BANDS) + 1;
            if (band.rows < MIN_BAND) band.rows = MIN_BAND;
        }
        parts = (height + band.rows - 1) / band.rows;
        if (m_scratch.size() < (size_t)parts) m_scratch.resize(parts);
        band.scratch = &m_scratch[0];
        if (parts > 1) m_workers->Run(DrawBand, &band, parts);
        else DrawBand(&band, 0);
    }
}

string Scene::Describe() const
{
    string text;

    if (m_root != NULL) Describe(m_root, 0, &text);
    return text;
}

void Scene::Describe(const SceneVisual *v, int depth, string *text) const
{
    static const char *properties[] = { "", "", "", "mask", "offset", "angle", "size", "scale", "position", "color", "alpha" };
    char line[320];
    size_t i, k;

    if (depth > MAX_TREE) return;
    sprintf(line, "%08lX at %g,%g size %g,%g scale %g,%g angle %g around %g,%g,%g alpha %g color %08lX layer %lu%s", v->id, v->x, v->y,
        v->width, v->height, v->scaleX, v->scaleY, v->rotation[0], v->rotation[1], v->rotation[2], v->rotation[3], v->alpha, ToColor(v->color), v->layer,
        v->visible ? "" : " HIDDEN");
    text->append(depth * 2, ' ');
    *text += line;
    for (i = 0; i < m_playing.size(); i++) {
        if (m_playing[i]->target != v) continue;
        sprintf(line, " animated %s", properties[m_playing[i]->property]);
        *text += line;
    }
    for (i = 0; i < v->operations.size(); i++) {
        const SceneOperation &op = v->operations[i];
        if (op.object == NULL) sprintf(line, "; solid %08lX", op.color);
        else if (op.object->type == SURFACE) {
            const SceneSurface *s = static_cast<const SceneSurface *>(op.object);
            sprintf(line, "; %s %dx%d", s->video ? "video" : op.grid ? "grid" : "image",
                s->image != NULL ? s->image->width : 0, s->image != NULL ? s->image->height : 0);
        } else {
            const SceneGradient *g = static_cast<const SceneGradient *>(op.object);
            sprintf(line, "; %s fade offset %g mask %08lX", g->vertical ? "vertical" : "horizontal", g->offset,
                ToColor(g->mask));
            *text += line;
            for (k = 0; k < g->stops.size(); k++) {
                sprintf(line, " %g@%s%g", g->stops[k].value, g->stops[k].relative == 1 ? "end+" : "", g->stops[k].position);
                *text += line;
            }
            continue;
        }
        *text += line;
    }
    *text += "\n";
    for (i = 0; i < v->children.size(); i++) Describe(v->children[i], depth + 1, text);
}
