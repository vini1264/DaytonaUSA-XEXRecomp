// KEYBOARD in the F10 panel, and the wait for a new key it shares with the RECOMP SETTINGS menu

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <atomic>
#include <mutex>

#include <imgui.h>

#include "app/app.h"
#include "app/panel.h"
#include "game/keyboard.h"

namespace keyboard {

namespace {

namespace panel = app::panel;

// under UiLock
std::atomic<int> g_action = -1;  // waiting for its new key
int g_slot = 0;
int g_drawn = 0;    // the frame the wait was last on screen
WPARAM g_taken = 0;  // the key just bound, ImGui hears nothing of it until it is let go

constexpr int kFramesUnseen = 4;  // the renderer can draw a few between two of the game's

// closing the panel or leaving the tab ends it
bool Waiting() { return g_action >= 0 && ImGui::GetFrameCount() - g_drawn <= kFramesUnseen; }

void DrawKey(size_t action, int slot, ImVec2 size) {
    bool waiting = g_action == int(action) && g_slot == slot;
    std::string text = waiting ? "PRESS A KEY" : KeyLabel(Key(action, slot));
    if (text.empty()) text = "-";
    const panel::Colors& c = panel::GetColors();
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    ImVec2 from = ImGui::GetCursorScreenPos();
    ImVec2 to(from.x + size.x, from.y + size.y);
    draw.AddRectFilled(from, to, ImGui::GetColorU32(waiting ? c.button_hovered : c.button));
    ImGui::PushID(slot);
    if (ImGui::Selectable("##key", false, ImGuiSelectableFlags_None, size)) {
        StartCapture(action, slot);
    }
    bool focused = panel::ItemFocused();
    if (focused && !waiting) draw.AddRectFilled(from, to, ImGui::GetColorU32(c.selected));
    ImVec2 wide = ImGui::CalcTextSize(text.c_str());
    draw.AddText(ImVec2(from.x + (size.x - wide.x) * 0.5f, from.y + (size.y - wide.y) * 0.5f),
                 ImGui::GetColorU32(panel::TextOn(focused || ImGui::IsItemHovered())), text.c_str());
    ImGui::PopID();
}

void DrawAction(size_t action) {
    panel::RowBox box = panel::MeasureRow();
    float gap = ImGui::GetStyle().ItemSpacing.x;
    ImVec2 size((box.block_w - gap) / kSlots, box.row_h);
    ImGui::PushID(int(action));
    panel::RowLabel(box, Actions()[action].label);
    for (int slot = 0; slot < kSlots; slot++) {
        float x = box.row_x + box.row_w - box.block_w + float(slot) * (size.x + gap);
        ImGui::SetCursorPos(ImVec2(x, box.row_y));
        DrawKey(action, slot, size);
    }
    ImGui::PopID();
    panel::EndRow(box);
}

void Draw() {
    if (!Waiting()) g_action = -1;
    g_drawn = ImGui::GetFrameCount();
    for (Layout layout : {Layout::Race, Layout::Menu}) {
        panel::Section(layout == Layout::Race ? "IN A RACE" : "IN THE MENUS");
        for (size_t i = 0; i < Actions().size(); i++)
            if (Actions()[i].layout == layout) DrawAction(i);
    }
    panel::SetHint(g_action >= 0 ? "Press a key. Delete: none, F10: cancel" : "Pick a key to change it");
}

void Restore() {
    RestoreKeys();
    app::Save();
}

// the runtime's own, and Windows'
bool Reserved(WPARAM vk) {
    return vk == VK_F3 || vk == VK_F4 || vk == VK_LWIN || vk == VK_RWIN || vk == VK_SNAPSHOT || vk >= VK_PROCESSKEY;
}

// messages don't say which Shift or Ctrl
uint8_t Sided(WPARAM vk, LPARAM lp) {
    if (vk == VK_SHIFT) return uint8_t(MapVirtualKeyW((lp >> 16) & 0xFF, MAPVK_VSC_TO_VK_EX));
    if (vk == VK_CONTROL) return lp & (1 << 24) ? VK_RCONTROL : VK_LCONTROL;
    return uint8_t(vk);
}

}  // namespace

void StartCapture(size_t action, int slot) {
    std::lock_guard lock(app::UiLock());
    g_action = int(action);
    g_slot = slot;
    g_drawn = ImGui::GetFrameCount();
}

bool Capturing() {
    if (g_action < 0) return false;
    std::lock_guard lock(app::UiLock());
    return Waiting();
}

void KeepCapturing() {
    std::lock_guard lock(app::UiLock());
    g_drawn = ImGui::GetFrameCount();
}

void CancelCapture() { g_action = -1; }

void AddTab() { panel::AddTab({"KEYBOARD", Draw, Restore}); }

bool Message(uint32_t msg, uintptr_t wp, intptr_t lp) {
    bool down = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
    bool up = msg == WM_KEYUP || msg == WM_SYSKEYUP;
    if (!down && !up) return false;
    std::lock_guard lock(app::UiLock());
    if (!ImGui::GetCurrentContext()) return false;
    bool repeat = down && (lp & (1 << 30));
    if (wp == g_taken && !repeat) g_taken = 0;
    if (up) return false;
    bool taken = g_taken && wp == g_taken;
    if (!taken && !Waiting()) return false;
    bool alt = wp == VK_MENU || (lp & (1 << 29));
    if (alt) return false;
    ImGui::GetIO().ClearEventsQueue();  // it would move the focus or pick the row
    if (taken || repeat || Reserved(wp)) return true;
    g_taken = wp;
    if (wp != VK_F10) {
        Bind(size_t(g_action), g_slot, wp == VK_DELETE ? uint8_t(0) : Sided(wp, lp));
        app::Save();
    }
    g_action = -1;
    return true;
}

}  // namespace keyboard
