#pragma once

#include <cstdint>

namespace doom {

// Classic DOOM virtual framebuffer & timing constants
constexpr int kScreenWidth = 320;
constexpr int kScreenHeight = 200;
constexpr int kStatusBarHeight = 32;
constexpr int kViewHeight = kScreenHeight - kStatusBarHeight; // 168

constexpr int kTicRate = 35;
constexpr double kTicDuration = 1.0 / static_cast<double>(kTicRate);

// Player physical dimensions (in map units, matching DOOM conventions)
constexpr double kPlayerRadius = 16.0;
constexpr double kPlayerHeight = 56.0;
constexpr double kPlayerEyeHeight = 41.0;
constexpr double kMaxStepHeight = 24.0;
constexpr double kGravity = 1.0; // units/tic^2 (DOOM uses 1 fracunit/tic^2 -> ~1.0 map unit/tic^2)

// Native 48 kHz sample rate for crisp, alias-free software audio mixing
constexpr int kAudioSampleRate = 48000;
constexpr int kAudioChannels = 2; // stereo output

struct RGB {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
};

struct RGBA {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 255;
};

constexpr uint32_t PackRGBA(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return (static_cast<uint32_t>(a) << 24) |
           (static_cast<uint32_t>(r) << 16) |
           (static_cast<uint32_t>(g) << 8) |
           static_cast<uint32_t>(b);
}

constexpr uint32_t PackRGB(const RGB& c) {
    return PackRGBA(c.r, c.g, c.b, 255);
}

} // namespace doom
