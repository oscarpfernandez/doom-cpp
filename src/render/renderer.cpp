#include "render/renderer.hpp"

#include "core/math.hpp"

#include <algorithm>
#include <cmath>

namespace doom {

namespace {

constexpr double kNearClip = 1.0;

uint32_t HashColor(const std::string& name) {
    uint32_t h = 2166136261u;
    for (char c : name) {
        h ^= static_cast<unsigned char>(c);
        h *= 16777619u;
    }
    return PackRGBA(
        static_cast<uint8_t>(64 + (h & 0x7F)),
        static_cast<uint8_t>(64 + ((h >> 8) & 0x7F)),
        static_cast<uint8_t>(64 + ((h >> 16) & 0x7F)));
}

} // namespace

SoftwareRenderer::SoftwareRenderer() = default;

uint32_t SoftwareRenderer::ApplyLight(uint32_t argb, int light, double depth) {
    // Classic DOOM distance-diminishing light curve (darker far away, crisp up close)
    double base = Clamp(static_cast<double>(light) / 255.0, 0.08, 1.0);
    double fog = Clamp(depth / 780.0, 0.0, 0.85);
    double shade = Clamp(base * (1.0 - fog * 0.78) + 0.06, 0.06, 1.15);

    uint32_t r = static_cast<uint32_t>(((argb >> 16) & 0xFF) * shade);
    uint32_t g = static_cast<uint32_t>(((argb >> 8) & 0xFF) * shade);
    uint32_t b = static_cast<uint32_t>((argb & 0xFF) * shade);
    return PackRGBA(
        static_cast<uint8_t>(std::min(255u, r)),
        static_cast<uint8_t>(std::min(255u, g)),
        static_cast<uint8_t>(std::min(255u, b)));
}

void SoftwareRenderer::RenderScene(Framebuffer& fb, MapData& map, const DoomAssets& assets,
                                   const RenderCamera& cam,
                                   const std::vector<RenderSprite>& sprites) {
    fb_ = &fb;
    map_ = &map;
    assets_ = &assets;
    cam_ = cam;
    view_h_ = Clamp(cam.view_height, 32, fb.Height());
    focal_ = static_cast<double>(fb.Width()) * 0.5;
    center_y_ = static_cast<double>(view_h_) * 0.5;
    cos_yaw_ = std::cos(cam.yaw);
    sin_yaw_ = std::sin(cam.yaw);

    // Reset per-column occlusion windows
    ceiling_clip_.fill(0);
    floor_clip_.fill(view_h_ - 1);
    solid_col_.fill(false);
    solid_count_ = 0;
    draw_clips_.clear();
    draw_clips_.reserve(256);
    masked_segs_.clear();

    segs_visited_ = 0;
    subsectors_visited_ = 0;
    sprites_drawn_ = 0;

    // Dark fallback background in case of open/degenerate map areas
    fb.FillRect(0, 0, fb.Width(), view_h_, PackRGBA(12, 10, 14));

    if (!map.nodes.empty()) {
        RenderBspNode(static_cast<uint16_t>(map.nodes.size() - 1));
    } else if (!map.subsectors.empty()) {
        for (size_t i = 0; i < map.subsectors.size(); ++i) {
            RenderSubsector(static_cast<int>(i));
        }
    }

    // Render masked two-sided mid-textures and billboard sprites together with
    // exact per-column depth sorting and alpha blending for multi-layer scenes.
    DrawLayered(sprites);
}

std::string SoftwareRenderer::AnimateFlatName(const std::string& name) const {
    int phase = (cam_.tick_count / 8);
    if (name == "NUKAGE1" || name == "NUKAGE2" || name == "NUKAGE3") {
        static const char* kFrames[] = {"NUKAGE1", "NUKAGE2", "NUKAGE3"};
        return kFrames[phase % 3];
    }
    if (name == "FWATER1" || name == "FWATER2" || name == "FWATER3" || name == "FWATER4") {
        static const char* kFrames[] = {"FWATER1", "FWATER2", "FWATER3", "FWATER4"};
        return kFrames[phase % 4];
    }
    if (name == "LAVA1" || name == "LAVA2" || name == "LAVA3" || name == "LAVA4") {
        static const char* kFrames[] = {"LAVA1", "LAVA2", "LAVA3", "LAVA4"};
        return kFrames[phase % 4];
    }
    if (name == "BLOOD1" || name == "BLOOD2" || name == "BLOOD3") {
        static const char* kFrames[] = {"BLOOD1", "BLOOD2", "BLOOD3"};
        return kFrames[phase % 3];
    }
    if (name == "SLIME01" || name == "SLIME02" || name == "SLIME03" || name == "SLIME04") {
        static const char* kFrames[] = {"SLIME01", "SLIME02", "SLIME03", "SLIME04"};
        return kFrames[phase % 4];
    }
    return name;
}

std::string SoftwareRenderer::AnimateWallName(const std::string& name) const {
    int phase = (cam_.tick_count / 8);
    if (name == "SLADRIP1" || name == "SLADRIP2" || name == "SLADRIP3") {
        static const char* kFrames[] = {"SLADRIP1", "SLADRIP2", "SLADRIP3"};
        return kFrames[phase % 3];
    }
    if (name == "BLODGR1" || name == "BLODGR2" || name == "BLODGR3" || name == "BLODGR4") {
        static const char* kFrames[] = {"BLODGR1", "BLODGR2", "BLODGR3", "BLODGR4"};
        return kFrames[phase % 4];
    }
    if (name == "GSTFONT1" || name == "GSTFONT2" || name == "GSTFONT3") {
        static const char* kFrames[] = {"GSTFONT1", "GSTFONT2", "GSTFONT3"};
        return kFrames[phase % 3];
    }
    if (name == "FIREMAG1" || name == "FIREMAG2" || name == "FIREMAG3") {
        static const char* kFrames[] = {"FIREMAG1", "FIREMAG2", "FIREMAG3"};
        return kFrames[phase % 3];
    }
    return name;
}

void SoftwareRenderer::RenderBspNode(uint16_t nodenum) {
    if (solid_count_ >= kScreenWidth) return;

    if (nodenum & kSubsectorFlag) {
        int ss_idx = nodenum & ~kSubsectorFlag;
        if (ss_idx >= 0 && static_cast<size_t>(ss_idx) < map_->subsectors.size()) {
            RenderSubsector(ss_idx);
        }
        return;
    }

    if (nodenum >= map_->nodes.size()) return;
    const BspNode& node = map_->nodes[nodenum];

    double cross = node.dx * (cam_.y - node.y) - node.dy * (cam_.x - node.x);
    int near_side = (cross >= 0.0) ? 1 : 0;

    // Front-to-back traversal: visit near child first, then far child
    RenderBspNode(node.children[near_side]);
    if (solid_count_ < kScreenWidth) {
        RenderBspNode(node.children[near_side ^ 1]);
    }
}

void SoftwareRenderer::RenderSubsector(int ss_idx) {
    ++subsectors_visited_;
    const Subsector& ss = map_->subsectors[ss_idx];
    for (int i = 0; i < ss.seg_count; ++i) {
        int idx = ss.first_seg + i;
        if (idx >= 0 && static_cast<size_t>(idx) < map_->segs.size()) {
            AddLineSeg(map_->segs[idx]);
        }
    }
}

void SoftwareRenderer::DrawWallColumn(int x, int y1, int y2, const Image* tex,
                                      double u_world, double v_top_world, double z_top_world,
                                      double depth, int light, uint32_t fallback_rgb) {
    if (y1 > y2) return;
    int cy1 = std::max(y1, ceiling_clip_[x]);
    int cy2 = std::min(y2, floor_clip_[x]);
    if (cy1 > cy2) return;

    uint32_t* pixels = fb_->Data();
    int w = fb_->Width();

    if (!tex || tex->Empty()) {
        uint32_t col = ApplyLight(fallback_rgb, light, depth);
        for (int y = cy1; y <= cy2; ++y) {
            pixels[y * w + x] = col;
        }
        return;
    }

    int tx = static_cast<int>(std::floor(u_world)) % tex->width;
    if (tx < 0) tx += tex->width;

    double step_v = depth / focal_;
    double v_cur = v_top_world + (static_cast<double>(cy1) - z_top_world) * step_v;
    int th = tex->height;

    for (int y = cy1; y <= cy2; ++y) {
        int ty = static_cast<int>(std::floor(v_cur)) % th;
        if (ty < 0) ty += th;
        uint32_t sample = tex->pixels[static_cast<size_t>(ty) * tex->width + tx];
        if ((sample >> 24) != 0) {
            pixels[y * w + x] = ApplyLight(sample, light, depth);
        } else {
            pixels[y * w + x] = ApplyLight(fallback_rgb, light, depth);
        }
        v_cur += step_v;
    }
}

void SoftwareRenderer::DrawFlatPixel(int x, int y, const Image* flat, double plane_z,
                                     int light, bool is_sky, uint32_t fallback_rgb) {
    uint32_t* pixels = fb_->Data();
    int w = fb_->Width();

    if (is_sky) {
        const Image* sky = assets_->FindTexture(cam_.sky_tex);
        if (!sky) sky = assets_->FindTexture("SKY1");
        if (sky && !sky->Empty()) {
            double col_angle = cam_.yaw - std::atan2(static_cast<double>(x) - focal_, focal_);
            col_angle = NormalizeAngle(col_angle);
            int sx = static_cast<int>((col_angle / kTwoPi) * sky->width * 4.0) % sky->width;
            if (sx < 0) sx += sky->width;
            int sy = Clamp(static_cast<int>((static_cast<double>(y) / 140.0) * sky->height),
                           0, sky->height - 1);
            pixels[y * w + x] = sky->pixels[static_cast<size_t>(sy) * sky->width + sx];
        } else {
            // Mars twilight gradient fallback
            double t = static_cast<double>(y) / std::max(1, view_h_);
            pixels[y * w + x] = PackRGBA(
                static_cast<uint8_t>(40 + t * 180),
                static_cast<uint8_t>(14 + t * 70),
                static_cast<uint8_t>(48 - t * 24));
        }
        return;
    }

    double dy = center_y_ - static_cast<double>(y);
    if (std::abs(dy) < 0.001) {
        pixels[y * w + x] = ApplyLight(fallback_rgb, light, 500.0);
        return;
    }

    double depth = ((plane_z - cam_.z) * focal_) / dy;
    if (depth <= 0.1 || depth > 4000.0) {
        pixels[y * w + x] = ApplyLight(fallback_rgb, light, 600.0);
        return;
    }

    double side = (static_cast<double>(x) - focal_) * (depth / focal_);
    double wx = cam_.x + cos_yaw_ * depth + sin_yaw_ * side;
    double wy = cam_.y + sin_yaw_ * depth - cos_yaw_ * side;

    if (flat && !flat->Empty()) {
        int fx = static_cast<int>(std::floor(wx)) % flat->width;
        int fy = static_cast<int>(std::floor(wy)) % flat->height;
        if (fx < 0) fx += flat->width;
        if (fy < 0) fy += flat->height;
        uint32_t sample = flat->pixels[static_cast<size_t>(fy) * flat->width + fx];
        pixels[y * w + x] = ApplyLight(sample, light, depth);
    } else {
        pixels[y * w + x] = ApplyLight(fallback_rgb, light, depth);
    }
}

void SoftwareRenderer::DrawFlatSpan(int x, int y1, int y2, const Image* flat, double plane_z,
                                    int light, bool is_sky, uint32_t fallback_rgb) {
    int cy1 = std::max(y1, ceiling_clip_[x]);
    int cy2 = std::min(y2, floor_clip_[x]);
    if (cy1 > cy2) return;
    for (int y = cy1; y <= cy2; ++y) {
        DrawFlatPixel(x, y, flat, plane_z, light, is_sky, fallback_rgb);
    }
}

void SoftwareRenderer::AddLineSeg(const Seg& seg) {
    ++segs_visited_;
    if (seg.v1 < 0 || seg.v2 < 0 ||
        static_cast<size_t>(seg.v1) >= map_->vertices.size() ||
        static_cast<size_t>(seg.v2) >= map_->vertices.size()) {
        return;
    }
    if (seg.front_sector < 0 || static_cast<size_t>(seg.front_sector) >= map_->sectors.size()) {
        return;
    }

    const Vertex& v1 = map_->vertices[seg.v1];
    const Vertex& v2 = map_->vertices[seg.v2];

    // Transform endpoints into camera space: depth = forward, side = right
    auto to_cam = [&](const Vertex& v) -> Vec2 {
        double rx = v.x - cam_.x;
        double ry = v.y - cam_.y;
        double depth = rx * cos_yaw_ + ry * sin_yaw_;
        double side = rx * sin_yaw_ - ry * cos_yaw_;
        return {side, depth};
    };

    Vec2 p1 = to_cam(v1);
    Vec2 p2 = to_cam(v2);

    // Reject completely behind near plane
    if (p1.y <= kNearClip && p2.y <= kNearClip) return;

    double seg_len = std::hypot(v2.x - v1.x, v2.y - v1.y);
    double u1 = seg.offset;
    double u2 = seg.offset + seg_len;

    // Clip against near plane
    if (p1.y < kNearClip) {
        double t = (kNearClip - p1.y) / (p2.y - p1.y);
        p1.x += t * (p2.x - p1.x);
        p1.y = kNearClip;
        u1 += t * (u2 - u1);
    } else if (p2.y < kNearClip) {
        double t = (kNearClip - p2.y) / (p1.y - p2.y);
        p2.x += t * (p1.x - p2.x);
        p2.y = kNearClip;
        u2 += t * (u1 - u2);
    }

    // Project to screen X
    double sx1 = focal_ + (p1.x / p1.y) * focal_;
    double sx2 = focal_ + (p2.x / p2.y) * focal_;

    // Back-face cull (front-facing segs run left-to-right on screen)
    if (sx1 >= sx2) return;

    // Screen horizontal bounds check
    int ix1 = static_cast<int>(std::ceil(sx1));
    int ix2 = static_cast<int>(std::floor(sx2));
    if (ix2 < 0 || ix1 >= kScreenWidth || ix1 > ix2) return;

    int cx1 = std::max(0, ix1);
    int cx2 = std::min(kScreenWidth - 1, ix2);

    // Mark linedef seen for automap
    if (seg.linedef >= 0 && static_cast<size_t>(seg.linedef) < map_->linedefs.size()) {
        map_->linedefs[seg.linedef].seen = true;
    }

    // Look up sectors & sidedef
    const Sector& front = map_->sectors[seg.front_sector];
    const Sector* back = (seg.back_sector >= 0 &&
                          static_cast<size_t>(seg.back_sector) < map_->sectors.size())
                             ? &map_->sectors[seg.back_sector]
                             : nullptr;

    const Sidedef* side_def = nullptr;
    const Linedef* line_def = nullptr;
    if (seg.linedef >= 0 && static_cast<size_t>(seg.linedef) < map_->linedefs.size()) {
        line_def = &map_->linedefs[seg.linedef];
        int sd_idx = (seg.side == 0) ? line_def->front_side : line_def->back_side;
        if (sd_idx >= 0 && static_cast<size_t>(sd_idx) < map_->sidedefs.size()) {
            side_def = &map_->sidedefs[sd_idx];
        }
    }

    double u_off = side_def ? side_def->offset_x : 0.0;
    if (line_def && line_def->raw_special == 48) {
        u_off += static_cast<double>(cam_.tick_count); // Classic DOOM left-scrolling wall
    }
    double v_off = side_def ? side_def->offset_y : 0.0;
    int light = Clamp(front.light_level + cam_.extra_light, 0, 255);

    const Image* floor_flat = assets_->FindFlat(AnimateFlatName(front.floor_tex));
    const Image* ceil_flat = assets_->FindFlat(AnimateFlatName(front.ceil_tex));
    bool front_sky = (front.ceil_tex == "F_SKY1" || front.ceil_tex == "SKY1");
    bool back_sky = back && (back->ceil_tex == "F_SKY1" || back->ceil_tex == "SKY1");

    uint32_t floor_fb = HashColor(front.floor_tex);
    uint32_t ceil_fb = HashColor(front.ceil_tex);

    const Image* mid_tex = side_def ? assets_->FindTexture(AnimateWallName(side_def->mid_tex)) : nullptr;
    const Image* upper_tex = side_def ? assets_->FindTexture(AnimateWallName(side_def->upper_tex)) : nullptr;
    const Image* lower_tex = side_def ? assets_->FindTexture(AnimateWallName(side_def->lower_tex)) : nullptr;

    uint32_t mid_fb = HashColor(side_def ? side_def->mid_tex : "WALL");
    uint32_t upper_fb = HashColor(side_def ? side_def->upper_tex : "UPPER");
    uint32_t lower_fb = HashColor(side_def ? side_def->lower_tex : "LOWER");

    // Precompute perspective-correct interpolation coefficients
    double inv_z1 = 1.0 / p1.y;
    double inv_z2 = 1.0 / p2.y;
    double u_oz1 = u1 * inv_z1;
    double u_oz2 = u2 * inv_z2;
    double span_sx = sx2 - sx1;

    // Prepare sprite occlusion clip record if any column is visible
    bool is_solid = (back == nullptr) || (back->ceil_height <= back->floor_height &&
                                          back->ceil_height <= front.floor_height);
    DrawSegClip clip;
    clip.x1 = cx1;
    clip.x2 = cx2;
    clip.min_depth = std::min(p1.y, p2.y);
    clip.max_depth = std::max(p1.y, p2.y);
    clip.solid = is_solid;
    int clip_len = cx2 - cx1 + 1;
    clip.col_depth.assign(clip_len, 1e9f);
    clip.spr_top_clip.assign(clip_len, 0);
    clip.spr_bot_clip.assign(clip_len, static_cast<int16_t>(view_h_ - 1));
    bool any_drawn = false;

    for (int x = cx1; x <= cx2; ++x) {
        if (solid_col_[x] || ceiling_clip_[x] > floor_clip_[x]) {
            clip.spr_top_clip[x - cx1] = static_cast<int16_t>(view_h_);
            clip.spr_bot_clip[x - cx1] = -1;
            continue;
        }
        any_drawn = true;

        double t = Clamp((static_cast<double>(x) - sx1) / span_sx, 0.0, 1.0);
        double inv_z = inv_z1 + t * (inv_z2 - inv_z1);
        double depth = 1.0 / inv_z;
        clip.col_depth[x - cx1] = static_cast<float>(depth);
        double u_world = (u_oz1 + t * (u_oz2 - u_oz1)) * depth + u_off;

        double inv_d = focal_ / depth;
        double world_ceil_y = center_y_ - (front.ceil_height - cam_.z) * inv_d;
        double world_floor_y = center_y_ - (front.floor_height - cam_.z) * inv_d;

        int ceil_y = static_cast<int>(std::ceil(world_ceil_y));
        int floor_y = static_cast<int>(std::floor(world_floor_y));

        // 1. Draw front sector ceiling span (between ceiling_clip and top of wall)
        if (ceil_y - 1 >= ceiling_clip_[x]) {
            DrawFlatSpan(x, ceiling_clip_[x], std::min(ceil_y - 1, floor_clip_[x]),
                         ceil_flat, front.ceil_height, light, front_sky, ceil_fb);
        }

        // 2. Draw front sector floor span (between bottom of wall and floor_clip)
        if (floor_y + 1 <= floor_clip_[x]) {
            DrawFlatSpan(x, std::max(floor_y + 1, ceiling_clip_[x]), floor_clip_[x],
                         floor_flat, front.floor_height, light, false, floor_fb);
        }

        if (!back) {
            // Solid 1-sided wall
            DrawWallColumn(x, ceil_y, floor_y, mid_tex, u_world, v_off, world_ceil_y,
                           depth, light, mid_fb);
            solid_col_[x] = true;
            ++solid_count_;
            ceiling_clip_[x] = view_h_;
            floor_clip_[x] = -1;
            clip.spr_top_clip[x - cx1] = static_cast<int16_t>(view_h_);
            clip.spr_bot_clip[x - cx1] = -1;
        } else {
            // Two-sided portal
            double world_back_ceil_y = center_y_ - (back->ceil_height - cam_.z) * inv_d;
            double world_back_floor_y = center_y_ - (back->floor_height - cam_.z) * inv_d;
            int back_ceil_y = static_cast<int>(std::ceil(world_back_ceil_y));
            int back_floor_y = static_cast<int>(std::floor(world_back_floor_y));

            int new_ceil_clip = std::max(ceiling_clip_[x], ceil_y);
            int new_floor_clip = std::min(floor_clip_[x], floor_y);

            // Upper wall (between front ceiling and back ceiling)
            if (back->ceil_height < front.ceil_height) {
                int u_end = std::min(back_ceil_y - 1, floor_clip_[x]);
                if (front_sky && back_sky) {
                    DrawFlatSpan(x, std::max(ceil_y, ceiling_clip_[x]), u_end,
                                 nullptr, 0.0, light, true, ceil_fb);
                } else if (upper_tex) {
                    double v_top = v_off;
                    if (line_def && !(line_def->flags & kLineDontPegTop)) {
                        // Classic DOOM bottom-pegged upper wall (door slides up with texture!)
                        v_top = v_off + static_cast<double>(upper_tex->height) -
                                (front.ceil_height - back->ceil_height);
                    }
                    DrawWallColumn(x, ceil_y, back_ceil_y - 1, upper_tex, u_world,
                                   v_top, world_ceil_y, depth, light, upper_fb);
                } else {
                    DrawWallColumn(x, ceil_y, back_ceil_y - 1, nullptr, u_world,
                                   v_off, world_ceil_y, depth, light, upper_fb);
                }
                new_ceil_clip = std::max(new_ceil_clip, back_ceil_y);
            }

            // Lower wall (between back floor and front floor)
            if (back->floor_height > front.floor_height) {
                if (lower_tex) {
                    double v_top = v_off;
                    if (line_def && (line_def->flags & kLineDontPegBottom)) {
                        v_top = v_off + (front.ceil_height - back->floor_height);
                    }
                    DrawWallColumn(x, back_floor_y + 1, floor_y, lower_tex, u_world,
                                   v_top, world_back_floor_y, depth, light, lower_fb);
                }
                new_floor_clip = std::min(new_floor_clip, back_floor_y);
            }

            ceiling_clip_[x] = Clamp(new_ceil_clip, 0, view_h_);
            floor_clip_[x] = Clamp(new_floor_clip, -1, view_h_ - 1);

            if (ceiling_clip_[x] > floor_clip_[x]) {
                solid_col_[x] = true;
                ++solid_count_;
                clip.spr_top_clip[x - cx1] = static_cast<int16_t>(view_h_);
                clip.spr_bot_clip[x - cx1] = -1;
            } else {
                clip.spr_top_clip[x - cx1] = static_cast<int16_t>(ceiling_clip_[x]);
                clip.spr_bot_clip[x - cx1] = static_cast<int16_t>(floor_clip_[x]);
            }
        }
    }

    if (any_drawn) {
        // Queue masked two-sided middle texture (grates, railings, fences)
        if (back && mid_tex && !mid_tex->Empty()) {
            double open_top = std::min(front.ceil_height, back->ceil_height);
            double open_bot = std::max(front.floor_height, back->floor_height);
            if (open_top > open_bot) {
                MaskedSeg ms;
                ms.x1 = cx1; ms.x2 = cx2;
                ms.tex = mid_tex;
                ms.sx1 = sx1; ms.sx2 = sx2;
                ms.inv_z1 = inv_z1; ms.inv_z2 = inv_z2;
                ms.u_oz1 = u_oz1; ms.u_oz2 = u_oz2;
                ms.u_off = u_off; ms.v_off = v_off;
                ms.open_top = open_top; ms.open_bot = open_bot;
                ms.lower_unpegged = (line_def && (line_def->flags & kLineDontPegBottom));
                ms.light = light;
                ms.avg_depth = 0.5 * (p1.y + p2.y);
                ms.top_clip = clip.spr_top_clip;
                ms.bot_clip = clip.spr_bot_clip;
                masked_segs_.push_back(std::move(ms));
            }
        }
        draw_clips_.push_back(std::move(clip));
    }
}

void SoftwareRenderer::BlendPixel(uint32_t& dst, uint32_t sample, uint8_t alpha, int light,
                                  double depth, bool fullbright, bool hit_flash) {
    if (alpha == 0) return;
    uint32_t src = hit_flash ? PackRGBA(255, 220, 180)
                 : fullbright ? sample
                              : ApplyLight(sample, light, depth);
    if (alpha == 255) {
        dst = src;
        return;
    }
    // Porter-Duff source-over alpha blending for semi-transparent layers
    float af = static_cast<float>(alpha) / 255.0f;
    float iaf = 1.0f - af;
    uint8_t r = static_cast<uint8_t>(((src >> 16) & 0xFF) * af + ((dst >> 16) & 0xFF) * iaf);
    uint8_t g = static_cast<uint8_t>(((src >> 8) & 0xFF) * af + ((dst >> 8) & 0xFF) * iaf);
    uint8_t b = static_cast<uint8_t>((src & 0xFF) * af + (dst & 0xFF) * iaf);
    dst = PackRGBA(r, g, b);
}

void SoftwareRenderer::DrawLayered(const std::vector<RenderSprite>& sprites) {
    struct ProjSprite {
        const RenderSprite* spr;
        const Image* img;
        bool flip_x;
        double depth;
        double spr_w;
        double spr_h;
        int x0, x1;
        int y0, y1;
        int cx0, cx1;
        int light;
        bool drew_any;
    };

    for (auto& col : col_layers_) col.clear();

    // 1. Register every visible column of every masked two-sided mid-texture at its exact depth
    for (int mi = 0; mi < static_cast<int>(masked_segs_.size()); ++mi) {
        const MaskedSeg& ms = masked_segs_[mi];
        if (!ms.tex || ms.tex->Empty()) continue;
        double span_sx = ms.sx2 - ms.sx1;
        if (std::abs(span_sx) < 1e-6) continue;
        int x_lo = std::max(0, ms.x1);
        int x_hi = std::min(kScreenWidth - 1, ms.x2);
        for (int x = x_lo; x <= x_hi; ++x) {
            int idx = x - ms.x1;
            if (ms.top_clip[idx] > ms.bot_clip[idx]) continue;
            double t = Clamp((static_cast<double>(x) - ms.sx1) / span_sx, 0.0, 1.0);
            double inv_z = ms.inv_z1 + t * (ms.inv_z2 - ms.inv_z1);
            if (inv_z <= 1e-6) continue;
            double depth = 1.0 / inv_z;
            col_layers_[x].push_back({true, mi, static_cast<float>(depth)});
        }
    }

    // 2. Project visible billboard sprites and register each covered column at exact sprite depth
    std::vector<ProjSprite> visible;
    visible.reserve(sprites.size());
    for (const auto& s : sprites) {
        double rx = s.x - cam_.x;
        double ry = s.y - cam_.y;
        double depth = rx * cos_yaw_ + ry * sin_yaw_;
        if (depth <= 4.0) continue;
        double side = rx * sin_yaw_ - ry * cos_yaw_;

        const Image* img = nullptr;
        bool flip_x = false;
        if (s.frame != '\0') {
            int angle_idx = 0;
            if (s.rotatable) {
                double ang_to_cam = std::atan2(cam_.y - s.y, cam_.x - s.x);
                double rel = NormalizeAngle(ang_to_cam - s.yaw + (kPi / 8.0));
                angle_idx = Clamp(static_cast<int>(rel / (kTwoPi / 8.0)) + 1, 1, 8);
            }
            img = assets_->ResolveSprite(s.sprite_name, s.frame, angle_idx, flip_x);
        } else {
            img = assets_->FindSprite(s.sprite_name);
        }
        if (!img || img->Empty()) continue;

        double inv_d = focal_ / depth;
        double spr_w = static_cast<double>(img->width) * s.scale * inv_d;
        double spr_h = static_cast<double>(img->height) * s.scale * inv_d;
        double sx_center = focal_ + (side / depth) * focal_;
        int x0 = static_cast<int>(sx_center - spr_w * 0.5);
        int x1 = static_cast<int>(sx_center + spr_w * 0.5);
        if (x1 < 0 || x0 >= kScreenWidth || x0 >= x1) continue;

        double bot_y = center_y_ - (s.z - cam_.z) * inv_d;
        if (s.center_vertically) bot_y += spr_h * 0.5;
        double top_y = bot_y - spr_h;
        int y0 = static_cast<int>(top_y);
        int y1 = static_cast<int>(bot_y);
        if (y1 < 0 || y0 >= view_h_ || y0 >= y1) continue;

        int cx0 = std::max(0, x0);
        int cx1 = std::min(kScreenWidth - 1, x1 - 1);
        int light = s.fullbright ? 255 : Clamp(s.light_level + cam_.extra_light, 0, 255);
        int si = static_cast<int>(visible.size());
        visible.push_back({&s, img, flip_x, depth, spr_w, spr_h, x0, x1, y0, y1, cx0, cx1, light, false});
        for (int x = cx0; x <= cx1; ++x) {
            col_layers_[x].push_back({false, si, static_cast<float>(depth)});
        }
    }

    uint32_t* pixels = fb_->Data();
    const int fb_w = fb_->Width();

    // 3. Sort and composite each screen column strictly back-to-front
    for (int x = 0; x < kScreenWidth; ++x) {
        auto& layers = col_layers_[x];
        if (layers.empty()) continue;

        std::sort(layers.begin(), layers.end(), [](const LayerRef& a, const LayerRef& b) {
            if (a.depth != b.depth) return a.depth > b.depth; // farthest first
            return a.is_masked && !b.is_masked;
        });

        for (const LayerRef& ref : layers) {
            // Tighten vertical clip window against every closer solid/portal drawseg at column x
            int clip_top = 0;
            int clip_bot = view_h_ - 1;
            const float depth_eps = ref.depth - 0.05f;
            for (const auto& dc : draw_clips_) {
                if (x < dc.x1 || x > dc.x2) continue;
                if (dc.min_depth >= depth_eps) continue;
                int idx = x - dc.x1;
                if (dc.col_depth[idx] >= depth_eps) continue;
                clip_top = std::max(clip_top, static_cast<int>(dc.spr_top_clip[idx]));
                clip_bot = std::min(clip_bot, static_cast<int>(dc.spr_bot_clip[idx]));
                if (clip_top > clip_bot) break;
            }
            if (clip_top > clip_bot) continue;

            if (ref.is_masked) {
                const MaskedSeg& ms = masked_segs_[ref.index];
                int idx = x - ms.x1;
                clip_top = std::max(clip_top, static_cast<int>(ms.top_clip[idx]));
                clip_bot = std::min(clip_bot, static_cast<int>(ms.bot_clip[idx]));
                if (clip_top > clip_bot) continue;

                double span_sx = ms.sx2 - ms.sx1;
                double t = Clamp((static_cast<double>(x) - ms.sx1) / span_sx, 0.0, 1.0);
                double inv_z = ms.inv_z1 + t * (ms.inv_z2 - ms.inv_z1);
                double depth = 1.0 / inv_z;
                double u_world = (ms.u_oz1 + t * (ms.u_oz2 - ms.u_oz1)) * depth + ms.u_off;

                const Image* tex = ms.tex;
                int tx = static_cast<int>(std::floor(u_world)) % tex->width;
                if (tx < 0) tx += tex->width;

                double draw_top_z = ms.lower_unpegged ? (ms.open_bot + tex->height + ms.v_off)
                                                      : (ms.open_top + ms.v_off);
                double draw_bot_z = draw_top_z - tex->height;
                double clamped_top = std::min(ms.open_top, draw_top_z);
                double clamped_bot = std::max(ms.open_bot, draw_bot_z);
                if (clamped_top <= clamped_bot) continue;

                double inv_d = focal_ / depth;
                int y0 = std::max(clip_top, static_cast<int>(std::ceil(center_y_ - (clamped_top - cam_.z) * inv_d)));
                int y1 = std::min(clip_bot, static_cast<int>(std::floor(center_y_ - (clamped_bot - cam_.z) * inv_d)));
                if (y0 > y1) continue;

                double sy_tex_top = center_y_ - (draw_top_z - cam_.z) * inv_d;
                double step_v = depth / focal_;
                for (int y = y0; y <= y1; ++y) {
                    int ty = static_cast<int>(std::floor((y - sy_tex_top) * step_v));
                    if (ty < 0 || ty >= tex->height) continue;
                    uint32_t sample = tex->pixels[static_cast<size_t>(ty) * tex->width + tx];
                    BlendPixel(pixels[y * fb_w + x], sample, static_cast<uint8_t>(sample >> 24),
                               ms.light, depth, false, false);
                }
            } else {
                ProjSprite& ps = visible[ref.index];
                int cy0 = std::max(ps.y0, clip_top);
                int cy1 = std::min(ps.y1 - 1, clip_bot);
                if (cy0 > cy1) continue;

                const Image* img = ps.img;
                int tx = Clamp(static_cast<int>(((x - ps.x0) / ps.spr_w) * img->width), 0, img->width - 1);
                if (ps.flip_x) tx = (img->width - 1) - tx;
                for (int y = cy0; y <= cy1; ++y) {
                    int ty = Clamp(static_cast<int>(((y - ps.y0) / ps.spr_h) * img->height), 0, img->height - 1);
                    uint32_t sample = img->pixels[static_cast<size_t>(ty) * img->width + tx];
                    uint8_t a = static_cast<uint8_t>(sample >> 24);
                    if (a == 0) continue;
                    ps.drew_any = true;
                    if (ps.spr->fuzzy) {
                        // Classic DOOM Spectre partial invisibility shimmer
                        uint8_t shimmer = static_cast<uint8_t>(60 + ((x * 37 + y * 17 + cam_.tick_count * 13) & 63));
                        uint32_t dark = PackRGBA(
                            static_cast<uint8_t>(((sample >> 16) & 0xFF) / 4),
                            static_cast<uint8_t>(((sample >> 8) & 0xFF) / 4),
                            static_cast<uint8_t>((sample & 0xFF) / 4));
                        BlendPixel(pixels[y * fb_w + x], dark, shimmer, 255, ps.depth,
                                   true, ps.spr->hit_flash);
                    } else {
                        BlendPixel(pixels[y * fb_w + x], sample, a, ps.light, ps.depth,
                                   ps.spr->fullbright, ps.spr->hit_flash);
                    }
                }
            }
        }
    }

    for (const auto& ps : visible) {
        if (ps.drew_any) ++sprites_drawn_;
    }
}

void SoftwareRenderer::DrawSprites(const std::vector<RenderSprite>& sprites) {
    DrawLayered(sprites);
}

} // namespace doom
