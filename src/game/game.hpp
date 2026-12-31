#pragma once

#include "core/config.hpp"
#include "core/math.hpp"
#include "game/entity.hpp"
#include "render/framebuffer.hpp"
#include "render/hud.hpp"
#include "render/renderer.hpp"
#include "sound/mixer.hpp"
#include "wad/doom_assets.hpp"
#include "wad/wad.hpp"
#include "world/map.hpp"

#include <string>
#include <vector>

namespace doom {

struct InputState {
    bool forward = false;
    bool backward = false;
    bool strafe_left = false;
    bool strafe_right = false;
    bool turn_left = false;
    bool turn_right = false;
    bool run = false;
    bool fire = false;
    bool use_pressed = false;     // edge-triggered
    bool automap_pressed = false; // edge-triggered
    bool console_pressed = false; // edge-triggered (~ / `)
    bool pause_pressed = false;   // edge-triggered
    bool backspace_pressed = false;
    bool up_pressed = false;      // menu nav
    bool down_pressed = false;    // menu nav
    bool left_pressed = false;    // settings adjust
    bool right_pressed = false;   // settings adjust
    bool confirm_pressed = false; // menu confirm
    bool restart_pressed = false;
    bool save_pressed = false;    // F5 quicksave
    bool load_pressed = false;    // F9 quickload
    bool mouse_clicked = false;   // left click edge-trigger
    bool mouse_moved = false;     // cursor moved in menu
    int mouse_x = -1;             // logical 0..319
    int mouse_y = -1;             // logical 0..199
    int weapon_select = -1;       // 0..6 or -1
    double mouse_dx = 0.0;        // accumulated pixels since last tic
    std::string typed_chars;      // classic cheat code typing buffer
    std::string console_text;     // raw text input while console is open

    // Merge edge-triggered inputs across frames so nothing is dropped between 35 Hz tics
    void MergeEdgesFrom(const InputState& src) {
        forward = src.forward;
        backward = src.backward;
        strafe_left = src.strafe_left;
        strafe_right = src.strafe_right;
        turn_left = src.turn_left;
        turn_right = src.turn_right;
        run = src.run;
        fire = src.fire;
        use_pressed |= src.use_pressed;
        automap_pressed |= src.automap_pressed;
        console_pressed |= src.console_pressed;
        pause_pressed |= src.pause_pressed;
        backspace_pressed |= src.backspace_pressed;
        up_pressed |= src.up_pressed;
        down_pressed |= src.down_pressed;
        left_pressed |= src.left_pressed;
        right_pressed |= src.right_pressed;
        confirm_pressed |= src.confirm_pressed;
        restart_pressed |= src.restart_pressed;
        save_pressed |= src.save_pressed;
        load_pressed |= src.load_pressed;
        mouse_clicked |= src.mouse_clicked;
        mouse_moved |= src.mouse_moved;
        if (src.mouse_x >= 0) mouse_x = src.mouse_x;
        if (src.mouse_y >= 0) mouse_y = src.mouse_y;
        if (src.weapon_select >= 0) weapon_select = src.weapon_select;
        mouse_dx += src.mouse_dx;
        typed_chars += src.typed_chars;
        console_text += src.console_text;
    }

    void ClearEdges() {
        use_pressed = false;
        automap_pressed = false;
        console_pressed = false;
        pause_pressed = false;
        backspace_pressed = false;
        up_pressed = false;
        down_pressed = false;
        left_pressed = false;
        right_pressed = false;
        confirm_pressed = false;
        restart_pressed = false;
        save_pressed = false;
        load_pressed = false;
        mouse_clicked = false;
        mouse_moved = false;
        weapon_select = -1;
        mouse_dx = 0.0;
        typed_chars.clear();
        console_text.clear();
    }
};

class GameEngine {
public:
    explicit GameEngine(const EngineConfig& config);

    bool Initialize(std::string* error_out = nullptr);
    void RestartLevel();
    void ReturnToMainMenu();
    bool AdvanceToNextLevel();
    std::string NextMapName() const;
    bool SaveGame(const std::string& slot = "quick");
    bool LoadGame(const std::string& slot = "quick");
    void RefreshSaveSlots();

    // Runs one 35 Hz fixed game tic
    void Tick(const InputState& input);
    // Instant menu input dispatch (called on every render frame for zero latency)
    void HandleMenuInput(const InputState& input);
    // Drop-down developer console (~ / `)
    void HandleConsoleInput(const InputState& input);
    void ExecuteConsoleCommand(const std::string& raw_cmd);
    bool IsConsoleOpen() const { return console_open_; }
    void SetConsoleOpen(bool open) { console_open_ = open; }
    const std::vector<std::string>& ConsoleLog() const { return console_log_; }

    // Renders the current state into the 320x200 virtual framebuffer
    void Render(Framebuffer& fb, int fps = 0);

    bool ShouldQuit() const { return should_quit_; }
    bool IsAutomapOpen() const { return automap_open_; }
    GameMode Mode() const { return mode_; }
    void SetAutomapOpen(bool open) { automap_open_ = open; }
    void SetMode(GameMode mode) { mode_ = mode; }
    const EngineConfig& Config() const { return config_; }
    bool ConsumeFullscreenRequest(bool& out_fullscreen) {
        if (!fullscreen_dirty_) return false;
        fullscreen_dirty_ = false;
        out_fullscreen = config_.fullscreen;
        return true;
    }

    SoundMixer& Audio() { return mixer_; }
    const MapData& Map() const { return map_; }
    const PlayerState& Player() const { return player_; }
    int EnemiesRemaining() const;
    int TotalEnemies() const { return total_enemies_; }

    // Diagnostic stats
    int LastSegsVisited() const { return renderer_.LastSegsVisited(); }
    int LastSubsectorsVisited() const { return renderer_.LastSubsectorsVisited(); }
    int LastSpritesDrawn() const { return renderer_.LastSpritesDrawn(); }

private:
    void SpawnEntitiesFromMap();
    void UpdateMusicForMode();
    void RequestWeaponSwitch(WeaponType target);
    void UpdatePlayer(const InputState& input);
    void MoveWithCollision(double& x, double& y, double z, double radius,
                           double dx, double dy, bool is_player);
    void HandleUseAction();
    void FireWeapon();
    void FireHitscan(double angle_offset, int damage, double max_dist);
    void SpawnProjectile(double x, double y, double z, double yaw,
                         double speed, int damage, bool from_player,
                         const std::string& sprite, double scale,
                         double splash_radius = 0.0, int splash_damage = 0,
                         const std::string& exp_prefix = "",
                         const std::string& exp_frames = "",
                         bool exp_centered = true);
    void SpawnEffect(double x, double y, double z,
                     const std::string& wad_prefix, const std::string& frames,
                     int frame_tics, const std::string& fallback_spr,
                     double scale, bool centered);
    bool ActivateLineSpecial(Linedef& ld);
    void CheckWalkTriggers(double prev_x, double prev_y, double cur_x, double cur_y);
    void UpdateSectors();
    void UpdateEntityVertical(Entity& e, size_t idx, bool flying);
    void UpdateEntities();
    void ProcessCheats(const std::string& typed);
    void PrintConsole(const std::string& line);
    void RenderConsole(Framebuffer& fb) const;
    void DamageEntity(Entity& e, int amount, uint32_t attacker_id = 0, bool from_player = true);
    void DamagePlayer(int amount, const std::string& msg = "",
                      bool has_src = false, double src_x = 0.0, double src_y = 0.0);
    void CheckBossDeath(EnemyArchetype arch);
    void StartExitSequence(bool switch_pause);
    void InitScreenMelt();
    void FireBfgTracers(double yaw);
    void UpdateIconOfSin();
    void ShowMessage(const std::string& msg, int duration_tics = 105);
    void PlaySpatial(SfxId id, double wx, double wy, float base_volume = 0.85f);
    void ComputeSpatial(double wx, double wy, float& out_gain, float& out_pan, bool& out_occluded) const;
    bool HasLineOfSight(double x1, double y1, double x2, double y2) const;

    EngineConfig config_;
    WadArchive wad_;
    DoomAssets assets_;
    MapData map_;
    SoftwareRenderer renderer_;
    SoundMixer mixer_;

    PlayerState player_;
    std::vector<Entity> entities_;
    int total_enemies_ = 0;
    int total_items_ = 0;
    int items_collected_ = 0;
    int level_start_tic_ = 0;
    int level_end_tic_ = -1;
    bool carry_over_player_ = false;

    GameMode mode_ = GameMode::Title;
    GameMode settings_return_mode_ = GameMode::Title;
    GameMode saveload_return_mode_ = GameMode::Title;
    std::array<SaveSlotInfo, kSaveSlotCount> save_slots_{};
    int menu_selection_ = 0;
    bool fullscreen_dirty_ = false;
    bool automap_open_ = false;
    bool automap_reveal_all_ = false;
    bool has_comp_map_ = false;
    int exit_delay_tics_ = 0;
    bool wipe_capture_pending_ = false;
    std::vector<uint32_t> wipe_src_;
    std::array<int, kScreenWidth> wipe_y_{};
    uint32_t next_entity_id_ = 1;
    bool has_boss_shooter_ = false;
    double boss_shooter_x_ = 0.0;
    double boss_shooter_y_ = 0.0;
    double boss_shooter_z_ = 0.0;
    int boss_cube_timer_ = 105;
    size_t boss_target_idx_ = 0;
    std::vector<Vec3> boss_targets_;
    std::array<bool, 4> boss_deaths_fired_ = {false, false, false, false};
    bool console_open_ = false;
    std::string console_input_;
    std::vector<std::string> console_log_;
    std::vector<std::string> console_history_;
    int console_history_idx_ = -1;
    bool should_quit_ = false;
    int tick_count_ = 0;
    std::string cheat_buffer_;

    std::string message_;
    int message_timer_ = 0;
};

} // namespace doom
