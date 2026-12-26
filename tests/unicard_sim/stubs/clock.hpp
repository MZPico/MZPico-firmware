#pragma once
// The card's zone as unicard.cpp sets it (the real one: tests/clock_tz)
#include <string>
inline std::string g_sim_tz, g_sim_tz_old;
inline bool g_sim_tz_tried = false;
inline void clock_set_tz(const char* tz) { g_sim_tz = tz; }
inline void clock_try_tz(const char* tz) { if (!g_sim_tz_tried) { g_sim_tz_tried = true; g_sim_tz_old = g_sim_tz; } g_sim_tz = tz; }
inline void clock_keep_tz(void) { g_sim_tz_tried = false; }
inline void clock_revert_tz(void) { if (g_sim_tz_tried) { g_sim_tz_tried = false; g_sim_tz = g_sim_tz_old; } }
