#pragma once

#include "core/types.hpp"
#include "wad/wad.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace doom {

// Decoded RGBA/indexed image used for wall textures, flats, and sprites.
struct Image {
    int width = 0;
    int height = 0;
    int left_offset = 0;
    int top_offset = 0;
    std::vector<uint32_t> pixels; // ARGB8888 (alpha=0 means transparent)

    bool Empty() const { return width <= 0 || height <= 0 || pixels.empty(); }
    uint32_t At(int x, int y) const { return pixels[static_cast<size_t>(y) * width + x]; }
};

struct DecodedSfx {
    int sample_rate = 11025;
    std::vector<float> samples; // mono [-1, 1]
};

class DoomAssets {
public:
    DoomAssets();

    // Initializes a classic DOOM-inspired 256-color palette for procedural mode.
    void BuildDefaultPalette();

    // Loads PLAYPAL, COLORMAP, PNAMES, TEXTURE1/2, flats, and sprites from a WAD.
    bool LoadFromWad(const WadArchive& wad, std::string* error_out = nullptr);

    const std::array<RGB, 256>& Palette() const { return palette_; }
    uint32_t PaletteRGBA(uint8_t index) const { return PackRGB(palette_[index]); }

    // Finds a wall texture by name (case-insensitive). Returns nullptr if missing.
    const Image* FindTexture(const std::string& name) const;
    // Finds a 64x64 flat (floor/ceiling) by name.
    const Image* FindFlat(const std::string& name) const;
    // Finds a sprite patch by lump name (e.g. "POSSA1").
    const Image* FindSprite(const std::string& name) const;
    // Resolves a sprite with optional 8-angle rotation & horizontal mirror flag.
    // Returns nullptr if not found.
    const Image* ResolveSprite(const std::string& prefix, char frame,
                               int angle_1to8, bool& out_flip_x) const;
    // Finds a HUD/menu graphic patch (STBAR, STTNUM0, TITLEPIC, etc.).
    const Image* FindGraphic(const std::string& name) const;
    bool HasWadHud() const { return FindGraphic("STBAR") != nullptr; }

    // Decodes a single DOOM column-major picture patch from raw lump bytes.
    Image DecodePatch(const uint8_t* data, size_t size) const;
    // Decodes a DMX digital sound lump (format 3).
    static bool DecodeDmxSound(const uint8_t* data, size_t size, DecodedSfx& out);

    // Allows procedural map generator to register generated textures/flats/sprites.
    void RegisterTexture(const std::string& name, Image img);
    void RegisterFlat(const std::string& name, Image img);
    void RegisterSprite(const std::string& name, Image img);

    size_t TextureCount() const { return textures_.size(); }
    size_t FlatCount() const { return flats_.size(); }
    size_t GraphicCount() const { return graphics_.size(); }

private:
    struct SpriteRef {
        std::string lump_key;
        bool flip_x = false;
    };

    void LoadTextureDirectory(const WadArchive& wad, const std::string& lump_name,
                              const std::vector<std::string>& pnames);
    void LoadFlats(const WadArchive& wad);
    void LoadSprites(const WadArchive& wad);
    void LoadHudGraphics(const WadArchive& wad);
    void CompositePatch(Image& dst, const Image& patch, int origin_x, int origin_y) const;

    std::array<RGB, 256> palette_{};
    std::vector<uint8_t> colormap_; // 34 x 256 bytes if loaded from WAD
    std::unordered_map<std::string, Image> textures_;
    std::unordered_map<std::string, Image> flats_;
    std::unordered_map<std::string, Image> sprites_;
    std::unordered_map<std::string, SpriteRef> sprite_angles_; // "POSSA8" -> {"POSSA2A8", flip=true}
    std::unordered_map<std::string, Image> graphics_;
};

} // namespace doom
