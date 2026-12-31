#pragma once

#include "render/framebuffer.hpp"
#include "wad/doom_assets.hpp"
#include "world/map.hpp"

#include <array>
#include <vector>

namespace doom {

struct RenderCamera {
    double x = 0.0;
    double y = 0.0;
    double z = 41.0;       // world eye height
    double yaw = 0.0;      // radians (0 = +X, pi/2 = +Y)
    int view_height = kViewHeight;
    int extra_light = 0;   // muzzle flash boost (0..64)
    int tick_count = 0;    // for animated flats/glow
    std::string sky_tex = "SKY1";
};

struct RenderSprite {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;        // bottom z in world coordinates
    double yaw = 0.0;      // facing direction for 8-angle rotations
    double scale = 1.0;
    std::string sprite_name; // exact lump OR 4-char prefix (e.g. "POSS")
    char frame = '\0';       // '\0' => direct sprite_name lookup; 'A'..'Z' => ResolveSprite
    bool rotatable = false;
    bool center_vertically = false;
    int light_level = 200;
    bool fullbright = false;
    bool hit_flash = false;
    bool fuzzy = false;
};

// Clean-room 2.5D BSP software renderer inspired by id-Software/DOOM's r_*.c modules.
class SoftwareRenderer {
public:
    SoftwareRenderer();

    void RenderScene(Framebuffer& fb, MapData& map, const DoomAssets& assets,
                     const RenderCamera& cam, const std::vector<RenderSprite>& sprites);

    // Performance counters from last frame
    int LastSegsVisited() const { return segs_visited_; }
    int LastSubsectorsVisited() const { return subsectors_visited_; }
    int LastSpritesDrawn() const { return sprites_drawn_; }

private:
    struct DrawSegClip {
        int x1 = 0;
        int x2 = 0;
        double min_depth = 0.0;
        double max_depth = 0.0;
        bool solid = false;
        std::vector<float> col_depth;      // exact interpolated depth at column x
        std::vector<int16_t> spr_top_clip; // lower bound updated by upper/solid walls
        std::vector<int16_t> spr_bot_clip; // upper bound updated by lower/solid walls
    };

    void RenderBspNode(uint16_t nodenum);
    void RenderSubsector(int ss_idx);
    void AddLineSeg(const Seg& seg);
    void DrawWallColumn(int x, int y1, int y2, const Image* tex, double u_world,
                        double v_top_world, double z_top_world, double depth,
                        int light, uint32_t fallback_rgb);
    void DrawFlatPixel(int x, int y, const Image* flat, double plane_z, int light,
                       bool is_sky, uint32_t fallback_rgb);
    void DrawFlatSpan(int x, int y1, int y2, const Image* flat, double plane_z, int light,
                      bool is_sky, uint32_t fallback_rgb);
    void DrawSprites(const std::vector<RenderSprite>& sprites);
    void DrawLayered(const std::vector<RenderSprite>& sprites);
    static void BlendPixel(uint32_t& dst, uint32_t sample, uint8_t alpha, int light,
                           double depth, bool fullbright, bool hit_flash);
    std::string AnimateFlatName(const std::string& name) const;
    std::string AnimateWallName(const std::string& name) const;
    static uint32_t ApplyLight(uint32_t argb, int light, double depth);

    Framebuffer* fb_ = nullptr;
    MapData* map_ = nullptr;
    const DoomAssets* assets_ = nullptr;
    RenderCamera cam_{};
    double cos_yaw_ = 1.0;
    double sin_yaw_ = 0.0;
    double focal_ = 160.0;
    double center_y_ = 84.0;
    int view_h_ = kViewHeight;

    // Classic DOOM per-column vertical clipping window
    std::array<int, kScreenWidth> ceiling_clip_{};
    std::array<int, kScreenWidth> floor_clip_{};
    std::array<bool, kScreenWidth> solid_col_{};
    int solid_count_ = 0;

    // Saved opening clips for depth-correct sprite occlusion
    std::vector<DrawSegClip> draw_clips_;

    // Deferred two-sided masked mid-textures (fences, grates, railings)
    struct MaskedSeg {
        int x1 = 0, x2 = 0;
        const Image* tex = nullptr;
        double sx1 = 0, sx2 = 0;
        double inv_z1 = 0, inv_z2 = 0;
        double u_oz1 = 0, u_oz2 = 0;
        double u_off = 0, v_off = 0;
        double open_top = 0, open_bot = 0;
        bool lower_unpegged = false;
        int light = 200;
        double avg_depth = 0;
        std::vector<int16_t> top_clip;
        std::vector<int16_t> bot_clip;
    };
    std::vector<MaskedSeg> masked_segs_;

    // Per-column exact depth-sorted queue merging masked mid-textures and sprites
    struct LayerRef {
        bool is_masked = false;
        int index = 0;
        float depth = 0.0f;
    };
    std::array<std::vector<LayerRef>, kScreenWidth> col_layers_{};

    // Stats
    int segs_visited_ = 0;
    int subsectors_visited_ = 0;
    int sprites_drawn_ = 0;
};

} // namespace doom
