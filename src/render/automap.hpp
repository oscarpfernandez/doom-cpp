#pragma once

#include "game/entity.hpp"
#include "render/framebuffer.hpp"
#include "world/map.hpp"

#include <vector>

namespace doom {

class AutomapRenderer {
public:
    static void Render(Framebuffer& fb, const MapData& map,
                       const PlayerState& player,
                       const std::vector<Entity>& entities,
                       bool reveal_all = true,
                       int view_height = kViewHeight,
                       bool comp_map = false);
};

} // namespace doom
