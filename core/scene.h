/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// scene.h - Media Center's user interface as a tree of visuals ([MS-RRSP2]),
// with its animations, as a list of items to draw, or drawn in software
//
// Splash feeds it with messages. Not thread-safe: the caller must not draw
// while Splash::Receive runs.
//
#ifndef PIMCX_SCENE_H
#define PIMCX_SCENE_H

#include <stddef.h>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "raster.h"
#include "splash.h"

struct SceneObject;
struct SceneVisual;
struct SceneMatrix;
struct SceneAnimation;
struct SceneGradient;

struct ScenePool
{
    unsigned long callback, context;        // who wants to know the video's size
    bool video;                             // not for the RDP desktop
};

// Runs work(context, 0 .. parts - 1) in any order, on several processors if
// there are any, and returns when all of it is done
class SceneWorkers
{
public:
    virtual ~SceneWorkers() {}
    virtual int Count() const = 0;          // how many parts can run at the same time
    virtual void Run(void (*work)(void *context, int part), void *context, int parts) = 0;
};

class Scene : public SplashSink
{
public:
    Scene();
    virtual ~Scene();
    // host: gets the replies (through splash) and log lines
    void Init(Splash *splash, SplashHost *host);
    void SetWorkers(SceneWorkers *workers) { m_workers = workers; }     // NULL: none

    // SplashSink
    virtual void OnCreate(unsigned long id, const std::string &name);
    virtual void OnDestroy(unsigned long id);
    virtual void OnMessage(const std::string &name, long number, unsigned long subject, const SplashArgs &args);
    virtual void OnImage(const SplashArgs &args, std::string &data);

    // Moves the animations to the given time (any clock in milliseconds).
    // True if one is still running, so that another frame is needed.
    bool Tick(unsigned long ms);
    // Draws what has changed since the last call into the frame, which must
    // still hold the last picture. Returns the changed area (empty: nothing).
    // all: draws everything, for a new frame buffer.
    RasterRect Draw(RasterFrame *frame, bool all);

    // For another renderer, instead of Draw: makes the list of what to draw, from back to
    // front, for a screen of this size. False: it is the same as the last time.
    bool Layout(int width, int height);
    const std::vector<RasterItem> &ItemList() const { return m_items; }
    unsigned long Background() const { return m_background; }       // 0xAARRGGBB, behind all items
    void Render(RasterFrame *frame);        // all of that list in software, for comparison

    // A video of this size plays below the frame, and its surface is transparent; 0, 0: none
    // any more. Media Center draws nothing for a video before it knows the size.
    void SetVideo(int width, int height);
    // Where the last frame shows it, which can be partly outside of the frame, and
    // which part of the video belongs there. False: nowhere.
    bool VideoArea(RasterRect *area, RasterRect *source) const
        { *area = m_videoArea; *source = m_videoSource; return !m_videoArea.Empty(); }

    void SetOverlay(RasterOverlay *overlay) { m_overlay = overlay; }  // asked for every frame; NULL: none

    // The tree as text, for diagnosis: what is drawn, where, and what hides it
    std::string Describe() const;

    size_t Visuals() const;
    size_t Playing() const { return m_playing.size(); }
    size_t ImageBytes() const { return m_imageBytes; }
    size_t Items() const { return m_items.size(); }     // drawn in the last frame

private:
    Scene(const Scene &);
    void operator=(const Scene &);

    SceneObject *Find(unsigned long id, int type) const;
    void Clear();
    void Unknown(const std::string &name, long number);
    void VisualMessage(SceneVisual *v, long number, const SplashArgs &args);
    void AnimationMessage(SceneAnimation *a, long number, const SplashArgs &args);
    void GradientMessage(SceneGradient *g, long number, const SplashArgs &args);
    void CursorMessage(long number, const SplashArgs &args);
    void TellVideo(unsigned long id);
    void Play(SceneAnimation *a);
    void Stop(SceneAnimation *a, long command, float progress);
    void Apply(SceneAnimation *a, float seconds);
    void Describe(const SceneVisual *v, int depth, std::string *text) const;
    void MakeItems(int width, int height);
    RasterItem &NewItem();
    void DrawAreas(RasterFrame *frame, const std::vector<RasterRect> &areas);
    void Collect(const SceneVisual *v, const SceneMatrix &parent, float alpha,
        std::vector<RasterGradient> *gradients, int depth, bool same);

    Splash *m_splash;
    SplashHost *m_host;
    SceneWorkers *m_workers;
    RasterOverlay *m_overlay;
    std::map<unsigned long, SceneObject *> m_objects;
    std::vector<SceneAnimation *> m_playing;
    std::vector<RasterItem> m_items, m_last;
    std::vector<RasterScratch> m_scratch;   // for every band
    std::vector<std::pair<const SceneObject *, RasterGradient> > m_pushed;  // while collecting
    std::set<std::pair<std::string, long> > m_unknown;
    std::vector<unsigned long> m_cursorVisuals, m_cursorShow, m_cursorHide;
    SceneVisual *m_root;
    RasterRect m_screen, m_videoArea, m_videoSource;
    int m_videoWidth, m_videoHeight;        // 0: no video
    std::map<unsigned long, ScenePool> m_pools;     // for videos, by ID
    float m_eye;                            // distance of the viewer, 1 = half the height of the screen
    unsigned long m_background, m_drawnBackground, m_now;
    size_t m_imageBytes;
    size_t m_used;                          // while collecting: valid part of m_items
    RasterItem m_whole;
    std::vector<RasterItem> m_extra;        // of the overlay
    bool m_all;                             // nothing of the frame before can be used
    bool m_overlaid;                        // m_items has some of the overlay
    unsigned long m_frame, m_blocked;       // while collecting: number of what others depend on
};

#endif
