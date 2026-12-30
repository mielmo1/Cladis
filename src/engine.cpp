#include "bot.hpp"
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/CCScheduler.hpp>
#include <Geode/modify/PlayerObject.hpp>
#include <Geode/modify/GameStatsManager.hpp>
#include <Geode/binding/GJGameLevel.hpp>
#include <Geode/binding/EffectGameObject.hpp>
#include <Geode/ui/Notification.hpp>
#include <algorithm>
#include <chrono>
#include <climits>
#include <deque>
#include <Geode/binding/LevelSettingsObject.hpp>
#include <unordered_map>
#include <unordered_set>

using namespace geode::prelude;

static PlayerFix capture(PlayerObject* p);

namespace {
    struct Follow { float x; bool down; bool p1; }; // waiting for the back player to get there
    std::deque<Follow> g_follow;
    int g_tick = -1;                  // tick being processed, -1 outside processCommands
    bool g_physical[4][2] = {};       // what the player is really holding
    bool g_resync = false;            // fix up held buttons after a respawn
    bool g_died[2] = {};              // which players caused the last death
    bool g_flipClick[2] = { true, true }; // alternates click / no click
    bool g_sent[2] = {};              // current jump state per player
    int g_deathTick = 0;
    int g_lastTick = -1;              // last tick the bot acted on
    std::unordered_set<GameObject*> g_usedOrbs[2]; // one auto click per orb per attempt
    bool g_padClick[2] = {};          // a blue pad was just hit
    bool g_restoring = false;         // a backstep is loading a state
    int g_lead = 0, g_bestDeath = 0;  // which tap timing flip on death tries next
    bool g_autoTap = false;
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
    void clickOrbs(PlayerObject* player, int side) {
        auto& bot = Bot::get();
        if (!player) return;
        if (g_padClick[side]) {
            g_padClick[side] = false;
            if (g_sent[side]) bot.send(false, 1, side == 0);
            bot.send(true, 1, side == 0);
            bot.send(false, 1, side == 0);
        }
        if (!player->m_touchingRings) return;
        for (auto ring : CCArrayExt<GameObject*>(player->m_touchingRings)) {
            auto type = ring->m_objectType;
            bool wanted = (type == GameObjectType::GravityRing && bot.autoBlue)
                || (type == GameObjectType::DropRing && (bot.autoBlack || (bot.easyUfo && player->m_isBird)))
                || (type == GameObjectType::GravityDashRing && bot.autoPinkDash);
            if (!wanted || !g_usedOrbs[side].insert(ring).second) continue;
            if (g_sent[side]) bot.send(false, 1, side == 0); // a click needs a fresh press
            bot.send(true, 1, side == 0);
            bot.send(false, 1, side == 0);
        }
    }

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

void Bot::reRecord() {
    auto pl = PlayLayer::get();
    if (!pl || mode != Mode::Play || !pl->m_player1 || pl->m_player1->m_isDead) return;
    int now = currentTick(pl);
    std::erase_if(inputs, [now](Input const& i) { return i.tick >= now; });
    fixes.erase(fixes.lower_bound(now), fixes.end());
    mode = Mode::Record;
    assisted = true;
    g_resync = true; // release or hold to match what the player is really doing
    g_checkpoints.clear();
    if (!pl->m_isPracticeMode) pl->togglePracticeMode(true);
    pl->markCheckpoint(); // so a death comes back here and keeps the first part
    notify("Recording from here");
}

void Bot::startFinder() {
    auto pl = PlayLayer::get();
    if (!pl) return;
    if (pl->m_isPlatformer) return notify("Pathfinder only works on classic levels");
    stop();
    finder.starting = true; // the restarts below are not real attempts
    // other tools would add inputs the search does not know about
    noclip = autoclicker = stepper = flipOnDeath = autoSwift = straightFly = maintainGravity = speedhack = false;
    autoBlue = autoBlack = autoPinkDash = easyUfo = autoBluePad = false;
    extraClicks = 0;
    name = "pathfinder";
    startRecording();
    if (pl->m_isPracticeMode) pl->togglePracticeMode(false);
    pl->fullReset();
    auto& f = finder;
    f.nodes.clear();
    f.path.clear();
    f.step = f.attempts = 0;
    f.reach = f.backstep;
    f.points.clear();
    f.trail.clear();
    f.tried.clear();
    f.frontStep = 0;
    f.trimming = f.trial = false;
    f.orbSteps.clear();
    f.touchingOrb = false;
    f.front = pl->m_player1 ? pl->m_player1->getPosition() : cocos2d::CCPoint { 0, 0 };
    f.changed = 0;
    f.useFast = true;
    f.resumed = f.verifying = false;
    f.bestPercent = 0;
    f.trying = "first run with no clicks";
    f.active = true;
    f.starting = false;
}

void Bot::endFinder(std::string const& why) {
    if (!finder.active) return;
    finder.active = false;
    finder.nodes.clear();
    finder.path.clear();
    finder.points.clear();
    if (g_sent[0]) send(false, 1, true); // do not leave jump held after stopping
    mode = Mode::Idle;
    // only a finished run is worth keeping in the saved macros
    bool found = why == "Path found" && saveNew();
    notify(found ? why + " (saved as " + name + ")" : why);
}

namespace {
    void finderRestart(PlayLayer* pl) {
        auto& bot = Bot::get();
        auto& f = bot.finder;
        if (f.trail.size() > 1) {
            std::vector<cocos2d::CCPoint> line;
            for (auto const& sample : f.trail) line.push_back(sample.second);
            f.tried.push_back(std::move(line));
            if (f.tried.size() > 60) f.tried.pop_front();
        }
        if (!f.fast || !f.useFast) f.points.clear();
        // only points saved before the first changed press are still valid
        while (!f.points.empty() && f.points.back().step > f.changed) f.points.pop_back();
        f.changed = INT_MAX;
        f.resumed = !f.points.empty();
        if (f.resumed) {
            bot.restore(f.points.back().state);
            f.step = f.points.back().step;
        }
        else {
            pl->resetLevel();
            f.step = 0;
        }
        // keep the part of the path this attempt shares with the last one
        while (!f.trail.empty() && f.trail.back().first > f.step) f.trail.pop_back();
        while (!f.orbSteps.empty() && f.orbSteps.back() > f.step) f.orbSteps.pop_back();
        f.touchingOrb = false;
        pl->m_extraDelta = 0; // identical timing on every attempt
        f.attempts++;
    }

    // try the next held press as a 1 tick click; false when none are left
    bool shortenNext(Finder& f) {
        while (f.trimIndex < (int)f.path.size() && f.path[f.trimIndex].hold <= 1) f.trimIndex++;
        if (f.trimIndex >= (int)f.path.size()) return false;
        f.trimOld = f.path[f.trimIndex].hold;
        f.path[f.trimIndex].hold = 1;
        f.trying = fmt::format("path found, shortening click {} of {}", f.trimIndex + 1, f.path.size());
        return true;
    }

    // every trial replays from the start, so the saved macro is a real full run
    void replayFromStart(PlayLayer* pl) {
        auto& f = Bot::get().finder;
        f.points.clear();
        f.useFast = false;
        f.changed = 0;
        finderRestart(pl);
    }

    // a full run reached the end: keep shortening, or finish
    void finderFinished(PlayLayer* pl) {
        auto& bot = Bot::get();
        auto& f = bot.finder;
        if (!f.shortClicks) return bot.endFinder("Path found");
        if (!f.trimming) {
            f.trimming = true;
            f.verifying = false;
            f.trimIndex = 0;
        }
        else if (f.trial) f.trimIndex++; // survived: keep it short
        f.trial = shortenNext(f);
        if (!f.trial) return bot.endFinder("Path found");
        replayFromStart(pl);
    }

    // called when an attempt dies after `death` steps
    void finderDied(PlayLayer* pl, int death) {
        static constexpr int HOLDS[] = { 3, 16, 32, 60, 110, 200 };
        static constexpr int FLY_HOLDS[] = { 6, 12, 24, 48, 96, 180 }; // ship and wave
        auto& bot = Bot::get();
        auto& f = bot.finder;

        // what this attempt saw, kept with the node so retries use the same orbs
        auto makeNode = [&f, pl, death] {
            auto player = pl->m_player1;
            std::vector<int> recent; // only orbs within two seconds of the death
            for (int step : f.orbSteps) if (step > death - 480) recent.push_back(step);
            return Finder::Node { death, 0, std::move(recent),
                player && (player->m_isShip || player->m_isDart) };
        };
        auto dropPress = [&f] {
            f.changed = std::min(f.changed, f.path.back().start);
            f.path.pop_back();
        };

        if (f.trimming) {
            if (!f.trial) return bot.endFinder("Could not replay the path");
            f.path[f.trimIndex++].hold = f.trimOld; // that one has to be held
            f.trial = shortenNext(f);
            return replayFromStart(pl); // if none are left, one clean run records it
        }

        if (f.verifying) {
            // resuming was not exact on this level: keep the presses before this
            // death and search on with full replays
            f.verifying = f.useFast = false;
            size_t keep = 0;
            while (keep < f.path.size() && f.path[keep].start < death) keep++;
            f.path.resize(keep);
            f.nodes.resize(keep);
            f.nodes.push_back(makeNode());
        }
        else if (f.nodes.empty()) f.nodes.push_back(makeNode());
        else if (f.path.size() == f.nodes.size()) {
            // was the newest press an improvement?
            if (death > f.nodes.back().death + 6) f.nodes.push_back(makeNode());
            else dropPress();
        }

        while (true) {
            auto& node = f.nodes.back();
            int earliest = f.path.empty() ? 1 : f.path.back().start + f.path.back().hold + 1;
            int coarse = f.reach / f.interval;
            while (true) {
                // orbs first: buffer the click (already held on contact), then click
                // 1 tick after contact, 2 ticks after, and so on. Taps, then long holds.
                constexpr int DELAYS = 24, PER_HOLD = DELAYS + 1, PER_ORB = PER_HOLD * 2;
                constexpr int BUFFER = 8;
                int orbOptions = static_cast<int>(node.orbs.size()) * PER_ORB;
                if (node.next < orbOptions) {
                    int choice = node.next++;
                    int touch = node.orbs[node.orbs.size() - 1 - choice / PER_ORB]; // nearest first
                    int which = choice % PER_HOLD;
                    int length = (choice % PER_ORB) < PER_HOLD ? 3 : 60;
                    int start = which == 0 ? std::max(earliest, touch - BUFFER) : touch + which - 1;
                    if (which == 0) {
                        if (start >= touch) continue; // no room to buffer
                        length += touch - start;
                    }
                    if (start < earliest || start >= node.death) continue;
                    Finder::Press press { start, length };
                    f.path.push_back(press);
                    f.changed = std::min(f.changed, press.start);
                    f.trying = which == 0 ? fmt::format("buffering an orb, hold {}", length)
                        : fmt::format("orb click {} ticks after contact, hold {}", which, length);
                    return finderRestart(pl);
                }
                int option = node.next - orbOptions;
                int slot = option / 6;
                bool fine = slot >= coarse;
                if (fine && f.interval == 1) break;
                // the fine pass covers the ticks between the coarse ones
                int n = slot - coarse;
                int back = fine ? n + n / (f.interval - 1) + 1 : f.interval * (slot + 1);
                if (back > f.reach || node.death - back < earliest) {
                    if (fine) break;
                    node.next = orbOptions + coarse * 6;
                    continue;
                }
                node.next++;
                Finder::Press press { node.death - back, (node.flying ? FLY_HOLDS : HOLDS)[option % 6] };
                f.path.push_back(press);
                f.changed = std::min(f.changed, press.start);
                f.trying = fmt::format("click {} ticks before the death, hold {}", back, press.hold);
                return finderRestart(pl);
            }
            // nothing worked here: undo the previous press and try its next option
            if (f.nodes.size() > 1) {
                f.nodes.pop_back();
                dropPress();
            }
            else if (f.reach < 1920) {
                f.reach *= 2; // look further back and go again
                node.next = 0;
            }
            else return bot.endFinder("No path found");
        }
    }

    // one physics step of the current attempt
    void finderPress(Bot& bot) {
        auto& f = bot.finder;
        for (auto const& press : f.path) {
            if (press.start == f.step) bot.send(true, 1, true);
            if (press.start + press.hold == f.step) bot.send(false, 1, true);
        }
        f.step++;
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
        // Follow: either control drives both players, the back one when it arrives
        if (manual && button == 1 && bot.follow && m_levelSettings && m_levelSettings->m_twoPlayerMode
                && m_gameState.m_isDualMode && m_player1 && m_player2) {
            float dir = m_player1->m_isGoingLeft ? -1.f : 1.f;
            float gap = (m_player2->getPositionX() - m_player1->getPositionX()) * dir;
            bool frontIsP1 = gap <= 0;
            auto front = frontIsP1 ? m_player1 : m_player2;
            g_physical[button][isPlayer1 ? 0 : 1] = false; // the bot does the pressing
            bot.assisted = true;
            bot.send(down, 1, frontIsP1);
            if (std::abs(gap) < 1.f) bot.send(down, 1, !frontIsP1); // side by side
            else g_follow.push_back({ front->getPositionX(), down, !frontIsP1 });
            return;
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

    void bumpPlayer(PlayerObject* player, EffectGameObject* object) {
        GJBaseGameLayer::bumpPlayer(player, object);
        auto& bot = Bot::get();
        auto pl = PlayLayer::get();
        if (!bot.autoBluePad || bot.mode == Mode::Play || !pl || static_cast<GJBaseGameLayer*>(pl) != this) return;
        if (!player || !object || object->m_objectType != GameObjectType::GravityPad) return;
        int side = player == m_player2 ? 1 : 0;
        if (g_usedOrbs[side].insert(object).second) g_padClick[side] = true; // click on the next tick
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

        while (alive && !g_follow.empty()) {
            auto next = g_follow.front();
            auto back = next.p1 ? m_player1 : m_player2;
            if (!m_gameState.m_isDualMode || !back) { g_follow.clear(); break; }
            if ((back->getPositionX() - next.x) * (back->m_isGoingLeft ? -1.f : 1.f) < 0) break;
            g_follow.pop_front();
            bot.send(next.down, 1, next.p1);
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
                for (int p = 0; p < 2; p++) g_flipWho[p] = g_died[p] || bot.flipBoth;
                int lead = bot.flipBefore;
                g_autoTap = lead == 0 && m_player1 && !m_player1->m_isDart && !m_player1->m_isShip;
                if (g_autoTap) {
                    static constexpr int LEADS[] = { 30, 60, 12, 90, 18, 45, 120, 6 };
                    if (g_deathTick > g_bestDeath + 24 || g_deathTick + 480 < g_bestDeath) {
                        g_bestDeath = g_deathTick; // got further (or somewhere new): start over
                        g_lead = 0;
                    }
                    lead = LEADS[g_lead++ % 8];
                }
                g_flipAt = lead > 0 ? std::max(g_tick, g_deathTick - lead) : g_tick;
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
                if (g_autoTap) {
                    auto player = p == 0 ? m_player1 : m_player2;
                    if (g_sent[p]) bot.send(false, 1, p == 0);
                    bot.send(true, 1, p == 0);
                    int length = bot.flipLength > 0 ? bot.flipLength : (player && player->m_isRobot ? 40 : 3);
                    g_releaseAt = g_tick + length;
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

        // each orb is only clicked once, and never during playback
        if (m_player1 && !m_player1->m_isDead && bot.mode != Mode::Play) {
            clickOrbs(m_player1, 0);
            if (m_gameState.m_isDualMode) clickOrbs(m_player2, 1);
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

        if (bot.finder.active) {
            // run as many steps as fit in part of a frame, so the screen stays responsive
            auto began = std::chrono::steady_clock::now();
            while (bot.finder.active) {
                if (std::chrono::steady_clock::now() - began > std::chrono::milliseconds(bot.finder.budget)) break;
                if (m_player1->m_isDead) {
                    finderDied(pl, bot.finder.step);
                    continue;
                }
                finderPress(bot);
                GJBaseGameLayer::update(step);
                float percent = pl->getCurrentPercent();
                bot.finder.bestPercent = std::max(bot.finder.bestPercent, percent);
                auto& f = bot.finder;
                if (!f.active) break;
                bool touching = m_player1->m_touchingRings && m_player1->m_touchingRings->count() > 0;
                if (touching && !f.touchingOrb) f.orbSteps.push_back(f.step);
                f.touchingOrb = touching;
                if (f.step % 4 == 0 || m_player1->m_isDead) {
                    f.trail.push_back({ f.step, m_player1->getPosition() });
                    if (f.trail.size() > 150) f.trail.pop_front();
                    if (f.step > f.frontStep) {
                        f.frontStep = f.step;
                        f.front = m_player1->getPosition();
                    }
                }
                if (percent >= 100.f) {
                    if (!f.resumed) finderFinished(pl);
                    else {
                        f.verifying = true;
                        f.trying = "checking the path from the start";
                        f.points.clear();
                        finderRestart(pl);
                    }
                }
                // save a point about once a second, only while nothing is held
                else if (f.fast && f.useFast && !f.verifying && !g_sent[0] && !m_player1->m_isDead
                        && f.step - (f.points.empty() ? 0 : f.points.back().step) >= 240) {
                    f.points.push_back({ f.step, bot.capture() });
                    if (f.points.size() > 40) f.points.erase(f.points.begin());
                }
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
        else GJBaseGameLayer::update(dt);

        // while recording, keep a backstep point every tenth of a second
        if (bot.mode == Mode::Record && !bot.stepper && !bot.finder.active
            && (bot.history.empty() || currentTick(this) >= (int)bot.history.back().tick + 24)) {
            bot.remember();
        }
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
        // pathfinder restarts must not count towards your attempts
        bool uncounted = bot.finder.active || bot.finder.starting;
        // not every SDK version exposes the layer's own counter
        auto readCount = [](auto* layer) -> int {
            if constexpr (requires { layer->m_attempts; }) return layer->m_attempts;
            else return 0;
        };
        auto writeCount = [](auto* layer, int value) {
            if constexpr (requires { layer->m_attempts = value; }) layer->m_attempts = value;
        };
        int levelAttempts = 0, layerAttempts = 0;
        std::string attemptText;
        if (uncounted) {
            if (m_level) levelAttempts = m_level->m_attempts.value();
            layerAttempts = readCount(this);
            if (m_attemptLabel) attemptText = m_attemptLabel->getString();
        }
        PlayLayer::resetLevel();
        if (uncounted) {
            if (m_level) m_level->m_attempts = levelAttempts;
            writeCount(this, layerAttempts);
            if (m_attemptLabel) m_attemptLabel->setString(attemptText.c_str());
        }
        int tick = currentTick(this);
        if (bot.mode == Mode::Record) {
            // throw away everything after the respawn point
            std::erase_if(bot.inputs, [tick](Input const& i) { return i.tick >= tick; });
            bot.fixes.erase(bot.fixes.lower_bound(tick), bot.fixes.end());
        }
        g_resync = true;
        g_sent[0] = g_sent[1] = false;
        g_follow.clear();
        if (!g_restoring && !bot.finder.active) {
            // moments after the respawn point no longer match the recording
            while (!bot.history.empty() && bot.history.back().tick > (unsigned int)tick) bot.history.pop_back();
        }
        g_flipAt = g_releaseAt = -1;
        g_lastTick = -1;
        g_usedOrbs[0].clear();
        g_usedOrbs[1].clear();
        g_padClick[0] = g_padClick[1] = false;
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

        if (!wasDead && player && player->m_isDead && bot.mode != Mode::Play) {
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
            notify(bot.saveNew() ? "Saved as " + bot.name : std::string("Could not save macro"));
        }
    }

    void onQuit() {
        auto& bot = Bot::get();
        bot.endFinder("Pathfinder stopped");
        bot.history.clear();
        if (bot.mode == Mode::Record && !bot.inputs.empty()) {
            auto original = bot.name;
            bot.name = original + " unfinished";
            notify(bot.saveNew() ? "Saved as " + bot.name : std::string("Could not save macro"));
            bot.name = original;
        }
        bot.mode = Mode::Idle; // never carry a macro into another level
        bot.stepper = false;
        g_checkpoints.clear();
        PlayLayer::onQuit();
    }
};

// the profile's total attempts are kept in stat "2"
class $modify(BotStats, GameStatsManager) {
    void incrementStat(char const* key, int amount) {
        auto const& f = Bot::get().finder;
        if ((f.active || f.starting) && std::string_view(key) == "2") return;
        GameStatsManager::incrementStat(key, amount);
    }
};

class $modify(BotPlayerObject, PlayerObject) {
    void playDeathEffect() {
        if (Bot::get().noDeathEffect || Bot::get().finder.active) return;
        PlayerObject::playDeathEffect();
    }
};

class $modify(BotScheduler, CCScheduler) {
    void update(float dt) {
        auto& bot = Bot::get();
        if (bot.speedhack && PlayLayer::get() && !PlayLayer::get()->m_isPaused) {
            bot.assisted = true;
            dt *= bot.speed;
        }
        CCScheduler::update(dt);
    }
};
