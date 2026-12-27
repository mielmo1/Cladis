#pragma once
#include <Geode/Geode.hpp>
#include <deque>
#include <map>
#include <string>
#include <vector>

struct Input { int tick; int button; bool p1; bool down; };
struct PlayerFix { float x = 0, y = 0, rot = 0; double yVel = 0, xVel = 0; };
struct Fix { PlayerFix p1, p2; bool dual = false; };

enum class Mode { Idle, Record, Play };

// depth-first search over hold/release choices, one practice checkpoint per choice
struct Finder {
    struct Node { bool hold = false; bool flipped = false; };
    bool active = false;
    bool replay = false;        // re-apply the newest choice after a respawn
    bool autoWiden = true;      // reach further back when the lookahead runs out
    int lookahead = 5;          // how many clicks back it may change
    int interval = 12;          // ticks per choice (240 = 1 second)
    int speed = 4;

    std::deque<Node> nodes;     // matches the checkpoint list
    int dropped = 0, best = 0, window = 5, ticks = 0, attempts = 0;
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
    float speed = 0.5f;
    int clickHold = 12, clickRelease = 12;
    std::string name = "my macro";

    // runtime state
    bool assisted = false;      // blocks progress saving
    bool injecting = false;     // true while the bot itself presses a button
    bool stepOnce = false;
    size_t next = 0;            // next input to play

    static Bot& get();
    bool toolsActive() const {
        return noclip || autoclicker || speedhack || stepper || flipOnDeath
            || autoSwift || straightFly || maintainGravity || extraClicks > 0;
    }
    void startRecording();
    void startPlaying();
    void stop();
    void startFinder();
    void endFinder(std::string const& why); // stops and keeps what it found
    void send(bool down, int button, bool p1);
    bool save();
    bool load(std::string const& file);
    static std::vector<std::string> list();
};

void openBotMenu();
void notify(std::string const& text);
