// Per-event combat traces (fire, hit, miss, jump, zoom). std::println is a synchronous console write;
// dozens per second during a firefight stalled the frame, so these traces are compiled out unless
// CHAOS_COMBAT_LOG is defined (add it to the preprocessor definitions when a trace is needed).
#pragma once

#include <print>

#ifdef CHAOS_COMBAT_LOG
#define GAME_COMBAT_LOG(...) std::println(__VA_ARGS__)
#else
#define GAME_COMBAT_LOG(...) ((void)0)
#endif
