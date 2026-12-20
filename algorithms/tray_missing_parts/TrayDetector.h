#pragma once

#include "Image.h"

namespace vision {

struct TrayRecipe {
    int width;
    int height;
    std::vector<Point> centers; // 从左到右
};

struct TrayResult {
    std::vector<Point> parts;
    std::vector<int> missing; // 槽位编号从 1 开始
    Image marked;
};

// 标定一次，整批共用。图像异常抛出异常，缺件正常返回。
TrayRecipe calibrateTray(const Image &fullTray);
TrayResult inspectTray(const Image &image, const TrayRecipe &recipe);
TrayResult markSlots(const Image &image, const TrayRecipe &recipe, const std::vector<Point> &parts);

} // namespace vision
