#include "wad/doom_assets.hpp"

#include <algorithm>
#include <cctype>

namespace doom {

namespace {

std::string UpperKey(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
    }
    return out;
}

} // namespace

DoomAssets::DoomAssets() {
    BuildDefaultPalette();
}

void DoomAssets::BuildDefaultPalette() {
    // Rich industrial-sci-fi + hellfire palette (used primarily as fallback metadata)
    for (int i = 0; i < 256; ++i) {
        uint8_t v = static_cast<uint8_t>(i);
        palette_[i] = {v, v, v};
    }
}

bool DoomAssets::LoadFromWad(const WadArchive& wad, std::string* error_out) {
    if (!wad.IsLoaded()) {
        if (error_out) *error_out = "WAD archive is not loaded";
        return false;
    }

    // Load PLAYPAL (first 768-byte palette)
    if (auto pal_idx = wad.FindLump("PLAYPAL")) {
        size_t sz = wad.LumpSize(*pal_idx);
        if (sz >= 768) {
            const uint8_t* p = wad.LumpData(*pal_idx);
            for (int i = 0; i < 256; ++i) {
                palette_[i] = {p[i * 3], p[i * 3 + 1], p[i * 3 + 2]};
            }
        }
    }

    // Load COLORMAP
    if (auto cm_idx = wad.FindLump("COLORMAP")) {
        colormap_ = wad.ReadLumpBytes(*cm_idx);
    }

    // Load PNAMES
    std::vector<std::string> pnames;
    if (auto pn_idx = wad.FindLump("PNAMES")) {
        const uint8_t* p = wad.LumpData(*pn_idx);
        size_t sz = wad.LumpSize(*pn_idx);
        if (sz >= 4) {
            uint32_t count = WadArchive::ReadU32(p);
            if (4 + static_cast<uint64_t>(count) * 8 <= sz) {
                pnames.reserve(count);
                for (uint32_t i = 0; i < count; ++i) {
                    pnames.push_back(WadArchive::ReadName8(p + 4 + i * 8));
                }
            }
        }
    }

    LoadTextureDirectory(wad, "TEXTURE1", pnames);
    LoadTextureDirectory(wad, "TEXTURE2", pnames);
    LoadFlats(wad);
    LoadSprites(wad);
    LoadHudGraphics(wad);
    return true;
}

void DoomAssets::LoadTextureDirectory(const WadArchive& wad, const std::string& lump_name,
                                      const std::vector<std::string>& pnames) {
    auto idx = wad.FindLump(lump_name);
    if (!idx) return;

    const uint8_t* base = wad.LumpData(*idx);
    size_t sz = wad.LumpSize(*idx);
    if (sz < 4) return;

    uint32_t num_textures = WadArchive::ReadU32(base);
    if (4 + static_cast<uint64_t>(num_textures) * 4 > sz) return;

    for (uint32_t i = 0; i < num_textures; ++i) {
        uint32_t offset = WadArchive::ReadU32(base + 4 + i * 4);
        if (static_cast<uint64_t>(offset) + 22 > sz) continue;

        const uint8_t* tex = base + offset;
        std::string name = WadArchive::ReadName8(tex);
        int width = WadArchive::ReadU16(tex + 12);
        int height = WadArchive::ReadU16(tex + 14);
        int patch_count = WadArchive::ReadU16(tex + 20);

        if (width <= 0 || height <= 0 || width > 2048 || height > 2048) continue;
        if (static_cast<uint64_t>(offset) + 22 + static_cast<uint64_t>(patch_count) * 10 > sz) {
            continue;
        }

        Image img;
        img.width = width;
        img.height = height;
        img.pixels.assign(static_cast<size_t>(width) * height, 0x00000000);

        for (int p = 0; p < patch_count; ++p) {
            const uint8_t* pe = tex + 22 + p * 10;
            int origin_x = WadArchive::ReadI16(pe);
            int origin_y = WadArchive::ReadI16(pe + 2);
            int patch_idx = WadArchive::ReadU16(pe + 4);
            if (patch_idx < 0 || static_cast<size_t>(patch_idx) >= pnames.size()) continue;

            if (auto lump = wad.FindLump(pnames[patch_idx])) {
                Image patch = DecodePatch(wad.LumpData(*lump), wad.LumpSize(*lump));
                if (!patch.Empty()) {
                    CompositePatch(img, patch, origin_x, origin_y);
                }
            }
        }

        textures_[UpperKey(name)] = std::move(img);
    }
}

void DoomAssets::LoadFlats(const WadArchive& wad) {
    // Flats live between F_START/FF_START and F_END/FF_END.
    size_t pos = 0;
    while (pos < wad.LumpCount()) {
        auto start = wad.FindLumpFrom("F_START", pos);
        if (!start) start = wad.FindLumpFrom("FF_START", pos);
        if (!start) break;

        auto end = wad.FindLumpFrom("F_END", *start + 1);
        if (!end) end = wad.FindLumpFrom("FF_END", *start + 1);
        if (!end) break;

        for (size_t i = *start + 1; i < *end; ++i) {
            const auto& lump = wad.LumpAt(i);
            if (lump.size != 4096) continue; // standard 64x64 flat
            const uint8_t* data = wad.LumpData(i);

            Image img;
            img.width = 64;
            img.height = 64;
            img.pixels.resize(4096);
            for (int k = 0; k < 4096; ++k) {
                img.pixels[k] = PaletteRGBA(data[k]);
            }
            flats_[UpperKey(lump.name)] = std::move(img);
        }
        pos = *end + 1;
    }
}

void DoomAssets::LoadSprites(const WadArchive& wad) {
    size_t pos = 0;
    while (pos < wad.LumpCount()) {
        auto start = wad.FindLumpFrom("S_START", pos);
        if (!start) start = wad.FindLumpFrom("SS_START", pos);
        if (!start) break;

        auto end = wad.FindLumpFrom("S_END", *start + 1);
        if (!end) end = wad.FindLumpFrom("SS_END", *start + 1);
        if (!end) break;

        for (size_t i = *start + 1; i < *end; ++i) {
            const auto& lump = wad.LumpAt(i);
            if (lump.size < 8) continue;
            Image patch = DecodePatch(wad.LumpData(i), lump.size);
            if (!patch.Empty()) {
                std::string key = UpperKey(lump.name);
                sprites_[key] = std::move(patch);
                // Register single or dual mirrored rotation entries (e.g. "POSSA2A8")
                if (key.size() >= 6) {
                    std::string r1 = key.substr(0, 6);
                    sprite_angles_[r1] = {key, false};
                }
                if (key.size() == 8) {
                    std::string r2 = key.substr(0, 4) + key.substr(6, 2);
                    sprite_angles_[r2] = {key, true};
                }
            }
        }
        pos = *end + 1;
    }
}

void DoomAssets::LoadHudGraphics(const WadArchive& wad) {
    // Top-level patch graphics used for status bar, fonts, keys, mugshot, and title screen
    auto want_graphic = [](const std::string& n) -> bool {
        if (n == "STBAR" || n == "STARMS" || n == "TITLEPIC" || n == "INTERPIC" ||
            n == "STTPRCNT" || n == "STTMINUS" || n == "STFDEAD0" || n == "STFGOD0" ||
            n == "M_DOOM") {
            return true;
        }
        if (n.rfind("STTNUM", 0) == 0 || n.rfind("STYSNUM", 0) == 0 ||
            n.rfind("STGNUM", 0) == 0 || n.rfind("STKEYS", 0) == 0 ||
            n.rfind("STFST", 0) == 0  || n.rfind("STFTR", 0) == 0  ||
            n.rfind("STFTL", 0) == 0  || n.rfind("STFOUCH", 0) == 0 ||
            n.rfind("STFEVL", 0) == 0 || n.rfind("STFKILL", 0) == 0) {
            return true;
        }
        return false;
    };

    for (size_t i = 0; i < wad.LumpCount(); ++i) {
        const auto& lump = wad.LumpAt(i);
        std::string key = UpperKey(lump.name);
        if (!want_graphic(key)) continue;
        if (lump.size < 8) continue;
        Image patch = DecodePatch(wad.LumpData(i), lump.size);
        if (!patch.Empty()) {
            graphics_[key] = std::move(patch);
        }
    }
}

Image DoomAssets::DecodePatch(const uint8_t* data, size_t size) const {
    Image img;
    if (!data || size < 8) return img;

    int width = WadArchive::ReadU16(data);
    int height = WadArchive::ReadU16(data + 2);
    int left_offset = WadArchive::ReadI16(data + 4);
    int top_offset = WadArchive::ReadI16(data + 6);

    if (width <= 0 || height <= 0 || width > 2048 || height > 2048) return img;
    if (8 + static_cast<size_t>(width) * 4 > size) return img;

    img.width = width;
    img.height = height;
    img.left_offset = left_offset;
    img.top_offset = top_offset;
    img.pixels.assign(static_cast<size_t>(width) * height, 0x00000000);

    for (int x = 0; x < width; ++x) {
        uint32_t col_off = WadArchive::ReadU32(data + 8 + x * 4);
        if (col_off >= size) continue;

        size_t pos = col_off;
        int prev_top = 0;
        while (pos < size) {
            uint8_t topdelta = data[pos++];
            if (topdelta == 0xFF) break; // end of column posts
            if (pos >= size) break;

            // Support tall patches (topdelta <= prev_top)
            int y_start = (topdelta <= prev_top && prev_top > 0) ? (prev_top + topdelta) : topdelta;
            prev_top = y_start;

            uint8_t length = data[pos++];
            if (pos + 1 + length + 1 > size) break;
            pos++; // skip unused padding byte

            for (int row = 0; row < length; ++row) {
                uint8_t pal_idx = data[pos++];
                int y = y_start + row;
                if (y >= 0 && y < height) {
                    img.pixels[static_cast<size_t>(y) * width + x] = PaletteRGBA(pal_idx);
                }
            }
            pos++; // skip trailing padding byte
        }
    }

    return img;
}

void DoomAssets::CompositePatch(Image& dst, const Image& patch, int origin_x, int origin_y) const {
    for (int x = 0; x < patch.width; ++x) {
        int dx = origin_x + x;
        if (dx < 0 || dx >= dst.width) continue;
        for (int y = 0; y < patch.height; ++y) {
            int dy = origin_y + y;
            if (dy < 0 || dy >= dst.height) continue;
            uint32_t col = patch.At(x, y);
            if ((col >> 24) != 0) {
                dst.pixels[static_cast<size_t>(dy) * dst.width + dx] = col;
            }
        }
    }
}

bool DoomAssets::DecodeDmxSound(const uint8_t* data, size_t size, DecodedSfx& out) {
    if (!data || size < 8) return false;
    uint16_t format = WadArchive::ReadU16(data);
    if (format != 3) return false;
    uint16_t sample_rate = WadArchive::ReadU16(data + 2);
    uint32_t num_samples = WadArchive::ReadU32(data + 4);
    if (sample_rate == 0 || num_samples == 0) return false;

    uint32_t avail = static_cast<uint32_t>(std::min<size_t>(num_samples, size - 8));
    // Strip 16-sample DMX padding on each end if present
    size_t start = (avail > 32) ? 16 : 0;
    size_t count = (avail > 32) ? (avail - 32) : avail;

    out.sample_rate = static_cast<int>(sample_rate);
    out.samples.resize(count);
    for (size_t i = 0; i < count; ++i) {
        int v = static_cast<int>(data[8 + start + i]) - 128;
        out.samples[i] = static_cast<float>(v) / 128.0f;
    }
    return true;
}

const Image* DoomAssets::FindTexture(const std::string& name) const {
    if (name.empty() || name == "-") return nullptr;
    auto it = textures_.find(UpperKey(name));
    return (it != textures_.end()) ? &it->second : nullptr;
}

const Image* DoomAssets::FindFlat(const std::string& name) const {
    if (name.empty() || name == "-") return nullptr;
    auto it = flats_.find(UpperKey(name));
    return (it != flats_.end()) ? &it->second : nullptr;
}

const Image* DoomAssets::FindSprite(const std::string& name) const {
    if (name.empty()) return nullptr;
    std::string key = UpperKey(name);
    auto it = sprites_.find(key);
    if (it != sprites_.end()) return &it->second;
    auto ait = sprite_angles_.find(key);
    if (ait != sprite_angles_.end()) {
        auto sit = sprites_.find(ait->second.lump_key);
        if (sit != sprites_.end()) return &sit->second;
    }
    return nullptr;
}

const Image* DoomAssets::ResolveSprite(const std::string& prefix, char frame,
                                       int angle_1to8, bool& out_flip_x) const {
    out_flip_x = false;
    if (prefix.empty()) return nullptr;

    std::string p = UpperKey(prefix);
    char f = static_cast<char>(std::toupper(static_cast<unsigned char>(frame)));

    // 1. Try exact rotated lump (e.g. POSSA1..8 or mirrored POSSA2A8)
    if (angle_1to8 >= 1 && angle_1to8 <= 8) {
        std::string k = p;
        k.push_back(f);
        k.push_back(static_cast<char>('0' + angle_1to8));
        auto ait = sprite_angles_.find(k);
        if (ait != sprite_angles_.end()) {
            auto sit = sprites_.find(ait->second.lump_key);
            if (sit != sprites_.end()) {
                out_flip_x = ait->second.flip_x;
                return &sit->second;
            }
        }
    }

    // 2. Try non-rotated lump (angle 0, e.g. BAR1A0, STIMA0, BAL1A0)
    {
        std::string k0 = p;
        k0.push_back(f);
        k0.push_back('0');
        auto it = sprites_.find(k0);
        if (it != sprites_.end()) return &it->second;
    }

    // 3. Fallback to front angle 1
    {
        std::string k1 = p;
        k1.push_back(f);
        k1.push_back('1');
        auto ait = sprite_angles_.find(k1);
        if (ait != sprite_angles_.end()) {
            auto sit = sprites_.find(ait->second.lump_key);
            if (sit != sprites_.end()) {
                out_flip_x = ait->second.flip_x;
                return &sit->second;
            }
        }
    }

    // 4. Fallback to procedural sprite name directly
    auto it = sprites_.find(p);
    return (it != sprites_.end()) ? &it->second : nullptr;
}

const Image* DoomAssets::FindGraphic(const std::string& name) const {
    if (name.empty()) return nullptr;
    auto it = graphics_.find(UpperKey(name));
    return (it != graphics_.end()) ? &it->second : nullptr;
}

void DoomAssets::RegisterTexture(const std::string& name, Image img) {
    textures_[UpperKey(name)] = std::move(img);
}

void DoomAssets::RegisterFlat(const std::string& name, Image img) {
    flats_[UpperKey(name)] = std::move(img);
}

void DoomAssets::RegisterSprite(const std::string& name, Image img) {
    sprites_[UpperKey(name)] = std::move(img);
}

} // namespace doom
