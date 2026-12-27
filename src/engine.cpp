#include "bot.hpp"
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/CCScheduler.hpp>
#include <Geode/ui/Notification.hpp>
#include <algorithm>
#include <unordered_map>

using namespace geode::prelude;

namespace {
    int g_tick = -1;                  // tick being processed, -1 outside processCommands
    bool g_physical[4][2] = {};       // what the player is really holding
    bool g_resync = false;            // fix up held buttons after a respawn
    bool g_died[2] = {};              // which players caused the last death
    bool g_flipClick[2] = { true, true }; // alternates click / no click
    bool g_sent[2] = {};              // current jump state per player

    struct Snapshot { unsigned int tick; PlayerFix p1, p2; };
    std::unordered_map<CheckpointObject*, Snapshot> g_checkpoints;

    int currentTick(GJBaseGameLayer* gl) {
        return static_cast<int>(gl->m_gameState.m_currentProgress);
    }

    PlayerFix capture(PlayerObject* p) {
        if (!p) return {};
        return { p->m_position.x, p->m_position.y, p->getRotation(), p->m_yVelocity, p->m_platformerXVelocity };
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
    if (auto pl = PlayLayer::get()) pl->fullReset();
    notify("Recording. Use practice mode to keep progress.");
}

void Bot::startPlaying() {
    endFinder("Pathfinder stopped");
    if (inputs.empty()) return notify("No macro loaded");
    mode = Mode::Play;
    assisted = true;
    next = 0;
    if (auto pl = PlayLayer::get()) pl->fullReset();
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
    f.dropped = f.best = f.ticks = f.attempts = 0;
    f.bestPercent = 0;
    f.window = f.lookahead;
    f.replay = false;
    f.active = true;
}

void Bot::endFinder(std::string const& why) {
    if (!finder.active) return;
    finder.active = false;
    mode = Mode::Idle;
    notify(save() ? why + " (saved as " + name + ")" : why);
}

namespace {
    void finderStep(PlayLayer* pl) {
        auto& bot = Bot::get();
        auto& f = bot.finder;
        bool previous = g_sent[0];
        if (f.replay) {
            f.replay = false;
            f.ticks = 0;
            if (!f.nodes.empty()) bot.send(f.nodes.back().hold, 1, true);
        }
        else if (f.ticks == 0) {
            // new choice: try keeping the button as it is first (fewer clicks)
            pl->markCheckpoint();
            f.nodes.push_back({ previous, false });
            // keep memory bounded on long levels
            if (f.nodes.size() > 300) {
                pl->removeCheckpoint(true);
                f.nodes.pop_front();
                f.dropped++;
            }
            f.best = std::max(f.best, f.dropped + (int)f.nodes.size());
            f.bestPercent = std::max(f.bestPercent, pl->getCurrentPercent());
        }
        f.ticks = (f.ticks + 1) % f.interval;
    }

    void finderRetry() {
        auto& bot = Bot::get();
        auto& f = bot.finder;
        auto pl = PlayLayer::get();
        if (!pl || !f.active) return;
        f.attempts++;

        // both options failed: go back one choice
        while (!f.nodes.empty() && f.nodes.back().flipped) {
            f.nodes.pop_back();
            pl->removeCheckpoint(false);
        }
        if (f.nodes.empty()) return bot.endFinder("No path found with these settings");

        int depth = f.dropped + (int)f.nodes.size();
        while (f.best - depth >= f.window) {
            if (!f.autoWiden) return bot.endFinder("Stuck: raise the lookahead");
            f.window += f.lookahead;
        }
        f.nodes.back().hold = !f.nodes.back().hold;
        f.nodes.back().flipped = true;
        pl->resetLevel();
    }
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
        bool alive = m_player1 && !m_player1->m_isDead;

        if (alive && bot.mode == Mode::Record) {
            bot.fixes[g_tick] = { capture(m_player1), capture(m_player2), m_gameState.m_isDualMode };
        }

        if (alive && bot.finder.active) {
            finderStep(pl);
            g_resync = false;
        }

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
                for (int p = 0; p < 2; p++) {
                    if (!g_died[p] && !bot.flipBoth) continue;
                    if (bot.flipSwift) {
                        bot.send(true, 1, p == 0);
                        bot.send(false, 1, p == 0);
                    } else {
                        if (g_flipClick[p]) bot.send(true, 1, p == 0);
                        else if (g_sent[p]) bot.send(false, 1, p == 0);
                        g_flipClick[p] = !g_flipClick[p];
                    }
                }
            }
            g_resync = false;
            g_died[0] = g_died[1] = false;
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
            int phase = g_tick % (bot.clickHold + bot.clickRelease);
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
                if (v < -0.5 && !g_sent[0]) bot.send(true, 1, true);
                else if (v > 0.5 && g_sent[0]) bot.send(false, 1, true);
            }
        }

        GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
        g_tick = -1;
    }

    void update(float dt) {
        auto& bot = Bot::get();
        auto pl = PlayLayer::get();
        if (bot.stepper && pl && static_cast<GJBaseGameLayer*>(pl) == this) {
            if (!bot.stepOnce) return;
            bot.stepOnce = false;
            return GJBaseGameLayer::update(1.f / 240.f + 0.00001f);
        }
        GJBaseGameLayer::update(dt);
    }
};

class $modify(BotPlayLayer, PlayLayer) {
    bool init(GJGameLevel* level, bool dontCreateObjects) {
        auto& bot = Bot::get();
        g_checkpoints.clear();
        for (auto& button : g_physical) button[0] = button[1] = false;
        for (int p = 0; p < 2; p++) { g_died[p] = false; g_flipClick[p] = true; g_sent[p] = false; }
        g_resync = false;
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
        if (bot.finder.active) bot.finder.replay = !bot.finder.nodes.empty();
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
        if (it == g_checkpoints.end() || Bot::get().mode == Mode::Idle) return;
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
            queueInMainThread([] { finderRetry(); });
        }
        else if (!wasDead && player && player->m_isDead && bot.mode != Mode::Play) {
            g_died[player == m_player2 ? 1 : 0] = true;
        }
    }

    void fullReset() {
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

class $modify(BotScheduler, CCScheduler) {
    void update(float dt) {
        auto& bot = Bot::get();
        if (bot.finder.active && PlayLayer::get()) dt *= bot.finder.speed;
        else if (bot.speedhack && PlayLayer::get()) {
            bot.assisted = true;
            dt *= bot.speed;
        }
        CCScheduler::update(dt);
    }
};
