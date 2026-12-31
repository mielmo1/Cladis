#include "bot.hpp"
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/loader/SettingV3.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/TextInput.hpp>
#include <Geode/utils/file.hpp>
#include <asp/fs/fs.hpp>
#include <Geode/utils/Keyboard.hpp>
#include <Geode/loader/Priority.hpp>
#include <algorithm>
#include <cctype>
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
    auto json = matjson::makeObject({ { "inputs", in }, { "fixes", fx } });
    auto dir = Mod::get()->getSaveDir() / "macros";
    if (!file::createDirectoryAll(dir)) return false;
    return file::writeString(dir / (name + ".json"), json.dump(matjson::NO_INDENTATION)).isOk();
}

bool Bot::saveNew() {
    if (inputs.empty()) return false;
    auto lower = [](std::string s) {
        for (auto& c : s) c = std::tolower(static_cast<unsigned char>(c));
        return s;
    };
    auto files = list();
    auto taken = [&](std::string const& wanted) {
        return std::any_of(files.begin(), files.end(),
            [&](std::string const& file) { return lower(file) == lower(wanted); });
    };
    if (taken(name)) {
        auto base = name;
        auto mark = base.rfind(" v");
        if (mark != std::string::npos && mark + 2 < base.size() && std::all_of(base.begin() + mark + 2, base.end(),
                [](unsigned char c) { return std::isdigit(c); })) {
            base.erase(mark);
        }
        int number = 2;
        while (taken(base + " v" + std::to_string(number))) number++;
        name = base + " v" + std::to_string(number);
    }
    return save();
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

bool Bot::merge(std::string const& second) {
    if (inputs.empty()) return false;
    auto baseInputs = inputs;
    auto baseFixes = fixes;
    auto baseName = name;
    if (!load(second)) {
        inputs = baseInputs;
        fixes = baseFixes;
        name = baseName;
        return false;
    }

    // use the second macro's own P2 side if it has one, otherwise move its P1 over
    bool hasP2 = std::any_of(inputs.begin(), inputs.end(), [](Input const& i) { return !i.p1; });
    std::vector<Input> merged;
    for (auto const& in : baseInputs) {
        if (in.p1) merged.push_back(in);
    }
    for (auto in : inputs) {
        if (in.p1 == hasP2) continue;
        in.p1 = false;
        merged.push_back(in);
    }
    std::stable_sort(merged.begin(), merged.end(),
        [](Input const& a, Input const& b) { return a.tick < b.tick; });

    // P1 positions come from the first macro, P2 positions from the second
    for (auto& [tick, fix] : baseFixes) {
        auto it = fixes.find(tick);
        fix.dual = hasP2 && it != fixes.end() && it->second.dual;
        if (fix.dual) fix.p2 = it->second.p2;
    }

    inputs = std::move(merged);
    fixes = std::move(baseFixes);
    name = baseName + " merged";
    return saveNew();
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
        sync("swift-auto", b.swiftAuto, save);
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
        sync("cbf-steps", b.cbfSteps, save); sync("follow", b.follow, save); sync("finder-fast", f.fast, save); sync("finder-level-view", f.levelView, save); sync("finder-budget-2", f.budget, save);
    }

    ccColor4F toFloat(ccColor4B c, float alpha) {
        return { c.r / 255.f, c.g / 255.f, c.b / 255.f, alpha };
    }

    CCDrawNode* canvas() {
        auto draw = CCDrawNode::create();
        draw->setBlendFunc({ GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA });
        return draw;
    }

    // a panel with two cut corners and a glowing edge (plain rectangle with the theme off)
    CCNode* box(float w, float h, ccColor4B color) {
        auto node = CCNode::create();
        node->setContentSize({ w, h });
        node->ignoreAnchorPointForPosition(false);
        node->setAnchorPoint({ .5f, .5f });
        auto draw = canvas();
        node->addChild(draw, -1);

        bool neon = Bot::get().futuristic;
        float cut = neon ? std::min({ 9.f, h * .35f, w * .35f }) : 0.f;
        CCPoint points[6] = { { cut, 0 }, { w, 0 }, { w, h - cut }, { w - cut, h }, { 0, h }, { 0, cut } };
        float alpha = color.a / 255.f;
        bool edged = neon && w > 8 && h > 8;
        auto edge = toFloat(accent(), edged ? alpha * .85f : 0.f);
        draw->drawPolygon(points, 6, toFloat(color, alpha), edged ? .5f : 0.f, edge);
        if (edged) {
            auto glow = toFloat(accent(), alpha * .08f);
            for (int i = 0; i < 6; i++) draw->drawSegment(points[i], points[(i + 1) % 6], 1.8f, glow);
        }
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

// ---------- button layout and keys ----------
namespace {
    // one press of - or +: steps of 0.1, getting finer below 0.1, down to 0.0001
    float nextSpeed(float speed, int direction) {
        double unit = std::pow(10.0, std::floor(std::log10(speed * (direction > 0 ? 1.001 : 0.999))));
        double value = speed + direction * std::clamp(unit, 0.0001, 0.1);
        return static_cast<float>(std::clamp(std::round(value * 10000.0) / 10000.0, 0.0001, 10.0));
    }
    constexpr int ACTIONS = 10;
    constexpr int KEY_ACTIONS = 29;
    constexpr char const* ACTIONS_NAMES[KEY_ACTIONS] = {
        "REC", "PLAY", "STOP", "FLIP", "PATH", "MENU", "STEP", "NEXT", "BACK", "HOLD",
        "SPEEDHACK", "SPEED UP", "SPEED DOWN", "NOCLIP", "AUTOCLICK", "STRAIGHT FLY", "AUTO SWIFT",
        "HITBOXES", "TRAIL", "TRAJECTORY", "FRAME FIXES", "GRAVITY", "NO DEATH FX",
        "BLUE ORB", "BLACK ORB", "PINK DASH", "EASY UFO", "BLUE PAD", "FOLLOW" };
    int g_waiting = -1;         // button waiting for a key after a right click

    std::string savedName(char const* what, int i) { return fmt::format("{}-{}", what, i); }
    std::string boundKey(int i) { return Mod::get()->getSavedValue<std::string>(savedName("bind", i), ""); }
    void setBoundKey(int i, std::string const& key) { Mod::get()->setSavedValue<std::string>(savedName("bind", i), key); }

    // 0-6 use the old bit mask, 7-9 belong to frame advance, the rest are opt-in
    bool sideOn(int i) {
        auto& bot = Bot::get();
        if (i < 7) return (bot.buttons & (1 << i)) && (bot.rightButtons || (i != 5 && i != 6));
        if (i < ACTIONS) return true;
        return Mod::get()->getSavedValue<bool>(fmt::format("side-{}", i), false);
    }

    // where a button goes if the player has not dragged it anywhere
    CCPoint defaultSpot(int i) {
        auto& bot = Bot::get();
        auto size = CCDirector::get()->getWinSize();
        float left = bot.buttonEdge, right = size.width - bot.buttonEdge;
        float mid = size.height / 2 + bot.buttonHeight;
        float gap = 26.f * bot.buttonSize / 100.f;
        if (i >= ACTIONS) { // extra buttons fill columns from the left, inwards
            int before = 0;
            for (int other = ACTIONS; other < i; other++) if (sideOn(other)) before++;
            return { left + gap * 1.8f * (1 + before / 6), mid + gap * 2 - gap * (before % 6) };
        }
        if (i == 7) return { right, mid - gap };
        if (i == 9) return { right, mid - gap * 2 };
        if (i == 8) return { right, mid - gap * 3 };
        int above = 0;
        for (int bit = i < 5 ? 0 : 5; bit < i; bit++) if (bot.buttons & (1 << bit)) above++;
        return { i < 5 ? left : right, mid + gap * 2 - gap * above };
    }

    // positions are saved as a fraction of the screen, so they fit any device
    CCPoint spot(int i) {
        auto x = Mod::get()->getSavedValue<double>(savedName("pos-x", i), -1.0);
        auto y = Mod::get()->getSavedValue<double>(savedName("pos-y", i), -1.0);
        if (x < 0 || y < 0) return defaultSpot(i);
        auto size = CCDirector::get()->getWinSize();
        return { static_cast<float>(x * size.width), static_cast<float>(y * size.height) };
    }

    int ownSize(int i) { return static_cast<int>(Mod::get()->getSavedValue<int>(savedName("scale", i), 100)); }
    float buttonScale(int i) { return Bot::get().buttonSize / 100.f * ownSize(i) / 100.f; }

    void resetPlacement() {
        for (int i = 0; i < KEY_ACTIONS; i++) {
            Mod::get()->setSavedValue<double>(savedName("pos-x", i), -1.0);
            Mod::get()->setSavedValue<double>(savedName("pos-y", i), -1.0);
            Mod::get()->setSavedValue<int>(savedName("scale", i), 100);
        }
    }

    int actionAt(CCMenu* menu, CCPoint const& world) {
        if (!menu) return -1;
        auto local = menu->convertToNodeSpace(world);
        for (int i = 0; i < KEY_ACTIONS; i++) {
            auto node = menu->getChildByID(savedName("action", i));
            if (node && node->boundingBox().containsPoint(local)) return i;
        }
        return -1;
    }
}

// drag the side buttons anywhere; tap one and use - / + to resize it
class LayoutEditor : public geode::Popup {
    CCNode* m_items[KEY_ACTIONS] = {};
    CCNode* m_holder = nullptr;
    int m_selected = -1;
    bool m_dragging = false;
    CCPoint m_offset;

    bool init() {
        auto size = CCDirector::get()->getWinSize();
        if (!Popup::init(size.width, size.height, "square02b_001.png")) return false;
        m_bgSprite->setColor({ 16, 7, 34 });
        m_bgSprite->setOpacity(240);
        m_closeBtn->setVisible(false);
        m_mainLayer->addChild(label("Drag to move. Tap, then - / + to resize.", size.width / 2, size.height - 20, .35f));
        m_holder = CCNode::create();
        m_mainLayer->addChild(m_holder);

        auto menu = CCMenu::create();
        menu->setPosition({ 0, 0 });
        m_mainLayer->addChild(menu, 2);
        auto control = [&](char const* title, float x, geode::Function<void()> fn) {
            auto btn = button(title, false, 56, 28, 255, std::move(fn));
            btn->setPosition({ size.width / 2 + x, 24 });
            menu->addChild(btn);
        };
        control("-", -96, [this] { this->resize(-10); });
        control("+", -32, [this] { this->resize(10); });
        control("Reset", 32, [this] { resetPlacement(); m_selected = -1; this->repaint(); });
        control("Done", 96, [this] { this->onClose(nullptr); });
        this->repaint();
        handleTouchPriority(this);
        return true;
    }

    void resize(int by) {
        if (m_selected < 0) return;
        Mod::get()->setSavedValue<int>(savedName("scale", m_selected), std::clamp(ownSize(m_selected) + by, 50, 300));
        this->repaint();
    }

    void repaint() {
        m_holder->removeAllChildren();
        for (int i = 0; i < KEY_ACTIONS; i++) {
            m_items[i] = nullptr;
            if (!sideOn(i)) continue;
            float scale = buttonScale(i);
            auto node = box(40 * scale, 22 * scale, i == m_selected ? accent() : idle());
            auto name = label(ACTIONS_NAMES[i], 20 * scale, 11 * scale + 1, .36f);
            name->limitLabelWidth(40 * scale - 4, .36f * scale, .1f);
            node->addChild(name);
            node->setPosition(m_mainLayer->convertToNodeSpace(spot(i)));
            m_holder->addChild(node);
            m_items[i] = node;
        }
    }

    bool ccTouchBegan(CCTouch* touch, CCEvent*) override {
        auto point = m_mainLayer->convertToNodeSpace(touch->getLocation());
        for (int i = 0; i < KEY_ACTIONS; i++) {
            if (!m_items[i] || !m_items[i]->boundingBox().containsPoint(point)) continue;
            m_selected = i;
            m_dragging = true;
            this->repaint();
            m_offset = ccpSub(m_items[i]->getPosition(), point);
            break;
        }
        return true;
    }

    void ccTouchMoved(CCTouch* touch, CCEvent*) override {
        if (!m_dragging || m_selected < 0 || !m_items[m_selected]) return;
        auto point = m_mainLayer->convertToNodeSpace(touch->getLocation());
        m_items[m_selected]->setPosition(ccpAdd(point, m_offset));
    }

    void ccTouchEnded(CCTouch*, CCEvent*) override { this->drop(); }
    void ccTouchCancelled(CCTouch*, CCEvent*) override { this->drop(); }

    void drop() {
        if (!m_dragging || m_selected < 0 || !m_items[m_selected]) return;
        m_dragging = false;
        auto size = CCDirector::get()->getWinSize();
        auto world = m_mainLayer->convertToWorldSpace(m_items[m_selected]->getPosition());
        Mod::get()->setSavedValue<double>(savedName("pos-x", m_selected), std::clamp(world.x / size.width, 0.f, 1.f));
        Mod::get()->setSavedValue<double>(savedName("pos-y", m_selected), std::clamp(world.y / size.height, 0.f, 1.f));
    }

    void onClose(CCObject* sender) override {
        Bot::get().revision++; // redraw the in-level buttons
        Popup::onClose(sender);
    }

public:
    static LayoutEditor* create() {
        auto ret = new LayoutEditor();
        if (ret->init()) { ret->autorelease(); return ret; }
        delete ret;
        return nullptr;
    }
};

// ---------- menu window ----------
namespace { void redrawOverlay(); }

class BotMenu : public geode::Popup {
    CCNode* m_page = nullptr;
    CCMenu* m_menu = nullptr;
    int m_tab = 0;
    int m_listPage = 0;
    int m_utilPage = 0;
    bool m_orbs = false;        // Utils sub-category
    int m_view = 0;             // macros tab: 0 list, 1 one macro, 2 editor
    int m_editPage = 0, m_editStep = 1;
    bool m_confirmDelete = false;
    std::string m_selected, m_rename;
    std::string m_typed, m_query;   // tool search box
    std::string m_macroTyped, m_macroQuery; // macro search box
    int m_keyPage = 0;
    int m_findPage = 0, m_mobilePage = 0;
    std::string m_find, m_findTyped;     // menu wide search

    bool init() {
        m_noElasticity = true; // the opening animation would undo the scale
        if (!Popup::init(440.f, 310.f, "square02b_001.png")) return false;
        m_bgSprite->setOpacity(248);
        m_mainLayer->setScale(.78f);
        m_mainLayer->addChild(label("S I D E B O T", 110, 295, .45f), 1);
        this->rebuild();
        return true;
    }

    void text(std::string const& s, float x, float y, float scale = .35f) {
        m_page->addChild(label(s, x, y, scale));
    }

    // runs fn, then redraws next frame so we don't delete the button being clicked
    geode::Function<void()> wrap(geode::Function<void()> fn) {
        return [this, fn = std::move(fn)]() mutable {
            auto& bot = Bot::get();
            int edge = bot.buttonEdge, height = bot.buttonHeight;
            fn();
            if (edge != bot.buttonEdge || height != bot.buttonHeight) {
                for (int i = 0; i < KEY_ACTIONS; i++) { // forget dragged positions
                    Mod::get()->setSavedValue<double>(savedName("pos-x", i), -1.0);
                    Mod::get()->setSavedValue<double>(savedName("pos-y", i), -1.0);
                }
            }
            bot.revision++;
            syncSettings(true);
            redrawOverlay();
            queueInMainThread([self = Ref(this)] { if (self->getParent()) self->rebuild(); });
        };
    }

    void add(char const* title, bool active, float x, float y, float w, geode::Function<void()> fn) {
        auto btn = button(title, active, w, w <= 30 ? 21 : 28, 255, wrap(std::move(fn)));
        btn->setPosition({ x, y });
        m_menu->addChild(btn);
    }

    // label on the left, check square on the right. column 2 = full width
    CCMenuItemSpriteExtra* toggle(char const* title, bool on, int column, float y, geode::Function<void()> fn) {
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
        return btn;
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

    // - and + around a box you can type the speed into
    void speedRow(float y) {
        auto& bot = Bot::get();
        auto row = box(308, 25, panel());
        row->setPosition({ 271, y });
        m_page->addChild(row);
        text("Speed", 200, y);
        add("-", false, 315, y, 26, [&bot] { bot.speed = nextSpeed(bot.speed, -1); });
        add("+", false, 395, y, 26, [&bot] { bot.speed = nextSpeed(bot.speed, 1); });

        auto input = TextInput::create(84.f, "0.5");
        input->setCommonFilter(CommonFilter::Float);
        input->setMaxCharCount(8);
        input->setString(fmt::format("{:g}", bot.speed));
        input->setCallback([&bot](std::string const& typed) {
            // half typed values such as "0." are ignored until they are in range
            auto parsed = geode::utils::numFromString<float>(typed);
            if (!parsed) return;
            float value = parsed.unwrap();
            if (value < 0.0001f || value > 10.f) return;
            bot.speed = value;
            Mod::get()->setSavedValue<double>("speed", value);
        });
        input->setScale(.6f);
        input->setPosition({ 355, y });
        m_page->addChild(input);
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

    void pager(int& page, int pages, float y) {
        page = std::clamp(page, 0, pages - 1);
        if (pages < 2) return;
        add("<", false, 200, y, 40, [&page] { page--; });
        text(fmt::format("{}/{}", page + 1, pages), 271, y);
        add(">", false, 342, y, 40, [&page] { page++; });
    }

    void nameBox(std::string const& value, float y, geode::Function<void(std::string const&)> changed) {
        auto input = TextInput::create(230.f, "Macro name");
        input->setCommonFilter(CommonFilter::Name);
        input->setString(value);
        input->setCallback(std::move(changed));
        input->setScale(.8f);
        input->setPosition({ 215, y });
        m_page->addChild(input);
    }

    void removeMacro(std::string const& macro) {
        auto path = Mod::get()->getSaveDir() / "macros" / (macro + ".json");
        if (asp::fs::removeFile(path).isErr()) notify("Could not delete " + macro);
    }

    // editing changes the timing, so recorded positions after it no longer apply
    static void forgetFixesFrom(int tick) {
        auto& fixes = Bot::get().fixes;
        fixes.erase(fixes.lower_bound(tick), fixes.end());
    }

    static void sortInputs() {
        auto& inputs = Bot::get().inputs;
        std::stable_sort(inputs.begin(), inputs.end(),
            [](Input const& a, Input const& b) { return a.tick < b.tick; });
    }

    void macroList() {
        auto& bot = Bot::get();
        nameBox(bot.name, 228, [&bot](std::string const& s) { bot.name = s.empty() ? "my macro" : s; });
        add("Save", false, 385, 228, 70, [&bot] { notify(bot.save() ? "Saved" : "Nothing to save"); });

        auto search = TextInput::create(230.f, "Search macros");
        search->setCommonFilter(CommonFilter::Name);
        search->setString(m_macroTyped);
        search->setCallback([this](std::string const& s) { m_macroTyped = s; });
        search->setScale(.8f);
        search->setPosition({ 215, 197 });
        m_page->addChild(search);
        add("Find", false, 385, 197, 70, [this] { m_macroQuery = m_macroTyped; m_listPage = 0; });

        auto lower = [](std::string s) {
            for (auto& c : s) c = std::tolower(static_cast<unsigned char>(c));
            return s;
        };
        auto files = Bot::list();
        std::erase_if(files, [&](std::string const& file) {
            return lower(file).find(lower(m_macroQuery)) == std::string::npos;
        });
        int pages = std::max<int>(1, (files.size() + 2) / 3);
        if (files.empty()) text(m_macroQuery.empty() ? "No saved macros yet" : "No macro matches that", 271, 120, .3f);
        m_listPage = std::clamp(m_listPage, 0, pages - 1);
        for (int i = 0; i < 3 && m_listPage * 3 + i < (int)files.size(); i++) {
            auto file = files[m_listPage * 3 + i];
            add(file.c_str(), file == bot.name, 271, 163.f - i * 31.f, 290, [this, file] {
                m_selected = m_rename = file;
                m_confirmDelete = false;
                m_view = 1;
            });
        }
        auto& settings = Bot::get();
        bool hasCbf = Loader::get()->getLoadedMod("syzzi.click_between_frames") != nullptr;
        toggle(hasCbf ? "CBF: Click on Steps" : "CBF steps (CBF not installed)", settings.cbfSteps, 2, 70,
            [&settings] { settings.cbfSteps = !settings.cbfSteps; });
        text("CBS: turn it off in the game's settings for macros", 271, 51, .22f);
        pager(m_listPage, pages, 34);
    }

    void macroActions() {
        auto& bot = Bot::get();
        text(m_selected, 271, 234, .45f);
        if (auto res = file::readJson(Mod::get()->getSaveDir() / "macros" / (m_selected + ".json"))) {
            auto json = res.unwrap();
            int presses = 0, last = 0;
            for (auto& r : json["inputs"]) {
                if (r[3].asBool().unwrapOr(false)) presses++;
                last = std::max(last, (int)r[0].asInt().unwrapOr(0));
            }
            text(fmt::format("{} presses, {:.1f}s", presses, last / 240.0), 271, 217, .24f);
        }
        auto load = [this, &bot] {
            bool ok = bot.load(m_selected);
            if (!ok) notify("Could not load " + m_selected);
            return ok;
        };
        add("Load", false, 196, 196, 140, [this, load]() mutable { if (load()) notify("Loaded " + m_selected); });
        add("Play", false, 346, 196, 140, [&bot, load]() mutable { if (load()) bot.startPlaying(); });
        add("Edit", false, 196, 162, 140, [this, load]() mutable {
            if (load()) { m_view = 2; m_editPage = 0; }
        });
        add("Duplicate", false, 346, 162, 140, [this, &bot, load]() mutable {
            if (!load()) return;
            bot.name = m_selected + " copy";
            notify(bot.saveNew() ? "Copied as " + bot.name : std::string("Copy failed"));
            m_view = 0;
        });
        nameBox(m_rename, 124, [this](std::string const& s) { m_rename = s; });
        add("Rename", false, 385, 124, 70, [this, &bot, load]() mutable {
            if (m_rename.empty() || m_rename == m_selected) return;
            auto files = Bot::list();
            if (std::find(files.begin(), files.end(), m_rename) != files.end()) return notify("That name is taken");
            if (!load()) return;
            bot.name = m_rename;
            if (!bot.save()) return notify("Rename failed");
            removeMacro(m_selected);
            m_selected = m_rename;
        });
        add("Merge as P2", false, 196, 84, 140, [this, &bot] {
            if (bot.inputs.empty()) return notify("Load the player 1 macro first");
            if (bot.name == m_selected) return notify("Load a different macro for player 1 first");
            if (!bot.merge(m_selected)) return notify("Merge failed");
            notify("Saved as " + bot.name);
            m_view = 0;
        });
        add(m_confirmDelete ? "Tap again to delete" : "Delete", m_confirmDelete, 346, 84, 140, [this] {
            if (!m_confirmDelete) { m_confirmDelete = true; return; }
            removeMacro(m_selected);
            m_confirmDelete = false;
            m_view = 0;
        });
        add("Back", false, 271, 40, 100, [this] { m_view = 0; });
    }

    void macroEditor() {
        auto& bot = Bot::get();
        add("Back", false, 162, 232, 64, [this] { m_view = 1; });
        add("Save", false, 234, 232, 64, [&bot] { notify(bot.save() ? "Saved" : "Nothing to save"); });
        add(fmt::format("Step {}t", m_editStep).c_str(), false, 310, 232, 76, [this] {
            m_editStep = m_editStep == 1 ? 10 : m_editStep == 10 ? 60 : 1;
        });
        add("+ Click", false, 390, 232, 72, [this, &bot] {
            int tick = bot.inputs.empty() ? 60 : bot.inputs.back().tick + 24;
            forgetFixesFrom(tick);
            bot.inputs.push_back({ tick, 1, true, true });
            bot.inputs.push_back({ tick + 6, 1, true, false });
            m_editPage = 100000; // show the new click
        });

        int count = static_cast<int>(bot.inputs.size());
        int pages = std::max(1, (count + 4) / 5);
        m_editPage = std::clamp(m_editPage, 0, pages - 1);
        if (!count) text("This macro has no inputs", 271, 150);
        for (int row = 0; row < 5 && m_editPage * 5 + row < count; row++) {
            int i = m_editPage * 5 + row;
            float y = 198.f - row * 31.f;
            auto const& in = bot.inputs[i];
            auto back = box(308, 27, panel());
            back->setPosition({ 271, y });
            m_page->addChild(back);
            char const* kind = in.button == 1 ? "Jump" : in.button == 2 ? "Left" : "Right";
            text(fmt::format("{}t  {} {}  P{}", in.tick, kind, in.down ? "down" : "up", in.p1 ? 1 : 2),
                200, y, .28f);
            auto move = [this, &bot, i](int by) {
                return [this, &bot, i, by] {
                    if (i >= (int)bot.inputs.size()) return;
                    int old = bot.inputs[i].tick;
                    bot.inputs[i].tick = std::max(0, old + by * m_editStep);
                    forgetFixesFrom(std::min(old, bot.inputs[i].tick));
                    sortInputs();
                };
            };
            add("-", false, 325, y, 26, move(-1));
            add("+", false, 357, y, 26, move(1));
            add("X", false, 402, y, 26, [&bot, i] {
                if (i >= (int)bot.inputs.size()) return;
                forgetFixesFrom(bot.inputs[i].tick);
                bot.inputs.erase(bot.inputs.begin() + i);
            });
        }
        pager(m_editPage, pages, 36);
    }

    // every setting and the page it lives on
    void searchPage() {
        struct Item { char const* name; int page; };
        static constexpr Item ITEMS[] = {
            { "Record", 0 }, { "Play", 0 }, { "Frame Fixes", 0 }, { "Maintain Gravity", 0 },
            { "Frame Advance", 0 }, { "CBF / CBS", 1 }, { "Follow (2 Player)", 0 }, { "Speedhack", 0 },
            { "Macros", 1 }, { "Pathfinder", 7 }, { "Fast Restart", 7 }, { "Show Level", 7 }, { "Search time", 7 },
            { "Backstep", 7 }, { "Precision", 7 }, { "Noclip", 2 }, { "Autoclicker", 2 },
            { "Straight Fly", 2 }, { "Auto Swift", 2 }, { "Extra Clicks", 2 }, { "Flip on Death", 2 },
            { "Show Hitboxes", 2 }, { "Hitbox Trail", 2 }, { "Show Trajectory", 2 },
            { "No Death Effect", 2 }, { "Orbs", 2 }, { "Theme", 3 }, { "Button size", 4 },
            { "Effects", 5 }, { "Mobile Keys", 9 }, { "Move Buttons", 9 },
#ifdef GEODE_IS_DESKTOP
            { "Keybinds", 6 },
#endif
        };
        auto lower = [](std::string s) {
            for (auto& c : s) c = std::tolower(static_cast<unsigned char>(c));
            return s;
        };
        std::vector<Item> found;
        for (auto const& item : ITEMS) {
            if (lower(item.name).find(lower(m_find)) != std::string::npos) found.push_back(item);
        }
        constexpr int PER_PAGE = 6;
        int pages = std::max(1, ((int)found.size() + PER_PAGE - 1) / PER_PAGE);
        m_findPage = std::clamp(m_findPage, 0, pages - 1);
        for (int i = 0; i < PER_PAGE && m_findPage * PER_PAGE + i < (int)found.size(); i++) {
            auto item = found[m_findPage * PER_PAGE + i];
            add(item.name, false, 271, 232.f - i * 30.f, 290, [this, item] {
                std::string name = item.name;
                m_tab = item.page;
                m_utilPage = 0;
                m_orbs = name == "Orbs";
                m_typed = m_query = item.page == 2 && !m_orbs ? name : std::string();
                if (item.page == 1) m_view = 0;
            });
        }
        if (found.empty()) text("Nothing matches that", 271, 140, .3f);
        pager(m_findPage, pages, 34);
    }

    // choose which actions get an on screen button
    void mobilePage() {
        auto& bot = Bot::get();
        int pages = (KEY_ACTIONS + 9) / 10;
        m_mobilePage = std::clamp(m_mobilePage, 0, pages - 1);
        for (int i = m_mobilePage * 10; i < KEY_ACTIONS && i < m_mobilePage * 10 + 10; i++) {
            int slot = i - m_mobilePage * 10;
            bool framed = i >= 7 && i < ACTIONS; // shown whenever frame advance is on
            auto title = std::string(ACTIONS_NAMES[i]) + (framed ? " (frame adv.)" : "");
            add(title.c_str(), !framed && sideOn(i), slot % 2 ? 350.f : 192.f, 232.f - (slot / 2) * 30.f, 150,
                [&bot, i] {
                    if (i >= 7 && i < ACTIONS) return;
                    bool on = !sideOn(i);
                    if (on) bot.showOverlay = true;
                    if (i < 7) {
                        if (on) {
                            bot.buttons |= (1 << i);
                            if (i == 5 || i == 6) bot.rightButtons = true;
                        }
                        else bot.buttons &= ~(1 << i);
                    }
                    else Mod::get()->setSavedValue<bool>(fmt::format("side-{}", i), on);
                });
        }
        add("Move Buttons", false, 271, 68, 160, [] { LayoutEditor::create()->show(); });
        pager(m_mobilePage, pages, 34);
    }

    // one list of every tool, split into pages; settings follow their switch
    void category(char const* name, bool active, float x, float y, float w, geode::Function<void()> fn) {
        auto node = CCNode::create();
        node->setContentSize({ w, 22 });
        auto title = label(name, w / 2, 13, .34f);
        title->limitLabelWidth(w - 4, .34f, .1f);
        title->setColor(active ? ccColor3B { 255, 255, 255 } : ccColor3B { 140, 128, 165 });
        node->addChild(title);
        auto color = accent();
        if (!active) color.a = 60;
        auto line = box(w, active ? 3.f : 1.f, color);
        line->setPosition({ w / 2, 1.5f });
        node->addChild(line);
        auto btn = clickable(node, wrap(std::move(fn)));
        btn->setPosition({ x, y });
        m_menu->addChild(btn);
    }

    void utilsTab() {
        auto& bot = Bot::get();
        auto& f = bot.finder;
        auto mark = [&bot] { if (bot.toolsActive()) bot.assisted = true; };
        auto ticks = [](int t) { return fmt::format("{}t {}ms", t, t * 1000 / 240); };
        std::vector<geode::Function<void(float)>> rows;
        bool finderPage = m_tab == 7;

        if (!finderPage) {
            // search box; the button applies it so typing is not interrupted
            auto input = TextInput::create(230.f, "Search tools");
            input->setString(m_typed);
            input->setCallback([this](std::string const& s) { m_typed = s; });
            input->setScale(.8f);
            input->setPosition({ 207, 230 });
            m_page->addChild(input);
            add("Search", false, 351, 230, 60, [this] { m_query = m_typed; m_utilPage = 0; });
            add("X", false, 405, 230, 28, [this] { m_typed.clear(); m_query.clear(); m_utilPage = 0; });

        }
        category("General", !finderPage && !m_orbs, 171, 201, 96, [this] { m_tab = 2; m_orbs = false; m_utilPage = 0; });
        category("Orbs", !finderPage && m_orbs, 271, 201, 96, [this] { m_tab = 2; m_orbs = true; m_utilPage = 0; });
        category("Pathfinder", finderPage, 371, 201, 96, [this] { m_tab = 7; m_utilPage = 0; });

        auto lower = [](std::string text) {
            for (auto& c : text) c = std::tolower(static_cast<unsigned char>(c));
            return text;
        };
        auto query = lower(m_query);
        bool orbRows = false;       // which sub-category is being added
        auto push = [&](char const* module, geode::Function<void(float)> row) {
            bool isFinder = std::string_view(module) == "Pathfinder";
            if (finderPage) {
                if (isFinder) rows.push_back(std::move(row));
                return;
            }
            if (isFinder) return;
            // a search looks through both sub-categories
            if (query.empty() && m_orbs != orbRows) return;
            if (lower(module).find(query) != std::string::npos) rows.push_back(std::move(row));
        };
        // switches from other tabs only show up when searched for
        auto other = [&](char const* module, bool& value) {
            if (query.empty()) return;
            push(module, [this, &bot, &value, module](float y) {
                toggle(module, value, 2, y, [&bot, &value] {
                    value = !value;
                    if (bot.toolsActive()) bot.assisted = true;
                });
            });
        };

        push("Pathfinder", [this, &bot, &f](float y) {
            toggle("Pathfinder", f.active, 2, y, [&bot] { bot.finder.active ? bot.stop() : bot.startFinder(); });
        });
        push("Pathfinder", [this, &f](float y) {
            toggle("Show Level", f.levelView, 2, y, [&f] { f.levelView = !f.levelView; });
        });
        push("Pathfinder", [this, &f](float y) {
            toggle("Fast Restart", f.fast, 2, y, [&f] { f.fast = !f.fast; });
        });
        push("Pathfinder", [this, &f](float y) {
            stepper("Search time", f.budget, 30, 250, 50, y, fmt::format("{}ms", f.budget));
        });
        {
            push("Pathfinder", [this, &f](float y) {
                stepper("Backstep", f.backstep, 24, 960, 24, y, fmt::format("{}t", f.backstep));
            });
            push("Pathfinder", [this, &f](float y) {
                stepper("Precision", f.interval, 1, 24, 2, y, fmt::format("{}t", f.interval));
            });
        }
        if (!f.active) {
            push("Noclip", [this, &bot](float y) {
                toggle("Noclip", bot.noclip, 2, y, [&bot] { bot.noclip = !bot.noclip; });
            });
            push("Autoclicker", [this, &bot](float y) {
                toggle("Autoclicker", bot.autoclicker, 2, y, [&bot] {
                    bot.autoclicker = !bot.autoclicker;
                    if (bot.autoclicker) bot.assisted = true;
                    else bot.send(false, 1, true);
                });
            });
            if (bot.autoclicker) {
                push("Autoclicker", [this, &bot](float y) {
                    toggle("Swift Clicks", bot.swiftAuto, 2, y, [&bot] {
                        bot.swiftAuto = !bot.swiftAuto;
                        bot.send(false, 1, true);
                    });
                });
                if (!bot.swiftAuto) push("Autoclicker", [this, &bot](float y) {
                    stepper("Click hold", bot.clickHold, 1, 480, 10, y, fmt::format("{}t", bot.clickHold));
                });
                push("Autoclicker", [this, &bot](float y) {
                    stepper("Click gap", bot.clickRelease, 1, 480, 10, y, fmt::format("{}t", bot.clickRelease));
                });
            }
            push("Straight Fly", [this, &bot](float y) {
                toggle("Straight Fly", bot.straightFly, 2, y, [&bot] {
                    bot.straightFly = !bot.straightFly;
                    bot.send(false, 1, true);
                    if (bot.straightFly) bot.assisted = true;
                });
            });
            if (bot.straightFly) push("Straight Fly", [this, &bot](float y) {
                stepper("Fly tolerance", bot.flySense, 1, 50, 5, y, fmt::format("{:.1f}", bot.flySense / 10.0));
            });
            push("Auto Swift", [this, &bot, mark](float y) {
                toggle("Auto Swift", bot.autoSwift, 2, y, [&bot, mark] { bot.autoSwift = !bot.autoSwift; mark(); });
            });
            push("Extra Clicks", [this, &bot, mark](float y) {
                number("Extra Clicks", fmt::format("{}", bot.extraClicks), y,
                    [&bot] { bot.extraClicks = std::max(0, bot.extraClicks - 1); },
                    [&bot, mark] { bot.extraClicks = std::min(50, bot.extraClicks + 1); mark(); });
            });
            push("Flip on Death", [this, &bot, mark](float y) {
                toggle("Flip on Death", bot.flipOnDeath, 2, y, [&bot, mark] { bot.flipOnDeath = !bot.flipOnDeath; mark(); });
            });
            if (bot.flipOnDeath) {
                push("Flip on Death", [this, &bot](float y) {
                    toggle("Swift", bot.flipSwift, 0, y, [&bot] { bot.flipSwift = !bot.flipSwift; });
                    toggle("Both Players", bot.flipBoth, 1, y, [&bot] { bot.flipBoth = !bot.flipBoth; });
                });
                push("Flip on Death", [this, &bot, ticks](float y) {
                    stepper("Before death", bot.flipBefore, 0, 960, 12, y, ticks(bot.flipBefore));
                });
                if (!bot.flipSwift) push("Flip on Death", [this, &bot, ticks](float y) {
                    stepper("Hold for", bot.flipLength, 0, 960, 12, y,
                        bot.flipLength ? ticks(bot.flipLength) : std::string("stay"));
                });
            }
            orbRows = true;
            for (auto const& [name, value] : {
                     std::pair<char const*, bool*> { "Auto Blue Orb", &bot.autoBlue },
                     std::pair<char const*, bool*> { "Auto Black Orb", &bot.autoBlack },
                     std::pair<char const*, bool*> { "Auto Pink Dash Orb", &bot.autoPinkDash },
                     std::pair<char const*, bool*> { "Easy UFO Black Orb", &bot.easyUfo },
                     std::pair<char const*, bool*> { "Auto Blue Pad", &bot.autoBluePad } }) {
                push(name, [this, &bot, name, value](float y) {
                    toggle(name, *value, 2, y, [&bot, value] {
                        *value = !*value;
                        if (bot.toolsActive()) bot.assisted = true;
                    });
                });
            }
        }
        orbRows = false;
        other("Frame Fixes", bot.frameFixes);
        other("Maintain Gravity", bot.maintainGravity);
        other("Frame Advance", bot.stepper);
        other("Speedhack", bot.speedhack);
        other("Show Hitboxes", bot.showHitboxes);
        other("Hitbox Trail", bot.showTrail);
        other("Show Trajectory", bot.showPath);
        other("No Death Effect", bot.noDeathEffect);

        constexpr int PER_PAGE = 5;
        int pages = std::max(1, ((int)rows.size() + PER_PAGE - 1) / PER_PAGE);
        m_utilPage = std::clamp(m_utilPage, 0, pages - 1);
        for (int i = 0; i < PER_PAGE && m_utilPage * PER_PAGE + i < (int)rows.size(); i++) {
            rows[m_utilPage * PER_PAGE + i](170.f - i * 29.f);
        }
        if (rows.empty()) text(query.empty() ? "Turn off Pathfinder to use these" : "No tool matches that", 271, 120, .3f);
        pager(m_utilPage, pages, 28);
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
        m_bgSprite->setOpacity(bot.futuristic ? 0 : 248);
        if (bot.futuristic) {
            auto frame = box(440, 310, { 12, 8, 30, 248 });
            frame->setPosition({ 220, 155 });
            m_page->addChild(frame, -3);

            auto lines = canvas();
            auto faint = toFloat(accent(), .045f);
            for (float x = 20; x < 440; x += 20) lines->drawSegment({ x, 6 }, { x, 250 }, .3f, faint);
            for (float y = 20; y < 250; y += 20) lines->drawSegment({ 6, y }, { 434, y }, .3f, faint);
            auto bright = toFloat(accent(), 1.f);
            for (float x : { 5.f, 435.f }) {
                for (float y : { 5.f, 305.f }) {
                    lines->drawSegment({ x, y }, { x + (x < 220 ? 22.f : -22.f), y }, 1.f, bright);
                    lines->drawSegment({ x, y }, { x, y + (y < 155 ? 22.f : -22.f) }, 1.f, bright);
                }
            }
            m_page->addChild(lines, -2);

            auto glow = accent();
            glow.a = 45;
            auto scan = box(424, 3, glow);
            scan->setPosition({ 220, 250 });
            scan->runAction(CCRepeatForever::create(CCSequence::create(
                CCMoveTo::create(4.f, { 220, 14 }), CCMoveTo::create(0.f, { 220, 250 }), nullptr)));
            m_page->addChild(scan, -1);
        }
        bar(58, 130, 100, 240, panel());
        bar(220, 252, 424, 2, accent());

        // entry name, page it opens, one line on what it is for
        struct Entry { char const* name; int page; char const* about; };
        static constexpr Entry ENTRIES[] = {
            { "Macros", 0, "" },
            { "Utils", 2, "Noclip, autoclicker, flying and more" },
            { "Visuals", 5, "" },
            { "Mobile Keys", 9, "Tap to add or remove a side button" },
            { "Keys", 6, "Give any action its own key" },
        };
#ifdef GEODE_IS_DESKTOP
        int entryCount = 5;
#else
        int entryCount = 4;
#endif
        bool look = m_tab >= 3 && m_tab <= 5;
        auto open = [this](int page) { m_tab = page; m_view = 0; m_utilPage = 0; m_typed.clear(); m_query.clear(); g_waiting = -1; };
        for (int i = 0; i < entryCount; i++) {
            auto const& entry = ENTRIES[i];
            bool macros = m_tab <= 1;
            bool active = entry.page == m_tab || (look && entry.page == 5) || (macros && entry.page == 0)
                || (m_tab == 7 && entry.page == 2);
            int page = entry.page;
            auto tab = button(entry.name, active, 88, 28, 255, wrap([open, page] { open(page); }));
            tab->setPosition({ 58.f, 229.f - i * 31.f });
            m_menu->addChild(tab);
            if (active && !look && !macros) text(entry.about, 271, 267, .28f);
        }
        if (m_tab <= 1) {
            category("Record", m_tab == 0, 221.f, 266, 100, [open] { open(0); });
            category("Saved", m_tab == 1, 321.f, 266, 100, [open] { open(1); });
        }
        if (look) {
            char const* names[] = { "Effects", "Theme", "Buttons" };
            int const pages[] = { 5, 3, 4 };
            for (int i = 0; i < 3; i++) {
                int page = pages[i];
                category(names[i], m_tab == page, 171.f + i * 100.f, 266, 100, [open, page] { open(page); });
            }
        }
        bar(271, 8, 320, 13, panel());

        auto find = TextInput::create(200.f, "Search everything");
        find->setString(m_findTyped);
        find->setCallback([this](std::string const& s) { m_findTyped = s; });
        find->setScale(.75f);
        find->setPosition({ 290, 295 });
        m_page->addChild(find);
        add("Search", false, 398, 295, 56, [this] {
            if (m_findTyped.empty()) return;
            m_find = m_findTyped;
            m_findPage = 0;
            m_tab = 8;
        });
        if (m_tab == 8) text("Search results. Tap one to open it", 271, 267, .28f);

        if (m_tab == 0) {
            float y = 235;
            auto row = [&y] { float current = y; y -= 29; return current; };
            float top = row();
            if (bot.mode == Mode::Play) {
                add("Re-record", false, 165, top, 96, [this, &bot] { bot.reRecord(); });
            }
            else add("Record", bot.mode == Mode::Record, 165, top, 96, [&bot] { bot.startRecording(); });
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
            toggle("Follow (2 Player)", bot.follow, 2, row(), [&bot] { bot.follow = !bot.follow; });
            toggle("Speedhack", bot.speedhack, 2, row(), [&bot] { bot.speedhack = !bot.speedhack; });
            if (bot.speedhack) {
                speedRow(row());
            }
        }
        else if (m_tab == 1) {
            if (m_view == 1) macroActions();
            else if (m_view == 2) macroEditor();
            else macroList();
        }
        else if (m_tab == 2 || m_tab == 7) {
            utilsTab();
        }
        else if (m_tab == 3) {
            add(fmt::format("Color: {}", ACCENT_NAMES[std::clamp(bot.accent, 0, 5)]).c_str(), true,
                196, 228, 140, [&bot] { bot.accent = (bot.accent + 1) % 6; });
            add("Reset Layout", false, 346, 228, 140, [&bot] {
                bot.buttonSize = 100; bot.buttonAlpha = 50; bot.buttonEdge = 26; bot.buttonHeight = 0;
                resetPlacement();
            });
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
        else if (m_tab == 4) {
            toggle("All Buttons", bot.showOverlay, 0, 222, [&bot] { bot.showOverlay = !bot.showOverlay; });
            toggle("Status Text", bot.showStatus, 1, 222, [&bot] { bot.showStatus = !bot.showStatus; });
            if (bot.showOverlay) {
                toggle("Right Buttons", bot.rightButtons, 0, 188, [&bot] { bot.rightButtons = !bot.rightButtons; });
                char const* names[] = { "REC", "PLAY", "STOP", "FLIP", "PATH", "MENU", "STEP" };
                // MENU and STEP belong to the right side
                int count = bot.rightButtons ? 7 : 5;
                for (int i = 0; i < count; i++) {
                    auto title = std::string(names[i]);
#ifdef GEODE_IS_DESKTOP
                    if (auto key = boundKey(i); !key.empty()) title += " [" + key + "]";
#endif
                    auto row = toggle(title.c_str(), bot.buttons & (1 << i), i % 2, 156.f - (i / 2) * 30.f,
                        [&bot, i] { bot.buttons ^= (1 << i); });
                    row->setID(savedName("action", i));
                }
                add("Move Buttons", false, 271, 34, 160, [] { LayoutEditor::create()->show(); });
#ifdef GEODE_IS_DESKTOP
                text("Right-click a button to set its key", 271, 16, .22f);
#endif
            }
        }
        else if (m_tab == 5) {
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
        else if (m_tab == 8) searchPage();
        else if (m_tab == 9) mobilePage();
        else if (m_tab == 6) {
            text("Click an action, then press a key", 271, 236, .3f);
            for (int i = m_keyPage * 10; i < KEY_ACTIONS && i < m_keyPage * 10 + 10; i++) {
                int slot = i - m_keyPage * 10;
                auto key = boundKey(i);
                auto title = std::string(ACTIONS_NAMES[i]) + ": "
                    + (g_waiting == i ? "press a key" : key.empty() ? "none" : key);
                add(title.c_str(), g_waiting == i, slot % 2 ? 350.f : 192.f, 206.f - (slot / 2) * 29.f, 150,
                    [i] { g_waiting = i; });
            }
            text("Esc or Backspace clears a key", 271, 60, .24f);
            pager(m_keyPage, (KEY_ACTIONS + 9) / 10, 34);
        }
        text(fmt::format("{}  |  {}  |  {} inputs",
            bot.mode == Mode::Record ? "RECORDING" : bot.mode == Mode::Play ? "PLAYING" : "IDLE",
            bot.name, bot.inputs.size()), 271, 8, .22f);
        handleTouchPriority(this);
    }

public:
    void close() { this->onClose(nullptr); }
    void onClose(CCObject* sender) override {
        g_waiting = -1;
        Popup::onClose(sender);
    }
    void redraw() { this->rebuild(); }
    int bindableAt(CCPoint const& world) { return actionAt(m_menu, world); }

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
namespace { void runBotAction(int action); }

class BotOverlay : public CCNode {
    CCMenu* m_menu = nullptr;
    CCLabelBMFont* m_status = nullptr;
    Ref<CCDrawNode> m_path;
    CCNode* m_search = nullptr;         // the pathfinder's progress screen
    CCLayerColor* m_shade = nullptr;    // hides the game behind the simple map
    CCLayerColor* m_banner = nullptr;
    CCDrawNode* m_map = nullptr;        // obstacles and tried paths on that screen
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
        m_shade = CCLayerColor::create({ 16, 7, 34, 255 }, size.width, size.height);
        m_search->addChild(m_shade);
        // keeps the progress text readable over the level
        m_banner = CCLayerColor::create({ 16, 7, 34, 170 }, size.width, 72);
        m_banner->setPosition({ 0, size.height - 72 });
        m_search->addChild(m_banner);
        m_map = canvas();
        m_search->addChild(m_map);
        m_searchText = CCLabelBMFont::create("", "bigFont.fnt");
        m_searchText->setAlignment(kCCTextAlignmentCenter);
        m_searchText->setScale(.32f);
        m_searchText->setPosition({ size.width / 2, size.height - 36 });
        m_search->addChild(m_searchText);
        auto searchMenu = CCMenu::create();
        searchMenu->setPosition({ 0, 0 });
        searchMenu->setTouchPriority(-501);
        auto stop = button("STOP", true, 90, 32, 255, [] { Bot::get().stop(); });
        stop->setPosition({ size.width / 2, 26 });
        searchMenu->addChild(stop);
        m_search->addChild(searchMenu);
        m_search->setVisible(false);
        this->addChild(m_search, 10);
        this->schedule(schedule_selector(BotOverlay::refresh));
        this->refresh(0);
        return true;
    }

    void add(int action, bool active, geode::Function<void()> fn) {
        float scale = buttonScale(action);
        auto btn = button(ACTIONS_NAMES[action], active, 40 * scale, 22 * scale,
            Bot::get().buttonAlpha * 255 / 100, std::move(fn));
        btn->setPosition(spot(action));
        btn->setID(savedName("action", action));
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
    // the view only moves when the search gets further, so the game looks paused
    void drawSearchMap(PlayLayer* pl) {
        auto& f = Bot::get().finder;
        auto size = CCDirector::get()->getWinSize();
        // level view draws in level coordinates on top of the real game
        bool level = f.levelView && m_path;
        m_shade->setVisible(!level);
        m_banner->setVisible(level);
        CCDrawNode* target = level ? m_path.data() : m_map;
        CCPoint shift = level ? CCPoint { 0, 0 }
            : CCPoint { size.width * .5f - f.front.x, size.height * .45f - f.front.y };
        float nearX = pl->m_player1 ? pl->m_player1->getPositionX() : f.front.x;
        auto place = [&shift](CCPoint const& p) { return CCPoint { p.x + shift.x, p.y + shift.y }; };
        auto seen = [&size, level, nearX](CCPoint const& p) {
            if (level) return std::abs(p.x - nearX) < 900.f; // the camera does the rest
            return p.x > -40 && p.x < size.width + 40 && p.y > -40 && p.y < size.height + 40;
        };
        m_map->clear();

        if (!level && pl->m_objects) {
            int drawn = 0;
            for (auto object : CCArrayExt<GameObject*>(pl->m_objects)) {
                if (std::abs(object->getPositionX() - f.front.x) > size.width) continue;
                auto type = object->m_objectType;
                bool hazard = type == GameObjectType::Hazard || type == GameObjectType::AnimatedHazard;
                bool solid = type == GameObjectType::Solid || type == GameObjectType::Slope;
                if (!hazard && !solid) continue;
                // saws are circles: use their radius, not the box around the sprite
                if (object->m_objectRadius > 0.f) {
                    float radius = object->m_objectRadius * std::abs(object->getScaleX());
                    auto center = place(object->getPosition());
                    if (center.x < -radius || center.x > size.width + radius
                        || center.y < -radius || center.y > size.height + radius) continue;
                    CCPoint ring[32];
                    for (int i = 0; i < 32; i++) {
                        float angle = i * 6.2831853f / 32;
                        ring[i].x = center.x + radius * std::cos(angle);
                        ring[i].y = center.y + radius * std::sin(angle);
                    }
                    auto edge = ccc4f(1.f, .2f, .25f, 1.f);
                    m_map->drawPolygon(ring, 32, ccc4f(1.f, .2f, .25f, .25f), .5f, edge);
                    if (++drawn >= 600) break;
                    continue;
                }
                auto rect = object->getObjectRect();
                auto corner = place(rect.origin);
                if (!seen(corner)) continue;
                float w = rect.size.width, h = rect.size.height;
                CCPoint points[4] = { corner, { corner.x + w, corner.y },
                    { corner.x + w, corner.y + h }, { corner.x, corner.y + h } };
                auto color = hazard ? ccc4f(1.f, .2f, .25f, 1.f) : ccc4f(.25f, .55f, 1.f, 1.f);
                auto fill = color;
                fill.a = .25f;
                m_map->drawPolygon(points, 4, fill, .5f, color);
                if (++drawn >= 600) break;
            }
        }

        auto line = [&](CCPoint const& a, CCPoint const& b, float width, ccColor4F const& color) {
            auto from = place(a), to = place(b);
            if (seen(from) || seen(to)) target->drawSegment(from, to, width, color);
        };
        int count = f.tried.size();
        for (int i = 0; i < count; i++) {
            auto const& path = f.tried[i];
            float age = (i + 1.f) / count; // newer attempts are brighter
            auto color = ccc4f(.75f, .35f, 1.f, .12f + .45f * age);
            for (size_t n = 1; n < path.size(); n++) line(path[n - 1], path[n], .6f, color);
            if (!path.empty() && seen(place(path.back())))
                target->drawDot(place(path.back()), 2.f, ccc4f(1.f, .3f, .3f, .2f + .6f * age));
        }
        for (size_t n = 1; n < f.trail.size(); n++)
            line(f.trail[n - 1].second, f.trail[n].second, 1.2f, ccc4f(1.f, 1.f, 1.f, 1.f));
    }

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
                "PATHFINDING\n\nStage {}   Best {:.1f}%\nTry {}\n{}\nstep {}  tick {}  now {:.1f}%  {}  clicks {}",
                f.nodes.size() + 1, f.bestPercent, f.attempts, f.trying, f.step,
                static_cast<int>(pl->m_gameState.m_currentProgress), pl->getCurrentPercent(),
                pl->m_player1 && pl->m_player1->m_isDead ? "dead" : "alive", f.path.size()).c_str());
            m_searchText->limitLabelWidth(CCDirector::get()->getWinSize().width - 40, .32f, .1f);
            this->drawSearchMap(pl);
        }
#ifdef GEODE_IS_DESKTOP
        if (bot.showOverlay && !pl->m_isPaused) PlatformToolbox::showCursor();
#endif
        int now = static_cast<int>(pl->m_gameState.m_currentProgress);
        auto status = fmt::format("{}{}  |  {}  |  {:.2f}s  tick {}  |  {} inputs",
            bot.mode == Mode::Record ? "REC" : bot.mode == Mode::Play ? "PLAY" : "IDLE",
            bot.stepper ? " (step)" : "", bot.name, now / 240.0, now, bot.inputs.size());
        m_status->setString(status.c_str());
        m_status->setColor(bot.mode == Mode::Record ? ccColor3B { 255, 90, 90 }
            : bot.mode == Mode::Play ? ccColor3B { 90, 255, 140 } : ccColor3B { 255, 255, 255 });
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
        m_menu->removeAllChildren();

        auto side = [&](int bit, bool active, geode::Function<void()> fn) {
            if (bot.buttons & (1 << bit)) add(bit, active, std::move(fn));
        };
        side(0, bot.mode == Mode::Record, [&bot] { bot.startRecording(); });
        side(1, bot.mode == Mode::Play, [&bot] { bot.startPlaying(); });
        side(2, false, [&bot] { bot.stop(); });
        side(3, bot.flipOnDeath, [&bot] { bot.flipOnDeath = !bot.flipOnDeath; });
        side(4, bot.finder.active, [&bot] { bot.finder.active ? bot.stop() : bot.startFinder(); });

        if (bot.rightButtons) {
            side(5, false, [] { pauseAndOpen(); });
            side(6, bot.stepper, [] { toggleStepper(); });
        }
        if (bot.stepper) {
            add(7, false, [&bot] { bot.stepOnce = true; });
            add(8, false, [&bot] { bot.backstep(); });
            add(9, m_holding, [this] { this->toggleHold(); });
        }
        bool const lit[] = { bot.speedhack, false, false, bot.noclip, bot.autoclicker, bot.straightFly,
            bot.autoSwift, bot.showHitboxes, bot.showTrail, bot.showPath, bot.frameFixes,
            bot.maintainGravity, bot.noDeathEffect, bot.autoBlue, bot.autoBlack, bot.autoPinkDash,
            bot.easyUfo, bot.autoBluePad, bot.follow };
        for (int i = ACTIONS; i < KEY_ACTIONS; i++) {
            if (sideOn(i)) add(i, lit[i - ACTIONS], [i] { runBotAction(i); });
        }
    }

public:
    // the pause menu sits above us, so stop taking touches while it is open
    void disableButtons() { m_menu->setEnabled(false); }

    // the game is paused under the menu, so redraw by hand
    void applyNow() {
        this->refresh(0);
        m_menu->setEnabled(false);
    }

    void toggleHold() {
        m_holding = !m_holding;
        // counts as a real press so it survives respawns and recording
        if (auto pl = PlayLayer::get()) pl->handleButton(m_holding, 1, true);
    }

    int bindableAt(CCPoint const& world) {
        return this->isVisible() && m_menu->isVisible() && m_menu->isEnabled() ? actionAt(m_menu, world) : -1;
    }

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

namespace {
    BotOverlay* currentOverlay() {
        auto pl = PlayLayer::get();
        return pl && pl->m_uiLayer ? pl->m_uiLayer->getChildByType<BotOverlay>(0) : nullptr;
    }

    void redrawOverlay() {
        if (auto overlay = currentOverlay()) overlay->applyNow();
    }

    void runBotAction(int action) {
        auto& b = Bot::get();
        // changing tools would upset a running search
        if (b.finder.active && action != 2 && action != 4 && action != 5) return;
        auto flip = [&b, action](bool& value) {
            value = !value;
            if (b.toolsActive()) b.assisted = true; // same rule as the menu
            b.revision++;
            notify(fmt::format("{} {}", ACTIONS_NAMES[action], value ? "on" : "off"));
        };
        auto pace = [&b](int direction) {
            b.speed = nextSpeed(b.speed, direction);
            Mod::get()->setSavedValue<double>("speed", b.speed);
            notify(fmt::format("Speed {:g}x", b.speed));
        };
        switch (action) {
            case 0: b.mode == Mode::Record ? b.stop() : b.startRecording(); break;
            case 1: b.mode == Mode::Play ? b.stop() : b.startPlaying(); break;
            case 2: b.stop(); break;
            case 3: b.flipOnDeath = !b.flipOnDeath; break;
            case 4: b.finder.active ? b.stop() : b.startFinder(); break;
            case 5: pauseAndOpen(); break;
            case 6: toggleStepper(); break;
            case 7: if (b.stepper) b.stepOnce = true; break;
            case 8: if (b.stepper) b.backstep(); break;
            case 9: if (b.stepper) { if (auto overlay = currentOverlay()) overlay->toggleHold(); } break;
            case 10: flip(b.speedhack); break;
            case 11: pace(1); break;
            case 12: pace(-1); break;
            case 13: flip(b.noclip); break;
            case 14: flip(b.autoclicker); break;
            case 15: flip(b.straightFly); break;
            case 16: flip(b.autoSwift); break;
            case 17: flip(b.showHitboxes); break;
            case 18: flip(b.showTrail); break;
            case 19: flip(b.showPath); break;
            case 20: flip(b.frameFixes); break;
            case 21: flip(b.maintainGravity); break;
            case 22: flip(b.noDeathEffect); break;
            case 23: flip(b.autoBlue); break;
            case 24: flip(b.autoBlack); break;
            case 25: flip(b.autoPinkDash); break;
            case 26: flip(b.easyUfo); break;
            case 27: flip(b.autoBluePad); break;
            case 28: flip(b.follow); break;
        }
    }
}

$execute {
#ifdef GEODE_IS_DESKTOP
    // right click a button, then press the key you want for it
    MouseInputEvent().listen([](MouseInputData& data) {
        if (data.button != MouseInputData::Button::Right || data.action != MouseInputData::Action::Press) return false;
        if (!PlayLayer::get()) return false;
        int action = -1;
        if (auto menu = CCScene::get()->getChildByType<BotMenu>(0)) action = menu->bindableAt(getMousePos());
        else if (auto overlay = currentOverlay()) action = overlay->bindableAt(getMousePos());
        if (action < 0) return false;
        g_waiting = action;
        notify(fmt::format("Press a key for {} (Esc clears it)", ACTIONS_NAMES[action]));
        return true;
    }, Priority::VeryEarly).leak();

    KeyboardInputEvent().listen([](KeyboardInputData& data) {
        if (data.action != KeyboardInputData::Action::Press) return false;
        auto pl = PlayLayer::get();
        if (!pl) { g_waiting = -1; return false; }
        Keybind pressed(data.key, data.modifiers);
        auto menu = CCScene::get()->getChildByType<BotMenu>(0);

        if (g_waiting >= 0) {
            int action = g_waiting;
            g_waiting = -1;
            if (data.key == KEY_Escape || data.key == KEY_Backspace) setBoundKey(action, "");
            else {
                for (auto setting : { "key-advance-step", "key-advance-toggle" }) {
                    auto taken = Mod::get()->getSettingValue<std::vector<Keybind>>(setting);
                    if (std::find(taken.begin(), taken.end(), pressed) != taken.end()) {
                        notify("That key is used by frame advance");
                        return true;
                    }
                }
                auto key = pressed.toString();
                for (int i = 0; i < KEY_ACTIONS; i++) if (boundKey(i) == key) setBoundKey(i, "");
                setBoundKey(action, key);
                notify(fmt::format("{} is now {}", ACTIONS_NAMES[action], key));
            }
            if (menu) menu->redraw();
            return true;
        }

        if (menu || pl->m_isPaused || CCIMEDispatcher::sharedDispatcher()->hasDelegate()) return false;
        auto key = pressed.toString();
        for (int i = 0; i < KEY_ACTIONS; i++) {
            if (boundKey(i) == key) { runBotAction(i); return true; }
        }
        return false;
    }, Priority::VeryEarly).leak();
#endif

    auto bind = [](std::string key, void (*fn)(), bool holdable = false) {
        listenForKeybindSettingPresses(std::move(key), [fn, holdable](Keybind const&, bool down, bool repeat, double) {
            // don't fire while the window is open (you may be typing a macro name)
            auto pl = PlayLayer::get();
            if (down && (holdable || !repeat) && pl && !pl->m_isPaused && !CCScene::get()->getChildByType<BotMenu>(0)) fn();
        });
    };
    // new setting names, so keys saved by older versions cannot override these
    bind("key-advance-step", [] { auto& b = Bot::get(); if (b.stepper) b.stepOnce = true; }, true);
    bind("key-advance-toggle", [] { toggleStepper(); });
}
