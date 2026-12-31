#include "render/framebuffer.hpp"

#include "core/math.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>

namespace doom {

namespace {

// Compact 5x7 bitmap font covering printable ASCII 32..95 (uppercased)
struct Glyph {
    uint8_t rows[7];
};

const Glyph& GetGlyph(char raw_c) {
    static const Glyph kBlank = {{0,0,0,0,0,0,0}};
    char c = static_cast<char>(std::toupper(static_cast<unsigned char>(raw_c)));
    switch (c) {
        case 'A': { static const Glyph g={{0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}}; return g; }
        case 'B': { static const Glyph g={{0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}}; return g; }
        case 'C': { static const Glyph g={{0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}}; return g; }
        case 'D': { static const Glyph g={{0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}}; return g; }
        case 'E': { static const Glyph g={{0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}}; return g; }
        case 'F': { static const Glyph g={{0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}}; return g; }
        case 'G': { static const Glyph g={{0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}}; return g; }
        case 'H': { static const Glyph g={{0x11,0x11,0x11,0x1F,0x11,0x11,0x11}}; return g; }
        case 'I': { static const Glyph g={{0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}}; return g; }
        case 'J': { static const Glyph g={{0x07,0x02,0x02,0x02,0x02,0x12,0x0C}}; return g; }
        case 'K': { static const Glyph g={{0x11,0x12,0x14,0x18,0x14,0x12,0x11}}; return g; }
        case 'L': { static const Glyph g={{0x10,0x10,0x10,0x10,0x10,0x10,0x1F}}; return g; }
        case 'M': { static const Glyph g={{0x11,0x1B,0x15,0x15,0x11,0x11,0x11}}; return g; }
        case 'N': { static const Glyph g={{0x11,0x19,0x15,0x13,0x11,0x11,0x11}}; return g; }
        case 'O': { static const Glyph g={{0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}}; return g; }
        case 'P': { static const Glyph g={{0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}}; return g; }
        case 'Q': { static const Glyph g={{0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}}; return g; }
        case 'R': { static const Glyph g={{0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}}; return g; }
        case 'S': { static const Glyph g={{0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}}; return g; }
        case 'T': { static const Glyph g={{0x1F,0x04,0x04,0x04,0x04,0x04,0x04}}; return g; }
        case 'U': { static const Glyph g={{0x11,0x11,0x11,0x11,0x11,0x11,0x0E}}; return g; }
        case 'V': { static const Glyph g={{0x11,0x11,0x11,0x11,0x11,0x0A,0x04}}; return g; }
        case 'W': { static const Glyph g={{0x11,0x11,0x11,0x15,0x15,0x1B,0x11}}; return g; }
        case 'X': { static const Glyph g={{0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}}; return g; }
        case 'Y': { static const Glyph g={{0x11,0x11,0x0A,0x04,0x04,0x04,0x04}}; return g; }
        case 'Z': { static const Glyph g={{0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}}; return g; }
        case '0': { static const Glyph g={{0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}}; return g; }
        case '1': { static const Glyph g={{0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}}; return g; }
        case '2': { static const Glyph g={{0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}}; return g; }
        case '3': { static const Glyph g={{0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E}}; return g; }
        case '4': { static const Glyph g={{0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}}; return g; }
        case '5': { static const Glyph g={{0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}}; return g; }
        case '6': { static const Glyph g={{0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}}; return g; }
        case '7': { static const Glyph g={{0x1F,0x01,0x02,0x04,0x08,0x08,0x08}}; return g; }
        case '8': { static const Glyph g={{0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}}; return g; }
        case '9': { static const Glyph g={{0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}}; return g; }
        case ':': { static const Glyph g={{0x00,0x04,0x04,0x00,0x04,0x04,0x00}}; return g; }
        case '.': { static const Glyph g={{0x00,0x00,0x00,0x00,0x00,0x04,0x04}}; return g; }
        case ',': { static const Glyph g={{0x00,0x00,0x00,0x00,0x04,0x04,0x08}}; return g; }
        case '!': { static const Glyph g={{0x04,0x04,0x04,0x04,0x04,0x00,0x04}}; return g; }
        case '?': { static const Glyph g={{0x0E,0x11,0x01,0x02,0x04,0x00,0x04}}; return g; }
        case '-': { static const Glyph g={{0x00,0x00,0x00,0x1F,0x00,0x00,0x00}}; return g; }
        case '+': { static const Glyph g={{0x00,0x04,0x04,0x1F,0x04,0x04,0x00}}; return g; }
        case '/': { static const Glyph g={{0x01,0x02,0x02,0x04,0x08,0x08,0x10}}; return g; }
        case '%': { static const Glyph g={{0x19,0x19,0x02,0x04,0x08,0x13,0x13}}; return g; }
        case '[': { static const Glyph g={{0x0E,0x08,0x08,0x08,0x08,0x08,0x0E}}; return g; }
        case ']': { static const Glyph g={{0x0E,0x02,0x02,0x02,0x02,0x02,0x0E}}; return g; }
        case '(': { static const Glyph g={{0x02,0x04,0x08,0x08,0x08,0x04,0x02}}; return g; }
        case ')': { static const Glyph g={{0x08,0x04,0x02,0x02,0x02,0x04,0x08}}; return g; }
        case '>': { static const Glyph g={{0x10,0x08,0x04,0x02,0x04,0x08,0x10}}; return g; }
        case '<': { static const Glyph g={{0x02,0x04,0x08,0x10,0x08,0x04,0x02}}; return g; }
        case '\'':{ static const Glyph g={{0x04,0x04,0x08,0x00,0x00,0x00,0x00}}; return g; }
        case '=': { static const Glyph g={{0x00,0x00,0x1F,0x00,0x1F,0x00,0x00}}; return g; }
        case '_': { static const Glyph g={{0x00,0x00,0x00,0x00,0x00,0x00,0x1F}}; return g; }
        case '*': { static const Glyph g={{0x00,0x15,0x0E,0x1F,0x0E,0x15,0x00}}; return g; }
        case '&': { static const Glyph g={{0x0C,0x12,0x14,0x08,0x15,0x12,0x0D}}; return g; }
        case '|': { static const Glyph g={{0x04,0x04,0x04,0x04,0x04,0x04,0x04}}; return g; }
        default: return kBlank;
    }
}

} // namespace

Framebuffer::Framebuffer(int width, int height)
    : width_(width), height_(height), pixels_(static_cast<size_t>(width) * height, PackRGBA(0, 0, 0)) {}

void Framebuffer::Clear(uint32_t argb) {
    std::fill(pixels_.begin(), pixels_.end(), argb);
}

void Framebuffer::PutPixel(int x, int y, uint32_t argb) {
    if (x < 0 || x >= width_ || y < 0 || y >= height_) return;
    pixels_[static_cast<size_t>(y) * width_ + x] = argb;
}

void Framebuffer::PutPixelBlend(int x, int y, uint8_t r, uint8_t g, uint8_t b, float alpha) {
    if (x < 0 || x >= width_ || y < 0 || y >= height_) return;
    alpha = Clamp(alpha, 0.0f, 1.0f);
    float inv = 1.0f - alpha;
    uint32_t dst = pixels_[static_cast<size_t>(y) * width_ + x];
    uint8_t dr = static_cast<uint8_t>((dst >> 16) & 0xFF);
    uint8_t dg = static_cast<uint8_t>((dst >> 8) & 0xFF);
    uint8_t db = static_cast<uint8_t>(dst & 0xFF);
    uint8_t nr = static_cast<uint8_t>(dr * inv + r * alpha);
    uint8_t ng = static_cast<uint8_t>(dg * inv + g * alpha);
    uint8_t nb = static_cast<uint8_t>(db * inv + b * alpha);
    pixels_[static_cast<size_t>(y) * width_ + x] = PackRGBA(nr, ng, nb, 255);
}

void Framebuffer::FillRect(int x, int y, int w, int h, uint32_t argb) {
    int x0 = std::max(0, x);
    int y0 = std::max(0, y);
    int x1 = std::min(width_, x + w);
    int y1 = std::min(height_, y + h);
    for (int py = y0; py < y1; ++py) {
        uint32_t* row = &pixels_[static_cast<size_t>(py) * width_];
        for (int px = x0; px < x1; ++px) {
            row[px] = argb;
        }
    }
}

void Framebuffer::FillRectBlend(int x, int y, int w, int h, uint8_t r, uint8_t g, uint8_t b, float alpha) {
    int x0 = std::max(0, x);
    int y0 = std::max(0, y);
    int x1 = std::min(width_, x + w);
    int y1 = std::min(height_, y + h);
    for (int py = y0; py < y1; ++py) {
        for (int px = x0; px < x1; ++px) {
            PutPixelBlend(px, py, r, g, b, alpha);
        }
    }
}

void Framebuffer::DrawRectOutline(int x, int y, int w, int h, uint32_t argb) {
    FillRect(x, y, w, 1, argb);
    FillRect(x, y + h - 1, w, 1, argb);
    FillRect(x, y, 1, h, argb);
    FillRect(x + w - 1, y, 1, h, argb);
}

void Framebuffer::DrawLine(int x0, int y0, int x1, int y1, uint32_t argb) {
    int dx = std::abs(x1 - x0);
    int sx = (x0 < x1) ? 1 : -1;
    int dy = -std::abs(y1 - y0);
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    for (int guard = 0; guard < 2048; ++guard) {
        PutPixel(x0, y0, argb);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void Framebuffer::DrawPatch(int x, int y, const uint32_t* pixels, int pw, int ph,
                            bool /*fullbright_alpha*/) {
    DrawPatchClippedY(x, y, height_, pixels, pw, ph);
}

void Framebuffer::DrawPatchClippedY(int x, int y, int max_y, const uint32_t* pixels, int pw, int ph) {
    if (!pixels || pw <= 0 || ph <= 0) return;
    int y_limit = std::min(height_, max_y);
    for (int py = 0; py < ph; ++py) {
        int dy = y + py;
        if (dy < 0 || dy >= y_limit) continue;
        uint32_t* dst = &pixels_[static_cast<size_t>(dy) * width_];
        const uint32_t* src = &pixels[static_cast<size_t>(py) * pw];
        for (int px = 0; px < pw; ++px) {
            int dx = x + px;
            if (dx < 0 || dx >= width_) continue;
            uint32_t c = src[px];
            if ((c >> 24) != 0) dst[dx] = c;
        }
    }
}

int Framebuffer::TextWidth(const std::string& text, int scale) {
    if (text.empty()) return 0;
    return static_cast<int>(text.size()) * (6 * scale) - scale;
}

void Framebuffer::DrawText(int x, int y, const std::string& text, uint32_t argb, int scale) {
    int cx = x;
    for (char ch : text) {
        const Glyph& g = GetGlyph(ch);
        for (int row = 0; row < 7; ++row) {
            uint8_t bits = g.rows[row];
            for (int col = 0; col < 5; ++col) {
                if (bits & (1 << (4 - col))) {
                    if (scale == 1) {
                        PutPixel(cx + col, y + row, argb);
                    } else {
                        FillRect(cx + col * scale, y + row * scale, scale, scale, argb);
                    }
                }
            }
        }
        cx += 6 * scale;
    }
}

void Framebuffer::DrawTextCentered(int y, const std::string& text, uint32_t argb, int scale) {
    int w = TextWidth(text, scale);
    DrawText((width_ - w) / 2, y, text, argb, scale);
}

void Framebuffer::ApplyTint(int y_max, uint8_t r, uint8_t g, uint8_t b, float alpha) {
    if (alpha <= 0.001f) return;
    FillRectBlend(0, 0, width_, std::min(y_max, height_), r, g, b, alpha);
}

void Framebuffer::ApplyGammaBrightness(float gamma, float brightness) {
    float g = Clamp(gamma, 0.5f, 2.5f);
    float br = Clamp(brightness, -0.5f, 0.5f);
    if (std::abs(g - 1.0f) < 0.001f && std::abs(br) < 0.001f) return;

    static float cached_g = -1.0f;
    static float cached_br = 99.0f;
    static uint8_t lut[256];
    if (std::abs(g - cached_g) >= 0.0005f || std::abs(br - cached_br) >= 0.0005f) {
        double inv_g = 1.0 / static_cast<double>(g);
        for (int i = 0; i < 256; ++i) {
            double v = std::pow(static_cast<double>(i) / 255.0, inv_g) + static_cast<double>(br);
            lut[i] = static_cast<uint8_t>(Clamp(std::round(v * 255.0), 0.0, 255.0));
        }
        cached_g = g;
        cached_br = br;
    }

    for (uint32_t& p : pixels_) {
        uint8_t a = static_cast<uint8_t>((p >> 24) & 0xFF);
        uint8_t r = lut[(p >> 16) & 0xFF];
        uint8_t gr = lut[(p >> 8) & 0xFF];
        uint8_t b = lut[p & 0xFF];
        p = PackRGBA(r, gr, b, a);
    }
}

bool Framebuffer::SavePPM(const std::string& path) const {
    std::ofstream out(path, std::ios::binary);
    if (!out.is_open()) return false;
    out << "P6\n" << width_ << " " << height_ << "\n255\n";
    std::vector<uint8_t> rgb(static_cast<size_t>(width_) * height_ * 3);
    for (size_t i = 0; i < pixels_.size(); ++i) {
        uint32_t p = pixels_[i];
        rgb[i * 3] = static_cast<uint8_t>((p >> 16) & 0xFF);
        rgb[i * 3 + 1] = static_cast<uint8_t>((p >> 8) & 0xFF);
        rgb[i * 3 + 2] = static_cast<uint8_t>(p & 0xFF);
    }
    out.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
    return out.good();
}

} // namespace doom
