#include "ElectronicBatch.h"
#include "execution/image/ImageIO.h"
#include <algorithm>
#include <stdexcept>

namespace fs = std::filesystem;
namespace vision {
namespace {
bool trayName(const fs::path &folder) {
    const auto name = folder.filename().u8string();
    return name.size()==8 && name.compare(0,5,"tray_")==0 &&
           name.find_first_not_of("0123456789",5)==std::string::npos && name!="tray_000";
}
std::string slotName(int n) {
    return std::string("slot_") + (n<10 ? "0" : "") + std::to_string(n) + ".png";
}
void appendError(std::string &message, const std::string &error) {
    if (!message.empty()) message += " | ";
    message += error;
}
} // namespace

std::vector<fs::path> listTrays(const fs::path &folder) {
    auto input = fs::absolute(folder).lexically_normal();
    if (input.filename().empty()) input=input.parent_path();
    std::vector<fs::path> folders;
    if (input.extension()==".collecting" || !fs::is_directory(input)) return folders;
    if (trayName(input)) return {input}; // 离线复查一盘
    for (const auto &entry : fs::directory_iterator(input))
        if (entry.is_directory() && trayName(entry.path())) folders.push_back(entry.path());
    std::sort(folders.begin(),folders.end());
    // 手动调试时，单次扫描结果可直接从 shot_... 目录复测。
    if (folders.empty() && fs::is_regular_file(input/"slot_01.png")) folders.push_back(input);
    return folders;
}

void processElectronicTray(TaskRecord &task, BatchReport &batch, const BatchEvents &events) {
    const auto &recipe = batch.recipe;
    const auto &product = spec(recipe.product);
    const auto n = static_cast<std::size_t>(product.capacity);
    const auto output = batch.directory/task.input.filename();
    task.frames.resize(n);
    for (std::size_t i=0; i<n; ++i) {
        auto &frame = task.frames[i];
        frame.slot = static_cast<int>(i+1);
        frame.input = task.input/slotName(frame.slot);
    }
    auto begin = [&](StepState &step) {
        step = StepState::Running;
        if (events.changed) events.changed(task);
    };
    auto fail = [&](StepState &step) {
        step = StepState::Failed;
        if (task.inspect==StepState::Pending) task.inspect=StepState::Skipped;
        task.save=StepState::Skipped;
        task.verdict=Verdict::Error;
        ++batch.failed;
    };

    // 只有收到本盘就绪、并核实 N 个槽号、解码和尺寸均正确后，才能启动第一个检测算子。
    begin(task.read);
    std::vector<Image> inputs(n);
    try {
        const auto files = listImages(task.input);
        if (files.size()!=n)
            appendError(task.error,"要求 " + std::to_string(n) + " 张，实际 " +
                        std::to_string(files.size()) + " 张");
        for (std::size_t i=0; i<n; ++i) {
            auto &frame=task.frames[i];
            try {
                if (!std::binary_search(files.begin(),files.end(),frame.input))
                    throw std::runtime_error("缺少槽位原图");
                inputs[i] = readImage(frame.input, [&](const auto &bytes) {
                    if (events.fingerprint) frame.source = events.fingerprint(frame.input, bytes);
                });
                if (inputs[i].width!=product.width || inputs[i].height!=product.height)
                    throw std::runtime_error("图像与产品分辨率不匹配");
            } catch (const std::exception &e) {
                frame.verdict=Verdict::Error;
                frame.error=e.what();
                appendError(task.error,slotName(frame.slot)+" "+frame.error);
            }
        }
    } catch (const std::exception &e) { appendError(task.error,e.what()); }
    if (!task.error.empty()) { fail(task.read); return; }
    task.read=StepState::Succeeded;

    begin(task.inspect);
    std::vector<Image> marks(n);
    for (std::size_t i=0; i<n; ++i) {
        auto &frame=task.frames[i];
        try {
            frame.result=inspectUnit(inputs[i],recipe,marks[i]);
            if (frame.result.present) ++task.partCount;
            else task.missing.push_back(frame.slot);
            frame.verdict=frame.result.passed() ? Verdict::Ok : Verdict::Ng;
            if (frame.verdict==Verdict::Ng) task.rejected.push_back(frame.slot);
        } catch (const std::exception &e) {
            frame.verdict=Verdict::Error;
            frame.error=e.what();
            appendError(task.error,slotName(frame.slot)+" "+frame.error);
        }
        inputs[i]={}; // 一盘完成后仅保留结构化明细，不将整批像素带进 UI
    }
    if (!task.error.empty()) { fail(task.inspect); return; }
    task.inspect=StepState::Succeeded;
    task.verdict=task.rejected.empty() ? Verdict::Ok : Verdict::Ng;
    if (task.verdict==Verdict::Ok) ++batch.ok; else ++batch.ng;

    // 预览优先显示首个不合格槽。单件的回看路径保留在 frames，不发送 N 次整盘进度。
    const auto focus=task.rejected.empty() ? 0 : task.rejected.front()-1;
    if (events.inspected) {
        TrayResult preview;
        preview.marked=std::move(marks[focus]);
        events.inspected(task.frames[focus].input,preview);
        marks[focus]=std::move(preview.marked);
    }
    begin(task.save);
    for (std::size_t i=0; i<n; ++i) {
        auto &frame=task.frames[i];
        try {
            fs::create_directories(output);
            const auto path=output/(frame.input.stem().u8string()+"_marked.png");
            savePng(marks[i],path);
            frame.marked=path;
        } catch (const std::exception &e) {
            frame.error=e.what();
            appendError(task.error,slotName(frame.slot)+" "+frame.error);
        }
    }
    task.marked=task.frames[focus].marked;
    task.save=task.error.empty() ? StepState::Succeeded : StepState::Failed;
    if (task.save==StepState::Failed) ++batch.saveErrors;
}
} // namespace vision
