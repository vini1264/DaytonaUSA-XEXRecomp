// The keyboard as a controller, with one layout for driving and one for the menus

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <bitset>
#include <chrono>
#include <cmath>
#include <mutex>

#include "app/app.h"
#include "core/input.h"
#include "game/keyboard.h"
#include "xdk/hle.h"

namespace keyboard {

namespace {

constexpr uint32_t kGameState = 0x82B3AB1C;
constexpr uint32_t kSubState = 28;
constexpr uint32_t kRacing = 10;
constexpr uint32_t kTaskPause = 0x82B3C664;
constexpr uint32_t kPauseStep = 76;  // 0 while the race runs
constexpr uint32_t kPauseMenu = 3;

constexpr float kSteerSeconds = 0.25f;  // from straight to full lock
constexpr float kCentreSeconds = 0.12f;

enum class State { Menu, Pause, Race };

std::mutex g_lock;
State g_state = State::Menu;
std::bitset<256> g_stale;  // held since before the state changed
float g_steer = 0.0f;
std::chrono::steady_clock::time_point g_last;

bool Down(int vk) { return GetAsyncKeyState(vk) & 0x8000; }

// Alt+Enter, Alt+Tab and Alt+F4 are not the game's
bool Listening() { return GetForegroundWindow() == app::Window() && !Down(VK_MENU); }

State CurrentState() {
    if (kernel::R32(kGameState + kSubState) != kRacing) return State::Menu;
    uint32_t step = kernel::R32(kTaskPause + kPauseStep);
    return !step ? State::Race : step == kPauseMenu ? State::Pause : State::Menu;
}

// full lock at a tap would spin the car
int16_t Steer(float target) {
    auto now = std::chrono::steady_clock::now();
    float seconds = std::min(std::chrono::duration<float>(now - g_last).count(), 0.05f);
    g_last = now;
    if (g_steer * target < 0.0f) g_steer = 0.0f;
    float step = seconds / (target != 0.0f ? kSteerSeconds : kCentreSeconds);
    g_steer += std::clamp(target - g_steer, -step, step);
    return int16_t(std::lround(g_steer * 32767.0f));
}

}  // namespace

void Pad(int port, input::Pad& pad) {
    if (port != input::KeyboardPort() || !Listening()) return;
    bool capturing = Capturing();
    std::lock_guard lock(g_lock);
    if (capturing) {
        g_stale.set();  // the new key does nothing until it is let go
        return;
    }
    State state = CurrentState();
    if (state != g_state) {
        g_state = state;
        g_steer = 0.0f;
        g_stale.set();
    }
    Layout layout = state == State::Race ? Layout::Race : Layout::Menu;
    float steer = 0.0f;
    for (size_t i = 0; i < Actions().size(); i++) {
        const Action& action = Actions()[i];
        if (action.layout != layout) continue;
        bool held = false;
        bool fresh = false;
        for (int slot = 0; slot < kSlots; slot++) {
            uint8_t vk = Key(i, slot);
            if (!vk) continue;
            if (!Down(vk)) g_stale.reset(vk);
            else held = true, fresh |= !g_stale[vk];
        }
        switch (action.control) {
            case Control::Accelerate: if (held) pad.right_trigger = 255; break;
            case Control::Brake: if (held) pad.left_trigger = 255; break;
            case Control::Left: steer -= float(held); break;
            case Control::Right: steer += float(held); break;
            case Control::Button:
                // the pause menu ignores B, Back resumes the race
                if (fresh) pad.buttons |= state == State::Pause && action.button == input::kB ? uint16_t(input::kBack) : action.button;
                break;
        }
    }
    if (state != State::Race) return;
    if (int16_t x = Steer(steer)) pad.lx = x;
}

}  // namespace keyboard
