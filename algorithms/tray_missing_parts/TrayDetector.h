#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace vision {

// 8 位 BGR，按行连续保存，每个像素占 3 字节。
struct Image {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> pixels;
    bool valid() const noexcept {
        return width > 0 && height > 0 &&
               pixels.size() == static_cast<std::size_t>(width) * height * 3;
    }
};

struct Point {
    double x; // 列
    double y; // 行
};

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
