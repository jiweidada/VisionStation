#include "execution/image/ImageIO.h"
#include "batch/BatchManager.h"
#include "tray_missing_parts/TrayDetector.h"
#include <opencv2/core/utils/logger.hpp>
#include <iostream>
#include <string>
#include <stdexcept>

namespace fs = std::filesystem;

#ifdef _WIN32
int wmain(int argc, wchar_t *argv[])
#else
int main(int argc, char *argv[])
#endif
{
    try {
        cv::utils::logging::setLogLevel(cv::utils::logging::LOG_LEVEL_WARNING);
        const auto appDir = fs::absolute(argv[0]).parent_path();
        const bool electronic = argc>1 && fs::path(argv[1])=="--electronics";
        if (argc > 1 && (electronic || fs::path(argv[1]) == "--batch")) {
            if (electronic && (argc < 5 || argc > 6))
                throw std::invalid_argument("Usage: --electronics <pico|charger|soic16|lqfp48> <defect|measure|both> <folder> [output]");
            if (!electronic && (argc < 3 || argc > 5))
                throw std::invalid_argument("Usage: --batch <folder> [reference] [output root]");
            vision::BatchRequest request{argv[2], appDir / "tray_001.png", appDir / "results"};
            if (electronic) {
                const auto product = vision::productByName(fs::path(argv[2]).u8string());
                const auto mode = fs::path(argv[3]).u8string();
                if (product==vision::Product::Round || (mode!="measure" && mode!="defect" && mode!="both"))
                    throw std::invalid_argument("Invalid electronic recipe");
                request.recipe = vision::makeRecipe(product, mode=="both" ? vision::InspectionMode::Both :
                    mode=="measure" ? vision::InspectionMode::Measure : vision::InspectionMode::Defect);
                request.folder=argv[4];
                if (argc==6) request.outputRoot=argv[5];
            } else {
                if (argc > 3) request.reference = argv[3];
                if (argc > 4) request.outputRoot = argv[4];
            }
            std::size_t total = 0, done = 0;
            vision::BatchEvents events;
            events.started = [&](std::size_t count) { total = count; };
            events.completed = [&](const vision::TaskRecord &task) {
                std::cout << '[' << ++done << '/' << total << "] " << task.input.filename().u8string()
                          << (task.verdict == vision::Verdict::Ok ? " OK" :
                              task.verdict == vision::Verdict::Ng ? " NG" : " ERROR");
                if (!task.error.empty())
                    std::cout << " | " << task.error;
                for (const auto &frame : task.frames) {
                    if (frame.verdict != vision::Verdict::Ng) continue;
                    std::cout << " | slot " << frame.slot;
                    for (const auto &f : frame.result.findings)
                        std::cout << " " << f.code << (f.pin ? "#"+std::to_string(f.pin) : "");
                    for (const auto &m : frame.result.measurements)
                        if (!m.passed()) std::cout << " " << m.name << "=" << (m.value ? std::to_string(*m.value) : "NA");
                }
                std::cout << std::endl;
            };
            const auto report = vision::runBatch(request, events);
            std::cout << "OK=" << report.ok << " NG=" << report.ng << " ERROR=" << report.failed
                      << " SAVE_ERRORS=" << report.saveErrors << "\nResults: " << report.directory.u8string() << '\n';
            return report.failed || report.saveErrors ? 2 : 0;
        }
        const bool readOnly = argc > 1 && fs::path(argv[1]) == "--read-only";
        const int first = readOnly ? 2 : 1;
        const fs::path input = argc > first ? fs::path(argv[first]) : appDir / "tray_004.png";
        const auto image = vision::readImage(input);
        std::cout << "VisionStation | Image loaded: " << input.filename().u8string()
                  << " | " << image.width << " x " << image.height << '\n';
        if (readOnly)
            return 0;

        const fs::path reference = argc > first + 1 ? fs::path(argv[first + 1]) : appDir / "tray_001.png";
        fs::path output = appDir / input.stem();
        output += "_marked.png";
        if (argc > first + 2)
            output = argv[first + 2];
        if (fs::exists(output) && (fs::equivalent(output, input) || fs::equivalent(output, reference)))
            throw std::runtime_error("Output must differ from input and reference");

        const auto recipe = vision::calibrateTray(vision::readImage(reference));
        const auto result = vision::inspectTray(image, recipe);
        vision::savePng(result.marked, output);
        std::cout << (result.missing.empty() ? "OK" : "NG")
                  << " | count=" << result.parts.size() << " | missing=[";
        for (std::size_t i = 0; i < result.missing.size(); ++i)
            std::cout << (i ? "," : "") << result.missing[i];
        std::cout << "]\nMarked: " << output.u8string() << '\n';
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "Inspection failed: " << error.what() << '\n';
        return 1;
    }
}
