#include "BatchStorage.h"
#include "batch/BatchManager.h"
#include <chrono>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace vision {
fs::path createBatchDirectory(const fs::path &root)
{
    fs::create_directories(root);
    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    std::ostringstream id;
    id << std::put_time(&local, "%Y%m%d_%H%M%S");
    for (int n = 0;; ++n) {
        const auto folder = root / (id.str() + (n ? "_" + std::to_string(n) : ""));
        if (fs::create_directory(folder))
            return folder;
    }
}

static std::string csvField(std::string value)
{
    if (!value.empty() && value.find_first_of("=+-@\t\r") == 0)
        value.insert(0, "'");
    std::string quoted = "\"";
    for (char c : value) {
        if (c == '"')
            quoted += '"';
        quoted += c;
    }
    return quoted + '"';
}

static const char *stateName(StepState step)
{
    switch (step) {
    case StepState::Pending: return "pending";
    case StepState::Running: return "running";
    case StepState::Succeeded: return "success";
    case StepState::Failed: return "failed";
    case StepState::Skipped: return "skipped";
    }
    return "unknown";
}

void writeReport(const BatchReport &report)
{
    const auto path = report.directory / "results.csv";
    std::ofstream out(path, std::ios::binary);
    out << "\xEF\xBB\xBF" << "batch,image,verdict,count,missing_slots,marked_image,read,inspect,save,error\r\n";
    for (const auto &task : report.tasks) {
        out << csvField(report.directory.filename().u8string()) << ','
            << csvField(task.input.filename().u8string()) << ',';
        if (task.verdict == Verdict::Pending)
            out << "SKIPPED,,";
        else if (task.verdict == Verdict::Error)
            out << "ERROR,,";
        else
            out << (task.verdict == Verdict::Ok ? "OK," : "NG,") << task.partCount << ',';
        for (std::size_t i = 0; i < task.missing.size(); ++i)
            out << (i ? "|" : "") << task.missing[i];
        out << ',' << csvField(task.marked.filename().u8string()) << ','
            << stateName(task.read) << ',' << stateName(task.inspect) << ',' << stateName(task.save) << ','
            << csvField(task.error) << "\r\n";
    }
    out.close();
    if (!out)
        throw std::runtime_error("Cannot save results: " + path.u8string());
}
} // namespace vision
