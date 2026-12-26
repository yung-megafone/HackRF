// Shared by hal.cpp and main.cpp.
#pragma once
#include <cstdint>
#include <string>

#include "message.hpp"

namespace host {
constexpr int screen_w = 240, screen_h = 320;
extern uint16_t framebuffer[screen_h][screen_w];  // RGB565, as on the device
extern std::string sd_root;
void send(Message& m);  // deliver a message as the M4 core would
}  // namespace host
