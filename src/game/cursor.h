#pragma once
#include <cstdint>

#include "core/input.h"

// the mouse cursor goes while the controller is used, and is back once the mouse is
namespace cursor {

void Pad(int port, const input::Pad& pad);               // the controller's own input, before the keyboard's
bool Message(uint32_t msg, uintptr_t wp, intptr_t lp);  // window thread, true when it set the cursor

}  // namespace cursor
