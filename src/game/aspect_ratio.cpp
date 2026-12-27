// ASPECT RATIO: a race shows more to the sides at 21:9 and above and below at 16:10, its 2D and the menus stay 16:9

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <iterator>
#include <vector>

#include "app/app.h"
#include "app/panel.h"
#include "game/aspect_ratio.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

PPC_EXTERN_FUNC(__imp__sub_821AB2E0);  // draws a batch of the 3D
PPC_EXTERN_FUNC(__imp__sub_8212BF60);  // multiplies the current matrix by this one
PPC_EXTERN_FUNC(__imp__sub_821E7988);  // draws the sprites behind the 3D (1) or over it (0)
PPC_EXTERN_FUNC(__imp__sub_821E4D10);  // is a sprite, four corners, on the screen
PPC_EXTERN_FUNC(__imp__sub_821E76C0);  // sets the vertices of a sprite (stride, address)
PPC_EXTERN_FUNC(__imp__sub_82128960);  // draws them (mode, first, count)

namespace {

using kernel::R32;
using kernel::W32;

struct Shape {
    const char* text;
    float aspect;
};
constexpr Shape kShapes[] = {{"AUTOMATIC", 0.0f}, {"16:9", 16.0f / 9.0f}, {"16:10", 16.0f / 10.0f}, {"21:9", 64.0f / 27.0f}};
constexpr float kNarrowest = 3.0f / 2.0f;
constexpr float kWidest = 2.4f;

// what the sprites are placed on
constexpr float kScreenW = 1920.0f;
constexpr float kScreenH = 1080.0f;
constexpr float kNear = 2.0f;  // a sprite made to end at the screen's edge does so within this

struct Point {
    float x;
    float y;
};

struct Box {
    float x0, y0, x1, y1;
};

Point g_scale{1.0f, 1.0f};  // of what the game draws, 1 on the side that shows more of it
bool g_scene = false;
bool g_sprites = false;
uint32_t g_vertices = 0;
uint32_t g_stride = 0;
// the sky goes round once in a big plain sprite with pieces over it, then again to the right
float g_sky_x = 0.0f;
float g_sky_width = 0.0f;  // 0 when not drawing the sky
float g_shift = 0.0f;      // brings the sky's last piece to the left of its first
constexpr uint32_t kCovered = 3;  // frames a race is drawn under the screen before it
bool g_sky = false;               // in this frame: only a race has it
uint32_t g_race = 0;              // frames with it in a row
std::atomic<float> g_frame = 0.0f;

float ReadFloat(uint32_t at) { return std::bit_cast<float>(R32(at)); }
void WriteFloat(uint32_t at, float value) { W32(at, std::bit_cast<uint32_t>(value)); }

bool Near(float a, float b) { return std::abs(a - b) <= kNear; }

float DrawnFor() { return app::Widescreen() ? 16.0f / 9.0f : 4.0f / 3.0f; }

float WindowAspect() {
    RECT client{};
    if (GetClientRect(static_cast<HWND>(app::Window()), &client) && client.bottom > 0)
        return float(client.right) / float(client.bottom);
    app::Mode mode = app::CachedOutput();
    return float(mode.width) / float(mode.height);
}

bool Unchanged() { return g_scale.x == 1.0f && g_scale.y == 1.0f; }

void SetFrame(float aspect) {
    g_frame = aspect;
    float wider = aspect / DrawnFor();
    g_scale = {std::min(1.0f, 1.0f / wider), std::min(1.0f, wider)};
}

// the screen's half that shows, in the sprites' units
Point Reach() { return {kScreenW / 2 / g_scale.x, kScreenH / 2 / g_scale.y}; }

Point Place(Point p) {
    return {kScreenW / 2 + (p.x - kScreenW / 2) * g_scale.x, kScreenH / 2 + (p.y - kScreenH / 2) * g_scale.y};
}

Box Bounds(const std::vector<Point>& points) {
    Box box{points[0].x, points[0].y, points[0].x, points[0].y};
    for (const Point& p : points) {
        box.x0 = std::min(box.x0, p.x);
        box.y0 = std::min(box.y0, p.y);
        box.x1 = std::max(box.x1, p.x);
        box.y1 = std::max(box.y1, p.y);
    }
    return box;
}

// the loading screen covers the race it ends
bool IsLoadingLogo(const Box& box) {
    return Near(box.x0, 297.0f) && Near(box.y0, 185.0f) && Near(box.x1, 1623.0f) && Near(box.y1, 855.0f);
}

void DrawSprite(PPCContext& ctx, uint8_t* base) {
    PPCContext call = ctx;
    uint32_t first = g_vertices + uint32_t(ctx.r[4]) * g_stride;
    std::vector<Point> points(uint32_t(ctx.r[5]));
    for (size_t i = 0; i < points.size(); i++) {
        uint32_t at = first + uint32_t(i) * g_stride;
        points[i] = {ReadFloat(at), ReadFloat(at + 4)};
    }
    std::vector<Point> original = points;
    for (Point& p : points) p.x += g_shift;
    g_shift = 0.0f;
    auto draw = [&](auto place) {
        for (size_t i = 0; i < points.size(); i++) {
            Point p = place(points[i]);
            WriteFloat(first + uint32_t(i) * g_stride, p.x);
            WriteFloat(first + uint32_t(i) * g_stride + 4, p.y);
        }
        ctx = call;
        __imp__sub_82128960(ctx, base);
    };
    Box box = Bounds(points);
    if (IsLoadingLogo(box)) SetFrame(DrawnFor());
    float width = box.x1 - box.x0;
    bool fits = width <= kScreenW + kNear * 2 && box.y1 - box.y0 <= kScreenH + kNear * 2;
    bool sky = g_sky_width > 0.0f;
    // backgrounds end at the screen's edges, wherever those are now
    draw([&](Point p) {
        Point to = Place(p);
        // the sky is only sure to reach the old edges
        if (sky && p.y <= 0.0f) to.y = std::min(to.y, 0.0f);
        if (sky && p.y >= kScreenH) to.y = std::max(to.y, kScreenH);
        if (sky || !fits) return to;
        if (Near(p.x, 0.0f)) to.x = 0.0f;
        if (Near(p.x, kScreenW)) to.x = kScreenW;
        if (Near(p.y, 0.0f)) to.y = 0.0f;
        if (Near(p.y, kScreenH)) to.y = kScreenH;
        return to;
    });
    bool plain = sky && Near(width, g_sky_width);
    if (plain && box.x0 <= kNear && box.x1 > 0.0f && box.x0 > kScreenW / 2 - Reach().x) {
        draw([&](Point p) { return Place({p.x - width, p.y}); });
    }
    for (size_t i = 0; i < original.size(); i++) {
        WriteFloat(first + uint32_t(i) * g_stride, original[i].x);
        WriteFloat(first + uint32_t(i) * g_stride + 4, original[i].y);
    }
}

Box Corners(uint32_t at) {
    Box box{ReadFloat(at), ReadFloat(at + 4), ReadFloat(at), ReadFloat(at + 4)};
    for (uint32_t i = 1; i < 4; i++) {
        float x = ReadFloat(at + i * 12);
        float y = ReadFloat(at + i * 12 + 4);
        box = {std::min(box.x0, x), std::min(box.y0, y), std::max(box.x1, x), std::max(box.y1, y)};
    }
    return box;
}

bool OnScreen(const Box& box) {
    Point reach = Reach();
    return box.x1 >= kScreenW / 2 - reach.x && box.x0 <= kScreenW / 2 + reach.x && box.y1 >= kScreenH / 2 - reach.y &&
           box.y0 <= kScreenH / 2 + reach.y;
}

void DrawRow() {
    if (int step = app::panel::OptionRow("ASPECT RATIO", aspect_ratio::Text())) aspect_ratio::Step(step);
}

}  // namespace

float aspect_ratio::Frame() { return g_frame ? g_frame.load() : DrawnFor(); }

float aspect_ratio::Race() {
    float window = WindowAspect();
    float aspect = kShapes[std::min<size_t>(g_setting, std::size(kShapes) - 1)].aspect;
    if (aspect == 0.0f) aspect = app::Widescreen() ? std::clamp(window, kNarrowest, kWidest) : DrawnFor();
    else if (std::abs(window / aspect - 1.0f) < 0.03f) aspect = window;  // 21:9 screens differ a little
    return std::abs(aspect / DrawnFor() - 1.0f) < 0.01f ? DrawnFor() : aspect;
}

const char* aspect_ratio::Text() { return kShapes[std::min<size_t>(g_setting, std::size(kShapes) - 1)].text; }

void aspect_ratio::Step(int step) {
    g_setting = uint32_t(app::panel::Wrap(int(g_setting), step, int(std::size(kShapes))));
    app::Save();
}

void aspect_ratio::AddRow() {
    app::panel::AddRows({"RESOLUTION", DrawRow, [] { g_setting = 0; }});
}

PPC_FUNC(sub_821AB2E0) {
    g_scene = true;
    __imp__sub_821AB2E0(ctx, base);
    g_scene = false;
}

// in a batch of the 3D only its projection comes here
PPC_FUNC(sub_8212BF60) {
    uint32_t from = uint32_t(ctx.r[3]);
    if (g_scene && from && !Unchanged()) {
        static const uint32_t scaled = mem::AllocSystem(64);
        for (uint32_t i = 0; i < 16; i++) {
            float by = i % 4 == 0 ? g_scale.x : i % 4 == 1 ? g_scale.y : 1.0f;
            WriteFloat(scaled + i * 4, ReadFloat(from + i * 4) * by);
        }
        ctx.r[3] = scaled;
    }
    __imp__sub_8212BF60(ctx, base);
}

PPC_FUNC(sub_821E7988) {
    if (ctx.r[3]) {
        g_race = g_sky ? g_race + 1 : 0;
        g_sky = false;
        SetFrame(g_race >= kCovered ? aspect_ratio::Race() : DrawnFor());
    }
    g_sky_width = 0.0f;
    g_sprites = true;
    __imp__sub_821E7988(ctx, base);
    g_sprites = false;
}

PPC_FUNC(sub_821E4D10) {
    Box box = Corners(uint32_t(ctx.r[3]));
    g_shift = 0.0f;
    if (!g_sky_width && box.x1 - box.x0 > kScreenW * 2 && box.y1 - box.y0 > kScreenH * 2) {
        g_sky_x = box.x0;
        g_sky_width = box.x1 - box.x0;
        g_sky = true;
    }
    if (Unchanged()) {
        __imp__sub_821E4D10(ctx, base);
        return;
    }
    bool shown = OnScreen(box);
    if (!shown && g_sky_width && box.x0 < g_sky_x + g_sky_width - kNear) {
        box.x0 -= g_sky_width;
        box.x1 -= g_sky_width;
        shown = OnScreen(box);
        if (shown) g_shift = -g_sky_width;
    }
    ctx.r[3] = shown;
}

PPC_FUNC(sub_821E76C0) {
    g_stride = uint32_t(ctx.r[3]);
    g_vertices = uint32_t(ctx.r[4]);
    __imp__sub_821E76C0(ctx, base);
}

PPC_FUNC(sub_82128960) {
    if (g_sprites && !Unchanged() && g_vertices && uint32_t(ctx.r[5])) DrawSprite(ctx, base);
    else __imp__sub_82128960(ctx, base);
}
