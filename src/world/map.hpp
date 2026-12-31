#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace doom {

constexpr uint16_t kSubsectorFlag = 0x8000;

// Linedef flags (standard DOOM bits)
constexpr uint16_t kLineBlocking = 0x0001;
constexpr uint16_t kLineTwoSided = 0x0004;
constexpr uint16_t kLineDontPegTop = 0x0008;
constexpr uint16_t kLineDontPegBottom = 0x0010;
constexpr uint16_t kLineSecret = 0x0020;

enum class SectorSpecial : uint8_t {
    None = 0,
    Flicker = 1,
    Pulse = 2,
    Strobe = 3,
    DamageFloor = 4, // acid/lava
};

enum class LineSpecial : uint8_t {
    None = 0,
    DoorNormal = 1,     // press Use to open, closes after delay
    DoorYellowKey = 2,  // requires yellow key
    DoorBlueKey = 3,    // requires blue key
    DoorRedKey = 4,     // requires red key
    ExitLevel = 5,      // press Use or walk over to finish level
    LiftLower = 6,      // temporarily lowers floor
    FloorLower = 7,     // lowers sector floor to neighbor
    FloorRaise = 8,     // raises sector floor to neighbor
    Teleport = 9,       // warps player to Teleport Destination in matching tag sector
};

struct Vertex {
    double x = 0.0;
    double y = 0.0;
};

struct Sector {
    double floor_height = 0.0;
    double ceil_height = 128.0;
    std::string floor_tex;
    std::string ceil_tex;
    int light_level = 192; // 0..255
    SectorSpecial special = SectorSpecial::None;
    int tag = 0;

    // Runtime dynamic state
    int base_light = 192;
    double base_floor = 0.0;
    double base_ceil = 128.0;
    bool is_door = false;
    bool door_open = false;
    double door_target = 0.0;
    int door_timer = 0; // tics to stay open

    bool is_lift = false;
    bool lift_down = false;
    double lift_low = 0.0;
    int lift_timer = 0;

    bool floor_moving = false;
    double floor_target = 0.0;
    double floor_speed = 2.0;
};

struct Sidedef {
    double offset_x = 0.0;
    double offset_y = 0.0;
    std::string upper_tex;
    std::string lower_tex;
    std::string mid_tex;
    int sector = -1;
};

struct Linedef {
    int v1 = -1;
    int v2 = -1;
    uint16_t flags = 0;
    LineSpecial special = LineSpecial::None;
    int raw_special = 0; // original WAD special code if loaded from WAD
    int tag = 0;
    int front_side = -1;
    int back_side = -1;
    bool seen = false;         // automap discovery flag
    bool walk_trigger = false; // W1/WR walk-over trigger
    bool one_shot = false;     // W1/S1/D1 single-use trigger
    bool triggered = false;    // already fired if one_shot
};

struct Seg {
    int v1 = -1;
    int v2 = -1;
    double angle = 0.0;
    int linedef = -1;
    int side = 0; // 0 = front, 1 = back
    double offset = 0.0;
    int front_sector = -1;
    int back_sector = -1;
};

struct Subsector {
    int first_seg = 0;
    int seg_count = 0;
};

struct BspNode {
    // Partition line
    double x = 0.0;
    double y = 0.0;
    double dx = 0.0;
    double dy = 0.0;
    // Bounding boxes: [top, bottom, left, right] for right(0) and left(1) children
    double bbox[2][4] = {};
    // Child index: if bit 0x8000 is set, low 15 bits index into subsectors
    uint16_t children[2] = {0, 0}; // 0 = right (front), 1 = left (back)
};

struct MapThing {
    double x = 0.0;
    double y = 0.0;
    double angle = 0.0; // radians
    int type = 0;
    int flags = 0;
};

struct MapData {
    std::string name;
    bool is_procedural = false;

    std::vector<Vertex> vertices;
    std::vector<Sector> sectors;
    std::vector<Sidedef> sidedefs;
    std::vector<Linedef> linedefs;
    std::vector<Seg> segs;
    std::vector<Subsector> subsectors;
    std::vector<BspNode> nodes;
    std::vector<MapThing> things;

    // Bounding box for automap framing
    double min_x = 0.0, max_x = 0.0;
    double min_y = 0.0, max_y = 0.0;

    void ComputeBounds() {
        if (vertices.empty()) {
            min_x = max_x = min_y = max_y = 0.0;
            return;
        }
        min_x = max_x = vertices[0].x;
        min_y = max_y = vertices[0].y;
        for (const auto& v : vertices) {
            min_x = std::min(min_x, v.x);
            max_x = std::max(max_x, v.x);
            min_y = std::min(min_y, v.y);
            max_y = std::max(max_y, v.y);
        }
    }

    // Traverses the BSP tree to find the subsector containing (px, py).
    int PointInSubsector(double px, double py) const {
        if (nodes.empty()) return 0;
        uint16_t nodenum = static_cast<uint16_t>(nodes.size() - 1);
        int guard = 0;
        while ((nodenum & kSubsectorFlag) == 0 && guard++ < 4096) {
            if (nodenum >= nodes.size()) return 0;
            const BspNode& n = nodes[nodenum];
            double cross = n.dx * (py - n.y) - n.dy * (px - n.x);
            // Match DOOM's R_PointOnSide: cross >= 0 -> left(back)=1, else right(front)=0
            int side = (cross >= 0.0) ? 1 : 0;
            nodenum = n.children[side];
        }
        int ss = nodenum & ~kSubsectorFlag;
        return (ss >= 0 && static_cast<size_t>(ss) < subsectors.size()) ? ss : 0;
    }

    // Returns the sector index at (px, py).
    int PointInSector(double px, double py) const {
        if (subsectors.empty() || segs.empty()) return -1;
        int ss_idx = PointInSubsector(px, py);
        const auto& ss = subsectors[ss_idx];
        if (ss.seg_count <= 0 || ss.first_seg < 0 ||
            static_cast<size_t>(ss.first_seg) >= segs.size()) {
            return -1;
        }
        return segs[ss.first_seg].front_sector;
    }
};

} // namespace doom
