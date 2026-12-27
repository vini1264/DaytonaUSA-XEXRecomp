// Which key does what, kept in settings.toml under [keyboard]

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <string_view>

#include <toml++/toml.hpp>

#include "core/input.h"
#include "game/keyboard.h"

namespace keyboard {

namespace {

constexpr Action kActions[] = {
    {"steer_left", "STEER LEFT", Layout::Race, Control::Left, 0, {VK_LEFT, 'A'}},
    {"steer_right", "STEER RIGHT", Layout::Race, Control::Right, 0, {VK_RIGHT, 'D'}},
    {"accelerate", "ACCELERATE", Layout::Race, Control::Accelerate, 0, {VK_UP, 'W'}},
    {"brake", "BRAKE", Layout::Race, Control::Brake, 0, {VK_DOWN, 'S'}},
    {"shift_down", "SHIFT DOWN", Layout::Race, Control::Button, input::kLeftShoulder, {'Q'}},
    {"shift_up", "SHIFT UP", Layout::Race, Control::Button, input::kRightShoulder, {'E'}},
    {"gear_1", "GEAR 1 (X)", Layout::Race, Control::Button, input::kX, {'Z'}},
    {"gear_2", "GEAR 2 (A)", Layout::Race, Control::Button, input::kA, {'X', VK_RETURN}},
    {"gear_3", "GEAR 3 (Y)", Layout::Race, Control::Button, input::kY, {'C'}},
    {"gear_4", "GEAR 4 (B)", Layout::Race, Control::Button, input::kB, {'V'}},
    {"camera_1", "CAMERA 1 (FRONT)", Layout::Race, Control::Button, input::kDpadUp, {'1'}},
    {"camera_2", "CAMERA 2 (INSIDE)", Layout::Race, Control::Button, input::kDpadDown, {'2'}},
    {"camera_3", "CAMERA 3 (BACK)", Layout::Race, Control::Button, input::kDpadLeft, {'3'}},
    {"camera_4", "CAMERA 4 (FAR)", Layout::Race, Control::Button, input::kDpadRight, {'4'}},
    {"pause", "PAUSE", Layout::Race, Control::Button, input::kStart, {VK_ESCAPE, 'P'}},
    {"special", "SPECIAL (BACK)", Layout::Race, Control::Button, input::kBack, {VK_TAB}},

    {"menu_up", "UP", Layout::Menu, Control::Button, input::kDpadUp, {VK_UP, 'W'}},
    {"menu_down", "DOWN", Layout::Menu, Control::Button, input::kDpadDown, {VK_DOWN, 'S'}},
    {"menu_left", "LEFT", Layout::Menu, Control::Button, input::kDpadLeft, {VK_LEFT, 'A'}},
    {"menu_right", "RIGHT", Layout::Menu, Control::Button, input::kDpadRight, {VK_RIGHT, 'D'}},
    {"menu_confirm", "CONFIRM (A)", Layout::Menu, Control::Button, input::kA, {VK_RETURN, VK_SPACE}},
    {"menu_back", "GO BACK (B)", Layout::Menu, Control::Button, input::kB, {VK_ESCAPE, VK_BACK}},
    {"menu_x", "X BUTTON", Layout::Menu, Control::Button, input::kX, {'X'}},
    {"menu_y", "Y BUTTON", Layout::Menu, Control::Button, input::kY, {'Y'}},
    {"menu_lb", "LB BUTTON", Layout::Menu, Control::Button, input::kLeftShoulder, {'Q'}},
    {"menu_rb", "RB BUTTON", Layout::Menu, Control::Button, input::kRightShoulder, {'E'}},
    {"menu_start", "START BUTTON", Layout::Menu, Control::Button, input::kStart, {'P'}},
    {"menu_select", "BACK BUTTON", Layout::Menu, Control::Button, input::kBack, {VK_TAB}},
};
constexpr size_t kCount = std::size(kActions);

struct Name {
    uint8_t vk;
    const char* text;
};
constexpr Name kNames[] = {
    {VK_UP, "UP"}, {VK_DOWN, "DOWN"}, {VK_LEFT, "LEFT"}, {VK_RIGHT, "RIGHT"},
    {VK_RETURN, "ENTER"}, {VK_SPACE, "SPACE"}, {VK_ESCAPE, "ESC"}, {VK_BACK, "BACKSPACE"}, {VK_TAB, "TAB"},
    {VK_LSHIFT, "LEFT SHIFT"}, {VK_RSHIFT, "RIGHT SHIFT"}, {VK_LCONTROL, "LEFT CTRL"}, {VK_RCONTROL, "RIGHT CTRL"},
    {VK_CAPITAL, "CAPS LOCK"}, {VK_INSERT, "INSERT"}, {VK_HOME, "HOME"}, {VK_END, "END"},
    {VK_PRIOR, "PAGE UP"}, {VK_NEXT, "PAGE DOWN"}, {VK_PAUSE, "PAUSE"}, {VK_CLEAR, "CLEAR"},
    {VK_NUMPAD0, "NUM 0"}, {VK_NUMPAD1, "NUM 1"}, {VK_NUMPAD2, "NUM 2"}, {VK_NUMPAD3, "NUM 3"},
    {VK_NUMPAD4, "NUM 4"}, {VK_NUMPAD5, "NUM 5"}, {VK_NUMPAD6, "NUM 6"}, {VK_NUMPAD7, "NUM 7"},
    {VK_NUMPAD8, "NUM 8"}, {VK_NUMPAD9, "NUM 9"}, {VK_MULTIPLY, "NUM *"}, {VK_ADD, "NUM +"},
    {VK_SUBTRACT, "NUM -"}, {VK_DECIMAL, "NUM ."}, {VK_DIVIDE, "NUM /"},
    {VK_F1, "F1"}, {VK_F2, "F2"}, {VK_F5, "F5"}, {VK_F6, "F6"}, {VK_F7, "F7"}, {VK_F8, "F8"}, {VK_F9, "F9"},
    {VK_F11, "F11"}, {VK_F12, "F12"},
};

std::atomic<uint8_t> g_keys[kCount][kSlots];

const bool g_ready = [] {
    RestoreKeys();
    return true;
}();

// the same on every keyboard layout, for the file
std::string KeyId(uint8_t vk) {
    if (!vk) return "";
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) return std::string(1, char(vk));
    for (const Name& n : kNames)
        if (n.vk == vk) return n.text;
    char code[8];
    std::snprintf(code, sizeof(code), "0x%02X", vk);
    return code;
}

// -1 for a name it doesn't know
int KeyFrom(std::string_view id) {
    for (int vk = 0; vk < 0x100; vk++)
        if (KeyId(uint8_t(vk)) == id) return vk;
    return -1;
}

}  // namespace

std::span<const Action> Actions() { return kActions; }

uint8_t Key(size_t action, int slot) { return g_keys[action][slot]; }

void Bind(size_t action, int slot, uint8_t vk) {
    uint8_t old = g_keys[action][slot];
    for (size_t i = 0; vk && i < kCount; i++) {
        if (kActions[i].layout != kActions[action].layout) continue;
        for (std::atomic<uint8_t>& key : g_keys[i])
            if (key == vk) key = old;
    }
    g_keys[action][slot] = vk;
}

void RestoreKeys() {
    for (size_t i = 0; i < kCount; i++)
        for (int slot = 0; slot < kSlots; slot++) g_keys[i][slot] = kActions[i].keys[slot];
}

std::string KeyLabel(uint8_t vk) {
    std::string id = KeyId(vk);
    if (!id.starts_with("0x")) return id;
    // punctuation, as the player's own keyboard has it
    uint32_t c = MapVirtualKeyW(vk, MAPVK_VK_TO_CHAR) & 0x7FFF;
    if (c <= ' ' || c > 0xFF) return id;
    if (c < 0x80) return std::string(1, char(c));
    return {char(0xC0 | (c >> 6)), char(0x80 | (c & 0x3F))};
}

void Load(const void* table) {
    const toml::table& t = *static_cast<const toml::table*>(table);
    for (size_t i = 0; i < kCount; i++) {
        for (int slot = 0; slot < kSlots; slot++) {
            auto id = t["keyboard"][kActions[i].name][size_t(slot)].value<std::string>();
            if (int vk = id ? KeyFrom(*id) : -1; vk >= 0) g_keys[i][slot] = uint8_t(vk);
        }
    }
}

void Save(void* table) {
    toml::table keys;
    for (size_t i = 0; i < kCount; i++) {
        toml::array slots;
        for (int slot = 0; slot < kSlots; slot++) slots.push_back(KeyId(Key(i, slot)));
        keys.insert(kActions[i].name, std::move(slots));
    }
    static_cast<toml::table*>(table)->insert_or_assign("keyboard", std::move(keys));
}

}  // namespace keyboard
