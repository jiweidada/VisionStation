#pragma once

#include "tray_missing_parts/TrayDetector.h"
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace vision {

struct BatchRequest {
    std::filesystem::path folder;
    std::filesystem::path reference;
    std::filesystem::path outputRoot;
    std::size_t expected = 0; // 零为离线目录，非零为本批将依次到达的原图数
};

// 一张图只有一个检测结论。缺件是正常得出的 NG，读图或算法出错才是 Error。
enum class Verdict {
    Pending, // 还没有检测结论，包括停止时尚未处理的图片
    Ok,      // 四个槽位都有零件
    Ng,      // 至少一个槽位缺件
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

// 一个任务对应一张图片。只长期保留路径、状态和结果，避免把整批像素留在内存里。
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
};

struct BatchReport {
    std::filesystem::path directory;
    // 已处理数 = ok + ng + failed。saveErrors 可能和 ok、ng 重叠，不重复累加。
    std::size_t total = 0, ok = 0, ng = 0, failed = 0, saveErrors = 0;
    std::vector<TaskRecord> tasks;
    bool stopped = false;
};

struct BatchEvents {
    // 回调让控制台和 Qt 界面复用同一段流程。管理器本身不依赖 Qt。
    std::function<void(std::size_t)> started;
    // 每步开始时通知观察者。单张结束后的完整状态通过 completed 通知。
    std::function<void(const TaskRecord &)> changed;
    // 检测成功立即发送预览，不等待界面重绘就继续存图。
    std::function<void(const std::filesystem::path &, const TrayResult &)> inspected;
    std::function<void(const TaskRecord &)> completed;
    // 在两张图片之间检查停止请求，避免打断正在写入的图片。
    std::function<bool()> stopRequested;
    // 在线工位逐张通知正式文件已就绪。返回 false 结束等待，余下任务跳过。
    std::function<bool(std::size_t)> awaitImage;
};

// 同步串行执行，调用方决定在哪个线程运行。回调只在当前任务内借用数据。
std::vector<std::filesystem::path> listImages(const std::filesystem::path &folder);
BatchReport runBatch(const BatchRequest &request, const BatchEvents &events = {});

} // namespace vision
