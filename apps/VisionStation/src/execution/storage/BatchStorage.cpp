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

void writePlacements(const fs::path &dir,const std::vector<TrayPlacement> &confirmed)
{
    // 只记录下位机已经完成的动作。没有回执的盘绝不根据视觉结论推测去向。
    std::ofstream out(dir/"placements.csv",std::ios::binary);
    out<<"\xEF\xBB\xBF"<<"plc_batch,tray,carrier,destination,ng_slot\r\n";
    for (const auto &p:confirmed) {
        out<<p.batch<<",tray_"<<std::setfill('0')<<std::setw(3)<<p.sequence<<','
           <<char('A'+p.carrier-1)<<','<<(p.ngSlot ? "NG" : "BELT")<<',';
        if (p.ngSlot) out<<p.ngSlot;
        out<<"\r\n";
    }
    out.close();
    if (!out) throw std::runtime_error("无法保存分拣反馈表");
}

const char *stateName(StepState step)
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

const char *verdictName(Verdict verdict) {
    switch (verdict) {
    case Verdict::Ok: return "OK";
    case Verdict::Ng: return "NG";
    case Verdict::Error: return "ERROR";
    default: return "SKIPPED";
    }
}

static void writeElectronics(const BatchReport &report, const fs::path &destination) {
    const auto &recipe=report.recipe;
    auto create = [&](const char *name, const char *columns) {
        std::ofstream out(destination/name, std::ios::binary);
        out << "\xEF\xBB\xBF" << "product,mode,tray,slot," << columns << "\r\n";
        out << std::fixed << std::setprecision(5);
        return out;
    };
    auto units = create("slots.csv", "verdict,summary,source,marked,error");
    auto issues = create("findings.csv", "code,description,pin,x_px,y_px");
    auto values = create("measurements.csv", "item,nominal_mm,lower_mm,upper_mm,value_mm,verdict");
    for (const auto &task : report.tasks) {
        for (const auto &frame : task.frames) {
            auto prefix = std::string(spec(recipe.product).key) + "," + modeName(recipe.mode) + "," +
                csvField(task.input.filename().u8string()) + "," + std::to_string(frame.slot) + ",";
            const bool valid=frame.verdict==Verdict::Ok || frame.verdict==Verdict::Ng;
            units << prefix << verdictName(frame.verdict) << ','
                  << csvField(valid ? frame.result.summary() : "") << ','
                  << csvField(fs::absolute(frame.input).u8string()) << ','
                  << csvField(frame.marked.lexically_relative(report.directory).generic_u8string()) << ','
                  << csvField(frame.error) << "\r\n";
            for (const auto &f : frame.result.findings) {
                issues << prefix << f.code << ',' << csvField(f.text) << ',';
                if (f.pin) issues << f.pin;
                issues << ',' << f.pixel.x << ',' << f.pixel.y << "\r\n";
            }
            for (const auto &m : frame.result.measurements) {
                values << prefix << csvField(m.name) << ',' << m.nominal << ',' << m.lower << ',' << m.upper << ',';
                if (m.value) values << *m.value;
                values << ',' << (m.passed() ? "OK" : m.value ? "NG" : "NA") << "\r\n";
            }
        }
    }
    units.close(); issues.close(); values.close();
    if (!units || !issues || !values) throw std::runtime_error("无法保存电子件明细或量测报告");
}

void writeReport(const BatchReport &report)
{
    writeReport(report, report.directory);
}

void writeReport(const BatchReport &report, const fs::path &destination)
{
    const auto path = destination / "results.csv";
    std::ofstream out(path, std::ios::binary);
    const bool electronic=report.recipe.product!=Product::Round;
    out << "\xEF\xBB\xBF" << "batch,image,verdict,count,missing_slots,marked_image,read,inspect,save,error";
    if (electronic) out << ",product,mode,ng_slots,expected_frames,source_batch,span_tol_mm,pitch_tol_mm,offset_tol_mm";
    out << "\r\n";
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
        out << ',' << csvField(electronic ? task.marked.lexically_relative(report.directory).generic_u8string()
                                          : task.marked.filename().u8string()) << ','
            << stateName(task.read) << ',' << stateName(task.inspect) << ',' << stateName(task.save) << ','
            << csvField(task.error);
        if (electronic) {
            const auto &r=report.recipe;
            out << ',' << spec(r.product).key << ',' << modeName(r.mode) << ',';
            for (std::size_t i=0; i<task.rejected.size(); ++i)
                out << (i ? "|" : "") << task.rejected[i];
            out << ',' << spec(r.product).capacity << ',' << csvField(task.input.parent_path().filename().u8string())
                << ',' << r.limits.span << ',' << r.limits.pitch << ',' << r.limits.offset;
        }
        out << "\r\n";
    }
    out.close();
    if (!out)
        throw std::runtime_error("Cannot save results: " + path.u8string());
    if (electronic) writeElectronics(report,destination);
}
} // namespace vision
