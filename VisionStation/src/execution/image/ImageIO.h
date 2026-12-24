#pragma once

#include "Image.h"
#include <filesystem>
#include <functional>
#include <cstdint>
#include <vector>

namespace vision {
using ObserveBytes = std::function<void(const std::vector<std::uint8_t> &)>;
Image readImage(const std::filesystem::path &path, const ObserveBytes &observe = {});
void savePng(const Image &image, const std::filesystem::path &path);
}
