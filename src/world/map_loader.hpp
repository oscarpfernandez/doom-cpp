#pragma once

#include "wad/wad.hpp"
#include "world/map.hpp"

#include <string>

namespace doom {

class MapLoader {
public:
    // Loads a standard DOOM/DOOM2 map lump group (e.g. "E1M1" or "MAP01") from a WAD.
    static bool LoadFromWad(const WadArchive& wad, const std::string& requested_name,
                            MapData& out, std::string* error_out = nullptr);

    // Finds the first map marker present in a WAD (e.g., E1M1, MAP01).
    static std::string DetectFirstMap(const WadArchive& wad);
};

} // namespace doom
