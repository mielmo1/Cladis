#include "bot.hpp"
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/CCScheduler.hpp>
#include <Geode/modify/PlayerObject.hpp>
#include <Geode/ui/Notification.hpp>
#include <algorithm>
#include <unordered_map>

using namespace geode::prelude;

static PlayerFix capture(PlayerObject* p);

namespace {
    int g_tick = -1;                  // tick being processed, -1 outside processCommands
    bool g_physical[4][2] = {};       // what the player is really holding
    bool g_resync = false;            // fix up held buttons after a respawn
    bool g_died[2] = {};              // which players caused the last death
    bool g_flipClick[2] = { true, true }; // alternates click / no click
    bool g_sent[2] = {};              // current jump state per player
    int g_deathTick = 0;
    int g_lastTick = -1;              // last tick the bot acted on
    bool g_restoring = false;         // a backstep is loading a state
    bool g_slicing = false;           // TPS bypass is feeding exact steps
    double g_stepBuffer = 0;
    int g_flipAt = -1;                // tick at which to flip, -1 = nothing pending
    int g_releaseAt = -1;
    bool g_flipWho[2] = {};

    struct Snapshot { unsigned int tick; PlayerFix p1, p2; };
    std::unordered_map<CheckpointObject*, Snapshot> g_checkpoints;

    int currentTick(GJBaseGameLayer* gl) {
        return static_cast<int>(gl->m_gameState.m_currentProgress);
    }

    void apply(PlayerObject* p, PlayerFix const& f) {
        if (!p) return;
        p->m_position = ccp(f.x, f.y);
        p->setPosition(ccp(f.x, f.y));
        p->setRotation(f.rot);
        p->m_yVelocity = f.yVel;
        p->m_platformerXVelocity = f.xVel;
    }

    // last recorded state of a button before `tick`
    bool recordedState(int button, bool p1, int tick) {
        auto& v = Bot::get().inputs;
        for (auto it = v.rbegin(); it != v.rend(); ++it) {
            if (it->tick < tick && it->button == button && it->p1 == p1) return it->down;
        }
        return false;
    }
}

static PlayerFix capture(PlayerObject* p) {
    if (!p) return {};
    return { p->m_position.x, p->m_position.y, p->getRotation(), p->m_yVelocity, p->m_platformerXVelocity };
}

Bot& Bot::get() { static Bot bot; return bot; }

void notify(std::string const& text) {
    Notification::create(text, NotificationIcon::Info)->show();
}

void Bot::send(bool down, int button, bool p1) {
    auto pl = PlayLayer::get();
    if (!pl) return;
    injecting = true;
    pl->handleButton(down, button, p1);
    injecting = false;
}

void Bot::startRecording() {
    endFinder("Pathfinder stopped");
    mode = Mode::Record;
    inputs.clear();
    fixes.clear();
    g_checkpoints.clear();
    assisted = true;
    if (auto pl = PlayLayer::get()) {
        pl->fullReset();
        if (!pl->m_isPracticeMode) pl->togglePracticeMode(true);
    }
    notify("Recording in practice mode");
}

void Bot::startPlaying() {
    endFinder("Pathfinder stopped");
    if (inputs.empty()) return notify("No macro loaded");
    mode = Mode::Play;
    assisted = true;
    next = 0;
    if (auto pl = PlayLayer::get()) {
        if (pl->m_isPracticeMode) pl->togglePracticeMode(false);
        pl->fullReset();
    }
    notify("Playing " + name);
}

void Bot::startFinder() {
    auto pl = PlayLayer::get();
    if (!pl) return;
    if (pl->m_isPlatformer) return notify("Pathfinder only works on classic levels");
    stop();
    // other tools would add inputs the search does not know about
    noclip = autoclicker = stepper = flipOnDeath = autoSwift = straightFly = maintainGravity = speedhack = false;
    extraClicks = 0;
    name = "pathfinder";
    startRecording();
    if (!pl->m_isPracticeMode) pl->togglePracticeMode(true);
    pl->removeAllCheckpoints();
    auto& f = finder;
    f.nodes.clear();
    f.dropped = f.best = f.attempts = 0;
    f.dead.clear();
    f.retry = false;
    f.bestPercent = 0;
    f.window = f.lookahead;
    f.stale = f.jumps = 0;
    f.replay = false;
    f.active = true;
}

void Bot::endFinder(std::string const& why) {
    if (!finder.active) return;
    finder.active = false;
    finder.retry = false;
    finder.nodes.clear();
    finder.dead.clear();
    mode = Mode::Idle;
    notify(save() ? why + " (saved as " + name + ")" : why);
}

namespace {
    std::string stateKey(PlayLayer* pl, unsigned int tick, bool hold) {
        auto one = [](PlayerObject* p) {
            if (!p) return std::string();
            return fmt::format("{},{},{},{}{}{}{}{}{}{}{}{},{}",
                std::lround(p->m_position.x), std::lround(p->m_position.y * 4),
                std::lround(p->m_yVelocity * 8),
                (int)p->m_isUpsideDown, (int)p->m_isOnGround, (int)p->m_isShip, (int)p->m_isBall,
                (int)p->m_isBird, (int)p->m_isDart, (int)p->m_isRobot, (int)p->m_isSpider,
                (int)p->m_isSwing, std::lround(p->m_vehicleSize * 10));
        };
        auto key = fmt::format("{}|{}|{}", tick, (int)hold, one(pl->m_player1));
        if (pl->m_gameState.m_isDualMode) key += "|" + one(pl->m_player2);
        return key;
    }

    void finderStep(PlayLayer* pl) {
        auto& bot = Bot::get();
        auto& f = bot.finder;
        if (!f.nodes.empty() && f.since < f.interval) { f.since++; return; }

        unsigned int tick = currentTick(pl);
        bool hold = g_sent[0]; // try keeping the button as it is first
        auto key = stateKey(pl, tick, hold);
        if (f.dead.contains(key)) { f.retry = true; return; } // been here, it fails

        Finder::Node node;
        static_cast<State&>(node) = bot.capture();
        node.key = key;
        f.nodes.push_back(node);
        f.since = 1;
        if (f.nodes.size() > 400) {
            f.nodes.pop_front();
            f.dropped++;
        }
        f.best = std::max(f.best, f.dropped + (int)f.nodes.size());
        if (pl->getCurrentPercent() > f.bestPercent + .1f) {
            f.bestPercent = pl->getCurrentPercent();
            f.stale = f.jumps = 0;
        }
    }

    void finderRetry() {
        auto& bot = Bot::get();
        auto& f = bot.finder;
        auto pl = PlayLayer::get();
        f.retry = false;
        if (!pl || !f.active) return;
        f.attempts++;

        // both options failed: remember that state and go back one choice
        while (!f.nodes.empty() && f.nodes.back().flipped) {
            f.dead.insert(f.nodes.back().key);
            f.nodes.pop_back();
        }

        // no progress for a while: the mistake is further back, so skip there
        if (++f.stale > 40 && f.nodes.size() > 1) {
            f.stale = 0;
            f.jumps++;
            f.window = f.lookahead * (f.autoWiden ? f.jumps : 1);
            int jump = std::min(f.window, (int)f.nodes.size() - 1);
            while (jump-- > 0) f.nodes.pop_back();
            while (!f.nodes.empty() && f.nodes.back().flipped) f.nodes.pop_back();
        }
        if (f.nodes.empty()) return bot.endFinder("No path found with these settings");

        auto& node = f.nodes.back();
        node.hold = !node.hold;
        node.flipped = true;
        bot.restore(node);
        bot.send(node.hold, 1, true);
        f.since = 1;
    }
}

State Bot::capture() {
    State state;
    auto pl = PlayLayer::get();
    if (!pl) return state;
    state.hold = g_sent[0];
    state.tick = currentTick(pl);
    state.p1 = ::capture(pl->m_player1);
    state.p2 = ::capture(pl->m_player2);
    state.checkpoint = pl->createCheckpoint(); // not placed in the level
    return state;
}

void Bot::restore(State const& state) {
    auto pl = PlayLayer::get();
    if (!pl || !state.checkpoint) return;
    // lend the state to the game as a checkpoint, respawn, then take it back
    pl->storeCheckpoint(state.checkpoint);
    g_checkpoints[state.checkpoint] = { state.tick, state.p1, state.p2 };
    bool practice = pl->m_isPracticeMode;
    pl->m_isPracticeMode = true;
    g_restoring = true;
    pl->resetLevel();
    g_restoring = false;
    pl->removeCheckpoint(false);
    pl->m_isPracticeMode = practice;
}

void Bot::remember() {
    auto pl = PlayLayer::get();
    if (!pl || !pl->m_player1 || pl->m_player1->m_isDead) return;
    history.push_back(capture());
    if (history.size() > 240) history.pop_front();
}

void Bot::backstep() {
    auto pl = PlayLayer::get();
    if (!pl || finder.active) return;
    if (history.empty()) return notify("Nothing to step back to yet");
    stepper = true; // stay paused on the earlier frame
    assisted = true;
    unsigned int now = currentTick(pl);
    auto state = history.back();
    history.pop_back();
    while (state.tick >= now && !history.empty()) {
        state = history.back();
        history.pop_back();
    }
    restore(state);
    if (mode != Mode::Record) send(state.hold, 1, true);
}

void Bot::stop() {
    endFinder("Pathfinder stopped");
    if (mode == Mode::Play) {
        for (int b = 1; b <= 3; b++) { send(false, b, true); send(false, b, false); }
    }
    mode = Mode::Idle;
    g_resync = false;
}

class $modify(BotGameLayer, GJBaseGameLayer) {
    void handleButton(bool down, int button, bool isPlayer1) {
        auto& bot = Bot::get();
        auto pl = PlayLayer::get();
        if (!pl || static_cast<GJBaseGameLayer*>(pl) != this || button < 1 || button > 3) {
            return GJBaseGameLayer::handleButton(down, button, isPlayer1);
        }
        int side = isPlayer1 ? 0 : 1;
        bool manual = !bot.injecting;
        if (manual && down && button == 1 && bot.mode != Mode::Play && bot.extraClicks > 0) {
            for (int i = 0; i < bot.extraClicks; i++) {
                bot.send(true, 1, isPlayer1);
                bot.send(false, 1, isPlayer1);
            }
            bot.assisted = true;
        }
        if (!bot.injecting) {
            if (bot.finder.active) return; // taps would confuse the search
            g_physical[button][isPlayer1 ? 0 : 1] = down;
            if (bot.mode == Mode::Play) return; // manual input would desync the macro
        }
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
        if (bot.mode == Mode::Record && !(m_player1 && m_player1->m_isDead)) {
            int tick = g_tick >= 0 ? g_tick : currentTick(this);
            bot.inputs.push_back({ tick, button, isPlayer1, down });
        }
        if (button == 1) g_sent[side] = down;
        if (manual && down && button == 1 && bot.mode != Mode::Play && bot.autoSwift) {
            bot.assisted = true;
            bot.send(false, 1, isPlayer1);
        }
    }

    void processCommands(float dt, bool isHalfTick, bool isLastTick) {
        auto& bot = Bot::get();
        auto pl = PlayLayer::get();
        if (!pl || static_cast<GJBaseGameLayer*>(pl) != this) {
            return GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
        }
        g_tick = currentTick(this);
        // with Click Between Frames/Steps a tick can arrive more than once
        bool alive = m_player1 && !m_player1->m_isDead && g_tick != g_lastTick;
        g_lastTick = g_tick;

        if (alive && bot.mode == Mode::Record) {
            bot.fixes[g_tick] = { capture(m_player1), capture(m_player2), m_gameState.m_isDualMode };
        }

        if (bot.finder.active) g_resync = false;

        if (alive && g_resync && bot.mode != Mode::Play) {
            if (bot.mode == Mode::Record) {
                // make the recording agree with what is really held
                for (int btn = 1; btn <= 3; btn++) {
                    for (int p = 0; p < 2; p++) {
                        bool want = g_physical[btn][p];
                        if (want != recordedState(btn, p == 0, g_tick)) bot.send(want, btn, p == 0);
                    }
                }
            }
            if (bot.flipOnDeath && (g_died[0] || g_died[1])) {
                for (int p = 0; p < 2; p++) g_flipWho[p] = g_died[p] || bot.flipBoth;
                g_flipAt = bot.flipBefore > 0 ? std::max(g_tick, g_deathTick - bot.flipBefore) : g_tick;
            }
            g_resync = false;
            g_died[0] = g_died[1] = false;
        }

        if (alive && bot.flipOnDeath && bot.mode != Mode::Play && g_flipAt >= 0 && g_tick >= g_flipAt) {
            g_flipAt = -1;
            for (int p = 0; p < 2; p++) {
                if (!g_flipWho[p]) continue;
                if (bot.flipSwift) {
                    bot.send(true, 1, p == 0);
                    bot.send(false, 1, p == 0);
                    continue;
                }
                // alternate: one attempt flips the button, the next leaves it alone
                if (g_flipClick[p]) {
                    bot.send(!g_sent[p], 1, p == 0);
                    if (bot.flipLength > 0) g_releaseAt = g_tick + bot.flipLength;
                }
                g_flipClick[p] = !g_flipClick[p];
            }
        }
        if (alive && g_releaseAt >= 0 && g_tick >= g_releaseAt && bot.mode != Mode::Play) {
            g_releaseAt = -1;
            for (int p = 0; p < 2; p++) if (g_flipWho[p]) bot.send(!g_sent[p], 1, p == 0);
        }

        if (alive && bot.mode == Mode::Play) {
            if (bot.frameFixes) {
                if (auto it = bot.fixes.find(g_tick); it != bot.fixes.end()) {
                    apply(m_player1, it->second.p1);
                    if (it->second.dual) apply(m_player2, it->second.p2);
                }
            }
            while (bot.next < bot.inputs.size() && bot.inputs[bot.next].tick <= g_tick) {
                auto const in = bot.inputs[bot.next++];
                bot.send(in.down, in.button, in.p1);
            }
        }

        if (alive && bot.autoclicker && bot.mode != Mode::Play) {
            int phase = g_tick % (bot.swiftAuto ? bot.clickRelease : bot.clickHold + bot.clickRelease);
            if (phase == 0) {
                bot.send(true, 1, true);
                if (bot.swiftAuto) bot.send(false, 1, true);
            }
            else if (phase == bot.clickHold && !bot.swiftAuto) bot.send(false, 1, true);
        }

        if (alive && bot.mode != Mode::Play && m_player1) {
            bool flipped = m_player1->m_isUpsideDown;
            if (bot.maintainGravity) {
                bool want = g_physical[1][0] != flipped;
                if (want != g_sent[0]) bot.send(want, 1, true);
            }
            if (bot.straightFly && m_player1->m_isShip) {
                // nudge the ship whenever it drifts up or down
                double v = flipped ? -m_player1->m_yVelocity : m_player1->m_yVelocity;
                double limit = bot.flySense / 10.0;
                if (v < -limit && !g_sent[0]) bot.send(true, 1, true);
                else if (v > limit && g_sent[0]) bot.send(false, 1, true);
            }
        }

        GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
        g_tick = -1;
    }

    void update(float dt) {
        auto& bot = Bot::get();
        auto pl = PlayLayer::get();
        if (!pl || static_cast<GJBaseGameLayer*>(pl) != this || !m_player1) {
            return GJBaseGameLayer::update(dt);
        }
        float step = bot.stepDelta();
        g_slicing = bot.tpsBypass;

        if (bot.finder.active) {
            // search speed 1 is about normal speed at 60 FPS
            int steps = bot.finder.speed * 4;
            for (int i = 0; i < steps && bot.finder.active; i++) {
                if (bot.finder.retry || m_player1->m_isDead) finderRetry();
                else finderStep(pl);
                if (!bot.finder.active) break;
                if (bot.finder.retry) continue;
                GJBaseGameLayer::update(step);
            }
        }
        else if (bot.stepper) {
            if (bot.stepOnce) {
                bot.stepOnce = false;
                if (m_player1->m_isDead) return pl->resetLevel();
                bot.remember();
                for (int i = 0; i < bot.stepSize; i++) GJBaseGameLayer::update(step);
            }
        }
        else if (bot.tpsBypass) {
            g_stepBuffer += dt;
            int steps = static_cast<int>(g_stepBuffer * bot.tps);
            g_stepBuffer -= static_cast<double>(steps) / bot.tps;
            for (int i = 0; i < std::min(steps, 100); i++) GJBaseGameLayer::update(step);
        }
        else GJBaseGameLayer::update(dt);
        g_slicing = false;

        // while recording, keep a backstep point every tenth of a second
        if (bot.mode == Mode::Record && !bot.stepper && !bot.finder.active
            && (bot.history.empty() || currentTick(this) >= (int)bot.history.back().tick + 24)) {
            bot.remember();
        }
    }

    double getModifiedDelta(float dt) {
        if (g_slicing) return dt; // skip the game's rounding to 1/240
        return GJBaseGameLayer::getModifiedDelta(dt);
    }
};

class $modify(BotPlayLayer, PlayLayer) {
    bool init(GJGameLevel* level, bool dontCreateObjects) {
        auto& bot = Bot::get();
        g_checkpoints.clear();
        bot.history.clear();
        for (auto& button : g_physical) button[0] = button[1] = false;
        for (int p = 0; p < 2; p++) { g_died[p] = false; g_flipClick[p] = true; g_sent[p] = false; }
        g_resync = false;
        g_flipAt = g_releaseAt = -1;
        bot.assisted = bot.mode != Mode::Idle;
        bot.next = 0;
        return PlayLayer::init(level, dontCreateObjects);
    }

    void resetLevel() {
        auto& bot = Bot::get();
        PlayLayer::resetLevel();
        int tick = currentTick(this);
        if (bot.mode == Mode::Record) {
            // throw away everything after the respawn point
            std::erase_if(bot.inputs, [tick](Input const& i) { return i.tick >= tick; });
            bot.fixes.erase(bot.fixes.lower_bound(tick), bot.fixes.end());
        }
        g_resync = true;
        g_sent[0] = g_sent[1] = false;
        if (!g_restoring && !bot.finder.active) {
            // moments after the respawn point no longer match the recording
            while (!bot.history.empty() && bot.history.back().tick > (unsigned int)tick) bot.history.pop_back();
        }
        g_flipAt = g_releaseAt = -1;
        g_lastTick = -1;
        if (bot.finder.active) {
            bot.finder.retry = false;
        }
        if (bot.mode == Mode::Play) {
            // start from a clean button state; the macro presses again as needed
            for (int b = 1; b <= 3; b++) { bot.send(false, b, true); bot.send(false, b, false); }
        }
        bot.next = std::lower_bound(bot.inputs.begin(), bot.inputs.end(), tick,
            [](Input const& i, int t) { return i.tick < t; }) - bot.inputs.begin();
        if (bot.toolsActive()) bot.assisted = true;
        else if (bot.mode == Mode::Idle && tick == 0) bot.assisted = false;
    }

    void storeCheckpoint(CheckpointObject* checkpoint) {
        PlayLayer::storeCheckpoint(checkpoint);
        g_checkpoints[checkpoint] = { m_gameState.m_currentProgress, capture(m_player1), capture(m_player2) };
    }

    void loadFromCheckpoint(CheckpointObject* checkpoint) {
        PlayLayer::loadFromCheckpoint(checkpoint);
        auto it = g_checkpoints.find(checkpoint);
        if (it == g_checkpoints.end() || (Bot::get().mode == Mode::Idle && !g_restoring)) return;
        m_gameState.m_currentProgress = it->second.tick;
        apply(m_player1, it->second.p1);
        apply(m_player2, it->second.p2);
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        auto& bot = Bot::get();
        bool spike = object == m_anticheatSpike;
        if (bot.noclip && !spike) { bot.assisted = true; return; }

        bool wasDead = player && player->m_isDead;
        bool test = m_isTestMode;
        if (bot.assisted && !spike) m_isTestMode = true;
        PlayLayer::destroyPlayer(player, object);
        m_isTestMode = test;

        if (!wasDead && player && player->m_isDead && bot.finder.active) {
            bot.finder.retry = true;
        }
        else if (!wasDead && player && player->m_isDead && bot.mode != Mode::Play) {
            g_died[player == m_player2 ? 1 : 0] = true;
            g_deathTick = currentTick(this);
        }
    }

    void delayedResetLevel() {
        // the search respawns by itself; in frame advance stay dead so you can backstep
        if (Bot::get().finder.active || Bot::get().stepper) return;
        PlayLayer::delayedResetLevel();
    }

    void fullReset() {
        Bot::get().history.clear();
        Bot::get().endFinder("Pathfinder stopped by restart");
        PlayLayer::fullReset();
    }

    void togglePracticeMode(bool practice) {
        if (!practice) Bot::get().endFinder("Pathfinder stopped");
        PlayLayer::togglePracticeMode(practice);
    }

    void levelComplete() {
        auto& bot = Bot::get();
        bool test = m_isTestMode;
        if (bot.assisted) m_isTestMode = true;
        PlayLayer::levelComplete();
        m_isTestMode = test;
        if (bot.mode == Mode::Record) {
            bot.mode = Mode::Idle;
            bot.finder.active = false;
            notify(bot.save() ? "Macro saved" : "Could not save macro");
        }
    }

    void onQuit() {
        auto& bot = Bot::get();
        bot.endFinder("Pathfinder stopped");
        bot.history.clear();
        if (bot.mode == Mode::Record && !bot.inputs.empty()) {
            auto original = bot.name;
            bot.name = original + " unfinished";
            notify(bot.save() ? "Saved as " + bot.name : "Could not save macro");
            bot.name = original;
        }
        bot.mode = Mode::Idle; // never carry a macro into another level
        bot.stepper = false;
        g_checkpoints.clear();
        PlayLayer::onQuit();
    }
};

class $modify(BotPlayerObject, PlayerObject) {
    void playDeathEffect() {
        if (Bot::get().noDeathEffect) return;
        PlayerObject::playDeathEffect();
    }
};

class $modify(BotScheduler, CCScheduler) {
    void update(float dt) {
        auto& bot = Bot::get();
        if (bot.speedhack && PlayLayer::get()) {
            bot.assisted = true;
            dt *= bot.speed;
        }
        CCScheduler::update(dt);
    }
};
