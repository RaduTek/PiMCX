/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// setupflow.cpp - which page follows which, see setupflow.h
//
#include "setupflow.h"

using std::string;

#define RETRY_LOST_MS   5000            // without a key press
#define RETRY_MS        30000
#define POLL_MS         2000            // the state of the network in the settings

enum {
    ID_NEXT = 1, ID_BACK, ID_SETTINGS, ID_CANCEL, ID_YES, ID_NO,
    ID_CONNECT, ID_AUTO_CONNECT, ID_PAIR, ID_FORGET,
    ID_SOUND_AUTO, ID_SOUND_HDMI, ID_SOUND_JACK, ID_MENU_SOUNDS, ID_GRAPHICS, ID_1080, ID_720, ID_480, ID_WIND, ID_SKIP, ID_TEST_REMOTE,
    ID_RESTART, ID_POWER_OFF, ID_EXIT,
    ID_TABS = 100
};

enum { TAB_EXTENDER, TAB_NETWORK, TAB_SOUND, TAB_PICTURE, TAB_REMOTE, TAB_ABOUT, TAB_POWER };

SetupFlow::SetupFlow(UiText *text, SetupDevice *device)
    : ui(text), m_device(device), m_network(&ui, device->Network()), m_page(NO_PAGE), m_before(NO_PAGE), m_question(NO_QUESTION),
      m_noIdentity(false), m_noNetwork(false), m_paired(false), m_again(false), m_closed(false),
      m_wizard(false), m_first(false), m_phase(PHASE_PC), m_end(END_OTHER),
      m_now(0), m_touched(0), m_polled(0), m_back(0)
{
}

//------------------------------------------------------------------------------
// Pages

void SetupFlow::ShowNoIdentity()
{
    UiPage p(UI_WIZARD, "Setup", "Prepare the SD card on your PC first");

    p.symbol = UI_WARNING;
    p.AddBody("This device has no identity yet. Media Center only accepts devices that have one.");
    p.AddBody("Turn the device off (Settings, power), put its SD card into the PC with Windows Media Center and run PiMCXSetup from the card. Then put the card back.");
    p.AddCommand(ID_SETTINGS, "Settings");
    m_page = NO_IDENTITY;
    ui.Show(p, 1);
}

void SetupFlow::ShowWelcome(int direction)
{
    UiPage p(UI_WIZARD, "Setup", "Welcome");

    p.symbol = UI_ARROW;
    p.AddBody("This device shows Windows Media Center from a PC in your home on this TV.");
    p.AddBody("You need a PC with Windows Media Center on the same network. Turn it on and sign in before you continue.");
    p.AddCommand(ID_SETTINGS, "Settings");
    p.AddCommand(ID_NEXT, "Next");
    p.focus = ID_NEXT;
    m_page = WELCOME;
    ui.Show(p, direction);
}

void SetupFlow::ShowPairing(int direction)
{
    UiPage p(UI_WIZARD, "Setup", "Enter this key on your PC");

    if (m_paired) {
        p.heading = "Your PC has accepted this device";
        p.AddBusy("Waiting for Media Center. This can take a minute");
    } else if (m_key.empty()) {
        p.heading = "Looking for the network";
        if (m_noNetwork) p.AddBody("There is no connection yet. Check the network cable, or the network settings.");
        p.AddBusy("Waiting for an address");
    } else {
        p.AddBody("On the PC, open Windows Media Center and choose Tasks, then add extender. Type this key when it asks for it:");
        p.AddCode(m_key);
        if (m_again && !m_device->Pc().empty()) p.AddBody("The new PC then replaces " + m_device->Pc() + ".");
        p.AddBusy("Waiting for the PC");
    }
    p.AddCommand(ID_SETTINGS, "Settings");
    p.AddCommand(ID_BACK, m_device->Pc().empty() ? "Back" : "Cancel");
    p.focus = ID_BACK;
    m_page = PAIRING;
    ui.Show(p, direction);
}

void SetupFlow::ShowConnecting(int direction)
{
    static const char *const PHASES[] = { "Waiting for the network", "Connecting to your PC", "Signing in", "Starting Media Center" };
    UiPage p(m_wizard ? UI_WIZARD : UI_START, "", "");

    if (m_wizard) {
        p.name = "Media Center";
        p.heading = PHASES[m_phase == PHASE_SIGN_IN ? PHASE_MEDIA_CENTER : m_phase];
        if (m_first && m_phase >= PHASE_SIGN_IN)
            p.AddBody("Media Center is preparing this device. The first time this can take a few minutes.");
        p.AddBusy(m_phase == PHASE_PC ? m_device->Pc() : "Please wait");
        p.AddCommand(ID_CANCEL, "Cancel");
    }
    else p.AddBusy(PHASES[m_phase]);        // Back cancels
    m_page = CONNECTING;
    ui.Show(p, direction);
}

void SetupFlow::ShowFailed()
{
    UiPage p(UI_WIZARD, "Media Center", "The PC does not answer");
    string pc = m_device->Pc();

    p.symbol = UI_WARNING;
    switch (m_end) {
    case END_NO_ANSWER:
        p.AddBody("The PC " + pc + " cannot be reached. It may be turned off or asleep, or not on this network.");
        p.AddBody("This device connects as soon as the PC is back.");
        break;
    case END_LOST:
        p.heading = "The connection was lost";
        p.AddBody("This device connects again in a few seconds.");
        break;
    case END_REFUSED:
        p.heading = "The PC has refused the connection";
        p.AddBody("It may have been set up again, or this extender was removed in Media Center. Connect this device to the PC once more.");
        break;
    default:
        p.heading = "Media Center could not start";
        p.AddBody(m_reason);
        break;
    }
    p.AddCommand(ID_SETTINGS, "Settings");
    if (m_end == END_REFUSED) p.AddCommand(ID_PAIR, "Set up again");
    p.AddCommand(ID_CONNECT, "Try again");
    p.focus = m_end == END_REFUSED ? ID_PAIR : ID_CONNECT;
    m_page = FAILED;
    m_touched = m_now;
    ui.Show(p, 1);
}

void SetupFlow::ShowHome(int direction)
{
    UiPage p(UI_START, "", "");

    if (m_closed) p.AddBody("Media Center was closed");
    p.AddCommand(ID_CONNECT, "Connect");
    p.AddCommand(ID_SETTINGS, "Settings");
    p.focus = ID_CONNECT;
    m_page = HOME;
    ui.Show(p, direction);
}

void SetupFlow::Home(int direction)
{
    if (m_noIdentity) ShowNoIdentity();
    else if (m_device->Pc().empty()) ShowWelcome(direction);
    else ShowHome(direction);
}

string SetupFlow::NetworkState()
{
    UiPage p;
    string s;
    size_t i;

    m_network.AddSettings(&p);
    for (i = 0; i < p.elements.size(); i++) s += p.elements[i].text + p.elements[i].value;
    return s;
}

// tab, focus: with direction 0 they stay as they are
void SetupFlow::ShowSettings(int direction, int tab, int focus)
{
    UiPage p(UI_TABS, "settings", "");
    SetupSettings s = m_device->Settings();
    string pc = m_device->Pc();

    p.AddTab(ID_TABS + TAB_EXTENDER, "extender");
    if (pc.empty()) {
        p.AddBody("Media Center PC: none");
        if (!m_noIdentity) p.AddItem(ID_PAIR, "Set up a PC");
    } else {
        p.AddBody("Media Center PC: " + pc);
        p.AddItem(ID_CONNECT, "Connect now");
        p.AddCheck(ID_AUTO_CONNECT, "Connect when the device starts", s.autoConnect);
        p.AddItem(ID_PAIR, "Replace with another PC");
        p.AddItem(ID_FORGET, "Forget this PC");
    }
    p.AddTab(ID_TABS + TAB_NETWORK, "network");
    m_network.AddSettings(&p);
    p.AddTab(ID_TABS + TAB_SOUND, "sound");
    if (s.output != SOUND_FIXED) {
        p.AddBody("Play sound through");
        p.AddRadio(ID_SOUND_AUTO, "HDMI if the TV supports it, otherwise the jack", s.output == SOUND_AUTOMATIC);
        p.AddRadio(ID_SOUND_HDMI, "HDMI", s.output == SOUND_HDMI);
        p.AddRadio(ID_SOUND_JACK, "Headphone jack", s.output == SOUND_JACK);
    }
    p.AddBody("Media Center");
    p.AddCheck(ID_MENU_SOUNDS, "Play sounds when moving through menus", s.menuSounds);
    p.AddTab(ID_TABS + TAB_PICTURE, "picture");
    p.AddBody("Resolution of the TV: " + m_device->Screen());
    p.AddBody("Media Center's menus, from the next connection on");
    p.AddRadio(ID_1080, "1920 x 1080, sharpest", s.lines == 1080);
    p.AddRadio(ID_720, "1280 x 720", s.lines == 720);
    p.AddRadio(ID_480, "848 x 480, fastest", s.lines == 480);
    p.AddCheck(ID_GRAPHICS, "Draw Media Center with the graphics processor", s.graphics);
    p.AddTab(ID_TABS + TAB_REMOTE, "remote");
    p.AddItem(ID_TEST_REMOTE, "Test the buttons");
    p.AddBody("Rewind and Fast forward");
    p.AddRadio(ID_WIND, "Keep going until Play, faster with each press", !s.skipKeys);
    p.AddRadio(ID_SKIP, "Skip 10 seconds back or 30 seconds forward", s.skipKeys);
    p.AddTab(ID_TABS + TAB_ABOUT, "about");
    p.AddBody(m_device->About());
    p.AddTab(ID_TABS + TAB_POWER, "power");
    p.AddItem(ID_RESTART, "Restart");
    p.AddItem(ID_POWER_OFF, "Power off");
    if (m_device->CanExit()) p.AddItem(ID_EXIT, "Exit to Windows CE");
    p.tab = tab;
    p.focus = focus;
    m_page = SETTINGS;
    m_state = NetworkState();
    m_polled = m_now;
    ui.Show(p, direction);
}

void SetupFlow::ShowRemote(int direction)
{
    UiPage p(UI_WIZARD, "Remote", "Press the buttons of the remote");

    p.AddBody("The name of each button appears here. Press Back twice to leave.");
    p.AddCode(m_button.empty() ? "..." : m_button);
    m_page = REMOTE;
    ui.Show(p, direction);
}

//------------------------------------------------------------------------------
// What happens

void SetupFlow::Connect()
{
    m_wizard = m_page == PAIRING || m_page == FAILED;
    if (m_page != FAILED) m_first = m_page == PAIRING;
    m_phase = PHASE_PC;
    m_again = false;
    ShowConnecting(1);
    m_device->Do(DO_CONNECT);
}

void SetupFlow::Pair(int direction)
{
    if (m_noIdentity) {
        ShowNoIdentity();
        return;
    }
    m_paired = false;
    if (!m_device->Pc().empty() && !m_again) {          // otherwise it waits for one anyway
        m_again = true;
        m_key = "";
        m_device->Do(DO_PAIR);
    }
    ShowPairing(direction);
}

void SetupFlow::Event(SetupEvent event, const string &text, int code)
{
    switch (event) {
    case EVENT_START:                       // code 1: a new PC, although one is known
        if (code == 1) {
            m_again = true;
            ShowPairing(1);
        }
        else if (!m_device->Pc().empty() && m_device->Settings().autoConnect) Connect();
        else Home(1);
        return;
    case EVENT_NO_IDENTITY:
        m_noIdentity = true;
        if (m_page == WELCOME || m_page == PAIRING) ShowNoIdentity();
        return;
    case EVENT_NO_NETWORK:
        m_noNetwork = true;
        if (m_page == PAIRING && !m_paired) ShowPairing(0);
        return;
    case EVENT_NETWORK:
        if (m_page == FAILED && !ui.DialogOpen() && (m_end == END_LOST || m_end == END_NO_ANSWER)) Connect();
        return;
    case EVENT_KEY:
        m_noNetwork = false;
        m_paired = text.empty() && !m_key.empty();
        m_key = text;
        if (m_paired) m_again = false;
        if (m_page == PAIRING) ShowPairing(m_paired ? 1 : 0);
        return;
    case EVENT_CREDENTIALS:
        // Not away from the settings or a page that the user has chosen
        if (m_page == PAIRING || m_page == FAILED) Connect();
        return;
    case EVENT_PHASE:
        if (m_page != CONNECTING || m_phase == (ConnectPhase)code) return;
        m_phase = (ConnectPhase)code;
        ShowConnecting(0);
        return;
    case EVENT_ENDED:
        m_end = (SetupEnd)code;
        m_reason = text;
        if (m_end == END_LOST || m_end == END_CLOSED) m_first = false;
        if (m_page != CONNECTING) return;   // it was cancelled
        m_closed = m_end == END_CLOSED;
        if (m_closed) ShowHome(1);
        else ShowFailed();
        return;
    case EVENT_BUTTON:
        if (m_page != REMOTE) return;
        m_back = code == 1 ? m_back + 1 : 0;
        m_button = text;
        if (m_back < 2) {
            ShowRemote(0);
            return;
        }
        m_device->Do(DO_END_TEST);
        ShowSettings(-1, TAB_REMOTE, ID_TEST_REMOTE);
        return;
    }
}

void SetupFlow::Ask(Question question)
{
    UiPage p(UI_DIALOG, "", question == FORGET ? "FORGET THIS PC" : question == RESTART ? "RESTART" : "POWER OFF");

    if (question == FORGET)
        p.AddBody("This device will no longer connect to " + m_device->Pc() + ". To use it again you have to enter a new key. Do you want to go on?");
    else if (question == RESTART) p.AddBody("Do you want to restart this device?");
    else p.AddBody("Do you want to turn this device off? To turn it on again, disconnect the power for a moment.");
    p.AddCommand(ID_YES, "Yes");
    p.AddCommand(ID_NO, "No");
    p.focus = question == FORGET ? ID_NO : ID_YES;
    m_question = question;
    ui.ShowDialog(p);
}

void SetupFlow::Answer(int id)
{
    Question question = m_question;

    m_question = NO_QUESTION;
    ui.CloseDialog();
    if (id != ID_YES) return;
    if (question == RESTART) m_device->Do(DO_RESTART);
    if (question == POWER_OFF) m_device->Do(DO_POWER_OFF);
    if (question == FORGET) {
        m_key = "";
        m_paired = m_again = false;
        m_device->Do(DO_FORGET);
        ShowWelcome(-1);
    }
}

void SetupFlow::Key(UiKey key)
{
    m_touched = m_now;
    if (m_page != REMOTE) Chosen(ui.Key(key));
}

bool SetupFlow::Char(char c)
{
    m_touched = m_now;
    if (m_page == REMOTE || !ui.Typing()) return false;
    Chosen(ui.Char(c));
    return true;
}

void SetupFlow::Chosen(int id)
{
    if (id == UI_NOTHING) return;
    if (m_question != NO_QUESTION && ui.DialogOpen()) {
        Answer(id);
        return;
    }
    if (m_page == SETTINGS) {
        switch (m_network.Choose(id)) {
        case NET_NOT_MINE:  ChosenSetting(id); break;
        case NET_CHANGED:   ShowSettings(0, 0, 0); break;
        case NET_CLOSED:    ShowSettings(-1, TAB_NETWORK, m_network.Origin()); break;
        default:            break;
        }
        return;
    }
    switch (id) {
    case ID_SETTINGS:   ShowSettings(1, TAB_EXTENDER, 0); break;
    case ID_CONNECT:    Connect(); break;
    case ID_PAIR:       Pair(1); break;
    case ID_NEXT:       Pair(1); break;
    case ID_POWER_OFF:  Ask(POWER_OFF); break;
    case ID_CANCEL:
    case ID_BACK:
    case UI_BACK:
        if (m_page == CONNECTING) {
            m_closed = false;
            ShowHome(-1);
            m_device->Do(DO_DISCONNECT);
        } else if (m_page == PAIRING) {
            if (m_again) m_device->Do(DO_KEEP_PC);
            if (m_again) m_key = "";
            m_again = m_paired = m_closed = false;
            Home(-1);
        }
        break;
    }
}

void SetupFlow::ChosenSetting(int id)
{
    const UiPage &p = ui.Page();
    SetupSettings s;

    switch (id) {
    case UI_BACK:
        m_closed = false;
        Home(-1);
        return;
    case ID_CONNECT:    Connect(); return;
    case ID_PAIR:       Pair(1); return;
    case ID_FORGET:     Ask(FORGET); return;
    case ID_RESTART:    Ask(RESTART); return;
    case ID_POWER_OFF:  Ask(POWER_OFF); return;
    case ID_EXIT:       m_device->Do(DO_EXIT); return;
    case ID_TEST_REMOTE:
        m_button = "";
        m_back = 0;
        ShowRemote(1);
        m_device->Do(DO_TEST_REMOTE);
        return;
    }
    s = m_device->Settings();
    s.autoConnect = m_device->Pc().empty() ? s.autoConnect : p.Checked(ID_AUTO_CONNECT);
    s.menuSounds = p.Checked(ID_MENU_SOUNDS);
    s.graphics = p.Checked(ID_GRAPHICS);
    s.skipKeys = p.Checked(ID_SKIP);
    s.lines = p.Checked(ID_1080) ? 1080 : p.Checked(ID_720) ? 720 : p.Checked(ID_480) ? 480 : s.lines;
    if (s.output != SOUND_FIXED)
        s.output = p.Checked(ID_SOUND_HDMI) ? SOUND_HDMI : p.Checked(ID_SOUND_JACK) ? SOUND_JACK : SOUND_AUTOMATIC;
    m_device->SetSettings(s);
}

bool SetupFlow::Tick(unsigned long ms)
{
    ui.Tick(ms);
    m_now = ms;
    m_network.Tick();
    if (m_page == FAILED && !ui.DialogOpen() && ((m_end == END_LOST && ms - m_touched >= RETRY_LOST_MS) ||
            (m_end == END_NO_ANSWER && ms - m_touched >= RETRY_MS))) Connect();
    if (m_page == SETTINGS && !m_network.Open() && !ui.DialogOpen() && ms - m_polled >= POLL_MS) {
        m_polled = ms;
        if (NetworkState() != m_state) ShowSettings(0, 0, 0);
    }
    return ui.Tick(ms);
}
