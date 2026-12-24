#pragma once

#include <atomic>

namespace af
{

/** Shared between the streaming panel (UI thread) and the audio thread: when
    `on`, the plugin's output is turned by `gainDb` so you hear the track at the
    level a streaming service would play it. */
struct Audition
{
    std::atomic<bool>  on { false };
    std::atomic<int>   service { -1 };
    std::atomic<float> gainDb { 0.0f };
};

} // namespace af
