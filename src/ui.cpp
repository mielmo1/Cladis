#include "bot.hpp"
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/loader/SettingV3.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/TextInput.hpp>
#include <Geode/utils/file.hpp>
#include <Geode/utils/Keyboard.hpp>
#include <Geode/loader/Priority.hpp>
#include <algorithm>
#include <cmath>
#include <deque>

using namespace geode::prelude;

// ---------- files ----------
bool Bot::save() {
    if (inputs.empty()) return false;
    auto in = matjson::Value::array();
    for (auto const& i : inputs) {
        auto row = matjson::Value::array();
        row.push(i.tick); row.push(i.button); row.push(i.p1); row.push(i.down);
        in.push(row);
    }
    auto fx = matjson::Value::array();
    for (auto const& [tick, f] : fixes) {
        auto row = matjson::Value::array();
        row.push(tick); row.push(f.dual);
        for (auto const* p : { &f.p1, &f.p2 }) {
            row.push(p->x); row.push(p->y); row.push(p->rot); row.push(p->yVel); row.push(p->xVel);
        }
        fx.push(row);
    }
    auto json = matjson::makeObject({ { "inputs", in }, { "fixes", fx }, { "tps", tpsBypass ? tps : 240 } });
    auto dir = Mod::get()->getSaveDir() / "macros";
    if (!file::createDirectoryAll(dir)) return false;
    return file::writeString(dir / (name + ".json"), json.dump(matjson::NO_INDENTATION)).isOk();
}

bool Bot::load(std::string const& macro) {
    auto res = file::readJson(Mod::get()->getSaveDir() / "macros" / (macro + ".json"));
    if (!res) return false;
    auto json = res.unwrap();
    stop();
    inputs.clear();
    fixes.clear();
    for (auto& r : json["inputs"]) {
        inputs.push_back({ (int)r[0].asInt().unwrapOr(0), (int)r[1].asInt().unwrapOr(1),
            r[2].asBool().unwrapOr(true), r[3].asBool().unwrapOr(false) });
    }
    for (auto& r : json["fixes"]) {
        auto num = [&r](int i) { return r[i].asDouble().unwrapOr(0.0); };
        Fix f;
        f.dual = r[1].asBool().unwrapOr(false);
        f.p1 = { (float)num(2), (float)num(3), (float)num(4), num(5), num(6) };
        f.p2 = { (float)num(7), (float)num(8), (float)num(9), num(10), num(11) };
        fixes[(int)r[0].asInt().unwrapOr(0)] = f;
    }
    name = macro;
    int rate = static_cast<int>(json["tps"].asInt().unwrapOr(240));
    tpsBypass = rate != 240;
    if (tpsBypass) tps = rate;
    return !inputs.empty();
}

std::vector<std::string> Bot::list() {
    std::vector<std::string> out;
    auto files = file::readDirectory(Mod::get()->getSaveDir() / "macros");
    if (!files) return out;
    for (auto const& path : files.unwrap()) {
        auto full = path.string();
        auto stem = path.stem();
        if (full.ends_with(".json") && stem) out.emplace_back(*stem);
    }
    std::sort(out.begin(), out.end());
    return out;
}

namespace {
    constexpr ccColor4B ACCENTS[] = {
        { 170, 70, 255, 255 }, { 40, 140, 255, 255 }, { 30, 170, 110, 255 },
        { 220, 60, 80, 255 }, { 230, 130, 20, 255 }, { 215, 70, 170, 255 },
    };
    constexpr char const* ACCENT_NAMES[] = { "Purple", "Blue", "Green", "Red", "Orange", "Pink" };
    ccColor4B panel() { return Bot::get().futuristic ? ccColor4B { 36, 20, 64, 255 } : ccColor4B { 27, 27, 36, 255 }; }
    ccColor4B idle() { return Bot::get().futuristic ? ccColor4B { 62, 36, 102, 255 } : ccColor4B { 40, 40, 52, 255 }; }
    ccColor3B backdrop() { return Bot::get().futuristic ? ccColor3B { 16, 7, 34 } : ccColor3B { 18, 18, 24 }; }
    ccColor4B accent() { return ACCENTS[std::clamp(Bot::get().accent, 0, 5)]; }

    template <class T>
    void sync(char const* key, T& value, bool save) {
        if (save) Mod::get()->setSavedValue<T>(key, value);
        else value = Mod::get()->getSavedValue<T>(key, value);
    }

    // everything that is remembered between sessions
    void syncSettings(bool save) {
        auto& b = Bot::get();
        auto& f = b.finder;
        sync("overlay", b.showOverlay, save); sync("right-buttons", b.rightButtons, save);
        sync("show-path", b.showPath, save); sync("status", b.showStatus, save);
        sync("hitboxes", b.showHitboxes, save); sync("hitbox-death", b.hitboxOnDeath, save);
        sync("trail", b.showTrail, save); sync("no-death-effect", b.noDeathEffect, save);
        sync("futuristic", b.futuristic, save); sync("hitbox-width", b.hitboxWidth, save);
        sync("trail-length", b.trailLength, save);
        sync("tps-rate", b.tps, save); sync("swift-auto", b.swiftAuto, save);
        sync("frame-fixes", b.frameFixes, save);
        sync("flip-before", b.flipBefore, save); sync("flip-length", b.flipLength, save);
        sync("flip-swift", b.flipSwift, save); sync("flip-both", b.flipBoth, save);
        sync("click-hold", b.clickHold, save); sync("click-release", b.clickRelease, save);
        sync("speed", b.speed, save); sync("step-size", b.stepSize, save);
        sync("fly-sense", b.flySense, save);
        sync("path-length", b.pathLength, save); sync("path-width", b.pathWidth, save);
        sync("button-size", b.buttonSize, save); sync("button-alpha", b.buttonAlpha, save);
        sync("button-edge", b.buttonEdge, save); sync("button-height", b.buttonHeight, save);
        sync("accent", b.accent, save); sync("buttons", b.buttons, save);
        sync("finder-backstep", f.backstep, save); sync("finder-precision", f.interval, save);
    }

    CCLayerColor* box(float w, float h, ccColor4B color) {
        auto node = CCLayerColor::create(color, w, h);
        node->ignoreAnchorPointForPosition(false);
        node->setAnchorPoint({ .5f, .5f });
        return node;
    }

    CCLabelBMFont* label(std::string const& s, float x, float y, float scale) {
        auto l = CCLabelBMFont::create(s.c_str(), "bigFont.fnt");
        l->setScale(scale);
        l->setPosition({ x, y });
        return l;
    }

    CCMenuItemSpriteExtra* clickable(CCNode* node, geode::Function<void()> fn) {
        return CCMenuItemExt::createSpriteExtra(node, [fn = std::move(fn)](auto) mutable { fn(); });
    }

    // flat button used by the window and the in-level overlay
    CCMenuItemSpriteExtra* button(char const* text, bool active, float w, float h, int alpha, geode::Function<void()> fn) {
        auto color = active ? accent() : idle();
        color.a = alpha;
        auto node = box(w, h, color);
        auto l = label(text, w / 2, h / 2 + 1, .36f * std::max(1.f, h / 28));
        l->limitLabelWidth(w - 4, l->getScale(), .1f);
        l->setOpacity(std::min(255, alpha + 40));
        node->addChild(l);
        return clickable(node, std::move(fn));
    }

    void pauseAndOpen() {
        if (auto pl = PlayLayer::get()) {
            if (!pl->m_isPaused) pl->pauseGame(false);
        }
        openBotMenu();
    }

    void toggleStepper() {
        auto& bot = Bot::get();
        bot.stepper = !bot.stepper;
        if (bot.stepper) bot.assisted = true;
    }
}

$on_mod(Loaded) {
    syncSettings(false);
}

// ---------- menu window ----------
class BotMenu : public geode::Popup {
    CCNode* m_page = nullptr;
    CCMenu* m_menu = nullptr;
    int m_tab = 0;
    int m_listPage = 0;

    bool init() {
        if (!Popup::init(440.f, 280.f, "square02b_001.png")) return false;
        m_bgSprite->setOpacity(248);
        m_mainLayer->addChild(label("S I D E B O T", 220, 265, .45f), 1);
        this->rebuild();
        return true;
    }

    void text(std::string const& s, float x, float y, float scale = .35f) {
        m_page->addChild(label(s, x, y, scale));
    }

    // runs fn, then redraws next frame so we don't delete the button being clicked
    geode::Function<void()> wrap(geode::Function<void()> fn) {
        return [this, fn = std::move(fn)]() mutable {
            fn();
            Bot::get().revision++;
            syncSettings(true);
            queueInMainThread([self = Ref(this)] { if (self->getParent()) self->rebuild(); });
        };
    }

    void add(char const* title, bool active, float x, float y, float w, geode::Function<void()> fn) {
        auto btn = button(title, active, w, 28, 255, wrap(std::move(fn)));
        btn->setPosition({ x, y });
        m_menu->addChild(btn);
    }

    // label on the left, check square on the right. column 2 = full width
    void toggle(char const* title, bool on, int column, float y, geode::Function<void()> fn) {
        float width = column == 2 ? 308.f : 150.f;
        auto row = box(width, 25, panel());
        auto name = label(title, 9, 14, .34f);
        name->setAnchorPoint({ 0, .5f });
        name->limitLabelWidth(width - 40, .34f, .1f);
        row->addChild(name);
        auto check = box(15, 15, on ? accent() : idle());
        check->setPosition({ width - 14, 12.5f });
        row->addChild(check);
        if (on) {
            auto strip = box(3, 25, accent());
            strip->setPosition({ 1.5f, 12.5f });
            row->addChild(strip);
        }
        auto btn = clickable(row, wrap(std::move(fn)));
        btn->setPosition({ column == 0 ? 192.f : column == 1 ? 350.f : 271.f, y });
        m_menu->addChild(btn);
    }

    void number(char const* title, std::string const& value, float y,
                geode::Function<void()> less, geode::Function<void()> more) {
        auto row = box(308, 25, panel());
        row->setPosition({ 271, y });
        m_page->addChild(row);
        text(title, 200, y);
        add("-", false, 315, y, 26, std::move(less));
        text(value, 355, y);
        add("+", false, 395, y, 26, std::move(more));
    }

    // number with small and big steps
    void stepper(char const* title, int& value, int low, int high, int big, float y, std::string const& shown) {
        auto row = box(308, 25, panel());
        row->setPosition({ 271, y });
        m_page->addChild(row);
        text(title, 170, y, .28f);
        auto change = [&value, low, high](int by) {
            return [&value, low, high, by] { value = std::clamp(value + by, low, high); };
        };
        add("<<", false, 241, y, 24, change(-big));
        add("-", false, 268, y, 24, change(-1));
        text(shown, 320, y, .28f);
        add("+", false, 372, y, 24, change(1));
        add(">>", false, 399, y, 24, change(big));
    }

    void rebuild() {
        auto& bot = Bot::get();
        if (m_page) m_page->removeFromParent();
        m_page = CCNode::create();
        m_mainLayer->addChild(m_page);
        m_menu = CCMenu::create();
        m_menu->setPosition({ 0, 0 });
        m_page->addChild(m_menu, 1);

        m_bgSprite->setColor(backdrop());
        auto bar = [this](float x, float y, float w, float h, ccColor4B color) {
            auto node = box(w, h, color);
            node->setPosition({ x, y });
            m_page->addChild(node);
        };
        bar(58, 130, 100, 240, panel());
        bar(220, 252, 424, 2, accent());
        if (bot.futuristic) {
            auto glow = accent();
            glow.a = 70;
            bar(220, 252, 424, 6, glow);
            bar(220, 278, 420, 2, accent());
            bar(220, 2, 420, 2, accent());
            bar(2, 140, 2, 264, accent());
            bar(438, 140, 2, 264, accent());
        }

        char const* tabs[] = { "Bot", "Macros", "Utils", "Clicks", "Style", "Buttons", "Visual" };
        for (int i = 0; i < 7; i++) {
            auto tab = button(tabs[i], m_tab == i, 88, 25, 255, wrap([this, i] { m_tab = i; }));
            tab->setPosition({ 58.f, 231.f - i * 28.f });
            m_menu->addChild(tab);
        }

        if (m_tab == 0) {
            float y = 234;
            auto row = [&y] { float current = y; y -= 26; return current; };
            float top = row();
            add("Record", bot.mode == Mode::Record, 165, top, 96, [&bot] { bot.startRecording(); });
            add("Play", bot.mode == Mode::Play, 271, top, 96, [&bot] { bot.startPlaying(); });
            add("Stop", false, 377, top, 96, [&bot] { bot.stop(); });
            float second = row();
            toggle("Frame Fixes", bot.frameFixes, 0, second, [&bot] { bot.frameFixes = !bot.frameFixes; });
            toggle("Maintain Gravity", bot.maintainGravity, 1, second, [&bot] {
                bot.maintainGravity = !bot.maintainGravity;
                bot.send(false, 1, true);
                if (bot.maintainGravity) bot.assisted = true;
            });
            toggle("Frame Advance", bot.stepper, 2, row(), [] { toggleStepper(); });
            if (bot.stepper) {
                stepper("Step size", bot.stepSize, 1, 240, 10, row(), fmt::format("{}t", bot.stepSize));
            }
            toggle("Speedhack", bot.speedhack, 2, row(), [&bot] { bot.speedhack = !bot.speedhack; });
            if (bot.speedhack) {
                number("Speed", fmt::format("{:.1f}x", bot.speed), row(),
                    [&bot] { bot.speed = std::max(.1f, bot.speed - .1f); },
                    [&bot] { bot.speed = std::min(10.f, bot.speed + .1f); });
            }
            toggle("TPS Bypass (beta)", bot.tpsBypass, 2, row(), [&bot] {
                bot.tpsBypass = !bot.tpsBypass;
                if (bot.tpsBypass) bot.assisted = true;
            });
            if (bot.tpsBypass) {
                stepper("TPS", bot.tps, 240, 960, 60, row(), fmt::format("{}", bot.tps));
            }
            float bottom = row();
            auto input = TextInput::create(200.f, "Macro name");
            input->setCommonFilter(CommonFilter::Name);
            input->setString(bot.name);
            input->setCallback([&bot](std::string const& s) { bot.name = s.empty() ? "my macro" : s; });
            input->setScale(.75f);
            input->setPosition({ 232, bottom });
            m_page->addChild(input);
            add("Save", false, 385, bottom, 70, [&bot] { notify(bot.save() ? "Saved" : "Nothing to save"); });
        }
        else if (m_tab == 1) {
            auto files = Bot::list();
            int pages = std::max<int>(1, (files.size() + 3) / 4);
            m_listPage = std::clamp(m_listPage, 0, pages - 1);
            if (files.empty()) text("No saved macros yet", 271, 160);
            for (int i = 0; i < 4 && m_listPage * 4 + i < (int)files.size(); i++) {
                auto file = files[m_listPage * 4 + i];
                add(file.c_str(), file == bot.name, 271, 222.f - i * 34.f, 280, [&bot, file] {
                    notify(bot.load(file) ? "Loaded " + file : "Load failed");
                });
            }
            add("<", false, 200, 70, 40, [this] { m_listPage--; });
            text(fmt::format("{}/{}", m_listPage + 1, pages), 271, 70);
            add(">", false, 342, 70, 40, [this] { m_listPage++; });
        }
        else if (m_tab == 2) {
            float y = 232;
            auto row = [&y] { float current = y; y -= 29; return current; };
            auto& f = bot.finder;
            toggle("Pathfinder", f.active, 2, row(), [&bot] {
                bot.finder.active ? bot.stop() : bot.startFinder();
            });
            // the search turns the other tools off, so show only its settings
            if (f.active) {
                stepper("Backstep", f.backstep, 24, 960, 24, row(), fmt::format("{}t", f.backstep));
                stepper("Precision", f.interval, 1, 24, 2, row(), fmt::format("{}t", f.interval));
            }
            else {
            toggle("Noclip", bot.noclip, 2, row(), [&bot] { bot.noclip = !bot.noclip; });
            toggle("Autoclicker", bot.autoclicker, 2, row(), [&bot] {
                bot.autoclicker = !bot.autoclicker;
                if (bot.autoclicker) bot.assisted = true;
                else bot.send(false, 1, true);
            });
            if (bot.autoclicker) {
                toggle("Swift Clicks", bot.swiftAuto, 2, row(), [&bot] {
                    bot.swiftAuto = !bot.swiftAuto;
                    bot.send(false, 1, true);
                });
                if (!bot.swiftAuto) {
                    stepper("Click hold", bot.clickHold, 1, 480, 10, row(), fmt::format("{}t", bot.clickHold));
                }
                stepper("Click gap", bot.clickRelease, 1, 480, 10, row(), fmt::format("{}t", bot.clickRelease));
            }
            toggle("Straight Fly", bot.straightFly, 2, row(), [&bot] {
                bot.straightFly = !bot.straightFly;
                bot.send(false, 1, true);
                if (bot.straightFly) bot.assisted = true;
            });
            if (bot.straightFly) {
                stepper("Fly tolerance", bot.flySense, 1, 50, 5, row(), fmt::format("{:.1f}", bot.flySense / 10.0));
            }
            }
        }
        else if (m_tab == 3) {
            auto mark = [&bot] { if (bot.toolsActive()) bot.assisted = true; };
            auto ticks = [](int t) { return fmt::format("{}t {}ms", t, t * 1000 / 240); };
            float y = 232;
            auto row = [&y] { float current = y; y -= 29; return current; };
            toggle("Auto Swift", bot.autoSwift, 2, row(), [&bot, mark] { bot.autoSwift = !bot.autoSwift; mark(); });
            number("Extra Clicks", fmt::format("{}", bot.extraClicks), row(),
                [&bot] { bot.extraClicks = std::max(0, bot.extraClicks - 1); },
                [&bot, mark] { bot.extraClicks = std::min(50, bot.extraClicks + 1); mark(); });
            toggle("Flip on Death", bot.flipOnDeath, 2, row(), [&bot, mark] { bot.flipOnDeath = !bot.flipOnDeath; mark(); });
            if (bot.flipOnDeath) {
                float both = row();
                toggle("Swift", bot.flipSwift, 0, both, [&bot] { bot.flipSwift = !bot.flipSwift; });
                toggle("Both Players", bot.flipBoth, 1, both, [&bot] { bot.flipBoth = !bot.flipBoth; });
                stepper("Before death", bot.flipBefore, 0, 960, 12, row(), ticks(bot.flipBefore));
                if (!bot.flipSwift) {
                    stepper("Hold for", bot.flipLength, 0, 960, 12, row(),
                        bot.flipLength ? ticks(bot.flipLength) : std::string("stay"));
                }
            }
        }
        else if (m_tab == 4) {
            add(fmt::format("Color: {}", ACCENT_NAMES[std::clamp(bot.accent, 0, 5)]).c_str(), true,
                271, 228, 200, [&bot] { bot.accent = (bot.accent + 1) % 6; });
            float y = 192;
            auto row = [&y] { float current = y; y -= 32; return current; };
            if (bot.showOverlay) {
                stepper("Button size", bot.buttonSize, 50, 250, 25, row(), fmt::format("{}%", bot.buttonSize));
                stepper("Opacity", bot.buttonAlpha, 10, 100, 10, row(), fmt::format("{}%", bot.buttonAlpha));
                stepper("From edge", bot.buttonEdge, 15, 150, 10, row(), fmt::format("{}", bot.buttonEdge));
                stepper("Up / down", bot.buttonHeight, -120, 120, 10, row(), fmt::format("{}", bot.buttonHeight));
            }
            toggle("Futuristic Theme", bot.futuristic, 2, 56, [&bot] { bot.futuristic = !bot.futuristic; });
        }
        else if (m_tab == 5) {
            toggle("All Buttons", bot.showOverlay, 0, 222, [&bot] { bot.showOverlay = !bot.showOverlay; });
            toggle("Status Text", bot.showStatus, 1, 222, [&bot] { bot.showStatus = !bot.showStatus; });
            if (bot.showOverlay) {
                toggle("Right Buttons", bot.rightButtons, 0, 188, [&bot] { bot.rightButtons = !bot.rightButtons; });
                char const* names[] = { "REC", "PLAY", "STOP", "FLIP", "PATH", "MENU", "STEP" };
                // MENU and STEP belong to the right side
                int count = bot.rightButtons ? 7 : 5;
                for (int i = 0; i < count; i++) {
                    toggle(names[i], bot.buttons & (1 << i), i % 2, 154.f - (i / 2) * 34.f,
                        [&bot, i] { bot.buttons ^= (1 << i); });
                }
            }
        }
        else if (m_tab == 6) {
            auto mark = [&bot] { if (bot.toolsActive()) bot.assisted = true; };
            float y = 232;
            auto row = [&y] { float current = y; y -= 29; return current; };
            float top = row();
            toggle("Hitboxes", bot.showHitboxes, 0, top, [&bot, mark] { bot.showHitboxes = !bot.showHitboxes; mark(); });
            if (bot.showHitboxes) {
                toggle("Only On Death", bot.hitboxOnDeath, 1, top, [&bot, mark] { bot.hitboxOnDeath = !bot.hitboxOnDeath; mark(); });
                stepper("Thickness", bot.hitboxWidth, 1, 30, 4, row(), fmt::format("{:.1f}", bot.hitboxWidth / 10.0));
            }
            toggle("Hitbox Trail", bot.showTrail, 2, row(), [&bot, mark] { bot.showTrail = !bot.showTrail; mark(); });
            if (bot.showTrail) {
                stepper("Trail length", bot.trailLength, 20, 960, 60, row(), fmt::format("{}", bot.trailLength));
            }
            toggle("Show Trajectory", bot.showPath, 2, row(), [&bot] { bot.showPath = !bot.showPath; });
            if (bot.showPath) {
                stepper("Path length", bot.pathLength, 60, 2400, 120, row(), fmt::format("{}t", bot.pathLength));
                stepper("Path width", bot.pathWidth, 2, 40, 4, row(), fmt::format("{:.1f}", bot.pathWidth / 10.0));
            }
            toggle("No Death Effect", bot.noDeathEffect, 2, row(), [&bot] { bot.noDeathEffect = !bot.noDeathEffect; });
        }
        text(fmt::format("{}  |  {}  |  {} inputs",
            bot.mode == Mode::Record ? "RECORDING" : bot.mode == Mode::Play ? "PLAYING" : "IDLE",
            bot.name, bot.inputs.size()), 271, 8, .22f);
        handleTouchPriority(this);
    }

public:
    void close() { this->onClose(nullptr); }

    static BotMenu* create() {
        auto ret = new BotMenu();
        if (ret->init()) { ret->autorelease(); return ret; }
        delete ret;
        return nullptr;
    }
};

void openBotMenu() {
    if (!CCScene::get()->getChildByType<BotMenu>(0)) BotMenu::create()->show();
}

// ---------- in-level buttons and trajectory ----------
class BotOverlay : public CCNode {
    CCMenu* m_menu = nullptr;
    CCLabelBMFont* m_status = nullptr;
    Ref<CCDrawNode> m_path;
    CCNode* m_search = nullptr;         // the pathfinder's progress screen
    CCLabelBMFont* m_searchText = nullptr;
    std::deque<CCRect> m_trail;
    int m_trailTick = 0;
    bool m_holding = false;
    std::string m_state;

    bool init() override {
        if (!CCNode::init()) return false;
        auto size = CCDirector::get()->getWinSize();
        m_menu = CCMenu::create();
        m_menu->setPosition({ 0, 0 });
        m_menu->setTouchPriority(-500); // above the game's own touch layer
        this->addChild(m_menu);
        m_status = CCLabelBMFont::create("", "chatFont.fnt");
        m_status->setPosition({ size.width / 2, 12 });
        m_status->setScale(.6f);
        m_status->setOpacity(150);
        this->addChild(m_status);

        m_search = CCNode::create();
        auto shade = CCLayerColor::create({ 16, 7, 34, 245 }, size.width, size.height);
        m_search->addChild(shade);
        m_searchText = CCLabelBMFont::create("", "bigFont.fnt");
        m_searchText->setAlignment(kCCTextAlignmentCenter);
        m_searchText->setScale(.45f);
        m_searchText->setPosition({ size.width / 2, size.height / 2 + 20 });
        m_search->addChild(m_searchText);
        auto searchMenu = CCMenu::create();
        searchMenu->setPosition({ 0, 0 });
        searchMenu->setTouchPriority(-501);
        auto stop = button("STOP", true, 90, 32, 255, [] { Bot::get().stop(); });
        stop->setPosition({ size.width / 2, size.height / 2 - 80 });
        searchMenu->addChild(stop);
        m_search->addChild(searchMenu);
        m_search->setVisible(false);
        this->addChild(m_search, 10);
        this->schedule(schedule_selector(BotOverlay::refresh));
        this->refresh(0);
        return true;
    }

    void add(char const* title, bool active, float x, float y, geode::Function<void()> fn) {
        auto& bot = Bot::get();
        float scale = bot.buttonSize / 100.f;
        auto btn = button(title, active, 40 * scale, 22 * scale, bot.buttonAlpha * 255 / 100, std::move(fn));
        btn->setPosition({ x, y });
        m_menu->addChild(btn);
    }

    void outline(CCRect const& r, ccColor4F const& color) {
        CCPoint a { r.getMinX(), r.getMinY() }, b { r.getMaxX(), r.getMinY() };
        CCPoint c { r.getMaxX(), r.getMaxY() }, d { r.getMinX(), r.getMaxY() };
        m_path->drawSegment(a, b, Bot::get().hitboxWidth / 10.f, color);
        m_path->drawSegment(b, c, Bot::get().hitboxWidth / 10.f, color);
        m_path->drawSegment(c, d, Bot::get().hitboxWidth / 10.f, color);
        m_path->drawSegment(d, a, Bot::get().hitboxWidth / 10.f, color);
    }

    // red = hazard, blue = solid, green = orbs, pads and portals
    void drawHitboxes(PlayLayer* pl) {
        auto& bot = Bot::get();
        auto player = pl->m_player1;
        if (!player) return;

        int tick = static_cast<int>(pl->m_gameState.m_currentProgress);
        if (tick < m_trailTick || !bot.showTrail) m_trail.clear();
        m_trailTick = tick;
        if (bot.showTrail) {
            m_trail.push_back(player->getObjectRect());
            if (m_trail.size() > (size_t)bot.trailLength) m_trail.pop_front();
            for (auto const& rect : m_trail) this->outline(rect, ccc4f(1.f, 1.f, 0.f, .5f));
        }

        if (!bot.showHitboxes || (bot.hitboxOnDeath && !player->m_isDead) || !pl->m_objects) return;

        float x = player->getPositionX();
        int drawn = 0;
        for (auto object : CCArrayExt<GameObject*>(pl->m_objects)) {
            float dx = object->getPositionX() - x;
            if (dx < -500.f || dx > 800.f) continue;
            auto type = object->m_objectType;
            if (type == GameObjectType::Decoration || type == GameObjectType::Modifier
                || type == GameObjectType::Special || type == GameObjectType::EnterEffectObject) continue;

            auto color = ccc4f(0.f, 1.f, .3f, 1.f);
            if (type == GameObjectType::Hazard || type == GameObjectType::AnimatedHazard)
                color = ccc4f(1.f, .15f, .15f, 1.f);
            else if (type == GameObjectType::Solid || type == GameObjectType::Slope)
                color = ccc4f(.2f, .5f, 1.f, 1.f);

            if (object->m_objectRadius > 0.f) {
                // saws and other round hazards
                float radius = object->m_objectRadius * std::abs(object->getScaleX());
                auto center = object->getPosition();
                CCPoint last { center.x + radius, center.y };
                for (int i = 1; i <= 16; i++) {
                    float angle = i * 6.2831853f / 16;
                    CCPoint point { center.x + radius * std::cos(angle), center.y + radius * std::sin(angle) };
                    m_path->drawSegment(last, point, Bot::get().hitboxWidth / 10.f, color);
                    last = point;
                }
            }
            else this->outline(object->getObjectRect(), color);
            if (++drawn >= 1200) break; // keep phones responsive
        }
        this->outline(player->getObjectRect(), ccc4f(1.f, 1.f, 1.f, 1.f));
        if (pl->m_gameState.m_isDualMode && pl->m_player2)
            this->outline(pl->m_player2->getObjectRect(), ccc4f(1.f, 1.f, 1.f, 1.f));
    }

    // the recorded route ahead: purple while holding, white while released
    void drawPath(PlayLayer* pl) {
        auto& bot = Bot::get();
        if (!m_path) {
            if (!pl->m_objectLayer) return;
            m_path = CCDrawNode::create();
            pl->m_objectLayer->addChild(m_path, 1000);
        }
        m_path->clear();
        this->drawHitboxes(pl);
        if (!bot.showPath || bot.finder.active) return;
        float width = bot.pathWidth / 10.f;
        auto color = accent();

        int tick = static_cast<int>(pl->m_gameState.m_currentProgress);
        size_t next = 0;
        bool held = false;
        CCPoint last;
        bool first = true;
        int count = 0;
        for (auto it = bot.fixes.lower_bound(tick); it != bot.fixes.end() && it->first < tick + bot.pathLength; ++it) {
            while (next < bot.inputs.size() && bot.inputs[next].tick <= it->first) {
                auto const& in = bot.inputs[next++];
                if (in.button == 1 && in.p1) held = in.down;
            }
            if (count++ % 4) continue;
            auto point = ccp(it->second.p1.x, it->second.p1.y);
            if (!first) {
                m_path->drawSegment(last, point, width,
                    held ? ccc4f(color.r / 255.f, color.g / 255.f, color.b / 255.f, 1.f)
                         : ccc4f(1.f, 1.f, 1.f, .8f));
            }
            last = point;
            first = false;
        }
    }

    void refresh(float) {
        auto& bot = Bot::get();
        auto pl = PlayLayer::get();
        if (!pl) return;
        if (!bot.stepper && m_holding) {
            m_holding = false;
            pl->handleButton(false, 1, true);
        }
        this->drawPath(pl);
        bool searching = bot.finder.active;
        this->setVisible(bot.showOverlay || searching);
        m_menu->setVisible(bot.showOverlay && !searching);
        m_menu->setEnabled(bot.showOverlay && !searching);
        m_search->setVisible(searching);
        if (searching) {
            auto const& f = bot.finder;
            m_searchText->setString(fmt::format(
                "PATHFINDING\n\nStage {}   Best {:.1f}%\nAttempt {}\n{}",
                f.nodes.size() + 1, f.bestPercent, f.attempts, f.trying).c_str());
            m_searchText->limitLabelWidth(CCDirector::get()->getWinSize().width - 40, .45f, .1f);
        }
#ifdef GEODE_IS_DESKTOP
        if (bot.showOverlay && !pl->m_isPaused) PlatformToolbox::showCursor();
#endif
        auto status = fmt::format("tick {}  inputs {}", pl->m_gameState.m_currentProgress, bot.inputs.size());
        m_status->setString(status.c_str());
        m_status->setVisible(bot.showStatus && !searching);

        auto state = fmt::format("{}{}{}{}{}{}", (int)bot.mode, bot.flipOnDeath, bot.stepper,
            m_holding, bot.finder.active, bot.revision);
        if (state == m_state) return;
        m_state = state;
        // defer: refresh can be triggered by one of these buttons
        queueInMainThread([self = Ref(this)] { self->build(); });
    }

    void build() {
        auto& bot = Bot::get();
        auto size = CCDirector::get()->getWinSize();
        float left = bot.buttonEdge, right = size.width - bot.buttonEdge;
        float mid = size.height / 2 + bot.buttonHeight;
        float gap = 26.f * bot.buttonSize / 100.f;
        m_menu->removeAllChildren();

        float y = mid + gap * 2;
        auto side = [&](int bit, char const* title, bool active, float x, geode::Function<void()> fn) {
            if (!(bot.buttons & (1 << bit))) return;
            add(title, active, x, y, std::move(fn));
            y -= gap;
        };
        side(0, "REC", bot.mode == Mode::Record, left, [&bot] { bot.startRecording(); });
        side(1, "PLAY", bot.mode == Mode::Play, left, [&bot] { bot.startPlaying(); });
        side(2, "STOP", false, left, [&bot] { bot.stop(); });
        side(3, "FLIP", bot.flipOnDeath, left, [&bot] { bot.flipOnDeath = !bot.flipOnDeath; });
        side(4, "PATH", bot.finder.active, left, [&bot] {
            bot.finder.active ? bot.stop() : bot.startFinder();
        });

        if (bot.rightButtons) {
            y = mid + gap * 2;
            side(5, "MENU", false, right, [] { pauseAndOpen(); });
            side(6, "STEP", bot.stepper, right, [] { toggleStepper(); });
        }
        if (bot.stepper) {
            add("NEXT", false, right, mid - gap, [&bot] { bot.stepOnce = true; });
            add("BACK", false, right, mid - gap * 3, [&bot] { bot.backstep(); });
            add("HOLD", m_holding, right, mid - gap * 2, [this] {
                m_holding = !m_holding;
                // counts as a real press so it survives respawns and recording
                if (auto pl = PlayLayer::get()) pl->handleButton(m_holding, 1, true);
            });
        }
    }

public:
    // the pause menu sits above us, so stop taking touches while it is open
    void disableButtons() { m_menu->setEnabled(false); }

    static BotOverlay* create() {
        auto ret = new BotOverlay();
        if (ret->init()) { ret->autorelease(); return ret; }
        delete ret;
        return nullptr;
    }
};

class $modify(OverlayPlayLayer, PlayLayer) {
    void setupHasCompleted() {
        PlayLayer::setupHasCompleted();
        if (m_uiLayer) m_uiLayer->addChild(BotOverlay::create(), 100);
    }
};

class $modify(BotPauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();
        if (auto pl = PlayLayer::get(); pl && pl->m_uiLayer) {
            if (auto overlay = pl->m_uiLayer->getChildByType<BotOverlay>(0)) overlay->disableButtons();
        }
        auto menu = CCMenu::create();
        menu->setPosition({ 0, 0 });
        auto btn = button("BOT", false, 46, 28, 255, [] { openBotMenu(); });
        btn->setPosition({ 40.f, CCDirector::get()->getWinSize().height - 25.f });
        menu->addChild(btn);
        this->addChild(menu, 20);
    }
};

$execute {
    auto bind = [](std::string key, void (*fn)()) {
        listenForKeybindSettingPresses(std::move(key), [fn](Keybind const&, bool down, bool repeat, double) {
            // don't fire while the window is open (you may be typing a macro name)
            if (down && !repeat && PlayLayer::get() && !CCScene::get()->getChildByType<BotMenu>(0)) fn();
        });
    };
    // listen to the keyboard directly, ahead of other mods' binds on the same key
    KeyboardInputEvent().listen([](KeyboardInputData& data) {
        if (data.action != KeyboardInputData::Action::Press || !PlayLayer::get()) return false;
        if (CCIMEDispatcher::sharedDispatcher()->hasDelegate()) return false; // typing
        Keybind pressed(data.key, data.modifiers);
        auto binds = Mod::get()->getSettingValue<std::vector<Keybind>>("key-open");
        if (std::find(binds.begin(), binds.end(), pressed) == binds.end()) return false;
        if (auto menu = CCScene::get()->getChildByType<BotMenu>(0)) menu->close();
        else pauseAndOpen();
        return true;
    }, Priority::VeryEarly).leak();
    bind("key-record", [] { auto& b = Bot::get(); b.mode == Mode::Record ? b.stop() : b.startRecording(); });
    bind("key-play", [] { auto& b = Bot::get(); b.mode == Mode::Play ? b.stop() : b.startPlaying(); });
    bind("key-step", [] { toggleStepper(); });
    bind("key-next", [] { Bot::get().stepOnce = true; });
    bind("key-back", [] { Bot::get().backstep(); });
}
