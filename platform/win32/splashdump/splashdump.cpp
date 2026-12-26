/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// splashdump.cpp - runs a recording of the splash channel (pimcx.splash)
// through core\splash and prints what it holds, or draws it
//
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <string>
#include <stdlib.h>
#include <vector>
#include <windows.h>
#include "../../../core/scene.h"
#include "../../../core/sounds.h"

#define WIDTH       1280
#define HEIGHT      720
#define FRAME_MS    33

static double Milliseconds()
{
    LARGE_INTEGER now, frequency;

    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    return now.QuadPart * 1000.0 / frequency.QuadPart;
}

static void SaveBitmap(const std::string &path, const RasterFrame &frame)
{
    BITMAPFILEHEADER file = { 0 };
    BITMAPINFOHEADER info = { 0 };
    FILE *f = fopen(path.c_str(), "wb");

    if (f == NULL) return;
    file.bfType = 0x4D42;
    file.bfOffBits = sizeof(file) + sizeof(info);
    file.bfSize = file.bfOffBits + frame.width * frame.height * 4;
    info.biSize = sizeof(info);
    info.biWidth = frame.width;
    info.biHeight = -frame.height;
    info.biPlanes = 1;
    info.biBitCount = 32;
    fwrite(&file, 1, sizeof(file), f);
    fwrite(&info, 1, sizeof(info), f);
    fwrite(frame.pixels, 4, (size_t)frame.width * frame.height, f);
    fclose(f);
}

static void SaveText(const std::string &path, const std::string &text)
{
    FILE *f = fopen(path.c_str(), "wb");

    if (f == NULL) return;
    fwrite(text.data(), 1, text.size(), f);
    fclose(f);
}

// Draws the scene at the pace of the recording and saves the picture and the tree now and then
class Player
{
public:
    Player(const std::string &folder, unsigned long every)
        : m_folder(folder), m_every(every), m_next(0), m_saved(0), m_frames(0), m_drawn(0), m_total(0), m_worst(0),
          m_worstAt(0), m_different(0)
    {
        m_pixels.resize(WIDTH * HEIGHT);
        m_check.resize(WIDTH * HEIGHT);
        m_frame.pixels = &m_pixels[0];
        m_frame.width = m_frame.stride = WIDTH;
        m_frame.height = HEIGHT;
    }
    Scene scene;

    void Advance(unsigned long ms)
    {
        if (m_next == 0) m_next = ms;
        for (; m_next <= ms; m_next += FRAME_MS) {
            double start = Milliseconds(), took;
            RasterRect changed;
            scene.Tick(m_next);
            changed = scene.Draw(&m_frame, m_frames == 0);
            took = Milliseconds() - start;
            m_frames++;
            if (!changed.Empty()) {
                m_drawn++;
                m_total += took;
            }
            if (took > m_worst) {
                m_worst = took;
                m_worstAt = m_next;
            }
            if (m_next / m_every != m_saved) {
                char name[32];
                RasterFrame full = m_frame;
                m_saved = m_next / m_every;
                sprintf(name, "\\%06lu.bmp", m_next);
                SaveBitmap(m_folder + name, m_frame);
                sprintf(name, "\\%06lu.txt", m_next);
                SaveText(m_folder + name, scene.Describe());
                // The picture made of changes has to be the same as a new one
                full.pixels = &m_check[0];
                scene.Draw(&full, true);
                if (m_check != m_pixels) m_different++;
            }
        }
    }
    void Print()
    {
        printf("%lu frames, %lu with changes, %.2f ms on average, %.2f ms at most (at %.3f s); %u visuals, %u playing, "
            "%u KB of images; %lu saved pictures differ from a full redraw\n", m_frames, m_drawn,
            m_drawn != 0 ? m_total / m_drawn : 0, m_worst, m_worstAt / 1000.0, (unsigned)scene.Visuals(),
            (unsigned)scene.Playing(), (unsigned)(scene.ImageBytes() / 1024), m_different);
    }
    bool Bad() const { return m_different != 0; }

private:
    std::string m_folder;
    unsigned long m_every, m_next, m_saved, m_frames, m_drawn;
    double m_total, m_worst;
    unsigned long m_worstAt, m_different;
    std::vector<unsigned int> m_pixels, m_check;
    RasterFrame m_frame;
};

class Printer : public SplashHost
{
public:
    unsigned long ms, sent;

    Printer() : ms(0), sent(0) {}
    void SendSplash(const std::string &) { sent++; }
    void OnSplashLog(const std::string &text) { printf("%9.3f %s\n", ms / 1000.0, text.c_str()); }
};

// Prints the sounds and saves each different one as a WAV file
class Listener : public SoundHost
{
public:
    Listener(const Printer *printer, const std::string &folder) : m_printer(printer), m_folder(folder) {}
    void OnPlaySound(const SoundFormat &format, const std::string &samples)
    {
        size_t i;

        for (i = 0; i < m_known.size() && m_known[i] != samples; i++) ;
        printf("%9.3f sound %u, %lu channels, %lu Hz, %u bytes\n", m_printer->ms / 1000.0, (unsigned)i,
            format.channels, format.rate, (unsigned)samples.size());
        if (i < m_known.size()) return;
        m_known.push_back(samples);
        if (!m_folder.empty()) Save(i, format, samples);
    }

private:
    void Save(size_t number, const SoundFormat &format, const std::string &samples)
    {
        unsigned long header[11] = { 0x46464952, 36 + (unsigned long)samples.size(), 0x45564157, 0x20746D66, 16,
            1 | (format.channels << 16), format.rate, format.rate * format.channels * 2,
            (format.channels * 2) | (16 << 16), 0x61746164, (unsigned long)samples.size() };
        char name[32];

        sprintf(name, "\\sound%u.wav", (unsigned)number);
        SaveText(m_folder + name, std::string((const char *)header, sizeof(header)) + samples);
    }

    const Printer *m_printer;
    std::string m_folder;
    std::vector<std::string> m_known;
};

int main(int argc, char **argv)
{
    Splash::Counts::const_iterator it;
    Printer host;
    Splash splash;
    unsigned long header[2], bytes = 0;
    std::string data;
    Player *player = NULL;
    Sounds sounds;
    FILE *f;
    bool bad;

    if (argc < 2 || (f = fopen(argv[1], "rb")) == NULL) {
        printf("usage: splashdump file.splash [folder for pictures [milliseconds between them]]\n");
        return 2;
    }
    Listener listener(&host, argc > 2 ? argv[2] : "");
    sounds.Init(&listener, &host);
    splash.Init(&host, true);
    splash.SetSink(&sounds);
    if (argc > 2) {
        player = new Player(argv[2], argc > 3 ? atol(argv[3]) : 1000);
        player->scene.Init(&splash, &host);
        splash.SetSink(&player->scene, &sounds);
    }
    while (fread(header, 1, 8, f) == 8 && header[1] < 0x10000000) {
        data.resize(header[1]);
        if (data.empty()) continue;
        if (fread(&data[0], 1, data.size(), f) != data.size()) {
            printf("the recording ends inside a record\n");
            break;
        }
        host.ms = header[0];
        if (player != NULL && splash.Connected()) player->Advance(header[0]);
        bytes += header[1];
        splash.Receive((const unsigned char *)data.data(), data.size());
    }
    fclose(f);
    printf("%lu bytes, %lu buffers, %lu messages, %u objects, %u bytes of data, %lu replies\n", bytes,
        splash.Buffers(), splash.Messages(), (unsigned)splash.Objects(), (unsigned)splash.DataBytes(), host.sent);
    for (it = splash.MessageCounts().begin(); it != splash.MessageCounts().end(); ++it)
        printf("%8lu x %s %ld\n", it->second, it->first.first.c_str(), it->first.second);
    bad = splash.HasFailed();
    if (player != NULL) {
        player->Print();
        bad = bad || player->Bad();
        delete player;
    }
    return bad ? 1 : 0;
}
