// RECOMP SETTINGS in the main menu: the game's Help & Options list and Settings page with rows of our own

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "app/app.h"
#include "app/panel.h"
#include "game/aspect_ratio.h"
#include "game/keyboard.h"
#include "game/recomp_settings.h"
#include "game/skip_intro.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

PPC_EXTERN_FUNC(sub_821F1CA0);         // is this the trial
PPC_EXTERN_FUNC(__imp__sub_821E8248);  // text by id
// TaskMenuMain
PPC_EXTERN_FUNC(__imp__sub_8219F338);  // opened
PPC_EXTERN_FUNC(__imp__sub_8219FAF0);  // a row picked
// Help & Options
PPC_EXTERN_FUNC(__imp__sub_8214D8A8);  // opens it (0, 1 from the pause menu, 1 on the first row)
PPC_EXTERN_FUNC(__imp__sub_8214D9B0);  // each frame
PPC_EXTERN_FUNC(__imp__sub_82151550);  // drawn: its title
// its list
PPC_EXTERN_FUNC(__imp__sub_8214DC58);  // opened
PPC_EXTERN_FUNC(__imp__sub_8214DE40);  // each frame
PPC_EXTERN_FUNC(__imp__sub_82151650);  // drawn
// its Settings page
PPC_EXTERN_FUNC(__imp__sub_8214E618);  // opened
PPC_EXTERN_FUNC(__imp__sub_8214E7F0);  // each frame
PPC_EXTERN_FUNC(__imp__sub_8214E908);  // closed: saves the game's settings
PPC_EXTERN_FUNC(__imp__sub_821520F0);  // drawn
PPC_EXTERN_FUNC(__imp__sub_8214EAC0);  // another row
PPC_EXTERN_FUNC(__imp__sub_8214EBB0);  // another value
PPC_EXTERN_FUNC(__imp__sub_8214ECB8);  // Enter
// what they are made with
PPC_EXTERN_FUNC(sub_821FE450);  // is a task still running
PPC_EXTERN_FUNC(sub_82163890);  // opens a window of a size
PPC_EXTERN_FUNC(sub_82163728);  // frees a window
PPC_EXTERN_FUNC(sub_82163818);  // frees the help line and button guide
PPC_EXTERN_FUNC(sub_82162F98);  // frees the arrows
PPC_EXTERN_FUNC(sub_821638F0);  // closes a window
PPC_EXTERN_FUNC(sub_821634B8);  // closes the help line and button guide
PPC_EXTERN_FUNC(sub_82163348);  // the sound of a move
PPC_EXTERN_FUNC(sub_8214A028);  // of a choice
PPC_EXTERN_FUNC(sub_82163370);  // of going back
PPC_EXTERN_FUNC(sub_821633B0);  // sets the help line
PPC_EXTERN_FUNC(sub_821633E8);  // sets the button guide
PPC_EXTERN_FUNC(sub_8214B520);  // the player pressing Back, -1 for none
PPC_EXTERN_FUNC(sub_8214ACA0);  // the player pressing any of these buttons

namespace {

namespace panel = app::panel;
using recomp_settings::Capitalized;
using recomp_settings::Page;
using recomp_settings::Row;
using kernel::R32;
using kernel::R8;
using kernel::W32;
using kernel::W8;

// TaskMenuMain
constexpr uint32_t kRow = 6;           // the trial's Unlock Full Game, hidden in the full game
constexpr uint32_t kHiddenRows = 914;  // a byte per row
constexpr uint32_t kOpenScreen = 924;

// every menu
constexpr uint32_t kSelected = 76;
constexpr uint32_t kValue = 80;
constexpr uint32_t kPicked = 84;
constexpr uint32_t kLastRow = 412;
constexpr uint32_t kLastValue = 420;

// Help & Options
constexpr uint32_t kState = 76;
constexpr uint32_t kListOpen = 0;
constexpr uint32_t kList = 80;
constexpr uint32_t kSettingsRow = 2;

// its list
constexpr uint32_t kListWindow = 428;
constexpr uint32_t kListHidden = 489;
constexpr uint32_t kListFirstRow = 500;

// its Settings page
constexpr uint32_t kPageValues = 428;
constexpr uint32_t kPageWindow = 468;
constexpr uint32_t kPageClosing = 528;
constexpr uint32_t kPageArrows = 544;
constexpr uint32_t kPageRows = 8;

constexpr uint32_t kWindowOfRows = 10;  // plus 2 to 8 rows
constexpr uint32_t kBackButton = 256;
constexpr uint32_t kBackEnterGuide = 3;

// text ids
constexpr uint32_t kMenuLabel = 216;
constexpr uint32_t kMenuHint = 81;
constexpr uint32_t kScreenTitle = 215;
constexpr uint32_t kListLabels = 415;
constexpr uint32_t kListHints = 131;
constexpr uint32_t kPageTitle = 424;
constexpr uint32_t kPageLabels[kPageRows] = {471, 449, 429, 434, 438, 442, 446, 493};  // each followed by its values
constexpr uint32_t kPageHints[kPageRows] = {140, 141, 143, 144, 145, 146, 147, 142};

// rows src adds to the panel's
struct OwnRow {
    const char* after;
    const char* label;
    const char* (*value)();
    void (*step)(int step);
};
constexpr OwnRow kOwnRows[] = {
    {"RESOLUTION", "ASPECT RATIO", aspect_ratio::Text, aspect_ratio::Step},
    {"PAUSE ON FOCUS LOSS", "SKIP INTRO", [] { return skip_intro::g_enabled ? "ON" : "OFF"; },
     [](int) {
         skip_intro::g_enabled = !skip_intro::g_enabled;
         app::Save();
     }},
};

struct RowText {
    const char* label;
    const char* hint;
};
// by the panel's label
const std::map<std::string_view, RowText> kRowTexts = {
    {"MONITOR", {"Monitor", "Choose the monitor the game is shown on."}},
    {"DISPLAY MODE", {"Display Mode", "Choose fullscreen, borderless or windowed."}},
    {"RESOLUTION", {"Resolution", "Set the output resolution."}},
    {"ASPECT RATIO", {"Aspect Ratio", "The shape of races. Menus stay at 16:9."}},
    {"RENDER RESOLUTION", {"Render Scale", "Set the resolution the game is drawn at."}},
    {"VERTICAL SYNC", {"Vertical Sync", "Prevent screen tearing."}},
    {"HDR OUTPUT", {"HDR Output", "Use HDR on a display that supports it."}},
    {"FPS COUNTER", {"FPS Counter", "Show the frame rate on the screen."}},
    {"COLOUR BLIND MODE", {"Colour Blind Mode", "Adjust the colours for colour blindness."}},
    {"RENDERER", {"Renderer", "Choose the graphics API."}},
    {"MSAA", {"MSAA", "Smooth the edges of the 3D models."}},
    {"ANISOTROPIC FILTERING", {"Anisotropic Filtering", "Sharpen textures seen at an angle."}},
    {"PAUSE ON FOCUS LOSS", {"Pause on Focus Loss", "Pause while another window is in use."}},
    {"SKIP INTRO", {"Skip Intro", "Go straight to the title. Used on the next start."}},
    {"ACHIEVEMENT NOTIFICATION", {"Achievement Notification", "Show a message for each achievement."}},
    {"LANGUAGE", {"Language", "Choose the language. Used on the next start."}},
    {"AUDIO OUTPUT", {"Audio Output", "Choose the speaker setup."}},
};

enum class Drawing { Game, List, Page };

bool g_row = false;
bool g_ours = false;  // Help & Options is open as RECOMP SETTINGS
uint32_t g_page = 0;
std::vector<Row> g_rows;
size_t g_first = 0;     // the row at the top, a page shows kPageRows of them
size_t g_selected = 0;
Drawing g_text = Drawing::Game;  // whose text ids are asked for

std::vector<panel::MenuRow> PanelRows(const char* heading) {
    std::vector<panel::MenuRow> rows;
    for (const panel::MenuRow& row : panel::MenuRows(heading)) {
        rows.push_back(row);
        for (const OwnRow& own : kOwnRows)
            if (std::string_view(row.label) == own.after) rows.push_back({own.label, own.value(), false});
    }
    return rows;
}

std::vector<Row> PanelTexts(const char* heading) {
    std::vector<Row> rows;
    for (const panel::MenuRow& row : PanelRows(heading)) {
        auto it = kRowTexts.find(row.label);
        RowText text = it == kRowTexts.end() ? RowText{row.label, ""} : it->second;
        if (panel::ChangesHeld()) text.hint = "Enter applies the changes, Back discards them.";
        rows.push_back({text.label, Capitalized(row.value), text.hint, !row.greyed});
    }
    return rows;
}

void StepPanelRow(const char* heading, size_t at, int step) {
    std::vector<panel::MenuRow> rows = PanelRows(heading);
    if (at >= rows.size()) return;
    for (const OwnRow& own : kOwnRows) {
        if (std::string_view(rows[at].label) != own.label) continue;
        own.step(step);
        return;
    }
    panel::StepMenuRow(rows[at].label, step);
}

bool ApplyPanel(size_t) {
    panel::ApplyChanges();
    return true;
}

const Page kDisplay = {
    "DISPLAY", "Display", "Adjust the window, resolution and frame.",
    [](size_t) { return PanelTexts("DISPLAY"); },
    [](size_t row, int step) { StepPanelRow("DISPLAY", row, step); }, ApplyPanel, panel::DropChanges, nullptr};
const Page kGraphics = {
    "GRAPHICS", "Graphics", "Adjust the renderer and image quality.",
    [](size_t) { return PanelTexts("GRAPHICS"); },
    [](size_t row, int step) { StepPanelRow("GRAPHICS", row, step); }, ApplyPanel, panel::DropChanges, nullptr};
const Page kGeneral = {
    "GENERAL", "General", "Adjust the sound, notifications and startup.",
    [](size_t) { return PanelTexts("GENERAL"); },
    [](size_t row, int step) { StepPanelRow("GENERAL", row, step); }, ApplyPanel, panel::DropChanges, nullptr};

const Page* const kPages[] = {&kDisplay, &kGraphics, &kGeneral, &keyboard::kRacePage, &keyboard::kMenuPage};
constexpr uint32_t kPageCount = uint32_t(std::size(kPages));

const Page& Open() { return *kPages[g_page]; }

// kept for good: menus hold on to the pointer
uint32_t GuestText(const std::string& text) {
    static std::map<std::string, uint32_t> made;
    auto [it, fresh] = made.try_emplace(text);
    if (fresh) {
        it->second = mem::AllocSystem(uint32_t(text.size() + 1));
        std::memcpy(kernel::HostPtr(it->second), text.c_str(), text.size() + 1);
    }
    return it->second;
}

// full-width letters, as the game writes; plain ones draw narrower
std::string Wide(std::string_view text) {
    std::string out;
    for (char c : text) {
        if (c <= ' ') {
            out += c;
            continue;
        }
        uint32_t code = 0xFF00 + uint32_t(c) - 0x20;
        out += {char(0xE0 | code >> 12), char(0x80 | (code >> 6 & 0x3F)), char(0x80 | (code & 0x3F))};
    }
    return out;
}

void ReadRows() { g_rows = Open().rows(g_selected); }

size_t RowsShown() { return std::min<size_t>(g_rows.size(), kPageRows); }

uint32_t ListText(uint32_t id) {
    if (id == kScreenTitle) return GuestText("RECOMP SETTINGS");
    for (uint32_t i = 0; i < kPageCount; i++) {
        if (id == kListLabels + i) return GuestText(Wide(kPages[i]->title));
        if (id == kListHints + i) return GuestText(Wide(kPages[i]->hint));
    }
    return 0;
}

uint32_t PageText(uint32_t id) {
    if (id == kPageTitle) {
        std::string title = Open().heading;
        if (g_rows.size() > kPageRows) title += "  " + std::to_string(g_selected + 1) + "/" + std::to_string(g_rows.size());
        return GuestText(title);
    }
    for (size_t i = 0; i < RowsShown(); i++) {
        const Row& row = g_rows[g_first + i];
        if (id == kPageLabels[i]) return GuestText(Wide(row.label));
        if (id == kPageLabels[i] + 1) return GuestText(Wide(row.value));
        if (id == kPageHints[i]) return GuestText(Wide(row.hint));
    }
    return 0;
}

uint32_t OurText(uint32_t id) {
    if (g_row && id == kMenuLabel) return GuestText("RECOMP SETTINGS");
    if (g_row && id == kMenuHint) return GuestText(Wide("Adjust the recompilation settings."));
    if (g_text == Drawing::List) return ListText(id);
    return g_text == Drawing::Page ? PageText(id) : 0;
}

void WithText(Drawing text, PPCFunc* function, PPCContext& ctx, uint8_t* base) {
    if (g_ours) g_text = text;
    function(ctx, base);
    g_text = Drawing::Game;
}

uint32_t Call(PPCFunc* function, PPCContext& ctx, uint8_t* base, uint32_t a, uint32_t b = 0, uint32_t c = 0) {
    ctx.r[3] = a;
    ctx.r[4] = b;
    ctx.r[5] = c;
    function(ctx, base);
    return uint32_t(ctx.r[3]);
}

// the game wrapped around the rows shown; the rest scroll in
void MoveRow(uint32_t page) {
    size_t rows = g_rows.size();
    size_t shown = RowsShown();
    bool down = R32(page + kSelected) == (g_selected - g_first + 1) % shown;
    g_selected = (g_selected + (down ? 1 : rows - 1)) % rows;
    g_first = std::clamp(g_first, g_selected + 1 - std::min(g_selected + 1, shown), g_selected);
    W32(page + kSelected, uint32_t(g_selected - g_first));
    ReadRows();
}

// the selected row's value stays the middle of three, so both ways step it
void ReadyRow(uint32_t page) {
    bool steps = g_selected < g_rows.size() && g_rows[g_selected].steps;
    W32(page + kValue, steps ? 1 : 0);
    W32(page + kLastValue, steps ? 2 : 0);
    W8(page + kPageArrows + 12, steps);
    W8(page + kPageArrows + 13, steps);
}

bool BackPressed(PPCContext& ctx, uint8_t* base) {
    return int32_t(Call(sub_8214B520, ctx, base, 0)) >= 0 ||
           int32_t(Call(sub_8214ACA0, ctx, base, kBackButton)) >= 0;
}

void ClosePage(PPCContext& ctx, uint8_t* base, uint32_t page) {
    Call(sub_821634B8, ctx, base, page);
    Call(sub_821638F0, ctx, base, page + kPageWindow);
    Call(sub_82162F98, ctx, base, page + kPageArrows);
    W8(page + kPageClosing, 1);
}

}  // namespace

std::string recomp_settings::Capitalized(const std::string& text) {
    static const std::map<std::string, const char*> kWords = {
        {"ON", "ON"}, {"OFF", "OFF"}, {"LB", "LB"}, {"RB", "RB"}, {"DIRECTX", "DirectX"}, {"PRIMARY", "Main"}};
    std::string out;
    for (size_t at = 0; at < text.size();) {
        size_t end = at;
        while (end < text.size() && text[end] >= 'A' && text[end] <= 'Z') end++;
        if (end == at) {
            out += text[at++];
            continue;
        }
        std::string word = text.substr(at, end - at);
        if (auto it = kWords.find(word); it != kWords.end()) word = it->second;
        else for (size_t i = 1; i < word.size(); i++) word[i] = char(std::tolower(word[i]));
        out += word;
        at = end;
    }
    return out;
}

PPC_FUNC(sub_821E8248) {
    if (uint32_t text = OurText(uint32_t(ctx.r[3]))) ctx.r[3] = text;
    else __imp__sub_821E8248(ctx, base);
}

PPC_FUNC(sub_8219F338) {
    uint32_t menu = uint32_t(ctx.r[3]);
    g_row = !uint8_t(Call(sub_821F1CA0, ctx, base, 0));
    ctx.r[3] = menu;
    __imp__sub_8219F338(ctx, base);
    if (g_row) W8(menu + kHiddenRows + kRow, 0);
}

PPC_FUNC(sub_8219FAF0) {
    uint32_t menu = uint32_t(ctx.r[3]);
    bool picked = g_row && !R32(menu + kOpenScreen) && R32(menu + kSelected) == kRow;
    __imp__sub_8219FAF0(ctx, base);
    if (!picked) return;
    g_ours = true;
    W32(menu + kOpenScreen, Call(__imp__sub_8214D8A8, ctx, base, 0, 1, 1));
}

PPC_FUNC(sub_8214D8A8) {
    g_ours = false;
    __imp__sub_8214D8A8(ctx, base);
}

// every row opens the Settings page
PPC_FUNC(sub_8214D9B0) {
    uint32_t screen = uint32_t(ctx.r[3]);
    uint32_t list = screen + kList;
    if (g_ours && R32(screen + kState) == kListOpen && !uint8_t(Call(sub_821FE450, ctx, base, list)) &&
        R8(list + kPicked) && R32(list + kSelected) < kPageCount) {
        g_page = R32(list + kSelected);
        W32(list + kListFirstRow, g_page);
        W32(list + kSelected, kSettingsRow);
    }
    ctx.r[3] = screen;
    __imp__sub_8214D9B0(ctx, base);
}

PPC_FUNC(sub_82151550) { WithText(Drawing::List, __imp__sub_82151550, ctx, base); }

PPC_FUNC(sub_8214DC58) {
    uint32_t list = uint32_t(ctx.r[3]);
    __imp__sub_8214DC58(ctx, base);
    if (!g_ours) return;
    W32(list + kLastRow, kPageCount - 1);
    for (uint32_t i = 0; i < kPageCount; i++) W8(list + kListHidden + i, 0);
    Call(sub_82163890, ctx, base, list + kListWindow, kWindowOfRows + kPageCount);
    ctx.r[3] = 1;
}

PPC_FUNC(sub_8214DE40) { WithText(Drawing::List, __imp__sub_8214DE40, ctx, base); }

PPC_FUNC(sub_82151650) { WithText(Drawing::List, __imp__sub_82151650, ctx, base); }

PPC_FUNC(sub_8214E618) {
    uint32_t page = uint32_t(ctx.r[3]);
    __imp__sub_8214E618(ctx, base);
    if (!g_ours) return;
    g_first = g_selected = 0;
    ReadRows();
    W32(page + kLastRow, uint32_t(RowsShown() - 1));
    for (uint32_t i = 0; i < kPageRows; i++) W32(page + kPageValues + i * 4, 0);
    ReadyRow(page);
    Call(sub_82163890, ctx, base, page + kPageWindow, uint32_t(kWindowOfRows + RowsShown()));
    ctx.r[3] = 1;
}

PPC_FUNC(sub_8214E7F0) {
    uint32_t page = uint32_t(ctx.r[3]);
    bool closing = R8(page + kPageClosing);
    bool waiting = g_ours && !closing && Open().waiting && Open().waiting();
    if (g_ours) ReadRows();
    if (waiting) W8(page + kPageClosing, 1);  // a closing page takes no buttons
    WithText(Drawing::Page, __imp__sub_8214E7F0, ctx, base);
    if (waiting) W8(page + kPageClosing, 0);
    if (!g_ours || R8(page + kPageClosing)) return;
    uint64_t result = ctx.r[3];
    if (waiting) {
        g_text = Drawing::Page;
        Call(sub_821633B0, ctx, base, page, kPageHints[g_selected - g_first]);
        g_text = Drawing::Game;
    }
    Call(sub_821633E8, ctx, base, page, kBackEnterGuide);
    if (BackPressed(ctx, base)) {
        Open().leave();
        Call(sub_82163370, ctx, base, page);
        if (!waiting) ClosePage(ctx, base, page);
    }
    ctx.r[3] = result;
}

PPC_FUNC(sub_8214ECB8) {
    if (!g_ours) {
        __imp__sub_8214ECB8(ctx, base);
        return;
    }
    uint32_t page = uint32_t(ctx.r[3]);
    bool done = Open().enter(g_selected);
    Call(sub_8214A028, ctx, base, 0);
    if (done) ClosePage(ctx, base, page);
}

PPC_FUNC(sub_8214E908) {
    if (!g_ours) {
        __imp__sub_8214E908(ctx, base);
        return;
    }
    uint32_t page = uint32_t(ctx.r[3]);
    Open().leave();
    Call(sub_82163818, ctx, base, page);
    Call(sub_82163728, ctx, base, page + kPageWindow);
    Call(sub_82162F98, ctx, base, page + kPageArrows);
    ctx.r[3] = 1;
}

PPC_FUNC(sub_821520F0) { WithText(Drawing::Page, __imp__sub_821520F0, ctx, base); }

PPC_FUNC(sub_8214EAC0) {
    if (!g_ours) {
        __imp__sub_8214EAC0(ctx, base);
        return;
    }
    uint32_t page = uint32_t(ctx.r[3]);
    uint32_t direction = uint32_t(ctx.r[4]);
    MoveRow(page);
    ReadyRow(page);
    Call(sub_82163348, ctx, base, page, direction);
    ctx.r[3] = 1;
}

PPC_FUNC(sub_8214EBB0) {
    if (!g_ours) {
        __imp__sub_8214EBB0(ctx, base);
        return;
    }
    uint32_t page = uint32_t(ctx.r[3]);
    int32_t step = int32_t(ctx.r[4]);
    Open().step(g_selected, step);
    ReadyRow(page);
    W32(page + kPageArrows + 16, uint32_t(step));  // the arrow that moves
    Call(sub_82163348, ctx, base, page, uint32_t(step));
    ctx.r[3] = 1;
}
