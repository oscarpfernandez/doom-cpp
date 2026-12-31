#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace doom {

enum class WeaponType : int {
    Fist = 0,
    Pistol = 1,
    Shotgun = 2,
    Chaingun = 3,
    RocketLauncher = 4,
    Plasma = 5,
    BFG = 6,
    Chainsaw = 7,
    SuperShotgun = 8,
    Count = 9,
};

enum class EntityKind : uint8_t {
    Enemy,
    Pickup,
    Projectile,
    Barrel,
    Effect, // bullet puff / spark / explosion / teleport fog
    Prop,   // decorative columns, lamps, dead marines
};

enum class EnemyArchetype : uint8_t {
    None = 0,
    Trooper,          // hitscan zombie soldier
    Imp,              // fireball demon
    Demon,            // pinky / spectre melee
    Cacodemon,        // floating fireball demon
    Baron,            // tough green-plasma boss
    LostSoul,         // flying skull
    Cyberdemon,       // rocket-launching boss
    SpiderMastermind, // chaingun boss
    HellKnight,       // DOOM II weaker green-plasma Baron
    Arachnotron,      // DOOM II baby spider plasma
    Mancubus,         // DOOM II twin fireball tank
    Revenant,         // DOOM II fast missile skeleton
    PainElemental,    // DOOM II flying Lost Soul spawner
    ArchVile,         // DOOM II flame-blast sorcerer
    WolfSS,           // DOOM II secret-level trooper
    CommanderKeen,    // DOOM II MAP32 hanging trigger
    RomeroHead,       // DOOM II MAP30 Icon of Sin target
};

enum class PickupKind : uint8_t {
    None = 0,
    Stimpack,       // +15 HP (classic +10)
    Medikit,        // +30 HP (classic +25)
    Soulsphere,     // +100 HP (up to 200)
    HealthBonus,    // +1 HP (up to 200)
    ArmorBonus,     // +1 armor (up to 200)
    AmmoClip,       // +10 bullets
    AmmoBox,        // +50 bullets
    Shells,         // +4 shells
    ShellBox,       // +20 shells
    Rocket,         // +1 rocket
    RocketBox,      // +5 rockets
    Cell,           // +20 cells
    CellPack,       // +100 cells
    Backpack,       // doubles max ammo + gives ammo
    Armor,          // green armor (100, 1/3 absorb)
    BlueArmor,      // blue combat armor (200, 1/2 absorb)
    Shotgun,        // weapon + 8 shells
    SuperShotgun,   // DOOM II double-barrel + 8 shells
    Chaingun,       // weapon + 20 bullets
    RocketLauncher, // weapon + 2 rockets
    PlasmaRifle,    // weapon + 40 cells
    BFG,            // weapon + 40 cells
    Chainsaw,       // melee weapon
    Megasphere,     // 200 HP + 200 blue armor
    Invulnerability,// 30s invulnerability
    Berserk,        // 100 HP + 10x fist damage
    Invisibility,   // 60s partial invisibility
    RadSuit,        // 60s toxic floor protection
    ComputerMap,    // reveals full automap
    LightAmp,       // 120s fullbright lighting
    YellowKey,      // yellow keycard
    BlueKey,        // blue keycard
    RedKey,         // red keycard
};

enum class AnimState : uint8_t {
    Idle = 0,
    Walk,
    Attack,
    Pain,
    Dying,
    Dead,
};

struct Entity {
    EntityKind kind = EntityKind::Enemy;
    EnemyArchetype archetype = EnemyArchetype::None;
    PickupKind pickup = PickupKind::None;
    AnimState anim_state = AnimState::Idle;

    double x = 0.0;
    double y = 0.0;
    double z = 0.0; // bottom z
    double vx = 0.0;
    double vy = 0.0;
    double vz = 0.0;
    double radius = 16.0;
    double height = 56.0;
    double yaw = 0.0;

    int hp = 20;
    int max_hp = 20;
    bool alive = true;
    bool solid = false;
    bool from_player = false;
    bool alerted = false;
    uint32_t id = 0;         // stable entity ID (for infighting & projectiles)
    uint32_t owner_id = 0;   // shooter entity ID
    uint32_t target_id = 0;  // 0 = target player, >0 = infight enemy ID
    bool homing = false;     // Revenant homing missile
    bool is_bfg_ball = false;// BFG cone tracers on impact
    bool is_boss_cube = false; // Icon of Sin spawn cube
    double bfg_yaw = 0.0;
    double target_x = 0.0;
    double target_y = 0.0;
    double target_z = 0.0;
    bool fullbright = false;
    bool rotatable = false;
    bool fuzzy = false; // partial invisibility / Spectre fuzz
    bool center_vertically = false;
    int attack_cooldown = 0;
    int pain_tics = 0;
    int anim_tics = 0;
    int landing_tics = 0; // brief landing settle frame after a fall
    int respawn_timer = -1; // >=0 counts down to Nightmare! respawn
    double spawn_x = 0.0;
    double spawn_y = 0.0;
    double spawn_z = 0.0;
    double spawn_yaw = 0.0;
    int lifetime = -1; // >=0 counts down for effects
    double scale = 1.0;
    std::string sprite;        // exact lump or procedural name
    std::string sprite_prefix; // 4-char WAD prefix (e.g. "POSS", "TROO", "BAR1")
    char sprite_frame = '\0';
    std::string effect_frames;   // e.g. "ABCDE" for BEXP, "BCD" for MISL
    int effect_frame_tics = 4;   // tics per animation frame
    PickupKind drop_pickup = PickupKind::None; // weapon/ammo dropped on death
    int damage = 0;
    double splash_radius = 0.0; // >0 for rockets / BFG
    int splash_damage = 0;
    std::string explosion_prefix; // WAD prefix played on impact (e.g. "MISL", "BFE1", "BAL1")
    std::string explosion_frames; // frame sequence on impact (e.g. "BCD", "ABCDEF", "CDE")
    bool explosion_centered = true;
};

struct PlayerState {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;     // feet z
    double vx = 0.0;
    double vy = 0.0;
    double vz = 0.0;
    double yaw = 0.0;   // radians
    double view_bob = 0.0;
    double bob_phase = 0.0;
    double move_speed = 0.0;

    int health = 100;
    int max_health = 100;
    int armor = 0;
    int max_armor = 200;

    WeaponType weapon = WeaponType::Pistol;
    std::array<bool, 9> has_weapon = {true, true, false, false, false, false, false, false, false}; // Fist, Pistol
    int bullets = 50;
    int shells = 0;
    int rockets = 0;
    int cells = 0;
    int max_bullets = 200;
    int max_shells = 50;
    int max_rockets = 50;
    int max_cells = 300;
    bool has_backpack = false;
    int weapon_cooldown = 0;
    int muzzle_flash = 0;

    // Smooth weapon lower/raise animation on pickup & switching
    enum class WeaponAnim : uint8_t { Ready = 0, Lowering, Raising };
    WeaponAnim weapon_anim = WeaponAnim::Ready;
    WeaponType pending_weapon = WeaponType::Pistol;
    bool has_pending_weapon = false;
    double weapon_offset_y = 0.0; // 0 = ready, 92 = lowered below STBAR

    bool has_blue_key = false;
    bool has_yellow_key = false;
    bool has_red_key = false;
    bool god_mode = false;
    bool noclip = false;
    bool has_berserk = false;
    int armor_class = 1;      // 1 = green (1/3 absorb), 2 = blue (1/2 absorb)
    int invuln_tics = 0;      // Invulnerability powerup timer
    int invis_tics = 0;       // Partial Invisibility timer
    int radsuit_tics = 0;     // Radiation Suit timer
    int lightamp_tics = 0;    // Light Amp Visor timer
    int damage_cooldown = 0;  // lava floor tick timer
    float damage_flash = 0.0f;
    float pickup_flash = 0.0f;
    // Authentic DOOM status bar mugshot state
    int face_pain_tics = 0;   // directional pain/grimace timer (~35 tics)
    int face_pain_dir = 0;    // -1 = left (STFTL), 0 = front/other (STFKILL), +1 = right (STFTR)
    int face_ouch_tics = 0;   // massive single-hit (>=20 HP) shock face (STFOUCH)
    int face_evil_tics = 0;   // evil grin after picking up a new weapon (STFEVL)
    int face_attack_tics = 0; // continuous fire timer for rampage face (>=70 tics -> STFKILL)
    int sector = 0;
};

} // namespace doom
