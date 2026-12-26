// The Recordings panel (v0.5.0): the .gdfwr files of the save folder, grouped by first letter, most frame windows first.
#pragma once
#include <filesystem>
#include <functional>

namespace gdfwr::ui {

// `load` is called with the chosen file when a row's Load button is pressed; the panel has closed itself by then.
void openRecordings(std::function<void(std::filesystem::path)> load);

}  // namespace gdfwr::ui
