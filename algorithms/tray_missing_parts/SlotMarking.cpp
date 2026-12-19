#include "TrayDetector.h"

#include <opencv2/imgproc.hpp>
#include <cmath>
#include <stdexcept>

namespace vision {
TrayResult markSlots(const Image &image, const TrayRecipe &recipe, const std::vector<Point> &parts)
{
    if (!image.valid() || image.width != recipe.width || image.height != recipe.height ||
        recipe.centers.size() != 4)
        throw std::invalid_argument("Image or recipe does not match the four-slot tray");

    TrayResult result{parts, {}, image};
    cv::Mat marked(image.height, image.width, CV_8UC3, result.marked.pixels.data());
    for (std::size_t i = 0; i < recipe.centers.size(); ++i) {
        Point center = recipe.centers[i];
        bool found = false;
        for (const Point part : parts) {
            if (std::hypot(center.x - part.x, center.y - part.y) < 30.0) {
                center = part;
                found = true;
                break;
            }
        }
        if (!found)
            result.missing.push_back(static_cast<int>(i) + 1);
        // 有件标实测位置，缺件标参考位置。OpenCV 的颜色顺序为 BGR。
        const cv::Scalar color = found ? cv::Scalar(0,255,0) : cv::Scalar(0,0,255);
        cv::circle(marked, {cvRound(center.x), cvRound(center.y)}, 45, color, 4);
    }
    return result;
}
} // namespace vision
