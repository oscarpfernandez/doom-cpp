#include "wad/wad.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>

namespace doom {

namespace {

std::string ToUpper8(std::string_view s) {
    std::string out;
    out.reserve(std::min<size_t>(s.size(), 8));
    for (size_t i = 0; i < s.size() && i < 8; ++i) {
        if (s[i] == '\0') break;
        out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(s[i]))));
    }
    return out;
}

} // namespace

int16_t WadArchive::ReadI16(const uint8_t* p) {
    return static_cast<int16_t>(ReadU16(p));
}

uint16_t WadArchive::ReadU16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

int32_t WadArchive::ReadI32(const uint8_t* p) {
    return static_cast<int32_t>(ReadU32(p));
}

uint32_t WadArchive::ReadU32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

std::string WadArchive::ReadName8(const uint8_t* p) {
    char buf[9] = {};
    std::memcpy(buf, p, 8);
    return ToUpper8(buf);
}

bool WadArchive::LoadFromFile(const std::string& path, std::string* error_out) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        if (error_out) *error_out = "Failed to open WAD file: " + path;
        return false;
    }

    std::streamsize size = file.tellg();
    if (size < 12) {
        if (error_out) *error_out = "WAD file is too small (< 12 bytes): " + path;
        return false;
    }

    file.seekg(0, std::ios::beg);
    std::vector<uint8_t> buffer(static_cast<size_t>(size));
    if (!file.read(reinterpret_cast<char*>(buffer.data()), size)) {
        if (error_out) *error_out = "Failed to read WAD file: " + path;
        return false;
    }

    std::string ident(reinterpret_cast<const char*>(buffer.data()), 4);
    if (ident != "IWAD" && ident != "PWAD") {
        if (error_out) *error_out = "Invalid WAD magic (expected IWAD/PWAD): " + ident;
        return false;
    }

    uint32_t num_lumps = ReadU32(buffer.data() + 4);
    uint32_t dir_offset = ReadU32(buffer.data() + 8);

    uint64_t dir_end = static_cast<uint64_t>(dir_offset) + static_cast<uint64_t>(num_lumps) * 16ULL;
    if (dir_end > buffer.size()) {
        if (error_out) *error_out = "WAD directory extends past end of file";
        return false;
    }

    std::vector<WadLump> parsed;
    parsed.reserve(num_lumps);
    for (uint32_t i = 0; i < num_lumps; ++i) {
        const uint8_t* entry = buffer.data() + dir_offset + i * 16;
        WadLump lump;
        lump.offset = ReadU32(entry);
        lump.size = ReadU32(entry + 4);
        lump.name = ReadName8(entry + 8);
        if (static_cast<uint64_t>(lump.offset) + static_cast<uint64_t>(lump.size) > buffer.size()) {
            if (error_out) {
                *error_out = "WAD lump '" + lump.name + "' extends past end of file";
            }
            return false;
        }
        parsed.push_back(std::move(lump));
    }

    path_ = path;
    type_ = ident;
    data_ = std::move(buffer);
    lumps_ = std::move(parsed);
    return true;
}

std::optional<size_t> WadArchive::FindLump(std::string_view name) const {
    std::string target = ToUpper8(name);
    for (size_t i = lumps_.size(); i > 0; --i) {
        if (lumps_[i - 1].name == target) {
            return i - 1;
        }
    }
    return std::nullopt;
}

std::optional<size_t> WadArchive::FindLumpFrom(std::string_view name, size_t start_index) const {
    std::string target = ToUpper8(name);
    for (size_t i = start_index; i < lumps_.size(); ++i) {
        if (lumps_[i].name == target) {
            return i;
        }
    }
    return std::nullopt;
}

const uint8_t* WadArchive::LumpData(size_t index) const {
    if (index >= lumps_.size()) return nullptr;
    return data_.data() + lumps_[index].offset;
}

size_t WadArchive::LumpSize(size_t index) const {
    if (index >= lumps_.size()) return 0;
    return lumps_[index].size;
}

std::vector<uint8_t> WadArchive::ReadLumpBytes(size_t index) const {
    if (index >= lumps_.size()) return {};
    const auto& l = lumps_[index];
    return std::vector<uint8_t>(data_.begin() + l.offset, data_.begin() + l.offset + l.size);
}

} // namespace doom
