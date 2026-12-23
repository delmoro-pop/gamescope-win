// win/src/frame_pacer.cpp
// Limitador de FPS leve usando QueryPerformanceCounter + timeBeginPeriod(1).

#include <windows.h>
#include <mmsystem.h>

static LARGE_INTEGER g_freq{};
static LARGE_INTEGER g_last{};

void FramePacerInit() {
    timeBeginPeriod(1);
    QueryPerformanceFrequency(&g_freq);
    QueryPerformanceCounter(&g_last);
}

void FramePacerWait(double targetFps = 60.0) {
    if (g_freq.QuadPart == 0) FramePacerInit();
    const double targetMs = 1000.0 / (targetFps > 1.0 ? targetFps : 60.0);

    LARGE_INTEGER now{};
    for (;;) {
        QueryPerformanceCounter(&now);
        const double elapsedMs =
            static_cast<double>(now.QuadPart - g_last.QuadPart) * 1000.0 / g_freq.QuadPart;
        if (elapsedMs >= targetMs) {
            g_last = now;
            return;
        }
        if (targetMs - elapsedMs > 2.0) {
            Sleep(1);
        } else {
            YieldProcessor();
        }
    }
}
