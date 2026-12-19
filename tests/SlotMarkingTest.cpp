#include "execution/image/ImageIO.h"
#include "tray_missing_parts/TrayDetector.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace vision;
namespace fs = std::filesystem;

namespace {
void check(const TrayResult &result, const TrayRecipe &recipe, const std::vector<int> &missing)
{
    if (result.missing != missing || result.parts.size() + missing.size() != 4)
        throw std::runtime_error("Unexpected count or missing slots");
    const auto &image = result.marked;
    for (int i = 0; i < 4; ++i) {
        const bool absent = std::find(missing.begin(), missing.end(), i + 1) != missing.end();
        Point center = recipe.centers[i];
        if (!absent) {
            const auto match = std::find_if(result.parts.begin(), result.parts.end(), [center](Point p) {
                return std::hypot(center.x - p.x, center.y - p.y) < 30.0;
            });
            if (match == result.parts.end())
                throw std::runtime_error("Incorrect part location");
            center = *match;
        }
        const auto x = static_cast<int>(std::lround(center.x));
        const auto y = static_cast<int>(std::lround(center.y)) + 45;
        const auto offset = static_cast<std::size_t>(y * image.width + x) * 3;
        if (image.pixels.at(offset) != 0 || image.pixels.at(offset + 1) != (absent ? 0 : 255)
            || image.pixels.at(offset + 2) != (absent ? 255 : 0))
            throw std::runtime_error("Wrong ring color or position");
    }
}

void testMarking()
{
    const TrayRecipe recipe{640, 480, {{140,240}, {260,240}, {380,240}, {497,240}}};
    const Image image{640, 480, std::vector<std::uint8_t>(640 * 480 * 3)};
    for (int mask = 0; mask < 16; ++mask) {
        std::vector<Point> parts;
        std::vector<int> missing;
        for (int i = 0; i < 4; ++i) {
            if (mask & (1 << i))
                parts.push_back({recipe.centers[i].x, 248});
            else
                missing.push_back(i + 1);
        }
        check(markSlots(image, recipe, parts), recipe, missing);
    }
    if (markSlots(image, recipe, {{140,270}}).missing.size() != 4)
        throw std::runtime_error("Expected a strict 30 pixel boundary");
}

void testSamples(const fs::path &folder)
{
    const auto recipe = calibrateTray(readImage(folder / "tray_001.png"));
    struct Sample {
        const char *name;
        std::vector<int> missing;
    };
    const Sample samples[] = {
        {"tray_001", {}},       {"tray_002", {3}},       {"tray_003", {1}},     {"tray_004", {1,3}},
        {"tray_005", {1,2,3}},  {"tray_006", {1,2,3,4}}, {"tray_007", {2}},     {"tray_008", {1,2}},
        {"tray_009", {2,3}},    {"tray_010", {4}},       {"tray_011", {1,4}},   {"tray_012", {2,4}},
        {"tray_013", {1,2,4}},  {"tray_014", {3,4}},     {"tray_015", {1,3,4}}, {"tray_016", {2,3,4}}
    };
    for (const auto &sample : samples) {
        const auto path = folder / (std::string(sample.name) + ".png");
        std::cout << "Checking " << sample.name << std::endl;
        const auto image = readImage(path);
        check(inspectTray(image, recipe), recipe, sample.missing);
    }
}
} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t *argv[])
#else
int main(int argc, char *argv[])
#endif
{
    try {
        if (argc == 2)
            testSamples(argv[1]);
        else
            testMarking();
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
