#include "ImageIO.h"

#include <opencv2/imgcodecs.hpp>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace vision {
Image readImage(const std::filesystem::path &path, const ObserveBytes &observe)
{
    // 用 filesystem 打开中文路径，由 OpenCV 解码文件内容。
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw std::runtime_error("Cannot open: " + path.u8string());
    const std::vector<std::uint8_t> bytes(std::istreambuf_iterator<char>{input}, {});
    if (bytes.empty())
        throw std::runtime_error("Empty image: " + path.u8string());
    if (observe) observe(bytes);
    const cv::Mat bgr = cv::imdecode(bytes, cv::IMREAD_COLOR);
    if (bgr.empty() || !bgr.isContinuous())
        throw std::runtime_error("Cannot decode: " + path.u8string());
    return {bgr.cols, bgr.rows, {bgr.datastart, bgr.dataend}};
}

void savePng(const Image &image, const std::filesystem::path &path)
{
    if (!image.valid())
        throw std::invalid_argument("Invalid output image");
    const cv::Mat bgr(image.height, image.width, CV_8UC3,
                      const_cast<std::uint8_t *>(image.pixels.data()));
    std::vector<std::uint8_t> bytes;
    if (!cv::imencode(".png", bgr, bytes))
        throw std::runtime_error("PNG encoding failed");
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    output.close();
    if (!output)
        throw std::runtime_error("Cannot save: " + path.u8string());
}
} // namespace vision
