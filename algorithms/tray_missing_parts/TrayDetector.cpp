#include "TrayDetector.h"

#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <stdexcept>

namespace vision {
namespace {
std::vector<Point> findParts(const Image &image)
{
    if (!image.valid())
        throw std::invalid_argument("Expected packed 8-bit BGR image");

    // Mat 只借用输入缓冲区。cvtColor 将灰度图写入独立内存。
    const cv::Mat bgr(image.height, image.width, CV_8UC3,
                      const_cast<std::uint8_t *>(image.pixels.data()));
    cv::Mat gray, bright, labels, stats, centers;
    cv::cvtColor(bgr, gray, cv::COLOR_BGR2GRAY);
    // 与原型一致，灰度区间包含 150 和 255 两个端点。
    cv::inRange(gray, cv::Scalar(150), cv::Scalar(255), bright);
    const int count = cv::connectedComponentsWithStats(bright, labels, stats, centers, 8);
    std::vector<Point> parts;
    // 标签 0 是背景。零件为空时 parts 保持为空。
    for (int id = 1; id < count; ++id)
        parts.push_back({centers.at<double>(id, 0), centers.at<double>(id, 1)});
    std::sort(parts.begin(), parts.end(), [](Point a, Point b) { return a.x < b.x; });
    return parts;
}
} // namespace

TrayRecipe calibrateTray(const Image &fullTray)
{
    TrayRecipe recipe{fullTray.width, fullTray.height, findParts(fullTray)};
    if (recipe.centers.size() != 4)
        throw std::runtime_error("Reference image must contain four parts");
    return recipe;
}

TrayResult inspectTray(const Image &image, const TrayRecipe &recipe)
{
    return markSlots(image, recipe, findParts(image));
}
} // namespace vision
