#include "render/automap.hpp"

#include <algorithm>
#include <cmath>

namespace doom {

void AutomapRenderer::Render(Framebuffer& fb, const MapData& map,
                             const PlayerState& player,
                             const std::vector<Entity>& entities,
                             bool reveal_all,
                             int view_height,
                             bool comp_map) {
    const int vh = std::max(64, std::min(kScreenHeight, view_height));
    // Classic dark CRT background inside the view area
    fb.FillRect(0, 0, kScreenWidth, vh, PackRGBA(6, 10, 6));

    // Subtle map coordinate grid
    double map_w = std::max(100.0, map.max_x - map.min_x);
    double map_h = std::max(100.0, map.max_y - map.min_y);
    double scale_x = (kScreenWidth - 28.0) / map_w;
    double scale_y = (vh - 28.0) / map_h;
    double scale = std::min(scale_x, scale_y);

    double cx = (map.min_x + map.max_x) * 0.5;
    double cy = (map.min_y + map.max_y) * 0.5;

    auto to_sx = [&](double wx) { return static_cast<int>(kScreenWidth * 0.5 + (wx - cx) * scale); };
    auto to_sy = [&](double wy) { return static_cast<int>(vh * 0.5 - (wy - cy) * scale); };

    // Faint grid lines every 128 map units
    uint32_t grid_col = PackRGBA(14, 30, 14);
    int gx_start = static_cast<int>(std::floor(map.min_x / 128.0)) * 128;
    for (double gx = gx_start; gx <= map.max_x; gx += 128.0) {
        int sx = to_sx(gx);
        if (sx >= 0 && sx < kScreenWidth) fb.FillRect(sx, 0, 1, vh, grid_col);
    }
    int gy_start = static_cast<int>(std::floor(map.min_y / 128.0)) * 128;
    for (double gy = gy_start; gy <= map.max_y; gy += 128.0) {
        int sy = to_sy(gy);
        if (sy >= 0 && sy < vh) fb.FillRect(0, sy, kScreenWidth, 1, grid_col);
    }

    // Draw linedefs
    for (const auto& ld : map.linedefs) {
        if (!reveal_all && !comp_map && !ld.seen) continue;
        if (ld.v1 < 0 || ld.v2 < 0 ||
            static_cast<size_t>(ld.v1) >= map.vertices.size() ||
            static_cast<size_t>(ld.v2) >= map.vertices.size()) {
            continue;
        }
        const auto& v1 = map.vertices[ld.v1];
        const auto& v2 = map.vertices[ld.v2];

        uint32_t col = PackRGBA(195, 52, 40); // solid wall (classic DOOM red)
        if (!ld.seen && comp_map && !reveal_all) {
            col = PackRGBA(108, 108, 114); // PMAP unvisited walls in classic gray
        } else if (ld.flags & kLineSecret) {
            col = PackRGBA(195, 52, 40); // hide secret walls as solid red
        } else if (ld.special == LineSpecial::ExitLevel) {
            col = PackRGBA(70, 255, 110); // exit switch green
        } else if (ld.special == LineSpecial::DoorBlueKey || ld.required_key == 1) {
            col = PackRGBA(65, 145, 255); // blue key door
        } else if (ld.special == LineSpecial::DoorYellowKey || ld.required_key == 2) {
            col = PackRGBA(240, 220, 50); // yellow key door
        } else if (ld.special == LineSpecial::DoorRedKey || ld.required_key == 3) {
            col = PackRGBA(255, 65, 65); // red key door
        } else if (ld.special == LineSpecial::DoorNormal || ld.special == LineSpecial::DoorClose) {
            col = PackRGBA(240, 215, 50); // normal door yellow
        } else if (ld.back_side >= 0) {
            col = PackRGBA(120, 88, 56); // floor/ceil height change brown
        }

        fb.DrawLine(to_sx(v1.x), to_sy(v1.y), to_sx(v2.x), to_sy(v2.y), col);
    }

    // Draw entities (enemies red diamonds, pickups cyan dots)
    for (const auto& e : entities) {
        if (!e.alive) continue;
        int ex = to_sx(e.x);
        int ey = to_sy(e.y);
        if (e.kind == EntityKind::Enemy) {
            fb.FillRect(ex - 1, ey - 1, 3, 3, PackRGBA(255, 65, 55));
        } else if (e.kind == EntityKind::Pickup) {
            fb.PutPixel(ex, ey, PackRGBA(70, 225, 255));
        } else if (e.kind == EntityKind::Barrel) {
            fb.PutPixel(ex, ey, PackRGBA(120, 235, 80));
        }
    }

    // Player directional arrow (classic bright white)
    int px = to_sx(player.x);
    int py = to_sy(player.y);
    double fx = std::cos(player.yaw);
    double fy = -std::sin(player.yaw); // screen Y is inverted
    double rx = -fy;
    double ry = fx;

    int tip_x = px + static_cast<int>(fx * 7);
    int tip_y = py + static_cast<int>(fy * 7);
    int l_x = px + static_cast<int>(-fx * 4 + rx * 4);
    int l_y = py + static_cast<int>(-fy * 4 + ry * 4);
    int r_x = px + static_cast<int>(-fx * 4 - rx * 4);
    int r_y = py + static_cast<int>(-fy * 4 - ry * 4);

    uint32_t pcol = PackRGBA(255, 255, 255);
    fb.DrawLine(l_x, l_y, tip_x, tip_y, pcol);
    fb.DrawLine(r_x, r_y, tip_x, tip_y, pcol);
    fb.DrawLine(l_x, l_y, r_x, r_y, pcol);

    // Map name overlay (bottom-left to avoid overlapping top HUD messages)
    fb.DrawText(6, vh - 11, map.name + "  [TAB: EXIT MAP]", PackRGBA(140, 230, 140), 1);
}

} // namespace doom
