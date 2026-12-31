#include "render/hud.hpp"

#include "core/math.hpp"
#include "sound/music_backend.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace doom {

namespace {

// Crisp 3x5 bitmap font for compact 240x24 classic HUD labels and ammo tallies
const uint8_t* MiniGlyph(char c) {
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    static const uint8_t kSpace[5] = {0, 0, 0, 0, 0};
    static const uint8_t kDigits[10][5] = {
        {7, 5, 5, 5, 7}, // 0
        {2, 6, 2, 2, 7}, // 1
        {7, 1, 7, 4, 7}, // 2
        {7, 1, 7, 1, 7}, // 3
        {5, 5, 7, 1, 1}, // 4
        {7, 4, 7, 1, 7}, // 5
        {7, 4, 7, 5, 7}, // 6
        {7, 1, 1, 2, 2}, // 7
        {7, 5, 7, 5, 7}, // 8
        {7, 5, 7, 1, 7}, // 9
    };
    static const uint8_t kAlpha[26][5] = {
        {2, 5, 7, 5, 5}, // A
        {6, 5, 6, 5, 6}, // B
        {7, 4, 4, 4, 7}, // C
        {6, 5, 5, 5, 6}, // D
        {7, 4, 6, 4, 7}, // E
        {7, 4, 6, 4, 4}, // F
        {7, 4, 5, 5, 7}, // G
        {5, 5, 7, 5, 5}, // H
        {7, 2, 2, 2, 7}, // I
        {1, 1, 1, 5, 7}, // J
        {5, 5, 6, 5, 5}, // K
        {4, 4, 4, 4, 7}, // L
        {5, 7, 5, 5, 5}, // M
        {5, 7, 7, 5, 5}, // N
        {7, 5, 5, 5, 7}, // O
        {7, 5, 7, 4, 4}, // P
        {7, 5, 5, 7, 1}, // Q
        {6, 5, 6, 5, 5}, // R
        {7, 4, 7, 1, 7}, // S
        {7, 2, 2, 2, 2}, // T
        {5, 5, 5, 5, 7}, // U
        {5, 5, 5, 5, 2}, // V
        {5, 5, 5, 7, 5}, // W
        {5, 5, 2, 5, 5}, // X
        {5, 5, 2, 2, 2}, // Y
        {7, 1, 2, 4, 7}, // Z
    };
    static const uint8_t kPct[5]   = {5, 1, 2, 4, 5}; // %
    static const uint8_t kSlash[5] = {1, 1, 2, 4, 4}; // /
    static const uint8_t kMinus[5] = {0, 0, 7, 0, 0}; // -

    if (c >= '0' && c <= '9') return kDigits[c - '0'];
    if (c >= 'A' && c <= 'Z') return kAlpha[c - 'A'];
    if (c == '%') return kPct;
    if (c == '/') return kSlash;
    if (c == '-') return kMinus;
    return kSpace;
}

int MiniTextWidth(const std::string& text) {
    if (text.empty()) return 0;
    return static_cast<int>(text.size()) * 4 - 1;
}

void DrawMiniText(Framebuffer& fb, int x, int y, const std::string& text, uint32_t col,
                  bool shadow = true) {
    const uint32_t sh = PackRGBA(12, 12, 14);
    int cx = x;
    for (char c : text) {
        const uint8_t* g = MiniGlyph(c);
        for (int row = 0; row < 5; ++row) {
            for (int bit = 0; bit < 3; ++bit) {
                if (g[row] & (4 >> bit)) {
                    if (shadow) fb.PutPixel(cx + bit + 1, y + row + 1, sh);
                    fb.PutPixel(cx + bit, y + row, col);
                }
            }
        }
        cx += 4;
    }
}

void DrawMiniTextCentered(Framebuffer& fb, int cx, int y, const std::string& text, uint32_t col) {
    DrawMiniText(fb, cx - MiniTextWidth(text) / 2, y, text, col, true);
}

// Crisp 5x10 bold DOOM-style digits with subtle vertical shading and 1px shadow
void DrawBigHudValue(Framebuffer& fb, int x_right, int y, const std::string& text,
                     uint32_t col_top, uint32_t col_bot) {
    static const uint8_t kBoldDigit[10][5] = {
        {7, 5, 5, 5, 7}, // 0
        {2, 6, 2, 2, 7}, // 1
        {7, 1, 7, 4, 7}, // 2
        {7, 1, 7, 1, 7}, // 3
        {5, 5, 7, 1, 1}, // 4
        {7, 4, 7, 1, 7}, // 5
        {7, 4, 7, 5, 7}, // 6
        {7, 1, 1, 2, 2}, // 7
        {7, 5, 7, 5, 7}, // 8
        {7, 5, 7, 1, 7}, // 9
    };
    static const uint8_t kBoldPct[5]   = {5, 1, 2, 4, 5};
    static const uint8_t kBoldMinus[5] = {0, 0, 7, 0, 0};

    const uint32_t sh = PackRGBA(14, 8, 8);
    auto char_w = [](char c) { return (c == '%') ? 5 : 7; };
    int total_w = 0;
    for (char c : text) total_w += char_w(c);
    if (!text.empty()) total_w -= 1;

    int cx = x_right - total_w;
    for (char c : text) {
        const uint8_t* g = nullptr;
        int gw = 3;
        if (c >= '0' && c <= '9') g = kBoldDigit[c - '0'];
        else if (c == '%') { g = kBoldPct; gw = 3; }
        else if (c == '-') { g = kBoldMinus; gw = 3; }
        if (!g) { cx += 4; continue; }

        int sx = (c == '%') ? 1 : 2; // 2x horizontal thickness for crisp bold digits, 1x for %
        for (int row = 0; row < 5; ++row) {
            for (int bit = 0; bit < gw; ++bit) {
                if (!(g[row] & (4 >> bit))) continue;
                for (int sy = 0; sy < 2; ++sy) {
                    int py = y + row * 2 + sy;
                    uint32_t col = (row * 2 + sy < 5) ? col_top : col_bot;
                    for (int ox = 0; ox < sx; ++ox) {
                        int px = cx + bit * sx + ox;
                        fb.PutPixel(px + 1, py + 1, sh);
                        fb.PutPixel(px, py, col);
                    }
                }
            }
        }
        cx += (gw * sx) + 1;
    }
}

// Exact 2D box-filter rescale preserving aspect ratio (e.g. 320x32 -> 240x24 at 75% scale)
void BlitScaledUniform(Framebuffer& dst, int dst_x, int dst_y, int dst_w, int dst_h,
                       const Framebuffer& src) {
    const int src_w = src.Width();
    const int src_h = src.Height();
    const double sx_scale = static_cast<double>(src_w) / static_cast<double>(dst_w);
    const double sy_scale = static_cast<double>(src_h) / static_cast<double>(dst_h);
    const uint32_t* s_px = src.Data();
    uint32_t* d_px = dst.Data();

    for (int dy = 0; dy < dst_h; ++dy) {
        int py = dst_y + dy;
        if (py < 0 || py >= dst.Height()) continue;
        double sy0 = dy * sy_scale;
        double sy1 = (dy + 1) * sy_scale;
        int iy0 = static_cast<int>(std::floor(sy0));
        int iy1 = std::min(src_h - 1, static_cast<int>(std::ceil(sy1)) - 1);

        for (int dx = 0; dx < dst_w; ++dx) {
            int px = dst_x + dx;
            if (px < 0 || px >= dst.Width()) continue;
            double sx0 = dx * sx_scale;
            double sx1 = (dx + 1) * sx_scale;
            int ix0 = static_cast<int>(std::floor(sx0));
            int ix1 = std::min(src_w - 1, static_cast<int>(std::ceil(sx1)) - 1);

            double r = 0.0, g = 0.0, b = 0.0, wsum = 0.0;
            for (int sy = iy0; sy <= iy1; ++sy) {
                double wy = std::min(sy1, static_cast<double>(sy + 1)) -
                            std::max(sy0, static_cast<double>(sy));
                if (wy <= 0.0) continue;
                for (int sx = ix0; sx <= ix1; ++sx) {
                    double wx = std::min(sx1, static_cast<double>(sx + 1)) -
                                std::max(sx0, static_cast<double>(sx));
                    double wt = wx * wy;
                    if (wt <= 0.0) continue;
                    uint32_t p = s_px[sy * src_w + sx];
                    r += static_cast<double>((p >> 16) & 0xFF) * wt;
                    g += static_cast<double>((p >> 8) & 0xFF) * wt;
                    b += static_cast<double>(p & 0xFF) * wt;
                    wsum += wt;
                }
            }
            if (wsum > 0.0) {
                double inv = 1.0 / wsum;
                d_px[py * dst.Width() + px] = PackRGBA(
                    static_cast<uint8_t>(std::clamp(std::round(r * inv), 0.0, 255.0)),
                    static_cast<uint8_t>(std::clamp(std::round(g * inv), 0.0, 255.0)),
                    static_cast<uint8_t>(std::clamp(std::round(b * inv), 0.0, 255.0)));
            }
        }
    }

    // Crisp 1px dark bevel frame separating scaled HUD from the 3D view behind it
    uint32_t frame = PackRGBA(24, 24, 28);
    dst.FillRect(dst_x - 1, dst_y - 1, dst_w + 2, 1, frame);
    dst.FillRect(dst_x - 1, dst_y, 1, dst_h, frame);
    dst.FillRect(dst_x + dst_w, dst_y, 1, dst_h, frame);
}

} // namespace

void HudRenderer::DrawWeapon(Framebuffer& fb, const PlayerState& player, int tick_count,
                             const DoomAssets* assets, int view_height) {
    const int vh = Clamp(view_height, kViewHeight, kScreenHeight);
    const int view_shift = vh - kViewHeight; // keeps weapons flush with compact/full viewports
    // Weapon bob & fire recoil
    double bob_mag = std::min(1.0, player.move_speed / 8.0);
    int bob_x = static_cast<int>(std::cos(player.bob_phase) * 5.0 * bob_mag);
    int bob_y = static_cast<int>(std::abs(std::sin(player.bob_phase)) * 4.0 * bob_mag);
    int raise_y = static_cast<int>(player.weapon_offset_y);
    int kick_y = (player.weapon_cooldown > 0 && raise_y == 0) ? std::min(12, player.weapon_cooldown * 2) : 0;
    bool flash = (player.muzzle_flash > 0 && player.weapon_anim == PlayerState::WeaponAnim::Ready);

    // Use real DOOM WAD weapon sprites when available!
    if (assets) {
        const char* gun_lump = nullptr;
        const char* flash_lump = nullptr;
        switch (player.weapon) {
            case WeaponType::Fist:
                gun_lump = (player.weapon_cooldown > 8) ? "PUNGC0"
                         : (player.weapon_cooldown > 4) ? "PUNGB0"
                                                        : "PUNGA0";
                break;
            case WeaponType::Chainsaw: {
                // Classic DOOM info.c: C/D are idle (upright blade chugging every 4 tics),
                // A/B are sawing/attack (blade plunged forward every 4 tics while firing).
                bool sawing = (player.weapon_cooldown > 0 &&
                               player.weapon_anim == PlayerState::WeaponAnim::Ready);
                if (sawing) {
                    gun_lump = ((tick_count / 4) % 2 == 0) ? "SAWGA0" : "SAWGB0";
                } else {
                    gun_lump = ((tick_count / 4) % 2 == 0) ? "SAWGC0" : "SAWGD0";
                }
                break;
            }
            case WeaponType::Pistol:
                gun_lump = (player.weapon_cooldown > 7) ? "PISGB0"
                         : (player.weapon_cooldown > 3) ? "PISGC0"
                                                        : "PISGA0";
                if (flash) flash_lump = "PISFA0";
                break;
            case WeaponType::Shotgun:
                gun_lump = (player.weapon_cooldown > 18) ? "SHTGB0"
                         : (player.weapon_cooldown > 10) ? "SHTGC0"
                         : (player.weapon_cooldown > 4)  ? "SHTGD0"
                                                         : "SHTGA0";
                if (flash) flash_lump = (player.muzzle_flash > 2) ? "SHTFA0" : "SHTFB0";
                break;
            case WeaponType::SuperShotgun: {
                int cd = player.weapon_cooldown;
                gun_lump = (cd > 44) ? "SHT2B0"
                         : (cd > 36) ? "SHT2C0"
                         : (cd > 28) ? "SHT2D0"
                         : (cd > 22) ? "SHT2E0"
                         : (cd > 16) ? "SHT2F0"
                         : (cd > 10) ? "SHT2G0"
                         : (cd > 4)  ? "SHT2H0"
                                     : "SHT2A0";
                if (flash) flash_lump = (player.muzzle_flash > 3) ? "SHT2I0" : "SHT2J0";
                break;
            }
            case WeaponType::Chaingun:
                gun_lump = (player.weapon_cooldown > 1) ? "CHGGB0" : "CHGGA0";
                if (flash) flash_lump = ((tick_count / 2) % 2 == 0) ? "CHGFA0" : "CHGFB0";
                break;
            case WeaponType::RocketLauncher:
                gun_lump = (player.weapon_cooldown > 12) ? "MISGB0" : "MISGA0";
                if (flash) flash_lump = (player.muzzle_flash > 3) ? "MISFA0" : "MISFB0";
                break;
            case WeaponType::Plasma:
                gun_lump = (player.weapon_cooldown > 2) ? "PLSGB0" : "PLSGA0";
                if (flash) flash_lump = ((tick_count / 2) % 2 == 0) ? "PLSFA0" : "PLSFB0";
                break;
            case WeaponType::BFG:
                gun_lump = (player.weapon_cooldown > 18) ? "BFGGB0" : "BFGGA0";
                if (flash) flash_lump = (player.muzzle_flash > 3) ? "BFGFA0" : "BFGFB0";
                break;
            default: break;
        }
        const Image* gun = gun_lump ? assets->FindSprite(gun_lump) : nullptr;
        if (gun && !gun->Empty()) {
            // Chainsaw vibrates horizontally/upward while sawing rather than recoiling down
            int off_x = bob_x;
            int off_y = bob_y + (kick_y / 2) + raise_y + view_shift;
            if (player.weapon == WeaponType::Chainsaw) {
                bool sawing = (player.weapon_cooldown > 0 && raise_y == 0);
                off_x = bob_x + (sawing ? ((tick_count % 2) ? -1 : 1) : 0);
                off_y = bob_y + (sawing ? ((tick_count % 2) ? -2 : 0) : 0) + raise_y + view_shift;
            }
            int gx = -gun->left_offset + off_x;
            int gy = -gun->top_offset + off_y;
            if (flash_lump) {
                if (const Image* fl = assets->FindSprite(flash_lump)) {
                    int fx = -fl->left_offset + off_x;
                    int fy = -fl->top_offset + off_y;
                    fb.DrawPatchClippedY(fx, fy, vh, fl->pixels.data(), fl->width, fl->height);
                }
            }
            fb.DrawPatchClippedY(gx, gy, vh, gun->pixels.data(), gun->width, gun->height);
            return;
        }
    }

    int cx = kScreenWidth / 2 + bob_x;
    int base_y = vh + bob_y + kick_y + raise_y;

    if (flash && player.weapon != WeaponType::Fist) {
        // Bright orange-yellow muzzle blast bloom
        int r = (player.weapon == WeaponType::Shotgun) ? 26 : 16;
        int my = base_y - ((player.weapon == WeaponType::Shotgun) ? 54 : 46);
        fb.FillRectBlend(cx - r, my - r, r * 2, r * 2, 255, 190, 60, 0.55f);
        fb.FillRect(cx - r / 2, my - r / 2, r, r, PackRGBA(255, 248, 185));
        fb.FillRect(cx - r, my - 2, r * 2, 5, PackRGBA(255, 185, 45));
    }

    switch (player.weapon) {
        case WeaponType::Fist: {
            int punch = (player.weapon_cooldown > 4) ? -18 : 0;
            int fx = cx + 22;
            int fy = base_y - 26 + punch;
            fb.FillRect(fx - 14, fy, 28, 30, PackRGBA(190, 145, 118));
            fb.FillRect(fx - 12, fy - 4, 24, 10, PackRGBA(215, 170, 140));
            fb.FillRect(fx - 14, fy + 4, 28, 5, PackRGBA(185, 185, 190));
            fb.FillRect(fx - 16, fy + 22, 32, 16, PackRGBA(78, 92, 62));
            break;
        }
        case WeaponType::Chainsaw: {
            bool sawing = (player.weapon_cooldown > 0 && raise_y == 0);
            int jitter_x = sawing ? ((tick_count % 2) ? -2 : 2) : 0;
            int blade_h = sawing ? 28 : 48; // forward thrust when sawing, upright blade when idle
            int sx = cx + jitter_x;
            int sy = vh + bob_y + raise_y - (sawing ? 2 : 0);
            // Steel blade bar
            fb.FillRect(sx + 8, sy - 30 - blade_h, 12, blade_h, PackRGBA(120, 126, 134));
            fb.FillRect(sx + 10, sy - 28 - blade_h, 8, blade_h - 4, PackRGBA(82, 86, 94));
            // Animated chain teeth
            int tooth_off = (tick_count / 2) % 4;
            for (int ty = tooth_off; ty < blade_h; ty += 4) {
                fb.FillRect(sx + 6, sy - 30 - blade_h + ty, 2, 2, PackRGBA(210, 214, 220));
                fb.FillRect(sx + 20, sy - 30 - blade_h + ty, 2, 2, PackRGBA(210, 214, 220));
            }
            // Motor housing & handlebar
            fb.FillRect(sx - 28, sy - 24, 56, 26, PackRGBA(58, 62, 66));
            fb.FillRect(sx - 24, sy - 30, 48, 8, PackRGBA(175, 132, 42));
            // Hands gripping handles
            fb.FillRect(sx - 30, sy - 18, 16, 18, PackRGBA(188, 144, 116));
            fb.FillRect(sx + 10, sy - 16, 16, 16, PackRGBA(188, 144, 116));
            break;
        }
        case WeaponType::Pistol:
        case WeaponType::Chaingun: {
            int py = base_y - 42;
            fb.FillRect(cx - 10, py, 20, 18, PackRGBA(92, 96, 104));
            fb.FillRect(cx - 8, py + 2, 16, 10, PackRGBA(126, 130, 138));
            fb.FillRect(cx - 5, py + 1, 10, 4, PackRGBA(42, 44, 48));
            fb.FillRect(cx - 2, py - 2, 4, 3, PackRGBA(200, 204, 210));
            fb.FillRect(cx - 12, py + 18, 24, 28, PackRGBA(175, 132, 108));
            fb.FillRect(cx - 8, py + 20, 16, 16, PackRGBA(155, 115, 92));
            break;
        }
        case WeaponType::Shotgun:
        case WeaponType::RocketLauncher: {
            int sy = base_y - 50;
            fb.FillRect(cx - 10, sy, 20, 12, PackRGBA(70, 74, 80));
            fb.FillRect(cx - 8, sy + 2, 16, 6, PackRGBA(138, 142, 150));
            fb.FillRect(cx - 14, sy + 12, 28, 18, PackRGBA(62, 66, 72));
            fb.FillRect(cx - 10, sy + 14, 20, 10, PackRGBA(110, 114, 122));
            fb.FillRect(cx - 18, sy + 30, 36, 14, PackRGBA(118, 70, 36));
            fb.FillRect(cx - 16, sy + 32, 32, 4, PackRGBA(152, 94, 52));
            fb.FillRect(cx - 22, sy + 36, 44, 18, PackRGBA(182, 138, 112));
            break;
        }
        case WeaponType::Plasma:
        case WeaponType::BFG: {
            int py = base_y - 44;
            int pulse = ((tick_count / 3) % 2 == 0) ? 255 : 190;
            fb.FillRect(cx - 16, py, 32, 38, PackRGBA(68, 72, 82));
            fb.FillRect(cx - 12, py + 2, 24, 12, PackRGBA(108, 114, 126));
            uint32_t coil = (player.weapon == WeaponType::BFG)
                                ? PackRGBA(60, pulse, 70)
                                : PackRGBA(28, 140, pulse);
            fb.FillRect(cx - 9, py + 14, 18, 14, coil);
            fb.FillRect(cx - 7, py + 16, 14, 4, PackRGBA(205, 255, 225));
            fb.FillRect(cx - 7, py + 22, 14, 4, PackRGBA(205, 255, 225));
            break;
        }
        default: break;
    }
}

void HudRenderer::DrawFace(Framebuffer& fb, int x, int y, const PlayerState& player, int tick_count) {
    // Classic status bar portrait frame
    fb.FillRect(x, y, 26, 26, PackRGBA(28, 28, 30));
    fb.DrawRectOutline(x, y, 26, 26, PackRGBA(92, 92, 98));

    // Skin color & bruises as health drops
    uint32_t skin = PackRGBA(212, 168, 138);
    if (player.damage_flash > 0.25f) skin = PackRGBA(235, 115, 100);
    else if (player.health < 35) skin = PackRGBA(190, 120, 110);

    // Hair / helmet shadow
    fb.FillRect(x + 6, y + 3, 14, 6, PackRGBA(72, 48, 32));
    // Face
    fb.FillRect(x + 6, y + 7, 14, 14, skin);
    fb.FillRect(x + 8, y + 21, 10, 4, PackRGBA(175, 130, 102));

    // Eyes glancing left/right every ~1.5s, or glowing gold in God Mode / Invulnerability
    int glance = ((tick_count / 45) % 3) - 1;
    bool golden_eyes = player.god_mode || player.invuln_tics > 0;
    if (player.face_pain_tics > 0 && player.face_pain_dir != 0) {
        glance = (player.face_pain_dir < 0) ? -1 : 1;
    } else if (golden_eyes || player.face_ouch_tics > 0 || player.face_evil_tics > 0 ||
               player.face_attack_tics >= 70) {
        glance = 0;
    }
    if (golden_eyes && player.health > 0) {
        fb.FillRect(x + 8, y + 11, 4, 3, PackRGBA(255, 232, 80));
        fb.FillRect(x + 14, y + 11, 4, 3, PackRGBA(255, 232, 80));
    } else {
        fb.FillRect(x + 8, y + 11, 4, 3, PackRGBA(240, 240, 240));
        fb.FillRect(x + 14, y + 11, 4, 3, PackRGBA(240, 240, 240));
        uint32_t eye_col = (player.health > 0) ? PackRGBA(28, 48, 86) : PackRGBA(180, 30, 30);
        fb.FillRect(x + 9 + glance, y + 11, 2, 2, eye_col);
        fb.FillRect(x + 15 + glance, y + 11, 2, 2, eye_col);
    }

    // Mouth expression mirroring classic DOOM mugshot priorities
    if (player.health <= 0) {
        fb.FillRect(x + 10, y + 17, 6, 3, PackRGBA(60, 15, 15));
    } else if (player.god_mode || player.invuln_tics > 0) {
        fb.FillRect(x + 10, y + 18, 6, 1, PackRGBA(120, 68, 56));
    } else if (player.face_ouch_tics > 0) {
        fb.FillRect(x + 10, y + 16, 6, 4, PackRGBA(55, 18, 18));
    } else if (player.face_pain_tics > 0) {
        fb.FillRect(x + 9, y + 17, 8, 2, PackRGBA(80, 24, 24));
    } else if (player.face_evil_tics > 0) {
        fb.FillRect(x + 8, y + 17, 10, 2, PackRGBA(245, 245, 240));
    } else if (player.face_attack_tics >= 70) {
        fb.FillRect(x + 9, y + 17, 8, 2, PackRGBA(245, 245, 240));
        fb.FillRect(x + 9, y + 18, 8, 1, PackRGBA(120, 40, 40));
    } else {
        fb.FillRect(x + 10, y + 18, 6, 1, PackRGBA(120, 68, 56));
    }
    if (player.health < 50 && player.health > 0) {
        // Blood smudge on cheek
        fb.FillRect(x + 16, y + 14, 3, 4, PackRGBA(185, 28, 24));
    }
}

void HudRenderer::DrawWadNumber(Framebuffer& fb, const DoomAssets& assets, int x_right, int y,
                                int value, bool percent, bool small_yellow) {
    const char* prefix = small_yellow ? "STYSNUM" : "STTNUM";
    int cx = x_right;
    if (percent) {
        // In vanilla DOOM, STTPRCNT is drawn AT x_right (not subtracted from digits)
        if (const Image* pct = assets.FindGraphic("STTPRCNT")) {
            fb.DrawPatch(x_right, y, pct->pixels.data(), pct->width, pct->height);
        }
    }
    std::string s = std::to_string(std::max(0, value));
    for (size_t i = s.size(); i > 0; --i) {
        std::string key = std::string(prefix) + s[i - 1];
        if (const Image* g = assets.FindGraphic(key)) {
            cx -= g->width;
            fb.DrawPatch(cx, y, g->pixels.data(), g->width, g->height);
        } else {
            cx -= 8;
        }
    }
}

void HudRenderer::DrawStatusBar(Framebuffer& fb, const PlayerState& player, int tick_count,
                                int enemies_left, int total_enemies,
                                const DoomAssets* assets, int hud_size) {
    int mode = Clamp(hud_size, 0, 3);
    if (mode == 0) {
        // OFF: pure fullscreen 320x200 viewport with no status bar
        return;
    }

    auto active_ammo = [&]() -> std::pair<int, const char*> {
        switch (player.weapon) {
            case WeaponType::Pistol:
            case WeaponType::Chaingun:       return {player.bullets, "BULL"};
            case WeaponType::Shotgun:
            case WeaponType::SuperShotgun:   return {player.shells,  "SHEL"};
            case WeaponType::RocketLauncher: return {player.rockets, "ROKT"};
            case WeaponType::Plasma:
            case WeaponType::BFG:            return {player.cells,   "CELL"};
            default:                         return {-1,             "MELEE"};
        }
    };

    if (mode == 1) {
        // SMALL: compact translucent floating HUD chips over full 200px 3D view
        auto [ammo, ammo_lbl] = active_ammo();
        int chip_y = kScreenHeight - 17;
        fb.FillRectBlend(4, chip_y, 114, 13, 10, 10, 14, 0.62f);
        fb.DrawRectOutline(4, chip_y, 114, 13, PackRGBA(92, 96, 108));
        uint32_t hp_col = (player.health > 50) ? PackRGBA(245, 72, 56)
                        : (player.health > 25) ? PackRGBA(250, 175, 45)
                                               : PackRGBA(255, 40, 40);
        fb.DrawText(8, chip_y + 3, "HP " + std::to_string(player.health), hp_col, 1);
        fb.DrawText(50, chip_y + 3, "AR " + std::to_string(player.armor), PackRGBA(105, 180, 255), 1);
        // Key indicator pips
        if (player.has_blue_key)   fb.FillRect(96, chip_y + 3, 5, 7, PackRGBA(70, 140, 255));
        if (player.has_yellow_key) fb.FillRect(103, chip_y + 3, 5, 7, PackRGBA(255, 225, 55));
        if (player.has_red_key)    fb.FillRect(110, chip_y + 3, 5, 7, PackRGBA(245, 65, 55));

        std::string ammo_txt = (ammo < 0) ? std::string(ammo_lbl)
                                          : (std::string(ammo_lbl) + " " + std::to_string(ammo));
        int aw = Framebuffer::TextWidth(ammo_txt, 1) + 10;
        int ax = kScreenWidth - aw - 4;
        fb.FillRectBlend(ax, chip_y, aw, 13, 10, 10, 14, 0.62f);
        fb.DrawRectOutline(ax, chip_y, aw, 13, PackRGBA(92, 96, 108));
        fb.DrawText(ax + 5, chip_y + 3, ammo_txt, PackRGBA(255, 225, 95), 1);
        return;
    }

    if (mode == 2) {
        // MEDIUM: slim 16px docked bar (gives +16px extra vertical 3D view)
        int sy = kScreenHeight - 16;
        fb.FillRect(0, sy, kScreenWidth, 16, PackRGBA(56, 56, 62));
        fb.FillRect(0, sy, kScreenWidth, 1, PackRGBA(118, 118, 126));
        fb.FillRect(0, sy + 15, kScreenWidth, 1, PackRGBA(28, 28, 32));

        uint32_t hp_col = (player.health > 50) ? PackRGBA(245, 72, 56)
                        : (player.health > 25) ? PackRGBA(250, 175, 45)
                                               : PackRGBA(255, 40, 40);
        fb.DrawText(6, sy + 4, "HP " + std::to_string(player.health) + "%", hp_col, 1);
        fb.FillRect(60, sy + 2, 1, 12, PackRGBA(34, 34, 38));
        fb.DrawText(66, sy + 4, "AR " + std::to_string(player.armor) + "%", PackRGBA(95, 175, 255), 1);
        fb.FillRect(118, sy + 2, 1, 12, PackRGBA(34, 34, 38));

        // Compact weapon ownership strip (2..7)
        for (int w = 1; w <= 6; ++w) {
            bool owned = player.has_weapon[w];
            bool active = (static_cast<int>(player.weapon) == w);
            uint32_t col = active ? PackRGBA(255, 240, 90)
                         : owned  ? PackRGBA(230, 195, 75)
                                  : PackRGBA(92, 92, 98);
            fb.DrawText(125 + (w - 1) * 10, sy + 4, std::to_string(w + 1), col, 1);
        }
        fb.FillRect(186, sy + 2, 1, 12, PackRGBA(34, 34, 38));

        // Keys
        if (player.has_blue_key)   fb.FillRect(191, sy + 4, 5, 8, PackRGBA(70, 140, 255));
        else                       fb.DrawRectOutline(191, sy + 4, 5, 8, PackRGBA(88, 88, 94));
        if (player.has_yellow_key) fb.FillRect(199, sy + 4, 5, 8, PackRGBA(255, 225, 55));
        else                       fb.DrawRectOutline(199, sy + 4, 5, 8, PackRGBA(88, 88, 94));
        if (player.has_red_key)    fb.FillRect(207, sy + 4, 5, 8, PackRGBA(245, 65, 55));
        else                       fb.DrawRectOutline(207, sy + 4, 5, 8, PackRGBA(88, 88, 94));
        fb.FillRect(216, sy + 2, 1, 12, PackRGBA(34, 34, 38));

        // Active ammo & kills
        auto [ammo, ammo_lbl] = active_ammo();
        std::string ammo_txt = (ammo < 0) ? std::string(ammo_lbl)
                                          : (std::string(ammo_lbl) + " " + std::to_string(ammo));
        fb.DrawText(222, sy + 4, ammo_txt, PackRGBA(255, 225, 95), 1);
        int kills = total_enemies - enemies_left;
        std::string kt = std::to_string(kills) + "/" + std::to_string(total_enemies);
        fb.DrawText(kScreenWidth - Framebuffer::TextWidth(kt) - 5, sy + 4, kt,
                    PackRGBA(190, 235, 190), 1);
        return;
    }

    // Render crisp uniform 75% classic HUD (240x24 centered at x=40, y=176):
    // - Authentic STBAR stone framing + centered Doomguy STF* mugshot scaled cleanly from DOOM.wad
    // - Native-resolution crisp pixel fonts & bold digits so every readout stays razor-sharp!
    const int hx = (kScreenWidth - kClassicHudWidth) / 2; // 40
    const int hy = kScreenHeight - kClassicHudHeight;     // 176
    const bool use_wad_hud = (assets && assets->HasWadHud());

    auto draw_crisp_classic_overlay = [&](bool is_wad) {
        // Fill crisp dark-bevel metallic inner plates so scaled STBAR baked text never ghosts behind sharp labels
        const uint32_t plate_bg = is_wad ? PackRGBA(76, 74, 70) : PackRGBA(64, 64, 70);
        const uint32_t plate_hi = is_wad ? PackRGBA(116, 112, 106) : PackRGBA(104, 104, 112);
        const uint32_t plate_lo = PackRGBA(34, 32, 34);
        auto draw_plate = [&](int x, int w) {
            fb.FillRect(x, hy + 1, w, kClassicHudHeight - 2, plate_bg);
            fb.FillRect(x, hy + 1, w, 1, plate_hi);
            fb.FillRect(x, hy + kClassicHudHeight - 2, w, 1, plate_lo);
            fb.FillRect(x, hy + 1, 1, kClassicHudHeight - 2, plate_hi);
            fb.FillRect(x + w - 1, hy + 1, 1, kClassicHudHeight - 2, plate_lo);
        };

        // AMMO (x=40..75), HEALTH (x=76..117), ARMS (x=118..146), ARMOR (x=174..215),
        // KEYS (x=216..227), TALLIES (x=228..279) — mugshot sits cleanly in x=147..173
        draw_plate(hx + 0,   36);
        draw_plate(hx + 36,  42);
        draw_plate(hx + 78,  29);
        draw_plate(hx + 134, 42);
        draw_plate(hx + 176, 12);
        draw_plate(hx + 188, 52);

        const uint32_t red_top  = PackRGBA(255, 68, 48);
        const uint32_t red_bot  = PackRGBA(196, 22, 18);
        const uint32_t blue_top = PackRGBA(108, 188, 255);
        const uint32_t blue_bot = PackRGBA(42, 118, 212);
        const uint32_t lbl_col  = PackRGBA(225, 222, 215);

        // Active weapon ammo
        std::string ammo_str = "--";
        if (player.weapon != WeaponType::Fist && player.weapon != WeaponType::Chainsaw) {
            int ammo = (player.weapon == WeaponType::Pistol || player.weapon == WeaponType::Chaingun)
                           ? player.bullets
                     : (player.weapon == WeaponType::Shotgun || player.weapon == WeaponType::SuperShotgun)
                           ? player.shells
                     : (player.weapon == WeaponType::RocketLauncher)
                           ? player.rockets
                           : player.cells;
            ammo_str = std::to_string(std::max(0, ammo));
        }
        DrawBigHudValue(fb, hx + 33, hy + 4, ammo_str, red_top, red_bot);
        DrawMiniTextCentered(fb, hx + 18, hy + 16, "AMMO", lbl_col);

        // Health
        uint32_t hp_top = (player.health > 25) ? red_top : PackRGBA(255, 195, 55);
        uint32_t hp_bot = (player.health > 25) ? red_bot : PackRGBA(210, 125, 20);
        DrawBigHudValue(fb, hx + 75, hy + 4, std::to_string(std::max(0, player.health)) + "%", hp_top, hp_bot);
        DrawMiniTextCentered(fb, hx + 57, hy + 16, "HEALTH", lbl_col);

        // Arms (weapon slots 2..7 in WAD mode, 1..4 in procedural mode)
        if (is_wad) {
            const int sx_pos[6] = {hx + 83, hx + 91, hx + 99, hx + 83, hx + 91, hx + 99};
            const int sy_pos[6] = {hy + 3,  hy + 3,  hy + 3,  hy + 9,  hy + 9,  hy + 9};
            for (int i = 0; i < 6; ++i) {
                bool owned = player.has_weapon[i + 1] ||
                             (i == 1 && player.has_weapon[static_cast<int>(WeaponType::SuperShotgun)]);
                bool active = (static_cast<int>(player.weapon) == i + 1) ||
                              (i == 1 && player.weapon == WeaponType::SuperShotgun);
                uint32_t col = active ? PackRGBA(255, 245, 95)
                             : owned  ? PackRGBA(235, 195, 65)
                                      : PackRGBA(112, 110, 106);
                DrawMiniText(fb, sx_pos[i], sy_pos[i], std::to_string(i + 2), col, true);
            }
        } else {
            for (int i = 0; i < 4; ++i) {
                bool owned = player.has_weapon[i];
                bool active = (static_cast<int>(player.weapon) == i);
                uint32_t col = active ? PackRGBA(255, 245, 95)
                             : owned  ? PackRGBA(235, 195, 65)
                                      : PackRGBA(112, 110, 106);
                DrawMiniText(fb, hx + 86 + (i % 2) * 10, hy + 3 + (i / 2) * 6,
                             std::to_string(i + 1), col, true);
            }
        }
        DrawMiniTextCentered(fb, hx + 92, hy + 16, "ARMS", lbl_col);

        // Armor
        DrawBigHudValue(fb, hx + 173, hy + 4, std::to_string(std::max(0, player.armor)) + "%",
                        is_wad ? red_top : blue_top, is_wad ? red_bot : blue_bot);
        DrawMiniTextCentered(fb, hx + 155, hy + 16, "ARMOR", lbl_col);

        // Keys (Blue / Yellow / Red crisp keycard bars)
        auto draw_key = [&](int ky, bool has, uint32_t fill, uint32_t outline) {
            if (has) {
                fb.FillRect(hx + 179, ky, 6, 4, fill);
                fb.FillRect(hx + 179, ky, 6, 1, PackRGBA(255, 255, 255));
            } else {
                fb.DrawRectOutline(hx + 179, ky, 6, 4, outline);
            }
        };
        draw_key(hy + 4,  player.has_blue_key,   PackRGBA(75, 150, 255), PackRGBA(48, 52, 62));
        draw_key(hy + 10, player.has_yellow_key, PackRGBA(255, 225, 50), PackRGBA(62, 58, 42));
        draw_key(hy + 16, player.has_red_key,    PackRGBA(245, 60, 50),  PackRGBA(62, 46, 46));

        // Ammo tallies (or Keys/Kills in procedural mode)
        if (is_wad) {
            // Crisp 2x2 grid inside dark recessed box -> generous vertical & horizontal spacing
            fb.FillRect(hx + 189, hy + 2, 50, kClassicHudHeight - 4, PackRGBA(38, 36, 38));
            struct Tally { const char* lbl; int cur; int ox; int oy; };
            const Tally tallies[4] = {
                {"B", player.bullets, hx + 191, hy + 5},
                {"S", player.shells,  hx + 191, hy + 14},
                {"R", player.rockets, hx + 216, hy + 5},
                {"C", player.cells,   hx + 216, hy + 14},
            };
            const uint32_t num_col = PackRGBA(255, 224, 92);
            const uint32_t key_col = PackRGBA(225, 222, 215);
            for (const auto& t : tallies) {
                DrawMiniText(fb, t.ox, t.oy, t.lbl, key_col, false);
                std::string val = std::to_string(std::max(0, t.cur));
                DrawMiniText(fb, t.ox + 21 - MiniTextWidth(val), t.oy, val, num_col, false);
            }
        } else {
            int kills = total_enemies - enemies_left;
            DrawMiniText(fb, hx + 192, hy + 5, "KILL", lbl_col, true);
            DrawMiniText(fb, hx + 192, hy + 12,
                         std::to_string(kills) + "/" + std::to_string(total_enemies),
                         PackRGBA(255, 222, 85), true);
        }
    };

    // Scale authentic STBAR background + centered Doomguy mugshot cleanly to 240x24
    Framebuffer bar_fb(kScreenWidth, kStatusBarHeight);
    int sy = 0;

    if (use_wad_hud) {
        if (const Image* stbar = assets->FindGraphic("STBAR")) {
            bar_fb.DrawPatch(0, sy, stbar->pixels.data(), stbar->width, stbar->height);
        }
        // Authentic Doomguy mugshot face matching classic DOOM ST_updateFaceWidget priorities
        std::string face_key;
        if (player.health <= 0) {
            face_key = "STFDEAD0";
        } else if (player.god_mode || player.invuln_tics > 0) {
            face_key = "STFGOD0";
        } else {
            int hp = Clamp(player.health, 0, 100);
            int pain = (hp >= 80) ? 0
                     : (hp >= 60) ? 1
                     : (hp >= 40) ? 2
                     : (hp >= 20) ? 3 : 4;
            if (player.face_ouch_tics > 0) {
                face_key = "STFOUCH" + std::to_string(pain);
            } else if (player.face_pain_tics > 0) {
                if (player.face_pain_dir < 0) {
                    face_key = "STFTL" + std::to_string(pain) + "0";
                } else if (player.face_pain_dir > 0) {
                    face_key = "STFTR" + std::to_string(pain) + "0";
                } else {
                    face_key = "STFKILL" + std::to_string(pain);
                }
            } else if (player.face_evil_tics > 0) {
                face_key = "STFEVL" + std::to_string(pain);
            } else if (player.face_attack_tics >= 70) {
                face_key = "STFKILL" + std::to_string(pain);
            } else {
                int look = (tick_count / 45) % 3; // 0=left, 1=center, 2=right
                face_key = "STFST" + std::to_string(pain) + std::to_string(look);
            }
        }
        const Image* face = assets->FindGraphic(face_key);
        if (!face) face = assets->FindGraphic("STFST01");
        if (face) {
            bar_fb.DrawPatch(143 - face->left_offset, sy - face->top_offset,
                             face->pixels.data(), face->width, face->height);
        }
        BlitScaledUniform(fb, hx, hy, kClassicHudWidth, kClassicHudHeight, bar_fb);
        draw_crisp_classic_overlay(true);
        return;
    }

    // Procedural fallback: scale face recess & draw crisp native plates/text
    bar_fb.FillRect(0, sy, kScreenWidth, kStatusBarHeight, PackRGBA(66, 66, 70));
    DrawFace(bar_fb, 151, sy + 3, player, tick_count);
    BlitScaledUniform(fb, hx, hy, kClassicHudWidth, kClassicHudHeight, bar_fb);
    draw_crisp_classic_overlay(false);
}

void HudRenderer::DrawOverlays(Framebuffer& fb, const PlayerState& player, GameMode mode,
                               int menu_selection, const std::string& message,
                               const std::string& map_name, int fps,
                               bool automap_open,
                               const DoomAssets* assets,
                               const IntermissionStats* stats,
                               const EngineConfig* config,
                               const SaveSlotInfo* save_slots) {
    const int vh = config ? GetHudViewHeight(config->hud_size) : kViewHeight;
    const int hud_top = (config && config->hud_size == 3)
                            ? (kScreenHeight - kClassicHudHeight)
                            : vh;
    // Damage / Pickup flashes
    if (player.damage_flash > 0.01f) {
        fb.ApplyTint(vh, 220, 20, 16, player.damage_flash * 0.65f);
    }
    if (player.pickup_flash > 0.01f) {
        fb.ApplyTint(vh, 240, 200, 60, player.pickup_flash * 0.35f);
    }

    if (mode == GameMode::Playing || mode == GameMode::Exiting) {
        const bool draw_crosshair = config ? config->show_crosshair : true;
        if (!automap_open && draw_crosshair) {
            // Subtle crisp crosshair
            int cx = kScreenWidth / 2;
            int cy = hud_top / 2;
            uint32_t cc = PackRGBA(220, 255, 220);
            fb.PutPixel(cx - 3, cy, cc);
            fb.PutPixel(cx - 2, cy, cc);
            fb.PutPixel(cx + 2, cy, cc);
            fb.PutPixel(cx + 3, cy, cc);
            fb.PutPixel(cx, cy - 3, cc);
            fb.PutPixel(cx, cy - 2, cc);
            fb.PutPixel(cx, cy + 2, cc);
            fb.PutPixel(cx, cy + 3, cc);
        }

        if (!message.empty()) {
            fb.DrawText(6, 6, message, PackRGBA(255, 235, 110), 1);
        }
        if (fps > 0) {
            std::string f = std::to_string(fps) + " FPS";
            fb.DrawText(kScreenWidth - Framebuffer::TextWidth(f) - 5, 6, f, PackRGBA(150, 235, 150), 1);
        }
        return;
    }

    if (mode == GameMode::Title) {
        if (assets) {
            if (const Image* titlepic = assets->FindGraphic("TITLEPIC")) {
                fb.DrawPatch(0, 0, titlepic->pixels.data(), titlepic->width, titlepic->height);
                fb.FillRectBlend(0, 86, kScreenWidth, 72, 0, 0, 0, 0.45f);
            } else {
                fb.FillRectBlend(0, 0, kScreenWidth, kScreenHeight, 12, 4, 4, 0.52f);
                fb.DrawTextCentered(28, "MOOD DOOM", PackRGBA(255, 55, 35), 4);
                fb.DrawTextCentered(64, "C++17 + SDL2 ENGINE", PackRGBA(255, 195, 70), 1);
                fb.DrawTextCentered(78, "MAP: " + map_name, PackRGBA(200, 200, 205), 1);
            }
        } else {
            fb.FillRectBlend(0, 0, kScreenWidth, kScreenHeight, 12, 4, 4, 0.52f);
            fb.DrawTextCentered(28, "MOOD DOOM", PackRGBA(255, 55, 35), 4);
            fb.DrawTextCentered(64, "C++17 + SDL2 ENGINE", PackRGBA(255, 195, 70), 1);
            fb.DrawTextCentered(78, "MAP: " + map_name, PackRGBA(200, 200, 205), 1);
        }

        EngineConfig fallback{};
        const EngineConfig& c = config ? *config : fallback;
        const std::string skill_item = GetSkillParams(c.skill).name;
        const std::string items[5] = {"START GAME", "LOAD GAME", skill_item, "SETTINGS", "QUIT"};
        for (int i = 0; i < 5; ++i) {
            bool sel = (i == menu_selection);
            int y = 92 + i * 13;
            std::string label;
            if (i == 2) {
                label = sel ? ("< SKILL: " + items[i] + " >") : ("SKILL: " + items[i]);
            } else {
                label = sel ? ("> " + items[i] + " <") : items[i];
            }
            if (sel) {
                int w = Framebuffer::TextWidth(label, 1) + 12;
                fb.FillRectBlend((kScreenWidth - w) / 2, y - 2, w, 11, 120, 32, 24, 0.55f);
                fb.DrawRectOutline((kScreenWidth - w) / 2, y - 2, w, 11, PackRGBA(255, 220, 70));
            }
            fb.DrawTextCentered(y, label,
                                sel ? PackRGBA(255, 240, 80) : PackRGBA(210, 210, 215), 1);
        }
        return;
    }

    if (mode == GameMode::Paused) {
        fb.FillRectBlend(0, 0, kScreenWidth, vh, 0, 0, 0, 0.58f);
        fb.DrawTextCentered(16, "PAUSED", PackRGBA(255, 225, 65), 3);
        const char* items[7] = {"RESUME", "SAVE GAME", "LOAD GAME", "SETTINGS",
                                "RESTART", "MAIN MENU", "QUIT"};
        for (int i = 0; i < 7; ++i) {
            bool sel = (i == menu_selection);
            int y = 50 + i * 15;
            std::string label = sel ? ("> " + std::string(items[i]) + " <") : items[i];
            if (sel) {
                int w = Framebuffer::TextWidth(label, 1) + 14;
                fb.FillRectBlend((kScreenWidth - w) / 2, y - 2, w, 11, 120, 32, 24, 0.55f);
                fb.DrawRectOutline((kScreenWidth - w) / 2, y - 2, w, 11, PackRGBA(255, 220, 70));
            }
            fb.DrawTextCentered(y, label,
                                sel ? PackRGBA(255, 240, 80) : PackRGBA(210, 210, 215), 1);
        }
        return;
    }

    if (mode == GameMode::SaveGame || mode == GameMode::LoadGame) {
        bool is_save = (mode == GameMode::SaveGame);
        fb.FillRectBlend(0, 0, kScreenWidth, kScreenHeight, 8, 8, 12, 0.84f);
        fb.DrawTextCentered(16, is_save ? "SAVE GAME" : "LOAD GAME",
                            PackRGBA(255, 220, 65), 2);
        for (int i = 0; i < kSaveSlotCount; ++i) {
            bool sel = (i == menu_selection);
            int y = 44 + i * 16;
            bool exists = save_slots && save_slots[i].exists;
            std::string txt = "SLOT " + std::to_string(i + 1) + ": " +
                              (exists ? save_slots[i].label : std::string("EMPTY"));
            if (sel) {
                fb.FillRectBlend(24, y - 2, kScreenWidth - 48, 12, 120, 32, 24, 0.62f);
                fb.DrawRectOutline(24, y - 2, kScreenWidth - 48, 12, PackRGBA(255, 220, 70));
            } else {
                fb.FillRectBlend(24, y - 2, kScreenWidth - 48, 12, 24, 24, 30, 0.55f);
                fb.DrawRectOutline(24, y - 2, kScreenWidth - 48, 12, PackRGBA(72, 72, 82));
            }
            uint32_t col = sel ? PackRGBA(255, 240, 85)
                         : exists ? PackRGBA(215, 235, 215)
                                  : PackRGBA(135, 135, 145);
            fb.DrawText(32, y, txt, col, 1);
        }
        int back_y = 44 + kSaveSlotCount * 16 + 4;
        bool back_sel = (menu_selection == kSaveSlotCount);
        if (back_sel) {
            int w = 68;
            fb.FillRectBlend((kScreenWidth - w) / 2, back_y - 2, w, 11, 120, 32, 24, 0.62f);
            fb.DrawRectOutline((kScreenWidth - w) / 2, back_y - 2, w, 11, PackRGBA(255, 220, 70));
        }
        fb.DrawTextCentered(back_y, back_sel ? "> BACK <" : "BACK",
                            back_sel ? PackRGBA(255, 240, 85) : PackRGBA(210, 210, 215), 1);
        fb.DrawTextCentered(166, is_save ? "ENTER: SAVE TO SLOT   ESC: BACK"
                                         : "ENTER: LOAD SLOT   ESC: BACK",
                            PackRGBA(190, 190, 200), 1);
        return;
    }

    if (mode == GameMode::Settings) {
        fb.FillRectBlend(0, 0, kScreenWidth, kScreenHeight, 8, 8, 12, 0.80f);
        fb.DrawTextCentered(12, "SETTINGS", PackRGBA(255, 220, 65), 2);

        EngineConfig fallback{};
        const EngineConfig& c = config ? *config : fallback;
        int vol_pct = static_cast<int>(std::round(c.sfx_volume * 100.0f));
        int mus_pct = static_cast<int>(std::round(c.music_volume * 100.0f));
        char sens_buf[16];
        std::snprintf(sens_buf, sizeof(sens_buf), "%.1fX", c.mouse_sensitivity);

        char gamma_buf[16];
        std::snprintf(gamma_buf, sizeof(gamma_buf), "%.1f", c.gamma);
        int br_pct = static_cast<int>(std::round(c.brightness * 100.0f));
        std::string br_str = (br_pct > 0 ? "+" : "") + std::to_string(br_pct) + "%";

        struct Row { std::string label; std::string value; };
        const Row rows[] = {
            {"SFX VOLUME", std::to_string(vol_pct) + "%"},
            {"MUSIC VOL",  std::to_string(mus_pct) + "%"},
            {"MUSIC ENG",  GetMusicEngineName(static_cast<MusicEngineKind>(Clamp(c.music_engine, 0, 2)))},
            {"SOUND",      c.mute_audio ? "OFF" : "ON"},
            {"MOUSE SENS", sens_buf},
            {"ALWAYS RUN", c.always_run ? "ON" : "OFF"},
            {"CROSSHAIR",  c.show_crosshair ? "ON" : "OFF"},
            {"HUD SIZE",   GetHudSizeName(c.hud_size)},
            {"GAMMA",      gamma_buf},
            {"BRIGHTNESS", br_str},
            {"SHOW FPS",   c.show_fps ? "ON" : "OFF"},
            {"FULLSCREEN", c.fullscreen ? "ON" : "OFF"},
            {"BACK",       ""},
        };

        for (int i = 0; i < 13; ++i) {
            bool sel = (i == menu_selection);
            int y = 24 + i * 10;
            if (sel) {
                fb.FillRectBlend(28, y - 1, kScreenWidth - 56, 9, 120, 32, 24, 0.58f);
                fb.FillRect(28, y - 1, 2, 9, PackRGBA(255, 220, 70));
                fb.FillRect(kScreenWidth - 30, y - 1, 2, 9, PackRGBA(255, 220, 70));
            }
            uint32_t col = sel ? PackRGBA(255, 240, 85) : PackRGBA(210, 210, 215);
            if (rows[i].value.empty()) {
                fb.DrawTextCentered(y, sel ? "> BACK <" : "BACK", col, 1);
            } else {
                fb.DrawText(40, y, rows[i].label, col, 1);
                std::string v = sel ? ("< " + rows[i].value + " >") : rows[i].value;
                uint32_t vcol = sel ? PackRGBA(130, 255, 145) : PackRGBA(240, 200, 95);
                fb.DrawText(kScreenWidth - 40 - Framebuffer::TextWidth(v), y, v, vcol, 1);
            }
        }
        fb.DrawTextCentered(156, "LEFT/RIGHT OR CLICK ADJUST  ESC BACK",
                            PackRGBA(195, 195, 205), 1);

        // 14-step grayscale calibration strip (reacts live to Gamma & Brightness LUT)
        const int strip_x = 76;
        const int strip_y = 166;
        const int step_w = 12;
        fb.DrawRectOutline(strip_x - 1, strip_y - 1, step_w * 14 + 2, 7, PackRGBA(140, 140, 150));
        for (int s = 0; s < 14; ++s) {
            uint8_t v = static_cast<uint8_t>((s * 255) / 13);
            fb.FillRect(strip_x + s * step_w, strip_y, step_w, 5, PackRGBA(v, v, v));
        }
        return;
    }

    if (mode == GameMode::GameOver) {
        fb.FillRectBlend(0, 0, kScreenWidth, vh, 140, 10, 10, 0.58f);
        fb.DrawTextCentered(48, "YOU DIED", PackRGBA(255, 45, 35), 3);
        fb.DrawTextCentered(92, "PRESS ENTER OR R TO RESTART", PackRGBA(240, 230, 180), 1);
        fb.DrawTextCentered(108, "PRESS ESC FOR MAIN MENU", PackRGBA(200, 190, 180), 1);
        return;
    }

    if (mode == GameMode::LevelClear) {
        if (assets) {
            if (const Image* inter = assets->FindGraphic("INTERPIC")) {
                fb.DrawPatch(0, 0, inter->pixels.data(), inter->width, inter->height);
                fb.FillRectBlend(0, 0, kScreenWidth, kScreenHeight, 0, 0, 0, 0.50f);
            } else {
                fb.FillRectBlend(0, 0, kScreenWidth, kScreenHeight, 10, 48, 16, 0.65f);
            }
        } else {
            fb.FillRectBlend(0, 0, kScreenWidth, kScreenHeight, 10, 48, 16, 0.65f);
        }
        fb.DrawTextCentered(18, map_name + " FINISHED", PackRGBA(255, 225, 70), 2);
        if (stats) {
            int kpct = (stats->total_kills > 0) ? (stats->kills * 100) / stats->total_kills : 100;
            int ipct = (stats->total_items > 0) ? (stats->items * 100) / stats->total_items : 100;
            int mins = stats->seconds / 60;
            int secs = stats->seconds % 60;
            char tbuf[32];
            std::snprintf(tbuf, sizeof(tbuf), "%02d:%02d", mins, secs);
            fb.DrawText(56, 62, "KILLS:", PackRGBA(215, 215, 220), 2);
            fb.DrawText(176, 62, std::to_string(kpct) + "%", PackRGBA(255, 75, 55), 2);
            fb.DrawText(56, 86, "ITEMS:", PackRGBA(215, 215, 220), 2);
            fb.DrawText(176, 86, std::to_string(ipct) + "%", PackRGBA(255, 215, 65), 2);
            fb.DrawText(56, 110, "TIME:", PackRGBA(215, 215, 220), 2);
            fb.DrawText(176, 110, tbuf, PackRGBA(120, 245, 130), 2);
            if (!stats->next_map.empty()) {
                fb.DrawTextCentered(144, "NEXT: " + stats->next_map, PackRGBA(255, 235, 120), 2);
            }
        }
        fb.DrawTextCentered(172, "ENTER/SPACE: NEXT LEVEL   R: RESTART", PackRGBA(225, 245, 225), 1);
        fb.DrawTextCentered(184, "ESC: MAIN MENU", PackRGBA(190, 210, 190), 1);
        return;
    }
}

} // namespace doom
