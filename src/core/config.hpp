#pragma once

#include "core/types.hpp"

#include <algorithm>
#include <string>

namespace doom {

struct SkillParams {
    const char* name = "HURT ME PLENTY";
    const char* short_name = "HMP";
    uint16_t thing_flag = 0x0002; // 0x01 easy, 0x02 medium, 0x04 hard
    double damage_mult = 1.0;     // 0.5x on ITYTD only; 1.0x on all other tiers
    double ammo_mult = 1.0;       // 2.0x on ITYTD and Nightmare!
    double enemy_speed = 1.0;     // monster movement speed multiplier
    double proj_speed = 1.0;      // monster projectile speed multiplier
    double cooldown_mult = 1.0;   // monster attack cooldown multiplier (lower = faster)
    int reaction_tics = 9;        // delay before first attack after spotting player
    bool fast_monsters = false;   // Nightmare! fast monsters
    bool respawn_enemies = false; // Nightmare! enemy respawning
    int respawn_tics = 420;       // ~12s at 35 Hz
    bool cheats_restricted = false; // Nightmare! blocks gameplay cheats (allows IDDT)
};

inline SkillParams GetSkillParams(int skill) {
    int s = std::clamp(skill, 1, 5);
    // Authentic vanilla id-Software/DOOM parity:
    // Skills 1..4 share normal monster speed, projectile speed, and attack cadence.
    // Difficulty scales via thing placements (easy/medium/hard), plus ITYTD's 0.5x
    // damage & 2x ammo. Only Nightmare! enables fast monsters and respawning.
    switch (s) {
        case 1:
            return {"I'M TOO YOUNG TO DIE", "ITYTD", 0x0001, 0.50, 2.0, 1.00, 1.00, 1.00, 20, false, false, 0, false};
        case 2:
            return {"HEY, NOT TOO ROUGH", "HNTR", 0x0001, 1.00, 1.0, 1.00, 1.00, 1.00, 18, false, false, 0, false};
        case 3:
            return {"HURT ME PLENTY", "HMP", 0x0002, 1.00, 1.0, 1.00, 1.00, 1.00, 16, false, false, 0, false};
        case 4:
            return {"ULTRA-VIOLENCE", "UV", 0x0004, 1.00, 1.0, 1.00, 1.00, 1.00, 14, false, false, 0, false};
        case 5:
        default:
            return {"NIGHTMARE!", "NIGHTMARE!", 0x0004, 1.00, 2.0, 1.45, 1.45, 0.55, 4, true, true, 420, true};
    }
}

struct EngineConfig {
    std::string wad_path;
    std::string map_name; // e.g. "E1M1" or "MAP01"
    int window_width = 1280;
    int window_height = 800; // exact 4x multiple of 320x200
    bool fullscreen = true;
    bool mute_audio = false;
    bool start_in_game = false; // skip title screen if true
    bool show_fps = true;
    bool show_crosshair = false;
    bool always_run = true;
    float sfx_volume = 0.8f;        // 0.0 .. 1.0
    float music_volume = 0.5f;      // 0.0 .. 1.0
    int music_engine = 0;           // 0=OPL2 FM, 1=WAVETABLE, 2=CHIPTUNE
    float mouse_sensitivity = 1.0f; // 0.2 .. 2.5
    int hud_size = 3;               // 0=OFF (200px), 1=SMALL (200px+chips), 2=MEDIUM (184px+bar), 3=CLASSIC (168px+STBAR)
    float gamma = 1.0f;             // 0.5 .. 2.5 (1.0 = neutral, >1.0 brightens shadows)
    float brightness = 0.0f;        // -0.5 .. +0.5 (0.0 = neutral, +/-50%)
    int skill = 3;                  // 1=ITYTD, 2=HNTR, 3=HMP, 4=UV, 5=Nightmare!

    // Headless testing / screenshot options
    bool smoke_test = false;
    std::string dump_frame_path;
    std::string dump_automap_path;
    int dump_tics = 10;
};

constexpr int kClassicHudHeight = 24; // uniform 75% scale of original 320x32 STBAR -> 240x24
constexpr int kClassicHudWidth = 240;

inline int GetHudViewHeight(int hud_size) {
    switch (std::clamp(hud_size, 0, 3)) {
        case 0:  return kScreenHeight;      // OFF: full 200px 3D view
        case 1:  return kScreenHeight;      // SMALL: full 200px view + compact corner chips
        case 2:  return kScreenHeight - 16; // MEDIUM: 184px view + slim 16px bar
        case 3:
        default: return kScreenHeight;      // CLASSIC: full 200px 3D view behind centered 240x24 (75%) STBAR
    }
}

inline const char* GetHudSizeName(int hud_size) {
    switch (std::clamp(hud_size, 0, 3)) {
        case 0:  return "OFF";
        case 1:  return "SMALL";
        case 2:  return "MEDIUM";
        case 3:
        default: return "CLASSIC";
    }
}

} // namespace doom
