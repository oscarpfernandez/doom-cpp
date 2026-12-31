#pragma once

#include "core/config.hpp"
#include "game/entity.hpp"
#include "render/framebuffer.hpp"
#include "wad/doom_assets.hpp"

#include <string>

namespace doom {

enum class GameMode : uint8_t {
    Title,
    Playing,
    Paused,
    Settings,
    SaveGame,
    LoadGame,
    Exiting,
    Wiping,
    GameOver,
    LevelClear,
};

constexpr int kSaveSlotCount = 6;
struct SaveSlotInfo {
    bool exists = false;
    std::string label;
};

struct IntermissionStats {
    int kills = 0;
    int total_kills = 0;
    int items = 0;
    int total_items = 0;
    int seconds = 0;
    std::string next_map;
};

class HudRenderer {
public:
    static void DrawWeapon(Framebuffer& fb, const PlayerState& player, int tick_count,
                           const DoomAssets* assets = nullptr,
                           int view_height = kViewHeight);
    static void DrawStatusBar(Framebuffer& fb, const PlayerState& player, int tick_count,
                              int enemies_left, int total_enemies,
                              const DoomAssets* assets = nullptr,
                              int hud_size = 3);
    static void DrawOverlays(Framebuffer& fb, const PlayerState& player, GameMode mode,
                             int menu_selection, const std::string& message,
                             const std::string& map_name, int fps,
                             bool automap_open = false,
                             const DoomAssets* assets = nullptr,
                             const IntermissionStats* stats = nullptr,
                             const EngineConfig* config = nullptr,
                             const SaveSlotInfo* save_slots = nullptr);

private:
    static void DrawFace(Framebuffer& fb, int x, int y, const PlayerState& player, int tick_count);
    static void DrawWadNumber(Framebuffer& fb, const DoomAssets& assets, int x_right, int y,
                              int value, bool percent, bool small_yellow = false);
};

} // namespace doom
