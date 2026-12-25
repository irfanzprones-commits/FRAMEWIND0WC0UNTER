// Saving, loading and exporting results. The binary form is the payload of the `FWAN` section of a .gdfwr file; JSON and CSV are exports for people and
// other tools. Everything a window record says is stored, so an old result can be inspected without repeating a single trial.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "Result.hpp"

namespace gdfwr::fw {

// Format 2 adds the window model (header options) and, per window, whether a partner input moved along (and its tick). Format 1 is still read: it was
// measured strictly (one input moved, the rest frozen), which is what the missing fields mean.
// Format 3 adds the tap rule (header options) and the list of inputs that were applied in a tap mode. Formats 1 and 2 are still read: they were measured without
// the tap rule, which is what the missing fields mean.
// Format 4 (v0.4.6) adds the wave rule (header options) and, per sample, how far the partner click moved. Formats 1 to 3 are still read: they were measured without the
// wave rule, so the partner always moved by the same offset as the click (which is what the missing field means).
// Format 5 (v0.4.8) adds the local half tick of the wave rule (header options; Search.hpp). Formats 1 to 4 are still read: they were measured without it.
// Format 6 (v0.4.15) adds the wave size (header options), every run of every window, and the grid test. Formats 1 to 5 are still read: they have none of the three.
// Format 7 (v0.4.16) adds the desync rule (header options) and, per window, the tick of the input its downstream survival check moved. Formats 1 to 6 have neither.
inline constexpr uint16_t kResultFormat = 7;

// Writes the current format. `format` = 1, 2, 3 or 4 writes the older layouts (used by the tests to make an old file; a layout that lacks a field can only hold a result
// that does not use it: format 1 only a strict result, formats 1 and 2 only a result made without the tap rule, formats 1 to 3 only a result made without the wave rule, formats 1 to 4 only a result made without its local half tick).
std::vector<uint8_t> serializeResult(const ResultStore& r, uint16_t format = kResultFormat);
// false + `err` on any malformed input (truncated data, impossible counts, unknown enum values, windows that are not sorted pieces, ...).
bool parseResult(const uint8_t* data, size_t size, ResultStore& out, std::string& err);

// All numbers are written without any locale dependence. Milliseconds assume a time warp of 1 (ticksToMs).
std::string toJson(const ResultStore& r);
std::string toCsv(const ResultStore& r);
std::string toRunsCsv(const ResultStore& r);   // every run of every window
std::string toGridCsv(const ResultStore& r);   // every combination of the grid test

}  // namespace gdfwr::fw
