#pragma once
#include <Geode/Geode.hpp>
#include <Geode/binding/CheckpointObject.hpp>
#include <Geode/binding/GameObject.hpp>
#include <Geode/loader/ModEvent.hpp>
#include <cmath>
#include <deque>
#include <map>
#include <string>
#include <unordered_set>
#include <vector>

struct Input { int tick; int button; bool p1; bool down; };
struct PlayerFix { float x = 0, y = 0, rot = 0; double yVel = 0, xVel = 0; };
struct Fix { PlayerFix p1, p2; bool dual = false; };

enum class Mode { Idle, Record, Play };

// a saved moment of the level that can be returned to
struct State {
    bool hold = false;
    unsigned int tick = 0;
    PlayerFix p1, p2;
    geode::Ref<CheckpointObject> checkpoint;
};

// depth-first search over hold/release choices, one practice checkpoint per choice
struct Finder {
    struct Node : State {
        bool flipped = false;
        std::string key;    // game state when the choice was made
    };
    bool active = false;
    bool retry = false;         // go back after the current frame
    std::unordered_set<std::string> dead; // states that already failed both ways
    bool replay = false;        // re-apply the newest choice after a respawn
    bool autoWiden = true;      // reach further back when the lookahead runs out
    int lookahead = 5;          // how many clicks back it may change
    int interval = 8;           // ticks per choice (240 = 1 second)
    int speed = 8;              // game updates per frame

    std::deque<Node> nodes;     // matches the checkpoint list
    int dropped = 0, best = 0, window = 5, attempts = 0;
    int since = 0;              // steps since the last choice
    int stale = 0, jumps = 0;   // deaths without progress, and jumps back so far
    float bestPercent = 0;
};

struct Bot {
    Mode mode = Mode::Idle;
    Finder finder;
    std::vector<Input> inputs;
    std::map<int, Fix> fixes;

    bool frameFixes = true;
    bool flipOnDeath = false;
    bool noclip = false;
    bool stepper = false;
    bool autoclicker = false;
    bool speedhack = false;
    bool flipSwift = false;     // respawn with a press + instant release
    bool flipBoth = false;      // click both players on respawn
    bool autoSwift = false;     // your press releases instantly
    bool swiftAuto = false;     // autoclicker uses swift clicks
    bool straightFly = false;
    bool maintainGravity = false;
    int extraClicks = 0;
    bool showOverlay = true;
    bool rightButtons = false;
    bool showPath = false;
    bool showHitboxes = false;
    bool hitboxOnDeath = false;  // only draw them after dying
    bool showTrail = false;      // past player hitboxes
    bool noDeathEffect = false;
    bool futuristic = true;      // neon theme
    int hitboxWidth = 4;         // tenths
    int trailLength = 180;       // frames
    bool tpsBypass = false;      // experimental
    int tps = 240;
    float stepDelta() const { return tpsBypass ? 1.f / tps : 1.f / 240.f + 0.00001f; }
    // customisation
    int flipBefore = 0;         // ticks before the death point to flip (0 = at respawn)
    int flipLength = 0;         // ticks the flip click is held (0 = keep holding)
    int stepSize = 1;           // ticks per NEXT press
    int flySense = 5;           // straight fly tolerance, tenths
    int pathLength = 720, pathWidth = 8;
    int buttonSize = 100, buttonAlpha = 50, buttonEdge = 26, buttonHeight = 0;
    int accent = 0;
    int buttons = 127;          // which in-level buttons are shown (bit mask)
    bool showStatus = true;
    int revision = 0;           // bumps when the overlay needs redrawing
    float speed = 0.5f;
    int clickHold = 12, clickRelease = 12;
    std::string name = "my macro";
    std::deque<State> history;  // for backstep

    // runtime state
    bool assisted = false;      // blocks progress saving
    bool injecting = false;     // true while the bot itself presses a button
    bool stepOnce = false;
    size_t next = 0;            // next input to play

    static Bot& get();
    bool toolsActive() const {
        return noclip || autoclicker || speedhack || stepper || flipOnDeath
            || autoSwift || straightFly || maintainGravity || extraClicks > 0
            || (showHitboxes && !hitboxOnDeath) || showTrail || tpsBypass;
    }
    void startRecording();
    void startPlaying();
    void stop();
    void startFinder();
    void endFinder(std::string const& why); // stops and keeps what it found
    void send(bool down, int button, bool p1);
    State capture();
    void restore(State const& state);
    void remember();            // add the current moment to the backstep history
    void backstep();
    bool save();
    bool load(std::string const& file);
    static std::vector<std::string> list();
};

void openBotMenu();
void notify(std::string const& text);
