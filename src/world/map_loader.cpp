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
    bool gun_trigger = false;
    bool one_shot = false;
    bool manual_door = false;
    bool stay_open = false;
    bool fast = false;
    bool monster_only = false;
    int target_mode = 0;
    int required_key = 0; // 0=none, 1=blue, 2=yellow, 3=red
};

SpecialInfo MapWadLineSpecial(int raw) {
    SpecialInfo si;
    switch (raw) {
        // Manual Doors (DR / D1)
        case 1:   si.special = LineSpecial::DoorNormal; si.manual_door = true; break;
        case 31:  si.special = LineSpecial::DoorNormal; si.manual_door = true; si.one_shot = true; si.stay_open = true; break;
        case 117: si.special = LineSpecial::DoorNormal; si.manual_door = true; si.fast = true; break;
        case 118: si.special = LineSpecial::DoorNormal; si.manual_door = true; si.one_shot = true; si.stay_open = true; si.fast = true; break;

        // Locked Manual Doors (DR / D1)
        case 26: si.special = LineSpecial::DoorBlueKey;   si.manual_door = true; si.required_key = 1; break;
        case 32: si.special = LineSpecial::DoorBlueKey;   si.manual_door = true; si.one_shot = true; si.stay_open = true; si.required_key = 1; break;
        case 27: si.special = LineSpecial::DoorYellowKey; si.manual_door = true; si.required_key = 2; break;
        case 34: si.special = LineSpecial::DoorYellowKey; si.manual_door = true; si.one_shot = true; si.stay_open = true; si.required_key = 2; break;
        case 28: si.special = LineSpecial::DoorRedKey;    si.manual_door = true; si.required_key = 3; break;
        case 33: si.special = LineSpecial::DoorRedKey;    si.manual_door = true; si.one_shot = true; si.stay_open = true; si.required_key = 3; break;

        // Remote Switch Doors (SR / S1)
        case 63:  si.special = LineSpecial::DoorNormal; break;
        case 29:  si.special = LineSpecial::DoorNormal; si.one_shot = true; break;
        case 61:  si.special = LineSpecial::DoorNormal; si.stay_open = true; break;
        case 103: si.special = LineSpecial::DoorNormal; si.one_shot = true; si.stay_open = true; break;
        case 114: si.special = LineSpecial::DoorNormal; si.fast = true; break;
        case 111: si.special = LineSpecial::DoorNormal; si.one_shot = true; si.fast = true; break;
        case 115: si.special = LineSpecial::DoorNormal; si.stay_open = true; si.fast = true; break;
        case 112: si.special = LineSpecial::DoorNormal; si.one_shot = true; si.stay_open = true; si.fast = true; break;
        case 42:  si.special = LineSpecial::DoorClose; break;
        case 50:  si.special = LineSpecial::DoorClose; si.one_shot = true; break;
        case 116: si.special = LineSpecial::DoorClose; si.fast = true; break;
        case 113: si.special = LineSpecial::DoorClose; si.one_shot = true; si.fast = true; break;

        // Locked Remote Switch Doors (blazing, stay open)
        case 99:  si.special = LineSpecial::DoorBlueKey;   si.stay_open = true; si.fast = true; si.required_key = 1; break;
        case 133: si.special = LineSpecial::DoorBlueKey;   si.one_shot = true; si.stay_open = true; si.fast = true; si.required_key = 1; break;
        case 134: si.special = LineSpecial::DoorRedKey;    si.stay_open = true; si.fast = true; si.required_key = 3; break;
        case 135: si.special = LineSpecial::DoorRedKey;    si.one_shot = true; si.stay_open = true; si.fast = true; si.required_key = 3; break;
        case 136: si.special = LineSpecial::DoorYellowKey; si.stay_open = true; si.fast = true; si.required_key = 2; break;
        case 137: si.special = LineSpecial::DoorYellowKey; si.one_shot = true; si.stay_open = true; si.fast = true; si.required_key = 2; break;

        // Walkover Doors (WR / W1)
        case 90:  si.special = LineSpecial::DoorNormal; si.walk_trigger = true; break;
        case 4:   si.special = LineSpecial::DoorNormal; si.walk_trigger = true; si.one_shot = true; break;
        case 86:  si.special = LineSpecial::DoorNormal; si.walk_trigger = true; si.stay_open = true; break;
        case 2:   si.special = LineSpecial::DoorNormal; si.walk_trigger = true; si.one_shot = true; si.stay_open = true; break;
        case 16:  si.special = LineSpecial::DoorNormal; si.walk_trigger = true; si.one_shot = true; break;
        case 75:  si.special = LineSpecial::DoorClose;  si.walk_trigger = true; break;
        case 76:  si.special = LineSpecial::DoorClose;  si.walk_trigger = true; break;
        case 105: si.special = LineSpecial::DoorNormal; si.walk_trigger = true; si.fast = true; break;
        case 108: si.special = LineSpecial::DoorNormal; si.walk_trigger = true; si.one_shot = true; si.fast = true; break;
        case 106: si.special = LineSpecial::DoorNormal; si.walk_trigger = true; si.stay_open = true; si.fast = true; break;
        case 109: si.special = LineSpecial::DoorNormal; si.walk_trigger = true; si.one_shot = true; si.stay_open = true; si.fast = true; break;
        case 3:   si.special = LineSpecial::DoorClose;  si.walk_trigger = true; si.one_shot = true; break;
        case 107: si.special = LineSpecial::DoorClose;  si.walk_trigger = true; si.fast = true; break;
        case 110: si.special = LineSpecial::DoorClose;  si.walk_trigger = true; si.one_shot = true; si.fast = true; break;

        // Gun-triggered Doors (GR)
        case 46: si.special = LineSpecial::DoorNormal; si.gun_trigger = true; si.stay_open = true; break;

        // Exits
        case 11: case 51:  si.special = LineSpecial::ExitLevel; si.one_shot = true; break;
        case 52: case 124: si.special = LineSpecial::ExitLevel; si.walk_trigger = true; si.one_shot = true; break;

        // Lifts
        case 62:  si.special = LineSpecial::LiftLower; break;
        case 123: si.special = LineSpecial::LiftLower; si.fast = true; break;
        case 21:  si.special = LineSpecial::LiftLower; si.one_shot = true; break;
        case 122: si.special = LineSpecial::LiftLower; si.one_shot = true; si.fast = true; break;
        case 88:  si.special = LineSpecial::LiftLower; si.walk_trigger = true; break;
        case 120: si.special = LineSpecial::LiftLower; si.walk_trigger = true; si.fast = true; break;
        case 10:  si.special = LineSpecial::LiftLower; si.walk_trigger = true; si.one_shot = true; break;
        case 121: si.special = LineSpecial::LiftLower; si.walk_trigger = true; si.one_shot = true; si.fast = true; break;
        case 87:  si.special = LineSpecial::LiftPerpetual; si.walk_trigger = true; break;
        case 89:  si.special = LineSpecial::LiftStop; si.walk_trigger = true; break;

        // Floor Lower (target_mode: 0=lowest adj, 1=highest adj, 2=highest adj + 8)
        case 37: case 38: si.special = LineSpecial::FloorLower; si.walk_trigger = true; si.one_shot = true; si.target_mode = 0; break;
        case 19:          si.special = LineSpecial::FloorLower; si.walk_trigger = true; si.one_shot = true; si.target_mode = 1; break;
        case 36:          si.special = LineSpecial::FloorLower; si.walk_trigger = true; si.one_shot = true; si.fast = true; si.target_mode = 2; break;
        case 82:          si.special = LineSpecial::FloorLower; si.walk_trigger = true; si.target_mode = 0; break;
        case 83:          si.special = LineSpecial::FloorLower; si.walk_trigger = true; si.target_mode = 1; break;
        case 98:          si.special = LineSpecial::FloorLower; si.walk_trigger = true; si.fast = true; si.target_mode = 2; break;
        case 60:          si.special = LineSpecial::FloorLower; si.target_mode = 0; break;
        case 45:          si.special = LineSpecial::FloorLower; si.target_mode = 1; break;
        case 70:          si.special = LineSpecial::FloorLower; si.fast = true; si.target_mode = 2; break;
        case 23:          si.special = LineSpecial::FloorLower; si.one_shot = true; si.target_mode = 0; break;
        case 102:         si.special = LineSpecial::FloorLower; si.one_shot = true; si.target_mode = 1; break;
        case 71:          si.special = LineSpecial::FloorLower; si.one_shot = true; si.fast = true; si.target_mode = 2; break;

        // Floor Raise (target_mode: 0=next higher, 1=lowest ceil, 2=lowest ceil-8, 3=+24, 4=+32, 5=+512, 6=shortest lower tex)
        case 22: case 119: si.special = LineSpecial::FloorRaise; si.walk_trigger = true; si.one_shot = true; si.target_mode = 0; break;
        case 5:            si.special = LineSpecial::FloorRaise; si.walk_trigger = true; si.one_shot = true; si.target_mode = 1; break;
        case 56:           si.special = LineSpecial::FloorRaise; si.walk_trigger = true; si.one_shot = true; si.target_mode = 2; break;
        case 59:           si.special = LineSpecial::FloorRaise; si.walk_trigger = true; si.one_shot = true; si.target_mode = 3; break;
        case 58:           si.special = LineSpecial::FloorRaise; si.walk_trigger = true; si.one_shot = true; si.target_mode = 3; break;
        case 30:           si.special = LineSpecial::FloorRaise; si.walk_trigger = true; si.one_shot = true; si.target_mode = 6; break;
        case 95:           si.special = LineSpecial::FloorRaise; si.walk_trigger = true; si.target_mode = 0; break;
        case 91:           si.special = LineSpecial::FloorRaise; si.walk_trigger = true; si.target_mode = 1; break;
        case 94:           si.special = LineSpecial::FloorRaise; si.walk_trigger = true; si.target_mode = 2; break;
        case 68: case 69:  si.special = LineSpecial::FloorRaise; si.target_mode = 0; break;
        case 64:           si.special = LineSpecial::FloorRaise; si.target_mode = 1; break;
        case 65:           si.special = LineSpecial::FloorRaise; si.target_mode = 2; break;
        case 66:           si.special = LineSpecial::FloorRaise; si.target_mode = 3; break;
        case 67:           si.special = LineSpecial::FloorRaise; si.target_mode = 4; break;
        case 14:           si.special = LineSpecial::FloorRaise; si.one_shot = true; si.target_mode = 4; break;
        case 18: case 20:  si.special = LineSpecial::FloorRaise; si.one_shot = true; si.target_mode = 0; break;
        case 131:          si.special = LineSpecial::FloorRaise; si.one_shot = true; si.fast = true; si.target_mode = 0; break;
        case 101:          si.special = LineSpecial::FloorRaise; si.one_shot = true; si.target_mode = 1; break;
        case 15:           si.special = LineSpecial::FloorRaise; si.one_shot = true; si.target_mode = 3; break;
        case 140:          si.special = LineSpecial::FloorRaise; si.one_shot = true; si.target_mode = 5; break;
        case 24:           si.special = LineSpecial::FloorRaise; si.gun_trigger = true; si.one_shot = true; si.target_mode = 1; break;
        case 47:           si.special = LineSpecial::FloorRaise; si.gun_trigger = true; si.one_shot = true; si.target_mode = 0; break;
        case 9:            si.special = LineSpecial::Donut; si.one_shot = true; break;

        // Ceilings (target_mode: 0=raise to highest adj, 1=lower to floor+8)
        case 40: si.special = LineSpecial::CeilingMove; si.walk_trigger = true; si.one_shot = true; si.target_mode = 0; break;
        case 44: si.special = LineSpecial::CeilingMove; si.walk_trigger = true; si.one_shot = true; si.target_mode = 1; break;

        // Stairs (target_mode = step height)
        case 7:   si.special = LineSpecial::StairsBuild; si.one_shot = true; si.target_mode = 8; break;
        case 8:   si.special = LineSpecial::StairsBuild; si.walk_trigger = true; si.one_shot = true; si.target_mode = 8; break;
        case 100: si.special = LineSpecial::StairsBuild; si.walk_trigger = true; si.one_shot = true; si.fast = true; si.target_mode = 16; break;
        case 127: si.special = LineSpecial::StairsBuild; si.one_shot = true; si.fast = true; si.target_mode = 16; break;

        // Crushers (target_mode: 1=slow, 2=fast)
        case 49:  si.special = LineSpecial::CrusherStart; si.one_shot = true; si.target_mode = 1; break;
        case 25:  si.special = LineSpecial::CrusherStart; si.walk_trigger = true; si.one_shot = true; si.target_mode = 1; break;
        case 141: si.special = LineSpecial::CrusherStart; si.walk_trigger = true; si.one_shot = true; si.target_mode = 1; break;
        case 73:  si.special = LineSpecial::CrusherStart; si.walk_trigger = true; si.target_mode = 1; break;
        case 77:  si.special = LineSpecial::CrusherStart; si.walk_trigger = true; si.target_mode = 2; break;
        case 74:  si.special = LineSpecial::CrusherStop;  si.walk_trigger = true; break;

        // Lights
        case 13:  si.special = LineSpecial::LightOn;      si.walk_trigger = true; si.one_shot = true; break;
        case 35:  si.special = LineSpecial::LightOff;     si.walk_trigger = true; si.one_shot = true; break;
        case 104: si.special = LineSpecial::LightDarkest; si.walk_trigger = true; si.one_shot = true; break;
        case 138: si.special = LineSpecial::LightOn;      break;
        case 139: si.special = LineSpecial::LightOff;     break;

        // Teleporters (125/126 are monster-only)
        case 97:  si.special = LineSpecial::Teleport; si.walk_trigger = true; break;
        case 39:  si.special = LineSpecial::Teleport; si.walk_trigger = true; si.one_shot = true; break;
        case 126: si.special = LineSpecial::Teleport; si.walk_trigger = true; si.monster_only = true; break;
        case 125: si.special = LineSpecial::Teleport; si.walk_trigger = true; si.one_shot = true; si.monster_only = true; break;

        default: break;
    }
    return si;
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
            s.orig_floor = s.floor_height;
            s.orig_ceil = s.ceil_height;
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
            ld.gun_trigger = si.gun_trigger;
            ld.one_shot = si.one_shot;
            ld.manual_door = si.manual_door;
            ld.stay_open = si.stay_open;
            ld.fast = si.fast;
            ld.monster_only = si.monster_only;
            ld.target_mode = si.target_mode;
            ld.required_key = si.required_key;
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
        // Keep doors that begin the map open from slamming shut on tic 1.
        s.door_stay_open = s.door_open;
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
        s.lift_high = s.floor_height;
        s.lift_down = false;
        s.lift_timer = 0;
    };

    for (const auto& ld : map.linedefs) {
        if (ld.special == LineSpecial::DoorNormal ||
            ld.special == LineSpecial::DoorYellowKey ||
            ld.special == LineSpecial::DoorBlueKey ||
            ld.special == LineSpecial::DoorRedKey ||
            ld.special == LineSpecial::DoorClose) {
            if ((ld.manual_door || ld.tag == 0) && ld.back_side >= 0 &&
                static_cast<size_t>(ld.back_side) < map.sidedefs.size()) {
                init_door_sector(map.sidedefs[ld.back_side].sector);
            } else if (ld.tag > 0) {
                for (size_t si = 0; si < map.sectors.size(); ++si) {
                    if (map.sectors[si].tag == ld.tag) {
                        init_door_sector(static_cast<int>(si));
                    }
                }
            }
        } else if ((ld.special == LineSpecial::LiftLower ||
                    ld.special == LineSpecial::LiftPerpetual) && ld.tag > 0) {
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
