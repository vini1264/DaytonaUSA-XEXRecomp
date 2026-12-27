#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

#include "game/recomp_settings.h"

namespace input {
struct Pad;
}

namespace keyboard {

void Pad(int port, input::Pad& pad);  // adds the held keys to the port the settings give the keyboard

// key_binds.cpp

enum class Layout { Race, Menu };
enum class Control { Button, Accelerate, Brake, Left, Right };

constexpr int kSlots = 2;

struct Action {
    const char* name;  // in settings.toml
    const char* label;
    Layout layout;
    Control control;
    uint16_t button;
    uint8_t keys[kSlots];  // virtual keys at first, 0 for none
};

std::span<const Action> Actions();
uint8_t Key(size_t action, int slot);
void Bind(size_t action, int slot, uint8_t vk);  // another action's key is swapped with the one it had
void RestoreKeys();
std::string KeyLabel(uint8_t vk);

// GameInfo::load and save
void Load(const void* table);
void Save(void* table);

// keyboard_tab.cpp

void AddTab();  // GameInfo::init
bool Message(uint32_t msg, uintptr_t wp, intptr_t lp);  // window thread, true takes a key pressed for a new binding
void StartCapture(size_t action, int slot);  // the next key pressed is bound to it
bool Capturing();
void KeepCapturing();  // each frame, or the wait ends
void CancelCapture();

// keyboard_menu.cpp

extern const recomp_settings::Page kRacePage;
extern const recomp_settings::Page kMenuPage;

}  // namespace keyboard
