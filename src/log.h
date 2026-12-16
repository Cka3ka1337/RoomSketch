#pragma once
#include <string>
// Thread-safe file log: %APPDATA%/RoomSketch/logs/roomsketch.log (rotated at 5 MB, previous kept as .1)
void logInit();
void logf(const char* fmt, ...);
std::string logPath();
