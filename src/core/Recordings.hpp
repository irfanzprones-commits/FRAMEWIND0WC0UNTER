// The list of .gdfwr files for the Recordings panel (v0.5.0): scan, group, sort, page. Pure C++23, safe to run on a background thread.
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace gdfwr {

struct RecordingInfo {
    std::filesystem::path path;
    std::string name;            // the file name without .gdfwr, UTF-8
    bool readable = false;       // the header could be read
    int64_t createdUtc = 0;
    int windows = -1;            // counted frame windows of the stored analysis; -1 = none
    bool stale = false;
    uintmax_t size = 0;                              // with `modified`: has the file changed since the last scan?
    std::filesystem::file_time_type modified{};
};

struct RecordingGroup {
    char letter = '#';           // 'A'..'Z', or '#' for every other first character
    std::vector<RecordingInfo> items;
};

char recordingLetter(const std::string& name);
// Groups A..Z, then '#'. Inside a group: most frame windows first (no analysis last), then by name, then newest first.
std::vector<RecordingGroup> groupRecordings(std::vector<RecordingInfo> files);

struct RecordingRow {
    char letter = '#';
    int item = -1;               // index into the group's items; -1 = the group's heading
};
// Pages of at most `perPage` rows (>= 2). Every page starts with a heading, and a heading is never the last row of a page.
std::vector<std::vector<RecordingRow>> pageRecordings(const std::vector<RecordingGroup>& groups, int perPage);

// Every *.gdfwr file of `dir` (not the .bak copies). Only header and analysis section are read; a file that has not changed since `previous` is not read again.
std::vector<RecordingInfo> scanRecordings(const std::filesystem::path& dir, const std::vector<RecordingInfo>& previous = {});

}  // namespace gdfwr
