#pragma once
#include <cstdint>

namespace music {
void init();
bool start(const char *file);
void stop();
void appPaused(bool paused);
void gamePaused(bool paused);
bool gain(float level);
uint64_t frames();
uint64_t audibleFrames();
}
