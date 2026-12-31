#include "game/game.hpp"

#include "core/math.hpp"
#include "core/types.hpp"
#include "render/automap.hpp"
#include "world/map_loader.hpp"
#include "world/procedural_map.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

namespace doom {

namespace {

uint32_t GameRng(uint32_t& state) {
    state = state * 1664525u + 1013904223u;
    return state;
}

bool SwapSwitchTex(MapData& map, const Linedef& ld, char from, char to) {
    if (ld.front_side < 0 || static_cast<size_t>(ld.front_side) >= map.sidedefs.size()) {
        return false;
    }
    bool changed = false;
    auto swap_one = [&](std::string& tex) {
        if (tex.size() >= 3 && tex[0] == 'S' && tex[1] == 'W' && tex[2] == from) {
            tex[2] = to;
            changed = true;
        }
    };
    Sidedef& sd = map.sidedefs[ld.front_side];
    swap_one(sd.mid_tex);
    swap_one(sd.upper_tex);
    swap_one(sd.lower_tex);
    return changed;
}

int LinedefRequiredKey(const Linedef& ld) {
    if (ld.required_key > 0) return ld.required_key;
    if (ld.special == LineSpecial::DoorBlueKey) return 1;
    if (ld.special == LineSpecial::DoorYellowKey) return 2;
    if (ld.special == LineSpecial::DoorRedKey) return 3;
    return 0;
}

bool IsDoorSpecial(LineSpecial sp) {
    return sp == LineSpecial::DoorNormal ||
           sp == LineSpecial::DoorBlueKey ||
           sp == LineSpecial::DoorYellowKey ||
           sp == LineSpecial::DoorRedKey;
}

bool RaySegmentIntersectT(const Vec2& origin, const Vec2& dir,
                          const Vec2& a, const Vec2& b, double& out_t) {
    Vec2 s = b - a;
    double rxs = dir.Cross(s);
    if (std::abs(rxs) < 1e-9) return false;
    Vec2 qp = a - origin;
    double t = qp.Cross(s) / rxs;
    double u = qp.Cross(dir) / rxs;
    if (t >= 0.0 && u >= -0.001 && u <= 1.001) {
        out_t = t;
        return true;
    }
    return false;
}

} // namespace

GameEngine::GameEngine(const EngineConfig& config) : config_(config) {
    mixer_.SetMuted(config.mute_audio);
    mixer_.SetMasterVolume(config.sfx_volume);
    mixer_.SetMusicVolume(config.music_volume);
    int eng = Clamp(config.music_engine, 0, static_cast<int>(MusicEngineKind::Count) - 1);
    config_.music_engine = eng;
    mixer_.SetMusicEngine(static_cast<MusicEngineKind>(eng));
}

bool GameEngine::Initialize(std::string* error_out) {
    // Always generate procedural fallback sprites/textures so missing WAD lumps look clean
    GenerateProceduralAssets(assets_);

    if (!config_.wad_path.empty()) {
        std::string wad_err;
        if (!wad_.LoadFromFile(config_.wad_path, &wad_err)) {
            if (error_out) *error_out = wad_err;
            return false;
        }
        assets_.LoadFromWad(wad_);
        mixer_.LoadWadSfx(wad_);
        mixer_.LoadGenMidi(wad_);
        if (!MapLoader::LoadFromWad(wad_, config_.map_name, map_, &wad_err)) {
            if (error_out) *error_out = wad_err;
            return false;
        }
        std::cout << "Loaded WAD '" << config_.wad_path << "' (" << wad_.Type()
                  << ", " << wad_.LumpCount() << " lumps), map '" << map_.name
                  << "' (" << map_.sectors.size() << " sectors, "
                  << map_.linedefs.size() << " linedefs, "
                  << map_.nodes.size() << " BSP nodes)\n";
    } else {
        map_ = BuildProceduralMap();
        std::cout << "Using built-in procedural map '" << map_.name
                  << "' (" << map_.sectors.size() << " sectors, "
                  << map_.linedefs.size() << " linedefs, "
                  << map_.nodes.size() << " BSP nodes)\n";
    }

    RestartLevel();
    mode_ = config_.start_in_game ? GameMode::Playing : GameMode::Title;
    UpdateMusicForMode();
    return true;
}

void GameEngine::UpdateMusicForMode() {
    if (map_.is_procedural || !wad_.IsLoaded()) return;
    if (mode_ == GameMode::Title) {
        if (!mixer_.PlayMusicFromWad(wad_, "D_INTRO")) {
            mixer_.PlayMusicFromWad(wad_, "D_" + map_.name);
        }
    } else if (mode_ == GameMode::LevelClear || mode_ == GameMode::Wiping) {
        mixer_.PlayMusicFromWad(wad_, "D_INTER");
    } else if (mode_ == GameMode::Playing) {
        std::string track = "D_" + map_.name;
        if (!mixer_.PlayMusicFromWad(wad_, track)) {
            if (map_.name == "MAP01") mixer_.PlayMusicFromWad(wad_, "D_RUNNIN");
        }
    }
}

void GameEngine::RequestWeaponSwitch(WeaponType target) {
    if (player_.weapon == target && player_.weapon_anim == PlayerState::WeaponAnim::Ready &&
        !player_.has_pending_weapon) {
        return;
    }
    if (player_.has_pending_weapon && player_.pending_weapon == target) {
        return;
    }
    player_.pending_weapon = target;
    player_.has_pending_weapon = true;
    player_.weapon_anim = PlayerState::WeaponAnim::Lowering;
    player_.muzzle_flash = 0;
}

void GameEngine::RestartLevel() {
    // Reset dynamic sectors and one-shot triggers cleanly
    for (auto& s : map_.sectors) {
        s.floor_height = s.orig_floor;
        s.ceil_height = s.orig_ceil;
        s.light_level = s.base_light;
        s.floor_moving = false;
        s.ceil_moving = false;
        s.crusher_active = false;
        s.crusher_down = true;
        s.base_floor = s.orig_floor;
        if (s.is_door) {
            s.door_open = (s.orig_ceil > s.orig_floor + 4.0);
            s.door_stay_open = s.door_open;
            s.door_target = s.orig_ceil;
            s.door_timer = 0;
            s.door_speed = 4.0;
        }
        if (s.is_lift) {
            s.lift_high = s.orig_floor;
            s.lift_down = false;
            s.lift_perpetual = false;
            s.lift_timer = 0;
            s.lift_speed = 4.0;
        }
    }
    for (auto& ld : map_.linedefs) {
        ld.seen = false;
        ld.triggered = false;
        ld.switch_reset_tics = 0;
        SwapSwitchTex(map_, ld, '2', '1');
    }

    if (!carry_over_player_) {
        player_ = PlayerState{};
    } else {
        player_.has_blue_key = false;
        player_.has_yellow_key = false;
        player_.has_red_key = false;
        player_.damage_flash = 0.0f;
        player_.pickup_flash = 0.0f;
        player_.muzzle_flash = 0;
        player_.weapon_cooldown = 0;
        player_.vx = player_.vy = player_.vz = 0.0;
        carry_over_player_ = false;
    }
    entities_.clear();
    total_enemies_ = 0;
    total_items_ = 0;
    items_collected_ = 0;
    level_start_tic_ = tick_count_;
    level_end_tic_ = -1;
    automap_open_ = false;
    has_comp_map_ = false;
    exit_delay_tics_ = 0;
    wipe_capture_pending_ = false;
    wipe_src_.clear();
    next_entity_id_ = 1;
    has_boss_shooter_ = false;
    boss_targets_.clear();
    boss_cube_timer_ = 105;
    boss_target_idx_ = 0;
    boss_deaths_fired_.fill(false);
    menu_selection_ = 0;
    message_.clear();
    message_timer_ = 0;

    SpawnEntitiesFromMap();

    // Snap player to floor height of starting sector
    int sec = map_.PointInSector(player_.x, player_.y);
    if (sec >= 0 && static_cast<size_t>(sec) < map_.sectors.size()) {
        player_.sector = sec;
        player_.z = map_.sectors[sec].floor_height;
    }

    ShowMessage("ENTERED " + map_.name, 105);
    UpdateMusicForMode();
    if (console_log_.empty()) {
        PrintConsole("MOOD DOOM CONSOLE - TYPE 'HELP' FOR COMMANDS");
    }
}

std::string GameEngine::NextMapName() const {
    if (map_.is_procedural || !wad_.IsLoaded()) return "";
    // E1M1 -> E1M2 ... -> E1M8 -> E2M1 ...
    if (map_.name.size() == 4 && map_.name[0] == 'E' && map_.name[2] == 'M') {
        int ep = map_.name[1] - '0';
        int m = map_.name[3] - '0';
        if (m < 8) {
            std::string cand = "E" + std::to_string(ep) + "M" + std::to_string(m + 1);
            if (wad_.FindLump(cand)) return cand;
        }
        std::string next_ep = "E" + std::to_string(ep + 1) + "M1";
        if (wad_.FindLump(next_ep)) return next_ep;
    }
    // MAP01 -> MAP02 ... -> MAP32
    if (map_.name.size() == 5 && map_.name.rfind("MAP", 0) == 0) {
        int num = (map_.name[3] - '0') * 10 + (map_.name[4] - '0');
        char buf[8];
        std::snprintf(buf, sizeof(buf), "MAP%02d", num + 1);
        if (wad_.FindLump(buf)) return buf;
    }
    return "";
}

void GameEngine::ReturnToMainMenu() {
    console_open_ = false;
    automap_open_ = false;
    carry_over_player_ = false;
    message_.clear();
    message_timer_ = 0;
    mode_ = GameMode::Title;
    level_end_tic_ = -1;
    exit_delay_tics_ = 0;
    wipe_capture_pending_ = false;
    wipe_src_.clear();
    menu_selection_ = 0;
    UpdateMusicForMode();
}

bool GameEngine::AdvanceToNextLevel() {
    std::string next = NextMapName();
    if (next.empty()) {
        RestartLevel();
        mode_ = GameMode::Playing;
        return false;
    }
    MapData next_map;
    std::string err;
    if (!MapLoader::LoadFromWad(wad_, next, next_map, &err)) {
        std::cerr << "Failed to load next map '" << next << "': " << err << "\n";
        RestartLevel();
        mode_ = GameMode::Playing;
        return false;
    }
    map_ = std::move(next_map);
    carry_over_player_ = true;
    RestartLevel();
    mode_ = GameMode::Playing;
    return true;
}

void GameEngine::SpawnEntitiesFromMap() {
    auto pick_spr = [&](const char* wad_spr, const char* fallback_spr) -> std::string {
        if (!map_.is_procedural && assets_.FindSprite(wad_spr)) {
            return wad_spr;
        }
        return fallback_spr;
    };

    const SkillParams skill = GetSkillParams(config_.skill);
    bool found_p1 = false;
    for (const auto& t : map_.things) {
        // Classic DOOM single-player thing filtering: skip multiplayer-only (0x10)
        // and filter enemies/pickups by skill bit (0x01 easy, 0x02 medium, 0x04 hard).
        if (!map_.is_procedural && t.type != 1 && t.type != 14) {
            if (t.flags & 0x0010) continue; // multiplayer only
            if ((t.flags & 0x0007) != 0 && (t.flags & skill.thing_flag) == 0) continue;
        }

        int sec = map_.PointInSector(t.x, t.y);
        double fz = (sec >= 0 && static_cast<size_t>(sec) < map_.sectors.size())
                        ? map_.sectors[sec].floor_height
                        : 0.0;

        switch (t.type) {
            case 1: // Player 1 start
                if (!found_p1) {
                    player_.x = t.x;
                    player_.y = t.y;
                    player_.yaw = t.angle;
                    player_.z = fz;
                    found_p1 = true;
                }
                break;

            // Enemies
            case 3004: // Zombieman / Trooper (drops Ammo Clip)
            case 9:    // Shotgun guy (drops Shotgun)
            case 65:   // Chaingunner (drops Chaingun)
            {
                Entity e;
                e.kind = EntityKind::Enemy;
                e.archetype = EnemyArchetype::Trooper;
                e.x = t.x; e.y = t.y; e.z = fz; e.yaw = t.angle;
                e.radius = 18.0; e.height = 54.0;
                e.hp = e.max_hp = (t.type == 65) ? 70 : (t.type == 9) ? 30 : 20;
                e.solid = true; e.scale = 1.0;
                e.sprite_prefix = (t.type == 65) ? "CPOS" : (t.type == 9) ? "SPOS" : "POSS";
                e.sprite_frame = 'A';
                e.rotatable = !map_.is_procedural;
                e.sprite = (t.type == 65) ? pick_spr("CPOSA1", "TROOPER")
                         : (t.type == 9)  ? pick_spr("SPOSA1", "TROOPER")
                                          : pick_spr("POSSA1", "TROOPER");
                e.drop_pickup = (t.type == 65) ? PickupKind::Chaingun
                              : (t.type == 9)  ? PickupKind::Shotgun
                                               : PickupKind::AmmoClip;
                entities_.push_back(e);
                ++total_enemies_;
                break;
            }
            case 3001: // Imp
            {
                Entity e;
                e.kind = EntityKind::Enemy;
                e.archetype = EnemyArchetype::Imp;
                e.x = t.x; e.y = t.y; e.z = fz; e.yaw = t.angle;
                e.radius = 19.0; e.height = 54.0;
                e.hp = e.max_hp = 60;
                e.solid = true; e.scale = 1.05;
                e.sprite_prefix = "TROO";
                e.sprite_frame = 'A';
                e.rotatable = !map_.is_procedural;
                e.sprite = pick_spr("TROOA1", "IMP");
                entities_.push_back(e);
                ++total_enemies_;
                break;
            }
            case 3002: // Pinky Demon
            case 58:   // Spectre (partial invisibility fuzz)
            {
                Entity e;
                e.kind = EntityKind::Enemy;
                e.archetype = EnemyArchetype::Demon;
                e.x = t.x; e.y = t.y; e.z = fz; e.yaw = t.angle;
                e.radius = 22.0; e.height = 56.0;
                e.hp = e.max_hp = 150;
                e.solid = true; e.scale = 1.05;
                e.fuzzy = (t.type == 58);
                e.sprite_prefix = "SARG";
                e.sprite_frame = 'A';
                e.rotatable = !map_.is_procedural;
                e.sprite = pick_spr("SARGA1", "IMP");
                entities_.push_back(e);
                ++total_enemies_;
                break;
            }
            case 3005: // Cacodemon
            {
                Entity e;
                e.kind = EntityKind::Enemy;
                e.archetype = EnemyArchetype::Cacodemon;
                e.x = t.x; e.y = t.y; e.z = fz + 24.0; e.yaw = t.angle;
                e.radius = 24.0; e.height = 56.0;
                e.hp = e.max_hp = 220;
                e.solid = true; e.scale = 1.1;
                e.sprite_prefix = "HEAD";
                e.sprite_frame = 'A';
                e.rotatable = !map_.is_procedural;
                e.sprite = pick_spr("HEADA1", "BARON");
                entities_.push_back(e);
                ++total_enemies_;
                break;
            }
            case 3006: // Lost Soul
            {
                Entity e;
                e.kind = EntityKind::Enemy;
                e.archetype = EnemyArchetype::LostSoul;
                e.x = t.x; e.y = t.y; e.z = fz + 20.0; e.yaw = t.angle;
                e.radius = 16.0; e.height = 42.0;
                e.hp = e.max_hp = 50;
                e.solid = true; e.scale = 0.95;
                e.sprite_prefix = "SKUL";
                e.sprite_frame = 'A';
                e.fullbright = true;
                e.rotatable = !map_.is_procedural;
                e.sprite = pick_spr("SKULA1", "FIREBALL");
                entities_.push_back(e);
                ++total_enemies_;
                break;
            }
            case 3003: // Baron of Hell
            {
                Entity e;
                e.kind = EntityKind::Enemy;
                e.archetype = EnemyArchetype::Baron;
                e.x = t.x; e.y = t.y; e.z = fz; e.yaw = t.angle;
                e.radius = 24.0; e.height = 68.0;
                e.hp = e.max_hp = 1000;
                e.solid = true; e.scale = 1.15;
                e.sprite_prefix = "BOSS";
                e.sprite_frame = 'A';
                e.rotatable = !map_.is_procedural;
                e.sprite = pick_spr("BOSSA1", "BARON");
                entities_.push_back(e);
                ++total_enemies_;
                break;
            }
            case 69: // Hell Knight (DOOM II)
            {
                Entity e;
                e.kind = EntityKind::Enemy;
                e.archetype = EnemyArchetype::HellKnight;
                e.x = t.x; e.y = t.y; e.z = fz; e.yaw = t.angle;
                e.radius = 24.0; e.height = 64.0;
                e.hp = e.max_hp = 500;
                e.solid = true; e.scale = 1.1;
                e.sprite_prefix = (!map_.is_procedural && assets_.FindSprite("BOS2A1C1")) ? "BOS2" : "BOSS";
                e.sprite_frame = 'A';
                e.rotatable = !map_.is_procedural;
                e.sprite = pick_spr("BOS2A1C1", "BARON");
                entities_.push_back(e);
                ++total_enemies_;
                break;
            }
            case 68: // Arachnotron (DOOM II)
            {
                Entity e;
                e.kind = EntityKind::Enemy;
                e.archetype = EnemyArchetype::Arachnotron;
                e.x = t.x; e.y = t.y; e.z = fz; e.yaw = t.angle;
                e.radius = 32.0; e.height = 64.0;
                e.hp = e.max_hp = 500;
                e.solid = true; e.scale = 1.0;
                e.sprite_prefix = "BSPI";
                e.sprite_frame = 'A';
                e.rotatable = !map_.is_procedural;
                e.sprite = pick_spr("BSPIA1D1", "BARON");
                entities_.push_back(e);
                ++total_enemies_;
                break;
            }
            case 67: // Mancubus (DOOM II)
            {
                Entity e;
                e.kind = EntityKind::Enemy;
                e.archetype = EnemyArchetype::Mancubus;
                e.x = t.x; e.y = t.y; e.z = fz; e.yaw = t.angle;
                e.radius = 30.0; e.height = 64.0;
                e.hp = e.max_hp = 600;
                e.solid = true; e.scale = 1.05;
                e.sprite_prefix = "FATT";
                e.sprite_frame = 'A';
                e.rotatable = !map_.is_procedural;
                e.sprite = pick_spr("FATTA1", "BARON");
                entities_.push_back(e);
                ++total_enemies_;
                break;
            }
            case 66: // Revenant (DOOM II)
            {
                Entity e;
                e.kind = EntityKind::Enemy;
                e.archetype = EnemyArchetype::Revenant;
                e.x = t.x; e.y = t.y; e.z = fz; e.yaw = t.angle;
                e.radius = 20.0; e.height = 56.0;
                e.hp = e.max_hp = 300;
                e.solid = true; e.scale = 1.0;
                e.sprite_prefix = "SKEL";
                e.sprite_frame = 'A';
                e.rotatable = !map_.is_procedural;
                e.sprite = pick_spr("SKELA1D1", "IMP");
                entities_.push_back(e);
                ++total_enemies_;
                break;
            }
            case 71: // Pain Elemental (DOOM II)
            {
                Entity e;
                e.kind = EntityKind::Enemy;
                e.archetype = EnemyArchetype::PainElemental;
                e.x = t.x; e.y = t.y; e.z = fz + 24.0; e.yaw = t.angle;
                e.radius = 26.0; e.height = 56.0;
                e.hp = e.max_hp = 400;
                e.solid = true; e.scale = 1.05;
                e.sprite_prefix = "PAIN";
                e.sprite_frame = 'A';
                e.rotatable = !map_.is_procedural;
                e.sprite = pick_spr("PAINA1", "BARON");
                entities_.push_back(e);
                ++total_enemies_;
                break;
            }
            case 64: // Arch-Vile (DOOM II)
            {
                Entity e;
                e.kind = EntityKind::Enemy;
                e.archetype = EnemyArchetype::ArchVile;
                e.x = t.x; e.y = t.y; e.z = fz; e.yaw = t.angle;
                e.radius = 20.0; e.height = 56.0;
                e.hp = e.max_hp = 700;
                e.solid = true; e.scale = 1.05;
                e.sprite_prefix = "VILE";
                e.sprite_frame = 'A';
                e.rotatable = !map_.is_procedural;
                e.sprite = pick_spr("VILEA1D1", "BARON");
                entities_.push_back(e);
                ++total_enemies_;
                break;
            }
            case 84: // Wolfenstein SS (DOOM II)
            {
                Entity e;
                e.kind = EntityKind::Enemy;
                e.archetype = EnemyArchetype::WolfSS;
                e.x = t.x; e.y = t.y; e.z = fz; e.yaw = t.angle;
                e.radius = 18.0; e.height = 56.0;
                e.hp = e.max_hp = 50;
                e.solid = true; e.scale = 1.0;
                e.sprite_prefix = "SSWV";
                e.sprite_frame = 'A';
                e.rotatable = !map_.is_procedural;
                e.sprite = pick_spr("SSWVA1", "TROOPER");
                e.drop_pickup = PickupKind::AmmoClip;
                entities_.push_back(e);
                ++total_enemies_;
                break;
            }
            case 16: // Cyberdemon
            {
                Entity e;
                e.kind = EntityKind::Enemy;
                e.archetype = EnemyArchetype::Cyberdemon;
                e.x = t.x; e.y = t.y; e.z = fz; e.yaw = t.angle;
                e.radius = 32.0; e.height = 100.0;
                e.hp = e.max_hp = 900;
                e.solid = true; e.scale = 1.2;
                e.sprite_prefix = "CYBR";
                e.sprite_frame = 'A';
                e.rotatable = !map_.is_procedural;
                e.sprite = pick_spr("CYBRA1", "BARON");
                entities_.push_back(e);
                ++total_enemies_;
                break;
            }
            case 7: // Spider Mastermind
            {
                Entity e;
                e.kind = EntityKind::Enemy;
                e.archetype = EnemyArchetype::SpiderMastermind;
                e.x = t.x; e.y = t.y; e.z = fz; e.yaw = t.angle;
                e.radius = 40.0; e.height = 96.0;
                e.hp = e.max_hp = 800;
                e.solid = true; e.scale = 1.15;
                e.sprite_prefix = "SPID";
                e.sprite_frame = 'A';
                e.rotatable = !map_.is_procedural;
                e.sprite = pick_spr("SPIDA1", "BARON");
                entities_.push_back(e);
                ++total_enemies_;
                break;
            }

            // Pickups
            case 2011: { // Stimpack
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::Stimpack;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 16.0;
                e.sprite = pick_spr("STIMA0", "MEDIKIT"); e.scale = map_.is_procedural ? 0.8 : 1.0;
                entities_.push_back(e); break;
            }
            case 2012: { // Medikit
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::Medikit;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 16.0;
                e.sprite = pick_spr("MEDIA0", "MEDIKIT"); e.scale = 1.0;
                entities_.push_back(e); break;
            }
            case 2014: { // Health bonus (+1 HP up to 200)
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::HealthBonus;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 14.0;
                e.sprite = pick_spr("BON1A0", "MEDIKIT"); e.scale = 1.0;
                entities_.push_back(e); ++total_items_; break;
            }
            case 2015: { // Armor bonus (+1 Armor up to 200)
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::ArmorBonus;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 14.0;
                e.sprite = pick_spr("BON2A0", "ARMOR"); e.scale = 1.0;
                entities_.push_back(e); ++total_items_; break;
            }
            case 2007: case 2048: { // Ammo clip / box
                Entity e; e.kind = EntityKind::Pickup;
                e.pickup = (t.type == 2048) ? PickupKind::AmmoBox : PickupKind::AmmoClip;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 16.0;
                e.sprite = (t.type == 2048) ? pick_spr("AMMOA0", "AMMO") : pick_spr("CLIPA0", "AMMO");
                e.scale = map_.is_procedural ? 0.9 : 1.0;
                entities_.push_back(e); break;
            }
            case 2008: case 2049: { // Shells / box
                Entity e; e.kind = EntityKind::Pickup;
                e.pickup = (t.type == 2049) ? PickupKind::ShellBox : PickupKind::Shells;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 16.0;
                e.sprite = (t.type == 2049) ? pick_spr("SBOXA0", "SHELLS") : pick_spr("SHELA0", "SHELLS");
                e.scale = map_.is_procedural ? 0.95 : 1.0;
                entities_.push_back(e); break;
            }
            case 2018: case 2019: { // Green (100) / Blue (200) Armor
                Entity e; e.kind = EntityKind::Pickup;
                e.pickup = (t.type == 2019) ? PickupKind::BlueArmor : PickupKind::Armor;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 16.0;
                e.sprite = (t.type == 2018) ? pick_spr("ARM1A0", "ARMOR") : pick_spr("ARM2A0", "ARMOR");
                e.scale = map_.is_procedural ? 0.95 : 1.0;
                entities_.push_back(e); break;
            }
            case 2001: { // Shotgun
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::Shotgun;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 18.0;
                e.sprite = pick_spr("SHOTA0", "SHOTGUN"); e.scale = map_.is_procedural ? 1.05 : 1.0;
                entities_.push_back(e); break;
            }
            case 82: { // Super Shotgun (DOOM II)
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::SuperShotgun;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 18.0;
                e.sprite = pick_spr("SGN2A0", "SHOTGUN"); e.scale = 1.0;
                entities_.push_back(e); break;
            }
            case 83: { // Megasphere (DOOM II)
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::Megasphere;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 18.0; e.fullbright = true;
                e.sprite = pick_spr("MEGAA0", "MEDIKIT"); e.scale = 1.0;
                entities_.push_back(e); ++total_items_; break;
            }
            case 2022: { // Invulnerability Sphere
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::Invulnerability;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 18.0; e.fullbright = true;
                e.sprite = pick_spr("PINVA0", "MEDIKIT"); e.scale = 1.0;
                entities_.push_back(e); ++total_items_; break;
            }
            case 2023: { // Berserk Pack
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::Berserk;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 18.0; e.fullbright = true;
                e.sprite = pick_spr("PSTRA0", "MEDIKIT"); e.scale = 1.0;
                entities_.push_back(e); ++total_items_; break;
            }
            case 2024: { // Partial Invisibility
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::Invisibility;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 18.0; e.fullbright = true;
                e.sprite = pick_spr("PINSA0", "MEDIKIT"); e.scale = 1.0;
                entities_.push_back(e); ++total_items_; break;
            }
            case 2025: { // Radiation Suit
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::RadSuit;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 18.0;
                e.sprite = pick_spr("SUITA0", "ARMOR"); e.scale = 1.0;
                entities_.push_back(e); break;
            }
            case 2026: { // Computer Area Map
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::ComputerMap;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 18.0; e.fullbright = true;
                e.sprite = pick_spr("PMAPA0", "KEY"); e.scale = 1.0;
                entities_.push_back(e); ++total_items_; break;
            }
            case 2045: { // Light Amplification Visor
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::LightAmp;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 18.0; e.fullbright = true;
                e.sprite = pick_spr("PVISA0", "KEY"); e.scale = 1.0;
                entities_.push_back(e); ++total_items_; break;
            }
            case 5: case 40: { // Blue Keycard / Skull
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::BlueKey;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 16.0;
                e.sprite = pick_spr("BKEYA0", "KEY"); e.scale = 0.95;
                e.fullbright = true;
                entities_.push_back(e); break;
            }
            case 6: case 39: { // Yellow Keycard / Skull
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::YellowKey;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 16.0;
                e.sprite = pick_spr("YKEYA0", "KEY"); e.scale = 0.95;
                e.fullbright = true;
                entities_.push_back(e); break;
            }
            case 13: case 38: { // Red Keycard / Skull
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::RedKey;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 16.0;
                e.sprite = pick_spr("RKEYA0", "KEY"); e.scale = 0.95;
                e.fullbright = true;
                entities_.push_back(e); break;
            }
            case 2013: { // Soulsphere
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::Soulsphere;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 18.0; e.fullbright = true;
                e.sprite = pick_spr("SOULA0", "MEDIKIT"); e.scale = 1.0;
                entities_.push_back(e); ++total_items_; break;
            }
            case 2010: { // Rocket
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::Rocket;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 16.0;
                e.sprite = pick_spr("ROCKA0", "AMMO"); e.scale = 1.0;
                entities_.push_back(e); break;
            }
            case 2046: { // Box of Rockets
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::RocketBox;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 18.0;
                e.sprite = pick_spr("BROKA0", "AMMO"); e.scale = 1.0;
                entities_.push_back(e); break;
            }
            case 2047: { // Energy Cell
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::Cell;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 16.0;
                e.sprite = pick_spr("CELLA0", "AMMO"); e.scale = 1.0;
                entities_.push_back(e); break;
            }
            case 17: { // Energy Cell Pack
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::CellPack;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 18.0;
                e.sprite = pick_spr("CELPA0", "AMMO"); e.scale = 1.0;
                entities_.push_back(e); break;
            }
            case 8: { // Backpack
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::Backpack;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 16.0;
                e.sprite = pick_spr("BPAKA0", "AMMO"); e.scale = 1.0;
                entities_.push_back(e); ++total_items_; break;
            }
            case 2002: { // Chaingun
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::Chaingun;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 18.0;
                e.sprite = pick_spr("MGUNA0", "SHOTGUN"); e.scale = 1.0;
                entities_.push_back(e); break;
            }
            case 2003: { // Rocket Launcher
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::RocketLauncher;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 18.0;
                e.sprite = pick_spr("LAUNA0", "SHOTGUN"); e.scale = 1.0;
                entities_.push_back(e); break;
            }
            case 2004: { // Plasma Rifle
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::PlasmaRifle;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 18.0;
                e.sprite = pick_spr("PLASA0", "SHOTGUN"); e.scale = 1.0;
                entities_.push_back(e); break;
            }
            case 2005: { // Chainsaw
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::Chainsaw;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 18.0;
                e.sprite = pick_spr("CSAWA0", "SHOTGUN"); e.scale = 1.0;
                entities_.push_back(e); break;
            }
            case 2006: { // BFG9000
                Entity e; e.kind = EntityKind::Pickup; e.pickup = PickupKind::BFG;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 20.0;
                e.sprite = pick_spr("BFUGA0", "SHOTGUN"); e.scale = 1.0;
                entities_.push_back(e); break;
            }
            // Classic decorative props
            case 2028: { // Floor lamp
                if (!map_.is_procedural && assets_.FindSprite("COLUA0")) {
                    Entity e; e.kind = EntityKind::Prop; e.x = t.x; e.y = t.y; e.z = fz;
                    e.sprite = "COLUA0"; e.fullbright = true; e.solid = true; e.radius = 12.0;
                    entities_.push_back(e);
                } break;
            }
            case 48: { // Tech pillar
                if (!map_.is_procedural && assets_.FindSprite("ELECA0")) {
                    Entity e; e.kind = EntityKind::Prop; e.x = t.x; e.y = t.y; e.z = fz;
                    e.sprite = "ELECA0"; e.solid = true; e.radius = 16.0;
                    entities_.push_back(e);
                } break;
            }
            case 34: { // Candle
                if (!map_.is_procedural && assets_.FindSprite("CANDA0")) {
                    Entity e; e.kind = EntityKind::Prop; e.x = t.x; e.y = t.y; e.z = fz;
                    e.sprite = "CANDA0"; e.fullbright = true;
                    entities_.push_back(e);
                } break;
            }
            case 35: { // Candelabra
                if (!map_.is_procedural && assets_.FindSprite("CBRAA0")) {
                    Entity e; e.kind = EntityKind::Prop; e.x = t.x; e.y = t.y; e.z = fz;
                    e.sprite = "CBRAA0"; e.fullbright = true; e.solid = true; e.radius = 12.0;
                    entities_.push_back(e);
                } break;
            }
            case 15: case 18: case 19: case 20: case 21: case 22: case 23: { // Dead bodies
                if (!map_.is_procedural && assets_.FindSprite("PLAYW0")) {
                    Entity e; e.kind = EntityKind::Prop; e.x = t.x; e.y = t.y; e.z = fz;
                    e.sprite = "PLAYW0";
                    entities_.push_back(e);
                } break;
            }
            case 2035: { // Explosive barrel
                Entity e; e.kind = EntityKind::Barrel;
                e.x = t.x; e.y = t.y; e.z = fz; e.radius = 12.0; e.height = 34.0;
                e.hp = e.max_hp = 20; e.solid = true;
                e.sprite_prefix = "BAR1";
                e.sprite_frame = 'A';
                e.sprite = pick_spr("BAR1A0", "BARREL"); e.scale = 0.98;
                entities_.push_back(e); break;
            }
            case 72: { // Commander Keen (MAP32 hanging trigger)
                Entity e; e.kind = EntityKind::Enemy;
                e.archetype = EnemyArchetype::CommanderKeen;
                e.x = t.x; e.y = t.y; e.z = fz + 40.0; e.yaw = t.angle;
                e.radius = 18.0; e.height = 72.0;
                e.hp = e.max_hp = 100; e.solid = true; e.scale = 1.0;
                e.sprite_prefix = "KEEN"; e.sprite_frame = 'A';
                e.sprite = pick_spr("KEENA0", "IMP");
                entities_.push_back(e); break;
            }
            case 88: { // Romero Head (MAP30 Icon of Sin kill target)
                Entity e; e.kind = EntityKind::Enemy;
                e.archetype = EnemyArchetype::RomeroHead;
                e.x = t.x; e.y = t.y; e.z = fz; e.yaw = t.angle;
                e.radius = 24.0; e.height = 48.0;
                e.hp = e.max_hp = 250; e.solid = true; e.scale = 1.0;
                e.sprite_prefix = "BBRN"; e.sprite_frame = 'A';
                e.sprite = pick_spr("BBRNA0", "BARON");
                entities_.push_back(e); break;
            }
            case 89: { // Icon of Sin Cube Shooter (MAP30)
                has_boss_shooter_ = true;
                boss_shooter_x_ = t.x;
                boss_shooter_y_ = t.y;
                boss_shooter_z_ = fz + 32.0;
                break;
            }
            case 87: { // Icon of Sin Spawn Spot (MAP30)
                boss_targets_.push_back({t.x, t.y, fz});
                break;
            }
            default: break;
        }
    }

    if (!found_p1 && !map_.sectors.empty()) {
        player_.x = (map_.min_x + map_.max_x) * 0.5;
        player_.y = (map_.min_y + map_.max_y) * 0.5;
    }

    // Assign stable IDs and record original spawn coordinates for Nightmare! respawning
    for (auto& e : entities_) {
        e.id = next_entity_id_++;
        if (e.kind == EntityKind::Enemy) {
            e.spawn_x = e.x;
            e.spawn_y = e.y;
            e.spawn_z = e.z;
            e.spawn_yaw = e.yaw;
        }
    }
}

void GameEngine::ShowMessage(const std::string& msg, int duration_tics) {
    message_ = msg;
    message_timer_ = duration_tics;
}

void GameEngine::ComputeSpatial(double wx, double wy, float& out_gain, float& out_pan,
                                bool& out_occluded) const {
    double dx = wx - player_.x;
    double dy = wy - player_.y;
    double dist = std::hypot(dx, dy);

    // Classic DOOM distance falloff: full volume inside 160 units, silent past 1250 units
    constexpr double kClipDist = 160.0;
    constexpr double kMaxDist = 1250.0;
    if (dist >= kMaxDist) {
        out_gain = 0.0f;
        out_pan = 0.0f;
        out_occluded = false;
        return;
    }

    if (dist <= kClipDist) {
        out_gain = 1.0f;
    } else {
        double t = (dist - kClipDist) / (kMaxDist - kClipDist);
        out_gain = static_cast<float>(Clamp((1.0 - t) * (1.0 - t * 0.35), 0.0, 1.0));
    }

    // Equal-power stereo pan: dot(direction_to_source, player_right)
    if (dist > 8.0) {
        double right_x = std::sin(player_.yaw);
        double right_y = -std::cos(player_.yaw);
        double dot = (dx * right_x + dy * right_y) / dist;
        out_pan = static_cast<float>(Clamp(dot, -1.0, 1.0));
    } else {
        out_pan = 0.0f;
    }

    out_occluded = (dist > 64.0) && !HasLineOfSight(player_.x, player_.y, wx, wy);
}

void GameEngine::PlaySpatial(SfxId id, double wx, double wy, float base_volume) {
    float gain = 0.0f, pan = 0.0f;
    bool occluded = false;
    ComputeSpatial(wx, wy, gain, pan, occluded);
    float final_vol = base_volume * gain;
    if (final_vol > 0.01f) {
        mixer_.Play(id, final_vol, pan, occluded);
    }
}

int GameEngine::EnemiesRemaining() const {
    int count = 0;
    for (const auto& e : entities_) {
        if (e.alive && e.kind == EntityKind::Enemy &&
            e.anim_state != AnimState::Dying && e.anim_state != AnimState::Dead) {
            ++count;
        }
    }
    return count;
}

void GameEngine::HandleMenuInput(const InputState& input) {
    auto adjust_setting = [&](int row, int dir) {
        switch (row) {
            case 0: // SFX Volume
                config_.sfx_volume = Clamp(config_.sfx_volume + dir * 0.1f, 0.0f, 1.0f);
                mixer_.SetMasterVolume(config_.sfx_volume);
                mixer_.Play(SfxId::SwitchOn, 0.7f);
                break;
            case 1: // Music Volume
                config_.music_volume = Clamp(config_.music_volume + dir * 0.1f, 0.0f, 1.0f);
                mixer_.SetMusicVolume(config_.music_volume);
                break;
            case 2: { // Music Engine (OPL2 FM / WAVETABLE / CHIPTUNE)
                int count = static_cast<int>(MusicEngineKind::Count);
                config_.music_engine = (config_.music_engine + dir + count) % count;
                mixer_.SetMusicEngine(static_cast<MusicEngineKind>(config_.music_engine));
                mixer_.Play(SfxId::SwitchOn, 0.6f);
                break;
            }
            case 3: // Sound mute toggle
                config_.mute_audio = !config_.mute_audio;
                mixer_.SetMuted(config_.mute_audio);
                if (!config_.mute_audio) mixer_.Play(SfxId::SwitchOn, 0.7f);
                break;
            case 4: // Mouse sensitivity
                config_.mouse_sensitivity = Clamp(
                    std::round((config_.mouse_sensitivity + dir * 0.2f) * 10.0f) / 10.0f,
                    0.2f, 2.5f);
                mixer_.Play(SfxId::SwitchOn, 0.6f);
                break;
            case 5: // Always Run
                config_.always_run = !config_.always_run;
                mixer_.Play(SfxId::SwitchOn, 0.6f);
                break;
            case 6: // Crosshair
                config_.show_crosshair = !config_.show_crosshair;
                mixer_.Play(SfxId::SwitchOn, 0.6f);
                break;
            case 7: // HUD Size (OFF / SMALL / MEDIUM / CLASSIC)
                config_.hud_size = Clamp(config_.hud_size + dir, 0, 3);
                mixer_.Play(SfxId::SwitchOn, 0.6f);
                break;
            case 8: // Gamma calibration (0.5 .. 2.5)
                config_.gamma = Clamp(
                    std::round((config_.gamma + dir * 0.1f) * 10.0f) / 10.0f,
                    0.5f, 2.5f);
                mixer_.Play(SfxId::SwitchOn, 0.55f);
                break;
            case 9: // Brightness calibration (-50% .. +50%)
                config_.brightness = Clamp(
                    std::round((config_.brightness + dir * 0.05f) * 100.0f) / 100.0f,
                    -0.5f, 0.5f);
                mixer_.Play(SfxId::SwitchOn, 0.55f);
                break;
            case 10: // Show FPS
                config_.show_fps = !config_.show_fps;
                mixer_.Play(SfxId::SwitchOn, 0.6f);
                break;
            case 11: // Fullscreen
                config_.fullscreen = !config_.fullscreen;
                fullscreen_dirty_ = true;
                mixer_.Play(SfxId::SwitchOn, 0.6f);
                break;
            case 12: // Back
                mode_ = settings_return_mode_;
                menu_selection_ = 3;
                mixer_.Play(SfxId::SwitchOn, 0.7f);
                break;
            default: break;
        }
    };

    if (mode_ == GameMode::Title) {
        constexpr int kCount = 5;
        if (input.mouse_moved || input.mouse_clicked) {
            for (int i = 0; i < kCount; ++i) {
                int y = 92 + i * 13;
                if (input.mouse_y >= y - 2 && input.mouse_y <= y + 9 &&
                    input.mouse_x >= 32 && input.mouse_x <= kScreenWidth - 32) {
                    if (menu_selection_ != i) mixer_.Play(SfxId::SwitchOn, 0.35f);
                    menu_selection_ = i;
                    break;
                }
            }
        }
        if (input.up_pressed) {
            menu_selection_ = (menu_selection_ + kCount - 1) % kCount;
            mixer_.Play(SfxId::SwitchOn, 0.45f);
        }
        if (input.down_pressed) {
            menu_selection_ = (menu_selection_ + 1) % kCount;
            mixer_.Play(SfxId::SwitchOn, 0.45f);
        }
        if (input.pause_pressed) {
            should_quit_ = true;
            return;
        }
        // Adjust difficulty level directly on the Main Menu row 2 (Left/Right or A/D)
        if (menu_selection_ == 2 && (input.left_pressed || input.right_pressed)) {
            int dir = input.right_pressed ? +1 : -1;
            config_.skill = ((config_.skill - 1 + dir + 5) % 5) + 1;
            ShowMessage(std::string("SKILL: ") + GetSkillParams(config_.skill).name, 90);
            mixer_.Play(SfxId::SwitchOn, 0.6f);
            return;
        }
        bool activate = input.confirm_pressed;
        if (input.mouse_clicked) {
            int y = 92 + menu_selection_ * 13;
            if (input.mouse_y >= y - 2 && input.mouse_y <= y + 9) activate = true;
        }
        if (activate) {
            if (menu_selection_ == 0) {
                mixer_.Play(SfxId::Pistol, 0.55f);
                // Start a fresh run from the initial map using the newly selected difficulty
                if (wad_.IsLoaded()) {
                    std::string start_map = config_.map_name;
                    if (map_.name != start_map && !start_map.empty()) {
                        MapLoader::LoadFromWad(wad_, start_map, map_, nullptr);
                    } else if (start_map.empty() && map_.name != "E1M1" && map_.name != "MAP01") {
                        MapLoader::LoadFromWad(wad_, "", map_, nullptr);
                    }
                }
                carry_over_player_ = false;
                RestartLevel();
                mode_ = GameMode::Playing;
                UpdateMusicForMode();
            } else if (menu_selection_ == 1) {
                mixer_.Play(SfxId::SwitchOn, 0.6f);
                RefreshSaveSlots();
                saveload_return_mode_ = GameMode::Title;
                mode_ = GameMode::LoadGame;
                menu_selection_ = 0;
            } else if (menu_selection_ == 2) {
                int dir = (input.mouse_clicked && input.mouse_x < kScreenWidth / 2) ? -1 : +1;
                config_.skill = ((config_.skill - 1 + dir + 5) % 5) + 1;
                ShowMessage(std::string("SKILL: ") + GetSkillParams(config_.skill).name, 90);
                mixer_.Play(SfxId::SwitchOn, 0.6f);
            } else if (menu_selection_ == 3) {
                mixer_.Play(SfxId::SwitchOn, 0.6f);
                settings_return_mode_ = GameMode::Title;
                mode_ = GameMode::Settings;
                menu_selection_ = 0;
            } else {
                should_quit_ = true;
            }
        }
        return;
    }

    if (mode_ == GameMode::Paused) {
        constexpr int kCount = 7;
        if (input.mouse_moved || input.mouse_clicked) {
            for (int i = 0; i < kCount; ++i) {
                int y = 50 + i * 15;
                if (input.mouse_y >= y - 2 && input.mouse_y <= y + 10 &&
                    input.mouse_x >= 40 && input.mouse_x <= kScreenWidth - 40) {
                    if (menu_selection_ != i) mixer_.Play(SfxId::SwitchOn, 0.35f);
                    menu_selection_ = i;
                    break;
                }
            }
        }
        if (input.pause_pressed) {
            mode_ = GameMode::Playing;
            return;
        }
        if (input.up_pressed) {
            menu_selection_ = (menu_selection_ + kCount - 1) % kCount;
            mixer_.Play(SfxId::SwitchOn, 0.45f);
        }
        if (input.down_pressed) {
            menu_selection_ = (menu_selection_ + 1) % kCount;
            mixer_.Play(SfxId::SwitchOn, 0.45f);
        }
        bool activate = input.confirm_pressed;
        if (input.mouse_clicked) {
            int y = 50 + menu_selection_ * 15;
            if (input.mouse_y >= y - 2 && input.mouse_y <= y + 10) activate = true;
        }
        if (activate) {
            mixer_.Play(SfxId::SwitchOn, 0.6f);
            if (menu_selection_ == 0) {
                mode_ = GameMode::Playing;
            } else if (menu_selection_ == 1) {
                RefreshSaveSlots();
                saveload_return_mode_ = GameMode::Paused;
                mode_ = GameMode::SaveGame;
                menu_selection_ = 0;
            } else if (menu_selection_ == 2) {
                RefreshSaveSlots();
                saveload_return_mode_ = GameMode::Paused;
                mode_ = GameMode::LoadGame;
                menu_selection_ = 0;
            } else if (menu_selection_ == 3) {
                settings_return_mode_ = GameMode::Paused;
                mode_ = GameMode::Settings;
                menu_selection_ = 0;
            } else if (menu_selection_ == 4) {
                RestartLevel();
                mode_ = GameMode::Playing;
            } else if (menu_selection_ == 5) {
                ReturnToMainMenu();
            } else {
                should_quit_ = true;
            }
        }
        return;
    }

    if (mode_ == GameMode::SaveGame || mode_ == GameMode::LoadGame) {
        constexpr int kCount = kSaveSlotCount + 1;
        bool is_save = (mode_ == GameMode::SaveGame);
        auto return_back = [&]() {
            mode_ = saveload_return_mode_;
            if (saveload_return_mode_ == GameMode::Title) {
                menu_selection_ = 1;
            } else {
                menu_selection_ = is_save ? 1 : 2;
            }
        };
        if (input.mouse_moved || input.mouse_clicked) {
            for (int i = 0; i < kSaveSlotCount; ++i) {
                int y = 44 + i * 16;
                if (input.mouse_y >= y - 2 && input.mouse_y <= y + 10 &&
                    input.mouse_x >= 24 && input.mouse_x <= kScreenWidth - 24) {
                    if (menu_selection_ != i) mixer_.Play(SfxId::SwitchOn, 0.35f);
                    menu_selection_ = i;
                    break;
                }
            }
            int back_y = 44 + kSaveSlotCount * 16 + 4;
            if (input.mouse_y >= back_y - 2 && input.mouse_y <= back_y + 9 &&
                input.mouse_x >= 100 && input.mouse_x <= kScreenWidth - 100) {
                if (menu_selection_ != kSaveSlotCount) mixer_.Play(SfxId::SwitchOn, 0.35f);
                menu_selection_ = kSaveSlotCount;
            }
        }
        if (input.pause_pressed) {
            return_back();
            mixer_.Play(SfxId::SwitchOn, 0.6f);
            return;
        }
        if (input.up_pressed) {
            menu_selection_ = (menu_selection_ + kCount - 1) % kCount;
            mixer_.Play(SfxId::SwitchOn, 0.45f);
        }
        if (input.down_pressed) {
            menu_selection_ = (menu_selection_ + 1) % kCount;
            mixer_.Play(SfxId::SwitchOn, 0.45f);
        }
        bool activate = input.confirm_pressed;
        if (input.mouse_clicked) {
            int y = (menu_selection_ < kSaveSlotCount)
                        ? (44 + menu_selection_ * 16)
                        : (44 + kSaveSlotCount * 16 + 4);
            if (input.mouse_y >= y - 2 && input.mouse_y <= y + 10) activate = true;
        }
        if (activate) {
            if (menu_selection_ == kSaveSlotCount) {
                return_back();
                mixer_.Play(SfxId::SwitchOn, 0.6f);
            } else {
                std::string slot = "slot" + std::to_string(menu_selection_ + 1);
                if (is_save) {
                    if (SaveGame(slot)) {
                        RefreshSaveSlots();
                        mixer_.Play(SfxId::PowerUp, 0.65f);
                        mode_ = GameMode::Playing;
                    }
                } else {
                    if (save_slots_[menu_selection_].exists && LoadGame(slot)) {
                        mixer_.Play(SfxId::PowerUp, 0.65f);
                        UpdateMusicForMode();
                    } else {
                        mixer_.Play(SfxId::PlayerHurt, 0.4f);
                        ShowMessage("EMPTY SAVE SLOT", 60);
                    }
                }
            }
        }
        return;
    }

    if (mode_ == GameMode::Settings) {
        constexpr int kCount = 13;
        if (input.mouse_moved || input.mouse_clicked) {
            for (int i = 0; i < kCount; ++i) {
                int y = 24 + i * 10;
                if (input.mouse_y >= y - 1 && input.mouse_y <= y + 8 &&
                    input.mouse_x >= 28 && input.mouse_x <= kScreenWidth - 28) {
                    if (menu_selection_ != i) mixer_.Play(SfxId::SwitchOn, 0.35f);
                    menu_selection_ = i;
                    break;
                }
            }
        }
        if (input.pause_pressed) {
            mode_ = settings_return_mode_;
            menu_selection_ = 3;
            mixer_.Play(SfxId::SwitchOn, 0.6f);
            return;
        }
        if (input.up_pressed) {
            menu_selection_ = (menu_selection_ + kCount - 1) % kCount;
            mixer_.Play(SfxId::SwitchOn, 0.4f);
        }
        if (input.down_pressed) {
            menu_selection_ = (menu_selection_ + 1) % kCount;
            mixer_.Play(SfxId::SwitchOn, 0.4f);
        }
        if (input.left_pressed) {
            adjust_setting(menu_selection_, -1);
        } else if (input.right_pressed || input.confirm_pressed) {
            adjust_setting(menu_selection_, +1);
        } else if (input.mouse_clicked) {
            int y = 24 + menu_selection_ * 10;
            if (input.mouse_y >= y - 1 && input.mouse_y <= y + 8) {
                int dir = (input.mouse_x < kScreenWidth / 2 + 40 && menu_selection_ != 12) ? -1 : +1;
                if (menu_selection_ == 3 || menu_selection_ == 5 || menu_selection_ == 6 ||
                    menu_selection_ == 10 || menu_selection_ == 11 || menu_selection_ == 12) {
                    dir = +1;
                }
                adjust_setting(menu_selection_, dir);
            }
        }
        return;
    }

    if (mode_ == GameMode::GameOver) {
        if (input.restart_pressed || input.confirm_pressed || input.mouse_clicked) {
            RestartLevel();
            mode_ = GameMode::Playing;
        } else if (input.pause_pressed) {
            ReturnToMainMenu();
            mixer_.Play(SfxId::SwitchOn, 0.6f);
        }
        return;
    }

    if (mode_ == GameMode::LevelClear) {
        if (input.confirm_pressed || input.use_pressed || input.mouse_clicked) {
            AdvanceToNextLevel();
        } else if (input.restart_pressed) {
            RestartLevel();
            mode_ = GameMode::Playing;
        } else if (input.pause_pressed) {
            ReturnToMainMenu();
            mixer_.Play(SfxId::SwitchOn, 0.6f);
        }
        return;
    }
}

void GameEngine::Tick(const InputState& input) {
    ++tick_count_;
    if (message_timer_ > 0) {
        if (--message_timer_ == 0) message_.clear();
    }

    // Keep animated lights/sectors running on live Title backdrop, handle menu input
    if (mode_ == GameMode::Title) {
        UpdateSectors();
        HandleMenuInput(input);
        return;
    }
    if (mode_ == GameMode::Exiting) {
        // Hold briefly on the pressed exit switch (SW2*) before starting the screen melt
        UpdateSectors();
        if (--exit_delay_tics_ <= 0) {
            InitScreenMelt();
        }
        return;
    }
    if (mode_ == GameMode::Wiping) {
        // Classic id-Software/DOOM f_wipe.c column melt dissolve
        if (!wipe_capture_pending_) {
            bool done = true;
            for (int x = 0; x < kScreenWidth; ++x) {
                int& y = wipe_y_[x];
                if (y < 0) {
                    ++y;
                    done = false;
                } else if (y < kScreenHeight) {
                    int dy = (y < 16) ? (y + 1) : 8;
                    y = std::min(kScreenHeight, y + dy);
                    done = false;
                }
            }
            if (done) {
                mode_ = GameMode::LevelClear;
                wipe_src_.clear();
            }
        }
        return;
    }
    if (mode_ != GameMode::Playing) {
        HandleMenuInput(input);
        return;
    }

    // Playing mode
    if (input.pause_pressed) {
        mode_ = GameMode::Paused;
        menu_selection_ = 0;
        return;
    }
    if (input.automap_pressed) {
        automap_open_ = !automap_open_;
    }
    if (input.save_pressed) {
        SaveGame("quick");
    }
    if (input.load_pressed) {
        LoadGame("quick");
    }
    if (!input.typed_chars.empty()) {
        ProcessCheats(input.typed_chars);
    }

    UpdateSectors();
    UpdatePlayer(input);
    UpdateEntities();
    UpdateIconOfSin();
}

void GameEngine::ProcessCheats(const std::string& typed) {
    cheat_buffer_ += typed;
    if (cheat_buffer_.size() > 16) {
        cheat_buffer_.erase(0, cheat_buffer_.size() - 16);
    }
    auto ends_with = [&](const std::string& code) {
        return cheat_buffer_.size() >= code.size() &&
               cheat_buffer_.compare(cheat_buffer_.size() - code.size(), code.size(), code) == 0;
    };

    const SkillParams sk = GetSkillParams(config_.skill);

    // Classic map/automap cheat is allowed even in Nightmare!
    if (ends_with("IDDT")) {
        automap_reveal_all_ = !automap_reveal_all_;
        ShowMessage(automap_reveal_all_ ? "AUTOMAP REVEALED" : "AUTOMAP NORMAL", 90);
        mixer_.Play(SfxId::SwitchOn, 0.7f);
        cheat_buffer_.clear();
        return;
    }

    const bool is_gameplay_cheat = ends_with("IDDQD") || ends_with("IDKFA") ||
                                   ends_with("IDFA") || ends_with("IDCLIP") ||
                                   ends_with("IDSPISPOPD");
    if (!is_gameplay_cheat) return;

    if (sk.cheats_restricted) {
        ShowMessage("CHEATS DISABLED IN NIGHTMARE!", 105);
        mixer_.Play(SfxId::PlayerHurt, 0.5f);
        cheat_buffer_.clear();
        return;
    }

    if (ends_with("IDDQD")) {
        player_.god_mode = !player_.god_mode;
        if (player_.god_mode) player_.health = 100;
        ShowMessage(player_.god_mode ? "DEGREELESSNESS MODE ON" : "DEGREELESSNESS MODE OFF", 105);
        mixer_.Play(SfxId::PowerUp, 0.75f);
    } else if (ends_with("IDKFA") || ends_with("IDFA")) {
        bool with_keys = ends_with("IDKFA");
        for (int i = 0; i < static_cast<int>(player_.has_weapon.size()); ++i) player_.has_weapon[i] = true;
        player_.bullets = player_.max_bullets;
        player_.shells = player_.max_shells;
        player_.rockets = player_.max_rockets;
        player_.cells = player_.max_cells;
        player_.armor = 200;
        if (with_keys) {
            player_.has_blue_key = true;
            player_.has_yellow_key = true;
            player_.has_red_key = true;
            ShowMessage("VERY HAPPY AMMO ADDED", 105);
        } else {
            ShowMessage("AMMO (NO KEYS) ADDED", 105);
        }
        mixer_.Play(SfxId::PowerUp, 0.75f);
    } else if (ends_with("IDCLIP") || ends_with("IDSPISPOPD")) {
        player_.noclip = !player_.noclip;
        ShowMessage(player_.noclip ? "NO CLIPPING MODE ON" : "NO CLIPPING MODE OFF", 105);
        mixer_.Play(SfxId::SwitchOn, 0.7f);
    }
    cheat_buffer_.clear();
}

void GameEngine::MoveWithCollision(double& x, double& y, double z, double radius,
                                   double dx, double dy, bool is_player) {
    if (is_player && player_.noclip) {
        x += dx;
        y += dy;
        return;
    }
    // Sub-step movement to prevent tunneling through thin doors/walls
    int steps = std::max(1, static_cast<int>(std::ceil(std::hypot(dx, dy) / 6.0)));
    double sx = dx / steps;
    double sy = dy / steps;

    for (int s = 0; s < steps; ++s) {
        double nx = x + sx;
        double ny = y + sy;

        for (const auto& ld : map_.linedefs) {
            if (ld.v1 < 0 || ld.v2 < 0 ||
                static_cast<size_t>(ld.v1) >= map_.vertices.size() ||
                static_cast<size_t>(ld.v2) >= map_.vertices.size()) {
                continue;
            }
            bool blocking = (ld.back_side < 0) || (ld.flags & kLineBlocking);
            if (!blocking && ld.front_side >= 0 && ld.back_side >= 0) {
                int fs = map_.sidedefs[ld.front_side].sector;
                int bs = map_.sidedefs[ld.back_side].sector;
                if (fs >= 0 && bs >= 0 &&
                    static_cast<size_t>(fs) < map_.sectors.size() &&
                    static_cast<size_t>(bs) < map_.sectors.size()) {
                    const Sector& s0 = map_.sectors[fs];
                    const Sector& s1 = map_.sectors[bs];
                    double low_ceil = std::min(s0.ceil_height, s1.ceil_height);
                    double high_floor = std::max(s0.floor_height, s1.floor_height);
                    double clearance = low_ceil - high_floor;
                    double step_h = is_player ? kMaxStepHeight : 20.0;
                    if (clearance < (is_player ? kPlayerHeight - 4.0 : 44.0) ||
                        (high_floor - z) > step_h) {
                        blocking = true;
                    }
                }
            }
            if (!blocking) continue;

            Vec2 a{map_.vertices[ld.v1].x, map_.vertices[ld.v1].y};
            Vec2 b{map_.vertices[ld.v2].x, map_.vertices[ld.v2].y};
            Vec2 closest = ClosestPointOnSegment({nx, ny}, a, b);
            Vec2 diff{nx - closest.x, ny - closest.y};
            double dist = diff.Length();
            if (dist < radius) {
                if (dist > 1e-6) {
                    Vec2 push = diff * ((radius - dist) / dist);
                    nx += push.x;
                    ny += push.y;
                } else {
                    // Fallback: push along line normal
                    Vec2 dir = (b - a).Normalized();
                    nx += -dir.y * (radius * 0.5);
                    ny += dir.x * (radius * 0.5);
                }
            }
        }

        // Solid entity separation (barrels / enemies)
        if (is_player) {
            for (const auto& e : entities_) {
                if (!e.alive || !e.solid) continue;
                Vec2 diff{nx - e.x, ny - e.y};
                double min_d = radius + e.radius * 0.75;
                double d = diff.Length();
                if (d < min_d && d > 1e-6) {
                    Vec2 push = diff * ((min_d - d) / d);
                    nx += push.x;
                    ny += push.y;
                }
            }
        }

        x = nx;
        y = ny;
    }
}

void GameEngine::UpdatePlayer(const InputState& input) {
    // Decay visual & powerup timers
    if (player_.weapon_cooldown > 0) --player_.weapon_cooldown;
    if (player_.muzzle_flash > 0) --player_.muzzle_flash;
    if (player_.damage_cooldown > 0) --player_.damage_cooldown;
    if (player_.invuln_tics > 0) --player_.invuln_tics;
    if (player_.invis_tics > 0) --player_.invis_tics;
    if (player_.radsuit_tics > 0) --player_.radsuit_tics;
    if (player_.lightamp_tics > 0) --player_.lightamp_tics;
    if (player_.face_pain_tics > 0) --player_.face_pain_tics;
    if (player_.face_ouch_tics > 0) --player_.face_ouch_tics;
    if (player_.face_evil_tics > 0) --player_.face_evil_tics;
    if (input.fire) {
        ++player_.face_attack_tics;
    } else {
        player_.face_attack_tics = 0;
    }
    player_.damage_flash = std::max(0.0f, player_.damage_flash - 0.04f);
    player_.pickup_flash = std::max(0.0f, player_.pickup_flash - 0.05f);

    // Weapon switching (1 toggles Fist/Chainsaw, 3 toggles Shotgun/Super Shotgun, 2-7 select arsenal)
    if (input.weapon_select == 0) {
        if (player_.weapon == WeaponType::Fist && player_.has_weapon[static_cast<int>(WeaponType::Chainsaw)]) {
            RequestWeaponSwitch(WeaponType::Chainsaw);
        } else {
            RequestWeaponSwitch(WeaponType::Fist);
        }
    } else if (input.weapon_select == 2) {
        bool has_sg = player_.has_weapon[static_cast<int>(WeaponType::Shotgun)];
        bool has_ssg = player_.has_weapon[static_cast<int>(WeaponType::SuperShotgun)];
        if (player_.weapon == WeaponType::SuperShotgun && has_sg) {
            RequestWeaponSwitch(WeaponType::Shotgun);
        } else if (has_ssg && (player_.weapon == WeaponType::Shotgun || !has_sg)) {
            RequestWeaponSwitch(WeaponType::SuperShotgun);
        } else if (has_sg) {
            RequestWeaponSwitch(WeaponType::Shotgun);
        }
    } else if (input.weapon_select >= 1 && input.weapon_select <= 6 &&
               player_.has_weapon[input.weapon_select]) {
        RequestWeaponSwitch(static_cast<WeaponType>(input.weapon_select));
    }

    // Advance weapon lower/raise animation (DOOM psprite LOWERSPEED/RAISESPEED)
    if (player_.weapon_anim == PlayerState::WeaponAnim::Lowering) {
        player_.weapon_offset_y += 14.0;
        if (player_.weapon_offset_y >= 92.0) {
            player_.weapon_offset_y = 92.0;
            if (player_.has_pending_weapon) {
                player_.weapon = player_.pending_weapon;
                player_.has_pending_weapon = false;
            }
            player_.weapon_anim = PlayerState::WeaponAnim::Raising;
        }
    } else if (player_.weapon_anim == PlayerState::WeaponAnim::Raising) {
        player_.weapon_offset_y -= 14.0;
        if (player_.weapon_offset_y <= 0.0) {
            player_.weapon_offset_y = 0.0;
            player_.weapon_anim = PlayerState::WeaponAnim::Ready;
        }
    }

    // Turning (keyboard + mouse scaled by sensitivity setting)
    constexpr double kTurnSpeed = 0.068;
    if (input.turn_left) player_.yaw += kTurnSpeed;
    if (input.turn_right) player_.yaw -= kTurnSpeed;
    player_.yaw -= input.mouse_dx * 0.0045 * static_cast<double>(config_.mouse_sensitivity);
    player_.yaw = NormalizeAngle(player_.yaw);

    // Authentic id-Software/DOOM P_MovePlayer / P_XYMovement / P_ZMovement physics:
    // - Running carries momentum across ditches & gaps with zero air friction.
    // - Ground friction = 0xe800/65536 (0.90625) per tic.
    // - Forward (50) and side (40) thrust add independently (classic strafe-running
    //   reaches ~21.3 u/tic vs ~16.7 u/tic straight run, needed for wide DOOM2 gaps).
    constexpr double kFriction = 0.90625;
    constexpr double kMaxMove = 30.0;
    constexpr double kForwardScale = 2048.0 / 65536.0; // exact DOOM P_Thrust factor

    double move_fwd = (input.forward ? 1.0 : 0.0) - (input.backward ? 1.0 : 0.0);
    double move_side = (input.strafe_right ? 1.0 : 0.0) - (input.strafe_left ? 1.0 : 0.0);
    bool running = config_.always_run ? !input.run : input.run;
    double fwd_move = running ? 50.0 : 25.0;
    double side_move = running ? 40.0 : 24.0;

    // Authentic DOOM bounding-radius floor support (tmfloorz): player doesn't drop off
    // a ledge until their full radius clears it, and catches a far ledge/window sill
    // as soon as their front edge reaches it within kMaxStepHeight.
    auto compute_support_floor = [&](double px, double py, double pz, int& out_sec, double& out_ceil) {
        out_sec = map_.PointInSector(px, py);
        double floor_h = (out_sec >= 0 && static_cast<size_t>(out_sec) < map_.sectors.size())
                             ? map_.sectors[out_sec].floor_height
                             : pz;
        out_ceil = (out_sec >= 0 && static_cast<size_t>(out_sec) < map_.sectors.size())
                       ? map_.sectors[out_sec].ceil_height
                       : (floor_h + kPlayerHeight + 64.0);
        if (!player_.noclip) {
            Vec2 pt{px, py};
            for (const auto& ld : map_.linedefs) {
                if (ld.back_side < 0 || ld.front_side < 0 || ld.v1 < 0 || ld.v2 < 0) continue;
                Vec2 a{map_.vertices[ld.v1].x, map_.vertices[ld.v1].y};
                Vec2 b{map_.vertices[ld.v2].x, map_.vertices[ld.v2].y};
                if (DistancePointToSegment(pt, a, b) >= kPlayerRadius - 0.5) continue;
                int fs = map_.sidedefs[ld.front_side].sector;
                int bs = map_.sidedefs[ld.back_side].sector;
                for (int si : {fs, bs}) {
                    if (si < 0 || static_cast<size_t>(si) >= map_.sectors.size()) continue;
                    double sf = map_.sectors[si].floor_height;
                    if (sf > floor_h && sf <= pz + kMaxStepHeight) {
                        floor_h = sf;
                    }
                }
            }
        }
        return floor_h;
    };

    int cur_sec_idx = -1;
    double cur_ceil = 0.0;
    double cur_floor = compute_support_floor(player_.x, player_.y, player_.z, cur_sec_idx, cur_ceil);
    bool on_ground = (player_.z <= cur_floor + 0.25) && (player_.vz <= 0.0);

    Vec2 fwd{std::cos(player_.yaw), std::sin(player_.yaw)};
    Vec2 right{std::sin(player_.yaw), -std::cos(player_.yaw)};

    // Apply player thrust only on the ground (classic DOOM: no air control/stopping)
    if (on_ground) {
        if (move_fwd != 0.0) {
            player_.vx += fwd.x * (move_fwd * fwd_move * kForwardScale);
            player_.vy += fwd.y * (move_fwd * fwd_move * kForwardScale);
        }
        if (move_side != 0.0) {
            player_.vx += right.x * (move_side * side_move * kForwardScale);
            player_.vy += right.y * (move_side * side_move * kForwardScale);
        }
    }

    player_.vx = Clamp(player_.vx, -kMaxMove, kMaxMove);
    player_.vy = Clamp(player_.vy, -kMaxMove, kMaxMove);

    double prev_x = player_.x;
    double prev_y = player_.y;
    double wish_vx = player_.vx;
    double wish_vy = player_.vy;
    MoveWithCollision(player_.x, player_.y, player_.z, kPlayerRadius, wish_vx, wish_vy, true);
    CheckWalkTriggers(prev_x, prev_y, player_.x, player_.y);

    double actual_dx = player_.x - prev_x;
    double actual_dy = player_.y - prev_y;
    double wish_len = std::hypot(wish_vx, wish_vy);
    double actual_len = std::hypot(actual_dx, actual_dy);

    // If a wall clipped our movement, keep the sliding velocity component without bouncing back
    if (actual_len + 0.15 < wish_len) {
        if (actual_dx * wish_vx < 0.0) {
            player_.vx = 0.0;
        } else {
            player_.vx = actual_dx;
        }
        if (actual_dy * wish_vy < 0.0) {
            player_.vy = 0.0;
        } else {
            player_.vy = actual_dy;
        }
    }

    // Apply classic DOOM ground friction (zero friction while airborne across ditches!)
    if (on_ground) {
        player_.vx *= kFriction;
        player_.vy *= kFriction;
        if (std::abs(player_.vx) < 0.0625 && move_fwd == 0.0 && move_side == 0.0) player_.vx = 0.0;
        if (std::abs(player_.vy) < 0.0625 && move_fwd == 0.0 && move_side == 0.0) player_.vy = 0.0;
    }

    player_.move_speed = actual_len;
    if (on_ground && player_.move_speed > 0.5) {
        player_.bob_phase += 0.22;
        player_.view_bob = std::sin(player_.bob_phase) * 2.8 * std::min(1.0, player_.move_speed / 10.0);
    } else {
        player_.view_bob *= 0.8;
    }

    // Vertical gravity & sector floor/ceiling tracking (classic DOOM P_ZMovement)
    int sec_idx = -1;
    double center_ceil = 0.0;
    cur_floor = compute_support_floor(player_.x, player_.y, player_.z, sec_idx, center_ceil);
    if (sec_idx >= 0 && static_cast<size_t>(sec_idx) < map_.sectors.size()) {
        player_.sector = sec_idx;
        const Sector& s = map_.sectors[sec_idx];
        cur_ceil = center_ceil;

        if (player_.z > cur_floor + 0.25) {
            // Fall under real DOOM gravity so momentum carries across ditches and into windows
            if (player_.vz == 0.0) {
                player_.vz = -kGravity * 2.0;
            } else {
                player_.vz = std::max(-24.0, player_.vz - kGravity);
            }
            player_.z += player_.vz;
            if (player_.z <= cur_floor) {
                player_.z = cur_floor;
                player_.vz = 0.0;
            }
        } else if (player_.z < cur_floor - 0.25) {
            double diff = cur_floor - player_.z;
            if (diff <= kMaxStepHeight) {
                // Step smoothly onto stairs and window sills
                player_.z += std::min(diff, std::max(4.0, diff * 0.5));
                if (std::abs(cur_floor - player_.z) < 0.25) player_.z = cur_floor;
            } else {
                player_.z = cur_floor;
            }
            player_.vz = 0.0;
        } else {
            player_.z = cur_floor;
            player_.vz = 0.0;
        }

        if (cur_ceil >= s.floor_height && player_.z + kPlayerHeight > cur_ceil) {
            player_.z = std::max(s.floor_height, cur_ceil - kPlayerHeight);
            if (player_.vz > 0.0) player_.vz = 0.0;
        }

        if (s.special == SectorSpecial::DamageFloor && player_.damage_cooldown <= 0 &&
            player_.radsuit_tics <= 0 && player_.z <= s.floor_height + 0.5) {
            DamagePlayer(5, "OUCH! TOXIC FLOOR!");
            player_.damage_cooldown = 22;
        }
    }

    if (input.use_pressed) {
        HandleUseAction();
    }
    if (input.fire && player_.weapon_cooldown <= 0 &&
        player_.weapon_anim == PlayerState::WeaponAnim::Ready) {
        FireWeapon();
    }
}

void GameEngine::HandleUseAction() {
    // Check usable doors, lifts, floors, and switches in front of player (reach ~72 map units)
    Vec2 p{player_.x, player_.y};
    Vec2 fwd{std::cos(player_.yaw), std::sin(player_.yaw)};
    Vec2 probe = p + fwd * 64.0;

    // Pick the closest valid usable linedef (prefer direct forward ray hit, then nearest in front)
    int best_idx = -1;
    double best_score = 1e9;
    bool best_was_ray = false;

    // Compute closest opaque wall along the forward ray so we don't press buttons through solid walls
    double solid_wall_dist = 72.0;
    for (const auto& ld : map_.linedefs) {
        if (ld.v1 < 0 || ld.v2 < 0) continue;
        if (ld.special != LineSpecial::None && !ld.walk_trigger && !ld.gun_trigger) continue;
        if (ld.back_side >= 0) continue;
        Vec2 a{map_.vertices[ld.v1].x, map_.vertices[ld.v1].y};
        Vec2 b{map_.vertices[ld.v2].x, map_.vertices[ld.v2].y};
        double t = 0.0;
        if (RaySegmentIntersectT(p, fwd, a, b, t) && t < solid_wall_dist) {
            solid_wall_dist = t;
        }
    }

    for (size_t i = 0; i < map_.linedefs.size(); ++i) {
        const auto& ld = map_.linedefs[i];
        if (ld.special == LineSpecial::None) continue;
        if (ld.walk_trigger || ld.gun_trigger || ld.monster_only) continue;
        if (ld.one_shot && ld.triggered) continue;
        if (ld.v1 < 0 || ld.v2 < 0) continue;

        Vec2 a{map_.vertices[ld.v1].x, map_.vertices[ld.v1].y};
        Vec2 b{map_.vertices[ld.v2].x, map_.vertices[ld.v2].y};

        double t = 0.0;
        if (RaySegmentIntersectT(p, fwd, a, b, t) && t <= 72.0 && t <= solid_wall_dist + 4.0) {
            if (!best_was_ray || t < best_score) {
                best_was_ray = true;
                best_score = t;
                best_idx = static_cast<int>(i);
            }
            continue;
        }

        if (!best_was_ray) {
            Vec2 cp = ClosestPointOnSegment(p, a, b);
            Vec2 to_cp = cp - p;
            double dist_p = to_cp.Length();
            double dist_probe = DistancePointToSegment(probe, a, b);
            double dist = std::min(dist_p, dist_probe);
            if (dist <= 64.0 && to_cp.Dot(fwd) >= -8.0 && dist < best_score) {
                best_score = dist;
                best_idx = static_cast<int>(i);
            }
        }
    }

    bool activated = false;
    if (best_idx >= 0) {
        Linedef& ld = map_.linedefs[best_idx];
        int req_key = LinedefRequiredKey(ld);
        if (req_key == 1 && !player_.has_blue_key) {
            ShowMessage("YOU NEED A BLUE KEY!");
            return;
        }
        if (req_key == 2 && !player_.has_yellow_key) {
            ShowMessage("YOU NEED A YELLOW KEY!");
            return;
        }
        if (req_key == 3 && !player_.has_red_key) {
            ShowMessage("YOU NEED A RED KEY!");
            return;
        }

        activated = ActivateLineSpecial(ld);
        if (activated && ld.special != LineSpecial::ExitLevel) {
            bool swapped = SwapSwitchTex(map_, ld, '1', '2');
            if (swapped) {
                mixer_.Play(SfxId::SwitchOn, 0.7f);
                if (!ld.one_shot) {
                    ld.switch_reset_tics = 35;
                }
            } else if (!ld.manual_door) {
                mixer_.Play(SfxId::SwitchOn, 0.65f);
            }
        }
    }

    // Fallback: also open an unlocked door sector directly ahead even if linedef special wasn't on front side
    if (!activated) {
        int probe_sec = map_.PointInSector(probe.x, probe.y);
        if (probe_sec >= 0 && map_.sectors[probe_sec].is_door) {
            bool locked = false;
            for (const auto& ld : map_.linedefs) {
                if (LinedefRequiredKey(ld) == 0) continue;
                bool touches = false;
                if (ld.back_side >= 0 && map_.sidedefs[ld.back_side].sector == probe_sec) touches = true;
                if (ld.front_side >= 0 && map_.sidedefs[ld.front_side].sector == probe_sec) touches = true;
                if (touches) { locked = true; break; }
            }
            if (!locked) {
                Sector& s = map_.sectors[probe_sec];
                s.door_open = true;
                s.door_stay_open = false;
                s.door_target = s.base_ceil;
                s.door_speed = 4.0;
                s.door_timer = 150;
                mixer_.Play(SfxId::DoorOpen, 0.8f);
            }
        }
    }
}

bool GameEngine::ActivateLineSpecial(Linedef& ld) {
    if (ld.one_shot && ld.triggered) return false;

    auto collect_neighbors = [&](size_t sec_idx) {
        std::vector<int> nbrs;
        for (const auto& l : map_.linedefs) {
            if (l.front_side < 0 || l.back_side < 0) continue;
            int fs = map_.sidedefs[l.front_side].sector;
            int bs = map_.sidedefs[l.back_side].sector;
            if (fs == static_cast<int>(sec_idx) && bs >= 0 &&
                static_cast<size_t>(bs) < map_.sectors.size() && bs != static_cast<int>(sec_idx)) {
                nbrs.push_back(bs);
            } else if (bs == static_cast<int>(sec_idx) && fs >= 0 &&
                       static_cast<size_t>(fs) < map_.sectors.size() && fs != static_cast<int>(sec_idx)) {
                nbrs.push_back(fs);
            }
        }
        return nbrs;
    };

    bool activated = false;

    if (ld.special == LineSpecial::ExitLevel) {
        ld.triggered = true;
        SwapSwitchTex(map_, ld, '1', '2');
        StartExitSequence(!ld.walk_trigger);
        return true;
    }

    if (ld.special == LineSpecial::Teleport) {
        if (ld.monster_only) return false;
        // Find Teleport Destination (Thing 14) inside matching tag sector
        for (const auto& t : map_.things) {
            if (t.type != 14) continue;
            int sec = map_.PointInSector(t.x, t.y);
            if (sec >= 0 && static_cast<size_t>(sec) < map_.sectors.size() &&
                map_.sectors[sec].tag == ld.tag) {
                // Spawn animated teleport fog at source & destination
                double src_x = player_.x, src_y = player_.y, src_z = player_.z;
                SpawnEffect(src_x, src_y, src_z, "TFOG", "ABCDEF", 4, "PLASMA", 1.0, false);

                player_.x = t.x;
                player_.y = t.y;
                player_.yaw = t.angle;
                player_.z = map_.sectors[sec].floor_height;
                player_.vx = player_.vy = player_.vz = 0.0;
                player_.sector = sec;
                player_.pickup_flash = 0.5f;

                SpawnEffect(t.x, t.y, player_.z, "TFOG", "ABCDEF", 4, "PLASMA", 1.0, false);

                mixer_.Play(SfxId::Teleport, 0.85f);
                ld.triggered = true;
                return true;
            }
        }
        return false;
    }

    if (ld.special == LineSpecial::LiftLower && ld.tag > 0) {
        for (size_t si = 0; si < map_.sectors.size(); ++si) {
            Sector& s = map_.sectors[si];
            if (s.tag != ld.tag) continue;
            if (!s.is_lift) {
                s.is_lift = true;
                s.lift_high = s.floor_height;
            }
            if (!s.lift_down && s.floor_height >= s.lift_high - 0.5) {
                s.lift_high = s.floor_height;
            }
            auto nbrs = collect_neighbors(si);
            double low = s.lift_high;
            for (int n : nbrs) {
                low = std::min(low, map_.sectors[n].floor_height);
            }
            s.lift_low = std::min(low, s.lift_high);
            s.lift_perpetual = false;
            s.lift_down = true;
            s.lift_timer = 105; // 3s wait at bottom
            s.lift_speed = ld.fast ? 8.0 : 4.0;
            activated = true;
        }
        if (activated) {
            mixer_.Play(SfxId::LiftStart, 0.8f);
            ld.triggered = true;
        }
        return activated;
    }

    if (ld.special == LineSpecial::LiftPerpetual && ld.tag > 0) {
        for (size_t si = 0; si < map_.sectors.size(); ++si) {
            Sector& s = map_.sectors[si];
            if (s.tag != ld.tag) continue;
            auto nbrs = collect_neighbors(si);
            double low = s.floor_height;
            double high = s.floor_height;
            for (int n : nbrs) {
                low = std::min(low, map_.sectors[n].floor_height);
                high = std::max(high, map_.sectors[n].floor_height);
            }
            s.is_lift = true;
            s.lift_low = low;
            s.lift_high = high;
            s.lift_perpetual = true;
            s.lift_down = true;
            s.lift_timer = 105;
            s.lift_speed = ld.fast ? 8.0 : 4.0;
            activated = true;
        }
        if (activated) {
            mixer_.Play(SfxId::LiftStart, 0.8f);
            ld.triggered = true;
        }
        return activated;
    }

    if (ld.special == LineSpecial::LiftStop && ld.tag > 0) {
        for (auto& s : map_.sectors) {
            if (s.tag == ld.tag && s.is_lift) {
                s.lift_perpetual = false;
                activated = true;
            }
        }
        if (activated) ld.triggered = true;
        return activated;
    }

    if (ld.special == LineSpecial::FloorLower && ld.tag > 0) {
        for (size_t si = 0; si < map_.sectors.size(); ++si) {
            if (map_.sectors[si].tag != ld.tag) continue;
            Sector& s = map_.sectors[si];
            auto nbrs = collect_neighbors(si);
            double target = s.floor_height;
            if (ld.target_mode == 0) {
                // Lowest adjacent floor
                for (int n : nbrs) target = std::min(target, map_.sectors[n].floor_height);
            } else {
                // Highest adjacent floor (+8 for turbo mode 2)
                double high = -32000.0;
                for (int n : nbrs) high = std::max(high, map_.sectors[n].floor_height);
                if (high > -31999.0) {
                    target = high + (ld.target_mode == 2 ? 8.0 : 0.0);
                }
            }
            if (target < s.floor_height) {
                s.floor_target = target;
                s.floor_moving = true;
                s.floor_speed = ld.fast ? 4.0 : 2.0;
                activated = true;
            }
        }
        if (activated) ld.triggered = true;
        return activated;
    }

    if (ld.special == LineSpecial::FloorRaise && ld.tag > 0) {
        for (size_t si = 0; si < map_.sectors.size(); ++si) {
            if (map_.sectors[si].tag != ld.tag) continue;
            Sector& s = map_.sectors[si];
            auto nbrs = collect_neighbors(si);
            double target = s.floor_height;
            switch (ld.target_mode) {
                case 0: {
                    // Next higher adjacent floor
                    double next_h = 32000.0;
                    for (int n : nbrs) {
                        double nf = map_.sectors[n].floor_height;
                        if (nf > s.floor_height + 0.01 && nf < next_h) next_h = nf;
                    }
                    if (next_h < 31999.0) target = std::min(next_h, s.ceil_height);
                    break;
                }
                case 1:
                case 2: {
                    // Lowest adjacent ceiling (-8 for mode 2)
                    double min_c = s.ceil_height;
                    for (int n : nbrs) min_c = std::min(min_c, map_.sectors[n].ceil_height);
                    target = min_c - (ld.target_mode == 2 ? 8.0 : 0.0);
                    break;
                }
                case 3: target = std::min(s.floor_height + 24.0, s.ceil_height); break;
                case 4: target = std::min(s.floor_height + 32.0, s.ceil_height); break;
                case 5: target = std::min(s.floor_height + 512.0, s.ceil_height); break;
                case 6: {
                    // Shortest lower texture height on this sector's two-sided lines
                    double shortest = 32000.0;
                    for (const auto& l : map_.linedefs) {
                        if (l.front_side < 0 || l.back_side < 0) continue;
                        int fs = map_.sidedefs[l.front_side].sector;
                        int bs = map_.sidedefs[l.back_side].sector;
                        if (fs != static_cast<int>(si) && bs != static_cast<int>(si)) continue;
                        for (int sd_idx : {l.front_side, l.back_side}) {
                            const std::string& lt = map_.sidedefs[sd_idx].lower_tex;
                            if (lt.empty() || lt == "-") continue;
                            if (const Image* img = assets_.FindTexture(lt)) {
                                if (img->height > 0 && img->height < shortest) {
                                    shortest = static_cast<double>(img->height);
                                }
                            }
                        }
                    }
                    if (shortest < 31999.0) {
                        target = std::min(s.floor_height + shortest, s.ceil_height);
                    }
                    break;
                }
                default: break;
            }
            if (target > s.floor_height) {
                s.floor_target = target;
                s.floor_moving = true;
                s.floor_speed = ld.fast ? 4.0 : 2.0;
                activated = true;
            }
        }
        if (activated) ld.triggered = true;
        return activated;
    }

    if (ld.special == LineSpecial::StairsBuild && ld.tag > 0) {
        double step_h = static_cast<double>(ld.target_mode > 0 ? ld.target_mode : 8);
        double speed = ld.fast ? 4.0 : 1.0;
        std::vector<uint8_t> visited(map_.sectors.size(), 0);
        for (size_t si = 0; si < map_.sectors.size(); ++si) {
            if (map_.sectors[si].tag != ld.tag || visited[si]) continue;
            const std::string flat = map_.sectors[si].floor_tex;
            double height = map_.sectors[si].floor_height;
            int cur = static_cast<int>(si);
            while (cur >= 0) {
                visited[cur] = 1;
                height += step_h;
                Sector& s = map_.sectors[cur];
                s.floor_target = std::min(height, s.ceil_height);
                s.floor_moving = true;
                s.floor_speed = speed;
                activated = true;

                int next = -1;
                for (const auto& l : map_.linedefs) {
                    if (l.front_side < 0 || l.back_side < 0) continue;
                    int fs = map_.sidedefs[l.front_side].sector;
                    int bs = map_.sidedefs[l.back_side].sector;
                    if (fs == cur && bs >= 0 && static_cast<size_t>(bs) < map_.sectors.size() &&
                        !visited[bs] && map_.sectors[bs].floor_tex == flat) {
                        next = bs;
                        break;
                    }
                }
                cur = next;
            }
        }
        if (activated) ld.triggered = true;
        return activated;
    }

    if (ld.special == LineSpecial::CrusherStart && ld.tag > 0) {
        for (auto& s : map_.sectors) {
            if (s.tag != ld.tag) continue;
            if (!s.crusher_active) {
                s.crusher_active = true;
                s.crusher_down = true;
                s.crusher_speed = (ld.target_mode == 2) ? 2.0 : 1.0;
                s.crusher_low = s.floor_height + 8.0;
                s.crusher_high = s.ceil_height;
                activated = true;
            }
        }
        if (activated) ld.triggered = true;
        return activated;
    }

    if (ld.special == LineSpecial::CrusherStop && ld.tag > 0) {
        for (auto& s : map_.sectors) {
            if (s.tag == ld.tag && s.crusher_active) {
                s.crusher_active = false;
                activated = true;
            }
        }
        if (activated) ld.triggered = true;
        return activated;
    }

    if (ld.special == LineSpecial::LightOn && ld.tag > 0) {
        for (auto& s : map_.sectors) {
            if (s.tag == ld.tag) {
                s.light_level = 255;
                s.base_light = 255;
                activated = true;
            }
        }
        if (activated) ld.triggered = true;
        return activated;
    }

    if (ld.special == LineSpecial::LightOff && ld.tag > 0) {
        for (auto& s : map_.sectors) {
            if (s.tag == ld.tag) {
                s.light_level = 35;
                s.base_light = 35;
                activated = true;
            }
        }
        if (activated) ld.triggered = true;
        return activated;
    }

    if (ld.special == LineSpecial::LightDarkest && ld.tag > 0) {
        for (size_t si = 0; si < map_.sectors.size(); ++si) {
            if (map_.sectors[si].tag != ld.tag) continue;
            Sector& s = map_.sectors[si];
            int darkest = s.light_level;
            for (int n : collect_neighbors(si)) {
                darkest = std::min(darkest, map_.sectors[n].light_level);
            }
            s.light_level = darkest;
            s.base_light = darkest;
            activated = true;
        }
        if (activated) ld.triggered = true;
        return activated;
    }

    if (ld.special == LineSpecial::CeilingMove && ld.tag > 0) {
        for (size_t si = 0; si < map_.sectors.size(); ++si) {
            if (map_.sectors[si].tag != ld.tag) continue;
            Sector& s = map_.sectors[si];
            double target = s.ceil_height;
            if (ld.target_mode == 0) {
                // Raise to highest adjacent ceiling
                for (int n : collect_neighbors(si)) {
                    target = std::max(target, map_.sectors[n].ceil_height);
                }
            } else {
                // Lower to floor + 8
                target = s.floor_height + 8.0;
            }
            if (std::abs(target - s.ceil_height) > 0.5) {
                s.ceil_target = target;
                s.ceil_moving = true;
                s.ceil_speed = 1.0;
                activated = true;
            }
        }
        if (activated) ld.triggered = true;
        return activated;
    }

    if (ld.special == LineSpecial::Donut && ld.tag > 0) {
        for (size_t si = 0; si < map_.sectors.size(); ++si) {
            if (map_.sectors[si].tag != ld.tag) continue;
            Sector& pillar = map_.sectors[si];
            auto pillar_nbrs = collect_neighbors(si);
            if (pillar_nbrs.empty()) continue;
            int ring_idx = pillar_nbrs[0];
            Sector& ring = map_.sectors[ring_idx];
            double target = ring.floor_height;
            std::string new_flat = ring.floor_tex;
            for (int n : collect_neighbors(static_cast<size_t>(ring_idx))) {
                if (n != static_cast<int>(si)) {
                    target = map_.sectors[n].floor_height;
                    new_flat = map_.sectors[n].floor_tex;
                    break;
                }
            }
            pillar.floor_target = target;
            pillar.floor_moving = true;
            pillar.floor_speed = 1.0;
            ring.floor_target = target;
            ring.floor_moving = true;
            ring.floor_speed = 1.0;
            ring.floor_tex = new_flat;
            activated = true;
        }
        if (activated) ld.triggered = true;
        return activated;
    }

    if (ld.special == LineSpecial::DoorClose && ld.tag > 0) {
        for (auto& s : map_.sectors) {
            if (s.tag != ld.tag) continue;
            s.is_door = true;
            s.door_open = false;
            s.door_stay_open = false;
            s.door_target = s.floor_height;
            s.door_speed = ld.fast ? 8.0 : 4.0;
            s.door_timer = 0;
            activated = true;
        }
        if (activated) {
            mixer_.Play(SfxId::DoorClose, 0.75f);
            ld.triggered = true;
        }
        return activated;
    }

    if (IsDoorSpecial(ld.special)) {
        if (ld.manual_door || ld.tag == 0) {
            int target_sec = -1;
            if (ld.back_side >= 0) {
                int bs = map_.sidedefs[ld.back_side].sector;
                if (bs >= 0 && map_.sectors[bs].is_door) target_sec = bs;
            }
            if (target_sec < 0 && ld.front_side >= 0) {
                int fs = map_.sidedefs[ld.front_side].sector;
                if (fs >= 0 && map_.sectors[fs].is_door) target_sec = fs;
            }
            if (target_sec >= 0) {
                Sector& s = map_.sectors[target_sec];
                s.door_speed = ld.fast ? 8.0 : 4.0;
                if (s.door_open && !ld.stay_open && ld.manual_door && !ld.one_shot) {
                    s.door_open = false;
                    s.door_stay_open = false;
                    s.door_target = s.floor_height;
                    mixer_.Play(SfxId::DoorClose, 0.75f);
                } else {
                    s.door_open = true;
                    s.door_stay_open = ld.stay_open;
                    s.door_target = s.base_ceil;
                    s.door_timer = 150; // ~4.3s before closing (unless stay_open)
                    mixer_.Play(SfxId::DoorOpen, 0.8f);
                }
                ld.triggered = true;
                return true;
            }
        } else {
            for (size_t si = 0; si < map_.sectors.size(); ++si) {
                Sector& s = map_.sectors[si];
                if (s.tag != ld.tag) continue;
                if (!s.is_door) {
                    s.is_door = true;
                    double min_c = 1e9;
                    for (int n : collect_neighbors(si)) {
                        min_c = std::min(min_c, map_.sectors[n].ceil_height);
                    }
                    s.base_ceil = (min_c < 1e8 && min_c > s.floor_height + 8.0)
                                      ? (min_c - 4.0)
                                      : (s.floor_height + 104.0);
                }
                s.door_open = true;
                s.door_stay_open = ld.stay_open;
                s.door_target = s.base_ceil;
                s.door_speed = ld.fast ? 8.0 : 4.0;
                s.door_timer = 150;
                activated = true;
            }
            if (activated) {
                mixer_.Play(SfxId::DoorOpen, 0.8f);
                ld.triggered = true;
            }
        }
    }
    return activated;
}

void GameEngine::CheckWalkTriggers(double prev_x, double prev_y, double cur_x, double cur_y) {
    if (std::hypot(cur_x - prev_x, cur_y - prev_y) < 0.01) return;
    Vec2 a{prev_x, prev_y};
    Vec2 b{cur_x, cur_y};
    for (auto& ld : map_.linedefs) {
        if (!ld.walk_trigger || ld.monster_only || ld.special == LineSpecial::None) continue;
        if (ld.one_shot && ld.triggered) continue;
        if (ld.v1 < 0 || ld.v2 < 0) continue;
        Vec2 l1{map_.vertices[ld.v1].x, map_.vertices[ld.v1].y};
        Vec2 l2{map_.vertices[ld.v2].x, map_.vertices[ld.v2].y};
        if (SegmentsIntersect(a, b, l1, l2)) {
            ActivateLineSpecial(ld);
            if (mode_ != GameMode::Playing) return;
        }
    }
}

void GameEngine::FireWeapon() {
    static uint32_t rng = 0xCAFEBABEu;
    auto switch_to_best_ammo = [&]() {
        if (player_.has_weapon[static_cast<int>(WeaponType::Plasma)] && player_.cells > 0)
            RequestWeaponSwitch(WeaponType::Plasma);
        else if (player_.has_weapon[static_cast<int>(WeaponType::SuperShotgun)] && player_.shells >= 2)
            RequestWeaponSwitch(WeaponType::SuperShotgun);
        else if (player_.has_weapon[static_cast<int>(WeaponType::Chaingun)] && player_.bullets > 0)
            RequestWeaponSwitch(WeaponType::Chaingun);
        else if (player_.has_weapon[static_cast<int>(WeaponType::Shotgun)] && player_.shells > 0)
            RequestWeaponSwitch(WeaponType::Shotgun);
        else if (player_.has_weapon[static_cast<int>(WeaponType::Pistol)] && player_.bullets > 0)
            RequestWeaponSwitch(WeaponType::Pistol);
        else if (player_.has_weapon[static_cast<int>(WeaponType::Chainsaw)])
            RequestWeaponSwitch(WeaponType::Chainsaw);
        else
            RequestWeaponSwitch(WeaponType::Fist);
    };
    auto alert_nearby_enemies = [&]() {
        for (auto& e : entities_) {
            if (!e.alive || e.kind != EntityKind::Enemy || e.alerted ||
                e.anim_state == AnimState::Dying || e.anim_state == AnimState::Dead) continue;
            double d = std::hypot(e.x - player_.x, e.y - player_.y);
            if (d <= 240.0 || (d <= 640.0 && HasLineOfSight(player_.x, player_.y, e.x, e.y))) {
                e.alerted = true;
                e.attack_cooldown = std::max(e.attack_cooldown,
                                             GetSkillParams(config_.skill).reaction_tics + static_cast<int>(e.id % 16));
            }
        }
    };

    switch (player_.weapon) {
        case WeaponType::Fist:
            player_.weapon_cooldown = 12;
            mixer_.Play(SfxId::Punch, 0.7f);
            FireHitscan(0.0, player_.has_berserk ? 220 : 22, 68.0);
            break;

        case WeaponType::Chainsaw:
            player_.weapon_cooldown = 4;
            mixer_.PlayIfNotPlaying(SfxId::Chainsaw, 0.65f);
            FireHitscan(0.0, 14, 72.0);
            break;

        case WeaponType::Pistol:
            if (player_.bullets <= 0) { switch_to_best_ammo(); return; }
            --player_.bullets;
            player_.weapon_cooldown = 11;
            player_.muzzle_flash = 3;
            mixer_.Play(SfxId::Pistol, 0.85f);
            alert_nearby_enemies();
            FireHitscan(((GameRng(rng) % 100) / 100.0 - 0.5) * 0.035, 18, 1200.0);
            break;

        case WeaponType::Shotgun:
            if (player_.shells <= 0) { switch_to_best_ammo(); return; }
            --player_.shells;
            player_.weapon_cooldown = 26;
            player_.muzzle_flash = 5;
            mixer_.Play(SfxId::Shotgun, 0.95f);
            alert_nearby_enemies();
            for (int i = 0; i < 7; ++i) {
                double spread = ((GameRng(rng) % 100) / 100.0 - 0.5) * 0.14;
                FireHitscan(spread, 14, 900.0);
            }
            break;

        case WeaponType::SuperShotgun:
            if (player_.shells < 2) { switch_to_best_ammo(); return; }
            player_.shells -= 2;
            player_.weapon_cooldown = 52;
            player_.muzzle_flash = 6;
            mixer_.Play(SfxId::SuperShotgun, 1.0f);
            alert_nearby_enemies();
            for (int i = 0; i < 20; ++i) {
                double spread = ((GameRng(rng) % 100) / 100.0 - 0.5) * 0.24;
                FireHitscan(spread, 12, 850.0);
            }
            break;

        case WeaponType::Chaingun:
            if (player_.bullets <= 0) { switch_to_best_ammo(); return; }
            --player_.bullets;
            player_.weapon_cooldown = 4;
            player_.muzzle_flash = 2;
            mixer_.Play(SfxId::Pistol, 0.75f);
            alert_nearby_enemies();
            FireHitscan(((GameRng(rng) % 100) / 100.0 - 0.5) * 0.06, 14, 1200.0);
            break;

        case WeaponType::RocketLauncher: {
            if (player_.rockets <= 0) { switch_to_best_ammo(); return; }
            --player_.rockets;
            player_.weapon_cooldown = 22;
            player_.muzzle_flash = 5;
            mixer_.Play(SfxId::RocketLaunch, 0.9f);
            alert_nearby_enemies();
            std::string rspr = (!map_.is_procedural && assets_.FindSprite("MISLA1")) ? "MISLA1" : "FIREBALL";
            SpawnProjectile(player_.x + std::cos(player_.yaw) * 22.0,
                            player_.y + std::sin(player_.yaw) * 22.0,
                            player_.z + 28.0, player_.yaw, 20.0, 60, true, rspr, 1.0, 128.0, 90,
                            "MISL", "BCD", true);
            break;
        }

        case WeaponType::Plasma: {
            if (player_.cells <= 0) { switch_to_best_ammo(); return; }
            --player_.cells;
            player_.weapon_cooldown = 6;
            player_.muzzle_flash = 2;
            mixer_.Play(SfxId::Plasma, 0.7f);
            alert_nearby_enemies();
            std::string pspr = (!map_.is_procedural && assets_.FindSprite("PLSSA0")) ? "PLSSA0" : "PLASMA";
            SpawnProjectile(player_.x + std::cos(player_.yaw) * 20.0,
                            player_.y + std::sin(player_.yaw) * 20.0,
                            player_.z + 28.0, player_.yaw, 24.0, 24, true, pspr, 0.9);
            break;
        }

        case WeaponType::BFG: {
            if (player_.cells < 40) { switch_to_best_ammo(); return; }
            player_.cells -= 40;
            player_.weapon_cooldown = 36;
            player_.muzzle_flash = 6;
            mixer_.Play(SfxId::BfgFire, 0.95f);
            alert_nearby_enemies();
            std::string bspr = (!map_.is_procedural && assets_.FindSprite("BFS1A0")) ? "BFS1A0" : "PLASMA";
            SpawnProjectile(player_.x + std::cos(player_.yaw) * 24.0,
                            player_.y + std::sin(player_.yaw) * 24.0,
                            player_.z + 28.0, player_.yaw, 18.0, 250, true, bspr, 1.4, 240.0, 180,
                            "BFE1", "ABCDEF", true);
            entities_.back().is_bfg_ball = true;
            entities_.back().bfg_yaw = player_.yaw;
            break;
        }
        default: break;
    }
}

void GameEngine::FireHitscan(double angle_offset, int damage, double max_dist) {
    double yaw = player_.yaw + angle_offset;
    Vec2 origin{player_.x, player_.y};
    Vec2 dir{std::cos(yaw), std::sin(yaw)};

    // Find nearest solid entity along ray
    double best_dist = max_dist;
    int hit_idx = -1;
    for (int i = 0; i < static_cast<int>(entities_.size()); ++i) {
        const auto& e = entities_[i];
        if (!e.alive || !e.solid) continue;
        Vec2 to_e{e.x - origin.x, e.y - origin.y};
        double proj = to_e.Dot(dir);
        if (proj <= 0.0 || proj >= best_dist) continue;
        double perp = std::abs(to_e.Cross(dir));
        if (perp <= e.radius + 4.0) {
            if (HasLineOfSight(origin.x, origin.y, e.x, e.y)) {
                best_dist = proj;
                hit_idx = i;
            }
        }
    }

    // Check shootable/gun-triggered linedefs (G1/GR, e.g. specials 24, 46, 47)
    int gun_idx = -1;
    double gun_dist = best_dist;
    for (size_t i = 0; i < map_.linedefs.size(); ++i) {
        const auto& ld = map_.linedefs[i];
        if (!ld.gun_trigger || ld.special == LineSpecial::None) continue;
        if (ld.one_shot && ld.triggered) continue;
        if (ld.v1 < 0 || ld.v2 < 0) continue;
        Vec2 a{map_.vertices[ld.v1].x, map_.vertices[ld.v1].y};
        Vec2 b{map_.vertices[ld.v2].x, map_.vertices[ld.v2].y};
        double t = 0.0;
        if (RaySegmentIntersectT(origin, dir, a, b, t) && t < gun_dist) {
            Vec2 hit_pt = origin + dir * std::max(0.0, t - 2.0);
            if (HasLineOfSight(origin.x, origin.y, hit_pt.x, hit_pt.y)) {
                gun_dist = t;
                gun_idx = static_cast<int>(i);
            }
        }
    }
    if (gun_idx >= 0) {
        Linedef& ld = map_.linedefs[gun_idx];
        if (ActivateLineSpecial(ld)) {
            if (SwapSwitchTex(map_, ld, '1', '2')) {
                mixer_.Play(SfxId::SwitchOn, 0.7f);
                if (!ld.one_shot) ld.switch_reset_tics = 35;
            }
        }
        return;
    }

    if (hit_idx >= 0) {
        Entity& target = entities_[hit_idx];
        DamageEntity(target, damage);
        // Spawn animated blood splat (WAD) or bullet puff spark
        double hx = target.x - dir.x * (target.radius * 0.6);
        double hy = target.y - dir.y * (target.radius * 0.6);
        double hz = target.z + target.height * 0.55;
        if (target.kind == EntityKind::Enemy) {
            SpawnEffect(hx, hy, hz, "BLUD", "ABC", 4, "PUFF", 1.0, true);
        } else {
            SpawnEffect(hx, hy, hz, "PUFF", "ABCD", 3, "PUFF", 0.9, true);
        }
    } else if (max_dist > 100.0) {
        // Spawn bullet puff on nearest opaque wall hit
        double wall_t = max_dist;
        bool hit_wall = false;
        for (const auto& ld : map_.linedefs) {
            if (ld.v1 < 0 || ld.v2 < 0) continue;
            bool opaque = (ld.back_side < 0);
            if (!opaque && ld.front_side >= 0 && ld.back_side >= 0) {
                int fs = map_.sidedefs[ld.front_side].sector;
                int bs = map_.sidedefs[ld.back_side].sector;
                if (fs >= 0 && bs >= 0) {
                    const Sector& s0 = map_.sectors[fs];
                    const Sector& s1 = map_.sectors[bs];
                    if (std::min(s0.ceil_height, s1.ceil_height) <= std::max(s0.floor_height, s1.floor_height) + 4.0) {
                        opaque = true;
                    }
                }
            }
            if (!opaque) continue;
            Vec2 a{map_.vertices[ld.v1].x, map_.vertices[ld.v1].y};
            Vec2 b{map_.vertices[ld.v2].x, map_.vertices[ld.v2].y};
            double t = 0.0;
            if (RaySegmentIntersectT(origin, dir, a, b, t) && t < wall_t) {
                wall_t = t;
                hit_wall = true;
            }
        }
        if (hit_wall) {
            double hx = origin.x + dir.x * std::max(0.0, wall_t - 4.0);
            double hy = origin.y + dir.y * std::max(0.0, wall_t - 4.0);
            double hz = player_.z + kPlayerEyeHeight - 6.0;
            SpawnEffect(hx, hy, hz, "PUFF", "ABCD", 3, "PUFF", 0.85, true);
        }
    }
}

void GameEngine::SpawnEffect(double x, double y, double z,
                             const std::string& wad_prefix, const std::string& frames,
                             int frame_tics, const std::string& fallback_spr,
                             double scale, bool centered) {
    Entity fx;
    fx.kind = EntityKind::Effect;
    fx.x = x;
    fx.y = y;
    fx.z = z;
    fx.scale = scale;
    fx.fullbright = true;
    fx.center_vertically = centered;
    fx.anim_tics = 0;
    fx.effect_frame_tics = std::max(1, frame_tics);

    bool has_wad = !map_.is_procedural && !wad_prefix.empty() && !frames.empty();
    if (has_wad) {
        std::string first_name = wad_prefix + frames[0] + "0";
        has_wad = (assets_.FindSprite(first_name) != nullptr);
    }

    if (has_wad) {
        fx.sprite_prefix = wad_prefix;
        fx.effect_frames = frames;
        fx.sprite_frame = frames[0];
        fx.lifetime = static_cast<int>(frames.size()) * fx.effect_frame_tics;
    } else {
        fx.sprite = fallback_spr;
        fx.lifetime = std::max(10, static_cast<int>(frames.size()) * fx.effect_frame_tics);
    }
    entities_.push_back(std::move(fx));
}

void GameEngine::SpawnProjectile(double x, double y, double z, double yaw,
                                 double speed, int damage, bool from_player,
                                 const std::string& sprite, double scale,
                                 double splash_radius, int splash_damage,
                                 const std::string& exp_prefix,
                                 const std::string& exp_frames,
                                 bool exp_centered) {
    Entity p;
    p.kind = EntityKind::Projectile;
    p.x = x; p.y = y; p.z = z; p.yaw = yaw;
    p.vx = std::cos(yaw) * speed;
    p.vy = std::sin(yaw) * speed;
    p.radius = 8.0; p.height = 16.0;
    p.damage = damage;
    p.splash_radius = splash_radius;
    p.splash_damage = splash_damage;
    p.explosion_prefix = exp_prefix;
    p.explosion_frames = exp_frames;
    p.explosion_centered = exp_centered;
    p.from_player = from_player;
    p.sprite = sprite;
    p.scale = scale;
    p.fullbright = true;
    p.center_vertically = true;
    p.lifetime = 140;
    entities_.push_back(p);
}

void GameEngine::UpdateSectors() {
    // Revert repeatable SR switch textures (SW2* -> SW1*) after cooldown
    for (auto& ld : map_.linedefs) {
        if (ld.switch_reset_tics > 0 && --ld.switch_reset_tics == 0) {
            SwapSwitchTex(map_, ld, '2', '1');
        }
    }

    for (auto& s : map_.sectors) {
        // Dynamic doors
        if (s.is_door) {
            if (s.door_open) {
                if (s.ceil_height < s.door_target) {
                    s.ceil_height = std::min(s.door_target, s.ceil_height + s.door_speed);
                } else if (!s.door_stay_open && --s.door_timer <= 0) {
                    // Don't crush player standing directly inside doorway
                    int psec = map_.PointInSector(player_.x, player_.y);
                    bool player_in = (psec >= 0 && &map_.sectors[psec] == &s);
                    if (!player_in) {
                        s.door_open = false;
                        s.door_target = s.floor_height;
                        mixer_.Play(SfxId::DoorClose, 0.7f);
                    }
                }
            } else if (s.ceil_height > s.floor_height) {
                s.ceil_height = std::max(s.floor_height, s.ceil_height - s.door_speed);
            }
        }

        // Dynamic lifts (lower -> pause -> raise back up, or perpetual cycle)
        if (s.is_lift) {
            if (s.lift_down) {
                if (s.floor_height > s.lift_low) {
                    s.floor_height = std::max(s.lift_low, s.floor_height - s.lift_speed);
                    if (s.floor_height == s.lift_low) mixer_.Play(SfxId::LiftStop, 0.7f);
                } else if (--s.lift_timer <= 0) {
                    s.lift_down = false;
                    s.lift_timer = 105;
                    mixer_.Play(SfxId::LiftStart, 0.7f);
                }
            } else if (s.floor_height < s.lift_high) {
                s.floor_height = std::min(s.lift_high, s.floor_height + s.lift_speed);
                if (s.floor_height == s.lift_high) mixer_.Play(SfxId::LiftStop, 0.7f);
            } else if (s.lift_perpetual && --s.lift_timer <= 0) {
                s.lift_down = true;
                s.lift_timer = 105;
                mixer_.Play(SfxId::LiftStart, 0.7f);
            }
        }

        // Continuous floor lower/raise movers
        if (s.floor_moving) {
            if (s.floor_height < s.floor_target) {
                s.floor_height = std::min(s.floor_target, s.floor_height + s.floor_speed);
                if (s.floor_height == s.floor_target) {
                    s.floor_moving = false;
                    s.base_floor = s.floor_target;
                }
            } else if (s.floor_height > s.floor_target) {
                s.floor_height = std::max(s.floor_target, s.floor_height - s.floor_speed);
                if (s.floor_height == s.floor_target) {
                    s.floor_moving = false;
                    s.base_floor = s.floor_target;
                }
            } else {
                s.floor_moving = false;
            }
        }

        // Continuous ceiling lower/raise movers
        if (s.ceil_moving) {
            if (s.ceil_height < s.ceil_target) {
                s.ceil_height = std::min(s.ceil_target, s.ceil_height + s.ceil_speed);
                if (s.ceil_height == s.ceil_target) s.ceil_moving = false;
            } else if (s.ceil_height > s.ceil_target) {
                s.ceil_height = std::max(s.ceil_target, s.ceil_height - s.ceil_speed);
                if (s.ceil_height == s.ceil_target) s.ceil_moving = false;
            } else {
                s.ceil_moving = false;
            }
        }

        // Active ceiling crushers
        if (s.crusher_active) {
            if (s.crusher_down) {
                s.ceil_height = std::max(s.crusher_low, s.ceil_height - s.crusher_speed);
                if (s.ceil_height <= s.crusher_low) {
                    s.crusher_down = false;
                }
            } else {
                s.ceil_height = std::min(s.crusher_high, s.ceil_height + s.crusher_speed);
                if (s.ceil_height >= s.crusher_high) {
                    s.crusher_down = true;
                }
            }
            if ((tick_count_ % 4) == 0 && (s.ceil_height - s.floor_height) < 56.0) {
                int psec = map_.PointInSector(player_.x, player_.y);
                if (psec >= 0 && &map_.sectors[psec] == &s) {
                    DamagePlayer(10);
                }
                for (auto& e : entities_) {
                    if (!e.alive || e.kind != EntityKind::Enemy) continue;
                    int esec = map_.PointInSector(e.x, e.y);
                    if (esec >= 0 && &map_.sectors[esec] == &s) {
                        DamageEntity(e, 10);
                    }
                }
            }
        }

        // Dynamic light effects
        switch (s.special) {
            case SectorSpecial::Flicker: {
                uint32_t h = static_cast<uint32_t>(tick_count_ / 5) * 1103515245u + 12345u;
                s.light_level = ((h >> 16) % 7 == 0) ? (s.base_light - 75) : s.base_light;
                break;
            }
            case SectorSpecial::Pulse: {
                double w = 0.5 + 0.5 * std::sin(tick_count_ * 0.08);
                s.light_level = static_cast<int>(s.base_light - 55 + w * 65);
                break;
            }
            case SectorSpecial::Strobe: {
                s.light_level = ((tick_count_ % 24) < 6) ? 250 : (s.base_light - 90);
                break;
            }
            case SectorSpecial::DamageFloor: {
                double w = 0.5 + 0.5 * std::sin(tick_count_ * 0.12);
                s.light_level = static_cast<int>(185 + w * 60);
                break;
            }
            default: break;
        }
        s.light_level = Clamp(s.light_level, 20, 255);
    }
}

bool GameEngine::HasLineOfSight(double x1, double y1, double x2, double y2) const {
    Vec2 a{x1, y1};
    Vec2 b{x2, y2};
    for (const auto& ld : map_.linedefs) {
        if (ld.v1 < 0 || ld.v2 < 0) continue;
        bool opaque = (ld.back_side < 0);
        if (!opaque && ld.front_side >= 0 && ld.back_side >= 0) {
            int bs = map_.sidedefs[ld.back_side].sector;
            int fs = map_.sidedefs[ld.front_side].sector;
            if (bs >= 0 && fs >= 0 &&
                static_cast<size_t>(bs) < map_.sectors.size() &&
                static_cast<size_t>(fs) < map_.sectors.size()) {
                const Sector& s0 = map_.sectors[fs];
                const Sector& s1 = map_.sectors[bs];
                double high_floor = std::max(s0.floor_height, s1.floor_height);
                double low_ceil = std::min(s0.ceil_height, s1.ceil_height);
                if (low_ceil <= high_floor + 4.0) {
                    opaque = true; // closed door or pinched ceiling blocks LOS!
                }
            }
        }
        if (!opaque) continue;
        Vec2 l1{map_.vertices[ld.v1].x, map_.vertices[ld.v1].y};
        Vec2 l2{map_.vertices[ld.v2].x, map_.vertices[ld.v2].y};
        if (SegmentsIntersect(a, b, l1, l2)) return false;
    }
    return true;
}

void GameEngine::DamageEntity(Entity& e, int amount, uint32_t attacker_id, bool from_player) {
    if (!e.alive || e.anim_state == AnimState::Dying || e.anim_state == AnimState::Dead) return;
    e.hp -= amount;
    e.pain_tics = 6;
    e.alerted = true;
    // Classic DOOM monster infighting: non-player hit switches enemy target to attacker
    if (!from_player && attacker_id > 0 && attacker_id != e.id && e.kind == EntityKind::Enemy) {
        e.target_id = attacker_id;
    }

    if (e.hp <= 0) {
        e.solid = false;
        if (e.kind == EntityKind::Barrel) {
            e.alive = false;
            double bx = e.x, by = e.y, bz = e.z;
            PlaySpatial(SfxId::BarrelBoom, bx, by, 1.0f);
            size_t self_idx = static_cast<size_t>(&e - entities_.data());
            size_t orig_count = entities_.size();
            for (size_t k = 0; k < orig_count; ++k) {
                if (k == self_idx || !entities_[k].alive ||
                    entities_[k].kind == EntityKind::Prop) continue;
                double d = std::hypot(entities_[k].x - bx, entities_[k].y - by);
                if (d < 140.0) {
                    DamageEntity(entities_[k], static_cast<int>((1.0 - d / 140.0) * 90.0));
                }
            }
            double dp = std::hypot(player_.x - bx, player_.y - by);
            if (dp < 140.0) {
                DamagePlayer(static_cast<int>((1.0 - dp / 140.0) * 45.0), "BARREL BLAST!", true, bx, by);
            }
            SpawnEffect(bx, by, bz, "BEXP", "ABCDE", 5, "FIREBALL", 1.0, false);
        } else if (e.kind == EntityKind::Enemy) {
            double ex = e.x, ey = e.y, ez = e.z;
            PickupKind drop = e.drop_pickup;
            EnemyArchetype arch = e.archetype;
            PlaySpatial(SfxId::EnemyDeath, ex, ey, 0.85f);
            ShowMessage(arch == EnemyArchetype::Baron ? "BARON SLAIN!"
                      : arch == EnemyArchetype::Cyberdemon ? "CYBERDEMON SLAIN!"
                      : arch == EnemyArchetype::SpiderMastermind ? "MASTERMIND SLAIN!"
                      : arch == EnemyArchetype::RomeroHead ? "ICON OF SIN DESTROYED!"
                      : "ENEMY DOWN!", 60);
            if (!map_.is_procedural && !e.sprite_prefix.empty()) {
                // Keep corpse on floor & play death animation (H -> I -> J -> K -> L)!
                e.anim_state = AnimState::Dying;
                e.anim_tics = 0;
                e.rotatable = false;
                e.sprite_frame = 'H';
                if (GetSkillParams(config_.skill).respawn_enemies &&
                    arch != EnemyArchetype::CommanderKeen &&
                    arch != EnemyArchetype::RomeroHead) {
                    e.respawn_timer = GetSkillParams(config_.skill).respawn_tics;
                }
            } else if (GetSkillParams(config_.skill).respawn_enemies &&
                       arch != EnemyArchetype::CommanderKeen &&
                       arch != EnemyArchetype::RomeroHead) {
                e.anim_state = AnimState::Dead;
                e.respawn_timer = GetSkillParams(config_.skill).respawn_tics;
            } else {
                e.alive = false;
            }
            // Drop enemy weapon / ammo clip right on the floor (classic DOOM mechanic!)
            if (drop != PickupKind::None) {
                Entity item;
                item.id = next_entity_id_++;
                item.kind = EntityKind::Pickup;
                item.pickup = drop;
                int sec = map_.PointInSector(ex, ey);
                item.x = ex;
                item.y = ey;
                double fz = (sec >= 0 && static_cast<size_t>(sec) < map_.sectors.size())
                                ? map_.sectors[sec].floor_height
                                : ez;
                // Preserve drop height if enemy died mid-fall so weapon/ammo falls with gravity
                item.z = std::max(fz, ez);
                item.vz = 0.0;
                item.radius = 18.0;
                item.scale = 1.0;
                if (drop == PickupKind::Shotgun) {
                    item.sprite = (!map_.is_procedural && assets_.FindSprite("SHOTA0")) ? "SHOTA0" : "SHOTGUN";
                } else if (drop == PickupKind::Chaingun) {
                    item.sprite = (!map_.is_procedural && assets_.FindSprite("MGUNA0")) ? "MGUNA0" : "SHOTGUN";
                } else {
                    item.sprite = (!map_.is_procedural && assets_.FindSprite("CLIPA0")) ? "CLIPA0" : "AMMO";
                }
                entities_.push_back(std::move(item));
            }
            CheckBossDeath(arch);
        } else {
            e.alive = false;
        }
    } else if (e.kind == EntityKind::Enemy) {
        e.anim_state = AnimState::Pain;
        e.anim_tics = 0;
        // Classic DOOM pain stagger interrupts and delays enemy attacks
        e.attack_cooldown = std::max(e.attack_cooldown, 18);
        PlaySpatial(SfxId::EnemyPain, e.x, e.y, 0.72f);
    }
}

void GameEngine::StartExitSequence(bool switch_pause) {
    if (mode_ == GameMode::Exiting || mode_ == GameMode::Wiping || mode_ == GameMode::LevelClear) {
        return;
    }
    if (level_end_tic_ < 0) level_end_tic_ = tick_count_;
    automap_open_ = false;
    player_.vx = player_.vy = player_.vz = 0.0;
    mixer_.Play(SfxId::ExitSwitch, 0.95f);
    ShowMessage("LEVEL COMPLETE!", 120);
    exit_delay_tics_ = switch_pause ? 20 : 12; // ~0.57s to clearly see the pressed switch
    mode_ = GameMode::Exiting;
}

void GameEngine::InitScreenMelt() {
    static uint32_t wrng = 0xD0041993u;
    wipe_y_[0] = -static_cast<int>(GameRng(wrng) % 16);
    for (int i = 1; i < kScreenWidth; ++i) {
        int r = static_cast<int>(GameRng(wrng) % 3) - 1;
        wipe_y_[i] = Clamp(wipe_y_[i - 1] + r, -15, 0);
    }
    wipe_capture_pending_ = true;
    mode_ = GameMode::Wiping;
    UpdateMusicForMode();
}

void GameEngine::CheckBossDeath(EnemyArchetype arch) {
    auto any_alive = [&](EnemyArchetype a) {
        for (const auto& o : entities_) {
            if (o.alive && o.kind == EntityKind::Enemy && o.archetype == a &&
                o.anim_state != AnimState::Dying && o.anim_state != AnimState::Dead) {
                return true;
            }
        }
        return false;
    };
    auto trigger_tag = [&](int tag, LineSpecial sp, int target_mode = 0, bool stay_open = true, bool fast = false) {
        Linedef synth;
        synth.tag = tag;
        synth.special = sp;
        synth.target_mode = target_mode;
        synth.stay_open = stay_open;
        synth.fast = fast;
        ActivateLineSpecial(synth);
    };

    if (arch == EnemyArchetype::RomeroHead) {
        StartExitSequence(false);
        ShowMessage("HELL HAS BEEN DEFEATED!", 140);
        return;
    }
    if (arch == EnemyArchetype::CommanderKeen && !boss_deaths_fired_[3] && !any_alive(arch)) {
        boss_deaths_fired_[3] = true;
        trigger_tag(666, LineSpecial::DoorNormal, 0, true, false);
        ShowMessage("A DOOR OPENED...", 105);
        return;
    }
    if (map_.name == "MAP07") {
        if (arch == EnemyArchetype::Mancubus && !boss_deaths_fired_[0] && !any_alive(arch)) {
            boss_deaths_fired_[0] = true;
            trigger_tag(666, LineSpecial::FloorLower, 0);
        } else if (arch == EnemyArchetype::Arachnotron && !boss_deaths_fired_[1] && !any_alive(arch)) {
            boss_deaths_fired_[1] = true;
            trigger_tag(667, LineSpecial::FloorRaise, 6);
        }
    } else if (map_.name == "E1M8" && arch == EnemyArchetype::Baron && !boss_deaths_fired_[0] && !any_alive(arch)) {
        boss_deaths_fired_[0] = true;
        trigger_tag(666, LineSpecial::FloorLower, 0);
    } else if (map_.name == "E2M8" && arch == EnemyArchetype::Cyberdemon && !any_alive(arch)) {
        StartExitSequence(false);
    } else if (map_.name == "E3M8" && arch == EnemyArchetype::SpiderMastermind && !any_alive(arch)) {
        StartExitSequence(false);
    } else if (map_.name == "E4M6" && arch == EnemyArchetype::Cyberdemon && !boss_deaths_fired_[0] && !any_alive(arch)) {
        boss_deaths_fired_[0] = true;
        trigger_tag(666, LineSpecial::DoorNormal, 0, true, true);
    } else if (map_.name == "E4M8" && arch == EnemyArchetype::SpiderMastermind && !boss_deaths_fired_[0] && !any_alive(arch)) {
        boss_deaths_fired_[0] = true;
        trigger_tag(666, LineSpecial::FloorLower, 0);
    }
}

void GameEngine::FireBfgTracers(double yaw) {
    // Classic DOOM BFG: 40 invisible hitscan tracers across a 90-degree cone from player
    static uint32_t brng = 0xBFC9000u;
    size_t orig = entities_.size();
    for (int i = 0; i < 40; ++i) {
        double ang = yaw + ((static_cast<double>(i) / 39.0) - 0.5) * kHalfPi;
        Vec2 dir{std::cos(ang), std::sin(ang)};
        double best_d = 1024.0;
        int best_k = -1;
        for (size_t k = 0; k < orig; ++k) {
            const auto& e = entities_[k];
            if (!e.alive || !e.solid || e.kind == EntityKind::Prop) continue;
            Vec2 to_e{e.x - player_.x, e.y - player_.y};
            double proj = to_e.Dot(dir);
            if (proj <= 0.0 || proj >= best_d) continue;
            if (std::abs(to_e.Cross(dir)) <= e.radius + 6.0 &&
                HasLineOfSight(player_.x, player_.y, e.x, e.y)) {
                best_d = proj;
                best_k = static_cast<int>(k);
            }
        }
        if (best_k >= 0) {
            int dmg = 15 + static_cast<int>(GameRng(brng) % 46);
            DamageEntity(entities_[best_k], dmg);
        }
    }
}

void GameEngine::UpdateIconOfSin() {
    if (!has_boss_shooter_ || boss_targets_.empty() || mode_ != GameMode::Playing) return;
    if (--boss_cube_timer_ > 0) return;
    boss_cube_timer_ = 175; // ~5s per spawn cube

    const Vec3& dst = boss_targets_[boss_target_idx_ % boss_targets_.size()];
    ++boss_target_idx_;
    double dx = dst.x - boss_shooter_x_;
    double dy = dst.y - boss_shooter_y_;
    double dist = std::max(1.0, std::hypot(dx, dy));
    constexpr double kCubeSpeed = 12.0;

    Entity cube;
    cube.id = next_entity_id_++;
    cube.kind = EntityKind::Projectile;
    cube.is_boss_cube = true;
    cube.x = boss_shooter_x_;
    cube.y = boss_shooter_y_;
    cube.z = boss_shooter_z_;
    cube.target_x = dst.x;
    cube.target_y = dst.y;
    cube.target_z = dst.z;
    cube.vx = (dx / dist) * kCubeSpeed;
    cube.vy = (dy / dist) * kCubeSpeed;
    cube.radius = 12.0;
    cube.height = 24.0;
    cube.fullbright = true;
    cube.center_vertically = true;
    cube.scale = 1.0;
    cube.sprite = (!map_.is_procedural && assets_.FindSprite("BOSFA0")) ? "BOSFA0" : "FIREBALL";
    cube.lifetime = std::max(10, static_cast<int>(std::ceil(dist / kCubeSpeed)));
    entities_.push_back(cube);
    PlaySpatial(SfxId::RocketLaunch, boss_shooter_x_, boss_shooter_y_, 0.9f);
}

void GameEngine::RefreshSaveSlots() {
    for (int i = 0; i < kSaveSlotCount; ++i) {
        save_slots_[i] = SaveSlotInfo{};
        std::string path = "saves/slot" + std::to_string(i + 1) + ".sav";
        std::ifstream in(path);
        if (!in) continue;
        std::string header, mname;
        int skill = 3, ticks = 0, rev = 0, cmap = 0;
        double px = 0, py = 0, pz = 0, pyaw = 0;
        int hp = 100, ar = 0;
        if ((in >> header >> mname >> skill >> ticks >> rev >> cmap >> px >> py >> pz >> pyaw >> hp >> ar) &&
            header == "MOOD_DOOM_SAVE_V1") {
            save_slots_[i].exists = true;
            save_slots_[i].label = mname + "  HP " + std::to_string(hp) +
                                   "  [" + GetSkillParams(skill).short_name + "]";
        }
    }
}

bool GameEngine::SaveGame(const std::string& slot) {
    try {
        std::filesystem::create_directories("saves");
        std::string path = "saves/" + slot + ".sav";
        std::ofstream out(path);
        if (!out) {
            PrintConsole("FAILED TO OPEN SAVE: " + path);
            return false;
        }
        out << "MOOD_DOOM_SAVE_V1\n";
        out << map_.name << " " << config_.skill << " " << tick_count_ << " "
            << automap_reveal_all_ << " " << has_comp_map_ << "\n";
        out << player_.x << " " << player_.y << " " << player_.z << " " << player_.yaw << " "
            << player_.health << " " << player_.armor << " " << player_.armor_class << " "
            << static_cast<int>(player_.weapon) << " "
            << player_.bullets << " " << player_.shells << " " << player_.rockets << " " << player_.cells << " "
            << player_.has_backpack << " " << player_.has_berserk << " "
            << player_.has_blue_key << " " << player_.has_yellow_key << " " << player_.has_red_key << " "
            << player_.god_mode << " " << player_.noclip << " "
            << player_.invuln_tics << " " << player_.invis_tics << " "
            << player_.radsuit_tics << " " << player_.lightamp_tics << "\n";
        for (bool hw : player_.has_weapon) out << (hw ? 1 : 0) << " ";
        out << "\n";
        out << map_.sectors.size() << "\n";
        for (const auto& s : map_.sectors) {
            out << s.floor_height << " " << s.ceil_height << " " << s.light_level << " "
                << s.door_open << " " << s.door_stay_open << "\n";
        }
        out << map_.linedefs.size() << "\n";
        for (const auto& ld : map_.linedefs) {
            out << ld.triggered << " " << ld.seen << "\n";
        }
        ShowMessage("GAME SAVED (" + slot + ")", 70);
        PrintConsole("SAVED TO " + path);
        return true;
    } catch (...) {
        PrintConsole("SAVE FAILED");
        return false;
    }
}

bool GameEngine::LoadGame(const std::string& slot) {
    try {
        std::string path = "saves/" + slot + ".sav";
        std::ifstream in(path);
        if (!in) {
            PrintConsole("SAVE NOT FOUND: " + path);
            return false;
        }
        std::string header, mname;
        in >> header;
        if (header != "MOOD_DOOM_SAVE_V1") {
            PrintConsole("INVALID SAVE FORMAT");
            return false;
        }
        int skill = 3, ticks = 0, rev = 0, cmap = 0;
        in >> mname >> skill >> ticks >> rev >> cmap;
        if (wad_.IsLoaded() && mname != map_.name) {
            MapData next_map;
            if (!MapLoader::LoadFromWad(wad_, mname, next_map, nullptr)) {
                PrintConsole("FAILED TO LOAD MAP: " + mname);
                return false;
            }
            map_ = std::move(next_map);
        }
        config_.skill = Clamp(skill, 1, 5);
        carry_over_player_ = false;
        RestartLevel();
        tick_count_ = ticks;
        automap_reveal_all_ = (rev != 0);
        has_comp_map_ = (cmap != 0);
        int weap = 1;
        in >> player_.x >> player_.y >> player_.z >> player_.yaw
           >> player_.health >> player_.armor >> player_.armor_class >> weap
           >> player_.bullets >> player_.shells >> player_.rockets >> player_.cells
           >> player_.has_backpack >> player_.has_berserk
           >> player_.has_blue_key >> player_.has_yellow_key >> player_.has_red_key
           >> player_.god_mode >> player_.noclip
           >> player_.invuln_tics >> player_.invis_tics
           >> player_.radsuit_tics >> player_.lightamp_tics;
        player_.weapon = static_cast<WeaponType>(Clamp(weap, 0, static_cast<int>(WeaponType::Count) - 1));
        for (size_t i = 0; i < player_.has_weapon.size(); ++i) {
            int hw = 0;
            if (in >> hw) player_.has_weapon[i] = (hw != 0);
        }
        size_t ns = 0;
        if (in >> ns && ns == map_.sectors.size()) {
            for (size_t i = 0; i < ns; ++i) {
                auto& s = map_.sectors[i];
                int dopen = 0, dstay = 0;
                in >> s.floor_height >> s.ceil_height >> s.light_level >> dopen >> dstay;
                s.door_open = (dopen != 0);
                s.door_stay_open = (dstay != 0);
                s.base_floor = s.floor_height;
            }
        }
        size_t nl = 0;
        if (in >> nl && nl == map_.linedefs.size()) {
            for (size_t i = 0; i < nl; ++i) {
                int trig = 0, seen = 0;
                in >> trig >> seen;
                map_.linedefs[i].triggered = (trig != 0);
                map_.linedefs[i].seen = (seen != 0);
            }
        }
        mode_ = GameMode::Playing;
        ShowMessage("GAME LOADED (" + slot + ")", 70);
        PrintConsole("LOADED " + path);
        return true;
    } catch (...) {
        PrintConsole("LOAD FAILED");
        return false;
    }
}

void GameEngine::DamagePlayer(int amount, const std::string& msg,
                              bool has_src, double src_x, double src_y) {
    if (mode_ != GameMode::Playing || amount <= 0 || player_.god_mode ||
        player_.invuln_tics > 0) return;
    double mult = GetSkillParams(config_.skill).damage_mult;
    int scaled = std::max(1, static_cast<int>(std::round(amount * mult)));
    // Classic DOOM armor: green (class 1) absorbs 1/3, blue (class 2) absorbs 1/2
    int absorb_want = (player_.armor_class >= 2) ? (scaled / 2) : (scaled / 3);
    int absorbed = std::min(player_.armor, absorb_want);
    int hp_lost = scaled - absorbed;
    int raw_hp_after = player_.health - hp_lost;
    player_.armor -= absorbed;
    player_.health = std::max(0, raw_hp_after);
    player_.damage_flash = std::min(1.0f, player_.damage_flash + 0.65f);

    // Classic DOOM mugshot reaction: Ouch (>=20 HP lost), else directional STFTL / STFTR / STFKILL
    if (hp_lost >= 20) {
        player_.face_ouch_tics = 35;
    }
    player_.face_pain_tics = 35;
    player_.face_pain_dir = 0;
    if (has_src) {
        double dx = src_x - player_.x;
        double dy = src_y - player_.y;
        double dist = std::hypot(dx, dy);
        if (dist > 8.0) {
            double right_x = std::sin(player_.yaw);
            double right_y = -std::cos(player_.yaw);
            double dot_right = (dx * right_x + dy * right_y) / dist;
            if (dot_right < -0.5) {
                player_.face_pain_dir = -1; // attacker to player's left -> STFTL
            } else if (dot_right > 0.5) {
                player_.face_pain_dir = 1;  // attacker to player's right -> STFTR
            }
        }
    }

    if (!msg.empty()) ShowMessage(msg, 65);
    if (player_.health <= 0) {
        mode_ = GameMode::GameOver;
        // Classic DOOM death scream: DSPLDETH on normal death, DSPDIEHI on overkill (<-50 HP)
        bool overkill = (raw_hp_after < -50);
        mixer_.Play(overkill ? SfxId::PlayerDeathHigh : SfxId::PlayerDeath, 1.0f);
    } else {
        mixer_.Play(SfxId::PlayerHurt, 0.8f);
    }
}

void GameEngine::UpdateEntityVertical(Entity& e, size_t idx, bool flying) {
    int sec = map_.PointInSector(e.x, e.y);
    if (sec < 0 || static_cast<size_t>(sec) >= map_.sectors.size()) return;
    const Sector& s = map_.sectors[sec];
    double fz = s.floor_height;
    double cz = s.ceil_height;
    bool floor_moving = s.is_lift || s.floor_moving;

    if (flying) {
        double target_z = fz + 24.0 + std::sin(tick_count_ * 0.08 + static_cast<double>(idx)) * 4.0;
        double max_z = std::max(fz, cz - e.height);
        target_z = Clamp(target_z, fz, max_z);
        double dz = target_z - e.z;
        if (std::abs(dz) < 0.25) {
            e.z = target_z;
            e.vz = 0.0;
        } else {
            double step = Clamp(dz * 0.16, -3.5, 3.5);
            e.z += step;
            e.vz = step;
        }
        if (e.z < fz) {
            e.z = fz;
            e.vz = 0.0;
        }
        return;
    }

    if (e.z > fz + 0.25) {
        if (floor_moving && e.vz == 0.0 && (e.z - fz) <= 6.0) {
            // Ride lowering lifts/floors smoothly without micro-bouncing
            e.z = fz;
        } else {
            // Classic DOOM gravity acceleration when dropping off a platform or falling dead
            if (e.vz == 0.0) {
                e.vz = -kGravity * 2.0;
            } else {
                e.vz = std::max(-24.0, e.vz - kGravity);
            }
            e.z += e.vz;
            if (e.z <= fz) {
                double impact_vz = e.vz;
                e.z = fz;
                e.vz = 0.0;
                if (e.kind == EntityKind::Enemy && e.anim_state != AnimState::Dead &&
                    impact_vz <= -5.0) {
                    e.landing_tics = 6;
                }
            }
        }
    } else if (e.z < fz - 0.25) {
        double diff = fz - e.z;
        if (floor_moving && diff <= 6.0) {
            e.z = fz;
            e.vz = 0.0;
        } else if (diff <= kMaxStepHeight) {
            // Smooth step-up interpolation for stairs and ledges
            e.z += std::min(diff, std::max(3.0, diff * 0.45));
            e.vz = 0.0;
            if (std::abs(fz - e.z) < 0.25) e.z = fz;
        } else {
            e.z = fz;
            e.vz = 0.0;
        }
    } else {
        e.z = fz;
        e.vz = 0.0;
    }

    if (e.vz > 0.0 && cz >= fz && e.z + e.height > cz) {
        e.z = std::max(fz, cz - e.height);
        e.vz = 0.0;
    }
}

void GameEngine::UpdateEntities() {
    for (size_t i = 0; i < entities_.size(); ++i) {
        Entity& e = entities_[i];
        if (!e.alive) continue;

        if (e.pain_tics > 0) --e.pain_tics;
        if (e.attack_cooldown > 0) --e.attack_cooldown;
        if (e.landing_tics > 0) --e.landing_tics;

        if (e.kind == EntityKind::Effect) {
            ++e.anim_tics;
            if (!e.effect_frames.empty() && !e.sprite_prefix.empty()) {
                size_t fidx = static_cast<size_t>(e.anim_tics / e.effect_frame_tics);
                if (fidx >= e.effect_frames.size()) {
                    e.alive = false;
                } else {
                    e.sprite_frame = e.effect_frames[fidx];
                }
            } else {
                // Smooth expanding procedural blast fallback (HANGAR 0)
                if (e.sprite == "FIREBALL") {
                    e.scale += 0.14;
                }
                if (e.lifetime > 0 && --e.lifetime == 0) e.alive = false;
            }
            continue;
        }

        if (e.kind == EntityKind::Pickup) {
            double d = std::hypot(player_.x - e.x, player_.y - e.y);
            if (d < kPlayerRadius + e.radius + 10.0) {
                bool taken = false;
                switch (e.pickup) {
                    case PickupKind::Stimpack:
                        if (player_.health < player_.max_health) {
                            player_.health = std::min(player_.max_health, player_.health + 15);
                            ShowMessage("PICKED UP A STIMPACK");
                            taken = true;
                        }
                        break;
                    case PickupKind::Medikit:
                        if (player_.health < player_.max_health) {
                            player_.health = std::min(player_.max_health, player_.health + 30);
                            ShowMessage("PICKED UP A MEDIKIT");
                            taken = true;
                        }
                        break;
                    case PickupKind::Soulsphere:
                        player_.health = std::min(200, player_.health + 100);
                        ShowMessage("SUPERCHARGE!");
                        ++items_collected_;
                        mixer_.Play(SfxId::PowerUp, 0.9f);
                        taken = true;
                        break;
                    case PickupKind::HealthBonus:
                        player_.health = std::min(200, player_.health + 1);
                        ShowMessage("PICKED UP A HEALTH BONUS.");
                        ++items_collected_;
                        taken = true;
                        break;
                    case PickupKind::ArmorBonus:
                        player_.armor = std::min(200, player_.armor + 1);
                        ShowMessage("PICKED UP AN ARMOR BONUS.");
                        ++items_collected_;
                        taken = true;
                        break;
                    case PickupKind::AmmoClip:
                        if (player_.bullets < player_.max_bullets) {
                            int amt = static_cast<int>(std::round(10 * GetSkillParams(config_.skill).ammo_mult));
                            player_.bullets = std::min(player_.max_bullets, player_.bullets + amt);
                            ShowMessage("PICKED UP A CLIP.");
                            taken = true;
                        }
                        break;
                    case PickupKind::AmmoBox:
                        if (player_.bullets < player_.max_bullets) {
                            int amt = static_cast<int>(std::round(50 * GetSkillParams(config_.skill).ammo_mult));
                            player_.bullets = std::min(player_.max_bullets, player_.bullets + amt);
                            ShowMessage("PICKED UP A BOX OF BULLETS.");
                            taken = true;
                        }
                        break;
                    case PickupKind::Shells:
                        if (player_.shells < player_.max_shells) {
                            int amt = static_cast<int>(std::round(4 * GetSkillParams(config_.skill).ammo_mult));
                            player_.shells = std::min(player_.max_shells, player_.shells + amt);
                            ShowMessage("PICKED UP 4 SHOTGUN SHELLS.");
                            taken = true;
                        }
                        break;
                    case PickupKind::ShellBox:
                        if (player_.shells < player_.max_shells) {
                            int amt = static_cast<int>(std::round(20 * GetSkillParams(config_.skill).ammo_mult));
                            player_.shells = std::min(player_.max_shells, player_.shells + amt);
                            ShowMessage("PICKED UP A BOX OF SHOTGUN SHELLS.");
                            taken = true;
                        }
                        break;
                    case PickupKind::Rocket:
                        if (player_.rockets < player_.max_rockets) {
                            int amt = static_cast<int>(std::round(1 * GetSkillParams(config_.skill).ammo_mult));
                            player_.rockets = std::min(player_.max_rockets, player_.rockets + amt);
                            ShowMessage("PICKED UP A ROCKET");
                            taken = true;
                        }
                        break;
                    case PickupKind::RocketBox:
                        if (player_.rockets < player_.max_rockets) {
                            int amt = static_cast<int>(std::round(5 * GetSkillParams(config_.skill).ammo_mult));
                            player_.rockets = std::min(player_.max_rockets, player_.rockets + amt);
                            ShowMessage("PICKED UP A BOX OF ROCKETS");
                            taken = true;
                        }
                        break;
                    case PickupKind::Cell:
                        if (player_.cells < player_.max_cells) {
                            int amt = static_cast<int>(std::round(20 * GetSkillParams(config_.skill).ammo_mult));
                            player_.cells = std::min(player_.max_cells, player_.cells + amt);
                            ShowMessage("PICKED UP AN ENERGY CELL");
                            taken = true;
                        }
                        break;
                    case PickupKind::CellPack:
                        if (player_.cells < player_.max_cells) {
                            int amt = static_cast<int>(std::round(100 * GetSkillParams(config_.skill).ammo_mult));
                            player_.cells = std::min(player_.max_cells, player_.cells + amt);
                            ShowMessage("PICKED UP AN ENERGY CELL PACK");
                            taken = true;
                        }
                        break;
                    case PickupKind::Backpack:
                        if (!player_.has_backpack) {
                            player_.has_backpack = true;
                            player_.max_bullets *= 2;
                            player_.max_shells *= 2;
                            player_.max_rockets *= 2;
                            player_.max_cells *= 2;
                        }
                        player_.bullets = std::min(player_.max_bullets, player_.bullets + 10);
                        player_.shells  = std::min(player_.max_shells,  player_.shells + 4);
                        player_.rockets = std::min(player_.max_rockets, player_.rockets + 1);
                        player_.cells   = std::min(player_.max_cells,   player_.cells + 20);
                        ShowMessage("PICKED UP A BACKPACK FULL OF AMMO!");
                        ++items_collected_;
                        taken = true;
                        break;
                    case PickupKind::Armor:
                        if (player_.armor < 100) {
                            player_.armor = 100;
                            player_.armor_class = 1;
                            ShowMessage("PICKED UP THE ARMOR.");
                            taken = true;
                        }
                        break;
                    case PickupKind::BlueArmor:
                        if (player_.armor < 200) {
                            player_.armor = 200;
                            player_.armor_class = 2;
                            ShowMessage("PICKED UP THE MEGAARMOR!");
                            taken = true;
                        }
                        break;
                    case PickupKind::Megasphere:
                        player_.health = 200;
                        player_.armor = 200;
                        player_.armor_class = 2;
                        ShowMessage("MEGASPHERE!");
                        ++items_collected_;
                        mixer_.Play(SfxId::PowerUp, 0.9f);
                        taken = true;
                        break;
                    case PickupKind::Invulnerability:
                        player_.invuln_tics = 30 * kTicRate;
                        ShowMessage("INVULNERABILITY!");
                        ++items_collected_;
                        mixer_.Play(SfxId::PowerUp, 0.9f);
                        taken = true;
                        break;
                    case PickupKind::Berserk:
                        player_.health = std::max(player_.health, 100);
                        player_.has_berserk = true;
                        RequestWeaponSwitch(WeaponType::Fist);
                        ShowMessage("BERSERK!");
                        ++items_collected_;
                        mixer_.Play(SfxId::PowerUp, 0.9f);
                        taken = true;
                        break;
                    case PickupKind::Invisibility:
                        player_.invis_tics = 60 * kTicRate;
                        ShowMessage("PARTIAL INVISIBILITY!");
                        ++items_collected_;
                        mixer_.Play(SfxId::PowerUp, 0.85f);
                        taken = true;
                        break;
                    case PickupKind::RadSuit:
                        player_.radsuit_tics = 60 * kTicRate;
                        ShowMessage("RADIATION SHIELDING SUIT");
                        mixer_.Play(SfxId::PowerUp, 0.8f);
                        taken = true;
                        break;
                    case PickupKind::ComputerMap:
                        has_comp_map_ = true;
                        ShowMessage("COMPUTER AREA MAP");
                        ++items_collected_;
                        mixer_.Play(SfxId::PowerUp, 0.85f);
                        taken = true;
                        break;
                    case PickupKind::LightAmp:
                        player_.lightamp_tics = 120 * kTicRate;
                        ShowMessage("LIGHT AMPLIFICATION VISOR");
                        ++items_collected_;
                        mixer_.Play(SfxId::PowerUp, 0.85f);
                        taken = true;
                        break;
                    case PickupKind::Shotgun: {
                        int idx = static_cast<int>(WeaponType::Shotgun);
                        bool is_new = !player_.has_weapon[idx];
                        if (is_new || player_.shells < player_.max_shells) {
                            player_.has_weapon[idx] = true;
                            if (is_new) {
                                RequestWeaponSwitch(WeaponType::Shotgun);
                                player_.face_evil_tics = 70;
                            }
                            player_.shells = std::min(player_.max_shells, player_.shells + (is_new ? 8 : 4));
                            ShowMessage(is_new ? "YOU GOT THE SHOTGUN!" : "PICKED UP A SHOTGUN.");
                            taken = true;
                        }
                        break;
                    }
                    case PickupKind::SuperShotgun: {
                        int idx = static_cast<int>(WeaponType::SuperShotgun);
                        bool is_new = !player_.has_weapon[idx];
                        if (is_new || player_.shells < player_.max_shells) {
                            player_.has_weapon[idx] = true;
                            if (is_new) {
                                RequestWeaponSwitch(WeaponType::SuperShotgun);
                                player_.face_evil_tics = 70;
                            }
                            player_.shells = std::min(player_.max_shells, player_.shells + (is_new ? 8 : 4));
                            ShowMessage(is_new ? "YOU GOT THE SUPER SHOTGUN!" : "PICKED UP A SUPER SHOTGUN.");
                            taken = true;
                        }
                        break;
                    }
                    case PickupKind::Chaingun: {
                        int idx = static_cast<int>(WeaponType::Chaingun);
                        bool is_new = !player_.has_weapon[idx];
                        if (is_new || player_.bullets < player_.max_bullets) {
                            player_.has_weapon[idx] = true;
                            if (is_new) {
                                RequestWeaponSwitch(WeaponType::Chaingun);
                                player_.face_evil_tics = 70;
                            }
                            player_.bullets = std::min(player_.max_bullets, player_.bullets + (is_new ? 20 : 10));
                            ShowMessage(is_new ? "YOU GOT THE CHAINGUN!" : "PICKED UP A CHAINGUN.");
                            taken = true;
                        }
                        break;
                    }
                    case PickupKind::RocketLauncher: {
                        int idx = static_cast<int>(WeaponType::RocketLauncher);
                        bool is_new = !player_.has_weapon[idx];
                        if (is_new || player_.rockets < player_.max_rockets) {
                            player_.has_weapon[idx] = true;
                            if (is_new) {
                                RequestWeaponSwitch(WeaponType::RocketLauncher);
                                player_.face_evil_tics = 70;
                            }
                            player_.rockets = std::min(player_.max_rockets, player_.rockets + 2);
                            ShowMessage(is_new ? "YOU GOT THE ROCKET LAUNCHER!" : "PICKED UP A ROCKET LAUNCHER.");
                            taken = true;
                        }
                        break;
                    }
                    case PickupKind::PlasmaRifle: {
                        int idx = static_cast<int>(WeaponType::Plasma);
                        bool is_new = !player_.has_weapon[idx];
                        if (is_new || player_.cells < player_.max_cells) {
                            player_.has_weapon[idx] = true;
                            if (is_new) {
                                RequestWeaponSwitch(WeaponType::Plasma);
                                player_.face_evil_tics = 70;
                            }
                            player_.cells = std::min(player_.max_cells, player_.cells + 40);
                            ShowMessage(is_new ? "YOU GOT THE PLASMA GUN!" : "PICKED UP A PLASMA GUN.");
                            taken = true;
                        }
                        break;
                    }
                    case PickupKind::BFG: {
                        int idx = static_cast<int>(WeaponType::BFG);
                        bool is_new = !player_.has_weapon[idx];
                        if (is_new || player_.cells < player_.max_cells) {
                            player_.has_weapon[idx] = true;
                            if (is_new) {
                                RequestWeaponSwitch(WeaponType::BFG);
                                player_.face_evil_tics = 70;
                            }
                            player_.cells = std::min(player_.max_cells, player_.cells + 40);
                            ShowMessage(is_new ? "YOU GOT THE BFG9000! OH, YES." : "PICKED UP A BFG9000.");
                            taken = true;
                        }
                        break;
                    }
                    case PickupKind::Chainsaw: {
                        int idx = static_cast<int>(WeaponType::Chainsaw);
                        bool is_new = !player_.has_weapon[idx];
                        if (is_new) {
                            player_.has_weapon[idx] = true;
                            RequestWeaponSwitch(WeaponType::Chainsaw);
                            player_.face_evil_tics = 70;
                            ShowMessage("A CHAINSAW! FIND SOME MEAT!");
                            taken = true;
                        }
                        break;
                    }
                    case PickupKind::BlueKey:
                        player_.has_blue_key = true;
                        ShowMessage("PICKED UP A BLUE KEYCARD!");
                        taken = true;
                        break;
                    case PickupKind::YellowKey:
                        player_.has_yellow_key = true;
                        ShowMessage("PICKED UP A YELLOW KEYCARD!");
                        taken = true;
                        break;
                    case PickupKind::RedKey:
                        player_.has_red_key = true;
                        ShowMessage("PICKED UP A RED KEYCARD!");
                        taken = true;
                        break;
                    default: break;
                }
                if (taken) {
                    e.alive = false;
                    player_.pickup_flash = 0.7f;
                    mixer_.Play(SfxId::Pickup, 0.8f);
                } else {
                    UpdateEntityVertical(e, i, false);
                }
            } else {
                UpdateEntityVertical(e, i, false);
            }
            continue;
        }

        if (e.kind == EntityKind::Prop) {
            continue;
        }

        if (e.kind == EntityKind::Projectile) {
            if (e.is_boss_cube) {
                e.x += e.vx;
                e.y += e.vy;
                if (--e.lifetime <= 0) {
                    // Spawn a random DOOM II monster at the Boss Target spot
                    static uint32_t crng = 0x30C0B001u;
                    static const struct { EnemyArchetype a; const char* pref; int hp; double rad; } kPool[] = {
                        {EnemyArchetype::Imp, "TROO", 60, 19.0},
                        {EnemyArchetype::Demon, "SARG", 150, 22.0},
                        {EnemyArchetype::Cacodemon, "HEAD", 220, 24.0},
                        {EnemyArchetype::HellKnight, "BOS2", 500, 24.0},
                        {EnemyArchetype::Revenant, "SKEL", 300, 20.0},
                        {EnemyArchetype::Mancubus, "FATT", 600, 30.0},
                        {EnemyArchetype::Arachnotron, "BSPI", 500, 32.0},
                    };
                    const auto& pick = kPool[GameRng(crng) % 7];
                    Entity m;
                    m.id = next_entity_id_++;
                    m.kind = EntityKind::Enemy;
                    m.archetype = pick.a;
                    m.x = e.target_x; m.y = e.target_y; m.z = e.target_z;
                    m.hp = m.max_hp = pick.hp; m.radius = pick.rad; m.height = 56.0;
                    m.solid = true; m.alerted = true; m.rotatable = !map_.is_procedural;
                    m.sprite_prefix = pick.pref; m.sprite_frame = 'A';
                    m.sprite = std::string(pick.pref) + "A1";
                    double tx = e.target_x, ty = e.target_y, tz = e.target_z;
                    e.alive = false;
                    entities_.push_back(m);
                    SpawnEffect(tx, ty, tz, "TFOG", "ABCDEF", 4, "PLASMA", 1.0, false);
                    PlaySpatial(SfxId::Teleport, tx, ty, 0.85f);
                }
                continue;
            }
            if (e.homing && !e.from_player) {
                double spd = std::hypot(e.vx, e.vy);
                double cur_a = std::atan2(e.vy, e.vx);
                double want_a = std::atan2(player_.y - e.y, player_.x - e.x);
                double diff = NormalizeAngleSigned(want_a - cur_a);
                cur_a += Clamp(diff, -0.055, 0.055);
                e.vx = std::cos(cur_a) * spd;
                e.vy = std::sin(cur_a) * spd;
            }
            e.x += e.vx;
            e.y += e.vy;
            if (--e.lifetime <= 0) { e.alive = false; continue; }

            auto detonate = [&]() {
                double ex = entities_[i].x, ey = entities_[i].y, ez = entities_[i].z;
                double rad = entities_[i].splash_radius;
                int sdmg = entities_[i].splash_damage;
                bool from_pl = entities_[i].from_player;
                uint32_t oid = entities_[i].owner_id;
                bool bfg = entities_[i].is_bfg_ball;
                double bfg_y = entities_[i].bfg_yaw;
                std::string epref = entities_[i].explosion_prefix;
                std::string eframes = entities_[i].explosion_frames;
                bool ecenter = entities_[i].explosion_centered;
                entities_[i].alive = false;
                if (bfg) {
                    FireBfgTracers(bfg_y);
                }
                if (rad > 0.0 && sdmg > 0) {
                    PlaySpatial(SfxId::RocketExplode, ex, ey, 0.98f);
                    size_t orig_count = entities_.size();
                    for (size_t k = 0; k < orig_count; ++k) {
                        if (k == i || !entities_[k].alive || !entities_[k].solid ||
                            entities_[k].kind == EntityKind::Prop) continue;
                        double d = std::hypot(entities_[k].x - ex, entities_[k].y - ey);
                        if (d < rad) {
                            DamageEntity(entities_[k], static_cast<int>((1.0 - d / rad) * sdmg), oid, from_pl);
                        }
                    }
                    double dp = std::hypot(player_.x - ex, player_.y - ey);
                    if (dp < rad) {
                        double scale = from_pl ? 0.65 : 0.5;
                        DamagePlayer(static_cast<int>((1.0 - dp / rad) * (sdmg * scale)), "", true, ex, ey);
                    }
                }
                if (!epref.empty() && !eframes.empty()) {
                    SpawnEffect(ex, ey, ez, epref, eframes, 4, "FIREBALL",
                                (rad > 0.0) ? 1.0 : 0.85, ecenter);
                } else if (rad > 0.0) {
                    SpawnEffect(ex, ey, ez, "MISL", "BCD", 4, "FIREBALL", 1.0, true);
                }
            };

            // Check wall hit
            bool hit_wall = false;
            for (const auto& ld : map_.linedefs) {
                if (ld.v1 < 0 || ld.v2 < 0) continue;
                bool blocking = (ld.back_side < 0);
                if (!blocking && ld.back_side >= 0) {
                    int bs = map_.sidedefs[ld.back_side].sector;
                    if (bs >= 0 && map_.sectors[bs].ceil_height <= map_.sectors[bs].floor_height + 4.0) {
                        blocking = true;
                    }
                }
                if (!blocking) continue;
                Vec2 a{map_.vertices[ld.v1].x, map_.vertices[ld.v1].y};
                Vec2 b{map_.vertices[ld.v2].x, map_.vertices[ld.v2].y};
                if (DistancePointToSegment({e.x, e.y}, a, b) < e.radius + 2.0) {
                    hit_wall = true;
                    break;
                }
            }
            if (hit_wall) { detonate(); continue; }

            if (e.from_player) {
                size_t orig_count = entities_.size();
                for (size_t k = 0; k < orig_count; ++k) {
                    if (k == i || !entities_[k].alive || !entities_[k].solid ||
                        entities_[k].kind == EntityKind::Prop) continue;
                    if (std::hypot(entities_[k].x - entities_[i].x,
                                   entities_[k].y - entities_[i].y) <
                        entities_[k].radius + entities_[i].radius) {
                        DamageEntity(entities_[k], entities_[i].damage, 0, true);
                        detonate();
                        break;
                    }
                }
            } else {
                if (std::hypot(player_.x - e.x, player_.y - e.y) < kPlayerRadius + e.radius) {
                    DamagePlayer(e.damage, "", true, e.x, e.y);
                    detonate();
                } else {
                    // Enemy projectiles can hit OTHER enemies to spark classic DOOM infighting
                    size_t orig_count = entities_.size();
                    for (size_t k = 0; k < orig_count; ++k) {
                        if (k == i || !entities_[k].alive || !entities_[k].solid ||
                            entities_[k].kind != EntityKind::Enemy ||
                            entities_[k].id == entities_[i].owner_id) continue;
                        if (std::hypot(entities_[k].x - entities_[i].x,
                                       entities_[k].y - entities_[i].y) <
                            entities_[k].radius + entities_[i].radius) {
                            DamageEntity(entities_[k], entities_[i].damage, entities_[i].owner_id, false);
                            detonate();
                            break;
                        }
                    }
                }
            }
            continue;
        }

        if (e.kind == EntityKind::Barrel) {
            // Animate bubbling green sludge top (BAR1A0 <-> BAR1B0)
            if (!map_.is_procedural && !e.sprite_prefix.empty()) {
                e.sprite_frame = ((tick_count_ / 12) % 2 == 0) ? 'A' : 'B';
            }
            UpdateEntityVertical(e, i, false);
            continue;
        }

        if (e.kind == EntityKind::Enemy) {
            ++e.anim_tics;
            if (e.anim_state == AnimState::Dying) {
                UpdateEntityVertical(e, i, false);
                int step = e.anim_tics / 5;
                static const char kDeathFrames[] = {'H', 'I', 'J', 'K', 'L'};
                if (step >= 4) {
                    e.sprite_frame = 'L';
                    e.anim_state = AnimState::Dead;
                } else {
                    e.sprite_frame = kDeathFrames[step];
                }
                continue;
            }
            if (e.anim_state == AnimState::Dead) {
                UpdateEntityVertical(e, i, false);
                // Nightmare! enemy respawning at original placement with teleport fog
                if (GetSkillParams(config_.skill).respawn_enemies && e.respawn_timer >= 0) {
                    if (--e.respawn_timer <= 0) {
                        double sx = e.spawn_x, sy = e.spawn_y, sz = e.spawn_z, syaw = e.spawn_yaw;
                        double dist_p = std::hypot(player_.x - sx, player_.y - sy);
                        if (dist_p > kPlayerRadius + e.radius + 12.0) {
                            e.x = sx;
                            e.y = sy;
                            e.z = sz;
                            e.vz = 0.0;
                            e.yaw = syaw;
                            e.hp = e.max_hp;
                            e.solid = true;
                            e.alerted = false;
                            e.rotatable = !map_.is_procedural;
                            e.anim_state = AnimState::Idle;
                            e.anim_tics = 0;
                            e.pain_tics = 0;
                            e.landing_tics = 0;
                            e.attack_cooldown = 0;
                            e.sprite_frame = 'A';
                            e.respawn_timer = -1;
                            PlaySpatial(SfxId::Teleport, sx, sy, 0.8f);
                            SpawnEffect(sx, sy, sz, "TFOG", "ABCDEF", 4, "PLASMA", 1.0, false);
                        } else {
                            // Player standing on spawn spot — retry shortly
                            e.respawn_timer = 35;
                        }
                    }
                }
                continue;
            }

            bool flying = (e.archetype == EnemyArchetype::Cacodemon ||
                           e.archetype == EnemyArchetype::LostSoul ||
                           e.archetype == EnemyArchetype::PainElemental);
            if (e.archetype == EnemyArchetype::CommanderKeen ||
                e.archetype == EnemyArchetype::RomeroHead) {
                e.sprite_frame = 'A';
                continue;
            }
            // Arch-Vile periodically resurrects nearby fallen monsters
            if (e.archetype == EnemyArchetype::ArchVile && (e.anim_tics % 140) == 0) {
                double ex_v = e.x, ey_v = e.y;
                bool raised = false;
                double rx = 0.0, ry = 0.0, rz = 0.0;
                for (auto& c : entities_) {
                    if (!c.alive || c.kind != EntityKind::Enemy || c.anim_state != AnimState::Dead) continue;
                    if (c.archetype == EnemyArchetype::ArchVile ||
                        c.archetype == EnemyArchetype::Cyberdemon ||
                        c.archetype == EnemyArchetype::SpiderMastermind ||
                        c.archetype == EnemyArchetype::CommanderKeen ||
                        c.archetype == EnemyArchetype::RomeroHead) continue;
                    if (std::hypot(c.x - ex_v, c.y - ey_v) <= 140.0) {
                        c.hp = c.max_hp;
                        c.solid = true;
                        c.alerted = true;
                        c.anim_state = AnimState::Idle;
                        c.anim_tics = 0;
                        c.sprite_frame = 'A';
                        c.rotatable = !map_.is_procedural;
                        c.respawn_timer = -1;
                        rx = c.x; ry = c.y; rz = c.z;
                        raised = true;
                        break;
                    }
                }
                if (raised) {
                    PlaySpatial(SfxId::Teleport, rx, ry, 0.8f);
                    SpawnEffect(rx, ry, rz, "TFOG", "ABCDEF", 4, "PLASMA", 1.0, false);
                    continue; // entities_ may have reallocated
                }
            }
            // Infighting target resolution: chase enemy target_id if still alive, else player
            double tgt_x = player_.x, tgt_y = player_.y;
            int tgt_idx = -1;
            if (e.target_id > 0) {
                for (size_t k = 0; k < entities_.size(); ++k) {
                    if (entities_[k].alive && entities_[k].id == e.target_id &&
                        entities_[k].anim_state != AnimState::Dying &&
                        entities_[k].anim_state != AnimState::Dead) {
                        tgt_x = entities_[k].x;
                        tgt_y = entities_[k].y;
                        tgt_idx = static_cast<int>(k);
                        break;
                    }
                }
                if (tgt_idx < 0) e.target_id = 0;
            }
            Vec2 to_p{tgt_x - e.x, tgt_y - e.y};
            double dist = to_p.Length();
            const SkillParams sk = GetSkillParams(config_.skill);
            bool los = (dist < (sk.fast_monsters ? 920.0 : 760.0)) &&
                       HasLineOfSight(e.x, e.y, tgt_x, tgt_y);
            if (los && !e.alerted) {
                e.alerted = true;
                // Stagger initial reaction across enemies so rooms don't fire simultaneously
                e.attack_cooldown = std::max(e.attack_cooldown,
                                             sk.reaction_tics + static_cast<int>((e.id * 7 + tick_count_) % 18));
            }
            if (!e.alerted) {
                UpdateEntityVertical(e, i, flying);
                e.sprite_frame = 'A';
                continue;
            }

            // Face player & chase with skill-scaled movement + subtle flanking zig-zag
            e.yaw = std::atan2(to_p.y, to_p.x);
            bool melee_only = (e.archetype == EnemyArchetype::Demon || e.archetype == EnemyArchetype::LostSoul);
            double desired_range = melee_only ? 44.0
                                 : (e.archetype == EnemyArchetype::Trooper ||
                                    e.archetype == EnemyArchetype::SpiderMastermind) ? 160.0 : 130.0;
            double base_speed = (e.archetype == EnemyArchetype::Demon) ? 3.8
                              : (e.archetype == EnemyArchetype::LostSoul) ? 2.6
                              : (e.archetype == EnemyArchetype::Cyberdemon) ? 2.6
                              : (e.archetype == EnemyArchetype::Baron) ? 2.3
                              : (e.archetype == EnemyArchetype::Cacodemon) ? 2.1 : 1.9;
            double speed = base_speed * sk.enemy_speed;

            bool moving = false;
            if (dist > desired_range) {
                Vec2 dir = to_p.Normalized();
                // Classic DOOM flanking weave (alternates every ~45 tics, stronger on higher skills)
                double strafe_sign = (((tick_count_ / 45 + static_cast<int>(i)) % 2) == 0) ? 1.0 : -1.0;
                double strafe_weight = sk.fast_monsters ? 0.35 : 0.22;
                Vec2 perp{-dir.y * strafe_sign, dir.x * strafe_sign};
                Vec2 steer = (dir + perp * strafe_weight).Normalized();

                // Soft separation from nearby monsters so enemies don't stack into one spot
                for (size_t k = 0; k < entities_.size(); ++k) {
                    if (k == i || !entities_[k].alive || entities_[k].kind != EntityKind::Enemy ||
                        !entities_[k].solid) continue;
                    Vec2 sep{e.x - entities_[k].x, e.y - entities_[k].y};
                    double d2 = sep.LengthSq();
                    double min_sep = e.radius + entities_[k].radius;
                    if (d2 > 0.1 && d2 < min_sep * min_sep) {
                        double d = std::sqrt(d2);
                        steer += sep * ((min_sep - d) / (min_sep * d) * 0.8);
                    }
                }
                if (steer.LengthSq() > 1e-6) steer = steer.Normalized();
                MoveWithCollision(e.x, e.y, e.z, e.radius, steer.x * speed, steer.y * speed, false);
                moving = true;
            }
            UpdateEntityVertical(e, i, flying);
            int cur_sec = map_.PointInSector(e.x, e.y);
            double cur_fz = (cur_sec >= 0 && static_cast<size_t>(cur_sec) < map_.sectors.size())
                                ? map_.sectors[cur_sec].floor_height
                                : e.z;
            bool airborne = !flying && (e.z > cur_fz + 4.0);

            // Update animation state & frame (faster walk cycle on higher skills)
            int walk_div = std::max(3, static_cast<int>(std::round(6.0 / sk.enemy_speed)));
            if (e.pain_tics > 0) {
                e.anim_state = AnimState::Pain;
                e.sprite_frame = 'G';
            } else if (e.attack_cooldown > static_cast<int>(30 * sk.cooldown_mult)) {
                e.anim_state = AnimState::Attack;
                e.sprite_frame = (e.attack_cooldown > static_cast<int>(36 * sk.cooldown_mult)) ? 'F' : 'E';
            } else if (airborne) {
                // Hold active stride posture while dropping between levels instead of running flat in mid-air
                e.anim_state = AnimState::Walk;
                e.sprite_frame = 'B';
            } else if (e.landing_tics > 0) {
                // Brief planted landing settle frame after a noticeable fall
                e.anim_state = AnimState::Walk;
                e.sprite_frame = 'D';
            } else if (moving) {
                e.anim_state = AnimState::Walk;
                static const char kWalk[] = {'A', 'B', 'C', 'D'};
                e.sprite_frame = kWalk[(e.anim_tics / walk_div) % 4];
            } else {
                e.anim_state = AnimState::Idle;
                e.sprite_frame = 'A';
            }

            // Attack player if in sight (vanilla-paced cooldowns & distance-scaled accuracy)
            if (los && e.attack_cooldown <= 0 && e.pain_tics <= 0) {
                static uint32_t erng = 0x51F7D2A3u;
                // Classic DOOM P_CheckMissileRange: farther enemies sometimes keep advancing
                if (!melee_only && dist > 280.0 && (GameRng(erng) % 100) < 35) {
                    e.attack_cooldown = 16;
                } else {
                double aim = std::atan2(to_p.y, to_p.x);
                auto scale_cd = [&](int base_cd) {
                    return std::max(8, static_cast<int>(std::round(base_cd * sk.cooldown_mult)));
                };
                auto hitscan_hits = [&]() -> bool {
                    double miss = Clamp(0.32 + dist / 1400.0, 0.30, 0.80);
                    if (player_.invis_tics > 0) miss = std::min(0.92, miss + 0.25);
                    return (GameRng(erng) % 100) / 100.0 >= miss;
                };
                switch (e.archetype) {
                    case EnemyArchetype::Trooper:
                    case EnemyArchetype::WolfSS: {
                        PlaySpatial(SfxId::Pistol, e.x, e.y, 0.65f);
                        if (hitscan_hits()) {
                            DamagePlayer(e.archetype == EnemyArchetype::WolfSS ? 7 : 5, "", true, e.x, e.y);
                        }
                        e.attack_cooldown = scale_cd(e.archetype == EnemyArchetype::WolfSS ? 40 : 62);
                        break;
                    }
                    case EnemyArchetype::HellKnight: {
                        PlaySpatial(SfxId::EnemyFire, e.x, e.y, 0.85f);
                        double ex = e.x, ey = e.y, ez = e.z;
                        uint32_t eid = e.id;
                        e.attack_cooldown = scale_cd(66);
                        std::string fb_spr = (!map_.is_procedural && assets_.FindSprite("BAL7A0")) ? "BAL7A0" : "FIREBALL";
                        SpawnProjectile(ex, ey, ez + 34.0, aim, 11.0 * sk.proj_speed, 16, false, fb_spr, 1.05,
                                        0.0, 0, "BAL7", "CDE", true);
                        entities_.back().owner_id = eid;
                        break;
                    }
                    case EnemyArchetype::Arachnotron: {
                        PlaySpatial(SfxId::Plasma, e.x, e.y, 0.72f);
                        double ex = e.x, ey = e.y, ez = e.z;
                        uint32_t eid = e.id;
                        e.attack_cooldown = scale_cd(26);
                        std::string pspr = (!map_.is_procedural && assets_.FindSprite("APLSA0")) ? "APLSA0" : "PLASMA";
                        SpawnProjectile(ex, ey, ez + 22.0, aim, 13.0 * sk.proj_speed, 10, false, pspr, 0.9);
                        entities_.back().owner_id = eid;
                        break;
                    }
                    case EnemyArchetype::Mancubus: {
                        PlaySpatial(SfxId::EnemyFire, e.x, e.y, 0.92f);
                        double ex = e.x, ey = e.y, ez = e.z;
                        uint32_t eid = e.id;
                        e.attack_cooldown = scale_cd(74);
                        std::string fspr = (!map_.is_procedural && assets_.FindSprite("MANFA1")) ? "MANFA1" : "FIREBALL";
                        SpawnProjectile(ex, ey, ez + 32.0, aim - 0.14, 10.5 * sk.proj_speed, 16, false, fspr, 1.05,
                                        0.0, 0, "MISL", "BCD", true);
                        entities_.back().owner_id = eid;
                        SpawnProjectile(ex, ey, ez + 32.0, aim + 0.14, 10.5 * sk.proj_speed, 16, false, fspr, 1.05,
                                        0.0, 0, "MISL", "BCD", true);
                        entities_.back().owner_id = eid;
                        break;
                    }
                    case EnemyArchetype::Revenant: {
                        if (dist <= 62.0) {
                            PlaySpatial(SfxId::Punch, e.x, e.y, 0.8f);
                            DamagePlayer(16, "", true, e.x, e.y);
                            e.attack_cooldown = scale_cd(40);
                        } else {
                            PlaySpatial(SfxId::RocketLaunch, e.x, e.y, 0.82f);
                            double ex = e.x, ey = e.y, ez = e.z;
                            uint32_t eid = e.id;
                            e.attack_cooldown = scale_cd(64);
                            std::string rspr = (!map_.is_procedural && assets_.FindSprite("FATBA1")) ? "FATBA1" : "FIREBALL";
                            SpawnProjectile(ex, ey, ez + 36.0, aim, 10.5 * sk.proj_speed, 18, false, rspr, 1.0,
                                            0.0, 0, "MISL", "BCD", true);
                            entities_.back().homing = true;
                            entities_.back().owner_id = eid;
                        }
                        break;
                    }
                    case EnemyArchetype::PainElemental: {
                        PlaySpatial(SfxId::EnemyFire, e.x, e.y, 0.8f);
                        e.attack_cooldown = scale_cd(95);
                        int souls = 0;
                        for (const auto& o : entities_) {
                            if (o.alive && o.archetype == EnemyArchetype::LostSoul) ++souls;
                        }
                        if (souls < 20) {
                            Entity s;
                            s.id = next_entity_id_++;
                            s.kind = EntityKind::Enemy;
                            s.archetype = EnemyArchetype::LostSoul;
                            s.x = e.x + std::cos(aim) * (e.radius + 18.0);
                            s.y = e.y + std::sin(aim) * (e.radius + 18.0);
                            s.z = e.z + 8.0; s.yaw = aim;
                            s.radius = 16.0; s.height = 42.0;
                            s.hp = s.max_hp = 50;
                            s.solid = true; s.alerted = true; s.fullbright = true;
                            s.scale = 0.95;
                            s.sprite_prefix = "SKUL";
                            s.sprite_frame = 'A';
                            s.rotatable = !map_.is_procedural;
                            s.sprite = (!map_.is_procedural && assets_.FindSprite("SKULA1")) ? "SKULA1" : "FIREBALL";
                            entities_.push_back(s);
                        }
                        break;
                    }
                    case EnemyArchetype::ArchVile: {
                        PlaySpatial(SfxId::RocketExplode, e.x, e.y, 0.9f);
                        DamagePlayer(20, "ARCH-VILE FLAME!", true, e.x, e.y);
                        SpawnEffect(player_.x, player_.y, player_.z, "FIRE", "ABCDEFGH", 3, "FIREBALL", 1.1, false);
                        e.attack_cooldown = scale_cd(120);
                        break;
                    }
                    case EnemyArchetype::Imp: {
                        PlaySpatial(SfxId::EnemyFire, e.x, e.y, 0.72f);
                        double ex = e.x, ey = e.y, ez = e.z;
                        uint32_t eid = e.id;
                        e.attack_cooldown = scale_cd(72);
                        std::string fb_spr = (!map_.is_procedural && assets_.FindSprite("BAL1A0")) ? "BAL1A0" : "FIREBALL";
                        SpawnProjectile(ex, ey, ez + 30.0, aim, 9.5 * sk.proj_speed, 10, false, fb_spr, 0.95,
                                        0.0, 0, "BAL1", "CDE", true);
                        entities_.back().owner_id = eid;
                        break;
                    }
                    case EnemyArchetype::Demon:
                    case EnemyArchetype::LostSoul:
                        if (dist <= 62.0) {
                            PlaySpatial(SfxId::Punch, e.x, e.y, 0.75f);
                            DamagePlayer(e.archetype == EnemyArchetype::Demon ? 12 : 8, "", true, e.x, e.y);
                            e.attack_cooldown = scale_cd(42);
                        }
                        break;
                    case EnemyArchetype::Cacodemon: {
                        PlaySpatial(SfxId::EnemyFire, e.x, e.y, 0.8f);
                        double ex = e.x, ey = e.y, ez = e.z;
                        uint32_t eid = e.id;
                        e.attack_cooldown = scale_cd(68);
                        std::string fb_spr = (!map_.is_procedural && assets_.FindSprite("BAL2A0")) ? "BAL2A0" : "FIREBALL";
                        SpawnProjectile(ex, ey, ez + 24.0, aim, 10.0 * sk.proj_speed, 15, false, fb_spr, 1.0,
                                        0.0, 0, "BAL2", "CDE", true);
                        entities_.back().owner_id = eid;
                        break;
                    }
                    case EnemyArchetype::Baron: {
                        PlaySpatial(SfxId::EnemyFire, e.x, e.y, 0.9f);
                        double ex = e.x, ey = e.y, ez = e.z;
                        uint32_t eid = e.id;
                        e.attack_cooldown = scale_cd(62);
                        std::string fb_spr = (!map_.is_procedural && assets_.FindSprite("BAL7A0")) ? "BAL7A0" : "FIREBALL";
                        SpawnProjectile(ex, ey, ez + 36.0, aim, 11.0 * sk.proj_speed, 18, false, fb_spr, 1.15,
                                        0.0, 0, "BAL7", "CDE", true);
                        entities_.back().owner_id = eid;
                        break;
                    }
                    case EnemyArchetype::Cyberdemon: {
                        PlaySpatial(SfxId::RocketLaunch, e.x, e.y, 0.98f);
                        double ex = e.x, ey = e.y, ez = e.z;
                        uint32_t eid = e.id;
                        e.attack_cooldown = scale_cd(56);
                        std::string rspr = (!map_.is_procedural && assets_.FindSprite("MISLA1")) ? "MISLA1" : "FIREBALL";
                        SpawnProjectile(ex, ey, ez + 44.0, aim, 14.0 * sk.proj_speed, 30, false, rspr, 1.1,
                                        110.0, 40, "MISL", "BCD", true);
                        entities_.back().owner_id = eid;
                        break;
                    }
                    case EnemyArchetype::SpiderMastermind:
                        PlaySpatial(SfxId::Shotgun, e.x, e.y, 0.72f);
                        if (hitscan_hits()) {
                            DamagePlayer(6, "", true, e.x, e.y);
                        }
                        e.attack_cooldown = scale_cd(22);
                        break;
                    default: break;
                }
                }
            }
        }
    }

    // Prune dead entities
    entities_.erase(std::remove_if(entities_.begin(), entities_.end(),
                                   [](const Entity& e) { return !e.alive; }),
                    entities_.end());
}

void GameEngine::PrintConsole(const std::string& line) {
    console_log_.push_back(line);
    if (console_log_.size() > 64) {
        console_log_.erase(console_log_.begin(), console_log_.begin() + (console_log_.size() - 64));
    }
}

void GameEngine::HandleConsoleInput(const InputState& input) {
    if (input.console_pressed) {
        console_open_ = !console_open_;
        if (console_open_) {
            console_history_idx_ = static_cast<int>(console_history_.size());
        }
        mixer_.Play(SfxId::SwitchOn, 0.45f);
        return;
    }
    if (!console_open_) return;

    if (!input.console_text.empty()) {
        for (char c : input.console_text) {
            if (console_input_.size() < 46) {
                console_input_.push_back(c);
            }
        }
    }
    if (input.backspace_pressed && !console_input_.empty()) {
        console_input_.pop_back();
    }
    if (input.up_pressed && !console_history_.empty()) {
        if (console_history_idx_ > 0) --console_history_idx_;
        console_input_ = console_history_[console_history_idx_];
    }
    if (input.down_pressed && !console_history_.empty()) {
        if (console_history_idx_ + 1 < static_cast<int>(console_history_.size())) {
            ++console_history_idx_;
            console_input_ = console_history_[console_history_idx_];
        } else {
            console_history_idx_ = static_cast<int>(console_history_.size());
            console_input_.clear();
        }
    }
    if (input.confirm_pressed) {
        std::string cmd = console_input_;
        console_input_.clear();
        if (!cmd.empty()) {
            if (console_history_.empty() || console_history_.back() != cmd) {
                console_history_.push_back(cmd);
                if (console_history_.size() > 32) console_history_.erase(console_history_.begin());
            }
            console_history_idx_ = static_cast<int>(console_history_.size());
            PrintConsole("> " + cmd);
            ExecuteConsoleCommand(cmd);
        }
    }
}

void GameEngine::ExecuteConsoleCommand(const std::string& raw_cmd) {
    auto upper = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        return s;
    };

    std::istringstream iss(raw_cmd);
    std::string cmd, arg;
    iss >> cmd >> arg;
    cmd = upper(cmd);
    std::string arg_u = upper(arg);
    if (cmd.empty()) return;

    const SkillParams sk = GetSkillParams(config_.skill);
    auto check_cheat_allowed = [&]() -> bool {
        if (sk.cheats_restricted) {
            PrintConsole("CHEATS DISABLED IN NIGHTMARE!");
            mixer_.Play(SfxId::PlayerHurt, 0.45f);
            return false;
        }
        return true;
    };

    if (cmd == "HELP" || cmd == "?") {
        PrintConsole("COMMANDS: GOD, NOCLIP, GIVE <ITEM>, KILL");
        PrintConsole("  MAP <E1M1..>, NEXT, RESTART, SKILL <1-5>");
        PrintConsole("  AUTOMAP/IDDT, POS, STATS, FPS <0|1>");
        PrintConsole("  CROSSHAIR <0|1>, VOLUME/MUSIC <0-100>");
        PrintConsole("  MUSICENG <OPL2|WAVETABLE|CHIPTUNE>");
        PrintConsole("  GAMMA <0.5-2.5>, BRIGHTNESS <-50..50>");
        PrintConsole("  MUTE <0|1>, SAVE [NAME], LOAD [NAME], MENU, QUIT");
        PrintConsole("GIVE: ALL, WEAPONS, AMMO, KEYS, HEALTH, ARMOR");
        PrintConsole("  SOULSPHERE, BACKPACK, SHOTGUN, CHAINGUN,");
        PrintConsole("  ROCKET, PLASMA, BFG, CHAINSAW, *KEY");
        return;
    }
    if (cmd == "CLEAR") {
        console_log_.clear();
        return;
    }
    if (cmd == "SAVE") {
        SaveGame(arg.empty() ? "quick" : arg);
        return;
    }
    if (cmd == "LOAD") {
        LoadGame(arg.empty() ? "quick" : arg);
        return;
    }
    if (cmd == "QUIT" || cmd == "EXIT") {
        should_quit_ = true;
        return;
    }
    if (cmd == "MENU" || cmd == "TITLE") {
        ReturnToMainMenu();
        mixer_.Play(SfxId::SwitchOn, 0.6f);
        return;
    }
    if (cmd == "POS") {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "X=%.1f Y=%.1f Z=%.1f YAW=%.0f SEC=%d",
                      player_.x, player_.y, player_.z, player_.yaw * (180.0 / kPi), player_.sector);
        PrintConsole(buf);
        return;
    }
    if (cmd == "STAT" || cmd == "STATS") {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "MAP=%s HP=%d AR=%d ENEMIES=%d/%d",
                      map_.name.c_str(), player_.health, player_.armor,
                      EnemiesRemaining(), total_enemies_);
        PrintConsole(buf);
        PrintConsole(std::string("SKILL=") + sk.name +
                     " MUSIC=" + (mixer_.CurrentMusic().empty() ? "NONE" : mixer_.CurrentMusic()));
        PrintConsole(std::string("MUSICENG=") + mixer_.MusicEngineName());
        return;
    }
    if (cmd == "GAMMA") {
        if (arg.empty()) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "GAMMA: %.1f (0.5-2.5)", config_.gamma);
            PrintConsole(buf);
            return;
        }
        float val = std::strtof(arg.c_str(), nullptr);
        config_.gamma = Clamp(std::round(val * 10.0f) / 10.0f, 0.5f, 2.5f);
        char buf[32];
        std::snprintf(buf, sizeof(buf), "GAMMA SET TO %.1f", config_.gamma);
        PrintConsole(buf);
        return;
    }
    if (cmd == "BRIGHTNESS" || cmd == "BRIGHT") {
        if (arg.empty()) {
            int pct = static_cast<int>(std::round(config_.brightness * 100.0f));
            PrintConsole("BRIGHTNESS: " + std::to_string(pct) + "% (-50..50)");
            return;
        }
        int pct = Clamp(std::atoi(arg.c_str()), -50, 50);
        config_.brightness = static_cast<float>(pct) / 100.0f;
        PrintConsole("BRIGHTNESS SET TO " + std::to_string(pct) + "%");
        return;
    }
    if (cmd == "MUSICENG" || cmd == "MUSICENGINE") {
        if (arg_u.empty()) {
            PrintConsole(std::string("MUSIC ENGINE: ") + mixer_.MusicEngineName() +
                         " (OPL2|WAVETABLE|CHIPTUNE)");
            return;
        }
        if (auto kind = ParseMusicEngineName(arg_u)) {
            config_.music_engine = static_cast<int>(*kind);
            mixer_.SetMusicEngine(*kind);
            PrintConsole(std::string("MUSIC ENGINE SET TO ") + mixer_.MusicEngineName());
            mixer_.Play(SfxId::SwitchOn, 0.6f);
        } else {
            PrintConsole("USAGE: MUSICENG <OPL2|WAVETABLE|CHIPTUNE>");
        }
        return;
    }
    if (cmd == "AUTOMAP" || cmd == "IDDT") {
        automap_reveal_all_ = !automap_reveal_all_;
        PrintConsole(automap_reveal_all_ ? "AUTOMAP REVEAL: ON" : "AUTOMAP REVEAL: OFF");
        mixer_.Play(SfxId::SwitchOn, 0.6f);
        return;
    }
    if (cmd == "GOD" || cmd == "IDDQD") {
        if (!check_cheat_allowed()) return;
        player_.god_mode = !player_.god_mode;
        if (player_.god_mode) player_.health = 100;
        PrintConsole(player_.god_mode ? "GOD MODE: ON" : "GOD MODE: OFF");
        ShowMessage(player_.god_mode ? "DEGREELESSNESS MODE ON" : "DEGREELESSNESS MODE OFF", 90);
        mixer_.Play(SfxId::PowerUp, 0.7f);
        return;
    }
    if (cmd == "NOCLIP" || cmd == "IDCLIP" || cmd == "IDSPISPOPD") {
        if (!check_cheat_allowed()) return;
        player_.noclip = !player_.noclip;
        PrintConsole(player_.noclip ? "NOCLIP: ON" : "NOCLIP: OFF");
        ShowMessage(player_.noclip ? "NO CLIPPING MODE ON" : "NO CLIPPING MODE OFF", 90);
        mixer_.Play(SfxId::SwitchOn, 0.6f);
        return;
    }
    if (cmd == "KILL") {
        if (!check_cheat_allowed()) return;
        int killed = 0;
        size_t orig = entities_.size();
        for (size_t i = 0; i < orig; ++i) {
            if (entities_[i].alive && entities_[i].kind == EntityKind::Enemy &&
                entities_[i].anim_state != AnimState::Dying &&
                entities_[i].anim_state != AnimState::Dead) {
                DamageEntity(entities_[i], 99999);
                ++killed;
            }
        }
        PrintConsole("KILLED " + std::to_string(killed) + " ENEMIES");
        return;
    }
    if (cmd == "GIVE" || cmd == "IDKFA" || cmd == "IDFA") {
        if (!check_cheat_allowed()) return;
        if (cmd == "IDKFA") arg_u = "ALL";
        else if (cmd == "IDFA") arg_u = "FA";
        if (arg_u.empty()) {
            PrintConsole("USAGE: GIVE <ALL|WEAPONS|AMMO|KEYS|HEALTH|...>");
            return;
        }
        if (arg_u == "ALL" || arg_u == "FA") {
            for (int i = 0; i < static_cast<int>(player_.has_weapon.size()); ++i) player_.has_weapon[i] = true;
            player_.bullets = player_.max_bullets;
            player_.shells = player_.max_shells;
            player_.rockets = player_.max_rockets;
            player_.cells = player_.max_cells;
            player_.armor = 200;
            if (arg_u == "ALL") {
                player_.has_blue_key = true;
                player_.has_yellow_key = true;
                player_.has_red_key = true;
                PrintConsole("GAVE ALL WEAPONS, AMMO, ARMOR & KEYS");
            } else {
                PrintConsole("GAVE ALL WEAPONS, AMMO & ARMOR");
            }
            mixer_.Play(SfxId::PowerUp, 0.75f);
            return;
        }
        if (arg_u == "WEAPONS") {
            for (int i = 0; i < static_cast<int>(player_.has_weapon.size()); ++i) player_.has_weapon[i] = true;
            PrintConsole("GAVE ALL WEAPONS");
            mixer_.Play(SfxId::Pickup, 0.7f);
            return;
        }
        if (arg_u == "AMMO") {
            player_.bullets = player_.max_bullets;
            player_.shells = player_.max_shells;
            player_.rockets = player_.max_rockets;
            player_.cells = player_.max_cells;
            PrintConsole("GAVE MAX AMMO");
            mixer_.Play(SfxId::Pickup, 0.7f);
            return;
        }
        if (arg_u == "KEYS") {
            player_.has_blue_key = player_.has_yellow_key = player_.has_red_key = true;
            PrintConsole("GAVE ALL KEYS");
            mixer_.Play(SfxId::Pickup, 0.7f);
            return;
        }
        if (arg_u == "HEALTH") {
            player_.health = std::max(player_.health, 100);
            PrintConsole("HEALTH SET TO " + std::to_string(player_.health));
            mixer_.Play(SfxId::Pickup, 0.7f);
            return;
        }
        if (arg_u == "SOULSPHERE" || arg_u == "MEGA") {
            player_.health = 200;
            if (arg_u == "MEGA") player_.armor = 200;
            PrintConsole(arg_u == "MEGA" ? "GAVE MEGASPHERE!" : "GAVE SOULSPHERE!");
            mixer_.Play(SfxId::PowerUp, 0.8f);
            return;
        }
        if (arg_u == "ARMOR") {
            player_.armor = 200;
            PrintConsole("ARMOR SET TO 200");
            mixer_.Play(SfxId::Pickup, 0.7f);
            return;
        }
        if (arg_u == "BACKPACK") {
            if (!player_.has_backpack) {
                player_.has_backpack = true;
                player_.max_bullets *= 2;
                player_.max_shells *= 2;
                player_.max_rockets *= 2;
                player_.max_cells *= 2;
            }
            PrintConsole("GAVE BACKPACK (2X AMMO CAPS)");
            mixer_.Play(SfxId::Pickup, 0.7f);
            return;
        }
        if (arg_u == "BLUEKEY") { player_.has_blue_key = true; PrintConsole("GAVE BLUE KEY"); return; }
        if (arg_u == "YELLOWKEY") { player_.has_yellow_key = true; PrintConsole("GAVE YELLOW KEY"); return; }
        if (arg_u == "REDKEY") { player_.has_red_key = true; PrintConsole("GAVE RED KEY"); return; }
        if (arg_u == "CHAINSAW") { player_.has_weapon[7] = true; RequestWeaponSwitch(WeaponType::Chainsaw); PrintConsole("GAVE CHAINSAW"); return; }
        if (arg_u == "PISTOL") { player_.has_weapon[1] = true; RequestWeaponSwitch(WeaponType::Pistol); PrintConsole("GAVE PISTOL"); return; }
        if (arg_u == "SHOTGUN") { player_.has_weapon[2] = true; player_.shells = std::min(player_.max_shells, player_.shells + 8); RequestWeaponSwitch(WeaponType::Shotgun); PrintConsole("GAVE SHOTGUN"); return; }
        if (arg_u == "SSG" || arg_u == "SUPERSHOTGUN") { player_.has_weapon[8] = true; player_.shells = std::min(player_.max_shells, player_.shells + 8); RequestWeaponSwitch(WeaponType::SuperShotgun); PrintConsole("GAVE SUPER SHOTGUN"); return; }
        if (arg_u == "CHAINGUN") { player_.has_weapon[3] = true; player_.bullets = std::min(player_.max_bullets, player_.bullets + 20); RequestWeaponSwitch(WeaponType::Chaingun); PrintConsole("GAVE CHAINGUN"); return; }
        if (arg_u == "ROCKET" || arg_u == "ROCKETLAUNCHER") { player_.has_weapon[4] = true; player_.rockets = std::min(player_.max_rockets, player_.rockets + 5); RequestWeaponSwitch(WeaponType::RocketLauncher); PrintConsole("GAVE ROCKET LAUNCHER"); return; }
        if (arg_u == "PLASMA" || arg_u == "PLASMARIFLE") { player_.has_weapon[5] = true; player_.cells = std::min(player_.max_cells, player_.cells + 40); RequestWeaponSwitch(WeaponType::Plasma); PrintConsole("GAVE PLASMA RIFLE"); return; }
        if (arg_u == "BFG" || arg_u == "BFG9000") { player_.has_weapon[6] = true; player_.cells = std::min(player_.max_cells, player_.cells + 40); RequestWeaponSwitch(WeaponType::BFG); PrintConsole("GAVE BFG9000"); return; }
        PrintConsole("UNKNOWN ITEM: " + arg_u);
        return;
    }
    if (cmd == "MAP" || cmd == "IDCLEV") {
        if (arg_u.empty()) {
            PrintConsole("USAGE: MAP <E1M1..E4M9>");
            return;
        }
        if (!wad_.IsLoaded()) {
            PrintConsole("NO WAD LOADED");
            return;
        }
        MapData next_map;
        std::string err;
        if (!MapLoader::LoadFromWad(wad_, arg_u, next_map, &err)) {
            PrintConsole("ERROR: " + err);
            return;
        }
        map_ = std::move(next_map);
        carry_over_player_ = false;
        RestartLevel();
        mode_ = GameMode::Playing;
        PrintConsole("WARPED TO " + map_.name);
        return;
    }
    if (cmd == "NEXT") {
        if (AdvanceToNextLevel()) PrintConsole("LOADED " + map_.name);
        else PrintConsole("RESTARTED " + map_.name);
        return;
    }
    if (cmd == "RESTART") {
        RestartLevel();
        mode_ = GameMode::Playing;
        PrintConsole("RESTARTED " + map_.name);
        return;
    }
    if (cmd == "SKILL") {
        if (arg.empty()) {
            PrintConsole("SKILL " + std::to_string(config_.skill) + ": " + sk.name);
            return;
        }
        int s = Clamp(std::atoi(arg.c_str()), 1, 5);
        config_.skill = s;
        PrintConsole("SKILL SET TO " + std::to_string(s) + ": " + GetSkillParams(s).name);
        return;
    }
    if (cmd == "FPS") {
        config_.show_fps = arg.empty() ? !config_.show_fps : (std::atoi(arg.c_str()) != 0);
        PrintConsole(config_.show_fps ? "FPS: ON" : "FPS: OFF");
        return;
    }
    if (cmd == "CROSSHAIR") {
        config_.show_crosshair = arg.empty() ? !config_.show_crosshair : (std::atoi(arg.c_str()) != 0);
        PrintConsole(config_.show_crosshair ? "CROSSHAIR: ON" : "CROSSHAIR: OFF");
        return;
    }
    if (cmd == "VOLUME") {
        if (!arg.empty()) {
            config_.sfx_volume = Clamp(std::atoi(arg.c_str()) / 100.0f, 0.0f, 1.0f);
            mixer_.SetMasterVolume(config_.sfx_volume);
        }
        PrintConsole("SFX VOLUME: " + std::to_string(static_cast<int>(std::round(config_.sfx_volume * 100))) + "%");
        return;
    }
    if (cmd == "MUSIC") {
        if (!arg.empty()) {
            config_.music_volume = Clamp(std::atoi(arg.c_str()) / 100.0f, 0.0f, 1.0f);
            mixer_.SetMusicVolume(config_.music_volume);
        }
        PrintConsole("MUSIC VOLUME: " + std::to_string(static_cast<int>(std::round(config_.music_volume * 100))) + "%");
        return;
    }
    if (cmd == "MUTE") {
        config_.mute_audio = arg.empty() ? !config_.mute_audio : (std::atoi(arg.c_str()) != 0);
        mixer_.SetMuted(config_.mute_audio);
        PrintConsole(config_.mute_audio ? "AUDIO: MUTED" : "AUDIO: ON");
        return;
    }
    PrintConsole("UNKNOWN COMMAND: " + cmd + " (TRY HELP)");
}

void GameEngine::RenderConsole(Framebuffer& fb) const {
    constexpr int kConsoleH = 112;
    fb.FillRectBlend(0, 0, kScreenWidth, kConsoleH, 8, 12, 8, 0.95f);
    fb.FillRect(0, kConsoleH, kScreenWidth, 2, PackRGBA(225, 185, 55));

    // Recent log lines (bottom-aligned above prompt)
    constexpr int kMaxRows = 9;
    int start = std::max(0, static_cast<int>(console_log_.size()) - kMaxRows);
    int y = 6;
    for (int i = start; i < static_cast<int>(console_log_.size()); ++i) {
        const std::string& line = console_log_[i];
        uint32_t col = (line.rfind("> ", 0) == 0) ? PackRGBA(255, 235, 95)
                     : (line.find("DISABLED") != std::string::npos ||
                        line.find("ERROR") != std::string::npos ||
                        line.find("UNKNOWN") != std::string::npos)
                           ? PackRGBA(255, 85, 70)
                           : PackRGBA(145, 238, 150);
        fb.DrawText(6, y, line, col, 1);
        y += 10;
    }

    // Prompt bar
    fb.FillRect(0, kConsoleH - 13, kScreenWidth, 13, PackRGBA(20, 26, 20));
    std::string cursor = ((tick_count_ / 12) % 2 == 0) ? "_" : "";
    fb.DrawText(6, kConsoleH - 10, "> " + console_input_ + cursor, PackRGBA(255, 245, 130), 1);
}

void GameEngine::Render(Framebuffer& fb, int fps) {
    const int view_h = GetHudViewHeight(config_.hud_size);
    const int hud_top = (config_.hud_size == 3)
                            ? (kScreenHeight - kClassicHudHeight)
                            : view_h;
    // During exit dissolve (Wiping), capture the live exit frame once, then melt it away
    // column-by-column to reveal the intermission summary screen underneath.
    if (mode_ == GameMode::Wiping && wipe_capture_pending_) {
        GameMode saved_mode = mode_;
        mode_ = GameMode::Exiting;
        Render(fb, fps);
        const size_t px_count = static_cast<size_t>(kScreenWidth) * kScreenHeight;
        wipe_src_.assign(fb.Data(), fb.Data() + px_count);
        mode_ = saved_mode;
        wipe_capture_pending_ = false;
    }

    const bool draw_live_world = (mode_ != GameMode::Wiping);
    if (automap_open_ && mode_ == GameMode::Playing) {
        if (config_.hud_size == 3) {
            fb.FillRect(0, hud_top, kScreenWidth, kClassicHudHeight, PackRGBA(6, 10, 6));
        }
        AutomapRenderer::Render(fb, map_, player_, entities_, automap_reveal_all_, hud_top, has_comp_map_);
    } else if (draw_live_world) {
        RenderCamera cam;
        cam.x = player_.x;
        cam.y = player_.y;
        cam.z = player_.z + kPlayerEyeHeight + player_.view_bob;
        cam.yaw = player_.yaw;
        cam.view_height = view_h;
        cam.extra_light = (player_.lightamp_tics > 0) ? 140 : ((player_.muzzle_flash > 0) ? 48 : 0);
        cam.tick_count = tick_count_;

        // Episode-specific sky texture selection (E1->SKY1, E2->SKY2, E3->SKY3, E4->SKY4)
        cam.sky_tex = "SKY1";
        if (map_.name.size() == 4 && map_.name[0] == 'E' && map_.name[2] == 'M') {
            if (map_.name[1] == '2') cam.sky_tex = "SKY2";
            else if (map_.name[1] == '3') cam.sky_tex = "SKY3";
            else if (map_.name[1] == '4') cam.sky_tex = "SKY4";
        } else if (map_.name.size() == 5 && map_.name.rfind("MAP", 0) == 0) {
            int mn = (map_.name[3] - '0') * 10 + (map_.name[4] - '0');
            if (mn >= 21) cam.sky_tex = "SKY3";
            else if (mn >= 12) cam.sky_tex = "SKY2";
        }

        std::vector<RenderSprite> sprites;
        sprites.reserve(entities_.size());
        for (const auto& e : entities_) {
            if (!e.alive) continue;
            RenderSprite rs;
            rs.x = e.x;
            rs.y = e.y;
            rs.z = e.z;
            rs.yaw = e.yaw;
            rs.scale = e.scale;
            if (!map_.is_procedural && !e.sprite_prefix.empty() && e.sprite_frame != '\0') {
                rs.sprite_name = e.sprite_prefix;
                rs.frame = e.sprite_frame;
                rs.rotatable = e.rotatable;
            } else {
                rs.sprite_name = e.sprite;
                rs.frame = '\0';
                rs.rotatable = false;
            }
            rs.fullbright = e.fullbright;
            rs.fuzzy = e.fuzzy;
            rs.center_vertically = e.center_vertically;
            rs.hit_flash = false; // Classic DOOM shows pain frame ('G') and blood, no white flash
            int sec = map_.PointInSector(e.x, e.y);
            rs.light_level = (sec >= 0 && static_cast<size_t>(sec) < map_.sectors.size())
                                 ? map_.sectors[sec].light_level
                                 : 200;
            sprites.push_back(std::move(rs));
        }

        renderer_.RenderScene(fb, map_, assets_, cam, sprites);

        if (mode_ == GameMode::Playing || mode_ == GameMode::Paused || mode_ == GameMode::Exiting) {
            HudRenderer::DrawWeapon(fb, player_, tick_count_, map_.is_procedural ? nullptr : &assets_, hud_top);
        }
    }

    IntermissionStats stats;
    stats.kills = total_enemies_ - EnemiesRemaining();
    stats.total_kills = total_enemies_;
    stats.items = items_collected_;
    stats.total_items = total_items_;
    int end_tic = (level_end_tic_ >= 0) ? level_end_tic_ : tick_count_;
    stats.seconds = std::max(0, (end_tic - level_start_tic_) / kTicRate);
    stats.next_map = NextMapName();

    GameMode overlay_mode = (mode_ == GameMode::Wiping) ? GameMode::LevelClear : mode_;
    if (mode_ != GameMode::Wiping) {
        HudRenderer::DrawStatusBar(fb, player_, tick_count_, EnemiesRemaining(), total_enemies_,
                                   map_.is_procedural ? nullptr : &assets_, config_.hud_size);
    }
    HudRenderer::DrawOverlays(fb, player_, overlay_mode, menu_selection_,
                              console_open_ ? std::string{} : message_, map_.name,
                              (config_.show_fps && !console_open_) ? fps : 0, automap_open_,
                              map_.is_procedural ? nullptr : &assets_, &stats, &config_,
                              save_slots_.data());
    if (mode_ == GameMode::Wiping) {
        fb.ApplyGammaBrightness(config_.gamma, config_.brightness);
        if (wipe_src_.size() == static_cast<size_t>(kScreenWidth) * kScreenHeight) {
            uint32_t* dst = fb.Data();
            for (int x = 0; x < kScreenWidth; ++x) {
                int oy = std::max(0, wipe_y_[x]);
                for (int y = oy; y < kScreenHeight; ++y) {
                    dst[y * kScreenWidth + x] = wipe_src_[(y - oy) * kScreenWidth + x];
                }
            }
        }
    }
    if (console_open_) {
        RenderConsole(fb);
    }
    if (mode_ != GameMode::Wiping) {
        fb.ApplyGammaBrightness(config_.gamma, config_.brightness);
    }
}

} // namespace doom
