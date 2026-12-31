#include "world/procedural_map.hpp"

#include "core/math.hpp"
#include "core/types.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace doom {

namespace {

// Deterministic hash noise for weathered pixel-art textures
uint32_t Hash2(int x, int y, uint32_t seed = 1337u) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u +
                 static_cast<uint32_t>(y) * 668265263u + seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

uint32_t ShadeRGB(int r, int g, int b, int delta) {
    return PackRGBA(
        static_cast<uint8_t>(Clamp(r + delta, 0, 255)),
        static_cast<uint8_t>(Clamp(g + delta, 0, 255)),
        static_cast<uint8_t>(Clamp(b + delta, 0, 255)),
        255);
}

Image MakeImage(int w, int h, uint32_t fill = 0x00000000) {
    Image img;
    img.width = w;
    img.height = h;
    img.pixels.assign(static_cast<size_t>(w) * h, fill);
    return img;
}

void DrawRect(Image& img, int x0, int y0, int w, int h, uint32_t col) {
    for (int y = y0; y < y0 + h; ++y) {
        if (y < 0 || y >= img.height) continue;
        for (int x = x0; x < x0 + w; ++x) {
            if (x < 0 || x >= img.width) continue;
            img.pixels[static_cast<size_t>(y) * img.width + x] = col;
        }
    }
}

void DrawCircle(Image& img, int cx, int cy, int r, uint32_t col) {
    for (int y = cy - r; y <= cy + r; ++y) {
        if (y < 0 || y >= img.height) continue;
        for (int x = cx - r; x <= cx + r; ++x) {
            if (x < 0 || x >= img.width) continue;
            int dx = x - cx, dy = y - cy;
            if (dx * dx + dy * dy <= r * r) {
                img.pixels[static_cast<size_t>(y) * img.width + x] = col;
            }
        }
    }
}

void DrawEllipse(Image& img, float cx, float cy, float rx, float ry, uint32_t col) {
    int x0 = std::max(0, static_cast<int>(cx - rx - 1));
    int x1 = std::min(img.width - 1, static_cast<int>(cx + rx + 1));
    int y0 = std::max(0, static_cast<int>(cy - ry - 1));
    int y1 = std::min(img.height - 1, static_cast<int>(cy + ry + 1));
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            float nx = (x - cx) / rx;
            float ny = (y - cy) / ry;
            if (nx * nx + ny * ny <= 1.0f) {
                img.pixels[static_cast<size_t>(y) * img.width + x] = col;
            }
        }
    }
}

// ============================================================================
// Procedural Textures
// ============================================================================

Image GenStartan() {
    Image img = MakeImage(64, 64);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            int n = static_cast<int>(Hash2(x, y, 1) % 15) - 7;
            // Base olive-tan tech wall
            int r = 112 + n, g = 104 + n, b = 78 + n;
            // Vertical bevel seams
            if (x % 32 == 0 || x % 32 == 31) { r -= 36; g -= 34; b -= 26; }
            else if (x % 32 == 1) { r += 22; g += 20; b += 14; }
            // Horizontal trim bands
            if (y == 0 || y == 1 || y == 62 || y == 63) { r -= 40; g -= 38; b -= 30; }
            else if (y == 2 || y == 28 || y == 36) { r += 20; g += 18; b += 12; }
            else if (y == 27 || y == 35) { r -= 34; g -= 32; b -= 24; }
            // Recessed center rib band
            if (y >= 29 && y <= 34) {
                r -= 20; g -= 18; b -= 14;
                if ((x + y) % 8 < 3) { r -= 12; g -= 12; b -= 8; }
            }
            // Grime near bottom
            if (y > 50) {
                int gdelta = (y - 50) * 2;
                r -= gdelta; g -= gdelta; b -= gdelta;
            }
            // Rivets
            if ((y == 5 || y == 23 || y == 40 || y == 58) && (x % 16 == 4 || x % 16 == 12)) {
                r -= 28; g -= 28; b -= 22;
            }
            img.pixels[y * 64 + x] = ShadeRGB(r, g, b, 0);
        }
    }
    return img;
}

Image GenBrownBunker() {
    Image img = MakeImage(64, 64);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            int n = static_cast<int>(Hash2(x, y, 2) % 21) - 10;
            int r = 98 + n, g = 88 + n, b = 74 + n;
            // Subtle horizontal concrete block seams
            int row = y / 16;
            int bx = (x + (row % 2) * 16) % 32;
            if (y % 16 == 0 || bx == 0) { r -= 30; g -= 28; b -= 24; }
            if (y % 16 == 1 || bx == 1) { r += 12; g += 10; b += 8; }
            // Dark moss/grime streaks near floor
            if (y > 42 && (Hash2(x / 2, 0, 99) % 5 < 2)) {
                int d = (y - 42);
                r -= d; g -= d / 2; b -= d;
            }
            img.pixels[y * 64 + x] = ShadeRGB(r, g, b, 0);
        }
    }
    return img;
}

Image GenMetal() {
    Image img = MakeImage(64, 64);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            int n = static_cast<int>(Hash2(x, y, 3) % 13) - 6;
            int r = 68 + n, g = 72 + n, b = 78 + n;
            bool border = (x % 32 == 0 || x % 32 == 31 || y % 32 == 0 || y % 32 == 31);
            bool hi = (x % 32 == 1 || y % 32 == 1);
            if (border) { r -= 32; g -= 32; b -= 34; }
            else if (hi) { r += 26; g += 26; b += 28; }
            // Corner bolts
            int lx = x % 32, ly = y % 32;
            if ((lx == 4 || lx == 27) && (ly == 4 || ly == 27)) {
                r += 35; g += 35; b += 38;
            }
            // Diagonal cross brace inside panel
            if (std::abs(lx - ly) <= 1 && lx > 6 && lx < 25) {
                r -= 14; g -= 14; b -= 12;
            }
            img.pixels[y * 64 + x] = ShadeRGB(r, g, b, 0);
        }
    }
    return img;
}

Image GenCompSpan() {
    Image img = GenMetal();
    // Recessed screen bezel
    DrawRect(img, 6, 8, 52, 28, PackRGBA(20, 22, 26));
    DrawRect(img, 8, 10, 48, 24, PackRGBA(8, 28, 34));
    // Waveform / text lines on CRT
    for (int x = 10; x < 54; ++x) {
        int wave = 21 + static_cast<int>(std::sin(x * 0.45) * 5.0);
        img.pixels[wave * 64 + x] = PackRGBA(64, 245, 220);
        if (x % 3 != 0 && x < 48) {
            img.pixels[14 * 64 + x] = PackRGBA(40, 190, 120);
            if (x < 40) img.pixels[17 * 64 + x] = PackRGBA(30, 150, 96);
        }
    }
    // Lower status LEDs & buttons
    DrawRect(img, 8, 42, 48, 14, PackRGBA(36, 38, 42));
    uint32_t leds[] = {
        PackRGBA(255, 60, 40), PackRGBA(255, 200, 40),
        PackRGBA(60, 255, 100), PackRGBA(60, 200, 255)
    };
    for (int i = 0; i < 4; ++i) {
        DrawRect(img, 12 + i * 11, 46, 6, 5, leds[i]);
    }
    return img;
}

Image GenDoor() {
    // 128x160 single massive blast door panel (no awkward mid-door horizontal repeat!)
    constexpr int W = 128;
    constexpr int H = 160;
    Image img = MakeImage(W, H);
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            int n = static_cast<int>(Hash2(x, y, 5) % 13) - 6;
            int r = 86 + n, g = 90 + n, b = 96 + n;
            // Hazard chevrons at top header and bottom sill only
            if (y < 10 || y >= H - 10) {
                bool yellow = ((x + y) / 8) % 2 == 0;
                r = yellow ? 215 + n : 26 + n;
                g = yellow ? 168 + n : 24 + n;
                b = 22;
            } else if (x < 6 || x >= W - 6) {
                // Heavy steel frame edge
                r = 46 + n; g = 48 + n; b = 52 + n;
            } else {
                // Center vertical blast door seam
                if (std::abs(x - W / 2) <= 1) { r = 20; g = 20; b = 22; }
                else if (std::abs(x - W / 2) == 2) { r += 26; g += 26; b += 28; }
                // Recessed armor ribs across the blast door
                if (y == 48 || y == 49 || y == 110 || y == 111) { r -= 34; g -= 34; b -= 32; }
                else if (y == 50 || y == 112) { r += 24; g += 24; b += 26; }
                // Outer recessed door panels
                if ((x >= 16 && x <= 48 && y >= 22 && y <= 40) ||
                    (x >= 80 && x <= 112 && y >= 22 && y <= 40) ||
                    (x >= 16 && x <= 48 && y >= 120 && y <= 140) ||
                    (x >= 80 && x <= 112 && y >= 120 && y <= 140)) {
                    r -= 18; g -= 18; b -= 16;
                }
                // Amber pneumatic lock clasps near center
                if (std::abs(x - W / 2) >= 7 && std::abs(x - W / 2) <= 13 && y >= 68 && y <= 92) {
                    r = 245; g = 182; b = 42;
                } else if (std::abs(x - W / 2) >= 5 && std::abs(x - W / 2) <= 15 && y >= 66 && y <= 94) {
                    r = 32; g = 34; b = 38;
                }
            }
            img.pixels[static_cast<size_t>(y) * W + x] = ShadeRGB(r, g, b, 0);
        }
    }
    return img;
}

Image GenDoorTrack() {
    Image img = MakeImage(64, 64);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            int rib = (x % 8 < 2) ? -25 : ((x % 8 == 2) ? 16 : 0);
            int n = static_cast<int>(Hash2(x, y, 6) % 11) - 5;
            img.pixels[y * 64 + x] = ShadeRGB(52 + rib + n, 52 + rib + n, 56 + rib + n, 0);
        }
    }
    return img;
}

Image GenHazard() {
    Image img = MakeImage(64, 64);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            int n = static_cast<int>(Hash2(x, y, 7) % 13) - 6;
            bool yellow = ((x + y) / 8) % 2 == 0;
            if (yellow) img.pixels[y * 64 + x] = ShadeRGB(205, 158, 22, n);
            else img.pixels[y * 64 + x] = ShadeRGB(30, 28, 26, n);
        }
    }
    return img;
}

Image GenBrick() {
    Image img = MakeImage(64, 64);
    for (int y = 0; y < 64; ++y) {
        int row = y / 8;
        int off = (row % 2) * 8;
        for (int x = 0; x < 64; ++x) {
            bool mortar = (y % 8 == 0) || ((x + off) % 16 == 0);
            int n = static_cast<int>(Hash2(x, y, 8) % 21) - 10;
            int bn = static_cast<int>(Hash2((x + off) / 16, row, 18) % 24) - 12;
            if (mortar) {
                img.pixels[y * 64 + x] = ShadeRGB(34, 24, 22, n / 2);
            } else {
                img.pixels[y * 64 + x] = ShadeRGB(118 + bn, 56 + bn / 2, 46 + bn / 2, n);
            }
        }
    }
    return img;
}

Image GenExitWall() {
    // 128x112 single centered exit portal panel matching the Exit Chamber north recess
    constexpr int W = 128;
    constexpr int H = 112;
    Image img = MakeImage(W, H);
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            int n = static_cast<int>(Hash2(x, y, 31) % 11) - 5;
            int r = 56 + n, g = 60 + n, b = 66 + n;
            if (x < 6 || x >= W - 6 || y < 6 || y >= H - 6) {
                r = 34 + n; g = 36 + n; b = 40 + n;
            }
            if ((x == 6 || x == W - 7) && y >= 6 && y < H - 6) { r += 26; g += 26; b += 28; }
            if ((y == 6 || y == H - 7) && x >= 6 && x < W - 6) { r += 26; g += 26; b += 28; }
            img.pixels[static_cast<size_t>(y) * W + x] = ShadeRGB(r, g, b, 0);
        }
    }
    // Glowing green EXIT sign bezel
    DrawRect(img, 18, 16, 92, 46, PackRGBA(12, 24, 16));
    DrawRect(img, 21, 19, 86, 40, PackRGBA(36, 178, 64));
    DrawRect(img, 24, 22, 80, 34, PackRGBA(10, 34, 16));

    auto draw_g = [&](const char** rows, int ox, int oy, int gw) {
        for (int r = 0; r < 5; ++r) {
            for (int c = 0; c < gw; ++c) {
                if (rows[r][c] == '1') {
                    DrawRect(img, ox + c * 3, oy + r * 4, 3, 4, PackRGBA(120, 255, 138));
                }
            }
        }
    };
    const char* E[] = {"1111","1000","1110","1000","1111"};
    const char* X[] = {"1001","1001","0110","1001","1001"};
    const char* I[] = {"111","010","010","010","111"};
    const char* T[] = {"11111","00100","00100","00100","00100"};
    draw_g(E, 30, 29, 4);
    draw_g(X, 47, 29, 4);
    draw_g(I, 64, 29, 3);
    draw_g(T, 78, 29, 5);

    // Recessed red exit switch console below the sign
    DrawRect(img, 42, 72, 44, 28, PackRGBA(28, 30, 34));
    DrawRect(img, 46, 76, 36, 20, PackRGBA(46, 48, 54));
    DrawRect(img, 52, 80, 24, 12, PackRGBA(225, 42, 32));
    DrawRect(img, 55, 82, 18, 8,  PackRGBA(255, 118, 78));
    return img;
}

Image GenSky() {
    Image img = MakeImage(256, 128);
    for (int y = 0; y < 128; ++y) {
        float t = static_cast<float>(y) / 127.0f;
        // Dramatic Mars-hell twilight gradient: deep indigo top -> crimson -> amber horizon
        int r, g, b;
        if (t < 0.5f) {
            float u = t * 2.0f;
            r = static_cast<int>(18 + u * 96);
            g = static_cast<int>(10 + u * 26);
            b = static_cast<int>(38 + u * 18);
        } else {
            float u = (t - 0.5f) * 2.0f;
            r = static_cast<int>(114 + u * 126);
            g = static_cast<int>(36 + u * 64);
            b = static_cast<int>(56 - u * 30);
        }
        for (int x = 0; x < 256; ++x) {
            int cloud = static_cast<int>(
                (std::sin(x * 0.06 + y * 0.14) + std::cos(x * 0.13 - y * 0.09)) * 8.0);
            img.pixels[y * 256 + x] = ShadeRGB(r + cloud, g + cloud / 2, b + cloud / 3, 0);
        }
    }
    // Stars in upper sky
    for (int i = 0; i < 65; ++i) {
        int sx = static_cast<int>(Hash2(i, 1, 777) % 256);
        int sy = static_cast<int>(Hash2(i, 2, 777) % 52);
        img.pixels[sy * 256 + sx] = PackRGBA(255, 240, 210);
    }
    // Distant jagged Mars mountain silhouette
    for (int x = 0; x < 256; ++x) {
        double a = static_cast<double>(x) / 256.0 * kTwoPi;
        int ridge = 92 - static_cast<int>(
            14.0 * std::abs(std::sin(a * 3.0)) +
            9.0 * std::abs(std::sin(a * 7.0 + 1.2)) +
            4.0 * std::sin(a * 17.0));
        for (int y = ridge; y < 128; ++y) {
            int n = static_cast<int>(Hash2(x, y, 888) % 10) - 5;
            img.pixels[y * 256 + x] = ShadeRGB(28 + n, 14 + n / 2, 16 + n / 2, 0);
        }
    }
    return img;
}

// ============================================================================
// Procedural Flats (64x64)
// ============================================================================

Image GenFloor1() {
    Image img = MakeImage(64, 64);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            int n = static_cast<int>(Hash2(x, y, 11) % 13) - 6;
            bool seam = (x % 32 == 0 || y % 32 == 0);
            bool hi = (x % 32 == 1 || y % 32 == 1);
            int v = 64 + n;
            if (seam) v -= 28;
            else if (hi) v += 14;
            // Subtle diamond tread
            if ((x % 8 == 3 && y % 8 == 3) || (x % 8 == 7 && y % 8 == 7)) v += 10;
            img.pixels[y * 64 + x] = ShadeRGB(v + 4, v + 2, v, 0);
        }
    }
    return img;
}

Image GenFloor2() {
    Image img = MakeImage(64, 64);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            int n = static_cast<int>(Hash2(x, y, 12) % 17) - 8;
            bool hex = ((x % 16 == 0) || (y % 16 == 0));
            int r = 82 + n, g = 74 + n, b = 64 + n;
            if (hex) { r -= 24; g -= 22; b -= 20; }
            img.pixels[y * 64 + x] = ShadeRGB(r, g, b, 0);
        }
    }
    return img;
}

Image GenCeil1() {
    Image img = MakeImage(64, 64);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            int n = static_cast<int>(Hash2(x, y, 13) % 9) - 4;
            int v = 46 + n;
            if (x % 16 < 2 || y % 16 < 2) v -= 14;
            else if (x % 16 == 2 || y % 16 == 2) v += 10;
            img.pixels[y * 64 + x] = ShadeRGB(v, v + 2, v + 6, 0);
        }
    }
    return img;
}

Image GenLightFlat() {
    Image img = GenCeil1();
    DrawRect(img, 12, 12, 40, 40, PackRGBA(220, 230, 185));
    DrawRect(img, 16, 16, 32, 32, PackRGBA(255, 250, 225));
    return img;
}

Image GenLavaFlat() {
    Image img = MakeImage(64, 64);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            double v = std::sin(x * 0.2) + std::cos(y * 0.2) +
                       0.6 * std::sin((x + y) * 0.31);
            int n = static_cast<int>(Hash2(x, y, 14) % 16) - 8;
            if (v > 0.6) {
                img.pixels[y * 64 + x] = ShadeRGB(255, 210 + n, 60, 0);
            } else if (v > -0.3) {
                img.pixels[y * 64 + x] = ShadeRGB(220 + n, 96 + n, 18, 0);
            } else {
                img.pixels[y * 64 + x] = ShadeRGB(130 + n, 26, 8, 0);
            }
        }
    }
    return img;
}

Image GenStepFlat() {
    Image img = MakeImage(64, 64);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            int n = static_cast<int>(Hash2(x, y, 15) % 11) - 5;
            bool rib = (x % 8 < 2) || (y % 8 < 2);
            int v = rib ? 92 : 68;
            img.pixels[y * 64 + x] = ShadeRGB(v + 8 + n, v + 4 + n, v - 4 + n, 0);
        }
    }
    return img;
}

// ============================================================================
// Procedural Pixel-Art Sprites (Enemies, Projectiles, Pickups, Props)
// ============================================================================

Image GenTrooperSprite() {
    Image img = MakeImage(32, 48);
    // Boots
    DrawRect(img, 8, 40, 6, 8, PackRGBA(42, 42, 40));
    DrawRect(img, 18, 40, 6, 8, PackRGBA(42, 42, 40));
    // Legs (olive armor)
    DrawRect(img, 9, 28, 5, 13, PackRGBA(74, 86, 54));
    DrawRect(img, 18, 28, 5, 13, PackRGBA(74, 86, 54));
    // Torso armor
    DrawRect(img, 7, 15, 18, 14, PackRGBA(88, 102, 62));
    DrawRect(img, 10, 17, 12, 8, PackRGBA(112, 126, 78));
    // Shoulders
    DrawRect(img, 4, 15, 5, 9, PackRGBA(64, 76, 48));
    DrawRect(img, 23, 15, 5, 9, PackRGBA(64, 76, 48));
    // Rifle held across chest
    DrawRect(img, 4, 22, 14, 3, PackRGBA(48, 48, 52));
    DrawRect(img, 2, 23, 4, 2, PackRGBA(120, 120, 128));
    // Helmet & creepy glowing eyes
    DrawEllipse(img, 15.5f, 9.0f, 6.0f, 6.5f, PackRGBA(68, 82, 50));
    DrawRect(img, 11, 7, 10, 6, PackRGBA(155, 115, 95));
    DrawRect(img, 12, 9, 3, 2, PackRGBA(255, 45, 30));
    DrawRect(img, 17, 9, 3, 2, PackRGBA(255, 45, 30));
    return img;
}

Image GenImpSprite() {
    Image img = MakeImage(32, 48);
    // Claws / legs (leathery brown-red)
    DrawRect(img, 8, 38, 6, 10, PackRGBA(105, 58, 36));
    DrawRect(img, 18, 38, 6, 10, PackRGBA(105, 58, 36));
    DrawRect(img, 9, 27, 5, 12, PackRGBA(126, 68, 42));
    DrawRect(img, 18, 27, 5, 12, PackRGBA(126, 68, 42));
    // Muscular torso
    DrawEllipse(img, 15.5f, 21.0f, 9.0f, 9.5f, PackRGBA(136, 74, 46));
    DrawEllipse(img, 15.5f, 22.0f, 5.5f, 6.5f, PackRGBA(162, 92, 58));
    // Raised arms with glowing fireball hints
    DrawRect(img, 2, 16, 6, 12, PackRGBA(122, 64, 40));
    DrawRect(img, 24, 16, 6, 12, PackRGBA(122, 64, 40));
    DrawCircle(img, 4, 15, 3, PackRGBA(255, 180, 40));
    // Head + horns
    DrawEllipse(img, 15.5f, 9.0f, 6.0f, 6.0f, PackRGBA(140, 74, 44));
    DrawRect(img, 9, 2, 3, 5, PackRGBA(220, 205, 175));
    DrawRect(img, 20, 2, 3, 5, PackRGBA(220, 205, 175));
    // Eyes & teeth
    DrawRect(img, 12, 7, 2, 2, PackRGBA(255, 240, 40));
    DrawRect(img, 18, 7, 2, 2, PackRGBA(255, 240, 40));
    DrawRect(img, 13, 12, 6, 2, PackRGBA(240, 230, 210));
    return img;
}

Image GenBaronSprite() {
    Image img = MakeImage(40, 56);
    // Hooves & muscular legs
    DrawRect(img, 9, 46, 8, 10, PackRGBA(62, 38, 30));
    DrawRect(img, 23, 46, 8, 10, PackRGBA(62, 38, 30));
    DrawRect(img, 9, 32, 8, 15, PackRGBA(125, 76, 52));
    DrawRect(img, 23, 32, 8, 15, PackRGBA(125, 76, 52));
    // Crimson chest
    DrawEllipse(img, 19.5f, 23.0f, 12.5f, 11.5f, PackRGBA(168, 44, 46));
    DrawEllipse(img, 19.5f, 22.0f, 7.5f, 7.5f, PackRGBA(205, 68, 64));
    // Heavy arms + green plasma claws
    DrawRect(img, 2, 16, 7, 16, PackRGBA(152, 42, 44));
    DrawRect(img, 31, 16, 7, 16, PackRGBA(152, 42, 44));
    DrawCircle(img, 5, 30, 4, PackRGBA(95, 255, 110));
    DrawCircle(img, 35, 30, 4, PackRGBA(95, 255, 110));
    // Horned head
    DrawEllipse(img, 19.5f, 10.0f, 7.5f, 7.0f, PackRGBA(175, 48, 48));
    DrawRect(img, 8, 1, 4, 8, PackRGBA(230, 218, 185));
    DrawRect(img, 28, 1, 4, 8, PackRGBA(230, 218, 185));
    DrawRect(img, 14, 8, 4, 2, PackRGBA(255, 255, 90));
    DrawRect(img, 22, 8, 4, 2, PackRGBA(255, 255, 90));
    DrawRect(img, 15, 13, 10, 2, PackRGBA(240, 230, 215));
    return img;
}

Image GenOrbSprite(uint32_t outer, uint32_t mid, uint32_t core) {
    Image img = MakeImage(20, 20);
    DrawCircle(img, 10, 10, 8, outer);
    DrawCircle(img, 10, 10, 5, mid);
    DrawCircle(img, 10, 10, 3, core);
    return img;
}

Image GenMedikitSprite() {
    Image img = MakeImage(24, 20);
    DrawRect(img, 2, 4, 20, 16, PackRGBA(225, 225, 220));
    DrawRect(img, 2, 4, 20, 2, PackRGBA(250, 250, 245));
    DrawRect(img, 2, 18, 20, 2, PackRGBA(155, 155, 150));
    DrawRect(img, 8, 2, 8, 3, PackRGBA(90, 90, 95));
    // Red cross
    DrawRect(img, 10, 7, 4, 10, PackRGBA(220, 28, 28));
    DrawRect(img, 7, 10, 10, 4, PackRGBA(220, 28, 28));
    return img;
}

Image GenAmmoSprite() {
    Image img = MakeImage(22, 16);
    DrawRect(img, 2, 3, 18, 13, PackRGBA(88, 98, 56));
    DrawRect(img, 2, 3, 18, 2, PackRGBA(126, 138, 82));
    DrawRect(img, 4, 8, 14, 2, PackRGBA(225, 190, 40));
    DrawRect(img, 2, 14, 18, 2, PackRGBA(48, 54, 30));
    return img;
}

Image GenShellsSprite() {
    Image img = MakeImage(22, 14);
    DrawRect(img, 2, 3, 18, 11, PackRGBA(168, 42, 36));
    DrawRect(img, 2, 3, 18, 2, PackRGBA(210, 72, 62));
    for (int i = 0; i < 4; ++i) {
        DrawRect(img, 4 + i * 4, 6, 3, 6, PackRGBA(240, 205, 55));
        DrawRect(img, 4 + i * 4, 6, 3, 2, PackRGBA(205, 40, 35));
    }
    return img;
}

Image GenArmorSprite() {
    Image img = MakeImage(26, 26);
    DrawRect(img, 5, 4, 16, 20, PackRGBA(32, 92, 195));
    DrawRect(img, 7, 6, 12, 16, PackRGBA(58, 135, 240));
    DrawRect(img, 9, 4, 8, 4, 0x00000000); // neck cutout
    DrawRect(img, 10, 10, 6, 6, PackRGBA(115, 185, 255));
    DrawRect(img, 5, 16, 16, 2, PackRGBA(24, 52, 120));
    return img;
}

Image GenShotgunPickupSprite() {
    Image img = MakeImage(36, 14);
    DrawRect(img, 2, 7, 10, 5, PackRGBA(120, 72, 36)); // wood stock
    DrawRect(img, 11, 5, 22, 4, PackRGBA(145, 150, 158)); // barrel
    DrawRect(img, 18, 8, 9, 3, PackRGBA(95, 58, 28)); // pump grip
    DrawRect(img, 12, 4, 20, 1, PackRGBA(210, 215, 225)); // highlight
    return img;
}

Image GenKeySprite() {
    Image img = MakeImage(18, 18);
    DrawRect(img, 3, 3, 12, 12, PackRGBA(255, 220, 40));
    DrawRect(img, 5, 5, 8, 8, PackRGBA(255, 248, 150));
    DrawRect(img, 6, 7, 6, 4, PackRGBA(190, 130, 10));
    return img;
}

Image GenBarrelSprite() {
    Image img = MakeImage(24, 34);
    DrawRect(img, 4, 4, 16, 28, PackRGBA(92, 98, 90));
    DrawRect(img, 6, 4, 6, 28, PackRGBA(120, 126, 116));
    DrawRect(img, 4, 10, 16, 2, PackRGBA(58, 60, 56));
    DrawRect(img, 4, 22, 16, 2, PackRGBA(58, 60, 56));
    // Glowing green sludge top
    DrawEllipse(img, 11.5f, 4.0f, 7.5f, 2.5f, PackRGBA(95, 245, 65));
    DrawEllipse(img, 11.5f, 4.0f, 4.0f, 1.5f, PackRGBA(195, 255, 140));
    return img;
}

Image GenPuffSprite() {
    Image img = MakeImage(12, 12);
    DrawCircle(img, 6, 6, 4, PackRGBA(190, 190, 175));
    DrawCircle(img, 6, 6, 2, PackRGBA(255, 250, 200));
    return img;
}

// ============================================================================
// Grid-Room BSP Map Compiler
// ============================================================================

struct RoomDef {
    int x0, y0, x1, y1;
    double floor_h, ceil_h;
    int light;
    std::string floor_tex;
    std::string ceil_tex;
    std::string wall_tex;
    std::string upper_tex;
    std::string lower_tex;
    SectorSpecial special = SectorSpecial::None;
    bool is_door = false;
    LineSpecial door_special = LineSpecial::None;
    int sector_idx = -1;
};

struct RawSeg {
    double x1, y1, x2, y2; // clockwise around room so room is on RIGHT side
    int room_idx;
    int back_room_idx; // -1 if 1-sided wall
    bool is_exit = false;
};

struct RectRef {
    int room_idx;
    int x0, y0, x1, y1;
};

// Recursively builds a guaranteed-valid axis-aligned BSP tree over non-overlapping rooms.
uint16_t BuildBspNode(MapData& map, const std::vector<RectRef>& rects,
                      const std::vector<std::vector<RawSeg>>& room_segs) {
    if (rects.empty()) {
        return kSubsectorFlag;
    }
    if (rects.size() == 1) {
        int ridx = rects[0].room_idx;
        Subsector ss;
        ss.first_seg = static_cast<int>(map.segs.size());
        const auto& rsegs = room_segs[ridx];
        ss.seg_count = static_cast<int>(rsegs.size());

        for (const auto& rs : rsegs) {
            int v1 = static_cast<int>(map.vertices.size());
            map.vertices.push_back({rs.x1, rs.y1});
            int v2 = static_cast<int>(map.vertices.size());
            map.vertices.push_back({rs.x2, rs.y2});

            Seg seg;
            seg.v1 = v1;
            seg.v2 = v2;
            seg.angle = std::atan2(rs.y2 - rs.y1, rs.x2 - rs.x1);
            seg.linedef = rs.room_idx; // overwritten below via segment->linedef mapping
            seg.front_sector = ridx;
            seg.back_sector = rs.back_room_idx;
            seg.side = 0;
            seg.offset = 0.0;
            map.segs.push_back(seg);
        }

        uint16_t ss_idx = static_cast<uint16_t>(map.subsectors.size());
        map.subsectors.push_back(ss);
        return static_cast<uint16_t>(kSubsectorFlag | ss_idx);
    }

    // Collect candidate X and Y split coordinates from rect boundaries
    std::vector<int> xs, ys;
    for (const auto& r : rects) {
        xs.push_back(r.x0);
        xs.push_back(r.x1);
        ys.push_back(r.y0);
        ys.push_back(r.y1);
    }
    std::sort(xs.begin(), xs.end());
    xs.erase(std::unique(xs.begin(), xs.end()), xs.end());
    std::sort(ys.begin(), ys.end());
    ys.erase(std::unique(ys.begin(), ys.end()), ys.end());

    // Find a clean non-splitting axis line that best balances left & right counts
    bool found = false;
    bool best_vertical = true;
    int best_coord = 0;
    int best_diff = 1000000;

    auto try_axis = [&](const std::vector<int>& coords, bool vertical) {
        for (int c : coords) {
            int left = 0, right = 0;
            bool straddles = false;
            for (const auto& r : rects) {
                int lo = vertical ? r.x0 : r.y0;
                int hi = vertical ? r.x1 : r.y1;
                if (hi <= c) {
                    if (vertical) ++left; else ++right;
                } else if (lo >= c) {
                    if (vertical) ++right; else ++left;
                } else {
                    straddles = true;
                    break;
                }
            }
            if (!straddles && left > 0 && right > 0) {
                int diff = std::abs(left - right);
                if (diff < best_diff) {
                    best_diff = diff;
                    best_vertical = vertical;
                    best_coord = c;
                    found = true;
                }
            }
        }
    };

    try_axis(xs, true);
    try_axis(ys, false);

    // Fallback: split by centroid median if no zero-straddle line exists
    std::vector<RectRef> left_list, right_list;
    BspNode node;
    if (found) {
        if (best_vertical) {
            node.x = static_cast<double>(best_coord);
            node.y = 0.0;
            node.dx = 0.0;
            node.dy = 1.0; // cross = best_coord - px -> px < best_coord goes left(1)
            for (const auto& r : rects) {
                if (r.x1 <= best_coord) left_list.push_back(r);
                else right_list.push_back(r);
            }
        } else {
            node.x = 0.0;
            node.y = static_cast<double>(best_coord);
            node.dx = 1.0;
            node.dy = 0.0; // cross = py - best_coord -> py >= best_coord goes left(1)
            for (const auto& r : rects) {
                if (r.y1 <= best_coord) right_list.push_back(r);
                else left_list.push_back(r);
            }
        }
    } else {
        // Simple fallback: split sorted list in half by X center
        std::vector<RectRef> sorted = rects;
        std::sort(sorted.begin(), sorted.end(), [](const RectRef& a, const RectRef& b) {
            return (a.x0 + a.x1) < (b.x0 + b.x1);
        });
        size_t mid = sorted.size() / 2;
        int split_x = sorted[mid].x0;
        node.x = static_cast<double>(split_x);
        node.y = 0.0;
        node.dx = 0.0;
        node.dy = 1.0;
        for (size_t i = 0; i < sorted.size(); ++i) {
            if (i < mid) left_list.push_back(sorted[i]);
            else right_list.push_back(sorted[i]);
        }
    }

    auto compute_bbox = [](const std::vector<RectRef>& list, double out[4]) {
        double minx = 1e9, maxx = -1e9, miny = 1e9, maxy = -1e9;
        for (const auto& r : list) {
            minx = std::min(minx, static_cast<double>(r.x0));
            maxx = std::max(maxx, static_cast<double>(r.x1));
            miny = std::min(miny, static_cast<double>(r.y0));
            maxy = std::max(maxy, static_cast<double>(r.y1));
        }
        out[0] = maxy; out[1] = miny; out[2] = minx; out[3] = maxx;
    };

    compute_bbox(right_list, node.bbox[0]);
    compute_bbox(left_list, node.bbox[1]);

    node.children[0] = BuildBspNode(map, right_list, room_segs);
    node.children[1] = BuildBspNode(map, left_list, room_segs);

    uint16_t idx = static_cast<uint16_t>(map.nodes.size());
    map.nodes.push_back(node);
    return idx;
}

} // namespace

void GenerateProceduralAssets(DoomAssets& assets) {
    // Wall textures
    assets.RegisterTexture("STARTAN", GenStartan());
    assets.RegisterTexture("BROWNGRN", GenBrownBunker());
    assets.RegisterTexture("METAL", GenMetal());
    assets.RegisterTexture("COMPSPAN", GenCompSpan());
    assets.RegisterTexture("DOOR1", GenDoor());
    assets.RegisterTexture("DOORTRAK", GenDoorTrack());
    assets.RegisterTexture("HAZARD", GenHazard());
    assets.RegisterTexture("BRICK", GenBrick());
    assets.RegisterTexture("EXITWALL", GenExitWall());
    assets.RegisterTexture("SKY1", GenSky());

    // Flats
    assets.RegisterFlat("FLOOR1", GenFloor1());
    assets.RegisterFlat("FLOOR2", GenFloor2());
    assets.RegisterFlat("CEIL1", GenCeil1());
    assets.RegisterFlat("LIGHT1", GenLightFlat());
    assets.RegisterFlat("NUKAGE1", GenLavaFlat());
    assets.RegisterFlat("STEP1", GenStepFlat());

    // Sprites
    assets.RegisterSprite("TROOPER", GenTrooperSprite());
    assets.RegisterSprite("IMP", GenImpSprite());
    assets.RegisterSprite("BARON", GenBaronSprite());
    assets.RegisterSprite("FIREBALL", GenOrbSprite(
        PackRGBA(220, 60, 12), PackRGBA(255, 165, 30), PackRGBA(255, 250, 180)));
    assets.RegisterSprite("PLASMA", GenOrbSprite(
        PackRGBA(20, 110, 240), PackRGBA(80, 215, 255), PackRGBA(225, 255, 255)));
    assets.RegisterSprite("MEDIKIT", GenMedikitSprite());
    assets.RegisterSprite("AMMO", GenAmmoSprite());
    assets.RegisterSprite("SHELLS", GenShellsSprite());
    assets.RegisterSprite("ARMOR", GenArmorSprite());
    assets.RegisterSprite("SHOTGUN", GenShotgunPickupSprite());
    assets.RegisterSprite("KEY", GenKeySprite());
    assets.RegisterSprite("BARREL", GenBarrelSprite());
    assets.RegisterSprite("PUFF", GenPuffSprite());
}

MapData BuildProceduralMap() {
    MapData map;
    map.name = "HANGAR 0";
    map.is_procedural = true;

    std::vector<RoomDef> rooms;
    auto add_room = [&](int x0, int y0, int x1, int y1, double fh, double ch, int light,
                        const char* ftex, const char* ctex, const char* wtex,
                        SectorSpecial sp = SectorSpecial::None,
                        bool is_door = false,
                        LineSpecial dsp = LineSpecial::None) -> int {
        RoomDef r;
        r.x0 = x0; r.y0 = y0; r.x1 = x1; r.y1 = y1;
        r.floor_h = fh; r.ceil_h = ch; r.light = light;
        r.floor_tex = ftex; r.ceil_tex = ctex; r.wall_tex = wtex;
        r.upper_tex = is_door ? "DOOR1" : wtex;
        r.lower_tex = "HAZARD";
        r.special = sp;
        r.is_door = is_door;
        r.door_special = dsp;
        int idx = static_cast<int>(rooms.size());
        r.sector_idx = idx;
        rooms.push_back(r);
        return idx;
    };

    // ------------------------------------------------------------------
    // Exact non-overlapping convex grid layout for "HANGAR 0"
    // ------------------------------------------------------------------

    // 1. Starting Hangar (y: 0..320) split into 3 X-strips for raised side ledges & skylight
    add_room(256,   0, 384, 320,  16, 128, 175, "FLOOR2", "CEIL1",  "COMPSPAN", SectorSpecial::Flicker); // 0: West ledge
    add_room(384,   0, 640, 192,   0, 144, 210, "FLOOR1", "LIGHT1", "STARTAN");                          // 1: Start south bay
    add_room(384, 192, 640, 320,   0, 160, 225, "FLOOR1", "F_SKY1", "STARTAN");                          // 2: Start skylight bay
    add_room(640,   0, 768, 320,  16, 128, 180, "FLOOR2", "CEIL1",  "COMPSPAN");                         // 3: East ledge

    // 2. North Blast Door 1 (y: 320..352)
    add_room(448, 320, 576, 352,   0,   0, 195, "STEP1",  "CEIL1",  "DOORTRAK",
             SectorSpecial::None, true, LineSpecial::DoorNormal); // 4: Door 1

    // 3. Central Atrium (y: 352..704, x: 128..896) as 3x3 around glowing lava pit!
    add_room(128, 352, 384, 464,   0, 160, 185, "FLOOR2", "CEIL1",  "BROWNGRN"); // 5: SW
    add_room(384, 352, 640, 464,   0, 160, 195, "FLOOR1", "CEIL1",  "BROWNGRN"); // 6: S
    add_room(640, 352, 896, 464,   0, 160, 185, "FLOOR2", "CEIL1",  "BROWNGRN"); // 7: SE
    add_room(128, 464, 384, 592,   0, 160, 180, "FLOOR2", "CEIL1",  "STARTAN");  // 8: W
    add_room(384, 464, 640, 592, -20, 168, 220, "NUKAGE1","F_SKY1", "HAZARD", SectorSpecial::DamageFloor); // 9: Lava Pit!
    add_room(640, 464, 896, 592,   0, 160, 180, "FLOOR2", "CEIL1",  "STARTAN");  // 10: E
    add_room(128, 592, 384, 704,   0, 160, 185, "FLOOR2", "CEIL1",  "BROWNGRN"); // 11: NW
    add_room(384, 592, 640, 704,   0, 160, 195, "FLOOR1", "CEIL1",  "BROWNGRN"); // 12: N
    add_room(640, 592, 896, 704,   0, 160, 185, "FLOOR2", "CEIL1",  "BROWNGRN"); // 13: NE

    // 4. West Armory Door & Room (x: -160..128)
    add_room(  96, 464, 128, 592,  0,   0, 175, "STEP1",  "CEIL1",  "DOORTRAK",
             SectorSpecial::None, true, LineSpecial::DoorNormal); // 14: West Door
    add_room(-160, 384,  96, 672,  0, 128, 168, "FLOOR1", "CEIL1",  "METAL", SectorSpecial::Pulse); // 15: West Armory

    // 5. East Reactor Door & Room (x: 896..1184)
    add_room( 896, 464,  928, 592,  0,   0, 190, "STEP1",  "CEIL1",  "DOORTRAK",
             SectorSpecial::None, true, LineSpecial::DoorNormal); // 16: East Door
    add_room( 928, 384, 1184, 672, 16, 168, 225, "FLOOR2", "F_SKY1", "COMPSPAN", SectorSpecial::Strobe); // 17: East Reactor

    // 6. North Stair Threshold & Exit Chamber (y: 704..992)
    add_room(448, 704, 576, 736,  16, 144, 195, "STEP1",  "CEIL1",  "METAL"); // 18: Step threshold
    add_room(320, 736, 704, 992,  32, 144, 200, "FLOOR2", "CEIL1",  "BRICK"); // 19: Exit Chamber

    // Create Sector entries
    map.sectors.reserve(rooms.size());
    for (const auto& r : rooms) {
        Sector s;
        s.floor_height = r.floor_h;
        s.ceil_height = r.ceil_h;
        s.base_floor = r.floor_h;
        s.base_ceil = r.is_door ? 112.0 : r.ceil_h;
        s.floor_tex = r.floor_tex;
        s.ceil_tex = r.ceil_tex;
        s.light_level = r.light;
        s.base_light = r.light;
        s.special = r.special;
        s.is_door = r.is_door;
        s.door_open = false;
        s.door_target = 0.0;
        map.sectors.push_back(std::move(s));
    }

    // Build exact split segs & linedefs for every room edge by splitting at neighbor intervals
    std::vector<std::vector<RawSeg>> room_segs(rooms.size());
    auto emit_edge_splits = [&](int r_idx, bool horizontal, int fixed_c, int c0, int c1, int dir_sign) {
        const auto& r = rooms[r_idx];
        // Gather all neighbor intervals along this collinear boundary
        struct Interval { int a, b, neighbor; };
        std::vector<Interval> cuts;
        for (int j = 0; j < static_cast<int>(rooms.size()); ++j) {
            if (j == r_idx) continue;
            const auto& nb = rooms[j];
            if (horizontal) {
                int nb_edge = (dir_sign > 0) ? nb.y0 : nb.y1;
                if (nb_edge != fixed_c) continue;
                int oa = std::max(c0, nb.x0);
                int ob = std::min(c1, nb.x1);
                if (oa < ob) cuts.push_back({oa, ob, j});
            } else {
                int nb_edge = (dir_sign > 0) ? nb.x0 : nb.x1;
                if (nb_edge != fixed_c) continue;
                int oa = std::max(c0, nb.y0);
                int ob = std::min(c1, nb.y1);
                if (oa < ob) cuts.push_back({oa, ob, j});
            }
        }
        std::sort(cuts.begin(), cuts.end(), [](const Interval& a, const Interval& b) {
            return a.a < b.a;
        });

        std::vector<Interval> parts;
        int cur = c0;
        for (const auto& cut : cuts) {
            if (cut.a > cur) parts.push_back({cur, cut.a, -1});
            parts.push_back(cut);
            cur = cut.b;
        }
        if (cur < c1) parts.push_back({cur, c1, -1});

        for (const auto& p : parts) {
            RawSeg rs{};
            rs.room_idx = r_idx;
            rs.back_room_idx = p.neighbor;
            // Exit panel on north wall of Exit Chamber (room 19)
            if (r_idx == 19 && horizontal && fixed_c == r.y1 && p.neighbor == -1) {
                // Split center section [448, 576] for exit switch
                if (p.a < 448 && p.b > 576) {
                    RawSeg l1{static_cast<double>(p.a), static_cast<double>(fixed_c), 448.0, static_cast<double>(fixed_c), r_idx, -1, false};
                    RawSeg l2{448.0, static_cast<double>(fixed_c), 576.0, static_cast<double>(fixed_c), r_idx, -1, true};
                    RawSeg l3{576.0, static_cast<double>(fixed_c), static_cast<double>(p.b), static_cast<double>(fixed_c), r_idx, -1, false};
                    room_segs[r_idx].push_back(l1);
                    room_segs[r_idx].push_back(l2);
                    room_segs[r_idx].push_back(l3);
                    continue;
                }
            }
            if (horizontal) {
                if (dir_sign > 0) {
                    // North edge: west -> east (room interior on right/south)
                    rs.x1 = p.a; rs.y1 = fixed_c; rs.x2 = p.b; rs.y2 = fixed_c;
                } else {
                    // South edge: east -> west (room interior on right/north)
                    rs.x1 = p.b; rs.y1 = fixed_c; rs.x2 = p.a; rs.y2 = fixed_c;
                }
            } else {
                if (dir_sign > 0) {
                    // East edge: north -> south (room interior on right/west)
                    rs.x1 = fixed_c; rs.y1 = p.b; rs.x2 = fixed_c; rs.y2 = p.a;
                } else {
                    // West edge: south -> north (room interior on right/east)
                    rs.x1 = fixed_c; rs.y1 = p.a; rs.x2 = fixed_c; rs.y2 = p.b;
                }
            }
            room_segs[r_idx].push_back(rs);
        }
    };

    for (int i = 0; i < static_cast<int>(rooms.size()); ++i) {
        const auto& r = rooms[i];
        emit_edge_splits(i, true,  r.y1, r.x0, r.x1, +1); // North
        emit_edge_splits(i, false, r.x1, r.y0, r.y1, +1); // East
        emit_edge_splits(i, true,  r.y0, r.x0, r.x1, -1); // South
        emit_edge_splits(i, false, r.x0, r.y0, r.y1, -1); // West
    }

    // Build Linedefs & Sidedefs for every raw seg, keeping a mapping per (room, local_seg)
    std::vector<std::vector<int>> seg_to_linedef(rooms.size());
    for (int r_idx = 0; r_idx < static_cast<int>(rooms.size()); ++r_idx) {
        const auto& r = rooms[r_idx];
        seg_to_linedef[r_idx].reserve(room_segs[r_idx].size());
        for (const auto& rs : room_segs[r_idx]) {
            int lv1 = static_cast<int>(map.vertices.size());
            map.vertices.push_back({rs.x1, rs.y1});
            int lv2 = static_cast<int>(map.vertices.size());
            map.vertices.push_back({rs.x2, rs.y2});

            Sidedef fs;
            fs.sector = r_idx;
            if (rs.back_room_idx < 0) {
                fs.mid_tex = rs.is_exit ? "EXITWALL" : r.wall_tex;
            } else {
                const auto& br = rooms[rs.back_room_idx];
                fs.upper_tex = br.is_door ? "DOOR1" : r.upper_tex;
                fs.lower_tex = (br.floor_h > r.floor_h) ? "HAZARD" : r.lower_tex;
                fs.mid_tex = "-";
            }
            int fsd_idx = static_cast<int>(map.sidedefs.size());
            map.sidedefs.push_back(std::move(fs));

            int bsd_idx = -1;
            if (rs.back_room_idx >= 0) {
                Sidedef bs;
                bs.sector = rs.back_room_idx;
                bs.upper_tex = r.is_door ? "DOOR1" : rooms[rs.back_room_idx].upper_tex;
                bs.lower_tex = "HAZARD";
                bs.mid_tex = "-";
                bsd_idx = static_cast<int>(map.sidedefs.size());
                map.sidedefs.push_back(std::move(bs));
            }

            Linedef ld;
            ld.v1 = lv1;
            ld.v2 = lv2;
            ld.front_side = fsd_idx;
            ld.back_side = bsd_idx;
            ld.flags = (rs.back_room_idx < 0) ? kLineBlocking : kLineTwoSided;
            if (rs.is_exit) {
                ld.special = LineSpecial::ExitLevel;
            } else if (rs.back_room_idx >= 0 && rooms[rs.back_room_idx].is_door) {
                ld.special = rooms[rs.back_room_idx].door_special;
            }
            int ld_idx = static_cast<int>(map.linedefs.size());
            map.linedefs.push_back(ld);
            seg_to_linedef[r_idx].push_back(ld_idx);
        }
    }

    // Build BSP tree cleanly over all room rects
    std::vector<RectRef> rects;
    rects.reserve(rooms.size());
    for (int i = 0; i < static_cast<int>(rooms.size()); ++i) {
        rects.push_back({i, rooms[i].x0, rooms[i].y0, rooms[i].x1, rooms[i].y1});
    }
    BuildBspNode(map, rects, room_segs);

    // Fix each emitted Seg's linedef index (recorded room_idx temporarily during BuildBspNode)
    for (const auto& ss : map.subsectors) {
        if (ss.seg_count <= 0) continue;
        int r_idx = map.segs[ss.first_seg].linedef;
        for (int k = 0; k < ss.seg_count; ++k) {
            map.segs[ss.first_seg + k].linedef = seg_to_linedef[r_idx][k];
        }
    }

    // ------------------------------------------------------------------
    // Populate Things (Player, Enemies, Pickups, Explosive Barrels)
    // Using classic DOOM doomednums so loader & procedural map share logic!
    // ------------------------------------------------------------------
    auto add_thing = [&](double x, double y, double deg, int type) {
        map.things.push_back({x, y, DegreesToRadians(deg), type, 7});
    };

    // Player 1 start (facing north right down the hangar toward skylight & blast door!)
    add_thing(512, 72, 90, 1);

    // Starting Hangar items & flanking barrels
    add_thing(320, 160, 0, 2007); // Ammo clip on West ledge
    add_thing(704, 160, 0, 2011); // Stimpack on East ledge
    add_thing(420, 240, 0, 2035); // Explosive barrel
    add_thing(604, 240, 0, 2035); // Explosive barrel
    add_thing(512, 236, 0, 2001); // Shotgun right under the skylight!

    // Central Atrium enemies & pickups
    add_thing(256, 420, 270, 3004); // Trooper SW
    add_thing(768, 420, 270, 3004); // Trooper SE
    add_thing(300, 620, 270, 3001); // Imp NW
    add_thing(724, 620, 270, 3001); // Imp NE
    add_thing(512, 650, 270, 3001); // Imp guarding stairs
    add_thing(256, 528, 0,   2035); // Barrel
    add_thing(768, 528, 0,   2035); // Barrel
    add_thing(512, 412, 0,   2008); // Shotgun shells
    add_thing(200, 650, 0,   2012); // Medikit

    // West Armory
    add_thing(-40, 528, 0,   2019); // Blue Armor
    add_thing(-96, 440, 0,   2008); // Shells
    add_thing(-96, 616, 0,   2007); // Ammo
    add_thing(-32, 432, 0,   3004); // Trooper ambush
    add_thing(-32, 624, 0,   3001); // Imp ambush

    // East Reactor Bay
    add_thing(1060, 528, 180, 3003); // Baron guardian!
    add_thing(1120, 440, 180, 6);    // Yellow Keycard (custom code 6)
    add_thing(1120, 616, 180, 2012); // Medikit
    add_thing(996,  430, 0,   2035); // Barrel
    add_thing(996,  626, 0,   2035); // Barrel

    // Exit Chamber
    add_thing(512, 864, 270, 3003); // Boss Baron
    add_thing(396, 820, 270, 3001); // Escort Imp
    add_thing(628, 820, 270, 3001); // Escort Imp
    add_thing(380, 920, 0,   2012); // Medikit
    add_thing(644, 920, 0,   2008); // Shells

    map.ComputeBounds();
    return map;
}

} // namespace doom
