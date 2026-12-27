#pragma once
#include <cstdint>

namespace aspect_ratio {

inline uint32_t g_setting = 0;  // aspect_ratio in the settings file: 0 the window's shape, 1 16:9, 2 16:10, 3 21:9

float Frame();  // GameInfo::frame_aspect: Race in a race, the game's own in the menus
float Race();
const char* Text();
void Step(int step);
void AddRow();  // ASPECT RATIO in the F10 panel

}  // namespace aspect_ratio
