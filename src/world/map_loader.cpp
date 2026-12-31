#include "world/map_loader.hpp"

#include "core/math.hpp"

#include <algorithm>
#include <cctype>

namespace doom {

namespace {

std::string UpperStr(const std::string& s) {
    std::string out = s;
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return out;
}

bool IsMapMarkerName(const std::string& n) {
    if (n.size() == 4 && n[0] == 'E' && std::isdigit(n[1]) && n[2] == 'M' && std::isdigit(n[3])) {
        return true;
    }
    if (n.size() == 5 && n[0] == 'M' && n[1] == 'A' && n[2] == 'P' &&
        std::isdigit(n[3]) && std::isdigit(n[4])) {
        return true;
    }
    return false;
}

struct SpecialInfo {
    LineSpecial special = LineSpecial::None;
    bool walk_trigger = false;
    bool one_shot = false;
};

SpecialInfo MapWadLineSpecial(int raw) {
    switch (raw) {
        // Doors
        case 1:   case 63:  case 117: return {LineSpecial::DoorNormal, false, false};
        case 31:  case 103: case 118: return {LineSpecial::DoorNormal, false, true};
        case 4:   case 86:  case 90:  case 105: return {LineSpecial::DoorNormal, true, false};
        case 2:   case 3:   case 16:  case 108: return {LineSpecial::DoorNormal, true, true};
        // Locked doors
        case 26: return {LineSpecial::DoorBlueKey, false, false};
        case 32: return {LineSpecial::DoorBlueKey, false, true};
        case 27: return {LineSpecial::DoorYellowKey, false, false};
        case 34: return {LineSpecial::DoorYellowKey, false, true};
        case 28: return {LineSpecial::DoorRedKey, false, false};
        case 33: return {LineSpecial::DoorRedKey, false, true};
        // Exits
        case 11: case 51: return {LineSpecial::ExitLevel, false, true};
        case 52: case 124: return {LineSpecial::ExitLevel, true, true};
        // Lifts
        case 62: case 123: return {LineSpecial::LiftLower, false, false};
        case 21: case 122: return {LineSpecial::LiftLower, false, true};
        case 88: case 120: return {LineSpecial::LiftLower, true, false};
        case 10: case 121: return {LineSpecial::LiftLower, true, true};
        // Floor Lower
        case 19: case 36: case 37: case 38: return {LineSpecial::FloorLower, true, true};
        case 60: case 70: case 71: case 82: case 83: case 98: case 102:
            return {LineSpecial::FloorLower, false, false};
        case 23: return {LineSpecial::FloorLower, false, true};
        // Floor Raise
        case 5:  case 7:  case 22: case 56: case 100: case 127:
            return {LineSpecial::FloorRaise, true, true};
        case 64: case 65: case 68: case 69: case 91: case 95:
            return {LineSpecial::FloorRaise, false, false};
        case 18: case 20: return {LineSpecial::FloorRaise, false, true};
        // Teleporters
        case 97: case 126: return {LineSpecial::Teleport, true, false};
        case 39: case 125: return {LineSpecial::Teleport, true, true};
        default: return {};
    }
}

SectorSpecial MapWadSectorSpecial(int raw) {
    switch (raw) {
        case 1:
        case 17:
            return SectorSpecial::Flicker;
        case 2:
        case 3:
        case 4:
        case 12:
        case 13:
            return SectorSpecial::Strobe;
        case 8:
            return SectorSpecial::Pulse;
        case 5:
        case 7:
        case 16:
            return SectorSpecial::DamageFloor;
        default:
            return SectorSpecial::None;
    }
}

} // namespace

std::string MapLoader::DetectFirstMap(const WadArchive& wad) {
    for (size_t i = 0; i < wad.LumpCount(); ++i) {
        const std::string& name = wad.LumpAt(i).name;
        if (IsMapMarkerName(name)) {
            return name;
        }
    }
    return "";
}

bool MapLoader::LoadFromWad(const WadArchive& wad, const std::string& requested_name,
                            MapData& out, std::string* error_out) {
    if (!wad.IsLoaded()) {
        if (error_out) *error_out = "WAD not loaded";
        return false;
    }

    std::string map_name = requested_name.empty() ? DetectFirstMap(wad) : UpperStr(requested_name);
    if (map_name.empty()) {
        if (error_out) *error_out = "No map marker found in WAD";
        return false;
    }

    auto marker = wad.FindLump(map_name);
    if (!marker) {
        if (error_out) *error_out = "Map '" + map_name + "' not found in WAD";
        return false;
    }

    // Standard DOOM map lump ordering right after marker:
    // +1 THINGS, +2 LINEDEFS, +3 SIDEDEFS, +4 VERTEXES, +5 SEGS,
    // +6 SSECTORS, +7 NODES, +8 SECTORS, +9 REJECT, +10 BLOCKMAP
    auto find_rel = [&](const char* lump_name) -> size_t {
        for (size_t off = 1; off <= 11 && (*marker + off) < wad.LumpCount(); ++off) {
            if (wad.LumpAt(*marker + off).name == lump_name) {
                return *marker + off;
            }
        }
        return static_cast<size_t>(-1);
    };

    size_t idx_things = find_rel("THINGS");
    size_t idx_linedefs = find_rel("LINEDEFS");
    size_t idx_sidedefs = find_rel("SIDEDEFS");
    size_t idx_vertexes = find_rel("VERTEXES");
    size_t idx_segs = find_rel("SEGS");
    size_t idx_ssectors = find_rel("SSECTORS");
    size_t idx_nodes = find_rel("NODES");
    size_t idx_sectors = find_rel("SECTORS");

    if (idx_linedefs == static_cast<size_t>(-1) ||
        idx_sidedefs == static_cast<size_t>(-1) ||
        idx_vertexes == static_cast<size_t>(-1) ||
        idx_segs == static_cast<size_t>(-1) ||
        idx_ssectors == static_cast<size_t>(-1) ||
        idx_nodes == static_cast<size_t>(-1) ||
        idx_sectors == static_cast<size_t>(-1)) {
        if (error_out) *error_out = "Map '" + map_name + "' is missing required lumps";
        return false;
    }

    MapData map;
    map.name = map_name;
    map.is_procedural = false;

    // VERTEXES (4 bytes each: int16 x, int16 y)
    {
        const uint8_t* p = wad.LumpData(idx_vertexes);
        size_t count = wad.LumpSize(idx_vertexes) / 4;
        map.vertices.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            map.vertices.push_back({
                static_cast<double>(WadArchive::ReadI16(p + i * 4)),
                static_cast<double>(WadArchive::ReadI16(p + i * 4 + 2))
            });
        }
    }

    // SECTORS (26 bytes each)
    {
        const uint8_t* p = wad.LumpData(idx_sectors);
        size_t count = wad.LumpSize(idx_sectors) / 26;
        map.sectors.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            const uint8_t* e = p + i * 26;
            Sector s;
            s.floor_height = static_cast<double>(WadArchive::ReadI16(e));
            s.ceil_height = static_cast<double>(WadArchive::ReadI16(e + 2));
            s.base_floor = s.floor_height;
            s.base_ceil = s.ceil_height;
            s.floor_tex = WadArchive::ReadName8(e + 4);
            s.ceil_tex = WadArchive::ReadName8(e + 12);
            s.light_level = Clamp<int>(WadArchive::ReadI16(e + 20), 0, 255);
            s.base_light = s.light_level;
            s.special = MapWadSectorSpecial(WadArchive::ReadI16(e + 22));
            s.tag = WadArchive::ReadI16(e + 24);
            map.sectors.push_back(std::move(s));
        }
    }

    // SIDEDEFS (30 bytes each)
    {
        const uint8_t* p = wad.LumpData(idx_sidedefs);
        size_t count = wad.LumpSize(idx_sidedefs) / 30;
        map.sidedefs.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            const uint8_t* e = p + i * 30;
            Sidedef sd;
            sd.offset_x = static_cast<double>(WadArchive::ReadI16(e));
            sd.offset_y = static_cast<double>(WadArchive::ReadI16(e + 2));
            sd.upper_tex = WadArchive::ReadName8(e + 4);
            sd.lower_tex = WadArchive::ReadName8(e + 12);
            sd.mid_tex = WadArchive::ReadName8(e + 20);
            sd.sector = WadArchive::ReadI16(e + 28);
            map.sidedefs.push_back(std::move(sd));
        }
    }

    // LINEDEFS (14 bytes each)
    {
        const uint8_t* p = wad.LumpData(idx_linedefs);
        size_t count = wad.LumpSize(idx_linedefs) / 14;
        map.linedefs.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            const uint8_t* e = p + i * 14;
            Linedef ld;
            ld.v1 = WadArchive::ReadU16(e);
            ld.v2 = WadArchive::ReadU16(e + 2);
            ld.flags = WadArchive::ReadU16(e + 4);
            ld.raw_special = WadArchive::ReadU16(e + 6);
            SpecialInfo si = MapWadLineSpecial(ld.raw_special);
            ld.special = si.special;
            ld.walk_trigger = si.walk_trigger;
            ld.one_shot = si.one_shot;
            ld.tag = WadArchive::ReadU16(e + 8);
            uint16_t s0 = WadArchive::ReadU16(e + 10);
            uint16_t s1 = WadArchive::ReadU16(e + 12);
            ld.front_side = (s0 == 0xFFFF) ? -1 : static_cast<int>(s0);
            ld.back_side = (s1 == 0xFFFF) ? -1 : static_cast<int>(s1);
            map.linedefs.push_back(std::move(ld));
        }
    }

    // SEGS (12 bytes each)
    {
        const uint8_t* p = wad.LumpData(idx_segs);
        size_t count = wad.LumpSize(idx_segs) / 12;
        map.segs.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            const uint8_t* e = p + i * 12;
            Seg seg;
            seg.v1 = WadArchive::ReadU16(e);
            seg.v2 = WadArchive::ReadU16(e + 2);
            int16_t bam = WadArchive::ReadI16(e + 4);
            seg.angle = static_cast<double>(bam) * (kPi / 32768.0);
            seg.linedef = WadArchive::ReadU16(e + 6);
            seg.side = WadArchive::ReadU16(e + 8);
            seg.offset = static_cast<double>(WadArchive::ReadI16(e + 10));

            if (seg.linedef >= 0 && static_cast<size_t>(seg.linedef) < map.linedefs.size()) {
                const auto& ld = map.linedefs[seg.linedef];
                int fs = (seg.side == 0) ? ld.front_side : ld.back_side;
                int bs = (seg.side == 0) ? ld.back_side : ld.front_side;
                if (fs >= 0 && static_cast<size_t>(fs) < map.sidedefs.size()) {
                    seg.front_sector = map.sidedefs[fs].sector;
                }
                if (bs >= 0 && static_cast<size_t>(bs) < map.sidedefs.size()) {
                    seg.back_sector = map.sidedefs[bs].sector;
                }
            }
            map.segs.push_back(std::move(seg));
        }
    }

    // SSECTORS (4 bytes each)
    {
        const uint8_t* p = wad.LumpData(idx_ssectors);
        size_t count = wad.LumpSize(idx_ssectors) / 4;
        map.subsectors.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            const uint8_t* e = p + i * 4;
            Subsector ss;
            ss.seg_count = WadArchive::ReadU16(e);
            ss.first_seg = WadArchive::ReadU16(e + 2);
            map.subsectors.push_back(ss);
        }
    }

    // NODES (28 bytes each)
    {
        const uint8_t* p = wad.LumpData(idx_nodes);
        size_t count = wad.LumpSize(idx_nodes) / 28;
        map.nodes.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            const uint8_t* e = p + i * 28;
            BspNode n;
            n.x = static_cast<double>(WadArchive::ReadI16(e));
            n.y = static_cast<double>(WadArchive::ReadI16(e + 2));
            n.dx = static_cast<double>(WadArchive::ReadI16(e + 4));
            n.dy = static_cast<double>(WadArchive::ReadI16(e + 6));
            for (int c = 0; c < 2; ++c) {
                for (int b = 0; b < 4; ++b) {
                    n.bbox[c][b] = static_cast<double>(WadArchive::ReadI16(e + 8 + c * 8 + b * 2));
                }
            }
            n.children[0] = WadArchive::ReadU16(e + 24);
            n.children[1] = WadArchive::ReadU16(e + 26);
            map.nodes.push_back(n);
        }
    }

    // THINGS (10 bytes each)
    if (idx_things != static_cast<size_t>(-1)) {
        const uint8_t* p = wad.LumpData(idx_things);
        size_t count = wad.LumpSize(idx_things) / 10;
        map.things.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            const uint8_t* e = p + i * 10;
            MapThing t;
            t.x = static_cast<double>(WadArchive::ReadI16(e));
            t.y = static_cast<double>(WadArchive::ReadI16(e + 2));
            t.angle = DegreesToRadians(static_cast<double>(WadArchive::ReadI16(e + 4)));
            t.type = WadArchive::ReadU16(e + 6);
            t.flags = WadArchive::ReadU16(e + 8);
            map.things.push_back(t);
        }
    }

    // Detect and initialize real WAD door sectors (lowest adjacent ceiling - 4)
    auto init_door_sector = [&](int sec_idx) {
        if (sec_idx < 0 || static_cast<size_t>(sec_idx) >= map.sectors.size()) return;
        Sector& s = map.sectors[sec_idx];
        s.is_door = true;
        double min_adj_ceil = 1e9;
        for (const auto& l : map.linedefs) {
            if (l.front_side < 0 || l.back_side < 0) continue;
            int fs = map.sidedefs[l.front_side].sector;
            int bs = map.sidedefs[l.back_side].sector;
            if (fs == sec_idx && bs >= 0 && static_cast<size_t>(bs) < map.sectors.size()) {
                min_adj_ceil = std::min(min_adj_ceil, map.sectors[bs].ceil_height);
            } else if (bs == sec_idx && fs >= 0 && static_cast<size_t>(fs) < map.sectors.size()) {
                min_adj_ceil = std::min(min_adj_ceil, map.sectors[fs].ceil_height);
            }
        }
        if (min_adj_ceil < 1e8 && min_adj_ceil > s.floor_height + 8.0) {
            s.base_ceil = min_adj_ceil - 4.0;
        } else {
            s.base_ceil = s.floor_height + 104.0;
        }
        s.door_open = (s.ceil_height > s.floor_height + 4.0);
        s.door_target = s.ceil_height;
    };

    auto init_lift_sector = [&](int sec_idx) {
        if (sec_idx < 0 || static_cast<size_t>(sec_idx) >= map.sectors.size()) return;
        Sector& s = map.sectors[sec_idx];
        s.is_lift = true;
        double min_adj_floor = s.floor_height;
        for (const auto& l : map.linedefs) {
            if (l.front_side < 0 || l.back_side < 0) continue;
            int fs = map.sidedefs[l.front_side].sector;
            int bs = map.sidedefs[l.back_side].sector;
            if (fs == sec_idx && bs >= 0 && static_cast<size_t>(bs) < map.sectors.size()) {
                min_adj_floor = std::min(min_adj_floor, map.sectors[bs].floor_height);
            } else if (bs == sec_idx && fs >= 0 && static_cast<size_t>(fs) < map.sectors.size()) {
                min_adj_floor = std::min(min_adj_floor, map.sectors[fs].floor_height);
            }
        }
        s.lift_low = min_adj_floor;
        s.lift_down = false;
        s.lift_timer = 0;
    };

    for (const auto& ld : map.linedefs) {
        if (ld.special == LineSpecial::DoorNormal ||
            ld.special == LineSpecial::DoorYellowKey ||
            ld.special == LineSpecial::DoorBlueKey ||
            ld.special == LineSpecial::DoorRedKey) {
            if (ld.tag == 0 && ld.back_side >= 0 &&
                static_cast<size_t>(ld.back_side) < map.sidedefs.size()) {
                init_door_sector(map.sidedefs[ld.back_side].sector);
            } else if (ld.tag > 0) {
                for (size_t si = 0; si < map.sectors.size(); ++si) {
                    if (map.sectors[si].tag == ld.tag) {
                        init_door_sector(static_cast<int>(si));
                    }
                }
            }
        } else if (ld.special == LineSpecial::LiftLower && ld.tag > 0) {
            for (size_t si = 0; si < map.sectors.size(); ++si) {
                if (map.sectors[si].tag == ld.tag) {
                    init_lift_sector(static_cast<int>(si));
                }
            }
        }
    }

    map.ComputeBounds();
    out = std::move(map);
    return true;
}

} // namespace doom
