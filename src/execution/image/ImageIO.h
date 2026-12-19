#pragma once

#include "tray_missing_parts/TrayDetector.h"
#include <filesystem>

namespace vision {
Image readImage(const std::filesystem::path &path);
void savePng(const Image &image, const std::filesystem::path &path);
}
