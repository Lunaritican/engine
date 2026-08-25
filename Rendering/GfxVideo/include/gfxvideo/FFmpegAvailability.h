/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#pragma once
#include <string>

namespace RBX {
namespace Video {

typedef void (*FFmpegLogSink)(int avLogLevel, const char* message);
bool isFFmpegAvailable();
std::string ffmpegUnavailableReason();
void setFFmpegLogSink(FFmpegLogSink sink);

} // namespace Video
} // namespace RBX