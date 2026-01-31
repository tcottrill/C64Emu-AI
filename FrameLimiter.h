#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")

namespace FrameLimiter {
    void Init(double fps);
    void Shutdown();
    void Throttle();
}