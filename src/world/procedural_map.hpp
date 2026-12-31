#pragma once

#include "wad/doom_assets.hpp"
#include "world/map.hpp"

namespace doom {

// Generates all procedural pixel-art wall textures, flats, sky, and sprites.
void GenerateProceduralAssets(DoomAssets& assets);

// Builds the playable built-in DOOM-inspired map ("HANGAR 0") with a valid BSP tree.
MapData BuildProceduralMap();

} // namespace doom
