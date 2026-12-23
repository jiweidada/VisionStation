#include "BatchManager.h"
#include "ElectronicBatch.h"
#include "execution/image/ImageIO.h"
#include "execution/storage/BatchStorage.h"
#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace fs = std::filesystem;

namespace vision {
std::vector<fs::path> listImages(const fs::path &folder)
{
    std::vector<fs::path> files;
    for (const auto &entry : fs::directory_iterator(folder)) {
        if (!entry.is_regular_file())
            continue;
        auto ext = entry.path().extension().u8string();
        std::transform(ext.begin(), ext.end(), ext.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" ||
            ext == ".tif" || ext == ".tiff")
            files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    return files;
}

BatchReport runBatch(const BatchRequest &request, const BatchEvents &events)
{
    // 启动时固定清单和标定结果。新加入的图片留到下一批。
    const bool electronic = request.recipe.product != Product::Round;
    if (electronic) validate(request.recipe);
    std::vector<fs::path> files;
    if (!request.recordedInputs.empty()) {
        if (request.expected || !request.resumeDirectory.empty())
            throw std::invalid_argument("复检不能同时指定联机或恢复任务");
        files = request.recordedInputs;
    } else if (request.expected) {
        if (!events.awaitImage || request.expected > 999)
            throw std::invalid_argument("Invalid online batch");
        for (std::size_t i = 1; i <= request.expected; ++i) {
            const auto number = std::to_string(i);
            files.push_back(request.folder / ("tray_" + std::string(3 - number.size(), '0') + number +
                                               (electronic ? "" : ".png")));
        }
    } else {
        files = electronic ? listTrays(request.folder) : listImages(request.folder);
    }
    if (files.empty())
        throw std::runtime_error(electronic ? "未找到已发布的载盘目录" : "No images in input folder");
    // 圆件用满盘参考图标定。电子件通过载台居中，按产品的相机配置检查单件。
    const auto recipe = electronic ? TrayRecipe{} : calibrateTray(readImage(request.reference));
    BatchReport report;
    report.recipe = request.recipe;
    report.total = files.size();
    // 先给全部载盘建档，每盘的读取、检测、保存状态都是 Pending。
    report.tasks.resize(files.size());
    for (std::size_t i = 0; i < files.size(); ++i)
        report.tasks[i].input = files[i];
    if (!request.resumeDirectory.empty()) {
        if (!request.expected || request.restored.size() > files.size() ||
            !fs::is_directory(request.resumeDirectory))
            throw std::runtime_error("原批次目录或进度无效");
        report.directory = request.resumeDirectory;
        for (std::size_t i = 0; i < request.restored.size(); ++i) {
            const auto &old = request.restored[i];
            if (old.input.lexically_normal() != files[i].lexically_normal() || old.verdict == Verdict::Pending)
                throw std::runtime_error("原批次图片来源或检测记录不一致");
            report.tasks[i] = old;
            if (old.verdict == Verdict::Ok) ++report.ok;
            else if (old.verdict == Verdict::Ng) ++report.ng;
            else ++report.failed;
            if (old.save == StepState::Failed) ++report.saveErrors;
        }
    } else {
        report.directory = createBatchDirectory(request.outputRoot);
    }
    if (events.prepared)
        events.prepared(report.directory, report.total);
    if (events.started)
        events.started(report.total);

    // 一次只推进一盘。停止后仍标记后续记录，明细表才能区分未执行和执行失败。
    std::size_t sequence = 0;
    for (auto &task : report.tasks) {
        ++sequence;
        if (sequence <= request.restored.size())
            continue;
        if (report.stopped || (events.stopRequested && events.stopRequested()) ||
            (request.expected && !events.awaitImage(sequence))) {
            report.stopped = true;
            task.read = task.inspect = task.save = StepState::Skipped;
            continue;
        }
        const auto &file = task.input;
        if (electronic) {
            processElectronicTray(task, report, events);
            // 单件预览不触发分拣。整盘完成后才通知联机线程回写一次 OK、NG 或 ERROR。
            if (events.completed) events.completed(task);
            continue;
        }
        // 按引用改动当前任务的对应字段，随后把最新状态通知界面。
        auto begin = [&](StepState &step) {
            step = StepState::Running;
            if (events.changed)
                events.changed(task);
        };
        TrayResult result;
        begin(task.read);
        try {
            const auto image = readImage(file, [&](const auto &bytes) {
                if (events.fingerprint) task.source = events.fingerprint(file, bytes);
            });
            task.read = StepState::Succeeded;
            begin(task.inspect);
            result = inspectTray(image, recipe);
            task.missing = result.missing;
            task.partCount = result.parts.size();
            // 能得出缺件结论，说明算法已正常完成。
            task.verdict = task.missing.empty() ? Verdict::Ok : Verdict::Ng;
            task.inspect = StepState::Succeeded;
        } catch (const std::exception &e) {
            // 哪一步仍在 Running，异常就发生在哪一步。只标记这一张，继续下一张。
            if (task.read == StepState::Running) {
                task.read = StepState::Failed;
                task.inspect = StepState::Skipped;
            } else {
                task.inspect = StepState::Failed;
            }
            task.save = StepState::Skipped;
            task.verdict = Verdict::Error;
            task.error = e.what();
            ++report.failed;
        }

        if (task.verdict != Verdict::Error) {
            if (task.verdict == Verdict::Ok)
                ++report.ok;
            else
                ++report.ng;
            if (events.inspected)
                events.inspected(file, result);
            // 保存失败单独记账，保留已得出的检测结论。
            begin(task.save);
            try {
                auto path = report.directory / (file.extension() == ".png" ? file.stem() : file.filename());
                path += "_marked.png";
                savePng(result.marked, path);
                task.marked = path;
                task.save = StepState::Succeeded;
            } catch (const std::exception &e) {
                task.error = e.what();
                task.save = StepState::Failed;
                ++report.saveErrors;
            }
        }
        // 不论成功、缺件还是坏图，每张实际处理的图片都只增加一次进度。
        if (events.completed)
            events.completed(task);
    }
    if (!events.deferExport || !events.deferExport())
        writeReport(report);
    return report;
}
} // namespace vision
