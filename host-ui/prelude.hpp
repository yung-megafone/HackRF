// Force-included when compiling Mayhem sources for a PC.
// newlib's uint32_t is `unsigned long`, glibc's is `unsigned int`, so one
// std::max call in ui_widget.cpp has mismatched types here but not on ARM.
#pragma once
#include <cstring>
namespace std {
constexpr unsigned long max(unsigned long a, unsigned int b) { return a > b ? a : b; }
}  // namespace std
