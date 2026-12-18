#pragma once
#include "stream.h"
#include <SDL3/SDL.h>
bool metalStart(SDL_Window *);
void metalConfigureFrame(int shortSide, bool drawBackBuffer);
void metalRecord(const Sa2Record &);
void metalPresent();
uint64_t metalRenderedFrames();
