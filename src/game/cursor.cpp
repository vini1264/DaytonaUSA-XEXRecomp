#include "game/cursor.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>

#include "app/app.h"

namespace cursor {

namespace {

constexpr int kStickFar = 0x4000;  // half way out
constexpr int kTriggerFar = 0x40;
constexpr int kNudge = 4;  // pixels; a controller rumbling on the desk moves the mouse

std::atomic<bool> g_hidden{false};
std::atomic<uint32_t> g_held[app::kPorts];

// Windows only asks for the cursor once the mouse moves
void Refresh() {
    HWND hwnd = static_cast<HWND>(app::Window());
    PostMessageW(hwnd, WM_SETCURSOR, WPARAM(hwnd), MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
}

void Hide(bool hide) {
    if (g_hidden.exchange(hide) != hide) Refresh();
}

uint32_t Held(const input::Pad& pad) {
    auto far_out = [](int x, int y) { return std::max(std::abs(x), std::abs(y)) >= kStickFar; };
    return pad.buttons | uint32_t(pad.left_trigger >= kTriggerFar) << 16 |
           uint32_t(pad.right_trigger >= kTriggerFar) << 17 | uint32_t(far_out(pad.lx, pad.ly)) << 18 |
           uint32_t(far_out(pad.rx, pad.ry)) << 19;
}

}  // namespace

void Pad(int port, const input::Pad& pad) {
    uint32_t held = Held(pad);
    // only what is newly pressed, or a held trigger would fight the mouse over the cursor
    bool pressed = held & ~g_held[port].exchange(held);
    if (pressed && GetForegroundWindow() == app::Window()) Hide(true);
}

bool Message(uint32_t msg, uintptr_t, intptr_t lp) {
    static int rest_x = 0;
    static int rest_y = 0;
    switch (msg) {
        case WM_MOUSEMOVE: {
            int x = int16_t(lp);
            int y = int16_t(lp >> 16);
            if (g_hidden && std::abs(x - rest_x) + std::abs(y - rest_y) <= kNudge) break;
            rest_x = x;
            rest_y = y;
            Hide(false);
            break;
        }
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN:
        case WM_MOUSEWHEEL:
        case WM_KILLFOCUS: Hide(false); break;
        case WM_SETCURSOR:
            if (LOWORD(lp) != HTCLIENT) break;
            // the window's class has no cursor for Windows to put back
            SetCursor(g_hidden ? nullptr : LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)));  // IDC_ARROW
            return true;
    }
    return false;
}

}  // namespace cursor
