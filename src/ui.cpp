#include "bot.hpp"
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/loader/SettingV3.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/TextInput.hpp>
#include <Geode/utils/file.hpp>
#include <algorithm>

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
    auto json = matjson::makeObject({ { "inputs", in }, { "fixes", fx } });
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
    CCMenuItemSpriteExtra* button(char const* text, bool active, float scale, geode::Function<void()> fn) {
        auto spr = ButtonSprite::create(text, "bigFont.fnt", active ? "GJ_button_02.png" : "GJ_button_04.png", .8f);
        spr->setScale(scale);
        return CCMenuItemExt::createSpriteExtra(spr, [fn = std::move(fn)](auto) mutable { fn(); });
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

// ---------- PC-style window ----------
class BotMenu : public geode::Popup {
    CCNode* m_page = nullptr;
    CCMenu* m_menu = nullptr;
    int m_tab = 0;
    int m_listPage = 0;

    bool init() {
        if (!Popup::init(440.f, 280.f, "GJ_square05.png")) return false;
        this->setTitle("SideBot.exe");
        this->rebuild();
        return true;
    }

    void text(std::string const& s, float x, float y, float scale) {
        auto label = CCLabelBMFont::create(s.c_str(), "chatFont.fnt");
        label->setScale(scale);
        label->setPosition({ x, y });
        m_page->addChild(label);
    }

    void add(char const* title, bool active, float x, float y, geode::Function<void()> fn, float scale = .6f) {
        auto btn = button(title, active, scale, [this, fn = std::move(fn)]() mutable {
            fn();
            // rebuild next frame so we don't delete the button being clicked
            queueInMainThread([self = Ref(this)] { if (self->getParent()) self->rebuild(); });
        });
        btn->setPosition({ x, y });
        m_menu->addChild(btn);
    }

    void rebuild() {
        auto& bot = Bot::get();
        if (m_page) m_page->removeFromParent();
        m_page = CCNode::create();
        m_mainLayer->addChild(m_page);
        m_menu = CCMenu::create();
        m_menu->setPosition({ 0, 0 });
        m_page->addChild(m_menu, 1);

        // sidebar tabs
        char const* tabs[] = { "Record", "Macros", "Tools", "Clicks", "Finder" };
        for (int i = 0; i < 5; i++) {
            add(tabs[i], m_tab == i, 52.f, 215.f - i * 40.f, [this, i] { m_tab = i; });
        }

        if (m_tab == 0) {
            add("Record", bot.mode == Mode::Record, 160, 210, [&bot] { bot.startRecording(); });
            add("Play", bot.mode == Mode::Play, 260, 210, [&bot] { bot.startPlaying(); });
            add("Stop", false, 355, 210, [&bot] { bot.stop(); });
            add("Frame Fixes", bot.frameFixes, 195, 160, [&bot] { bot.frameFixes = !bot.frameFixes; });
            add("Flip on Death", bot.flipOnDeath, 335, 160, [&bot] { bot.flipOnDeath = !bot.flipOnDeath; });
            auto input = TextInput::create(180.f, "Macro name");
            input->setCommonFilter(CommonFilter::Name);
            input->setString(bot.name);
            input->setCallback([&bot](std::string const& s) { bot.name = s.empty() ? "my macro" : s; });
            input->setPosition({ 220, 105 });
            m_page->addChild(input);
            add("Save", false, 365, 105, [&bot] { notify(bot.save() ? "Saved" : "Nothing to save"); });
        }
        else if (m_tab == 1) {
            auto files = Bot::list();
            int pages = std::max<int>(1, (files.size() + 3) / 4);
            m_listPage = std::clamp(m_listPage, 0, pages - 1);
            if (files.empty()) text("No saved macros yet", 270, 160, .9f);
            for (int i = 0; i < 4 && m_listPage * 4 + i < (int)files.size(); i++) {
                auto file = files[m_listPage * 4 + i];
                add(file.c_str(), file == bot.name, 270, 215.f - i * 35.f, [&bot, file] {
                    notify(bot.load(file) ? "Loaded " + file : "Load failed");
                }, .5f);
            }
            add("<", false, 190, 68, [this] { m_listPage--; });
            text(fmt::format("{}/{}", m_listPage + 1, pages), 270, 68, .8f);
            add(">", false, 350, 68, [this] { m_listPage++; });
        }
        else if (m_tab == 2) {
            add("Frame Stepper", bot.stepper, 195, 210, [] { toggleStepper(); });
            add("Noclip", bot.noclip, 345, 210, [&bot] { bot.noclip = !bot.noclip; });
            add("Autoclicker", bot.autoclicker, 195, 165, [&bot] {
                bot.autoclicker = !bot.autoclicker;
                if (bot.autoclicker) bot.assisted = true;
                else bot.send(false, 1, true);
            });
            add("Side Buttons", bot.showOverlay, 345, 165, [&bot] { bot.showOverlay = !bot.showOverlay; });
            add("Speedhack", bot.speedhack, 195, 120, [&bot] { bot.speedhack = !bot.speedhack; });
            add("-", false, 300, 120, [&bot] { bot.speed = std::max(.1f, bot.speed - .1f); });
            text(fmt::format("{:.1f}x", bot.speed), 345, 120, .9f);
            add("+", false, 390, 120, [&bot] { bot.speed = std::min(2.f, bot.speed + .1f); });
        }

        else if (m_tab == 3) {
            auto mark = [&bot] { if (bot.toolsActive()) bot.assisted = true; };
            text("Flip on Death:", 165, 215, .8f);
            add("Swift", bot.flipSwift, 270, 215, [&bot] { bot.flipSwift = !bot.flipSwift; });
            add("Both", bot.flipBoth, 360, 215, [&bot] { bot.flipBoth = !bot.flipBoth; });
            add("Auto Swift", bot.autoSwift, 190, 170, [&bot, mark] { bot.autoSwift = !bot.autoSwift; mark(); });
            add("Swift Autoclick", bot.swiftAuto, 340, 170, [&bot] {
                bot.swiftAuto = !bot.swiftAuto;
                bot.send(false, 1, true);
            });
            add("Straight Fly", bot.straightFly, 190, 125, [&bot, mark] {
                bot.straightFly = !bot.straightFly; bot.send(false, 1, true); mark();
            });
            add("Keep Gravity", bot.maintainGravity, 340, 125, [&bot, mark] {
                bot.maintainGravity = !bot.maintainGravity; bot.send(false, 1, true); mark();
            });
            text("Extra Clicks", 175, 75, .8f);
            add("-", false, 260, 75, [&bot] { bot.extraClicks = std::max(0, bot.extraClicks - 1); });
            text(fmt::format("{}", bot.extraClicks), 305, 75, .9f);
            add("+", false, 350, 75, [&bot, mark] { bot.extraClicks = std::min(10, bot.extraClicks + 1); mark(); });
        }

        else {
            auto& f = bot.finder;
            add("Find Path", f.active, 195, 220, [&bot] { bot.startFinder(); });
            add("Stop", false, 345, 220, [&bot] { bot.stop(); });
            auto row = [this](char const* title, int& value, int step, int low, int high, float y) {
                text(title, 190, y, .8f);
                add("-", false, 290, y, [&value, step, low] { value = std::max(low, value - step); });
                text(fmt::format("{}", value), 340, y, .9f);
                add("+", false, 390, y, [&value, step, high] { value = std::min(high, value + step); });
            };
            row("Lookahead (clicks)", f.lookahead, 1, 1, 100, 180);
            row("Ticks per click", f.interval, 1, 1, 60, 140);
            row("Search speed", f.speed, 1, 1, 10, 100);
            add("Auto Widen", f.autoWiden, 270, 60, [&f] { f.autoWiden = !f.autoWiden; });
        }

        text(fmt::format("> {} | {} | inputs: {}",
            bot.mode == Mode::Record ? "RECORDING" : bot.mode == Mode::Play ? "PLAYING" : "IDLE",
            bot.name, bot.inputs.size()), 220, 28, .7f);
        handleTouchPriority(this);
    }

public:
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

// ---------- in-level side buttons ----------
class BotOverlay : public CCNode {
    CCMenu* m_menu = nullptr;
    CCLabelBMFont* m_status = nullptr;
    bool m_holding = false;
    std::string m_state;

    bool init() override {
        if (!CCNode::init()) return false;
        auto size = CCDirector::get()->getWinSize();
        m_menu = CCMenu::create();
        m_menu->setPosition({ 0, 0 });
        this->addChild(m_menu);
        m_status = CCLabelBMFont::create("", "chatFont.fnt");
        m_status->setPosition({ size.width / 2, 12 });
        m_status->setScale(.6f);
        m_status->setOpacity(150);
        this->addChild(m_status);
        this->schedule(schedule_selector(BotOverlay::refresh));
        this->refresh(0);
        return true;
    }

    void add(char const* title, bool active, float x, float y, geode::Function<void()> fn) {
        auto btn = button(title, active, .55f, std::move(fn));
        btn->setOpacity(170);
        btn->setPosition({ x, y });
        m_menu->addChild(btn);
    }

    void refresh(float) {
        auto& bot = Bot::get();
        auto pl = PlayLayer::get();
        if (!pl) return;
        if (!bot.stepper && m_holding) {
            m_holding = false;
            pl->handleButton(false, 1, true);
        }
        this->setVisible(bot.showOverlay);
        m_menu->setEnabled(bot.showOverlay);
#ifdef GEODE_IS_DESKTOP
        if (bot.showOverlay && !pl->m_isPaused) PlatformToolbox::showCursor();
#endif
        auto const& f = bot.finder;
        auto status = f.active
            ? fmt::format("searching: best {:.1f}%  deaths {}  lookahead {}", f.bestPercent, f.attempts, f.window)
            : fmt::format("tick {}  inputs {}", pl->m_gameState.m_currentProgress, bot.inputs.size());
        m_status->setString(status.c_str());

        auto state = fmt::format("{}{}{}{}{}", (int)bot.mode, bot.flipOnDeath, bot.stepper, m_holding, bot.finder.active);
        if (state == m_state) return;
        m_state = state;
        // defer: refresh can be triggered by one of these buttons
        queueInMainThread([self = Ref(this)] { self->build(); });
    }

    void build() {
        auto& bot = Bot::get();
        auto size = CCDirector::get()->getWinSize();
        float left = 34.f, right = size.width - 34.f, mid = size.height / 2;
        m_menu->removeAllChildren();

        add("REC", bot.mode == Mode::Record, left, mid + 45, [&bot] { bot.startRecording(); });
        add("PLAY", bot.mode == Mode::Play, left, mid + 10, [&bot] { bot.startPlaying(); });
        add("STOP", false, left, mid - 25, [&bot] { bot.stop(); });
        add("FLIP", bot.flipOnDeath, left, mid - 60, [&bot] { bot.flipOnDeath = !bot.flipOnDeath; });

        add("PATH", bot.finder.active, left, mid - 95, [&bot] {
            bot.finder.active ? bot.stop() : bot.startFinder();
        });

        add("MENU", false, right, mid + 45, [] { pauseAndOpen(); });
        add("STEP", bot.stepper, right, mid + 10, [] { toggleStepper(); });
        if (bot.stepper) {
            add("NEXT", false, right, mid - 25, [&bot] { bot.stepOnce = true; });
            add("HOLD", m_holding, right, mid - 60, [this] {
                m_holding = !m_holding;
                // counts as a real press so it survives respawns and recording
                if (auto pl = PlayLayer::get()) pl->handleButton(m_holding, 1, true);
            });
        }
    }

public:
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
        auto menu = CCMenu::create();
        menu->setPosition({ 0, 0 });
        auto btn = button("BOT", false, .7f, [] { openBotMenu(); });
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
    bind("key-menu", [] { pauseAndOpen(); });
    bind("key-record", [] { auto& b = Bot::get(); b.mode == Mode::Record ? b.stop() : b.startRecording(); });
    bind("key-play", [] { auto& b = Bot::get(); b.mode == Mode::Play ? b.stop() : b.startPlaying(); });
    bind("key-step", [] { toggleStepper(); });
    bind("key-next", [] { Bot::get().stepOnce = true; });
}
