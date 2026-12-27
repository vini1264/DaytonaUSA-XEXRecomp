// The keys in the RECOMP SETTINGS menu: a page for the race's, one for the menus'

#include <map>
#include <string>
#include <vector>

#include "app/app.h"
#include "game/keyboard.h"

namespace keyboard {

namespace {

using recomp_settings::Capitalized;
using recomp_settings::Row;

int g_slot = 0;            // the key of the selected row that Enter changes
bool g_waiting = false;
bool g_restoring = false;  // Enter once more restores the keys

std::vector<size_t> ActionsOf(Layout layout) {
    std::vector<size_t> list;
    for (size_t i = 0; i < Actions().size(); i++)
        if (Actions()[i].layout == layout) list.push_back(i);
    return list;
}

std::string ShortLabel(uint8_t vk) {
    static const std::map<std::string, const char*> kShort = {
        {"LEFT SHIFT", "L SHIFT"}, {"RIGHT SHIFT", "R SHIFT"}, {"LEFT CTRL", "L CTRL"}, {"RIGHT CTRL", "R CTRL"}};
    std::string label = vk ? KeyLabel(vk) : "-";
    auto it = kShort.find(label);
    return Capitalized(it == kShort.end() ? label : it->second);
}

std::string Keys(size_t action, bool selected) {
    if (selected && g_waiting) return "Press a key";
    std::string text;
    for (int slot = 0; slot < kSlots; slot++) {
        if (!selected && slot && !Key(action, slot)) continue;
        std::string key = ShortLabel(Key(action, slot));
        if (slot) text += " / ";
        text += selected && slot == g_slot ? "[" + key + "]" : key;
    }
    return text;
}

std::vector<Row> Rows(Layout layout, size_t selected) {
    const char* hint = g_waiting ? "Press a key. Delete: none. F10: cancel."
                                 : "Enter changes the key in [ ]. Left and Right pick it.";
    std::vector<Row> rows;
    for (size_t action : ActionsOf(layout)) {
        bool on = rows.size() == selected;
        rows.push_back({Capitalized(Actions()[action].label), Keys(action, on), hint, !g_waiting});
    }
    if (selected != rows.size()) g_restoring = false;
    rows.push_back({"Restore Defaults", g_restoring ? "Press again" : "",
                    "Set the keys of the race and the menus back to the defaults.", false});
    return rows;
}

void Step(size_t, int) { g_slot = (g_slot + 1) % kSlots; }

bool Enter(Layout layout, size_t row) {
    std::vector<size_t> actions = ActionsOf(layout);
    if (row < actions.size()) {
        StartCapture(actions[row], g_slot);
        g_waiting = true;
        return false;
    }
    if (g_restoring) {
        RestoreKeys();
        app::Save();
    }
    g_restoring = !g_restoring;
    return false;
}

void Leave() {
    if (g_waiting) CancelCapture();
    g_waiting = false;
    g_restoring = false;
}

bool Waiting() {
    g_waiting = g_waiting && Capturing();
    if (g_waiting) KeepCapturing();
    return g_waiting;
}

}  // namespace

const recomp_settings::Page kRacePage = {
    "KEYBOARD: RACE", "Keyboard: Race", "Change the keys used in a race.",
    [](size_t selected) { return Rows(Layout::Race, selected); }, Step,
    [](size_t row) { return Enter(Layout::Race, row); }, Leave, Waiting};

const recomp_settings::Page kMenuPage = {
    "KEYBOARD: MENUS", "Keyboard: Menus", "Change the keys used in the menus.",
    [](size_t selected) { return Rows(Layout::Menu, selected); }, Step,
    [](size_t row) { return Enter(Layout::Menu, row); }, Leave, Waiting};

}  // namespace keyboard
