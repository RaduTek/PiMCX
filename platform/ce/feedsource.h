/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// feedsource.h - DirectShow source filter for the streams of a MediaFeed, one pin
// for each. It cannot seek: the graph is stopped, the feed sent elsewhere, and the
// graph started again; its time then starts at 0.
//
#ifndef PIMCX_FEEDSOURCE_H
#define PIMCX_FEEDSOURCE_H

#include "../shared/mediafeed.h"

struct IBaseFilter;
struct IPin;
class FeedFilter;

class FeedSource
{
public:
    FeedSource() : m_filter(NULL) {}
    ~FeedSource() { Release(); }
    bool Create(MediaFeed *feed);           // it has to live longer than the graph
    void Release();                         // after the graph
    IBaseFilter *Filter() const;
    IPin *Pin(int i) const;
    // Time since the start, without pauses. False: the graph does not run.
    bool Elapsed(unsigned long *ms) const;
    unsigned long Dropped() const;          // frames that are larger than the buffers

private:
    FeedFilter *m_filter;
};

#endif
