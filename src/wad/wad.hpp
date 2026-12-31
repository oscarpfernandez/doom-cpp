#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace doom {

struct WadLump {
    std::string name; // uppercased, max 8 chars
    uint32_t offset = 0;
    uint32_t size = 0;
};

// Clean-room RAII reader for DOOM IWAD/PWAD binary archives.
class WadArchive {
public:
    bool LoadFromFile(const std::string& path, std::string* error_out = nullptr);
    bool IsLoaded() const { return !data_.empty(); }
    const std::string& Type() const { return type_; } // "IWAD" or "PWAD"
    const std::string& Path() const { return path_; }

    size_t LumpCount() const { return lumps_.size(); }
    const WadLump& LumpAt(size_t index) const { return lumps_[index]; }

    // Finds the last lump with the matching name (PWAD override order).
    std::optional<size_t> FindLump(std::string_view name) const;
    // Finds the first lump matching name starting at `start_index`.
    std::optional<size_t> FindLumpFrom(std::string_view name, size_t start_index) const;

    // Bounds-checked read helpers
    const uint8_t* LumpData(size_t index) const;
    size_t LumpSize(size_t index) const;
    std::vector<uint8_t> ReadLumpBytes(size_t index) const;

    // Little-endian readers
    static int16_t ReadI16(const uint8_t* p);
    static uint16_t ReadU16(const uint8_t* p);
    static int32_t ReadI32(const uint8_t* p);
    static uint32_t ReadU32(const uint8_t* p);
    static std::string ReadName8(const uint8_t* p);

private:
    std::string path_;
    std::string type_;
    std::vector<uint8_t> data_;
    std::vector<WadLump> lumps_;
};

} // namespace doom
