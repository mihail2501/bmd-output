#pragma once
#include "core.hpp"
#include <chrono>

namespace bmd {
// Absolute offsets avoid accumulating a rounded sleep per frame at 23.976/59.94.
std::chrono::nanoseconds virtual_frame_offset(std::uint64_t frame,std::int64_t duration,std::int64_t timescale);
int play_virtual(const Options& options);
}
