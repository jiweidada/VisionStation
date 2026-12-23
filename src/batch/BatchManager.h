#pragma once

#include "tray_missing_parts/TrayDetector.h"
#include "electronics/Inspection.h"
#include "SourceStamp.h"
#include <filesystem>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace vision {

struct TaskRecord;

struct BatchRequest {
    std::filesystem::path folder;
    std::filesystem::path reference;
    std::filesystem::path outputRoot;
    std::size_t expected = 0; // 零为离线目录，非零表示联机计划盘数
    Recipe recipe;
    std::filesystem::path resumeDirectory;
    std::vector<TaskRecord> restored;
    std::vector<std::filesystem::path> recordedInputs; // 复检按原批次盘序读取，避免把后来新增的盘混进来
};

// 以盘为交接单位。缺件或尺寸超差是 NG，缺图、坏图或算法异常才是 Error。
enum class Verdict {
    Pending, // 还没有检测结论，包括停止时尚未处理的图片
    Ok,      // 选定项目全部通过
    Ng,      // 至少有一个槽位不合格
    Error    // 无法判定，原因保存在 TaskRecord::error
};

// 每道工序各用一份状态。比如坏图对应「读取失败、检测跳过、保存跳过」。
enum class StepState {
    Pending,   // 等待执行
    Running,   // 正在执行
    Succeeded, // 已成功，检测结果可以是 OK 或 NG
    Failed,    // 执行时出错
    Skipped    // 前置步骤失败或用户已停止，本步不再执行
};

struct FrameRecord {
    int slot = 0;
    std::filesystem::path input, marked;
    Verdict verdict = Verdict::Pending;
    UnitResult result;
    std::string error;
    SourceStamp source;
};

// 一个任务对应一盘。四孔盘只有一张原图，电子件盘有多张近照，但只能回传一次结论。
struct TaskRecord {
    std::filesystem::path input;
    std::filesystem::path marked; // 标注图保存成功后才填入
    StepState read = StepState::Pending;    // 读取并解码原图
    StepState inspect = StepState::Pending; // 定位零件、匹配槽位、生成标注图
    StepState save = StepState::Pending;    // 将标注图写入结果目录
    Verdict verdict = Verdict::Pending;
    std::size_t partCount = 0;
    std::vector<int> missing; // 缺件槽位从 1 开始编号，先看 verdict 再使用
    std::string error;
    std::vector<FrameRecord> frames;
    std::vector<int> rejected; // 所有 NG 槽位。missing 只记录整件缺失
    SourceStamp source;
};

struct BatchReport {
    std::filesystem::path directory;
    // 已处理数 = ok + ng + failed。saveErrors 可能和 ok、ng 重叠，不重复累加。
    std::size_t total = 0, ok = 0, ng = 0, failed = 0, saveErrors = 0;
    std::vector<TaskRecord> tasks;
    bool stopped = false;
    Recipe recipe;
};

struct BatchEvents {
    // 回调让控制台和 Qt 界面复用同一段流程。管理器本身不依赖 Qt。
    std::function<void(std::size_t)> started;
    // 每步开始时通知观察者。整盘结束后，completed 只发送一次完整状态。
    std::function<void(const TaskRecord &)> changed;
    // 检测成功立即发送预览，不等待界面重绘就继续存图。
    std::function<void(const std::filesystem::path &, const TrayResult &)> inspected;
    std::function<void(const TaskRecord &)> completed;
    // 在两盘之间检查停止请求，避免打断当前盘的判定和结果保存。
    std::function<bool()> stopRequested;
    // 每盘只等一次，收到完整目录发布信号前，不读图、不检测。
    std::function<bool(std::size_t)> awaitImage;
    // 路径和清单确定后、处理第一盘之前，允许上位机先保存本次运行。
    std::function<void(const std::filesystem::path &, std::size_t)> prepared;
    std::function<bool()> deferExport;
    // 记录与解码器完全相同的字节，不在入库时按路径重新打开图片。
    std::function<SourceStamp(const std::filesystem::path &, const std::vector<std::uint8_t> &)> fingerprint;
};

// 同步串行执行，调用方决定在哪个线程运行。回调只在当前任务内借用数据。
std::vector<std::filesystem::path> listImages(const std::filesystem::path &folder);
std::vector<std::filesystem::path> listTrays(const std::filesystem::path &folder);
BatchReport runBatch(const BatchRequest &request, const BatchEvents &events = {});

} // namespace vision
