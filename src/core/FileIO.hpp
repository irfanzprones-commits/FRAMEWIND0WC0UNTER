// .gdfwr container: binary, little-endian, sections with CRC32 (Part 2, 2.2) and atomic save (Part 8, 8.4).
#pragma once
#include <ctime>
#include <filesystem>

#include "Model.hpp"

namespace gdfwr {

// Section versions written by this mod. MACR v2 adds the sub-tick fraction of every event; ANAL v2 adds the search limit, the
// per-action mode, the edges and widths of every window. Older versions are still read; they can be written for tests.
inline constexpr uint16_t kMacroSectionVersion = 2, kAnalysisSectionVersion = 2;
std::vector<uint8_t> serialize(const GdfwrFile& f, uint16_t macroVersion = kMacroSectionVersion,
                               uint16_t analysisVersion = kAnalysisSectionVersion);

struct LoadResult {
    bool ok = false;
    std::string errorCode;               // LOAD_NEEDS_NEWER_MOD | LOAD_FILE_DAMAGED
    std::string errorText;
    GdfwrFile file;
    std::vector<Warning> loadWarnings;   // DERIVED_DROPPED ... (not stored in the file)
};
// Part 8, 8.5.1 steps 3-5: header, CRC of every section, unknown sections skipped, stale rule (2.9).
LoadResult parse(const uint8_t* data, size_t n);

<<<<<<< HEAD
// v0.5.0: what the Recordings panel shows of a file. Reads the header and the analysis section only; every other section is skipped unread.
struct FileSummary {
    int64_t createdUtc = 0;
    int windows = -1;      // counted frame windows of the stored analysis (N+ and clamped ones included); -1 = no readable analysis
    bool stale = false;    // as saved: a level that changed since is only noticed by loading
};
bool readFileSummary(const std::filesystem::path& path, FileSummary& out);   // false = not a readable .gdfwr header

=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
// Part 8, 8.5.1 step 6.
enum class LevelMatch { NoLevelLoaded, Same, Changed, Mismatch };
LevelMatch compareLevel(const LevelInfo& inFile, bool haveLoadedLevel, int64_t loadedId, uint64_t loadedHash);
// LEVEL_CHANGED: BASELINE and ANALYSIS become STALE. LEVEL_MISMATCH: file opens, Replay/Verify/Analysis are off.
void applyLevelMatch(GdfwrFile& f, LevelMatch m, std::vector<Warning>& out);

struct SaveResult {
    bool ok = false;
    std::string errorCode, errorText;
};
// tmp file in the same folder -> flush -> .bak of the previous version -> rename over the old file.
SaveResult saveAtomic(const std::filesystem::path& path, const GdfwrFile& f, bool keepBackup = true);
bool readWholeFile(const std::filesystem::path& path, std::vector<uint8_t>& out);
bool writeAtomicBytes(const std::filesystem::path& path, const std::vector<uint8_t>& bytes, bool keepBackup,
                      std::string* err);

// The numbers of a finished analysis as two files next to the recording: every window as JSON (limits, samples, what ended each end) and one row per window as
// CSV, both readable without the mod. The names are "<Level>_<date>_<time>_windows.json / .csv". Returns the files written; `error` says what failed. A
// failure here never affects the analysis or the .gdfwr file.
std::vector<std::filesystem::path> writeResultFiles(const fw::ResultStore& r, const std::string& levelName, const std::tm& when,
                                                    const std::filesystem::path& dir, std::string& error);

std::string sanitizeFileName(std::string s);
std::string defaultFileName(const std::string& levelName, const std::tm& t, bool withTime, const std::string& ext);

// Analysis gate (Part 3 / Part 5): empty string = allowed, otherwise the reason.
std::string analysisGate(const GdfwrFile& f, bool levelMatches);
bool hasWarning(const GdfwrFile& f, std::string_view code);
// "ANALYSIS: CURRENT | STALE | NONE" of the File panel status line (Part 8, 8.2).
const char* analysisStateName(const GdfwrFile& f);

}  // namespace gdfwr
