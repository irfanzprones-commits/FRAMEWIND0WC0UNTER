#include "SoundFile.hpp"

#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <system_error>

namespace gdfwr {

bool isPlayableSoundFile(const std::filesystem::path& p) {
    std::error_code ec;
    if (p.empty() || !std::filesystem::is_regular_file(p, ec)) return false;
    std::string ext;
    for (auto c : p.extension().u8string()) ext += c >= u8'A' && c <= u8'Z' ? char(c - u8'A' + 'a') : char(c);
    std::ifstream in(p, std::ios::binary);
    unsigned char h[12] = {};
    if (!in.read(reinterpret_cast<char*>(h), sizeof h)) return false;
    auto is = [&](int at, const char* tag) { return std::memcmp(h + at, tag, std::strlen(tag)) == 0; };
    if (ext == ".ogg") return is(0, "OggS");
    if (ext == ".flac") return is(0, "fLaC");
    if (ext == ".mp3") return is(0, "ID3") || (h[0] == 0xFF && (h[1] & 0xE0) == 0xE0);
    if (ext != ".wav" || !is(0, "RIFF") || !is(8, "WAVE")) return false;
    // walk the chunks: a usable wave file has a format and some samples
    bool fmt = false, data = false;
    const uintmax_t size = std::filesystem::file_size(p, ec);
    for (uintmax_t pos = 12; !ec && pos + 8 <= size && !(fmt && data);) {
        unsigned char c[8];
        in.seekg(std::streamoff(pos));
        if (!in.read(reinterpret_cast<char*>(c), sizeof c)) break;
        const uint32_t len = uint32_t(c[4]) | uint32_t(c[5]) << 8 | uint32_t(c[6]) << 16 | uint32_t(c[7]) << 24;
        if (std::memcmp(c, "fmt ", 4) == 0) fmt = len >= 16 && pos + 8 + len <= size;
        if (std::memcmp(c, "data", 4) == 0) data = len > 0 && pos + 8 < size;
        pos += 8 + uintmax_t(len) + (len & 1);
    }
    return fmt && data;
}

}  // namespace gdfwr
