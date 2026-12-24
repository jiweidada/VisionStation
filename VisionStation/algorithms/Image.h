#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace vision {
// 连续的 8 位 BGR 像素，供读图、算法和界面共享，不暴露 Qt 或 OpenCV 类型。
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
} // namespace vision
