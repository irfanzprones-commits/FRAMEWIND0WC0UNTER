#include "Recordings.hpp"

#include <algorithm>
#include <map>
#include <system_error>

#include "FileIO.hpp"

namespace gdfwr {
namespace {
std::string utf8(const std::filesystem::path& p) {
    const auto u = p.u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}
char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; }
std::string lowered(std::string s) {
    for (auto& c : s) c = lower(c);
    return s;
}
}  // namespace

char recordingLetter(const std::string& name) {
    if (name.empty()) return '#';
    const char c = lower(name.front());
    return c >= 'a' && c <= 'z' ? char(c - 'a' + 'A') : '#';
}

std::vector<RecordingGroup> groupRecordings(std::vector<RecordingInfo> files) {
    std::map<int, RecordingGroup> byKey;   // the key puts '#' behind 'Z'
    for (auto& f : files) {
        const char l = recordingLetter(f.name);
        auto& g = byKey[l == '#' ? 'Z' + 1 : l];
        g.letter = l;
        g.items.push_back(std::move(f));
    }
    std::vector<RecordingGroup> out;
    for (auto& [key, g] : byKey) {
        std::sort(g.items.begin(), g.items.end(), [](const RecordingInfo& a, const RecordingInfo& b) {
            if (a.windows != b.windows) return a.windows > b.windows;
            const std::string x = lowered(a.name), y = lowered(b.name);
            if (x != y) return x < y;
            if (a.createdUtc != b.createdUtc) return a.createdUtc > b.createdUtc;
            return a.name < b.name;
        });
        out.push_back(std::move(g));
    }
    return out;
}

std::vector<std::vector<RecordingRow>> pageRecordings(const std::vector<RecordingGroup>& groups, int perPage) {
    perPage = std::max(2, perPage);
    std::vector<std::vector<RecordingRow>> pages;
    for (const auto& g : groups) {
        for (int i = 0; i < int(g.items.size()); i++) {
            const bool full = pages.empty() || int(pages.back().size()) >= perPage;
            const int need = i == 0 ? 2 : 1;   // a new group needs its heading and one file
            if (full || int(pages.back().size()) + need > perPage) {
                pages.emplace_back();
                pages.back().push_back({g.letter, -1});
            } else if (i == 0) {
                pages.back().push_back({g.letter, -1});
            }
            pages.back().push_back({g.letter, i});
        }
    }
    return pages;
}

std::vector<RecordingInfo> scanRecordings(const std::filesystem::path& dir, const std::vector<RecordingInfo>& previous) {
    namespace fs = std::filesystem;
    std::map<fs::path, const RecordingInfo*> known;
    for (const auto& p : previous) known[p.path] = &p;
    std::vector<RecordingInfo> out;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path& path = it->path();
        std::error_code fec;
        if (!it->is_regular_file(fec) || lowered(utf8(path.extension())) != ".gdfwr") continue;
        RecordingInfo r;
        r.path = path;
        r.name = utf8(path.stem());
        r.size = it->file_size(fec);
        r.modified = it->last_write_time(fec);
        if (const auto k = known.find(path); k != known.end() && k->second->readable && k->second->size == r.size && k->second->modified == r.modified) {
            out.push_back(*k->second);
            continue;
        }
        FileSummary s;
        r.readable = readFileSummary(path, s);
        if (r.readable) {
            r.createdUtc = s.createdUtc;
            r.windows = s.windows;
            r.stale = s.stale;
        }
        out.push_back(std::move(r));
    }
    return out;
}

}  // namespace gdfwr
