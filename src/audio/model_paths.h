#pragma once
// Locates the local models folder. Built from source: the "models" folder of the checkout above
// the exe. Installed (Program Files): <data folder>\models\base, filled once by the models pack.
// Models never come from the network.

#include <filesystem>

namespace th::audio {

inline constexpr int kDenoiseRate = 16000;

std::filesystem::path find_model_dir();

// Where the program's own files are (extension\, trainer\, bakeoff\data\): the source checkout
// when run from a build folder, else the folder of the exe (the install folder).
std::filesystem::path install_root();

}  // namespace th::audio
