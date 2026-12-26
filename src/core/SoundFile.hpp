// Is a file a sound the game can be asked to play? (v0.5.0, setting "ring-sound-file"). Pure C++23.
#pragma once
#include <filesystem>

namespace gdfwr {

// True for an existing .wav / .ogg / .mp3 / .flac file whose first bytes are of that format (a .wav also needs its "fmt " and "data" parts).
// The audio itself is not decoded.
bool isPlayableSoundFile(const std::filesystem::path& p);

}  // namespace gdfwr
