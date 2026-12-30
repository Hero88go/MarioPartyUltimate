// Mario Party Ultimate's own screens, drawn by recompui (RmlUi) over the game: the board select (every board of the
// three games) and the minigame select (every minigame of the three, filtered by game and type, with the players). The game's code (patches/ultimate_menu.c) opens one with mpu_ui_open(screen) and asks each frame what
// was chosen with mpu_ui_poll(); the game's pads read as let go while a screen is up (the context captures input), and
// the screen is worked with the pad, the keyboard or the mouse as recompui's menus are.
//
// The board chosen: 1..14 Ultimate's MP2 (1..6) and MP1 (7..14) boards, played on Chilly Waters' code
// (patches/ultimate_boards.c, mpu_board); 100 + n MP3's board n (GwSystem.current_board_index: 0 Chilly Waters,
// 1 Deep Bloober Sea, 2 Spiny Desert, 3 Woody Woods, 4 Creepy Cavern, 5 Waluigi's Island). The party mode then starts
// that board whichever map MP3's own setup picked (mpu_ui_board_override, survey.cpp's goto hook).

#include "ultimate_online.h"
#include "ultimate_update.h"
#include "ultimate_times.h"
#include <random>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <sstream>
#include "recompui/config.h"
#include <chrono>
#include <mutex>
#include <cstdio>
#include <string>
#include <map>
#include <set>
#include <span>
#include <vector>
#include <cstring>
#include <iterator>

#include "recomp.h"
#include "librecomp/helpers.hpp"
#include "recompui/recompui.h"
#include "util/file.h"
#include "elements/ui_element.h"
#include "elements/ui_label.h"
#include "elements/ui_button.h"
#include "elements/ui_image.h"
#include "elements/ui_scroll_container.h"
#include "elements/ui_text_input.h"
#include "base/ui_launcher.h"
#include "ultramodern/ultramodern.hpp"
#include <functional>
#include "SDL.h"
#include "librecomp/game.hpp"
#include "librecomp/mods.hpp"
#include "../../lib/mario-party-engine/src/netplay/engine_native.h"
#include "../../lib/mario-party-engine/src/netplay/room_code.h"
#include "../../lib/mario-party-engine/src/netplay/room_open.h"

namespace mpu_data {
    typedef uint8_t u8;
    typedef int32_t s32;
#include "../../patches/ultimate_minigames.h"
#include "../../patches/ultimate_goals.h"
}

void mpu_debug_set(bool on, int space, int flags, int event); // ultimate_roms.cpp
bool mpu_mp1_boards_ready();   // ultimate_roms.cpp: MP1's backgrounds made (its ROM found)
bool mpu_costumes_ready();      // ultimate_roms.cpp: Waluigi's and Daisy's were made
extern std::atomic<uint32_t> mpu_picture_gap;
extern std::atomic<uint32_t> mpu_pictures_shown; // rt64_present_queue.cpp (ultimate_stats.inl)
#include "mpu_whose.h"          // ultimate_roms.cpp: the costume each character wears
bool mpu_lab_again(long frame);
int mpu_lab_ui_pick();         // ultimate_roms.cpp: --ultimate-lab-ui-pick
std::vector<char> mpu_face_picture(int chr); // ultimate_roms.cpp
std::vector<char> mpu_count_picture(int coin, int& w, int& h);
std::vector<char> mpu_board_logo(int choice, int& w, int& h); // ultimate_roms.cpp
std::vector<char> mpu_enlarged(const std::vector<char>& pic, int w, int h, int K);
std::vector<char> mpu_portrait_picture(int chr, int& w, int& h);
std::string mpu_rom_path(int game);
bool mpu_has_rom(int game);
std::string mpu_rom_wrong(int game);
std::string mpu_rom_problem(int game, const std::filesystem::path& file);
#ifdef _WIN32
static void lab_setenv(const char* name) { _putenv_s(name, "1"); }
#else
static void lab_setenv(const char* name) { setenv(name, "1", 1); }
#endif
void mpu_settings_open(const std::string& tab); // ultimate_places.inl
void mpu_title_options(int which); // the same: 0 Game ROMs, 1 Menu Music
std::vector<char> mpu_dice_picture(int which, float turn, int size);
void mpu_settings_lab(int page); // tests: 0 the escape menu, 1 Mods, 2 Assign Players
void mpu_request_reset();
extern const std::string version_string; // main.cpp
extern const std::string build_string;   // main.cpp
void mpu_restart(bool start_page); // main.cpp: this program ends and starts again
bool mpu_choose_rom(int game, const std::filesystem::path& file);
int mpu_vm_program();                       // ultimate_vm.cpp: which of MP1's and MP2's scenes is open
bool mpu_vm_minigame_played();
void mpu_helpers_start();                   // ultimate_handoff.cpp

namespace {
    using namespace recompui;

    // --- the look of these menus (assets/recomp.rcss; the pictures: assets/ultimate, drawn by tools/art/menu_art.py) ---
    // Buttons made while one of these lives have it.
    struct Skin {
        bool was = Button::skin;
        Skin() { Button::skin = true; }
        ~Skin() { Button::skin = was; }
    };
    constexpr const char* kBacks[3] = { "title", "minigames", "boards" };
    bool dice_there = false;
    void load_dice() {
        if (dice_there || recomp::get_rom().empty()) return;
        static const float turns[4] = { -14, 11, 19, -7 };
        for (int k = 0; k < 4; k++) {
            const std::vector<char> d = mpu_dice_picture(k, turns[k], 192);
            if (d.empty()) return;
            queue_image_from_bytes_rgba32("?/mpu_dice_" + std::to_string(k), d, 192, 192);
        }
        dice_there = true;
    }
    void load_menu_art() {
        static bool done = false;
        if (done) return;
        done = true;
        for (const char* name : { "rays", "shape_star", "shape_ring", "logo", "back_title", "back_minigames", "back_boards", "controller", "mp4", "b_party", "b_party_on", "b_minigames", "b_minigames_on",
                                 "b_online", "b_online_on", "b_load", "b_load_on", "b_game", "b_game_on", "b_options", "b_options_on", "b_mods",
                                 "b_mods_on", "b_exit", "b_exit_on" }) {
            std::ifstream f(recompui::file::get_asset_path((std::string("ultimate/") + name + ".png").c_str()), std::ios::binary);
            const std::vector<char> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            if (!bytes.empty()) queue_image_from_bytes_file(std::string("?/mpu_") + name, bytes);
        }
    }
#include "ultimate_back.inl"
    // All of a screen: its lettering, and one of the backgrounds.
    void back_of(Element* root, int which) {
        for (int k = 0; k < 3; k++) root->set_class(std::string("mpu-back-") + kBacks[k], k == which);
        root->set_class("mpu-over", which < 0); // (over a game: none of it)
    }
    void dress(Element* root, int which) {
        load_menu_art();
        load_dice();
        ContextId ctx = get_current_context();
        moving::build(ctx, root);
        root->set_font_family("Lilita One");
        root->set_class("mpu-root");
        back_of(root, which);
    }
    Label* heading(ContextId& ctx, Element* parent, const char* text) {
        Label* l = ctx.create_element<Label>(parent, text, LabelStyle::Large);
        l->set_font_size(64, Unit::Dp);
        l->set_line_height(74, Unit::Dp);
        l->set_flex_shrink(0);
        l->set_class("mpu-title");
        return l;
    }

    // A screen's answer: -1 open (or none asked yet), 0 closed without a choice, else the choice.
    std::atomic<int> answer{ -1 };
    // The MP3 board the party mode will play (0..5), -1 none (MP3's own setup chooses; or an MP1/MP2 board, which
    // plays on Chilly Waters', 0).
    std::atomic<int> mp3_board{ -1 };
    ContextId board_ctx = ContextId::null();
    ContextId mg_ctx = ContextId::null(); // the minigame select's (below)
    std::chrono::steady_clock::time_point opened_at;
    // A page that lists every choice of an option, the one it has now marked: pressing one takes it and goes back.
    using Choices = std::vector<std::pair<int, std::string>>;
    std::string words(std::string s);
    struct Picker {
        Element* page = nullptr;
        Label* head = nullptr;
        Element* list = nullptr;
        std::function<void(int)> chosen; // (after which the page before is shown again)
    };
    void build_picker(ContextId& ctx, Picker& p, Element* parent, void (*back)()) {
        p.page = ctx.create_element<Element>(parent);
        p.page->set_display(Display::None);
        p.page->set_flex_direction(FlexDirection::Column);
        p.page->set_align_items(AlignItems::Center);
        p.page->set_gap(18, Unit::Dp);
        p.page->set_width(100, Unit::Percent);
        p.head = heading(ctx, p.page, "");
        p.list = ctx.create_element<Element>(p.page);
        p.list->set_display(Display::Flex);
        p.list->set_flex_direction(FlexDirection::Column);
        p.list->set_align_items(AlignItems::Center);
        p.list->set_gap(12, Unit::Dp);
        p.list->set_as_navigation_container(NavigationType::GridCol);
        Button* b = ctx.create_element<Button>(p.page, "Back", ButtonStyle::Tertiary);
        b->add_pressed_callback(back);
    }
    void show_picker(ContextId& ctx, Picker& p, const std::string& title, const Choices& all, int now) {
        Skin skin;
        p.head->set_text(title);
        p.list->clear_children();
        const size_t across = all.size() > 6 ? 3 : 1;
        Element* row = nullptr;
        Button* first = nullptr;
        for (size_t i = 0; i < all.size(); i++) {
            if (i % across == 0) {
                row = ctx.create_element<Element>(p.list);
                row->set_display(Display::Flex);
                row->set_flex_direction(FlexDirection::Row);
                row->set_gap(12, Unit::Dp);
                row->set_as_navigation_container(NavigationType::GridRow);
            }
            const int v = all[i].first;
            Button* b = ctx.create_element<Button>(row, words(all[i].second), v == now ? ButtonStyle::Primary : ButtonStyle::Secondary);
            b->set_width(across == 1 ? 620 : 280, Unit::Dp);
            b->add_pressed_callback([&p, v]() { const auto f = p.chosen; f(v); });
            if (first == nullptr || v == now) first = b;
        }
        p.page->set_display(Display::Flex);
        ctx.set_autofocus_element(first);
        first->focus();
    }

    void choose_mg(int index);
    void choose_mg_character(int player);
    // Tests: MPU_LAB_NAV presses keys at random (ui_state.cpp): the screens are walked, nothing is started.
    bool lab_nav() { static const bool on = std::getenv("MPU_LAB_NAV") != nullptr; return on; }

    struct BoardEntry { int choice; const char* name; };
    struct GameColumn { const char* title; Color tint; std::vector<BoardEntry> boards; };

    const std::vector<GameColumn>& columns() {
        static const std::vector<GameColumn> cols = {
            { "MARIO PARTY 3", { 120, 80, 200, 255 }, {
                { 100, "Chilly Waters" }, { 101, "Deep Bloober Sea" }, { 102, "Spiny Desert" },
                { 103, "Woody Woods" }, { 104, "Creepy Cavern" }, { 105, "Waluigi's Island" } } },
            { "MARIO PARTY 2", { 40, 150, 70, 255 }, {
                { 1, "Western Land" }, { 2, "Pirate Land" }, { 3, "Horror Land" },
                { 4, "Space Land" }, { 5, "Mystery Land" }, { 6, "Bowser Land" } } },
            { "MARIO PARTY", { 200, 60, 50, 255 }, {
                { 7, "DK's Jungle Adventure" }, { 8, "Peach's Birthday Cake" }, { 9, "Yoshi's Tropical Island" },
                { 10, "Wario's Battle Canyon" }, { 11, "Luigi's Engine Room" }, { 12, "Mario's Rainbow Castle" },
                { 13, "Bowser's Magma Mountain" }, { 14, "Eternal Star" } } },
        };
        return cols;
    }

    void choose(int choice) {
        if (answer.load() != -1) {
            return;
        }
        if (choice >= 100) {
            mp3_board = choice - 100;
        } else if (choice > 0) {
            mp3_board = 0; // MP1's and MP2's boards play on Chilly Waters' code
        }
        answer = choice;
        hide_context(board_ctx);
        fprintf(stderr, "[ultimate-ui] board select: %d\n", choice);
    }

    bool title_shown_for_lab();
    void lab_title_pick(int pick);

    // Each frame while the screen is up: the lab's choice (tests), after a few seconds.
    void tiles_follow_window();
    void follow_update();
    void follow_board();
    class Ticker : public Element {
    public:
        Ticker(ResourceId rid, Element* parent) : Element(rid, parent, Events(EventType::Update)) {}
    protected:
        void process_event(const Event& e) override {
            if (e.type == EventType::Update) {
                tiles_follow_window();
                follow_update();
                follow_board();
                int pick = mpu_lab_ui_pick();
                if (title_shown_for_lab() && answer.load() == -1 &&
                    std::chrono::steady_clock::now() - opened_at > std::chrono::seconds(4)) {
                    // --ultimate-lab-ui-pick on the title: 3001 / 3002 as its buttons, 4000 + n a party on board n of
                    // the setup's list (its other settings as they are); anything else: the Party page's Start.
                    lab_title_pick(pick);
                    queue_update();
                    return;
                }
                if (pick >= 1000 && mg_ctx != ContextId::null() && is_context_shown(mg_ctx)) {
                    if (answer.load() == -1 && std::chrono::steady_clock::now() - opened_at > std::chrono::seconds(4)) {
                        static bool chooser = false;
                        if (pick == 3004 && !chooser) { chooser = true; choose_mg_character(1); }
                        static const char* via = std::getenv("MPU_LAB_VIA_MENU"); // (which: a game's number * 1000 + its own)
                        if (pick < 3000) choose_mg(via ? atoi(via) : pick - 1000);
                        if (via != nullptr) if (const char* next = strchr(via, ',')) via = next + 1; // ("148,124": the one after it the next time)
                    }
                    queue_update();
                    return;
                }
                if (pick >= 1000) pick = 0;
                if (pick != 0 && answer.load() == -1 &&
                    std::chrono::steady_clock::now() - opened_at > std::chrono::seconds(4)) {
                    choose(pick);
                }
                queue_update();
            }
        }
        std::string_view get_type_name() override { return "MpuTicker"; }
    };

    void build_board_select() {
        ContextId prev = try_close_current_context();
        board_ctx = create_context();
        board_ctx.open();
        board_ctx.set_captures_input(true);
        board_ctx.set_captures_mouse(true);

        Element* root = board_ctx.create_element<Element>(board_ctx.get_root_element());
        root->set_display(Display::Flex);
        root->set_position(Position::Absolute);
        root->set_top(0);
        root->set_left(0);
        root->set_right(0);
        root->set_bottom(0);
        root->set_flex_direction(FlexDirection::Column);
        root->set_align_items(AlignItems::Center);
        root->set_background_color(Color{ 10, 14, 40, 235 });
        root->set_padding(24, Unit::Dp);

        Ticker* ticker = board_ctx.create_element<Ticker>(root);
        ticker->queue_update();

        Label* title = board_ctx.create_element<Label>(root, "CHOOSE A BOARD", LabelStyle::Large);
        title->set_margin_bottom(6, Unit::Dp);
        Label* sub = board_ctx.create_element<Label>(root, "Every board from Mario Party, Mario Party 2 and Mario Party 3", LabelStyle::Small);
        sub->set_margin_bottom(18, Unit::Dp);

        Element* row = board_ctx.create_element<Element>(root);
        row->set_display(Display::Flex);
        row->set_flex_direction(FlexDirection::Row);
        row->set_justify_content(JustifyContent::Center);
        row->set_gap(18, Unit::Dp);
        row->set_width(100, Unit::Percent);
        row->set_max_width(1400, Unit::Dp);
        row->set_as_navigation_container(NavigationType::Horizontal);

        Button* first = nullptr;
        const bool mp1 = mpu_mp1_boards_ready();
        for (const GameColumn& col : columns()) {
            if (!mp1 && col.boards.front().choice >= 7 && col.boards.front().choice < 100) {
                continue;
            }
            Element* box = board_ctx.create_element<Element>(row);
            box->set_display(Display::Flex);
            box->set_flex_direction(FlexDirection::Column);
            box->set_align_items(AlignItems::Stretch);
            box->set_gap(8, Unit::Dp);
            box->set_padding(14, Unit::Dp);
            box->set_flex(1.0f, 1.0f);
            box->set_flex_basis(0, Unit::Dp);
            box->set_border_radius(12, Unit::Dp);
            box->set_border_width(2, Unit::Dp);
            box->set_border_color(col.tint);
            box->set_background_color(Color{ uint8_t(col.tint.r / 4), uint8_t(col.tint.g / 4), uint8_t(col.tint.b / 4), 220 });
            box->set_as_navigation_container(NavigationType::Vertical);

            Label* head = board_ctx.create_element<Label>(box, col.title, LabelStyle::Normal);
            head->set_color(col.tint);
            head->set_margin_bottom(6, Unit::Dp);
            head->set_text_align(TextAlign::Center);

            for (const BoardEntry& b : col.boards) {
                Button* btn = board_ctx.create_element<Button>(box, b.name, ButtonStyle::Secondary);
                int choice = b.choice;
                btn->add_pressed_callback([choice]() { choose(choice); });
                if (first == nullptr) {
                    first = btn;
                }
            }
        }

        Element* foot = board_ctx.create_element<Element>(root);
        foot->set_display(Display::Flex);
        foot->set_margin_top(18, Unit::Dp);
        Button* back = board_ctx.create_element<Button>(foot, "Back", ButtonStyle::Tertiary);
        back->add_pressed_callback([]() { choose(0); });

        if (first != nullptr) {
            board_ctx.set_autofocus_element(first);
        }
        board_ctx.close();
        if (prev != ContextId::null()) {
            prev.open();
        }
    }
}

namespace {
    // The minigame select (screen 2). Its answer: 1000 + the minigame's index in sMpuMinigames.
#define MPU_MINIGAME_COUNT_CPP (sizeof(mpu_data::sMpuMinigames) / sizeof(mpu_data::sMpuMinigames[0]))
    // The minigames in the order the lists show them: the table's, which saved lists and the online words go by, with the
    // three Bumper Ball Mazes together (MP1's own numbers have them apart).
    const std::vector<int>& mg_shown() {
        static const std::vector<int> order = []() {
            std::vector<int> o, mazes;
            for (int i = 0; i < int(MPU_MINIGAME_COUNT_CPP); i++) {
                const mpu_data::MpuMinigame& m = mpu_data::sMpuMinigames[i];
                (m.game == 1 && (m.id == 28 || m.id == 37 || m.id == 54) ? mazes : o).push_back(i);
            }
            if (!mazes.empty()) o.insert(std::lower_bound(o.begin(), o.end(), mazes[0]), mazes.begin(), mazes.end());
            return o;
        }();
        return order;
    }
    Element* mg_grid = nullptr;
    Label* mg_status = nullptr;
    std::atomic<bool> skip_rules{ std::getenv("MPU_LAB_SKIP") != nullptr };        // Minigames, Free Play and a tournament: no page of instructions
    std::string skip_words() { return skip_rules.load() ? "Skip Instructions: On" : "Skip Instructions: Off"; }
    Button* mg_first = nullptr;
    std::vector<Button*> mg_game_buttons, mg_type_buttons;
    Button* mg_chr_buttons[4] = {};
    Image* mg_faces[4] = {};
    Button* mg_cpu_buttons[4] = {};
    int mg_game = 0;   // 0 all, else 1..3
    int mg_type = -1;  // -1 all, else the list's type (0 4P also takes 7)
    std::atomic<int> mg_levels[4] = { {2}, {2}, {2}, {2} }; // the computers' in Free Play: 0 Easy, 1 Normal, 2 Hard
    std::atomic<int> players[8] = { {0}, {1}, {2}, {3}, {1}, {1}, {1}, {1} }; // characters, then COM (1) or not
    std::string status_text;

    const char* kChrNames[8] = { "Mario", "Luigi", "Peach", "Yoshi", "Wario", "Donkey Kong", "Waluigi", "Daisy" };
    // MP2's costumes, by the board they are worn on there. Waluigi and Daisy, not in that game, have the ones made for
    // them (ultimate_costumes.h) while that mod is on (the Mods page): a costume chosen is kept, but not worn, while it is off.
    // A saved party's and an online host's are worn anyway.
    const char* kCostumes[6] = { "Normal outfit", "Western Land", "Pirate Land", "Horror Land",
                                 "Space Land", "Mystery Land" };
    std::atomic<bool> new_costumes{ true };
    bool dressed(int chr) { return (chr & 7) < 6 || (new_costumes && mpu_costumes_ready()); }
    int worn(int chr, int costume) { return dressed(chr) ? costume % 6 : 0; }
    const char* costume_name(int chr, int costume) { return dressed(chr) ? kCostumes[costume % 6] : "-"; }
    // The page a character is chosen on: the eight, their faces and names, all at once.
    // The characters' faces, as pictures "?/mpu_face_<character>".
    void load_faces() {
        static bool faces = false;
        if (!faces) {
            faces = true;
            for (int k = 0; k < 8; k++) {
                int w = 0, h = 0;
                const std::vector<char> large = mpu_portrait_picture(k, w, h);
                if (!large.empty()) { queue_image_from_bytes_rgba32("?/mpu_face_" + std::to_string(k), large, w, h); continue; }
                const std::vector<char> face = mpu_face_picture(k);
                if (!face.empty()) queue_image_from_bytes_rgba32("?/mpu_face_" + std::to_string(k), face, 30, 30);
            }
            for (int k = 0; k < 2; k++) {
                int w = 0, h = 0;
                const std::vector<char> count = mpu_count_picture(k, w, h);
                if (!count.empty()) queue_image_from_bytes_rgba32(k ? "?/mpu_coin" : "?/mpu_star", count, w, h);
            }
        }
    }
    std::string face_name(int chr) { return "?/mpu_face_" + std::to_string(chr & 7); }
    // A face in the middle of its square place; the one looked at is larger.
    void size_face(Image* f, float place, float size) {
        f->set_width(size, Unit::Dp);
        f->set_height(size, Unit::Dp);
        f->set_left((place - size) / 2, Unit::Dp);
        f->set_top((place - size) / 2, Unit::Dp);
    }
    template <typename F> void in_context(ContextId& ctx, F f) {
        const auto lock = recompui::lock_ui();
        const bool opened = ctx.open_if_not_already();
        f();
        if (opened) ctx.close();
    }
    // A player's character on the setup pages: a button with the face alone.
    Button* face_button(ContextId& ctx, Element* parent, int chr, Image*& face) {
        load_faces();
        Button* b = ctx.create_element<Button>(parent, "", ButtonStyle::Basic);
        b->set_border_width(0, Unit::Dp);
        b->hide_focus_ring();
        b->set_width(96, Unit::Dp);
        b->set_min_width(96, Unit::Dp);
        b->set_height(96, Unit::Dp);
        b->set_min_height(96, Unit::Dp);
        b->set_max_height(96, Unit::Dp);
        b->set_padding(0, Unit::Dp);
        face = ctx.create_element<Image>(b, face_name(chr));
        face->set_position(Position::Absolute);
        size_face(face, 96, 84);
        b->set_looked_at_callback([&ctx, f = face](bool on) { in_context(ctx, [&]() { size_face(f, 96, on ? 100.0f : 84.0f); }); });
        return b;
    }

    struct ChrChooser {
        Element* page = nullptr;
        Label* head = nullptr;
        Button* button[8] = {};
        Label* who[8] = {}; // the players who have them
        Button* back = nullptr;
    };
    void build_chooser(ContextId& ctx, ChrChooser& c, Element* parent, void (*chosen)(int chr), void (*left)()) {
        load_faces();
        c.page = ctx.create_element<Element>(parent);
        c.page->set_display(Display::None);
        c.page->set_flex_direction(FlexDirection::Column);
        c.page->set_align_items(AlignItems::Center);
        c.page->set_justify_content(JustifyContent::Center);
        c.page->set_gap(18, Unit::Dp);
        c.page->set_width(100, Unit::Percent);
        c.head = heading(ctx, c.page, "");
        Element* grid = ctx.create_element<Element>(c.page);
        grid->set_display(Display::Flex);
        grid->set_flex_direction(FlexDirection::Column);
        grid->set_gap(14, Unit::Dp);
        grid->set_as_navigation_container(NavigationType::GridCol);
        for (int r = 0; r < 2; r++) {
            Element* row = ctx.create_element<Element>(grid);
            row->set_display(Display::Flex);
            row->set_flex_direction(FlexDirection::Row);
            row->set_gap(14, Unit::Dp);
            row->set_as_navigation_container(NavigationType::GridRow);
            for (int k = r * 4; k < r * 4 + 4; k++) {
                Button* b = c.button[k] = ctx.create_element<Button>(row, "", ButtonStyle::Basic);
                b->set_border_width(0, Unit::Dp);
                b->set_padding(0, Unit::Dp);
                b->hide_focus_ring();
                b->set_flex_direction(FlexDirection::Column);
                b->set_justify_content(JustifyContent::FlexStart);
                b->set_width(230, Unit::Dp);
                b->set_height(290, Unit::Dp);
                b->set_min_height(290, Unit::Dp);
                b->set_max_height(290, Unit::Dp);
                Element* place = ctx.create_element<Element>(b);
                place->set_position(Position::Relative);
                place->set_width(210, Unit::Dp);
                place->set_height(210, Unit::Dp);
                place->set_flex_shrink(0);
                Image* face = ctx.create_element<Image>(place, face_name(k));
                face->set_position(Position::Absolute);
                size_face(face, 210, 168);
                Label* name = ctx.create_element<Label>(b, kChrNames[k], LabelStyle::Normal);
                c.who[k] = ctx.create_element<Label>(b, "", LabelStyle::Small);
                b->set_looked_at_callback([&ctx, face, name](bool on) { in_context(ctx, [&]() {
                    size_face(face, 210, on ? 208.0f : 168.0f);
                    name->set_color(on ? Color{ 255, 227, 74, 255 } : Color{ 255, 255, 255, 255 });
                }); });
                b->add_pressed_callback([chosen, k]() { chosen(k); });
            }
        }
        c.back = ctx.create_element<Button>(c.page, "Back", ButtonStyle::Tertiary);
        c.back->add_pressed_callback([left]() { left(); });
    }
    void show_chooser(ContextId& ctx, ChrChooser& c, int player, const std::atomic<int>* chars) {
        c.head->set_text("PLAYER " + std::to_string(player + 1) + "'S CHARACTER");
        const int now = chars[player].load() & 7;
        for (int k = 0; k < 8; k++) {
            std::string who;
            for (int p = 0; p < 4; p++) {
                if ((chars[p].load() & 7) == k) who += (who.empty() ? "Player " : ", ") + std::to_string(p + 1);
            }
            c.who[k]->set_text(who.empty() ? "\xC2\xA0" : who);
            int first = 0;
            while (first < 3 && (chars[first].load() & 7) != k) first++;
            static const Color of[4] = { { 255, 120, 110, 255 }, { 120, 190, 255, 255 }, { 255, 210, 80, 255 }, { 120, 235, 130, 255 } }; // (the players' cards')
            c.who[k]->set_color(of[first]);
        }
        c.page->set_display(Display::Flex);
        ctx.set_autofocus_element(c.button[now]);
        c.button[now]->focus();
    }

    Button* mg_costume_buttons[4] = {};
    std::atomic<int> mg_costumes[4] = { {0}, {0}, {0}, {0} };
    // The players' characters wear these from now on.
    void wear(const std::atomic<int>* chars, const std::atomic<int>* costumes, const int (&pads)[4] = { 0, 1, 2, 3 }) {
        int c[4], w[4];
        for (int p = 0; p < 4; p++) c[p] = chars[p].load() & 7, w[p] = costumes[p].load() % 6;
        mpu_wear(c, w, pads);
        fprintf(stderr, "[ultimate-ui] costumes %d %d %d %d %d %d %d %d\n", mpu_costumes[0], mpu_costumes[1], mpu_costumes[2],
                mpu_costumes[3], mpu_costumes[4], mpu_costumes[5], mpu_costumes[6], mpu_costumes[7]);
    }
    struct TypeTab { int type; const char* name; };
    const TypeTab kTypes[] = { { -1, "Any" }, { 0, "4P" }, { 1, "1v3" }, { 2, "2v2" }, { 3, "Battle" },
                               { 4, "Duel" }, { 5, "Item" }, { 8, "1P" }, { 6, "Game Guy" } };
    const char* kGameTag[4] = { "", "MP1", "MP2", "MP3" };

    // "BOUNCE 'N' TROUNCE" -> "Bounce 'N' Trounce".
    std::string title_case(const char* s) {
        std::string out;
        bool start = true;
        for (const char* p = s; *p; p++) {
            char c = *p;
            if (c >= 'A' && c <= 'Z' && !start) c = char(c - 'A' + 'a');
            out += c;
            start = (c == ' ' || c == '-' || c == '(' || c == '.');
        }
        return out;
    }

    bool type_matches(int list_type, int want) {
        if (want < 0) return true;
        if (want == 0) return list_type == 0 || list_type == 7;
        return list_type == want || (want == 8 && list_type == 9);
    }

    void fill_grid();
    const char* const mg_level_names[3] = { "Easy", "Normal", "Hard" };

    // Changes to the screen from its own callbacks (the UI thread, the context perhaps already open).
    template <typename F> void edit_mg(F f) {
        Skin skin;
        const auto lock = lock_ui();
        bool opened = mg_ctx.open_if_not_already();
        f();
        if (opened) mg_ctx.close();
    }

    void restyle_tabs() {
        for (size_t i = 0; i < mg_game_buttons.size(); i++) {
            mg_game_buttons[i]->apply_button_style(int(i) == mg_game ? ButtonStyle::Primary : ButtonStyle::Tertiary);
        }
        for (size_t i = 0; i < mg_type_buttons.size(); i++) {
            mg_type_buttons[i]->apply_button_style(kTypes[i].type == mg_type ? ButtonStyle::Primary : ButtonStyle::Tertiary);
        }
    }

    void choose_mg(int index) {
        if (answer.load() != -1 || lab_nav()) return;
        answer = 1000 + index;
        hide_context(mg_ctx);
        fprintf(stderr, "[ultimate-ui] minigame select: %d (%s)\n", index, mpu_data::sMpuMinigames[index].name);
    }

    void fill_grid() {
        mg_grid->clear_children();
        mg_first = nullptr;
        int n = 0;
        for (int i : mg_shown()) {
            const mpu_data::MpuMinigame& m = mpu_data::sMpuMinigames[i];
            if ((mg_game != 0 && m.game != mg_game) || !type_matches(m.type, mg_type)) continue;
            if (m.game == 1 && !mpu_mp1_boards_ready()) continue; // MP1's minigames need its ROM too
            std::string text = std::string(kGameTag[m.game]) + "  " + std::string(m.title);
            Button* b = mg_ctx.create_element<Button>(mg_grid, text, m.game == 1 ? ButtonStyle::Primary : m.game == 2 ? ButtonStyle::Success : ButtonStyle::Secondary);
            b->set_width(32, Unit::Percent);
            b->set_label_size(26);
            int index = i;
            b->add_pressed_callback([index]() { choose_mg(index); });
            if (mg_first == nullptr) mg_first = b;
            n++;
        }
        if (n == 0) {
            mg_ctx.create_element<Label>(mg_grid, "No minigames of that kind", LabelStyle::Normal);
        }
        mg_ctx.set_autofocus_element(mg_first);
    }

    ChrChooser mg_chooser;
    Element* mg_page = nullptr; // all of the screen but the chooser
    int mg_chooser_player = 0;
    void choose_mg_character(int player) {
        edit_mg([player]() {
            mg_chooser_player = player;
            mg_page->set_display(Display::None);
            show_chooser(mg_ctx, mg_chooser, player, players);
        });
    }
    void leave_mg_chooser() {
        edit_mg([]() {
            const int p = mg_chooser_player;
            mg_faces[p]->set_src(face_name(players[p].load()));
            mg_costume_buttons[p]->set_text(costume_name(players[p].load() & 7, mg_costumes[p].load()));
            mg_chooser.page->set_display(Display::None);
            mg_page->set_display(Display::Flex);
            mg_ctx.set_autofocus_element(mg_chr_buttons[p]);
            mg_chr_buttons[p]->focus();
        });
    }

    Picker mg_picker;
    bool mg_picker_level = false; // it was opened for a computer's level
    Button* mg_level_buttons[4] = {};
    void refresh_mg_level(int p) { // (beside who plays: its place stays there when nobody's)
        mg_level_buttons[p]->set_text(mg_level_names[mg_levels[p].load()]);
        mg_level_buttons[p]->set_visibility(players[4 + p].load() ? Visibility::Visible : Visibility::Hidden);
        mg_level_buttons[p]->set_enabled(players[4 + p].load() != 0);
    }
    void leave_mg_picker() {
        edit_mg([]() {
            const int p = mg_chooser_player;
            mg_costume_buttons[p]->set_text(costume_name(players[p].load() & 7, mg_costumes[p].load()));
            refresh_mg_level(p);
            mg_picker.page->set_display(Display::None);
            mg_page->set_display(Display::Flex);
            Button* from = mg_picker_level ? mg_level_buttons[p] : mg_costume_buttons[p];
            mg_ctx.set_autofocus_element(from);
            from->focus();
        });
    }

    void build_minigame_select() {
        Skin skin;
        ContextId prev = try_close_current_context();
        mg_ctx = create_context();
        mg_ctx.open();
        mg_ctx.set_captures_input(true);
        mg_ctx.set_captures_mouse(true);

        Element* root = mg_ctx.create_element<Element>(mg_ctx.get_root_element());
        root->set_display(Display::Flex);
        root->set_position(Position::Absolute);
        root->set_top(0);
        root->set_left(0);
        root->set_right(0);
        root->set_bottom(0);
        root->set_flex_direction(FlexDirection::Column);
        root->set_align_items(AlignItems::Center);
        root->set_justify_content(JustifyContent::Center);
        root->set_background_color(Color{ 12, 60, 70, 255 });
        dress(root, 1);
        root->set_padding(18, Unit::Dp);

        Ticker* ticker = mg_ctx.create_element<Ticker>(root);
        ticker->queue_update();

        build_picker(mg_ctx, mg_picker, root, leave_mg_picker);
        build_chooser(mg_ctx, mg_chooser, root, [](int chr) { players[mg_chooser_player] = chr; leave_mg_chooser(); }, leave_mg_chooser);
        root = mg_page = mg_ctx.create_element<Element>(root);
        root->set_display(Display::Flex);
        root->set_flex_direction(FlexDirection::Column);
        root->set_align_items(AlignItems::Center);
        root->set_width(100, Unit::Percent);
        root->set_height(100, Unit::Percent);
        root->set_gap(10, Unit::Dp);

        heading(mg_ctx, root, "MINIGAMES");
        mg_status = mg_ctx.create_element<Label>(root, status_text.empty() ? "Mario Party, Mario Party 2 and Mario Party 3" : status_text, LabelStyle::Small);
        mg_status->set_flex_shrink(0);

        Button* skip = mg_ctx.create_element<Button>(root, skip_words(), ButtonStyle::Secondary);
        skip->set_flex_shrink(0);
        skip->set_min_width(340, Unit::Dp);
        skip->add_pressed_callback([skip]() { skip_rules = !skip_rules.load(); edit_mg([skip]() { skip->set_text(skip_words()); }); });

        // The players: a character each (press to change) and who plays it.
        Element* prow = mg_ctx.create_element<Element>(root);
        prow->set_display(Display::Flex);
        prow->set_flex_direction(FlexDirection::Row);
        prow->set_gap(10, Unit::Dp);
        prow->set_flex_shrink(0);
        prow->set_as_navigation_container(NavigationType::Horizontal);
        for (int p = 0; p < 4; p++) {
            Element* card = mg_ctx.create_element<Element>(prow);
            card->set_display(Display::Flex);
            card->set_flex_direction(FlexDirection::Column);
            card->set_align_items(AlignItems::Center);
            card->set_gap(10, Unit::Dp);
            card->set_padding(8, Unit::Dp);
            card->set_class("mpu-card");
            card->set_class("mpu-p" + std::to_string(p + 1));
            card->set_as_navigation_container(NavigationType::Vertical);
            std::string head = "Player " + std::to_string(p + 1);
            mg_ctx.create_element<Label>(card, head, LabelStyle::Small);
            mg_chr_buttons[p] = face_button(mg_ctx, card, players[p].load(), mg_faces[p]);
            mg_chr_buttons[p]->add_pressed_callback([p]() { choose_mg_character(p); });
            mg_costume_buttons[p] = mg_ctx.create_element<Button>(card, costume_name(players[p].load() & 7, mg_costumes[p].load()), ButtonStyle::Tertiary);
            mg_costume_buttons[p]->add_pressed_callback([p]() {
                if (!dressed(players[p].load())) return;
                edit_mg([p]() {
                    mg_chooser_player = p;
                    mg_picker_level = false;
                    mg_page->set_display(Display::None);
                    mg_picker.chosen = [p](int v) { mg_costumes[p] = v; leave_mg_picker(); };
                    Choices c;
                    for (int k = 0; k < 6; k++) c.push_back({ k, kCostumes[k] });
                    show_picker(mg_ctx, mg_picker, "PLAYER " + std::to_string(p + 1) + "'S OUTFIT", c, mg_costumes[p].load());
                });
            });
            Element* who = mg_ctx.create_element<Element>(card);
            who->set_display(Display::Flex);
            who->set_flex_direction(FlexDirection::Row);
            who->set_gap(8, Unit::Dp);
            who->set_as_navigation_container(NavigationType::Horizontal);
            mg_cpu_buttons[p] = mg_ctx.create_element<Button>(who, players[4 + p].load() ? "COM" : "Player", ButtonStyle::Tertiary);
            mg_cpu_buttons[p]->add_pressed_callback([p]() {
                players[4 + p] = players[4 + p].load() ? 0 : 1;
                edit_mg([p]() { mg_cpu_buttons[p]->set_text(players[4 + p].load() ? "COM" : "Player"); refresh_mg_level(p); });
            });
            mg_level_buttons[p] = mg_ctx.create_element<Button>(who, "", ButtonStyle::Tertiary);
            mg_level_buttons[p]->add_pressed_callback([p]() {
                edit_mg([p]() {
                    mg_chooser_player = p;
                    mg_picker_level = true;
                    mg_page->set_display(Display::None);
                    mg_picker.chosen = [p](int v) { mg_levels[p] = v; leave_mg_picker(); };
                    show_picker(mg_ctx, mg_picker, "COMPUTER'S LEVEL", { { 0, "Easy" }, { 1, "Normal" }, { 2, "Hard" } }, mg_levels[p].load());
                });
            });
            refresh_mg_level(p);
        }

        // Filters: which game, which kind.
        Element* frow = mg_ctx.create_element<Element>(root);
        frow->set_display(Display::Flex);
        frow->set_flex_direction(FlexDirection::Row);
        frow->set_flex_wrap(FlexWrap::NoWrap);
        frow->set_justify_content(JustifyContent::Center);
        frow->set_gap(10, Unit::Dp);
        frow->set_flex_shrink(0);
        frow->set_as_navigation_container(NavigationType::Horizontal);
        const char* games[4] = { "All", "MP1", "MP2", "MP3" };
        mg_game_buttons.clear();
        for (int g = 0; g < 4; g++) {
            Button* b = mg_ctx.create_element<Button>(frow, games[g], ButtonStyle::Tertiary);
            b->add_pressed_callback([g]() { mg_game = g; edit_mg([]() { restyle_tabs(); fill_grid(); }); });
            mg_game_buttons.push_back(b);
        }
        Element* gap = mg_ctx.create_element<Element>(frow);
        gap->set_width(24, Unit::Dp);
        Element* trow = frow; // the kinds after the games, on the same line
        mg_type_buttons.clear();
        for (const TypeTab& t : kTypes) {
            int type = t.type;
            Button* b = mg_ctx.create_element<Button>(trow, t.name, ButtonStyle::Tertiary);
            b->add_pressed_callback([type]() { mg_type = type; edit_mg([]() { restyle_tabs(); fill_grid(); }); });
            mg_type_buttons.push_back(b);
        }

        ScrollContainer* scroll = mg_ctx.create_element<ScrollContainer>(root, ScrollDirection::Vertical);
        scroll->set_flex(1.0f, 1.0f, 0.0f);
        scroll->set_width(100, Unit::Percent);
        scroll->set_max_width(1400, Unit::Dp);
        mg_grid = mg_ctx.create_element<Element>(scroll);
        mg_grid->set_display(Display::Flex);
        mg_grid->set_flex_direction(FlexDirection::Row);
        mg_grid->set_flex_wrap(FlexWrap::Wrap);
        mg_grid->set_justify_content(JustifyContent::Center);
        mg_grid->set_gap(12, Unit::Dp);
        mg_grid->set_as_navigation_container(NavigationType::Auto);

        Button* back = mg_ctx.create_element<Button>(root, "Back", ButtonStyle::Tertiary);
        back->set_flex_shrink(0);
        back->add_pressed_callback([]() {
            if (answer.load() != -1) return;
            answer = 0;
            hide_context(mg_ctx);
        });

        restyle_tabs();
        fill_grid();
        mg_ctx.close();
        if (prev != ContextId::null()) prev.open();
    }
}

namespace {
    // The title screen (screen 3) and the party setup (its Party, inside the same context). Answers: 3001 the
    // minigames, 3002 Mario Party 3's own menus, 4000 start the party set up (mpu_ui_party reads it).
    ContextId title_ctx = ContextId::null();
    Element* title_root = nullptr; // all of it
    std::atomic<int> party_mode{ 0 }; // the party page's: 0 a party, 1 Free Play (in a room), 2 a tournament, 3 MP3's Duel Mode
    std::atomic<int> duel_map{ 0 };   // Duel Mode's: which of MP3's six duel boards
    const char* const kDuelMaps[6] = { "Gate Guy", "Arrowhead", "Pipesqueak", "Blowhard", "Mr. Mover", "Backtrack" };
    namespace tour { extern std::atomic<int> level; std::string kept(); void read(const std::string& key, const std::vector<int>& v); }
    namespace run { std::string kept(); void read(const std::vector<int>& v); }
    Element* title_page = nullptr;
    Element* party_page = nullptr;
    Element* debug_page = nullptr;
    Button* debug_first = nullptr;
    // Debug Tests: 0 none, 1 the game's ending with player 1 the winner, 2 the ending with players 1 and 2 drawn,
    // 3 the board's intro only (back to the title when the first turn starts), 4 a party with the options below.
    std::atomic<int> party_debug{ 0 };
    struct DebugSpace { const char* name; int type; }; // MP3's space types; 21 a Bowser Bomb for player 1 each round
    const DebugSpace kDebugSpaces[] = { { "normal", 0 }, { "Happening", 4 }, { "Chance Time", 5 }, { "Item", 6 }, { "Bank", 7 },
        { "Battle", 9 }, { "Bowser", 12 }, { "Game Guy", 15 }, { "MP1 mushroom", 8 }, { "MP1 minigame", 10 } };
    // The events of a board (its mpu_board number) and a space each is on: every turn starts right before it.
    // (+ 1000 * (word + 1) + 10000 * value: what one of the board's words has to be; ultimate_boards.c mpu_event_test_word)
    struct DebugEvent { int board; const char* name; int space; };
    const DebugEvent kDebugEvents[] = {
        { 7, "? Boulder", 47 }, { 7, "Whomp's toll 1", 116 }, { 7, "Whomp's toll 2", 126 }, { 7, "Whomp's toll 3", 133 },
        { 7, "Junction 1", 122 }, { 7, "Junction 2", 123 }, { 7, "Koopa at the start", 121 }, { 7, "Boo", 129 }, { 7, "Bowser", 130 },
        { 7, "Star space", 119 },
        { 8, "? Goomba's seeds", 22 }, { 8, "Goomba's lottery", 81 }, { 8, "Bowser", 85 }, { 8, "Koopa at the start", 84 }, { 8, "Star space", 80 },
        { 9, "? Star and Bowser swap", 0 }, { 9, "Thwomp's toll 1", 72 }, { 9, "Thwomp's toll 2", 77 }, { 9, "Koopa at the start", 71 },
        { 9, "Star or Bowser 1", 74 }, { 9, "Star or Bowser 2", 76 }, { 9, "Boo", 73 },
        { 10, "? Cannon turns", 38 }, { 10, "Cannon 1", 101 }, { 10, "Cannon 2", 90 }, { 10, "Cannon 3", 107 }, { 10, "Cannon 4", 103 },
        { 10, "Bowser's cannon", 94 }, { 10, "Fly Guy", 89 }, { 10, "Boo", 106 }, { 10, "Koopa at the start", 88 }, { 10, "Star space", 99 },
        { 11, "? Doors change 1", 61 }, { 11, "? Doors change 2", 62 }, { 11, "? Robot", 16 }, { 11, "Door", 102 }, { 11, "Bowser", 96 },
        { 11, "Robot's lift", 113 }, { 11, "Junction 1", 110 }, { 11, "Junction 2", 103 }, { 11, "Boo", 105 }, { 11, "Koopa at the start", 94 }, { 11, "Star space", 114 },
        { 12, "? Tower turns", 24 }, { 12, "Tower top (Toad)", 60 }, { 12, "Tower top 2 (Bowser)", 11060 }, { 12, "Junction 1", 61 }, { 12, "Junction 2", 62 }, { 12, "Boo", 59 }, { 12, "Koopa at the start", 63 },
        { 13, "? Eruption", 1 }, { 13, "Bowser", 81 }, { 13, "Roulette 1", 73 }, { 13, "Roulette 2", 75 }, { 13, "Roulette 3", 77 },
        { 13, "Koopa at the start", 72 }, { 13, "Boo", 68 }, { 13, "Bowser's return", 71 }, { 13, "Star space", 67 },
        { 14, "? Warps change", 42 }, { 14, "Warp", 66 }, { 14, "Bowser", 87 }, { 14, "Junction", 89 }, { 14, "Boo", 86 }, { 14, "Star space", 85 },
        { 1, "? Shy Guy", 55 }, { 1, "? Train", 61 }, { 1, "Train station 1", 174 }, { 1, "Train station 2", 11176 }, { 1, "Train station 3", 21178 }, { 1, "Milk bar", 171 }, { 1, "Boo", 175 }, { 1, "Locked gate 1 (with a key)", 40169 }, { 1, "Locked gate 1 (no key)", 50169 }, { 1, "Locked gate 2 (with a key)", 40170 }, { 1, "Locked gate 2 (no key)", 50170 }, { 1, "Bank", 94 }, { 1, "Bank 2", 138 }, { 1, "Shop", 167 }, { 1, "Star space", 998 },
        { 2, "? Dolphin", 3 }, { 2, "? Cannons", 9 }, { 2, "? Cannons 2", 25 }, { 2, "Thwomp's toll", 120 }, { 2, "Boo", 125 }, { 2, "Bank", 77 }, { 2, "Bank 2", 37 }, { 2, "Shop", 115 }, { 2, "Star space", 998 },
        { 3, "? Day and night", 24 }, { 3, "Turn starts: night falls", 906 }, { 3, "Turn starts: day comes", 905 }, { 3, "Mr. I", 1 }, { 3, "Mr. I 2", 13 }, { 3, "Boo", 2 }, { 3, "Boo 2", 19 }, { 3, "Lantern", 14 }, { 3, "Big Boo (night)", 21021 }, { 3, "Big Boo 2 (everyone's stars)", 31021 }, { 3, "Boo (night)", 21007 }, { 3, "Day comes (night)", 21019 }, { 3, "Locked gate 1 (with a key)", 40003 }, { 3, "Locked gate 1 (no key)", 50003 }, { 3, "Locked gate 2 (with a key)", 40020 }, { 3, "Locked gate 2 (no key)", 50020 }, { 3, "Bank", 44 }, { 3, "Bank 2", 60 }, { 3, "Shop", 11 }, { 3, "Star space", 998 },
        { 4, "? Police chase", 10 }, { 4, "? Police chase 2", 30 }, { 4, "? With a car on patrol", 12010 }, { 4, "? With a car on patrol 2", 13030 }, { 4, "Police car's toll", 3 }, { 4, "Police car's toll 2", 7 }, { 4, "Bowser's countdown", 95 }, { 4, "Bowser's beam (at 1)", 11095 }, { 4, "Boo", 5 }, { 4, "Boo 2", 9 }, { 4, "Locked gate 1 (with a key)", 40001 }, { 4, "Locked gate 1 (no key)", 50001 }, { 4, "Locked gate 2 (with a key)", 40004 }, { 4, "Locked gate 2 (no key)", 50004 }, { 4, "Bank", 12 }, { 4, "Bank 2", 34 }, { 4, "Shop", 2 }, { 4, "Star space", 998 },
        { 5, "? Light beam", 42 }, { 5, "Bob-omb 1", 103 }, { 5, "Bob-omb 2", 109 }, { 5, "Relic's curse 1", 105 }, { 5, "Relic's curse 2", 111 }, { 5, "Boo", 108 }, { 5, "Locked gate 1 (with a key)", 40107 }, { 5, "Locked gate 1 (no key)", 50107 }, { 5, "Locked gate 2 (with a key)", 40110 }, { 5, "Locked gate 2 (no key)", 50110 }, { 5, "Bank", 53 }, { 5, "Bank 2", 44 }, { 5, "Shop", 106 }, { 5, "Star space", 998 },
        { 6, "Bowser Bank (two pass, two land)", 991 }, { 6, "? Pipe 1", 5 }, { 6, "? Pipe 2", 65 }, { 6, "? Blooper's show", 9 }, { 6, "Show's way out", 92 }, { 6, "Parade, way 1", 900 }, { 6, "Parade, way 2", 901 }, { 6, "Parade, way 3", 902 }, { 6, "Parade, way 4", 903 }, { 6, "Parade, way 5", 904 }, { 6, "Parade office", 130 }, { 6, "Arrows 1", 150 }, { 6, "Arrows 2", 152 }, { 6, "Boo", 149 }, { 6, "Locked gate 1 (with a key)", 40132 }, { 6, "Locked gate 1 (no key)", 50132 }, { 6, "Locked gate 2 (with a key)", 40148 }, { 6, "Locked gate 2 (no key)", 50148 }, { 6, "Bank", 44 }, { 6, "Bank 2", 49 }, { 6, "Bank 3", 68 }, { 6, "Shop", 140 }, { 6, "Shop 2", 131 }, { 6, "Star space", 998 },
        // The spaces a board got from Ultimate, and who stands where the star isn't (ultimate_boards.c event_test).
        { 7, "The new shop", 996 }, { 7, "The new banks: land, pass, land, land", 992 }, { 8, "The new shop", 996 }, { 8, "The new banks: land, pass, land, land", 992 }, { 9, "The new shop", 996 }, { 9, "The new banks: land, pass, land, land", 992 }, { 10, "The new shop", 996 }, { 10, "The new banks: land, pass, land, land", 992 }, { 11, "The new shop", 996 }, { 11, "The new banks: land, pass, land, land", 992 }, { 12, "The new shop", 996 }, { 12, "The new banks: land, pass, land, land", 992 }, { 13, "The new shop", 996 }, { 13, "The new banks: land, pass, land, land", 992 }, { 14, "The new shop", 996 }, { 14, "The new banks: land, pass, land, land", 992 },
        { 1, "Baby Bowser's black star", 997 }, { 1, "The false Toad", 995 }, { 1, "Baby Bowser's shop", 994 }, { 1, "Bowser Bomb item game", 993 }, { 2, "Baby Bowser's black star", 997 }, { 2, "The false Toad", 995 }, { 2, "Baby Bowser's shop", 994 }, { 2, "Bowser Bomb item game", 993 }, { 3, "Baby Bowser's black star", 997 }, { 3, "The false Toad", 995 }, { 3, "Baby Bowser's shop", 994 }, { 3, "Bowser Bomb item game", 993 }, { 4, "Baby Bowser's black star", 997 }, { 4, "The false Toad", 995 }, { 4, "Baby Bowser's shop", 994 }, { 4, "Bowser Bomb item game", 993 }, { 5, "Baby Bowser's black star", 997 }, { 5, "The false Toad", 995 }, { 5, "Baby Bowser's shop", 994 }, { 5, "Bowser Bomb item game", 993 }, { 6, "Baby Bowser's black star", 997 }, { 6, "The false Toad", 995 }, { 6, "Baby Bowser's shop", 994 }, { 6, "Bowser Bomb item game", 993 },
        { 100, "? Happening Space", 199 }, { 101, "? Happening Space", 199 }, { 102, "? Happening Space", 199 }, { 103, "? Happening Space", 199 }, { 104, "? Happening Space", 199 }, { 105, "? Happening Space", 199 }, 
        { 100, "Snowman (everyone presses)", 143 }, { 100, "Boo", 146 },
        { 101, "Button machine", 125 }, { 101, "Boo", 121 }, { 102, "Boo", 142 }, { 103, "Boo", 141 }, { 104, "Boo", 79 }, { 105, "Boo", 127 }, { 104, "Mine cart 1", 112 }, { 104, "Mine cart 2", 150 }, { 100, "Star space", 998 }, { 100, "The false star (after Multiplying Stars)", 997 }, { 101, "Star space", 998 }, { 101, "The false star (after Multiplying Stars)", 997 }, { 102, "Star space", 998 }, { 102, "The false star (after Multiplying Stars)", 997 }, { 103, "Star space", 998 }, { 103, "The false star (after Multiplying Stars)", 997 }, { 104, "Star space", 998 }, { 104, "The false star (after Multiplying Stars)", 997 }, { 105, "Star space", 998 }, { 105, "The false star (after Multiplying Stars)", 997 },
    };
    std::atomic<int> debug_event{ -1 }; // into the list; the board's own only
    const DebugEvent* debug_event_now(int board) {
        const int e = debug_event.load();
        return e >= 0 && e < int(std::size(kDebugEvents)) && kDebugEvents[e].board == board ? &kDebugEvents[e] : nullptr;
    }
    // The next of the board's, or none after the last.
    void debug_event_step(int board) {
        int e = debug_event_now(board) ? debug_event.load() + 1 : 0;
        while (e < int(std::size(kDebugEvents)) && kDebugEvents[e].board != board) e++;
        debug_event = e < int(std::size(kDebugEvents)) ? e : -1;
    }
    Button* debug_event_button = nullptr;
    const char* const kDebugBowser[] = { "any", "Coin Potluck", "Chance Time", "Revolution", "Appearing Act", "Multiplying Toads" }; // MP2's (twice in its roulette)
    const char* const kDebugWalk[] = { "forwards", "backwards", "back from a locked gate" };
    const char* const kDebugItems[] = { "none", "Mushroom", "Skeleton Key", "Poison Mushroom", "Reverse Mushroom", "Cellular Shopper", "Warp Block",
        "Plunder Chest", "Bowser Phone", "Dueling Glove", "Lucky Lamp", "Golden Mushroom", "Boo Bell", "Boo Repellent", "Bowser Suit", "Magic Lamp",
        "Koopa Kard", "Barter Box", "Lucky Charm", "Wacky Watch", "Boo Repellent (one player)", "Boo Repellent (two players)" }; // MP3's numbers + 1, then two more
    const char* const kDebugHidden[] = { "as usual", "always a star", "always coins", "always an item", "always the Bowser Bomb", "MP1's: always Boo", "MP1's: always Koopa", "MP1's: always Bowser" };
    std::atomic<int> debug_bowser{ 0 }, debug_walk{ 0 }, debug_item{ 0 }, debug_hidden{ 0 };
    Button *debug_hidden_button = nullptr, *debug_boo_button = nullptr;
    Button* debug_item_button = nullptr;
    Button *debug_bowser_button = nullptr, *debug_walk_button = nullptr, *debug_engine_button = nullptr;
    std::atomic<int> debug_engine{ 0 }; // 1: MP1's and MP2's minigames by the old helper programs, to compare, until the game is closed
    const char* const kDebugPlaces[] = { "the start", "the star", "the shop", "bank or Boo" };
    const int kDebugTurns[] = { 10, 1, 3, 5, 20 };
    std::atomic<int> debug_space{ 0 }, debug_turns{ 0 };             // into the two above
    std::atomic<int> debug_star{ 0 }, debug_duels{ 0 }, debug_bomb{ 0 };
    Button* debug_space_button = nullptr;
    Button* debug_turns_button = nullptr;
    Button* debug_star_button = nullptr;
    Button* debug_duels_button = nullptr;
    Button* debug_bomb_button = nullptr;
    Button* debug_human_button = nullptr;
    // The words of a button, its spaces kept from breaking the line.
    std::string words(std::string s) {
        return s;
    }
    Button* title_first = nullptr;
    Button* party_first = nullptr;
    Element* party_cards = nullptr; // the players' cards
    Button* party_start = nullptr;
    Label* debug_board_label = nullptr;
    Button* debug_chr[4] = {};
    Button* party_chr[4] = {};
    Image* party_faces[4] = {};
    Element* party_card[4] = {};
    Button* party_cpu[4] = {};
    Button* party_costume_buttons[4] = {};
    std::atomic<int> party_costumes[4] = { {0}, {0}, {0}, {0} };
    Button* party_level[4] = {};
    Button* party_turns_button = nullptr;
    std::atomic<int> party_board_index{ 0 };      // into all_boards()
    std::atomic<int> party_turns{ 20 };
    Button* party_changes_button = nullptr;       // Board Changes: all that Ultimate changes on the boards
    std::atomic<int> party_wheel{ 0 };            // whose minigames the wheel has: 0 every game's, 1..3, 4 the Custom list's
    std::atomic<int> game_opts[5] = { 0, 1, 0, 0, 0 }; // Default Game Options, in MP3's numbers: the minigame screen (0 shown), COM minigames (0 on), movement and messages (0 fast, 1 normal, 2 slow), saving (0 every turn, 2 off)
    Button* game_opt_buttons[5] = {};
    Element* options_page = nullptr;
    Element* modes_page = nullptr; // Minigames: Free Play or a tournament
    Button* modes_first = nullptr;
    Label* party_title = nullptr;
    Button* party_skip = nullptr; // Free Play's and a tournament's Skip Instructions
    Element* party_board_row = nullptr;
    Element* party_end_row = nullptr; // Start! and Back
    Element* party_options_row = nullptr;
    Element* load_page = nullptr;
    Element* load_list = nullptr;
    Button* load_back = nullptr;
    std::atomic<int> walk_fastest{ 0 };           // Movement Speed's last step, past the game's own Fast
    std::atomic<int> map_speed{ 0 };              // the map view's: 0 the game's, 1 half as fast again, 2 twice
    int speeds_word() {
        static const char* const test = std::getenv("MPU_LAB_SPEEDS"); // tests: the word itself (1 Fastest walking + 2 or 4 the map's)
        return test != nullptr ? std::atoi(test) : walk_fastest.load() | map_speed.load() << 1;
    }
    std::atomic<int> party_bonus_off{ 0 };        // Bonus Stars: Off
    std::atomic<int> party_guys{ 1 }, party_guys2{ 1 }; // Game Guy spaces added to MP1's boards, and to MP2's: 0 to 2 (0 is 3 in the word, where 0 is a party from before)
    std::atomic<int> party_bowsers{ 0 };          // Bowser spaces added to MP1's boards: 0 to 2
    std::atomic<int> party_bowser_kind{ 0 };      // whose Bowser spaces, on every board: 0 both, 1 MP2's, 2 MP3's
    std::atomic<int> party_battles{ 2 };          // battle spaces added to MP1's boards: 0 to 2
    std::atomic<int> party_new_mushrooms{ 0 }, party_new_minis{ 0 };   // MP1's mushroom and Mini-Game spaces added to MP2's boards: 0 to 2
    std::atomic<int> party_new_mushrooms3{ 0 }, party_new_minis3{ 0 }; // and to MP3's
    int game_picked();                            // the game of the board that is picked: 0 to 2
    std::atomic<int> party_item_onep{ 0 };        // MP1's 1-player minigames on the item spaces' wheels too, on every board
    std::atomic<int> party_mazes{ 0 };            // MP1's Bumper Ball Mazes among its 1-player minigames on the wheels (a Custom list has its own word on them)
    std::atomic<int> party_shops{ 1 };            // item shops added to MP1's boards: 0 or 1
    std::atomic<int> party_items{ 0 };            // item spaces added to MP1's boards: 0 to 2
    std::atomic<int> party_boo{ 0 };              // whose Boo is on every board: 0 MP2's and MP3's, 1 MP1's
    std::atomic<int> party_hidden{ 0 };           // whose hidden blocks: 0 MP3's, 1 MP1's, 2 both, 3 none
    std::atomic<int> party_banks{ 0 };            // bank spaces added to MP1's boards (2 at most)
    std::atomic<int> party_same{ 0 };             // players on one space duel: 0 in the last five turns, 1 always
    std::atomic<int> party_chaos{ 0 };            // Chaos Mode: 1 every space drawn by lot, 2 anew every turn
    int wheel_word() { return party_wheel.load() | party_hidden.load() << 8 | party_banks.load() << 10 | party_same.load() << 12 | party_chaos.load() << 13; }
    std::atomic<int> party_dark{ 0 };             // Baby Bowser's black star space on MP3's boards, and with it the Bowser Bomb there and his Appearing Act
    std::atomic<int> party_chance_from{ 0 };      // whose Chance Time comes, on every board: 0 any, else that game's
    std::atomic<int> party_chances{ 0 };          // Chance Time spaces added there, the same (one at most on Yoshi's Tropical Island: patches/ultimate_boards.c)
    Button* party_bonus_button = nullptr;
    int extras_word(bool drawn) { // kExtrasWord; drawn: with a new number for the places of the spaces a board gets
        const uint32_t n = !drawn ? 0 : std::getenv("MPU_LAB_SPACES") ? uint32_t(std::atoi(std::getenv("MPU_LAB_SPACES"))) : std::random_device{}();
        const int game = game_picked(), guys = (game == 0 ? party_guys : party_guys2).load();
        const int mushrooms = (game == 2 ? party_new_mushrooms3 : party_new_mushrooms).load(), minis = (game == 2 ? party_new_minis3 : party_new_minis).load();
        return party_bonus_off.load() | (guys == 0 ? 3 : guys) << 1 | party_bowsers.load() << 3 | party_bowser_kind.load() << 5 | int(n & 0xFFFF) << 7 |
            mushrooms << 23 | minis << 25 | (party_battles.load() == 1 ? 1 << 27 : 0) | party_item_onep.load() << 28 | (party_battles.load() == 0 ? 1 << 29 : 0) | (skip_rules.load() ? 1 << 30 : 0) |
            (party_mazes.load() ? int(1u << 31) : 0);
    }
    std::atomic<int> party_stars[4] = {};         // the handicap: the stars each player starts with (0..9)
    std::atomic<bool> party_stars_open{ false };  // the handicap is on: its row is shown and its stars are given
    int stars_given(int p) { return party_stars_open.load() ? party_stars[p].load() : 0; }
    Element* party_stars_row = nullptr;
    Button* party_stars_button = nullptr;
    Label* party_stars_labels[4] = {};
    Element* party_stars_cells[4] = {};
    std::atomic<int> party_onep{ 6 };             // MP1's 1P Mini-Game spaces, on any board: 6 MP1's 1-player minigames, 7 item spaces, 1 any minigame for everyone, 2 MP2's, 3 MP3's, 4 MP1's, 5 the Custom list's (0: as before there were 6 and 7, in saved games)
    std::atomic<int> party_mushrooms{ 0 };        // MP1's mushroom spaces: 0 item spaces, 1 its own mushrooms, 2 shops, 3 minigame spaces, 4 a mushroom or a poison one as an item
    // The Item Pool: whose items a party has, 0 MP2's and MP3's, 1 MP2's, 2 MP3's, 3 the Custom list's. The word has a bit
    // for each item taken out, as patches/ultimate_items.c takes them: MP3's numbers 0 to 18, then the Bowser Bomb.
    std::atomic<int> party_pool{ 0 };
    constexpr int item_count = 20;
    std::array<std::atomic<bool>, item_count> item_off{};
    struct PoolItem { int bit; bool two, three; const char* name; };
    const PoolItem kPoolItems[item_count] = {
        { 0, true, true, "Mushroom" }, { 10, true, true, "Golden Mushroom" }, { 1, true, true, "Skeleton Key" }, { 6, true, true, "Plunder Chest" },
        { 8, true, true, "Dueling Glove" }, { 5, true, true, "Warp Block" }, { 11, true, true, "Boo Bell" }, { 13, true, true, "Bowser Suit" },
        { 14, true, true, "Magic Lamp" }, { 19, true, false, "Bowser Bomb" }, { 2, false, true, "Poison Mushroom" }, { 3, false, true, "Reverse Mushroom" },
        { 4, false, true, "Cellular Shopper" }, { 7, false, true, "Bowser Phone" }, { 9, false, true, "Lucky Lamp" }, { 12, false, true, "Boo Repellant" },
        { 15, false, true, "Koopa Kard" }, { 16, false, true, "Barter Box" }, { 17, false, true, "Lucky Charm" }, { 18, false, true, "Wacky Watch" },
    };
    int items_word() {
        static const char* const test = std::getenv("MPU_LAB_ITEMS_OUT"); // tests: the bits themselves
        if (test != nullptr) return int(std::strtol(test, nullptr, 0)) & 0xFFFFF;
        int out = 0;
        for (const PoolItem& i : kPoolItems) {
            const int pool = party_pool.load();
            if (pool == 1 ? !i.two : pool == 2 ? !i.three : pool == 3 && item_off[i.bit]) out |= 1 << i.bit;
        }
        return out == 0xFFFFF ? 0 : out; // (none in: every item)
    }
    int mushrooms_word() { return (party_mushrooms.load() == 4 ? 1 | 1 << 30 : party_mushrooms.load()) | party_chance_from.load() << 2 | (party_shops.load() ? 0 : 16) | party_items.load() << 5 | items_word() << 7 | party_dark.load() << 27 | party_chances.load() << 28 | (party_boo.load() ? int(1u << 31) : 0); } // (what MP1's boards get goes with it, and the items)
    std::atomic<int> party_duels{ 0 };            // whose duels the duel wheel has, on every board: 0 (and 1, once) all, 2 MP2's, 3 MP3's, 4 the Custom list's
    constexpr int custom_count = int(sizeof(mpu_data::sMpuMinigames) / sizeof(mpu_data::sMpuMinigames[0]));
    std::array<std::atomic<bool>, custom_count> custom_off{}; // Board Changes' Custom list of minigames: these taken out
    // Driver's Ed is out of the list until a player puts it in: a long lesson for one is no roulette's prize.
    const int drivers_ed = []() {
        for (int i = 0; i < custom_count; i++) if (mpu_data::sMpuMinigames[i].game == 2 && mpu_data::sMpuMinigames[i].id == 57) { custom_off[i] = true; return i; }
        return -1;
    }();
    void custom_words(int32_t* v) { // into a party's words, where a tournament's pool would be (ultimate_tour.inl)
        for (int k = 0; k < 6; k++) v[41 + k] = 0;
        for (int i = 0; i < custom_count; i++) if (!custom_off[i]) v[41 + i / 32] |= int32_t(1u << (i % 32));
    }
    std::atomic<int> party_players[12] = { {0}, {1}, {2}, {3}, {0}, {1}, {1}, {1}, {1}, {1}, {1}, {1} }; // chr, COM, level
    const char* kLevels[3] = { "Easy", "Normal", "Hard" };
    const int kTurns[] = { 10, 15, 20, 25, 30, 35, 40, 45, 50 };

    struct AnyBoard { int choice; std::string name; };
    const std::vector<AnyBoard>& all_boards() {
        static std::vector<AnyBoard> list;
        if (list.empty()) {
            const bool mp1 = mpu_mp1_boards_ready();
            const char* tags[3] = { "MP3", "MP2", "MP1" };
            int k = 0;
            for (const GameColumn& col : columns()) {
                for (const BoardEntry& b : col.boards) {
                    if (!mp1 && b.choice >= 7 && b.choice < 100) continue;
                    list.push_back({ b.choice, std::string(b.name) + "   (" + tags[k] + ")" });
                }
                k++;
            }
        }
        return list;
    }

    template <typename F> void edit_title(F f) {
        Skin skin;
        const auto lock = lock_ui();
        // (one at a time: what is open, if anything is, is closed first and opened again after it; a room's news come with none)
        ContextId was = recompui::try_close_current_context();
        title_ctx.open();
        f();
        title_ctx.close();
        if (was != ContextId::null()) was.open();
    }

    // The choices of the title screen's options (page 13), and back to the page and the button they were opened from.
    Picker picker;
    int page_now = 0, picker_from = 1;
    Button* picker_button = nullptr;
    void show_page(int which);
    void refresh_party();
    void picker_back() {
        edit_title([]() {
            show_page(picker_from);
            refresh_party();
            title_ctx.set_autofocus_element(picker_button);
            picker_button->focus();
        });
    }
    void pick_one(Button* from, const char* title, const Choices& all, int now, std::function<void(int)> take) {
        edit_title([&]() {
            picker_from = page_now;
            picker_button = from;
            picker.chosen = [take](int v) { take(v); picker_back(); };
            show_page(13);
            show_picker(title_ctx, picker, title, all, now);
        });
    }
    void pick_costume(Button* from, int player, int now, std::function<void(int)> take, std::function<bool(int)> free = {}) {
        Choices c;
        for (int k = 0; k < 6; k++) if (k == now || !free || free(k)) c.push_back({ k, kCostumes[k] }); // (not what another player in this character wears)
        pick_one(from, ("PLAYER " + std::to_string(player + 1) + "'S OUTFIT").c_str(), c, now, take);
    }
    void pick_level(Button* from, int player) {
        pick_one(from, "COMPUTER'S LEVEL", { { 0, "Easy" }, { 1, "Normal" }, { 2, "Hard" } }, party_players[8 + player].load(), [player](int v) { party_players[8 + player] = v; });
    }

    ChrChooser party_chooser;
    int party_chooser_player = 0, party_chooser_from = 1; // whose, and the page to go back to

    // The board select's tiles: the logo each board starts with in its own game, from the ROMs (mpu_board_logo).
    // Three times the size and smooth, as they are shown large.
    std::map<int, std::pair<int, int>> logo_sizes;
    constexpr int kDuelLogo = 200; // (and on: MP3's six duel boards)
    std::string logo_name(int choice) { return "?/mpu_logo_" + std::to_string(choice); }
    void load_logos() {
        if (!logo_sizes.empty()) return;
        std::vector<int> all;
        for (const AnyBoard& b : all_boards()) all.push_back(b.choice);
        for (int k = 0; k < 6; k++) all.push_back(kDuelLogo + k);
        for (const int choice : all) {
            int w = 0, h = 0;
            const std::vector<char> one = mpu_board_logo(choice, w, h);
            if (one.empty()) continue;
            const std::vector<char> out = mpu_enlarged(one, w, h, 3);
            if (const char* to = std::getenv("MPU_LAB_FACES")) std::ofstream(std::string(to) + "logo" + std::to_string(choice) + "_" + std::to_string(w * 3) + ".rgba", std::ios::binary).write(out.data(), out.size()); // (tests)
            queue_image_from_bytes_rgba32(logo_name(choice), out, w * 3, h * 3);
            logo_sizes[choice] = { w, h };
        }
    }
    // A logo as large as fits in a place.
    void fit_logo(Image* p, int choice, float w, float h, float& got_w, float& got_h) {
        const auto it = logo_sizes.find(choice);
        const float lw = it == logo_sizes.end() ? 200.0f : float(it->second.first), lh = it == logo_sizes.end() ? 88.0f : float(it->second.second);
        const float k = std::min(w / lw, h / lh);
        got_w = lw * k; got_h = lh * k;
        p->set_width(got_w, Unit::Dp);
        p->set_height(got_h, Unit::Dp);
    }

    // The menu's music: the songs of the three games by the numbers patches/ultimate_title.c gives them (MP3's own,
    // 131 + MP2's, 229 + MP1's, 310 + MP1's second file's), by the games' own names: MP1's juke box, MP2's record list and
    // MP3's sound room (its numbers go as its soundtrack does). In four groups.
    const char* const kSongGroups[4] = { "Menu", "Boards", "Minigames", "Credits" };
    struct Song { int id; const char* name; int group; };
    struct SongList { const char* title; std::vector<Song> songs; };
    const std::vector<SongList>& song_lists() {
        static const std::vector<SongList> lists = {
            { "Mario Party", {
                { 316, "Opening", 0 }, { 311, "Mario Party Theme", 0 }, { 231, "Peaceful Mushroom Village", 0 },
                { 271, "Playing the Game", 0 }, { 232, "Traveling the Warp Pipe", 0 }, { 233, "Mushroom Bank Theme", 0 },
                { 235, "Mushroom Shop Theme", 0 }, { 234, "Option House Theme", 0 }, { 236, "Mini-Game House Theme", 0 },
                { 246, "Adventure Begins", 1 }, { 237, "Jungle Adventure", 1 }, { 238, "Birthday Cake", 1 },
                { 239, "Tropical Island", 1 }, { 240, "Battle Canyon", 1 }, { 241, "Engine Room", 1 },
                { 242, "Rainbow Castle", 1 }, { 243, "Magma Mountain", 1 }, { 244, "Eternal Star", 1 },
                { 272, "Where Have the Stars Gone", 1 }, { 277, "Where's the Star?", 1 }, { 276, "The Stolen Star", 1 },
                { 248, "Koopa Troopa Theme", 1 }, { 247, "Bowser's Theme", 1 }, { 265, "Hit or Miss Chance Game", 1 },
                { 312, "The Power of Stars", 1 }, { 245, "Outcome of Adventure", 1 },
                { 250, "Play a Mini-Game!", 2 }, { 255, "In the Mushroom Forest", 2 }, { 256, "Ducking and Dodging", 2 },
                { 257, "Full of Danger", 2 }, { 254, "The Wide, Wide Ocean", 2 }, { 258, "Coins of the World", 2 },
                { 259, "Taking Coins", 2 }, { 264, "Let's Go Lightly", 2 }, { 267, "Faster Than All", 2 },
                { 260, "The Room Underground", 2 }, { 261, "Slowly, Slowly", 2 }, { 266, "Can It Be Done?", 2 },
                { 262, "Dodging Danger", 2 }, { 268, "Saving Courage", 2 }, { 253, "Move to the Mambo!", 2 },
                { 263, "Let's Limbo!", 2 }, { 278, "Mini-Game Stadium Theme", 2 }, { 294, "Mini-Game Island Theme", 2 },
                { 313, "Ending", 3 }, { 315, "Everyone's a Super Star!", 3 }, } },
            { "Mario Party 2", {
                { 133, "Go Lucky", 0 }, { 132, "Story One", 0 }, { 195, "Story Two", 0 }, { 196, "Story Three", 0 },
                { 134, "Welcome to Mario Land", 0 }, { 136, "Rules Land", 0 }, { 135, "Laboratory", 0 }, { 138, "In the Pipe", 0 },
                { 145, "Adventure Begins", 1 }, { 140, "Pirate Land", 1 }, { 139, "Western Land", 1 }, { 141, "Space Land", 1 },
                { 143, "Mystery Land", 1 }, { 142, "Horror Land", 1 }, { 144, "Bowser Land", 1 }, { 148, "Star Spot", 1 },
                { 190, "The Star Appears", 1 }, { 191, "Bowser Appears", 1 }, { 149, "Bowser's Theme", 1 },
                { 193, "Bowser Parade", 1 }, { 166, "Chance Time", 1 }, { 168, "Duel!", 1 }, { 150, "A Ways to Go", 1 },
                { 146, "The Adventure Ends", 1 },
                { 189, "The Way to Play", 2 }, { 192, "I Can Do It!", 2 }, { 153, "Let the Game Begin", 2 },
                { 158, "Going for the Coins", 2 }, { 159, "Not Gonna Lose", 2 }, { 160, "Keepin' on the Path", 2 },
                { 161, "Couldn't Be Better", 2 }, { 162, "Know What I Mean?", 2 }, { 163, "That's All of It", 2 },
                { 164, "Let's Have Some Fun", 2 }, { 165, "The Blue Skies Yonder", 2 }, { 167, "Going Somewhere", 2 },
                { 169, "No Fright, No Fear", 2 }, { 170, "Don't Look Back", 2 }, { 171, "Got an Item", 2 },
                { 172, "This Way That", 2 }, { 173, "Walking Underwater", 2 }, { 174, "Spinning Polka", 2 },
                { 151, "How Many", 2 }, { 152, "Take the Coin", 2 }, { 181, "Mini-Game Land", 2 }, { 182, "Woody", 2 },
                { 183, "Mini-Game Park", 2 }, { 185, "Mini-Game Stadium", 2 }, { 187, "Coaster", 2 },
                { 204, "Coaster (Double Mix)", 2 }, { 205, "Coaster (Single Mix)", 2 }, { 206, "Coaster (Hip Hop Mix)", 2 },
                { 207, "Coaster (Duo Mix)", 2 }, { 208, "Coaster (Hermit Mix)", 2 }, { 209, "Coaster (Speed Mix)", 2 },
                { 210, "Coaster (Survival Mix)", 2 },
                { 147, "Ending", 3 }, { 137, "Credits", 3 }, } },
            { "Mario Party 3", {
                { 0x01, "Opening Demo", 0 }, { 0x02, "Title Screen", 0 }, { 0x39, "Prologue 1", 0 }, { 0x3A, "Prologue 2", 0 },
                { 0x3B, "Prologue 3", 0 }, { 0x03, "Select File", 0 }, { 0x04, "Castle Grounds", 0 },
                { 0x07, "Inside the Castle", 0 }, { 0x08, "Free-Play Room", 0 }, { 0x09, "Star Lift", 0 },
                { 0x0A, "Preparations", 0 }, { 0x0B, "Rules Map", 0 }, { 0x4C, "Battle Room", 0 }, { 0x4D, "Game Guy's Room", 0 },
                { 0x4A, "Sound Configuration", 0 },
                { 0x0D, "The Adventure Begins", 1 }, { 0x18, "Chilly Waters", 1 }, { 0x19, "Deep Bloober Sea", 1 },
                { 0x1A, "Spiny Desert", 1 }, { 0x1B, "Woody Woods", 1 }, { 0x1C, "Creepy Cavern", 1 },
                { 0x1D, "Waluigi's Island", 1 }, { 0x1E, "Good Luck!", 1 }, { 0x1F, "The Winner is... Me!", 1 },
                { 0x12, "Here's the Star", 1 }, { 0x24, "Bowser Event", 1 }, { 0x42, "Chance Time", 1 },
                { 0x3C, "Genie's Theme", 1 }, { 0x3D, "Jeanie's Theme", 1 }, { 0x13, "Still Going", 1 },
                { 0x0F, "The Adventure Ends", 1 }, { 0x21, "Foolish Bowser", 1 }, { 0x28, "Heeeere's Waluigi!", 1 },
                { 0x29, "Vs. Millennium Star!", 1 }, { 0x26, "Victory!", 1 }, { 0x2C, "Defeat...", 1 },
                { 0x10, "Begin Mini-Game", 2 }, { 0x2D, "Aim", 2 }, { 0x2E, "Don't Hurry", 2 }, { 0x2F, "Panic!", 2 },
                { 0x30, "Fighting Spirit", 2 }, { 0x31, "Got It?", 2 }, { 0x32, "Let's Get a Move On", 2 },
                { 0x33, "Looking Ahead", 2 }, { 0x34, "Big Trouble!", 2 }, { 0x35, "What to Do!?!", 2 },
                { 0x36, "Mustn't Panic", 2 }, { 0x37, "Nice and Easy", 2 }, { 0x38, "On Your Toes", 2 },
                { 0x44, "Item Mini-Game", 2 }, { 0x43, "Game Guy Mini-Game", 2 }, { 0x48, "Game Guy Dance", 2 },
                { 0x3F, "Bang Out a Drum", 2 }, { 0x41, "Stardust Battle", 2 }, { 0x14, "Mini-Game End 1", 2 },
                { 0x15, "Mini-Game End 2", 2 },
                { 0x2A, "The End", 3 }, { 0x06, "Staff Credits", 3 }, } },
        };
        return lists;
    }
    // What the menus were set to last, kept in the program's folder (ultimate_menu.txt, a line each): the menu's music,
    // Party's board (its choice), turns, options, players and costumes, Minigames' players and costumes.
    std::atomic<int> menu_song{ -1 }; // -1 not read yet
    namespace shuffle { // (ultimate_shuffle.inl)
        std::atomic<bool> on{ false };
        std::set<int> out; // the songs taken out, by their numbers
        std::atomic<bool> quiet{ false }; // the song that played was taken out: none, till one is chosen or the page is left
    }
    std::filesystem::path menu_song_file() { return recompui::file::get_app_folder_path() / "ultimate_menu.txt"; }
    bool menu_kept = false; // Minigames' players were in the file
    bool menu_keeps() {     // (tests set players of their own: those are not kept)
        static const bool on = std::getenv("MPU_LAB_PARTY") == nullptr && std::getenv("MPU_LAB_COSTUMES") == nullptr;
        return on;
    }
    Element* update_corner = nullptr;
    Button* update_button = nullptr;
    Label* update_line = nullptr;
    // A newer version is out: this one isn't played any more (everybody online has the same). The title has one page
    // alone then, with the update and the way out. Without the internet nothing is known of one, and the game starts.
    namespace online { bool in_room(); }
    bool update_must = false;
    Element* must_page = nullptr;
    Button* must_button = nullptr;
    Label *must_line = nullptr, *must_more = nullptr;
    void show_page(int which);
    void press_update() {
        switch (mpu_update::state()) {
            case mpu_update::Found: mpu_update::get(); break;
            case mpu_update::Ready: mpu_restart(false); break;
            default: mpu_update::check(); break;
        }
    }
    void follow_must(mpu_update::State s) {
        static std::string was = "-";
        if (s == mpu_update::Found) update_must = true;
        if (s == mpu_update::Latest && update_must) { // (it was taken back)
            update_must = false;
            edit_title([]() { show_page(0); });
        }
        if (!update_must || online::in_room()) return;
        if (page_now != 18) edit_title([]() { show_page(18); });
        const std::string now = std::to_string(int(s)) + mpu_update::text();
        if (now == was) return;
        was = now;
        const bool busy = s == mpu_update::Checking || s == mpu_update::Getting;
        must_button->set_text(s == mpu_update::Found ? "Update Now" : s == mpu_update::Ready ? "Restart Now" : busy ? "Please Wait..." : "Try Again");
        must_button->set_enabled(!busy);
        must_line->set_text(mpu_update::text());
        must_more->set_text(s == mpu_update::Failed ? "You can also download it yourself: " + mpu_update::page() : "Your saves and settings stay as they are.");
    }
    void follow_update() { // (each frame: what the updater says now)
        static std::string was = "-";
        if (update_line == nullptr) return;
        const mpu_update::State s = mpu_update::state();
        follow_must(s);
        if (page_now != 0 && page_now != 18) return;
        static const bool lab = std::getenv("MPU_LAB_UPDATE_PRESS") != nullptr; // tests: the button presses itself
        if (lab && s == mpu_update::Found) mpu_update::get();
        if (lab && s == mpu_update::Ready) { static bool once = false; if (!once) { once = true; mpu_restart(false); } }
        std::string now = std::to_string(int(s)) + mpu_update::text();
        if (now == was) return;
        was = now;
        const bool busy = s == mpu_update::Checking || s == mpu_update::Getting;
        update_button->set_display(mpu_update::can() && !busy ? Display::Flex : Display::None);
        update_button->set_text(s == mpu_update::Found ? "Update Now" : s == mpu_update::Ready ? "Restart Now" : "Check for Updates");
        update_button->apply_button_style(s == mpu_update::Found || s == mpu_update::Ready ? ButtonStyle::Warning : ButtonStyle::Tertiary);
        update_line->set_text(s == mpu_update::None ? "v" + build_string : s == mpu_update::Latest ? "v" + build_string + ": the latest version" : mpu_update::text());
    }
    std::atomic<int> debug_on{ 0 }; // the title's Debug Testing box is ticked
#include "ultimate_stats.inl"
    Element *debug_corner = nullptr, *debug_tick = nullptr;
    Button* debug_button = nullptr;
    void refresh_debug() {
        debug_button->set_display(debug_on.load() ? Display::Flex : Display::None);
        debug_tick->set_background_color(debug_on.load() ? Color{ 255, 206, 60, 255 } : Color{ 0, 0, 0, 90 });
    }
    int online_streamer();          // ultimate_room.inl's, kept here with the rest
    std::string online_name();
    void online_kept(int streamer, const std::string& name);
    std::string menu_text() {
        std::ostringstream o;
        o << "shuffle " << shuffle::on.load() << "\nshuffleout";
        for (int id : shuffle::out) o << ' ' << id;
        o << "\nmusic " << menu_song.load() << "\nboard " << all_boards()[party_board_index.load()].choice << "\nturns " << party_turns.load()
          << "\noptions " << party_wheel.load() << ' ' << party_duels.load() << ' ' << party_mushrooms.load() << ' ' << party_onep.load() << "\ngame";
        for (auto& v : game_opts) o << ' ' << v.load();
        o << "\nspeeds " << walk_fastest.load() << ' ' << map_speed.load();
        o << "\nextras " << party_bonus_off.load() << ' ' << party_guys.load() << ' ' << party_bowsers.load() << ' ' << party_bowser_kind.load()
          << ' ' << party_battles.load() << ' ' << party_new_mushrooms.load() << ' ' << party_new_minis.load() << ' ' << party_item_onep.load();
        o << "\neachgame " << party_guys2.load() << ' ' << party_new_mushrooms3.load() << ' ' << party_new_minis3.load(); // (after extras, which sets them too: a file from before)
        o << "\nmazes " << party_mazes.load();
        o << "\ncustomout"; // (what is taken out, by the list's numbers)
        for (int i = 0; i < custom_count; i++) if (custom_off[i]) o << ' ' << i;
        if (drivers_ed >= 0) o << "\ndriversed " << (custom_off[drivers_ed] ? 0 : 1); // (in: it starts out)
        o << "\nitempool " << party_pool.load() << "\nitemsout";
        for (int i = 0; i < item_count; i++) if (item_off[i]) o << ' ' << i;
        o << "\nmp1adds " << party_shops.load() << ' ' << party_items.load();
        o << "\nmp1chance " << party_chances.load() << "\nchancefrom " << party_chance_from.load() << "\nblackstar " << party_dark.load() << "\nboo " << party_boo.load() << "\nhidden " << party_hidden.load() << "\nsamespace " << party_same.load() << "\nchaos " << party_chaos.load() << "\nbanks " << party_banks.load();
        o << "\ndebug " << debug_on.load() << "\nnewcostumes " << new_costumes.load();
        o << "\nhandicap";
        for (auto& v : party_stars) o << ' ' << v.load();
        o << ' ' << party_stars_open.load();
        o << "\nparty";
        for (auto& v : party_players) o << ' ' << v.load();
        for (auto& v : party_costumes) o << ' ' << v.load();
        o << "\nminigames";
        for (auto& v : players) o << ' ' << v.load();
        for (auto& v : mg_costumes) o << ' ' << v.load();
        o << "\nminigamelevels";
        for (auto& v : mg_levels) o << ' ' << v.load();
        o << "\nskiprules " << skip_rules.load() << "\nshowfps " << stats_line::on.load();
        o << "\nonline " << online_streamer() << ' ' << online_name() << "\n" << tour::kept() << run::kept();
        return o.str();
    }
    std::string menu_saved;
    void menu_read() {
        static bool done = false;
        if (done) return;
        done = true;
        menu_song = mpu_rom_path(2).empty() ? 0x04 : 134; // MP2's Welcome to Mario Land (without its ROM MP3's Mode Select)
        { // (the start page's old options, Board Movement and Map Scrolling, are these now)
            std::ifstream old(recompui::file::get_app_folder_path() / "general.json");
            const std::string text((std::istreambuf_iterator<char>(old)), std::istreambuf_iterator<char>());
            walk_fastest = text.find("\"board_movement\": \"Fast\"") != std::string::npos;
            map_speed = text.find("\"map_scrolling\": \"Fast\"") != std::string::npos ? 2 : 0;
        }
        std::ifstream f(menu_song_file());
        std::string line;
        while (std::getline(f, line)) {
            std::istringstream in(line);
            std::string key;
            in >> key;
            if (key == "online") {
                int on = -1;
                std::string rest;
                in >> on;
                std::getline(in, rest);
                online_kept(on, rest);
                continue;
            }
            std::vector<int> v;
            for (int n; in >> n; ) v.push_back(n);
            auto in_range = [&](size_t i, int most) { return v[i] >= 0 && v[i] <= most; };
            if (key == "shuffle" && v.size() == 1) shuffle::on = v[0] != 0;
            if (key == "shuffleout") for (int id : v) if (id > 0 && id <= 316) shuffle::out.insert(id);
            if (key == "music" && v.size() == 1) menu_song = in_range(0, 316) ? v[0] : 0;
            if (!menu_keeps()) continue;
            if (key == "board" && v.size() == 1) {
                for (size_t i = 0; i < all_boards().size(); i++) if (all_boards()[i].choice == v[0]) party_board_index = int(i);
            }
            if (key == "turns" && v.size() == 1) for (int t : kTurns) if (t == v[0]) party_turns = t;
            if (key == "options" && v.size() == 4 && in_range(0, 4) && in_range(1, 4) && in_range(2, 4) && in_range(3, 7)) {
                party_wheel = v[0]; party_duels = v[1]; party_mushrooms = v[2]; party_onep = v[3] == 0 ? 6 : v[3];
            }
            if (key == "game" && v.size() == 5 && in_range(0, 1) && in_range(1, 1) && in_range(2, 2) && in_range(3, 2) && (v[4] == 0 || v[4] == 2)) {
                for (int i = 0; i < 5; i++) game_opts[i] = v[i];
            }
            if (key == "tour" || key == "tourout") tour::read(key, v);
            if (key == "speedrun") run::read(v);
            if (key == "runlevel" && v.size() == 1 && in_range(0, 2)) tour::level = v[0];
            if (key == "customout") for (int i : v) if (i >= 0 && i < custom_count) custom_off[i] = true;
            if (key == "driversed" && v.size() == 1 && drivers_ed >= 0) custom_off[drivers_ed] = v[0] == 0;
            if (key == "banks" && v.size() == 1 && in_range(0, 2)) party_banks = v[0];
            if (key == "samespace" && v.size() == 1 && in_range(0, 1)) party_same = v[0];
            if (key == "chaos" && v.size() == 1 && in_range(0, 2)) party_chaos = v[0];
            if (key == "hidden" && v.size() == 1 && in_range(0, 3)) party_hidden = v[0];
            if (key == "boo" && v.size() == 1 && in_range(0, 1)) party_boo = v[0];
            if (key == "blackstar" && v.size() == 1 && in_range(0, 1)) party_dark = v[0];
            if (key == "chancefrom" && v.size() == 1 && in_range(0, 3)) party_chance_from = v[0];
            if (key == "mp1chance" && v.size() == 1 && in_range(0, 2)) party_chances = v[0];
            if (key == "mp1adds" && v.size() == 2 && in_range(0, 1) && in_range(1, 2)) { party_shops = v[0]; party_items = v[1]; }
            if (key == "itempool" && v.size() == 1 && in_range(0, 3)) party_pool = v[0];
            if (key == "itemsout") for (int i : v) if (i >= 0 && i < item_count) item_off[i] = true;
            if (key == "eachgame" && v.size() == 3 && in_range(0, 2) && in_range(1, 2) && in_range(2, 2)) { party_guys2 = v[0]; party_new_mushrooms3 = v[1]; party_new_minis3 = v[2]; }
            if (key == "mazes" && v.size() == 1) party_mazes = v[0] != 0;
            if (key == "showfps" && v.size() == 1) stats_line::on = v[0] != 0;
            if (key == "newcostumes" && v.size() == 1) new_costumes = v[0] != 0;
            if (key == "skiprules" && v.size() == 1 && !std::getenv("MPU_LAB_SKIP")) skip_rules = v[0] != 0;
            if (key == "debug" && v.size() == 1) debug_on = v[0] != 0;
            if (key == "minigamelevels" && v.size() == 4) for (int i = 0; i < 4; i++) if (in_range(i, 2)) mg_levels[i] = v[i];
            if (key == "extras" && v.size() == 8 && in_range(7, 1)) { party_item_onep = v[7]; v.resize(7); }
            if (key == "extras" && v.size() == 7 && in_range(4, 2) && in_range(5, 2) && in_range(6, 2)) {
                party_battles = v[4]; party_new_mushrooms = party_new_mushrooms3 = v[5]; party_new_minis = party_new_minis3 = v[6];
                v.resize(4);
            }
            if (key == "extras" && v.size() == 4 && in_range(0, 1) && in_range(1, 2) && in_range(2, 2) && in_range(3, 2)) { party_bonus_off = v[0]; party_guys = party_guys2 = v[1]; party_bowsers = v[2]; party_bowser_kind = v[3]; }
            if (key == "speeds" && v.size() == 2 && in_range(0, 1) && in_range(1, 2)) { walk_fastest = v[0]; map_speed = v[1]; }
            if (key == "handicap" && (v.size() == 4 || v.size() == 5) && in_range(0, 9) && in_range(1, 9) && in_range(2, 9) && in_range(3, 9)) {
                for (int i = 0; i < 4; i++) party_stars[i] = v[i];
                party_stars_open = v.size() == 5 ? v[4] != 0 : v[0] + v[1] + v[2] + v[3] > 0;
            }
            if ((key == "party" && v.size() == 16) || (key == "minigames" && v.size() == 12)) {
                const bool party = key == "party";
                bool ok = true;
                for (size_t i = 0; i < v.size(); i++) ok = ok && in_range(i, i < 4 ? 7 : i < 8 ? 1 : party && i < 12 ? 2 : 5);
                for (int i = 0; party && i < 4; i++) for (int j = 0; j < i; j++) ok = ok && (v[i] != v[j] || v[12 + i] != v[12 + j]); // (the same character, in another outfit)
                if (!ok) continue;
                for (size_t i = 0; i < v.size(); i++) {
                    if (party) (i < 12 ? party_players[i] : party_costumes[i - 12]) = v[i];
                    else (i < 8 ? players[i] : mg_costumes[i - 8]) = v[i];
                }
                if (!party) menu_kept = true;
            }
        }
        if (party_players[4].load() && party_players[5].load() && party_players[6].load() && party_players[7].load()) party_players[4] = 0;
        menu_saved = menu_text();
    }
    // Now and then (mpu_reset_take): what has changed is written down.
    void menu_keep() {
        if (!menu_keeps() || menu_saved.empty()) return;
        const std::string now = menu_text();
        if (now == menu_saved) return;
        menu_saved = now;
        std::ofstream(menu_song_file()) << now;
    }
    namespace shuffle { void begin(); }
    int song_now() {
        menu_read();
        static std::once_flag once;
        std::call_once(once, []() { shuffle::begin(); });
        return menu_song.load();
    }
    void set_song(int id) {
        menu_read();
        menu_song = id;
        menu_keep();
        fprintf(stderr, "[ultimate-ui] menu music: %d\n", id);
    }
#include "ultimate_shuffle.inl"
    std::string song_name(int id) {
        for (const SongList& l : song_lists()) for (const Song& s : l.songs) if (s.id == id) return s.name;
        return "Off";
    }

    // The board select (page 4) and the music's page (5): a page a game, its name on a tab.
    Element* boards_page = nullptr;
    constexpr int kBoardTabs = 5; // the three games, Mario Party 4 (its logo alone, "De-make in progress") and MP3's duel boards
    constexpr int kDuelTab = 4;
    Element* boards_of[kBoardTabs] = {};
    Button* boards_tab[kBoardTabs] = {};
    Button* mp4_logo = nullptr;
    Label* mp4_says = nullptr;
    Label* boards_name = nullptr;
    struct BoardTile { Button* button; Image* picture; int index; int game; int logo; }; // (index: of all_boards(), or which duel board)
    std::vector<BoardTile> board_tiles;
    int boards_game = 0, boards_from = 0; // the game shown (0 MP1 .. 2 MP3), and the page to go back to
    Button* party_board_button = nullptr;
    Image* party_board_picture = nullptr;
    Element* music_page = nullptr;
    const char* const kOptionTabs[5] = { "Game ROMs", "Menu Music", "Controls", "Graphics", "Sound" };
    Element* option_tabs = nullptr;
    Button* option_tab[5] = {};
    void title_options(int which);
    ScrollContainer* music_of[3] = {};
    Button* music_tab[3] = {};
    Label* music_label = nullptr;
    struct SongButton { Button* button; int id; };
    std::vector<SongButton> song_buttons;
    int music_game = 2;
    Button *shuffle_button = nullptr, *shuffle_all = nullptr, *shuffle_none = nullptr;

    void show_page(int which);
    void refresh_party();
    int game_of(int choice); // (below)
    int game_picked() { return game_of(all_boards()[party_board_index.load()].choice); }
    int game_of(int choice) { return choice >= 100 ? 2 : choice >= 7 ? 0 : 1; }

    // A tile's place, by the window's shape (its height is 1080 dp): as many across as the game's rows have.
    float window_dp() {
        int w = 0, h = 0;
        recompui::get_window_size(w, h);
        return w > 0 && h > 0 ? 1080.0f * w / h : 1920.0f;
    }
    constexpr float kTileGap = 28.0f;
    float tiles_for = 0; // the window's width the tiles are sized for
    void tile_room(int game, float& w, float& h) {
        const int across = game == 0 ? 4 : 3;
        w = std::clamp((window_dp() - 96.0f - kTileGap * (across - 1)) / across, 160.0f, 600.0f);
        h = 330.0f;
    }
    void tile_size(const BoardTile& t, bool big) {
        float w, h, lw, lh;
        tile_room(t.game, w, h);
        h = std::min(h, w * 0.56f);
        t.button->set_width(w, Unit::Dp);
        t.button->set_min_width(w, Unit::Dp);
        t.button->set_height(h, Unit::Dp);
        t.button->set_min_height(h, Unit::Dp);
        t.button->set_max_height(h, Unit::Dp);
        const float k = big ? 1.04f : 0.86f;
        fit_logo(t.picture, t.logo, w * k, h * k, lw, lh);
        t.picture->set_left((w - lw) / 2, Unit::Dp);
        t.picture->set_top((h - lh) / 2, Unit::Dp);
        t.picture->set_opacity(1.0f); // (the one in focus is larger)
    }
    size_t tile_looked_at = 0;
    void look_at_tile(size_t n, bool on) {
        if (n >= board_tiles.size()) return;
        edit_title([n, on]() {
            const BoardTile& t = board_tiles[n];
            tile_size(t, on);
            if (!on) return;
            for (const BoardTile& o : board_tiles) if (o.button != t.button) tile_size(o, false);
            tile_looked_at = n;
        });
    }
    // Every game's page as tall as the tallest one's two rows, so that the title, the tabs and Back never move.
    void boards_height() {
        float w = 0, h = 0;
        tile_room(1, w, h);
        for (Element* all : boards_of) {
            all->set_height(std::min(h, w * 0.56f) * 2 + kTileGap + 40, Unit::Dp);
            all->set_justify_content(JustifyContent::Center);
        }
    }
    void show_boards_of(int game) {
        boards_height();
        boards_game = game;
        boards_tab[kDuelTab]->set_display(boards_from == 2 || boards_from == 8 ? Display::None : Display::Flex); // (a room has them as a mode of its own)
        for (int g = 0; g < kBoardTabs; g++) {
            boards_of[g]->set_display(g == game ? Display::Flex : Display::None);
            boards_tab[g]->apply_button_style(g == game ? ButtonStyle::Primary : ButtonStyle::Secondary);
        }
        if (game == 3) {
            boards_name->set_display(Display::None);
            title_ctx.set_autofocus_element(boards_tab[3]);
            return;
        }
        size_t first = board_tiles.size();
        for (size_t i = 0; i < board_tiles.size(); i++) {
            tile_size(board_tiles[i], false);
            if (board_tiles[i].game != game) continue;
            if (first == board_tiles.size() || board_tiles[i].index == (game == kDuelTab ? duel_map.load() : party_board_index.load())) first = i;
        }
        boards_name->set_display(first == board_tiles.size() ? Display::Block : Display::None);
        if (first == board_tiles.size()) return;
        title_ctx.set_autofocus_element(board_tiles[first].button);
        board_tiles[first].button->focus();
        look_at_tile(first, true);
    }
    // The window has another shape: the tiles' sizes anew.
    void resize_tiles() {
        if (board_tiles.empty() || std::abs(window_dp() - tiles_for) < 1.0f) return;
        tiles_for = window_dp();
        boards_height();
        for (size_t i = 0; i < board_tiles.size(); i++) tile_size(board_tiles[i], i == tile_looked_at && board_tiles[i].game == boards_game);
    }
    void tiles_follow_window() {
        if (title_ctx != ContextId::null() && is_context_shown(title_ctx)) edit_title([]() { resize_tiles(); });
    }
    void open_boards(int from) {
        edit_title([from]() {
            boards_from = from;
            show_page(4);
            show_boards_of(from < 2 && party_mode.load() == 3 ? kDuelTab : game_of(all_boards()[party_board_index.load()].choice));
        });
    }
    void show_music_of(int game) {
        music_game = game;
        const int now = shuffle::quiet ? 0 : song_now();
        for (int g = 0; g < 3; g++) {
            music_of[g]->set_display(g == game ? Display::Block : Display::None);
            music_tab[g]->apply_button_style(g == game ? ButtonStyle::Primary : ButtonStyle::Secondary);
        }
        // (shuffled: a press takes a song out, grey then, or puts it back)
        const bool mixed = shuffle::on;
        for (const SongButton& s : song_buttons) {
            const bool off = mixed && shuffle::out.contains(s.id);
            s.button->set_class("mpu-song-off", off);
            s.button->set_class("mpu-song-on", s.id == now && !off);
        }
        music_label->set_text(words((mixed ? "Songs in the shuffle: " + std::to_string(shuffle::count()) + ". " : std::string()) + "Playing: " + song_name(now)));
        shuffle_button->set_text(mixed ? "Shuffle: On" : "Shuffle: Off");
        shuffle_button->apply_button_style(mixed ? ButtonStyle::Success : ButtonStyle::Secondary);
        for (Button* b : { shuffle_all, shuffle_none }) b->set_enabled(mixed);
    }
    void choose_song(int id) {
        if (shuffle::on && id > 0) {
            if (shuffle::out.erase(id)) { // put back: it is heard at once
                std::erase(shuffle::bag, id);
                shuffle::quiet = false;
                set_song(id);
            } else { // taken out: no other song starts for it
                shuffle::out.insert(id);
                if (id == song_now()) shuffle::quiet = true;
                menu_keep();
            }
        } else {
            if (id == 0) shuffle::on = false;
            shuffle::quiet = false;
            set_song(id);
        }
        edit_title([]() { show_music_of(music_game); });
    }
    Element* flex(Element* parent, FlexDirection way, float gap, NavigationType nav) {
        Element* e = title_ctx.create_element<Element>(parent);
        e->set_display(Display::Flex);
        e->set_flex_direction(way);
        e->set_gap(gap, Unit::Dp);
        e->set_as_navigation_container(nav);
        return e;
    }
    void build_boards_page() {
        heading(title_ctx, boards_page, "CHOOSE A BOARD");
        static const char* const names[kBoardTabs] = { "Mario Party 1", "Mario Party 2", "Mario Party 3", "Mario Party 4", "MP3 Duel Maps" };
        Element* tabs = flex(boards_page, FlexDirection::Row, 12, NavigationType::Horizontal);
        for (int g : { 0, 1, 2, kDuelTab, 3 }) {
            boards_tab[g] = title_ctx.create_element<Button>(tabs, words(names[g]), ButtonStyle::Secondary, ButtonSize::Medium);
            boards_tab[g]->set_min_width(210, Unit::Dp);
            boards_tab[g]->add_pressed_callback([g]() { edit_title([g]() { show_boards_of(g); boards_tab[g]->focus(); }); });
        }
        boards_name = title_ctx.create_element<Label>(boards_page, "Its ROM is missing", LabelStyle::Normal);
        boards_name->set_display(Display::None);
        load_logos();
        for (int g : { 0, 1, 2, kDuelTab }) {
            Element* all = boards_of[g] = flex(boards_page, FlexDirection::Column, 0, NavigationType::GridCol);
            all->set_padding_top(20, Unit::Dp);
            all->set_padding_bottom(20, Unit::Dp);
            std::vector<int> mine;
            if (g == kDuelTab) mine = { 0, 1, 2, 3, 4, 5 };
            else for (int i = 0; i < int(all_boards().size()); i++) if (game_of(all_boards()[i].choice) == g) mine.push_back(i);
            const int across = (int(mine.size()) + 1) / 2;
            for (int r = 0; r < 2; r++) {
                Element* row = flex(all, FlexDirection::Row, kTileGap, NavigationType::GridRow);
                if (r == 1) row->set_margin_top(kTileGap, Unit::Dp);
                for (int k = r * across; k < (r + 1) * across && k < int(mine.size()); k++) {
                    Button* b = title_ctx.create_element<Button>(row, "", ButtonStyle::Basic);
                    b->set_padding(0, Unit::Dp);
                    b->set_border_width(0, Unit::Dp);
                    b->hide_focus_ring();
                    const int logo = g == kDuelTab ? kDuelLogo + mine[k] : all_boards()[mine[k]].choice;
                    Image* p = title_ctx.create_element<Image>(b, logo_name(logo));
                    p->set_position(Position::Absolute);
                    const size_t n = board_tiles.size();
                    board_tiles.push_back({ b, p, mine[k], g, logo });
                    tile_size(board_tiles.back(), false);
                    b->set_looked_at_callback([n](bool on) { look_at_tile(n, on); });
                    b->add_pressed_callback([n]() {
                        const bool duel = board_tiles[n].game == kDuelTab;
                        (duel ? duel_map : party_board_index) = board_tiles[n].index;
                        if (boards_from < 2) party_mode = duel ? 3 : 0;
                        edit_title([]() { refresh_party(); show_page(boards_from == 2 || boards_from == 8 ? boards_from : 1); });
                    });
                }
            }
        }
        {
            Element* all = boards_of[3] = flex(boards_page, FlexDirection::Column, 24, NavigationType::GridCol);
            all->set_justify_content(JustifyContent::Center);
            all->set_align_items(AlignItems::Center);
            all->set_display(Display::None);
            mp4_logo = title_ctx.create_element<Button>(all, "", ButtonStyle::Basic);
            mp4_logo->set_padding(0, Unit::Dp);
            mp4_logo->set_border_width(0, Unit::Dp);
            mp4_logo->hide_focus_ring();
            constexpr float w = 1000, h = w * 228 / 923;
            mp4_logo->set_width(w, Unit::Dp);
            mp4_logo->set_height(h, Unit::Dp);
            mp4_logo->set_min_height(h, Unit::Dp);
            mp4_logo->set_max_height(h, Unit::Dp);
            Image* p = title_ctx.create_element<Image>(mp4_logo, "?/mpu_mp4");
            p->set_width(w, Unit::Dp);
            p->set_height(h, Unit::Dp);
            mp4_says = title_ctx.create_element<Label>(all, "De-make in progress", LabelStyle::Large);
            mp4_says->set_opacity(0); // (its place kept)
            mp4_logo->set_looked_at_callback([](bool on) { edit_title([on]() { mp4_says->set_opacity(on ? 1.0f : 0.0f); }); });
        }
        Button* back = title_ctx.create_element<Button>(boards_page, "Back", ButtonStyle::Tertiary, ButtonSize::Medium);
        back->add_pressed_callback([]() { edit_title([]() { show_page(boards_from); }); });
    }
    // One of Options' pages here: what is in it, as tall as the settings' pages, so that Back is where it is there.
    Element* option_box(Element* p, float gap) {
        p->set_height(100, Unit::Percent);
        p->set_padding_top(122, Unit::Dp); // (under the tabs)
        p->set_justify_content(JustifyContent::FlexStart);
        p->set_gap(16, Unit::Dp);
        Element* in = flex(p, FlexDirection::Column, gap, NavigationType::Vertical);
        in->set_align_items(AlignItems::Center);
        in->set_justify_content(JustifyContent::Center);
        in->set_width(100, Unit::Percent);
        in->set_height(790, Unit::Dp);
        in->set_flex_shrink(0);
        return in;
    }
    void build_music_page() {
        Element* in = option_box(music_page, 12);
        music_label = title_ctx.create_element<Label>(in, "", LabelStyle::Small);
        music_label->set_flex_shrink(0);
        Element* tabs = flex(in, FlexDirection::Row, 12, NavigationType::Horizontal);
        tabs->set_flex_shrink(0);
        for (int g = 0; g < 3; g++) {
            music_tab[g] = title_ctx.create_element<Button>(tabs, words(song_lists()[g].title), ButtonStyle::Secondary, ButtonSize::Medium);
            music_tab[g]->set_min_width(210, Unit::Dp);
            music_tab[g]->add_pressed_callback([g]() { edit_title([g]() { show_music_of(g); }); });
        }
        for (int g = 0; g < 3; g++) {
            music_of[g] = title_ctx.create_element<ScrollContainer>(in, ScrollDirection::Vertical);
            music_of[g]->set_width(1260, Unit::Dp);
            music_of[g]->set_flex(1.0f, 1.0f, 0.0f); // (all the height the page has left)
            Element* list = flex(music_of[g], FlexDirection::Column, 2, NavigationType::GridCol);
            for (int group = 0; group < 4; group++) {
                Label* head = title_ctx.create_element<Label>(list, words(kSongGroups[group]), LabelStyle::Normal);
                head->set_class("mpu-songs");
                Element* row = nullptr;
                int across = 0;
                for (const Song& song : song_lists()[g].songs) {
                    if (song.group != group) continue;
                    if (across++ % 3 == 0) {
                        row = flex(list, FlexDirection::Row, 0, NavigationType::GridRow);
                        row->set_width(1230, Unit::Dp);
                        row->set_justify_content(JustifyContent::FlexStart);
                    }
                    Button* b = title_ctx.create_element<Button>(row, words(song.name), ButtonStyle::Basic, ButtonSize::Small); // (words alone)
                    b->set_class("mpu-song");
                    b->hide_focus_ring();
                    b->set_width(410, Unit::Dp);
                    b->set_justify_content(JustifyContent::FlexStart);
                    b->set_label_size(26);
                    const int id = song.id;
                    b->add_pressed_callback([id]() { choose_song(id); });
                    song_buttons.push_back({ b, id });
                }
            }
        }
        Element* last = flex(music_page, FlexDirection::Row, 12, NavigationType::Horizontal);
        last->set_flex_shrink(0);
        shuffle_button = title_ctx.create_element<Button>(last, "Shuffle: Off", ButtonStyle::Secondary);
        shuffle_button->set_min_width(260, Unit::Dp);
        shuffle_button->add_pressed_callback([]() {
            shuffle::on = !shuffle::on;
            if (!shuffle::on) shuffle::quiet = false;
            if (shuffle::on && song_now() <= 0 && shuffle::count() > 0) set_song(shuffle::next(0)); // (there was no music)
            menu_keep();
            edit_title([]() { show_music_of(music_game); });
        });
        shuffle_all = title_ctx.create_element<Button>(last, "Select All", ButtonStyle::Secondary);
        shuffle_all->add_pressed_callback([]() { shuffle::out.clear(); menu_keep(); edit_title([]() { show_music_of(music_game); }); });
        shuffle_none = title_ctx.create_element<Button>(last, "Deselect All", ButtonStyle::Secondary);
        shuffle_none->add_pressed_callback([]() {
            for (const SongList& l : song_lists()) for (const Song& s : l.songs) shuffle::out.insert(s.id);
            if (song_now() > 0) shuffle::quiet = true;
            menu_keep();
            edit_title([]() { show_music_of(music_game); });
        });
        Button* off = title_ctx.create_element<Button>(last, "No music", ButtonStyle::Secondary);
        off->add_pressed_callback([]() { choose_song(0); });
        Button* back = title_ctx.create_element<Button>(last, "Back", ButtonStyle::Tertiary);
        back->add_pressed_callback([]() { edit_title([]() { show_page(0); }); });
    }

    // --- saved parties: a file each, the newest five kept (the game's part: patches/ultimate_save.h) ---
    struct SavedParty { std::filesystem::path file; std::vector<uint8_t> data; std::filesystem::file_time_type when; };
    constexpr size_t kSaveHead = 16; // "MPUS", its version, then the four costumes and who played each (mpu_online_who; 0: not known)
    std::string save_now;            // the file of the party being played
    std::vector<SavedParty> saved;   // what the Load Game page lists
    std::atomic<int> save_pick{ 0 };
    Element* load_first = nullptr;
    std::filesystem::path saves_folder() {
        const char* e = std::getenv("MPU_LAB_SAVES"); // tests keep theirs elsewhere
        return e ? std::filesystem::path(e) : recompui::file::get_app_folder_path() / "ultimate_saves";
    }
    std::vector<SavedParty> saves_found() {
        std::vector<SavedParty> all;
        std::error_code ec;
        for (auto it = std::filesystem::directory_iterator(saves_folder(), ec); !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
            if (it->path().extension() != ".party") continue;
            std::ifstream f(it->path(), std::ios::binary);
            std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            if (d.size() < kSaveHead + 32 + 0x68 + 4 * 0x38 || memcmp(d.data(), "MPUS\1\0\0\0", 8) != 0) continue;
            if (int8_t(d[kSaveHead + 32 + 2]) > 0 && int8_t(d[kSaveHead + 32 + 3]) > int8_t(d[kSaveHead + 32 + 2])) continue; // (saved after its last turn, by v1.0.4 and before)
            constexpr size_t kSaveNow = kSaveHead + 788, kNoCustom = kSaveNow - 24; // (ultimate_save.h; a party saved before there was a Custom list)
            if (d.size() == kNoCustom) d.resize(kSaveNow);
            std::error_code e2;
            all.push_back({ it->path(), std::move(d), std::filesystem::last_write_time(it->path(), e2) });
        }
        std::sort(all.begin(), all.end(), [](const SavedParty& a, const SavedParty& b) { return a.when > b.when; });
        return all;
    }
    bool save_write(const std::vector<uint8_t>& block) {
        std::error_code ec;
        const std::filesystem::path folder = saves_folder();
        std::filesystem::create_directories(folder, ec);
        if (save_now.empty()) save_now = std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count()) + ".party";
        const std::filesystem::path file = folder / save_now;
        std::filesystem::path part = file;
        part += ".new"; // (written whole before it takes the old one's place)
        {
            std::ofstream f(part, std::ios::binary);
            uint8_t head[kSaveHead] = { 'M', 'P', 'U', 'S', 1 };
            for (int p = 0; p < 4; p++) {
                const int chr = block[32 + 0x68 + p * 0x38 + 3] & 7;
                head[8 + p] = uint8_t(mpu_costume_of(block[32 + 0x68 + p * 0x38 + 2] & 3, chr));
                head[12 + p] = uint8_t(mpu_online_who(block[32 + 0x68 + p * 0x38 + 2] & 3));
            }
            f.write((const char*)head, sizeof(head));
            f.write((const char*)block.data(), block.size());
            if (!f.good()) return false;
        }
        std::filesystem::rename(part, file, ec);
        if (ec) return false;
        const std::vector<SavedParty> all = saves_found();
        for (size_t i = 5; i < all.size(); i++) std::filesystem::remove(all[i].file, ec);
        return true;
    }
    const uint8_t* save_block(const SavedParty& s) { return s.data.data() + kSaveHead; }
    int save_board(const SavedParty& s) { const uint8_t* b = save_block(s) + 4; return b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3]; }
    void answer_title(int a);
    Element* page(Element* parent);
    namespace online { bool in_room(); void pick_save(int i); }
    void build_load_list() {
        load_list->clear_children();
        load_first = load_back;
        saved = saves_found();
        if (saved.empty()) title_ctx.create_element<Label>(load_list, "No saved parties yet. A party is saved at the start of every turn from turn 2.", LabelStyle::Small);
        for (int i = 0; i < int(saved.size()) && i < 5; i++) {
            const uint8_t* system = save_block(saved[i]) + 32;
            std::string name = "Party";
            for (const auto& b : all_boards()) if (b.choice == save_board(saved[i])) name = b.name;
            Element* row = title_ctx.create_element<Element>(load_list);
            row->set_display(Display::Flex);
            row->set_flex_direction(FlexDirection::Row);
            row->set_align_items(AlignItems::Center);
            row->set_gap(10, Unit::Dp);
            row->set_as_navigation_container(NavigationType::Horizontal);
            for (int p = 0; p < 4; p++) {
                Image* face = title_ctx.create_element<Image>(row, face_name(system[0x68 + p * 0x38 + 3]));
                face->set_width(56, Unit::Dp);
                face->set_height(56, Unit::Dp);
            }
            Button* b = title_ctx.create_element<Button>(row, words(name + "   Turn " + std::to_string(system[3]) + " of " + std::to_string(system[2])), ButtonStyle::Secondary);
            b->set_width(860, Unit::Dp);
            b->add_pressed_callback([i]() {
                if (online::in_room()) { online::pick_save(i); return; }
                save_pick = i;
                answer_title(5000);
            });
            if (i == 0) load_first = b;
        }
    }
    // A slider of a few named steps, all to be seen: lit up to the one it stands on.
    struct Steps { std::vector<Button*> step; };
    Steps speed_sliders[3];
    void slide(Steps& s, int at) {
        for (int k = 0; k < int(s.step.size()); k++) {
            s.step[k]->apply_button_style(k == at ? ButtonStyle::Primary : k < at ? ButtonStyle::Warning : ButtonStyle::Tertiary);
            s.step[k]->set_opacity(k <= at ? 1.0f : 0.55f);
        }
    }
    // A guest in a room looks at the host's Board Changes and Game Options, and changes nothing: the values come from the
    // party's words the host sends (mushrooms_word, extras_word, custom_words), not from this computer's own.
    bool looking = false;
    std::vector<int32_t> looked; // those words
    void options_left(); // ultimate_room.inl's: back to the room
    void refresh_game_options();
    void build_steps(Element* parent, Steps& s, const char* name, std::initializer_list<const char*> steps, void (*chosen)(int)) {
        Element* row = flex(parent, FlexDirection::Row, 18, NavigationType::GridRow);
        row->set_align_items(AlignItems::Center);
        Label* l = title_ctx.create_element<Label>(row, name, LabelStyle::Normal);
        l->set_width(330, Unit::Dp);
        l->set_text_align(TextAlign::Right);
        Element* track = flex(row, FlexDirection::Row, 6, NavigationType::GridRow);
        track->set_width(710, Unit::Dp);
        track->set_padding(8, Unit::Dp);
        track->set_class("mpu-panel");
        int k = 0;
        for (const char* text : steps) {
            Button* b = title_ctx.create_element<Button>(track, text, ButtonStyle::Tertiary, ButtonSize::Medium);
            b->set_flex(1.0f, 1.0f, 0.0f);
            b->add_pressed_callback([chosen, k]() { chosen(k); edit_title([]() { refresh_game_options(); }); });
            s.step.push_back(b);
            k++;
        }
    }
    void refresh_game_options() {
        const auto opt = [](int i) { return looking ? int(looked[23 + i]) : game_opts[i].load(); }; // (a guest sees the host's)
        const int speeds = looking ? int(looked[kOnlineWords - 1]) : walk_fastest.load() | map_speed.load() << 1;
        game_opt_buttons[0]->set_text(words(std::string("Minigame Screen: ") + (opt(0) ? "Hide" : "Show")));
        game_opt_buttons[1]->set_text(words(std::string("Show COM Minigames: ") + (opt(1) ? "Off" : "On")));
        slide(speed_sliders[0], (speeds & 1) && opt(2) == 0 ? 3 : 2 - std::clamp(opt(2), 0, 2));
        slide(speed_sliders[1], speeds >> 1 & 3);
        slide(speed_sliders[2], 2 - std::clamp(opt(3), 0, 2));
        game_opt_buttons[4]->set_text(words(std::string("Save Every Turn: ") + (opt(4) ? "Off" : "Every")));
        for (const Steps& s : speed_sliders) for (Button* b : s.step) b->set_enabled(!looking);
        for (int i : { 0, 1, 4 }) game_opt_buttons[i]->set_enabled(!looking);
    }
#include "ultimate_launcher.inl"
    void build_options_and_load(Element* root) {
        launcher::build_roms(root);
        auto column = [&](const char* title, const char* text) {
            Element* pg = page(root);
            pg->set_display(Display::None);
            pg->set_gap(14, Unit::Dp);
            heading(title_ctx, pg, title);
            title_ctx.create_element<Label>(pg, text, LabelStyle::Small);
            return pg;
        };
        options_page = column("GAME OPTIONS", "What every new party starts with. Online, everyone plays with the host's.");
        build_steps(options_page, speed_sliders[0], "Movement Speed", { "Slow", "Normal", "Fast", "Fastest" }, [](int k) {
            walk_fastest = k == 3;
            game_opts[2] = k == 3 ? 0 : 2 - k;
        });
        build_steps(options_page, speed_sliders[1], "Map Speed", { "Normal", "Fast", "Fastest" }, [](int k) { map_speed = k; });
        build_steps(options_page, speed_sliders[2], "COM Message Speed", { "Slow", "Normal", "Fast" }, [](int k) { game_opts[3] = 2 - k; });
        for (int i : { 0, 1, 4 }) {
            Button* b = game_opt_buttons[i] = title_ctx.create_element<Button>(options_page, "", ButtonStyle::Secondary);
            b->set_width(620, Unit::Dp);
            b->add_pressed_callback([i]() {
                const int v = game_opts[i].load();
                game_opts[i] = i < 2 ? v ^ 1 : v ? 0 : 2;
                edit_title([]() { refresh_game_options(); });
            });
        }
        refresh_game_options();
        Button* oback = title_ctx.create_element<Button>(options_page, "Back", ButtonStyle::Tertiary);
        oback->add_pressed_callback([]() { edit_title([]() { if (online::in_room()) options_left(); else show_page(0); }); });
        load_page = column("LOAD GAME", "The five newest parties, each from the start of its last saved turn.");
        load_list = title_ctx.create_element<Element>(load_page);
        load_list->set_display(Display::Flex);
        load_list->set_flex_direction(FlexDirection::Column);
        load_list->set_align_items(AlignItems::Center);
        load_list->set_gap(12, Unit::Dp);
        load_back = title_ctx.create_element<Button>(load_page, "Back", ButtonStyle::Tertiary);
        load_back->add_pressed_callback([]() { edit_title([]() { show_page(online::in_room() ? 8 : 0); }); });
        load_first = load_back;
    }

    std::string words_of(const std::string& s) { return words(s); }
    int looked_items() { return looked[17] >> 7 & 0xFFFFF; }
    bool custom_out(int i) { return looking ? !(uint32_t(looked[41 + i / 32]) >> (i % 32) & 1) : custom_off[i].load(); }
    bool item_out(int bit) { return looking ? (looked_items() >> bit & 1) != 0 : item_off[bit].load(); }
    int change_value(const std::atomic<int>* p) {
        if (!looking) return p->load();
        const int m = looked[17];
        const uint32_t e = uint32_t(looked[kExtrasWord]);
        const std::pair<const std::atomic<int>*, int> all[] = {
            { &party_duels, looked[15] == 1 ? 0 : looked[15] }, { &party_wheel, looked[16] & 0xFF }, { &party_hidden, looked[16] >> 8 & 3 }, { &party_banks, looked[16] >> 10 & 3 }, { &party_same, looked[16] >> 12 & 1 }, { &party_chaos, looked[16] >> 13 & 3 }, { &party_onep, looked[18] },
            { &party_mushrooms, m >> 30 & 1 ? 4 : int(m & 3) }, { &party_chance_from, m >> 2 & 3 }, { &party_shops, m & 16 ? 0 : 1 }, { &party_items, m >> 5 & 3 },
            { &party_boo, m >> 31 & 1 }, { &party_dark, m >> 27 & 1 }, { &party_chances, m >> 28 & 3 }, { &party_guys, (e >> 1 & 3) == 3 ? 0 : int(e >> 1 & 3) },
            { &party_guys2, (e >> 1 & 3) == 3 ? 0 : int(e >> 1 & 3) }, { &party_new_mushrooms3, int(e >> 23 & 3) }, { &party_new_minis3, int(e >> 25 & 3) },
            { &party_bowsers, int(e >> 3 & 3) }, { &party_bowser_kind, int(e >> 5 & 3) }, { &party_new_mushrooms, int(e >> 23 & 3) },
            { &party_new_minis, int(e >> 25 & 3) }, { &party_battles, e >> 27 & 1 ? 1 : e >> 29 & 1 ? 0 : 2 },
            { &party_item_onep, int(e >> 28 & 1) }, { &party_mazes, int(e >> 31) },
        };
        for (const auto& a : all) if (a.first == p) return a.second;
        if (p == &party_pool) { // (the word only says which items are out)
            int two = 0, three = 0;
            for (const PoolItem& i : kPoolItems) { if (!i.two) two |= 1 << i.bit; if (!i.three) three |= 1 << i.bit; }
            const int out = looked_items();
            return out == 0 ? 0 : out == two ? 1 : out == three ? 2 : 3;
        }
        return p->load();
    }
#include "ultimate_custom.inl"
#include "ultimate_itempool.inl"
    // The Party page's Board Changes: what Ultimate changes on the boards, a line each: its name, and a button with what
    // it is now, which opens the choices. All of them are always there, by the boards they are for.
    Element* changes_page = nullptr;
    Button* changes_first = nullptr;
    struct Change { std::atomic<int>* value; Choices all; Button* button; };
    std::vector<std::unique_ptr<Change>> changes;
    void refresh_changes() {
        for (auto& c : changes) {
            for (const auto& o : c->all) if (o.first == change_value(c->value)) c->button->set_text(o.second);
            c->button->set_enabled(!looking);
        }
        itempool::button->set_text(words(std::to_string(itempool::count()) + " of " + std::to_string(item_count)));
        custom::button->set_text(words(std::to_string(custom::count(-1)) + " of " + std::to_string(custom::all(-1))));
    }
    constexpr int kChangesTabs = 5; // minigames, items and spaces, and what each game's boards have to themselves
    Element* changes_of[kChangesTabs] = {};
    Button* changes_tab[kChangesTabs] = {};
    void show_changes_of(int game) {
        for (int g = 0; g < kChangesTabs; g++) {
            changes_of[g]->set_display(g == game ? Display::Flex : Display::None);
            changes_tab[g]->apply_button_style(g == game ? ButtonStyle::Primary : ButtonStyle::Secondary);
        }
    }
    void looked_enough(); // back to the room
    void custom::refresh_after() { refresh_changes(); }
    void itempool::refresh_after() { refresh_changes(); }
    void build_changes(Element* root) {
        custom::build(root);
        itempool::build(root);
        changes_page = page(root);
        changes_page->set_display(Display::None);
        changes_page->set_gap(18, Unit::Dp);
        heading(title_ctx, changes_page, "BOARD CHANGES");
        title_ctx.create_element<Label>(changes_page, "What is new on the boards, and whose minigames they play.", LabelStyle::Small);
        static const char* const names[kChangesTabs] = { "Minigames", "Items and Spaces", "MP1 Boards", "MP2 Boards", "MP3 Boards" };
        Element* tabs = flex(changes_page, FlexDirection::Row, 12, NavigationType::Horizontal);
        for (int g = 0; g < kChangesTabs; g++) {
            changes_tab[g] = title_ctx.create_element<Button>(tabs, words(names[g]), ButtonStyle::Secondary, ButtonSize::Medium);
            changes_tab[g]->set_min_width(210, Unit::Dp);
            changes_tab[g]->add_pressed_callback([g]() { edit_title([g]() { show_changes_of(g); changes_tab[g]->focus(); }); });
        }
        changes_first = changes_tab[0];
        Element* both = nullptr;
        auto tab = [&](int g) {
            both = changes_of[g] = flex(changes_page, FlexDirection::Row, 26, NavigationType::Horizontal);
            both->set_justify_content(JustifyContent::Center);
            both->set_align_items(AlignItems::FlexStart);
            both->set_width(1590, Unit::Dp);
            both->set_height(705, Unit::Dp);
        };
        Element* panel = nullptr; // a tab's one list
        auto group = [&]() {
            panel = flex(both, FlexDirection::Column, 14, NavigationType::Vertical);
            panel->set_class("mpu-panel");
            panel->set_padding(20, Unit::Dp);
        };
        auto line = [&](const char* name, const char* title, std::atomic<int>& value, Choices all) {
            Element* row = flex(panel, FlexDirection::Row, 14, NavigationType::Horizontal);
            row->set_align_items(AlignItems::Center);
            Label* l = title_ctx.create_element<Label>(row, name, LabelStyle::Normal);
            l->set_width(640, Unit::Dp);
            changes.push_back(std::make_unique<Change>(Change{ &value, std::move(all), nullptr }));
            Change* c = changes.back().get();
            c->button = title_ctx.create_element<Button>(row, "", ButtonStyle::Secondary);
            c->button->set_width(360, Unit::Dp);
            c->button->add_pressed_callback([c, title]() {
                int now = c->value->load();
                if (c->value == &party_duels && now < 2) now = 0;
                pick_one(c->button, title, c->all, now, [c](int v) { *c->value = v; });
            });
        };
        const Choices count = { { 0, "Off" }, { 1, "1" }, { 2, "2" } };
        // All of them as tall as the tallest, so nothing moves.
        tab(0);
        group();
        line("Minigames From", "MINIGAMES", party_wheel, { { 0, "All Games" }, { 1, "Mario Party" }, { 2, "Mario Party 2" }, { 3, "Mario Party 3" }, { 4, "Custom" } });
        line("Duels From", "DUELS", party_duels, { { 0, "All Games" }, { 2, "Mario Party 2" }, { 3, "Mario Party 3" }, { 4, "Custom" } });
        line("Same Space Duels", "SAME SPACE DUELS", party_same, { { 0, "Last 5 Turns" }, { 1, "Always" } });
        const auto list = [&](const char* name, void (*open)()) {
            Element* row = flex(panel, FlexDirection::Row, 14, NavigationType::Horizontal);
            row->set_align_items(AlignItems::Center);
            Label* l = title_ctx.create_element<Label>(row, name, LabelStyle::Normal);
            l->set_width(640, Unit::Dp);
            Button* b = title_ctx.create_element<Button>(row, "", ButtonStyle::Secondary);
            b->set_width(360, Unit::Dp);
            b->add_pressed_callback([open]() { edit_title([open]() { open(); }); });
            return b;
        };
        custom::button = list("Custom Minigames", []() { custom::from_room = false; custom::open(); });
        line("Item Wheel Includes MP1 1-Player Minigames", "ITEM WHEEL INCLUDES MP1 1-PLAYER MINIGAMES", party_item_onep, { { 0, "Off" }, { 1, "On" } });
        line("Include MP1 Bumper Ball Mazes", "INCLUDE MP1 BUMPER BALL MAZES", party_mazes, { { 0, "Off" }, { 1, "On" } });
        line("MP1 Minigame Spaces", "MP1 MINIGAME SPACES", party_onep, { { 6, "MP1 1-Player" }, { 7, "Item Space" }, { 4, "Mario Party" }, { 2, "Mario Party 2" }, { 3, "Mario Party 3" }, { 1, "All Games" }, { 5, "Custom" } });
        tab(1);
        group();
        line("Item Pool", "ITEM POOL", party_pool, { { 1, "MP2" }, { 2, "MP3" }, { 0, "MP2 + MP3" }, { 3, "Custom" } });
        itempool::button = list("Custom Items", itempool::open);
        line("Boo", "BOO", party_boo, { { 1, "Mario Party" }, { 0, "Mario Party 2 and 3" } });
        line("Chaos Mode", "CHAOS MODE", party_chaos, { { 0, "Off" }, { 1, "Random Spaces" }, { 2, "New Every Turn" } });
        line("Hidden Blocks", "HIDDEN BLOCKS", party_hidden, { { 1, "Mario Party" }, { 0, "Mario Party 3" }, { 2, "MP1 + MP3" }, { 3, "Off" } });
        line("Bowser Spaces From", "BOWSER SPACES FROM", party_bowser_kind, { { 0, "MP2 + MP3" }, { 1, "Mario Party 2" }, { 2, "Mario Party 3" } });
        line("Chance Time From", "CHANCE TIME FROM", party_chance_from, { { 0, "MP1 + MP2 + MP3" }, { 1, "Mario Party" }, { 2, "Mario Party 2" }, { 3, "Mario Party 3" } });
        line("MP1 Mushroom Spaces", "MP1 MUSHROOM SPACES", party_mushrooms, { { 1, "Vanilla" }, { 4, "Mushroom Items" }, { 0, "Items" }, { 2, "Shops" }, { 3, "Minigames" } });
        tab(2);
        group();
        line("Add Bank Spaces", "ADD BANK SPACES", party_banks, count);
        line("Add Battle Spaces", "ADD BATTLE SPACES", party_battles, count);
        line("Add Bowser Spaces", "ADD BOWSER SPACES", party_bowsers, count);
        line("Add Chance Time Spaces", "ADD CHANCE TIME SPACES", party_chances, count);
        line("Add Game Guy Spaces", "ADD GAME GUY SPACES", party_guys, count);
        line("Add Item Spaces", "ADD ITEM SPACES", party_items, count);
        line("Add Shops", "ADD SHOPS", party_shops, { { 0, "Off" }, { 1, "1" } });
        tab(3);
        group();
        line("Add Game Guy Spaces", "ADD GAME GUY SPACES", party_guys2, count);
        line("Add MP1 Mushroom Spaces", "ADD MP1 MUSHROOM SPACES", party_new_mushrooms, count);
        line("Add MP1 Minigame Spaces", "ADD MP1 MINIGAME SPACES", party_new_minis, count);
        tab(4);
        group();
        line("Add Black Star Space", "ADD BLACK STAR SPACE", party_dark, { { 0, "Off" }, { 1, "On" } });
        line("Add MP1 Mushroom Spaces", "ADD MP1 MUSHROOM SPACES", party_new_mushrooms3, count);
        line("Add MP1 Minigame Spaces", "ADD MP1 MINIGAME SPACES", party_new_minis3, count);
        show_changes_of(0);
        refresh_changes();
        Button* b = title_ctx.create_element<Button>(changes_page, "Back", ButtonStyle::Tertiary);
        b->add_pressed_callback([]() { edit_title([]() {
            if (looking) { looked_enough(); return; }
            show_page(1);
            refresh_party();
            title_ctx.set_autofocus_element(party_changes_button);
            party_changes_button->focus();
        }); });
    }

namespace board { void open(); std::string foot(); std::string end_line(); extern bool gone; }
#include "ultimate_run.inl"
#include "ultimate_tour.inl"
#include "ultimate_room.inl"
#include "ultimate_times.inl"
    void follow_board() { board::follow(); }
    void custom::back_to_room() { from_room = false; online::games_left(); }
    void looked_enough() { online::looked_enough(); }
    void options_left() { online::options_left(); }
    int online_streamer() { return online::streamer; }
    std::string online_name() { return online::name; }
    void online_kept(int streamer, const std::string& name) {
        online::streamer = streamer < -1 || streamer > 1 ? -1 : streamer;
        std::string n = online::plain(name, 13);
        if (!n.empty() && n[0] == ' ') n.erase(0, 1);
        online::name = n.substr(0, 12);
    }

    // 8 the online room, 9 Online, 10 its question about Streamer Mode, 11 Minigames' two modes, 12 a tournament's pool; else
    // 0 the title, 1 the party setup, 2 the debug tests, 3 the character chooser, 4 the board select, 5 the menu's music.
    void show_page(int which) {
        if (which == 1 && online::in_room()) which = 8; // (a room has the party's options on its own page)
        if (update_must && !online::in_room()) which = 18;
        if (which != 5 && shuffle::quiet && shuffle::count() > 0) shuffle::quiet = false, set_song(shuffle::next(song_now()));
        board::board_page->set_display(which == 19 ? Display::Flex : Display::None);
        must_page->set_display(which == 18 ? Display::Flex : Display::None);
        party_chooser.page->set_display(Display::None);
        back_of(title_root, which == 11 || which == 12 || (which == 1 && party_mode.load() != 0 && party_mode.load() != 3) ? 1 : 0);
        Button* room_first = online::shown(which);
        title_page->set_display(which == 0 ? Display::Flex : Display::None);
        option_tabs->set_display(which == 5 || which == 14 ? Display::Flex : Display::None);
        if (which == 5 || which == 14) for (int k = 0; k < 2; k++) option_tab[k]->apply_button_style((which == 5) == (k == 1) ? ButtonStyle::Warning : ButtonStyle::Secondary);
        debug_corner->set_display(which == 0 ? Display::Flex : Display::None);
        update_corner->set_display(which == 0 ? Display::Flex : Display::None);
        party_page->set_display(which == 1 ? Display::Flex : Display::None);
        debug_page->set_display(which == 2 ? Display::Flex : Display::None);
        boards_page->set_display(which == 4 ? Display::Flex : Display::None);
        music_page->set_display(which == 5 ? Display::Flex : Display::None);
        modes_page->set_display(which == 11 ? Display::Flex : Display::None);
        tour::pool_page->set_display(which == 12 ? Display::Flex : Display::None);
        options_page->set_display(which == 6 ? Display::Flex : Display::None);
        load_page->set_display(which == 7 ? Display::Flex : Display::None);
        picker.page->set_display(which == 13 ? Display::Flex : Display::None);
        changes_page->set_display(which == 15 ? Display::Flex : Display::None);
        custom::list_page->set_display(which == 16 ? Display::Flex : Display::None);
        itempool::list_page->set_display(which == 17 ? Display::Flex : Display::None);
        launcher::roms_page->set_display(which == 14 ? Display::Flex : Display::None);
        page_now = which;
        title_ctx.set_autofocus_element(room_first != nullptr ? room_first : which == 18 ? must_button : which == 19 ? board::back : which == 1 ? (party_mode.load() && party_mode.load() != 3 ? party_start : party_first) : which == 2 ? debug_first : which == 15 ? changes_first : which == 16 ? custom::done : which == 17 ? itempool::done : which == 5 ? option_tab[1] : which == 6 ? speed_sliders[0].step[0] : which == 11 ? modes_first : which == 12 ? tour::pool_back : which == 14 ? option_tab[0] : which == 7 ? load_first : title_first);
    }

    void answer_title(int a) {
        if (answer.load() != -1) return;
        if (lab_nav() && a != 3001) return;
        if (a == 4000) {
            int c = all_boards()[party_board_index.load()].choice;
            mp3_board = c >= 100 ? c - 100 : 0;
        }
        answer = a;
        hide_context(title_ctx);
        fprintf(stderr, "[ultimate-ui] title: %d\n", a);
    }

    void refresh_party() {
        const bool duel = party_mode.load() == 3; // (MP3's duel boards: two play)
        party_board_button->set_text(duel ? kDuelMaps[duel_map.load()] : all_boards()[party_board_index.load()].name);
        {
            const int choice = duel ? kDuelLogo + duel_map.load() : all_boards()[party_board_index.load()].choice;
            float w, h;
            party_board_picture->set_src(logo_name(choice));
            fit_logo(party_board_picture, choice, 280, 120, w, h);
        }
        if (debug_board_label != nullptr) {
            debug_board_label->set_text(all_boards()[party_board_index.load()].name);
            for (int p = 0; p < 4; p++) {
                debug_chr[p]->set_text(std::to_string(p + 1) + ": " + kChrNames[party_players[p].load() & 7]);
            }
        }
        if (debug_space_button != nullptr) {
            debug_space_button->set_text(words(std::string("Blue spaces: ") + kDebugSpaces[debug_space.load()].name));
            debug_turns_button->set_text(words(std::to_string(kDebugTurns[debug_turns.load()]) + (debug_turns.load() == 1 ? " turn" : " turns")));
            const DebugEvent* ev = debug_event_now(all_boards()[party_board_index.load()].choice);
            debug_event_button->set_text(words(std::string("Event at every turn: ") + (ev ? ev->name : "none")));
            debug_star_button->set_text(words(std::string("Start by: ") + kDebugPlaces[debug_star.load() & 3]));
            debug_duels_button->set_text(words(std::string("Always duel: ") + (debug_duels.load() ? "on" : "off")));
            debug_bomb_button->set_text(words(std::string("Bowser Bomb: ") + (debug_bomb.load() ? "on" : "off")));
            debug_bowser_button->set_text(words(std::string("MP2 Bowser: ") + kDebugBowser[debug_bowser.load()]));
            debug_item_button->set_text(words(std::string("Item every turn: ") + kDebugItems[debug_item.load()]));
            debug_hidden_button->set_text(words(std::string("Hidden blocks: ") + kDebugHidden[debug_hidden.load()]));
            debug_boo_button->set_text(words(std::string("Boo: ") + (party_boo.load() ? "Mario Party" : "Mario Party 2 and 3")));
            debug_walk_button->set_text(words(std::string("Walk: ") + kDebugWalk[debug_walk.load()]));
            debug_engine_button->set_text(words(std::string("MP1/MP2 minigames: ") + (debug_engine.load() ? "old programs" : "MP3's engine")));
            debug_human_button->set_text(words(std::string("Player 1: ") + (party_players[4].load() ? "COM" : "Player")));
        }
        party_turns_button->set_text(std::to_string(party_turns.load()) + " turns");
        party_bonus_button->set_text(words(std::string("Bonus Stars: ") + (party_bonus_off.load() ? "Off" : "On")));
        refresh_changes();
        party_stars_row->set_gap(online::in_room() ? 20 : 12, Unit::Dp); // (under the players' cards)
        for (int p = 0; p < 4; p++) {
            party_stars_cells[p]->set_width(online::in_room() ? 400 : 268, Unit::Dp);
            const int stars = party_stars[p].load();
            party_stars_labels[p]->set_text(words(std::to_string(stars) + (stars == 1 ? " star" : " stars")));
        }
        party_stars_button->set_text(words(party_stars_open ? "Handicap: On" : "Handicap: Off"));
        party_stars_row->set_display(party_stars_open ? Display::Flex : Display::None);
        party_cards->set_display(online::in_room() ? Display::None : Display::Flex); // (a room has them on its own page)
        party_title->set_display(online::in_room() ? Display::None : Display::Block);
        party_end_row->set_display(online::in_room() ? Display::None : Display::Flex);
        const int mode = party_mode.load();
        party_title->set_text(mode == 0 ? "PARTY" : mode == 1 ? "FREE PLAY" : mode == 2 ? "TOURNAMENT" : mode == 4 ? "PLAY ALL MINIGAMES" : mode == 5 ? "SPEEDRUN" : "DUEL MODE");
        party_skip->set_display(mode == 1 || mode == 2 || mode == 4 ? Display::Flex : Display::None);
        party_skip->set_text(skip_words());
        // (A room has the players' cards and its own lines on the page as well: these rows lower, or it runs into the top.)
        const float tall = online::in_room() ? 50.0f : 72.0f;
        for (Button* b : { party_skip, tour::rounds_button, tour::who_button, tour::points_button, tour::pool_button, tour::game_button[0], tour::game_button[1], tour::game_button[2],
                           tour::type_button[0], tour::type_button[1], tour::type_button[2], tour::type_button[3], tour::type_button[4] }) {
            b->set_height(tall, Unit::Dp);
            b->set_min_height(tall, Unit::Dp);
            b->set_max_height(tall, Unit::Dp);
        }
        party_board_row->set_display(mode == 0 || (mode == 3 && !online::in_room()) ? Display::Flex : Display::None);
        party_options_row->set_display(mode == 0 ? Display::Flex : Display::None);
        party_stars_row->set_display(mode == 0 && party_stars_open ? Display::Flex : Display::None);
        party_start->set_enabled(mode == 2 ? tour::pool_size() > 0 : mode < 4 || tour::all_size(true, mode == 5) > 0);
        tour::refresh(mode);
        for (int p = 0; p < 4; p++) {
            party_card[p]->set_display((mode == 5 && p > 0) || (mode == 3 && p > 1) ? Display::None : Display::Flex); // (a speedrun's computers are drawn for each minigame)
            party_faces[p]->set_src(face_name(party_players[p].load()));
            party_costume_buttons[p]->set_text(costume_name(party_players[p].load() & 7, party_costumes[p].load()));
            party_cpu[p]->set_text((mode == 5 ? p > 0 : party_players[4 + p].load() != 0) ? "COM" : "Player"); // (a speedrun: player 1 against Hard computers)
            party_cpu[p]->set_display(mode == 5 ? Display::None : Display::Flex);
            party_level[p]->set_text(kLevels[party_players[8 + p].load() % 3]);
            party_level[p]->set_display(party_players[4 + p].load() && mode != 5 ? Display::Flex : Display::None); // the computer's
        }
    }

    void choose_party_character(int player, int from) {
        edit_title([player, from]() {
            party_chooser_player = player;
            party_chooser_from = from;
            show_page(3);
            show_chooser(title_ctx, party_chooser, player, party_players);
        });
    }
    void leave_party_chooser() {
        edit_title([]() {
            refresh_party();
            show_page(party_chooser_from);
            Button* b = party_chooser_from == 8 ? online::cards[party_chooser_player].chr : (party_chooser_from == 2 ? debug_chr : party_chr)[party_chooser_player];
            title_ctx.set_autofocus_element(b);
            b->focus();
        });
    }
    // The outfit `want` for a player of the party as character chr, or the next one nobody else in that character wears;
    // -1: there is none (Waluigi and Daisy without their costumes).
    int free_outfit(int p, int chr, int want) {
        for (int k = 0; k < 6; k++) {
            const int c = (want + k) % 6;
            bool free = worn(chr, c) == c;
            for (int o = 0; o < 4 && free; o++) free = o == p || (party_players[o].load() & 7) != (chr & 7) || worn(chr, party_costumes[o].load()) != c;
            if (free) return c;
        }
        return -1;
    }
    // Several players may be the same character, each in an outfit of their own. With no outfit left, who has that
    // character gets this one's.
    void party_character_chosen(int chr) {
        if (party_chooser_from == 8) { if (online::character_chosen(chr)) leave_party_chooser(); return; }
        const int had = party_players[party_chooser_player].load();
        const int outfit = free_outfit(party_chooser_player, chr, worn(chr, party_costumes[party_chooser_player].load()));
        for (int o = 0; o < 4; o++) {
            if (outfit < 0 && o != party_chooser_player && (party_players[o].load() & 7) == chr) party_players[o] = had;
        }
        party_players[party_chooser_player] = chr;
        if (outfit >= 0 && dressed(chr)) party_costumes[party_chooser_player] = outfit;
        leave_party_chooser();
    }

    Element* page(Element* parent) {
        Element* e = title_ctx.create_element<Element>(parent);
        e->set_display(Display::Flex);
        e->set_flex_direction(FlexDirection::Column);
        e->set_align_items(AlignItems::Center);
        e->set_gap(12, Unit::Dp);
        e->set_width(100, Unit::Percent);
        return e;
    }

    // The escape menu's settings, at one of their pages (the title stays under them).
    void open_settings(const std::string& tab) {
        mpu_settings_open(tab);
    }

    // Options: five tabs in a row, 0 Game ROMs and 1 Menu Music pages of the title's, 2 to 4 the settings' (ultimate_settings.inl,
    // which has the same row in the same place).
    void title_options(int which) {
        if (which >= 2) {
            open_settings(which == 2 ? recompui::config::controls::id : which == 3 ? recompui::config::graphics::id : recompui::config::sound::id);
            edit_title([]() { show_page(0); });
            return;
        }
        edit_title([which]() {
            if (which == 0) launcher::refresh_roms("");
            show_page(which == 0 ? 14 : 5);
            if (which == 1) show_music_of(music_game);
            option_tab[which]->focus();
        });
    }
    class TitleRoot : public Element { // (L and R go through the tabs)
    public:
        TitleRoot(ResourceId rid, Element* parent) : Element(rid, parent, Events(EventType::MenuAction)) {}
    protected:
        void process_event(const Event& e) override {
            if (e.type != EventType::MenuAction || (page_now != 5 && page_now != 14)) return;
            const MenuAction a = std::get<EventMenuAction>(e.variant).action;
            if (a == MenuAction::TabLeft) title_options(page_now == 14 ? 4 : 0);
            else if (a == MenuAction::TabRight) title_options(page_now == 14 ? 1 : 2);
        }
        std::string_view get_type_name() override { return "MpuTitleRoot"; }
    };

    void build_title() {
        Skin skin;
        menu_read();
        ContextId prev = try_close_current_context();
        title_ctx = create_context();
        title_ctx.open();
        title_ctx.set_captures_input(true);
        title_ctx.set_captures_mouse(true);

        Element* root = title_ctx.create_element<TitleRoot>(title_ctx.get_root_element());
        root->set_display(Display::Flex);
        root->set_position(Position::Absolute);
        root->set_top(0);
        root->set_left(0);
        root->set_right(0);
        root->set_bottom(0);
        root->set_flex_direction(FlexDirection::Column);
        root->set_align_items(AlignItems::Center);
        root->set_justify_content(JustifyContent::Center);
        root->set_background_color(Color{ 40, 24, 120, 255 });
        title_root = root;
        dress(root, 0);
        root->set_padding(24, Unit::Dp);

        Ticker* ticker = title_ctx.create_element<Ticker>(root);
        ticker->queue_update();

        build_picker(title_ctx, picker, root, picker_back);
        build_chooser(title_ctx, party_chooser, root, party_character_chosen, leave_party_chooser);

        // The title page.
        title_page = page(root);
        // (its place keeps its size: the logo moves in it)
        Element* place = title_ctx.create_element<Element>(title_page);
        place->set_width(753, Unit::Dp); // (the logo's own: in the middle)
        place->set_height(498, Unit::Dp);
        place->set_margin_bottom(14, Unit::Dp);
        place->set_flex_shrink(0);
        Image* logo = title_ctx.create_element<Image>(place, "?/mpu_logo");
        logo->set_width(753, Unit::Dp);
        logo->set_height(512, Unit::Dp);
        logo->set_class("mpu-logo");
        Element* menu = flex(title_page, FlexDirection::Column, 20, NavigationType::GridCol);
        menu->set_width(1196, Unit::Dp);
        // (each a picture of its own, words and all: tools/art/button_art.py; 12 dp of it are round the button)
        const auto item = [](Element* row, const char* picture, float w, float h, void (*press)()) {
            Button* b = title_ctx.create_element<Button>(row, "", ButtonStyle::Basic);
            for (const char* c : { "mpb", "mpb-large", "mpb-basic" }) b->set_class(c, false);
            b->set_class("mpu-art");
            b->set_padding(0, Unit::Dp);
            b->set_flex_shrink(0);
            b->set_width(w, Unit::Dp);
            b->set_height(h, Unit::Dp);
            b->set_min_height(h, Unit::Dp);
            b->set_max_height(h, Unit::Dp);
            for (int lit = 0; lit < 2; lit++) {
                Image* i = title_ctx.create_element<Image>(b, std::string("?/mpu_b_") + picture + (lit ? "_on" : ""));
                i->set_position(Position::Absolute);
                i->set_left(-12, Unit::Dp);
                i->set_top(-12, Unit::Dp);
                i->set_width(w + 24, Unit::Dp);
                i->set_height(h + 24, Unit::Dp);
                i->set_pointer_events(PointerEvents::None);
                if (lit) i->set_class("mpu-lit");
            }
            b->add_pressed_callback(press);
            return b;
        };
        Element* mrow = flex(menu, FlexDirection::Row, 22, NavigationType::GridRow);
        title_first = item(mrow, "party", 384, 176, []() { party_mode = 0; edit_title([]() { refresh_party(); }); open_boards(0); });
        item(mrow, "minigames", 384, 176, []() { edit_title([]() { show_page(11); }); });
        item(mrow, "online", 384, 176, []() { edit_title([]() { online::say(""); show_page(9); }); });
        mrow = flex(menu, FlexDirection::Row, 19, NavigationType::GridRow);
        item(mrow, "load", 224, 122, []() { edit_title([]() { build_load_list(); show_page(7); }); });
        item(mrow, "game", 224, 122, []() { edit_title([]() { refresh_game_options(); show_page(6); }); });
        item(mrow, "options", 224, 122, []() { title_options(0); });
        item(mrow, "mods", 224, 122, []() { open_settings(recompui::config::mods::id); });
        item(mrow, "exit", 224, 122, []() { ultramodern::quit(); });

        // Options' tabs, over its two pages here.
        option_tabs = flex(root, FlexDirection::Row, 10, NavigationType::Horizontal);
        option_tabs->set_position(Position::Absolute);
        option_tabs->set_left(0); option_tabs->set_right(0);
        option_tabs->set_justify_content(JustifyContent::Center);
        option_tabs->set_top(58, Unit::Dp);
        for (int k = 0; k < 5; k++) {
            option_tab[k] = title_ctx.create_element<Button>(option_tabs, kOptionTabs[k], ButtonStyle::Secondary);
            option_tab[k]->set_width(230, Unit::Dp);
            option_tab[k]->add_pressed_callback([k]() { title_options(k); });
        }

        // Down on the left: the version, and a newer one if there is one.
        update_corner = flex(root, FlexDirection::Row, 14, NavigationType::Horizontal);
        update_corner->set_position(Position::Absolute);
        update_corner->set_left(18, Unit::Dp);
        update_corner->set_bottom(14, Unit::Dp);
        update_corner->set_align_items(AlignItems::Center);
        update_corner->set_min_height(48, Unit::Dp);
        update_button = title_ctx.create_element<Button>(update_corner, "Check for Updates", ButtonStyle::Tertiary, ButtonSize::Medium);
        update_button->set_width(270, Unit::Dp);
        update_button->add_pressed_callback(press_update);
        update_line = title_ctx.create_element<Label>(update_corner, "v" + build_string, LabelStyle::Small);
        mpu_update::clean();
        mpu_update::check(false);

        // Down in the corner: a tick box for who tests, and the tests' button with it.
        debug_corner = flex(root, FlexDirection::Row, 12, NavigationType::Horizontal);
        debug_corner->set_position(Position::Absolute);
        debug_corner->set_right(18, Unit::Dp);
        debug_corner->set_bottom(14, Unit::Dp);
        debug_corner->set_align_items(AlignItems::Center);
        debug_corner->set_min_height(48, Unit::Dp);
        debug_button = title_ctx.create_element<Button>(debug_corner, "Debug Tests", ButtonStyle::Tertiary, ButtonSize::Medium);
        debug_button->add_pressed_callback([]() { party_mode = 0; edit_title([]() { refresh_party(); show_page(2); }); });
        Button* tick = title_ctx.create_element<Button>(debug_corner, "Debug Testing", ButtonStyle::Basic, ButtonSize::Small);
        tick->set_opacity(0.6f);
        Element* square = title_ctx.create_element<Element>(tick);
        square->set_width(20, Unit::Dp);
        square->set_height(20, Unit::Dp);
        square->set_margin_left(8, Unit::Dp);
        square->set_border_width(3, Unit::Dp);
        square->set_border_color(Color{ 255, 255, 255, 255 });
        square->set_border_radius(4, Unit::Dp);
        square->set_pointer_events(PointerEvents::None);
        debug_tick = square;
        tick->add_pressed_callback([]() { debug_on = !debug_on.load(); edit_title([]() { refresh_debug(); }); });
        refresh_debug();
        Button* fps = title_ctx.create_element<Button>(debug_corner, "Show FPS and Delay", ButtonStyle::Basic, ButtonSize::Small);
        fps->set_opacity(0.6f);
        square = stats_line::tick = title_ctx.create_element<Element>(fps);
        square->set_width(20, Unit::Dp);
        square->set_height(20, Unit::Dp);
        square->set_margin_left(8, Unit::Dp);
        square->set_border_width(3, Unit::Dp);
        square->set_border_color(Color{ 255, 255, 255, 255 });
        square->set_border_radius(4, Unit::Dp);
        square->set_pointer_events(PointerEvents::None);
        fps->add_pressed_callback([]() { stats_line::on = !stats_line::on.load(); edit_title([]() { stats_line::refresh_tick(); }); stats_line::follow(); });
        stats_line::refresh_tick();

        boards_page = page(root);
        boards_page->set_display(Display::None);
        build_boards_page();
        music_page = page(root);
        music_page->set_display(Display::None);
        music_page->set_height(100, Unit::Percent);
        build_music_page();
        for (int g = 0; g < 3; g++) for (const Song& s : song_lists()[g].songs) if (s.id == song_now()) music_game = g;
        show_music_of(music_game);

        build_options_and_load(root);
        build_changes(root);

        must_page = page(root);
        must_page->set_display(Display::None);
        heading(title_ctx, must_page, "A NEW VERSION IS OUT");
        must_line = title_ctx.create_element<Label>(must_page, " ", LabelStyle::Normal);
        must_more = title_ctx.create_element<Label>(must_page, " ", LabelStyle::Small);
        must_more->set_margin_bottom(18, Unit::Dp);
        {
            Element* both = flex(must_page, FlexDirection::Column, 14, NavigationType::GridCol);
            both->set_width(420, Unit::Dp);
            must_button = title_ctx.create_element<Button>(both, "Update Now", ButtonStyle::Success);
            must_button->add_pressed_callback(press_update);
            title_ctx.create_element<Button>(both, "Exit Game", ButtonStyle::Tertiary)->add_pressed_callback([]() { ultramodern::quit(); });
        }

        modes_page = page(root);
        modes_page->set_display(Display::None);
        heading(title_ctx, modes_page, "MINIGAMES");
        Element* modes = flex(modes_page, FlexDirection::Column, 14, NavigationType::GridCol);
        modes->set_width(760, Unit::Dp);
        const auto mode_button = [&](const char* text, const char* about, ButtonStyle style, void (*press)()) {
            Button* b = title_ctx.create_element<Button>(modes, text, style);
            b->add_pressed_callback(press);
            Label* l = title_ctx.create_element<Label>(modes, about, LabelStyle::Small);
            l->set_text_align(TextAlign::Center);
            l->set_margin_bottom(18, Unit::Dp);
            return b;
        };
        modes_first = mode_button("Free Play", "Play any minigame of the three games, as often as you like.", ButtonStyle::Success, []() { answer_title(3001); });
        mode_button("Tournament", "A set number of rounds, points for the winners, and rules for who picks.", ButtonStyle::Primary, []() {
            party_mode = 2;
            edit_title([]() { refresh_party(); show_page(1); });
        });
        mode_button("Play All Minigames", "Every minigame once, in a random order, one after the other.", ButtonStyle::Primary, []() {
            party_mode = 4;
            edit_title([]() { refresh_party(); show_page(1); });
        });
        mode_button("Play All Minigames: Speedrun", "One player against the clock. Easy, Normal or Hard computers, each with its own leaderboard.", ButtonStyle::Warning, []() {
            party_mode = 5;
            edit_title([]() { refresh_party(); show_page(1); });
        });
        Button* mback = title_ctx.create_element<Button>(modes, "Back", ButtonStyle::Tertiary);
        mback->add_pressed_callback([]() { edit_title([]() { show_page(0); }); });

        // The party setup page.
        online::build(root);
        board::build(root);
        party_page = page(root);
        party_page->set_display(Display::None);
        party_title = heading(title_ctx, party_page, "PARTY");
        party_skip = title_ctx.create_element<Button>(party_page, skip_words(), ButtonStyle::Secondary);
        party_skip->set_min_width(340, Unit::Dp);
        party_skip->add_pressed_callback([]() { skip_rules = !skip_rules.load(); edit_title([]() { refresh_party(); }); });
        Element* brow = party_board_row = title_ctx.create_element<Element>(party_page);
        brow->set_display(Display::Flex);
        brow->set_flex_direction(FlexDirection::Row);
        brow->set_align_items(AlignItems::Center);
        brow->set_gap(14, Unit::Dp);
        brow->set_as_navigation_container(NavigationType::Horizontal);
        party_board_picture = title_ctx.create_element<Image>(brow, logo_name(100));
        party_board_button = title_ctx.create_element<Button>(brow, "", ButtonStyle::Secondary);
        party_board_button->set_min_width(560, Unit::Dp);
        party_board_button->add_pressed_callback([]() { open_boards(1); });
        party_first = party_board_button;

        Element* prow = party_cards = title_ctx.create_element<Element>(party_page);
        prow->set_display(Display::Flex);
        prow->set_flex_direction(FlexDirection::Row);
        prow->set_gap(12, Unit::Dp);
        prow->set_as_navigation_container(NavigationType::Horizontal);
        for (int p = 0; p < 4; p++) {
            Element* card = party_card[p] = title_ctx.create_element<Element>(prow);
            card->set_display(Display::Flex);
            card->set_flex_direction(FlexDirection::Column);
            card->set_align_items(AlignItems::Center);
            card->set_width(268, Unit::Dp);
            card->set_gap(10, Unit::Dp);
            card->set_padding(10, Unit::Dp);
            card->set_class("mpu-card");
            card->set_class("mpu-p" + std::to_string(p + 1));
            card->set_as_navigation_container(NavigationType::Vertical);
            title_ctx.create_element<Label>(card, "Player " + std::to_string(p + 1), LabelStyle::Small);
            party_chr[p] = face_button(title_ctx, card, party_players[p].load(), party_faces[p]);
            party_chr[p]->add_pressed_callback([p]() { choose_party_character(p, 1); });
            party_costume_buttons[p] = title_ctx.create_element<Button>(card, "", ButtonStyle::Tertiary);
            party_costume_buttons[p]->add_pressed_callback([p]() {
                if (dressed(party_players[p].load())) pick_costume(party_costume_buttons[p], p, party_costumes[p].load(), [p](int v) { party_costumes[p] = v; },
                    [p](int k) { return free_outfit(p, party_players[p].load() & 7, k) == k; });
            });
            party_cpu[p] = title_ctx.create_element<Button>(card, "", ButtonStyle::Tertiary);
            party_cpu[p]->add_pressed_callback([p]() {
                party_players[4 + p] = party_players[4 + p].load() ? 0 : 1;
                edit_title([]() { refresh_party(); });
            });
            party_level[p] = title_ctx.create_element<Button>(card, "", ButtonStyle::Tertiary);
            party_level[p]->add_pressed_callback([p]() {
                pick_level(party_level[p], p);
            });
        }

        // The handicap, under the players it is for: the stars they start with.
        party_stars_row = title_ctx.create_element<Element>(party_page);
        party_stars_row->set_display(Display::None);
        party_stars_row->set_flex_direction(FlexDirection::Row);
        party_stars_row->set_gap(12, Unit::Dp);
        party_stars_row->set_as_navigation_container(NavigationType::Horizontal);
        for (int p = 0; p < 4; p++) {
            Element* cell = party_stars_cells[p] = title_ctx.create_element<Element>(party_stars_row);
            cell->set_display(Display::Flex);
            cell->set_flex_direction(FlexDirection::Row);
            cell->set_align_items(AlignItems::Center);
            cell->set_justify_content(JustifyContent::Center);
            cell->set_width(268, Unit::Dp);
            cell->set_gap(8, Unit::Dp);
            cell->set_as_navigation_container(NavigationType::Horizontal);
            auto step = [&](const char* sign, int by) {
                Button* b = title_ctx.create_element<Button>(cell, sign, ButtonStyle::Secondary);
                b->add_pressed_callback([p, by]() {
                    party_stars[p] = std::clamp(party_stars[p].load() + by, 0, 9);
                    edit_title([]() { refresh_party(); });
                });
            };
            step("-", -1);
            party_stars_labels[p] = title_ctx.create_element<Label>(cell, "", LabelStyle::Small);
            step("+", 1);
        }

        tour::build(party_page, root);
        Element* orow = party_options_row = title_ctx.create_element<Element>(party_page);
        orow->set_display(Display::Flex);
        orow->set_flex_direction(FlexDirection::Row);
        orow->set_gap(12, Unit::Dp);
        orow->set_as_navigation_container(NavigationType::Horizontal);
        party_turns_button = title_ctx.create_element<Button>(orow, "", ButtonStyle::Secondary);
        party_turns_button->set_min_width(170, Unit::Dp);
        party_turns_button->add_pressed_callback([]() {
            Choices c;
            for (int t : kTurns) c.push_back({ t, std::to_string(t) + " Turns" });
            pick_one(party_turns_button, "TURNS", c, party_turns.load(), [](int v) { party_turns = v; });
        });
        party_bonus_button = title_ctx.create_element<Button>(orow, "", ButtonStyle::Secondary);
        party_bonus_button->set_min_width(270, Unit::Dp);
        party_bonus_button->add_pressed_callback([]() {
            pick_one(party_bonus_button, "BONUS STARS", { { 0, "On" }, { 1, "Off" } }, party_bonus_off.load(), [](int v) { party_bonus_off = v; });
        });
        party_stars_button = title_ctx.create_element<Button>(orow, "", ButtonStyle::Secondary);
        party_stars_button->set_min_width(240, Unit::Dp);
        party_stars_button->add_pressed_callback([]() {
            party_stars_open = !party_stars_open.load();
            edit_title([]() { refresh_party(); });
        });
        party_changes_button = title_ctx.create_element<Button>(orow, "Board Changes", ButtonStyle::Secondary);
        party_changes_button->set_min_width(300, Unit::Dp);
        party_changes_button->add_pressed_callback([]() { edit_title([]() { refresh_changes(); show_page(15); }); });
        orow = title_ctx.create_element<Element>(party_page);
        orow->set_display(Display::Flex);
        orow->set_flex_direction(FlexDirection::Row);
        orow->set_gap(12, Unit::Dp);
        orow->set_as_navigation_container(NavigationType::Horizontal);
        Button* start = title_ctx.create_element<Button>(orow, "Start", ButtonStyle::Primary);
        start->set_min_width(200, Unit::Dp);
        party_start = start;
        party_end_row = orow;
        start->add_pressed_callback([]() {
            const int m = party_mode.load();
            answer_title(m == 2 || m == 4 || m == 5 ? 6000 : 4000);
        });
        Button* back = title_ctx.create_element<Button>(orow, "Back", ButtonStyle::Tertiary);
        back->add_pressed_callback([]() {
            if (party_mode.load() != 0 && party_mode.load() != 3) edit_title([]() { show_page(11); });
            else open_boards(0);
        });

        online::build_end(root);

        // The debug tests page: the board and players set up on the Party page, straight to the game's ending.
        debug_page = page(root);
        debug_page->set_display(Display::None);
        title_ctx.create_element<Label>(debug_page, "DEBUG TESTS", LabelStyle::Large)->set_class("mpu-title");
        title_ctx.create_element<Label>(debug_page,
            "Pick a board, then its intro, its ending, or a party with the options below (MP1 and MP2 boards).", LabelStyle::Small);
        Element* drow = title_ctx.create_element<Element>(debug_page);
        drow->set_display(Display::Flex);
        drow->set_flex_direction(FlexDirection::Row);
        drow->set_align_items(AlignItems::Center);
        drow->set_gap(14, Unit::Dp);
        drow->set_as_navigation_container(NavigationType::Horizontal);
        Button* dprev = title_ctx.create_element<Button>(drow, "<", ButtonStyle::Secondary);
        debug_board_label = title_ctx.create_element<Label>(drow, "", LabelStyle::Normal);
        debug_board_label->set_min_width(460, Unit::Dp);
        debug_board_label->set_text_align(TextAlign::Center);
        Button* dnext = title_ctx.create_element<Button>(drow, ">", ButtonStyle::Secondary);
        dprev->add_pressed_callback([]() {
            int n = int(all_boards().size());
            party_board_index = (party_board_index.load() + n - 1) % n;
            edit_title([]() { refresh_party(); });
        });
        dnext->add_pressed_callback([]() {
            party_board_index = (party_board_index.load() + 1) % int(all_boards().size());
            edit_title([]() { refresh_party(); });
        });
        Element* dchr = title_ctx.create_element<Element>(debug_page);
        dchr->set_display(Display::Flex);
        dchr->set_flex_direction(FlexDirection::Row);
        dchr->set_gap(10, Unit::Dp);
        dchr->set_as_navigation_container(NavigationType::Horizontal);
        for (int p = 0; p < 4; p++) {
            debug_chr[p] = title_ctx.create_element<Button>(dchr, "", ButtonStyle::Secondary);
            debug_chr[p]->set_min_width(190, Unit::Dp);
            debug_chr[p]->add_pressed_callback([p]() { choose_party_character(p, 2); });
        }
        Element* dmenu = title_ctx.create_element<Element>(debug_page);
        dmenu->set_display(Display::Flex);
        dmenu->set_flex_direction(FlexDirection::Row);
        dmenu->set_flex_wrap(FlexWrap::Wrap);
        dmenu->set_justify_content(JustifyContent::Center);
        dmenu->set_flex_shrink(0);
        dmenu->set_gap(12, Unit::Dp);
        dmenu->set_width(1220, Unit::Dp);
        dmenu->set_as_navigation_container(NavigationType::Auto);
        debug_first = title_ctx.create_element<Button>(dmenu, "Board finish: player 1 wins", ButtonStyle::Primary); debug_first->set_width(600, Unit::Dp);
        debug_first->add_pressed_callback([]() { party_debug = 1; answer_title(4000); });
        Button* draw = title_ctx.create_element<Button>(dmenu, "Board finish: draw (players 1 and 2)", ButtonStyle::Secondary); draw->set_width(600, Unit::Dp);
        draw->add_pressed_callback([]() { party_debug = 2; answer_title(4000); });
        Button* intro = title_ctx.create_element<Button>(dmenu, "Board intro only", ButtonStyle::Secondary); intro->set_width(600, Unit::Dp);
        intro->add_pressed_callback([]() { party_debug = 3; answer_title(4000); });
        Button* last5 = title_ctx.create_element<Button>(dmenu, "The last five turns", ButtonStyle::Secondary); last5->set_width(600, Unit::Dp);
        last5->add_pressed_callback([]() { party_debug = 5; answer_title(4000); });
        const auto option_row = []() {
            Element* e = title_ctx.create_element<Element>(debug_page);
            e->set_display(Display::Flex);
            e->set_flex_direction(FlexDirection::Row);
            e->set_gap(10, Unit::Dp);
            e->set_as_navigation_container(NavigationType::Horizontal);
            return e;
        };
        const auto option = [](Element* row, int width, void (*press)()) {
            Button* b = title_ctx.create_element<Button>(row, "", ButtonStyle::Secondary);
            b->set_min_width(float(width), Unit::Dp);
            b->add_pressed_callback([press]() { press(); edit_title([]() { refresh_party(); }); });
            return b;
        };
        // The bomb is one of the lab's space types: one or the other.
        Element* opts = option_row();
        debug_space_button = option(opts, 400, []() { debug_space = (debug_space.load() + 1) % int(std::size(kDebugSpaces)); debug_bomb = 0; });
        debug_star_button = option(opts, 340, []() { debug_star = (debug_star.load() + 1) & 3; });
        debug_turns_button = option(opts, 160, []() { debug_turns = (debug_turns.load() + 1) % int(std::size(kDebugTurns)); });
        opts = option_row();
        debug_event_button = option(opts, 620, []() { debug_event_step(all_boards()[party_board_index.load()].choice); });
        debug_bowser_button = option(opts, 480, []() { debug_bowser = (debug_bowser.load() + 1) % int(std::size(kDebugBowser)); if (debug_bowser.load()) { debug_space = 6; debug_bomb = 0; party_bowser_kind = 1; } });
        opts = option_row();
        debug_duels_button = option(opts, 280, []() { debug_duels = !debug_duels.load(); });
        debug_bomb_button = option(opts, 300, []() { debug_bomb = !debug_bomb.load(); if (debug_bomb.load()) debug_space = 0; });
        debug_human_button = option(opts, 300, []() { party_players[4] = !party_players[4].load(); });
        debug_item_button = option(opts, 470, []() { debug_item = (debug_item.load() + 1) % int(std::size(kDebugItems)); });
        opts = option_row();
        debug_walk_button = option(opts, 620, []() { debug_walk = (debug_walk.load() + 1) % int(std::size(kDebugWalk)); });
        debug_engine_button = option(opts, 520, []() { debug_engine = !debug_engine.load(); });
        opts = option_row();
        debug_hidden_button = option(opts, 620, []() { debug_hidden = (debug_hidden.load() + 1) % int(std::size(kDebugHidden)); });
        debug_boo_button = option(opts, 480, []() { party_boo = !party_boo.load(); refresh_changes(); }); // (Board Changes' own)
        dmenu = title_ctx.create_element<Element>(debug_page);
        dmenu->set_display(Display::Flex);
        dmenu->set_flex_direction(FlexDirection::Column);
        dmenu->set_gap(10, Unit::Dp);
        dmenu->set_width(520, Unit::Dp);
        dmenu->set_as_navigation_container(NavigationType::Vertical);
        Button* dplay = title_ctx.create_element<Button>(dmenu, "Play with these options", ButtonStyle::Primary);
        dplay->add_pressed_callback([]() { party_debug = 4; answer_title(4000); });
        Button* dback = title_ctx.create_element<Button>(dmenu, "Back", ButtonStyle::Tertiary);
        dback->add_pressed_callback([]() { edit_title([]() { show_page(0); }); });

        refresh_party();
        show_page(0);
        title_ctx.close();
        if (prev != ContextId::null()) prev.open();
    }
}

bool mpu_minigames_here() { return debug_engine.load() == 0 || online::in_room(); }

namespace {
    bool title_shown_for_lab() {
        return mpu_lab_ui_pick() != 0 && title_ctx != ContextId::null() && is_context_shown(title_ctx);
    }
    void lab_party(int pick) { // the tests' party, as the environment says
        // 4400 + n: Debug Tests' party on board n with MPU_LAB_DEBUG=<space option>,<by the star>,<always duel>,<bomb>.
        if (pick >= 4400 && pick < 4500) {
            int o[5] = {};
            if (const char* e = std::getenv("MPU_LAB_DEBUG")) sscanf(e, "%d,%d,%d,%d,%d", &o[0], &o[1], &o[2], &o[3], &o[4]);
            debug_hidden = std::clamp(o[4], 0, 7);
            debug_space = o[0] % int(std::size(kDebugSpaces)); debug_star = o[1]; debug_duels = o[2]; debug_bomb = o[3];
            party_debug = 4;
            pick = 4000 + pick % 100;
        }
        // 4100 + n / 4200 + n / 4300 + n: Debug Tests' winner finish / draw finish / intro only on board n.
        if (pick >= 4500 && pick < 4600) { party_debug = 5; pick = 4000 + pick % 100; } // 4500 + n: the last five turns
        if (pick >= 4100 && pick < 4400) { party_debug = pick / 100 - 40; pick = 4000 + pick % 100; }
        if (pick >= 4000 && pick - 4000 < int(all_boards().size())) party_board_index = pick - 4000;
        // Tests: MPU_LAB_TURNS=<n> a game of n turns (1 reaches the ending at once).
        if (const char* e = std::getenv("MPU_LAB_TURNS")) party_turns = atoi(e);
        if (const char* e = std::getenv("MPU_LAB_CUSTOM")) { // tests: only these of the Custom list, by its numbers
            for (auto& o : custom_off) o = true;
            std::istringstream in(e);
            for (int i; in >> i; ) if (i >= 0 && i < custom_count) custom_off[i] = false;
        }
        if (const char* e = std::getenv("MPU_LAB_DUELMAP")) { party_mode = 3; duel_map = std::clamp(atoi(e), 0, 5); } // tests: Duel Mode on that board
        if (const char* e = std::getenv("MPU_LAB_WHEEL")) party_wheel = atoi(e) % 5; // tests: whose minigames
        if (const char* e = std::getenv("MPU_LAB_MUSHROOMS")) party_mushrooms = atoi(e) % 5; // tests
        if (const char* e = std::getenv("MPU_LAB_MP1ADDS")) { party_shops = atoi(e) & 1; party_items = std::min(atoi(e) >> 1 & 3, 2); party_chances = std::min(atoi(e) >> 3 & 3, 2); party_dark = atoi(e) >> 5 & 1; } // tests: a shop, 2 * the item spaces, 8 * the Chance Time ones, 32 MP3's black star
        if (const char* e = std::getenv("MPU_LAB_SAME")) party_same = atoi(e) & 1; // tests
        if (const char* e = std::getenv("MPU_LAB_CHAOS")) party_chaos = std::clamp(atoi(e), 0, 2); // tests
        if (const char* e = std::getenv("MPU_LAB_BANKS")) party_banks = std::min(atoi(e) & 3, 2); // tests
        if (const char* e = std::getenv("MPU_LAB_HIDDEN")) party_hidden = atoi(e) % 4; // tests: whose hidden blocks
        if (const char* e = std::getenv("MPU_LAB_BOO")) party_boo = atoi(e) & 1; // tests: whose Boo
        if (const char* e = std::getenv("MPU_LAB_CHANCE")) party_chance_from = atoi(e) & 3; // tests: whose Chance Time
        if (const char* e = std::getenv("MPU_LAB_ONEP")) party_onep = atoi(e) % 8; // tests
        if (const char* e = std::getenv("MPU_LAB_HANDICAP")) { // tests: the stars to start with
            int c[4];
            if (sscanf(e, "%d,%d,%d,%d", &c[0], &c[1], &c[2], &c[3]) == 4) for (int i = 0; i < 4; i++) party_stars[i] = c[i];
            party_stars_open = true;
        }
        if (const char* e = std::getenv("MPU_LAB_BOWSER")) debug_bowser = std::clamp(atoi(e), 0, int(std::size(kDebugBowser)) - 1); // tests: which of MP2's
        if (const char* e = std::getenv("MPU_LAB_ITEM")) debug_item = std::clamp(atoi(e), 0, int(std::size(kDebugItems)) - 1); // tests: MP3's number + 1, every turn
        if (const char* e = std::getenv("MPU_LAB_DUELS")) party_duels = atoi(e) % 5; // tests: the duels' option
        // Tests: MPU_LAB_TOUR=<rounds>,<who picks>,<points>,<games' bits>,<kinds' bits>[,<mode>] a tournament (1: Free Play).
        if (const char* e = std::getenv("MPU_LAB_TOUR")) {
            int t[6] = { 3, 0, 1, 7, 31, 2 };
            sscanf(e, "%d,%d,%d,%d,%d,%d", &t[0], &t[1], &t[2], &t[3], &t[4], &t[5]);
            tour::rounds = t[0]; tour::who = t[1]; tour::points = t[2]; tour::games = t[3]; tour::types = t[4];
            party_mode = t[5];
            if (const char* lv = std::getenv("MPU_LAB_RUNLEVEL")) tour::level = std::clamp(std::atoi(lv), 0, 2); // tests
        }
        // Tests: MPU_LAB_COSTUMES=<n0>,<n1>,<n2>,<n3> the players' costumes (0..5).
        if (const char* e = std::getenv("MPU_LAB_COSTUMES")) {
            int c[4];
            if (sscanf(e, "%d,%d,%d,%d", &c[0], &c[1], &c[2], &c[3]) == 4) for (int i = 0; i < 4; i++) party_costumes[i] = c[i];
        }
        // Tests: MPU_LAB_PARTY=<chr0>,<chr1>,<chr2>,<chr3> (MP3's numbers) plays those characters, all COM.
        if (const char* e = std::getenv("MPU_LAB_PARTY")) {
            int c[4];
            if (sscanf(e, "%d,%d,%d,%d", &c[0], &c[1], &c[2], &c[3]) == 4) {
                const bool human = std::getenv("MPU_LAB_HUMAN") != nullptr; // the first of them the test's own pad
                for (int i = 0; i < 4; i++) { party_players[i] = c[i] & 7; party_players[4 + i] = i == 0 && human ? 0 : 1; }
            }
        }
        if (const char* e = std::getenv("MPU_LAB_HUMANS")) for (int i = 0; i < 4; i++) party_players[4 + i] = i >= atoi(e); // tests: the first n are people
    }
    void lab_title_pick(int pick) {
        if (pick == 3001 || pick == 3002) { answer_title(pick); return; }
        if (pick >= 1000 && pick < 3000 && std::getenv("MPU_LAB_VIA_MENU")) { answer_title(3001); return; } // a minigame through its own page
        if (pick == 3004) { answer_title(3001); return; }        // the Minigames page's character chooser
        if (pick == 3003) {                                       // the Party page's (screenshots)
            static bool done = false;
            if (!done) { done = true; choose_party_character(1, 1); }
            return;
        }
        if ((pick == 3000 || pick == 3005) && std::getenv("MPU_LAB_BOARD")) party_board_index = atoi(std::getenv("MPU_LAB_BOARD")); // tests: the page on that board
        if (pick >= 3040 && pick < 3050) { // the same, on board n, the handicap open (screenshots)
            party_board_index = pick - 3040;
            party_stars[1] = 2;
            party_stars_open = true;
            pick = 3000;
        }
        if (pick == 3000 && std::getenv("MPU_LAB_DUELMAP")) { party_mode = 3; duel_map = std::atoi(std::getenv("MPU_LAB_DUELMAP")) % 6; }
        if (pick == 3000) { edit_title([]() { refresh_party(); show_page(1); }); return; } // the Party page only (screenshots)
        // 3010 + g / 3020 + g: the board select / the music's page, game g's (screenshots).
        if (pick >= 3010 && pick < 3015) { edit_title([pick]() { show_page(4); show_boards_of(pick - 3010); if (pick == 3013 && std::getenv("MPU_LAB_CONTROLS")) mp4_logo->focus(); }); return; }
        if (pick >= 3020 && pick < 3023) { edit_title([pick]() { show_page(5); show_music_of(pick - 3020); }); return; }
        if (pick == 3031) { static bool once = false; if (!once) edit_title([]() { show_page(6); }); once = true; return; }
        if (pick == 3032) { static bool once = false; if (!once && std::getenv("MPU_LAB_LOAD")) { edit_title([]() { build_load_list(); }); save_pick = std::atoi(std::getenv("MPU_LAB_LOAD")); once = true; answer_title(5000); return; } if (!once) edit_title([]() { build_load_list(); show_page(7); }); once = true; return; }
        if (pick == 5000) { saved = saves_found(); save_pick = 0; if (!saved.empty()) answer_title(5000); return; } // the newest saved party
        if (pick == 3030) return; // the title itself
        if (pick == 3056) { static bool once = false; if (!once && std::getenv("MPU_LAB_AGAIN") == nullptr) { lab_setenv("MPU_LAB_AGAIN"); mpu_restart(false); } once = true; return; } // tests: Restart Now
        if (pick == 3055) { static bool once = false; if (!once) edit_title([]() { launcher::roms_new = std::getenv("MPU_LAB_NOROMS") != nullptr; launcher::refresh_roms(""); show_page(14); }); if (!once && std::getenv("MPU_LAB_CHOOSE")) launcher::choose_there(3); once = true; return; }
        if (pick >= 3050 && pick < 3061) { // screenshots: a list of choices; the settings
            static bool once = false;
            if (once) return;
            once = true;
            if (pick == 3050) { edit_title([]() { refresh_party(); show_page(1); }); Choices c; for (int t : kTurns) c.push_back({ t, std::to_string(t) + " Turns" }); pick_one(party_turns_button, "TURNS", c, party_turns.load(), [](int v) { party_turns = v; }); }
            else if (pick == 3051) { edit_title([]() { refresh_party(); show_page(1); }); pick_costume(party_costume_buttons[0], 0, 2, [](int v) { party_costumes[0] = v; }); }
            else if (pick >= 3057) mpu_settings_lab(pick - 3057);
            else open_settings(pick == 3052 ? recompui::config::controls::id : pick == 3053 ? recompui::config::graphics::id : recompui::config::sound::id);
            return;
        }
        if (pick == 3071) { static bool once = false; if (!once) edit_title([]() { itempool::open(); }); once = true; return; } // the Custom Items (screenshots)
        if (pick == 3070) { static bool once = false; if (!once) edit_title([]() { custom::open(); }); once = true; return; } // the Custom list (screenshots)
        if (pick == 3039) { static bool once = false; if (!once) edit_title([]() { refresh_changes(); show_page(15); if (const char* e = std::getenv("MPU_LAB_TAB")) show_changes_of(atoi(e) % kChangesTabs); }); once = true; return; } // Board Changes (screenshots)
        if (pick == 3035) { static bool once = false; if (!once) edit_title([]() { show_page(11); }); once = true; return; }
        if (pick == 3038) { // a tournament's page with a kind out and the points button looked at (screenshots)
            static bool once = false;
            if (!once) { party_mode = 2; tour::types = 15; tour::points = 1; edit_title([]() { refresh_party(); show_page(1); tour::points_button->focus(); }); }
            once = true;
            return;
        }
        if (pick == 3037) { static bool once = false; if (!once) edit_title([]() { party_mode = 5; refresh_party(); board::open(); }); once = true; return; } // the speedrun's leaderboard
        if (pick == 3036) { static bool once = false; if (!once) { if (const char* e = std::getenv("MPU_LAB_CHOSEN")) for (const char* c = e; c[0] && c[1]; c += c[2] ? 3 : 2) { party_chooser_player = (c[0] - '0') & 3; party_chooser_from = 1; party_character_chosen((c[1] - '0') & 7); fprintf(stderr, "[ultimate-ui] chosen %d:%d %d:%d %d:%d %d:%d\n", party_players[0].load(), party_costumes[0].load(), party_players[1].load(), party_costumes[1].load(), party_players[2].load(), party_costumes[2].load(), party_players[3].load(), party_costumes[3].load()); } party_mode = std::getenv("MPU_LAB_MODE") ? std::atoi(std::getenv("MPU_LAB_MODE")) : 2; edit_title([]() { refresh_party(); show_page(1); }); } once = true; return; }
        if (pick == 3037) { static bool once = false; if (!once) edit_title([]() { tour::open_pool(); }); once = true; return; }
        if (pick == 6000) { lab_party(0); if (party_mode.load() < 4) party_mode = 2; answer_title(6000); return; } // a tournament (MPU_LAB_TOUR)
        if (pick == 3005) { edit_title([]() { refresh_party(); show_page(2); }); return; } // Debug Tests (screenshots)
        lab_party(pick);
        answer_title(4000);
    }
}

// mpu_ui_music(): the menu's song (0 none). Tests: MPU_LAB_SONG=<n> it is that one.
extern "C" void mpu_ui_music(uint8_t* rdram, recomp_context* ctx) {
    static const char* const lab = std::getenv("MPU_LAB_SONG");
    if (mpu_online()) { _return<int32_t>(ctx, mpu_online_given().size() == kOnlineWords && (mpu_online_given()[tour::kFirst] == 1 || mpu_online_given()[tour::kFirst] == 2 || mpu_online_given()[tour::kFirst] == 4) ? 0x04 : 0); return; } // (each copy has its own choice of music: a tournament's is Mode Select)
    _return<int32_t>(ctx, lab ? atoi(lab) : shuffle::quiet ? 0 : song_now());
}

// s32 mpu_ui_song_over(s32 song, u32 rom, u32 size, s32 ended): the menu's song is playing (its file; ended: it has come to
// its end by itself). 1: shuffled, and it is time for the next, which mpu_ui_music gives from now on.
extern "C" void mpu_ui_song_over(uint8_t* rdram, recomp_context* ctx) {
    int over = 0;
    if (!mpu_online() && shuffle::on && int32_t(ctx->r4) == song_now()) {
        over = shuffle::over(int32_t(ctx->r4), uint32_t(ctx->r5), uint32_t(ctx->r6), int32_t(ctx->r7) != 0);
        if (over && title_ctx != ContextId::null() && page_now == 5) edit_title([]() { show_music_of(music_game); });
    }
    _return<int32_t>(ctx, over);
}

// mpu_ui_open(screen): shows one of Ultimate's screens (1 the board select); 0 forgets the board chosen (MP3's own
// party: its setup's map choice stands).
// Under the UI's lock: this is the game's thread, and the UI's own (RT64's present) walks the same elements as it draws.
extern std::recursive_mutex ui_state_mutex; // RecompFrontend's ui_state.cpp
static int online_polls = 0; // a match's title: its frames so far
extern "C" void mpu_ui_open(uint8_t* rdram, recomp_context* ctx) {
    std::lock_guard ui_lock{ ui_state_mutex };
    int screen = _arg<0, int32_t>(rdram, ctx);
    if (screen == 3 && mpu_online() && mpu_online_played()) mpu_online_leave(true); // the match's party is over: the title is this copy's own again
    if (mpu_online() && screen != 0) { // a match: no copy's own screens, the host's party starts by itself (mpu_ui_poll)
        online_polls = 0;
        answer = -1;
        return;
    }
    if (screen == 0) {
        mpu_wear({ -1, -1, -1, -1 }, { 0, 0, 0, 0 }); // MP3's own party: no costumes
        mp3_board = -1;
        return;
    }
    if (screen == 2) {
        if (mg_ctx == ContextId::null()) {
            build_minigame_select();
        } else {
            edit_mg([]() {
                for (int p = 0; p < 4; p++) {
                    mg_faces[p]->set_src(face_name(players[p].load()));
                    mg_costume_buttons[p]->set_text(costume_name(players[p].load() & 7, mg_costumes[p].load()));
                    mg_cpu_buttons[p]->set_text(players[4 + p].load() ? "COM" : "Player");
                    refresh_mg_level(p);
                }
                if (!status_text.empty()) mg_status->set_text(status_text);
            });
        }
        answer = -1;
        opened_at = std::chrono::steady_clock::now();
        show_context(mg_ctx, "");
        stats_line::follow();
        fprintf(stderr, "[ultimate-ui] minigame select open\n");
        return;
    }
    if (screen == 3) {
        if (title_ctx == ContextId::null()) {
            build_title();
        }
        for (ContextId left : { mg_ctx, board_ctx }) if (left != ContextId::null() && is_context_shown(left)) hide_context(left); // (Return to Main Menu from one of them)
        answer = -1;
        opened_at = std::chrono::steady_clock::now();
        if (!online::going) { }
        else if (std::string line; mpu_online_ended(line)) edit_title([&]() { online::match_over(line); show_page(9); });
        show_context(title_ctx, "");
        stats_line::follow();
        fprintf(stderr, "[ultimate-ui] title open\n");
        if (!mpu_minigames_here()) mpu_helpers_start();
        return;
    }
    if (screen != 1) {
        return;
    }
    if (board_ctx == ContextId::null()) {
        build_board_select();
    }
    answer = -1;
    opened_at = std::chrono::steady_clock::now();
    show_context(board_ctx, "");
    fprintf(stderr, "[ultimate-ui] board select open\n");
}

// The dice's seed (MP3's rnd_seed, which nothing else sets: from the title on a game had the same dice every time, and so
// had every match). In a match by the number the host drew for the added spaces, the same on every copy.
static void dice_seed(uint8_t* rdram, uint32_t n) {
    const gpr seed = (gpr)(int32_t)0x80097650;
    MEM_W(0, seed) = int32_t((uint32_t(MEM_W(0, seed)) ^ n) * 0x9E3779B1u + 0x3039u);
}

// mpu_ui_poll(): -1 while the screen is up, 0 left without a choice, else the choice (see the top).
extern "C" void mpu_ui_poll(uint8_t* rdram, recomp_context* ctx) {
    if (mpu_online()) {
        const auto& given = mpu_online_given();
        if (++online_polls == 30 && given.size() == kOnlineWords) {
            mp3_board = given[0] >= 100 ? given[0] - 100 : 0;
            dice_seed(rdram, uint32_t(given[kExtrasWord]) >> 7 & 0xFFFF);
            mpu_online_playing();
            _return<s32>(ctx, !mpu_online_save().empty() ? 5000 : given[tour::kFirst] == 1 || given[tour::kFirst] == 2 || given[tour::kFirst] == 4 ? 6000 : 4000);
        } else {
            _return<s32>(ctx, -1);
        }
        return;
    }
    if (title_ctx != ContextId::null()) {
        std::lock_guard ui_lock{ ui_state_mutex };
        online::frame();
        online::lab();
        if (online::going) { _return<s32>(ctx, -1); return; } // (the next flush starts the game over into the match)
    }
    int a = answer.load();
    if (a != -1) {
        answer = -1;
        static const char* const fixed = std::getenv("MPU_LAB_SPACES"); // tests: the same dice again
        dice_seed(rdram, fixed != nullptr ? uint32_t(std::atoi(fixed)) : std::random_device{}());
    }
    bool shown = (board_ctx != ContextId::null() && is_context_shown(board_ctx)) ||
                 (mg_ctx != ContextId::null() && is_context_shown(mg_ctx)) ||
                 (title_ctx != ContextId::null() && is_context_shown(title_ctx));
    if (a == -1 && !shown) {
        a = 0; // closed some other way (recompui's own back)
    }
    _return<s32>(ctx, a);
}

// The party mode's board, for survey.cpp's goto hook when the boards' overlay starts: the MP3 board chosen, or -1.
int mpu_ui_board_override() {
    return mp3_board.load();
}

// mpu_ui_players(s32 io[8], s32 set): the minigame select's players (characters 0..7, then 1 COM): set 1 gives them to
// the screen (before it opens), 0 reads what it shows.
extern "C" void mpu_ui_players(uint8_t* rdram, recomp_context* ctx) {
    gpr io = (gpr)(int32_t)ctx->r4;
    int set = _arg<1, int32_t>(rdram, ctx);
    menu_read();
    if (set && menu_kept) return; // (the ones kept from the last time, instead of the game's first ones)
    if (!set) {
        std::atomic<int> costumes[4];
        for (int p = 0; p < 4; p++) costumes[p] = worn(players[p].load(), mg_costumes[p].load());
        wear(players, costumes);
    }
    for (int i = 0; i < 8; i++) {
        if (set) {
            players[i] = (int32_t)MEM_W(i * 4, io) & (i < 4 ? 7 : 1);
        } else {
            MEM_W(i * 4, io) = players[i].load() | (i >= 4 ? mg_levels[i - 4].load() << 4 : 0); // (a computer's level with it)
        }
    }
}

// mpu_ui_status(const char* text): the minigame select's line under its title (the last result), from the game's RDRAM.
extern "C" void mpu_ui_status(uint8_t* rdram, recomp_context* ctx) {
    gpr text = (gpr)(int32_t)ctx->r4;
    std::string s;
    for (int i = 0; i < 80; i++) {
        char c = (char)MEM_B(i, text);
        if (c == 0) break;
        s += c;
    }
    status_text = s;
}

// The escape menu's "Main Menu" button (game/config.cpp) asks; the game takes it at the start of its next frame
// (mpu_reset_take, from patches/frame_facts.c) and goes back to the title.
static std::atomic_bool reset_requested = false;
void mpu_request_reset() {
    reset_requested = true;
}
bool mpu_reset_asked() { return reset_requested; } // ultimate_handoff.cpp
extern "C" void mpu_reset_take(uint8_t* rdram, recomp_context* ctx) {
    // Tests: MPU_TEST_RESET_FRAME=<n> asks once on game frame n (the button can't be pressed off-screen).
    static long frames = 0;
    static long test_frame = [] { const char* e = std::getenv("MPU_TEST_RESET_FRAME"); return e ? std::atol(e) : -1L; }();
    if (++frames == test_frame || mpu_lab_again(frames)) reset_requested = true;
    static const long text_frame = [] { const char* e = std::getenv("MPU_LAB_TEXTOPEN"); return e ? std::atol(e) : -1L; }();
    if (frames == text_frame) MEM_B(0, (gpr)(int32_t)0x800A2150) = 1; // tests: the text windows as a scene that never closed them leaves them
    static const long menu_frame = [] { const char* e = std::getenv("MPU_TEST_MENU_FRAME"); return e ? std::atol(e) : -1L; }();
    if (frames == menu_frame) recompui::config::open(); // tests: the escape menu's picture
    if (frames % 30 == 0) menu_keep();
    bool asked = reset_requested.exchange(false);
    static const char* const goes = std::getenv("MPU_LAB_MATCH_LEAVE"); // tests: leaves the match after so many frames
    static int in_match = 0;
    if (goes != nullptr && mpu_online() && ++in_match == std::atoi(goes)) asked = true;
    if (asked && mpu_online()) mpu_online_leave(false); // the player leaves the match: the others go back to the room
    ctx->r2 = asked ? 1 : 0;
}

// mpu_ui_party(s32 out[35]): the party set up on the title screen: the board (1..14 Ultimate's MP2/MP1 boards, 100 + n
// MP3's board n), the turns, then each player's character (MP3's numbers), COM (1) or not, COM level (0..2), then the
// Debug Tests' test (0 none, 1 winner finish, 2 draw finish, 3 intro only), then whose duels (2, 3, else all), then
// whose minigames the wheel has (0 every game's, else 1..3), then 1 for MP1's own mushroom spaces; the last six the Custom list of minigames.
void mpu_online_party(int32_t v[kOnlineWords]) {
    if (online::words.size() >= size_t(kOnlineWords)) { std::copy_n(online::words.begin(), kOnlineWords, v); return; } // a room's
    if (const char* e = std::getenv("MPU_LAB_ONLINE")) lab_party(std::atoi(e)); // tests: a match from the environment (MPNET_HOST)
    int at = 0;
    v[at++] = all_boards()[party_board_index.load()].choice;
    v[at++] = party_turns.load();
    for (int i = 0; i < 12; i++) v[at++] = party_players[i].load();
    const int debug = party_debug.exchange(0);
    v[at++] = debug;
    if (debug == 4) v[1] = kDebugTurns[debug_turns.load()];
    v[at++] = party_duels.load();
    v[at++] = wheel_word();
    v[at++] = mushrooms_word();
    v[at++] = party_onep.load();
    for (int i = 0; i < 4; i++) v[at++] = stars_given(i);
    // (Tests are of computers alone and are to be seen: their minigames shown, nothing saved but where a test wants it.)
    const bool own = menu_keeps();
    for (int i = 0; i < 5; i++) v[at++] = i == 4 && (debug || !own) ? (std::getenv("MPU_LAB_SAVES") ? 0 : 2) : own ? game_opts[i].load() : i == 1 && std::getenv("MPU_LAB_HIDECOM") ? 1 : 0; // (a debug test is not saved)
    for (int i = 0; i < 4; i++) v[at++] = worn(party_players[i].load(), party_costumes[i].load());
    const DebugEvent* ev = debug_event_now(v[0]);
    const char* test = std::getenv("MPU_LAB_EVENT"); // tests: the space itself
    v[at++] = debug == 4;
    v[at++] = debug_bomb.load() ? 21 : kDebugSpaces[debug_space.load()].type;
    v[at++] = (debug_duels.load() ? 1 : 0) | (debug_star.load() ? 4 << debug_star.load() : 0) | debug_bowser.load() << 12 | (debug_walk.load() ? 1024 : 0) | (debug_walk.load() == 2 ? 2048 : 0) | debug_item.load() << 16 | debug_hidden.load() << 25 | (std::getenv("MPU_LAB_BABY") ? 1 << 28 : 0) | (std::getenv("MPU_LAB_POOR") ? 1 << 29 : 0) | 64; // (64: no opening, no dice for the order, straight to the first turn)
    v[at++] = ev ? ev->space + 1 : test ? std::atoi(test) + 1 : 0;
    if (party_mode.load() == 5 && std::getenv("MPU_LAB_PARTY") == nullptr) for (int i = 0; i < 4; i++) v[6 + i] = i > 0, v[10 + i] = 1;
    tour::write_words(v, party_mode.load(), 1, nullptr);
    if (party_mode.load() == 3) v[tour::kFirst + 1] = duel_map.load();
    if (party_mode.load() == 0) custom_words(v);
    if (const char* e = std::getenv("MPU_LAB_EXTRAS")) { party_bonus_off = std::atoi(e) & 1; party_guys = (std::atoi(e) >> 1 & 3) == 3 ? 0 : std::max(std::atoi(e) >> 1 & 3, 1); party_bowsers = std::min(std::atoi(e) >> 3 & 3, 2); party_bowser_kind = std::min(std::atoi(e) >> 5 & 3, 2);
        party_new_mushrooms = std::min(std::atoi(e) >> 7 & 3, 2); party_new_minis = std::min(std::atoi(e) >> 9 & 3, 2); party_battles = std::atoi(e) >> 13 & 1 ? 0 : std::atoi(e) >> 11 & 1 ? 1 : 2; party_item_onep = std::atoi(e) >> 12 & 1; party_mazes = std::atoi(e) >> 14 & 1; } // tests (from bit 7 on not the word's own places)
    if (std::getenv("MPU_LAB_EXTRAS")) { party_guys2 = party_guys.load(); party_new_mushrooms3 = party_new_mushrooms.load(); party_new_minis3 = party_new_minis.load(); }
    v[kExtrasWord] = extras_word(true);
    v[kOnlineWords - 1] = speeds_word();
}

// The board's speeds: this copy's Game Options, or in a match the host's.
static int speeds_now() {
    if (mpu_online()) return mpu_online_given().size() == kOnlineWords ? mpu_online_given()[kOnlineWords - 1] : 0;
    return speeds_word();
}
// s32 mpu_walk_fastest(void): patches/board_walk.c's.
extern "C" void mpu_walk_fastest(uint8_t* rdram, recomp_context* ctx) {
    static const bool say = std::getenv("MPU_LAB_STEPS") != nullptr; // tests: when each step of a walk begins
    if (say) fprintf(stderr, "[step] %d %lld ms\n", speeds_now(), (long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    _return<int32_t>(ctx, speeds_now() & 1);
}
// us.toml's hooks where the map's view sets the camera's speed.
extern "C" float mpu_map_speed(void) {
    static const float times[4] = { 1.0f, 1.5f, 2.0f, 2.0f };
    return times[speeds_now() >> 1 & 3];
}

extern "C" void mpu_ui_party(uint8_t* rdram, recomp_context* ctx) {
    gpr out = (gpr)(int32_t)ctx->r4;
    int32_t v[kOnlineWords];
    if (mpu_online() && mpu_online_given().size() == kOnlineWords) std::copy_n(mpu_online_given().begin(), kOnlineWords, v);
    else mpu_online_party(v);
    std::atomic<int> chars[4], costumes[4];
    for (int i = 0; i < 4; i++) { chars[i] = v[2 + i] & 7; costumes[i] = v[28 + i] & 7; }
    // The controllers as patches/ultimate_menu.c gives them out: in a match and in the minigames each place's own, else the
    // people the first ones, the computers the rest.
    int pads[4] = { 0, 1, 2, 3 };
    if (!mpu_online() && v[tour::kFirst] == 0) {
        int people = 0, pad = 0, coms = 0;
        for (int i = 0; i < 4; i++) people += v[6 + i] ? 0 : 1;
        for (int i = 0; i < 4; i++) pads[i] = v[6 + i] ? people + coms++ : pad++;
    }
    wear(chars, costumes, pads);
    for (int i = 0; i < 28; i++) MEM_W(i * 4, out) = v[i];
    MEM_W(28 * 4, out) = v[kExtrasWord];
    for (int k = 0; k < 6; k++) MEM_W((29 + k) * 4, out) = v[41 + k];
    mpu_debug_set(v[32] != 0, v[33], v[34], v[35]);
    save_now.clear(); // a party of its own
}
// s32 mpu_tour_get(s32 out[11]): the tournament's or Free Play's words (patches/ultimate_tour.h): the mode, rounds, who
// picks, the points, the host's places, the pool. 0: a party.
extern "C" void mpu_tour_get(uint8_t* rdram, recomp_context* ctx) {
    const gpr out = (gpr)(int32_t)ctx->r4;
    std::vector<int32_t> v(kOnlineWords);
    if (mpu_online() && mpu_online_given().size() == kOnlineWords) v = mpu_online_given();
    else mpu_online_party(v.data());
    std::lock_guard ui_lock{ ui_state_mutex };
    tour::table = v;
    for (int i = 0; i < 5 + tour::kPoolWords; i++) MEM_W(i * 4, out) = v[tour::kFirst + i];
    ctx->r2 = v[tour::kFirst] != 0;
}
#include "ultimate_names.inl"
// s32 mpu_ui_skip_rules(): the minigames' pages' Skip Instructions; in a match the host's.
extern "C" void mpu_ui_skip_rules(uint8_t* rdram, recomp_context* ctx) {
    static const char* const test = std::getenv("MPU_LAB_SKIP");
    ctx->r2 = mpu_online() && mpu_online_given().size() == kOnlineWords ? mpu_online_given()[kExtrasWord] >> 30 & 1 : tour::running.load() == 5 ? 1 : test ? std::atoi(test) != 0 : skip_rules.load();
}
// void mpu_speedrun_send(void): B at the end of a speedrun.
extern "C" void mpu_speedrun_send(uint8_t* rdram, recomp_context* ctx) {
    std::lock_guard ui_lock{ ui_state_mutex };
    board::send_last();
}
// void mpu_run_frame(void): a game frame begins (the speedrun's clock).
extern "C" void mpu_run_frame(uint8_t* rdram, recomp_context* ctx) { run::frame(rdram); }
// s32 mpu_tour_click(void): what the mouse did on the speedrun's page of a minigame lost: 1 to 3 a button pressed, 4 to 6
// one pointed at, 0 nothing.
extern "C" void mpu_tour_click(uint8_t* rdram, recomp_context* ctx) { ctx->r2 = tour::clicked.exchange(0); }
// mpu_speedrun_computers(s32 chr[4], const s32 cpu[4]): the speedrun's computers for its next minigame: three characters
// at random, no two alike and none the person's, each in an outfit at random (Waluigi and Daisy have theirs with their
// costumes' mod). The person's stay. Only the speedrun, which is played offline, asks.
extern "C" void mpu_speedrun_computers(uint8_t* rdram, recomp_context* ctx) {
    const gpr chr = (gpr)(int32_t)ctx->r4, cpu = (gpr)(int32_t)ctx->r5;
    static std::mt19937 dice{ std::random_device{}() };
    std::atomic<int> chars[4], costumes[4];
    unsigned taken = 0;
    for (int i = 0; i < 4; i++) if (!MEM_W(i * 4, cpu)) {
        chars[i] = MEM_W(i * 4, chr) & 7;
        costumes[i] = worn(party_players[i].load(), party_costumes[i].load());
        taken |= 1u << chars[i].load();
    }
    for (int i = 0; i < 4; i++) if (MEM_W(i * 4, cpu)) {
        int c;
        do c = int(dice() % 8); while (taken >> c & 1);
        taken |= 1u << c;
        chars[i] = c;
        costumes[i] = worn(c, int(dice() % 6));
        MEM_W(i * 4, chr) = c;
    }
    wear(chars, costumes);
    fprintf(stderr, "[ultimate-ui] speedrun: %d/%d %d/%d %d/%d %d/%d\n", chars[0].load(), costumes[0].load(), chars[1].load(), costumes[1].load(),
            chars[2].load(), costumes[2].load(), chars[3].load(), costumes[3].load());
}
// mpu_tour_view(const s32 v[35]): what the table shows now (tour_show).
extern "C" void mpu_tour_view(uint8_t* rdram, recomp_context* ctx) {
    const gpr in = (gpr)(int32_t)ctx->r4;
    std::vector<int32_t> v(29 + tour::kPoolWords);
    for (size_t i = 0; i < v.size(); i++) v[i] = (int32_t)MEM_W(i * 4, in);
    if (v[0] != 0 && v[0] != 2 && v == tour::shown) return;
    std::lock_guard ui_lock{ ui_state_mutex };
    tour::show(v);
}
void mpu_online_left(bool over) { if (!over) online::back_code.clear(); } // (who leaves is not taken back to the room)
std::vector<uint8_t> mpu_online_own_save() { return online::save; }
// s32 mpu_online_seats(s32 com[4]): 1 in a match, and which players are the computer's there (their controllers are the
// places': the match's pads come by place).
extern "C" void mpu_online_seats(uint8_t* rdram, recomp_context* ctx) {
    const gpr out = (gpr)(int32_t)ctx->r4;
    const auto& given = mpu_online_given();
    ctx->r2 = 0;
    if (!mpu_online() || given.size() != kOnlineWords) return;
    for (int i = 0; i < 4; i++) MEM_W(i * 4, out) = mpu_online_computer(i) ? 1 : 0;
    ctx->r2 = 1;
}
// s32 mpu_online_places(s32 com[4]): 1 when a player went or the host changed the places since the last call, and whose
// places are the computer's now.
extern "C" void mpu_online_places(uint8_t* rdram, recomp_context* ctx) {
    ctx->r2 = 0;
    if (!mpu_online() || !mpu_online_places_changed()) return;
    const gpr out = (gpr)(int32_t)ctx->r4;
    for (int i = 0; i < 4; i++) MEM_W(i * 4, out) = mpu_online_computer(i) ? 1 : 0;
    ctx->r2 = 1;
}

// s32 mpu_save(s32 op, void* data, s32 size): 0 writes the party played to its file, 1 reads the one chosen on the Load
// Game page. 1 when done.
extern "C" void mpu_save(uint8_t* rdram, recomp_context* ctx) {
    const gpr data = (gpr)(int32_t)ctx->r5;
    const size_t size = (uint32_t)ctx->r6;
    const int op = (int)ctx->r4;
    ctx->r2 = 0;
    if (op == 0) {
        std::vector<uint8_t> block(size);
        for (size_t i = 0; i < size; i++) block[i] = MEM_BU(i, data);
        const bool ours = !mpu_online() || mpu_online_host(); // (a match's party is the host's to keep)
        ctx->r2 = (ours && save_write(block)) || mpu_online() ? 1 : 0; // (in a match every copy goes on alike)
        return;
    }
    if (mpu_online()) { // the saved party the host's room went on with
        const std::vector<uint8_t>& d = mpu_online_save();
        if (d.size() != kSaveHead + size) return;
        for (size_t i = 0; i < size; i++) MEM_B(i, data) = (int8_t)d[kSaveHead + i];
        int chrs[4], worn_by[4];
        for (int p = 0; p < 4; p++) chrs[p] = d[kSaveHead + 32 + 0x68 + p * 0x38 + 3] & 7, worn_by[p] = d[8 + p] % 6;
        mpu_wear(chrs, worn_by);
        mpu_debug_set(false, 0, 0, 0);
        ctx->r2 = 1;
        return;
    }
    const int pick = save_pick.load();
    if (pick < 0 || pick >= int(saved.size()) || saved[pick].data.size() != kSaveHead + size) return;
    const SavedParty& s = saved[pick];
    for (size_t i = 0; i < size; i++) MEM_B(i, data) = (int8_t)s.data[kSaveHead + i];
    int chrs[4], worn_by[4], pads[4];
    for (int p = 0; p < 4; p++) chrs[p] = save_block(s)[32 + 0x68 + p * 0x38 + 3] & 7, worn_by[p] = s.data[8 + p] % 6, pads[p] = save_block(s)[32 + 0x68 + p * 0x38 + 2] & 3;
    mpu_wear(chrs, worn_by, pads);
    save_now = s.file.filename().string(); // it goes on in the same file
    mpu_debug_set(false, 0, 0, 0);
    ctx->r2 = 1;
}

#include "ultimate_places.inl"

// The start page, on RecompFrontend's (main.cpp's on_launcher_init).
void mpu_launcher(recompui::LauncherMenu* menu, const std::u8string& game_id, const std::string& mod_id, bool starting) {
    launcher::game_id = game_id;
    launcher::mod_id = mod_id;
    launcher::build(menu, starting);
}
