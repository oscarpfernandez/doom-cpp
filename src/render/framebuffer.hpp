#pragma once

#include "core/types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace doom {

class Framebuffer {
public:
    Framebuffer(int width = kScreenWidth, int height = kScreenHeight);

    int Width() const { return width_; }
    int Height() const { return height_; }
    uint32_t* Data() { return pixels_.data(); }
    const uint32_t* Data() const { return pixels_.data(); }

    void Clear(uint32_t argb = PackRGBA(0, 0, 0));
    void PutPixel(int x, int y, uint32_t argb);
    void PutPixelBlend(int x, int y, uint8_t r, uint8_t g, uint8_t b, float alpha);
    void FillRect(int x, int y, int w, int h, uint32_t argb);
    void FillRectBlend(int x, int y, int w, int h, uint8_t r, uint8_t g, uint8_t b, float alpha);
    void DrawRectOutline(int x, int y, int w, int h, uint32_t argb);
    void DrawLine(int x0, int y0, int x1, int y1, uint32_t argb);
    // Blits an ARGB image patch with alpha cutout at (x, y)
    void DrawPatch(int x, int y, const uint32_t* pixels, int pw, int ph,
                   bool fullbright_alpha = true);
    void DrawPatchClippedY(int x, int y, int max_y, const uint32_t* pixels, int pw, int ph);

    // Built-in crisp 5x7 uppercase/ASCII bitmap text renderer
    void DrawText(int x, int y, const std::string& text, uint32_t argb, int scale = 1);
    void DrawTextCentered(int y, const std::string& text, uint32_t argb, int scale = 1);
    static int TextWidth(const std::string& text, int scale = 1);

    // Apply full-view tint (for damage red flash, pickup gold flash, etc.)
    void ApplyTint(int y_max, uint8_t r, uint8_t g, uint8_t b, float alpha);
    // Apply cached LUT gamma & brightness calibration across the entire framebuffer
    void ApplyGammaBrightness(float gamma, float brightness);

    // Writes framebuffer as binary PPM (P6) for headless screenshot inspection
    bool SavePPM(const std::string& path) const;

private:
    int width_;
    int height_;
    std::vector<uint32_t> pixels_;
};

} // namespace doom
