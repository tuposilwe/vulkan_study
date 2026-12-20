#pragma once

#include <algorithm>
#include <chrono>

// Measures the time between frames so movement does not depend on frame rate.
class Timer
{
public:
    // Returns seconds since the previous call. Long pauses, such as dragging
    // or minimizing the window, are clamped so the game does not jump.
    float tick()
    {
        auto now = Clock::now();
        float seconds = std::chrono::duration<float>(now - last_).count();
        last_ = now;
        return std::min(seconds, MAX_DELTA_SECONDS);
    }

private:
    using Clock = std::chrono::steady_clock;
    static constexpr float MAX_DELTA_SECONDS = 0.1f;

    Clock::time_point last_ = Clock::now();
};
