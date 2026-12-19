#include "batch/BatchManager.h"
#include "execution/storage/BatchStorage.h"
#include "execution/image/ImageIO.h"
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace vision;

#ifdef _WIN32
int wmain(int argc, wchar_t *argv[])
#else
int main(int argc, char *argv[])
#endif
{
    try {
        if (argc != 3)
            return 2;
        const fs::path source = argv[1];
        const auto root = createBatchDirectory(argv[2]);
        const auto input = root / "input";
        fs::create_directories(input);
        for (const auto &file : listImages(source))
            fs::copy_file(file, input / file.filename(), fs::copy_options::overwrite_existing);
        const auto bad = input / "tray_003_bad.png";
        std::ofstream(bad) << "invalid png";
        const auto reference = source / "tray_001.png";
        std::size_t completed = 0, inspected = 0;
        BatchEvents events;
        events.started = [&](std::size_t total) {
            if (total != 17)
                throw std::runtime_error("Unexpected task count");
            fs::copy_file(reference, input / "z_new.png");
        };
        events.inspected = [&](const auto &, const auto &) { ++inspected; };
        events.completed = [&](const TaskRecord &task) {
            ++completed;
            if (task.verdict == Verdict::Error) {
                if (task.input != bad || task.error.empty() || !task.marked.empty() ||
                    task.read != StepState::Failed || task.inspect != StepState::Skipped ||
                    task.save != StepState::Skipped)
                    throw std::runtime_error("Bad image not isolated");
            } else if (!fs::exists(task.marked) || task.read != StepState::Succeeded ||
                       task.inspect != StepState::Succeeded || task.save != StepState::Succeeded) {
                throw std::runtime_error("Missing output file");
            }
        };
        const BatchRequest request{input, reference, root / "results"};
        const auto report = runBatch(request, events);
        if (report.ok != 1 || report.ng != 15 || report.failed != 1 || report.saveErrors ||
            completed != 17 || inspected != 16 || report.tasks.back().input.filename() != "tray_016.png" ||
            !fs::exists(report.directory / "results.csv"))
            throw std::runtime_error("Incomplete report or incorrect batch totals");

        BatchEvents stop;
        stop.stopRequested = [&] { return completed > 17; };
        stop.completed = [&](const TaskRecord &) { ++completed; };
        const auto partial = runBatch(request, stop);
        if (!partial.stopped || partial.total != 18 || partial.tasks.size() != 18 ||
            partial.tasks[1].read != StepState::Skipped || completed != 18 ||
            partial.directory == report.directory)
            throw std::runtime_error("Stop or repeat run failed");

        // 用尺寸不符的图片触发检测失败，再用同名目录模拟一次存图失败。
        // 检查两类失败能否被区分，以及第三张能否正常保存。
        const auto extra = root / "faults";
        fs::create_directories(extra);
        savePng({2, 2, std::vector<std::uint8_t>(12)}, extra / "01.png");
        fs::copy_file(reference, extra / "02.png");
        fs::copy_file(reference, extra / "03.png");
        BatchEvents faultEvents;
        const auto output = root / "fault-results";
        faultEvents.started = [&](std::size_t) {
            const auto dest = fs::directory_iterator(output)->path();
            fs::create_directory(dest / "02_marked.png");
        };
        const auto faults = runBatch({extra, reference, output}, faultEvents);
        if (faults.tasks.size() != 3 || faults.failed != 1 || faults.ok != 2 || faults.saveErrors != 1 ||
            faults.tasks[0].inspect != StepState::Failed || faults.tasks[0].save != StepState::Skipped ||
            faults.tasks[1].verdict != Verdict::Ok || faults.tasks[1].save != StepState::Failed ||
            faults.tasks[2].save != StepState::Succeeded)
            throw std::runtime_error("Incorrect inspection or save error state");
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
