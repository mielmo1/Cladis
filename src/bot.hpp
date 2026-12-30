#pragma once
#include <deque>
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

// Every attempt follows a list of timed presses. With fast restart it resumes from
// a saved point, and a finished path is then checked from the start. On death, try
// a new press some way before the death point.
struct Finder {
    struct Press { int start, hold; };
    struct Node { int death; int next; std::vector<int> orbs; bool flying = false; };
    struct Point { int step; State state; };

    bool fast = true;           // resume from saved points (saved setting)
    bool shortClicks = true;    // after finding a path, cut holds that are not needed
    bool trimming = false, trial = false;
    int trimIndex = 0, trimOld = 0;
    bool levelView = true;      // show the level while searching, not the simple map
    int budget = 30;            // ms of searching between drawn frames
    bool useFast = true;        // cleared for a run if a resumed path fails the check
    bool resumed = false, verifying = false;
    int changed = 0;            // earliest step where the presses differ from last attempt
    std::vector<Point> points;

    // for the search screen: the path of this attempt and of recent ones
    std::deque<std::pair<int, cocos2d::CCPoint>> trail;
    std::deque<std::vector<cocos2d::CCPoint>> tried;
    cocos2d::CCPoint front;     // position of the furthest moment reached
    int frontStep = 0;
    std::vector<int> orbSteps;  // steps where this attempt began touching an orb
    bool touchingOrb = false;

    bool active = false;
    bool starting = false;       // setting up a search, before it is active
    int backstep = 120;         // how far before a death to try (240 = 1 second)
    int interval = 4;           // gap between the timings it tries

    std::vector<Press> path;
    std::vector<Node> nodes;
    int step = 0, reach = 120, attempts = 0;
    float bestPercent = 0;
    std::string trying;         // shown on the progress screen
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
    bool follow = false;        // 2 player: the player behind repeats inputs at the same spot
    bool speedhack = false;
    bool flipSwift = false;     // respawn with a press + instant release
    bool flipBoth = false;      // click both players on respawn
    bool autoSwift = false;     // your press releases instantly
    bool swiftAuto = false;     // autoclicker uses swift clicks
    bool straightFly = false;
    bool maintainGravity = false;
    int extraClicks = 0;
    // swift click the moment you touch these orbs
    bool autoBlue = false, autoBlack = false, autoPinkDash = false;
    bool easyUfo = false;       // black orbs, only while in UFO
    bool autoBluePad = false;   // swift click after a blue pad launches you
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
    float stepDelta() const { return 1.f / 240.f + 0.00001f; } // one physics step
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
            || (showHitboxes && !hitboxOnDeath) || showTrail || autoBlue || autoBlack || autoPinkDash || easyUfo || autoBluePad;
    }
    void startRecording();
    void startPlaying();
    void reRecord();            // while playing: keep what has run, record from here
    void stop();
    void startFinder();
    void endFinder(std::string const& why); // stops and keeps what it found
    void send(bool down, int button, bool p1);
    State capture();
    void restore(State const& state);
    void remember();            // add the current moment to the backstep history
    void backstep();
    bool save();
    bool saveNew();             // like save, but picks a free name instead of overwriting
    bool load(std::string const& file);
    bool merge(std::string const& second); // loaded macro is P1, `second` becomes P2
    static std::vector<std::string> list();
};

void openBotMenu();
void notify(std::string const& text);
