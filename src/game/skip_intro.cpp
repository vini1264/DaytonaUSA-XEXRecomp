// SKIP INTRO: straight to PRESS START, without the rating, logos, licence and seizure warning

#include "game/skip_intro.h"

#include <chrono>

#include "app/app.h"
#include "app/panel.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

PPC_EXTERN_FUNC(__imp__sub_821FF708);  // TaskDataInitialize: each frame, 1 when done
PPC_EXTERN_FUNC(__imp__sub_82197548);  // loads five pieces of the circuits, 0 when none is left
PPC_EXTERN_FUNC(sub_821276C8);         // removes an animation

namespace {

// TaskDataInitialize
constexpr uint32_t kStep = 76;
constexpr uint32_t kIntro = 84;
constexpr uint32_t kLoaded = 22;

constexpr uint32_t kCircuits = 0x825029B0;  // step of the circuits' loading
constexpr uint32_t kCircuitsRead = 7;

bool g_skipping = false;  // the setting as the loading began

void DrawRow() {
    static const bool booted = skip_intro::g_enabled;
    if (app::panel::OptionRow("SKIP INTRO", skip_intro::g_enabled ? "ON" : "OFF")) {
        skip_intro::g_enabled = !skip_intro::g_enabled;
        app::Save();
    }
    if (skip_intro::g_enabled != booted) app::panel::SetHint("Skip Intro changes on the next start");
}

}  // namespace

void skip_intro::AddRow() {
    app::panel::AddRows({"PAUSE ON FOCUS LOSS", DrawRow, [] { g_enabled = false; }});
}

// all those screens are one animation, played while the game loads
PPC_FUNC(sub_821FF708) {
    uint32_t task = uint32_t(ctx.r[3]);
    if (!kernel::R32(task + kStep)) g_skipping = skip_intro::g_enabled;
    __imp__sub_821FF708(ctx, base);
    if (!g_skipping) return;
    if (uint32_t intro = kernel::R32(task + kIntro)) {
        ctx.r[3] = intro;
        sub_821276C8(ctx, base);
        kernel::W32(task + kIntro, 0);
    }
    ctx.r[3] = kernel::R32(task + kStep) == kLoaded;
}

// five a frame kept the animation smooth, but takes six seconds
PPC_FUNC(sub_82197548) {
    auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(12);
    do __imp__sub_82197548(ctx, base);
    while (g_skipping && kernel::R32(kCircuits) < kCircuitsRead && std::chrono::steady_clock::now() < end);
}
