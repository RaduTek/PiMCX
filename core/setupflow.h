/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// setupflow.h - the program's own screens, from the first start to the settings: decides which
// page is shown. The platform tells what happens (Event) and does the work (SetupDevice).
//
#ifndef PIMCX_SETUPFLOW_H
#define PIMCX_SETUPFLOW_H

#include <stdlib.h>                     // before C++ headers, see AGENTS.md
#include <string>
#include "netpages.h"

enum SoundOutput { SOUND_AUTOMATIC, SOUND_JACK, SOUND_HDMI, SOUND_FIXED };      // FIXED: there is no choice

struct SetupSettings
{
    SoundOutput output;
    bool menuSounds;
    bool autoConnect;           // when the program starts
    bool skipKeys;              // Rewind and Fast forward skip 10 s back and 30 s forward
    bool graphics;              // OpenGL ES
    int lines;                  // of Media Center's picture: 1080, 720, 480; others are not offered, but kept
};

enum SetupAction
{
    DO_CONNECT, DO_DISCONNECT,  // later EVENT_ENDED, if it was connecting or connected
    DO_PAIR, DO_KEEP_PC,        // waits for a new PC; no longer, the old one stays
    DO_FORGET,                  // the PC, and waits for a new one
    DO_RESTART, DO_POWER_OFF, DO_EXIT,
    DO_TEST_REMOTE, DO_END_TEST // EVENT_BUTTON for every button; they do nothing else
};

// Called by the thread of SetupFlow; nothing may take long
class SetupDevice
{
public:
    virtual ~SetupDevice() {}
    virtual NetworkDevice *Network() = 0;
    virtual SetupSettings Settings() = 0;
    virtual void SetSettings(const SetupSettings &settings) = 0;       // at once, and for the next start
    virtual std::string Pc() = 0;                       // name of the known one, or its address; empty: none
    virtual std::string About() = 0;                    // lines
    virtual std::string Screen() = 0;                   // resolution
    virtual bool CanExit() = 0;                         // to a desktop
    virtual void Do(SetupAction action) = 0;
};

enum SetupEvent
{
    EVENT_START,                // first of all
    EVENT_NO_IDENTITY,          // device.ini and its certificate are missing
    EVENT_NO_NETWORK,           // for pairing
    EVENT_NETWORK,              // it is back, or another one
    EVENT_KEY,                  // text: to be typed on the PC; empty: paired
    EVENT_CREDENTIALS,          // the PC has sent them: DO_CONNECT is possible
    EVENT_PHASE,                // of connecting; code: ConnectPhase
    EVENT_ENDED,                // code: SetupEnd; text for the user if END_OTHER
    EVENT_BUTTON                // text: name; code: 1 if it is Back
};

enum ConnectPhase
{
    PHASE_NETWORK,              // no address yet
    PHASE_PC,
    PHASE_SIGN_IN,              // the PC has answered
    PHASE_MEDIA_CENTER          // it starts there
};

enum SetupEnd
{
    END_NO_ANSWER,              // the PC cannot be reached
    END_LOST,                   // while it was used
    END_REFUSED,                // the PC does not accept the credentials
    END_CLOSED,                 // by the user
    END_OTHER
};

class SetupFlow
{
public:
    SetupFlow(UiText *text, SetupDevice *device);

    void Event(SetupEvent event, const std::string &text, int code);
    void Key(UiKey key);
    bool Char(char c);                                  // false: nothing is entered now
    bool Tick(unsigned long ms);                        // instead of Ui::Tick; also every second when nothing moves

    Ui ui;

private:
    enum Page { NO_PAGE, NO_IDENTITY, WELCOME, PAIRING, CONNECTING, FAILED, HOME, SETTINGS, REMOTE };
    enum Question { NO_QUESTION, FORGET, RESTART, POWER_OFF };

    void Chosen(int id);
    void ChosenSetting(int id);
    void Answer(int id);
    void Ask(Question question);
    void Connect();
    void Home(int direction);                           // or WELCOME
    void Pair(int direction);
    void ShowNoIdentity();
    void ShowWelcome(int direction);
    void ShowPairing(int direction);
    void ShowConnecting(int direction);
    void ShowFailed();
    void ShowHome(int direction);
    void ShowSettings(int direction, int tab, int focus);
    void ShowRemote(int direction);
    std::string NetworkState();

    SetupDevice *m_device;
    NetworkPages m_network;
    Page m_page, m_before;                              // m_before: SETTINGS or REMOTE
    Question m_question;
    bool m_noIdentity, m_noNetwork, m_paired, m_again, m_closed;
    bool m_wizard, m_first;                             // connecting: after pairing or a failure; for the first time
    ConnectPhase m_phase;
    std::string m_key, m_reason, m_button, m_state;
    SetupEnd m_end;
    unsigned long m_now, m_touched, m_polled;
    int m_back;
};

#endif
