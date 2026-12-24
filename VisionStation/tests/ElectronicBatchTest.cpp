#include "batch/BatchManager.h"
#include "execution/image/ImageIO.h"
#include "execution/storage/BatchStorage.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace vision;
namespace fs=std::filesystem;

void check(bool valid,const char *message) {
    if (!valid) throw std::runtime_error(message);
}
void verifyFeatures(const fs::path &root,Product product) {
    const auto folder=root/spec(product).key;
    const bool pico=product==Product::Pico, charger=product==Product::Charger;
    const bool soic=product==Product::Soic16, chip=!pico && !charger;
    auto examine=[&](int tray,int slot,Recipe recipe) {
        const auto file=folder/("tray_00"+std::to_string(tray))/
            (std::string("slot_")+(slot<10?"0":"")+std::to_string(slot)+".png");
        Image marked;
        const auto image=readImage(file);
        auto result=inspectUnit(image,recipe,marked);
        check(marked.valid() && marked.pixels!=image.pixels,"Missing overlay");
        return result;
    };
    const auto defect=makeRecipe(product,InspectionMode::Defect);
    auto measure=makeRecipe(product,InspectionMode::Measure);
    auto issue=[&](int tray,int slot,const std::string &code,int pin=0) {
        auto r=examine(tray,slot,defect);
        check(!r.passed() && r.findings.size()==1,"Unexpected defect count");
        const auto &f=r.findings.front();
        check(f.code==code && f.pin==pin,"Defect or pin number mismatch");
        check(f.pixel.x>0 && f.pixel.y>0,"Finding without coordinates");
    };
    issue(2,2,"EMPTY");
    issue(3,1,pico ? "USB_MISSING" : charger ? "CAP_MISSING" : "MISSING_PIN",chip ? (soic?4:17) : 0);
    issue(4,chip ? 6 : 2,pico ? "BUTTON_MISSING" : charger ? "IC_REVERSED" : "ORIENTATION",pico ? 0 : 1);
    issue(6,pico ? 1 : spec(product).capacity,pico ? "USB_SHIFT" : charger ? "IC_MISSING" : "BENT_PIN",
          chip ? (soic ? 11 : 6) : 0);
    const auto nominal=examine(1,1,measure);
    check(nominal.passed() && nominal.measurements.size()==(soic?3:4),"Nominal dimensions");
    for (const auto &m:nominal.measurements)
        check(m.value && std::abs(*m.value-m.nominal)<.05,"Out of calibration");
    const int slot=pico ? 2 : charger ? 3 : 4;
    auto undersize=examine(5,slot,measure);
    check(!undersize.passed() && examine(5,slot,defect).passed(),"Modes must remain independent");
    double expected=pico ? 46.295 : charger ? 12.3456 : soic ? 5.58 : 8.46;
    check(std::any_of(undersize.measurements.begin(),undersize.measurements.end(),[&](const auto &m){
        return !m.passed() && m.value && std::abs(*m.value-expected)<.05;
    }),"Scaled feature not measured");
    measure.limits.span=1.0;
    check(examine(5,slot,measure).passed(),"Updated tolerances ignored");
    if (chip) {
        auto missing=examine(3,1,measure);
        check(!missing.passed() && !missing.measurements.front().value,"Incomplete lead row marked OK");
        check(!examine(6,spec(product).capacity,measure).passed(),"Bent pin hidden by mean pitch");
    }
}

void handoff(const fs::path &source,const fs::path &root) {
    fs::create_directories(root/"tray_001.collecting");
    fs::copy_file(source/"pico/tray_001/slot_01.png",root/"tray_001.collecting/slot_01.png");
    check(listTrays(root).empty() && listTrays(root/"tray_001.collecting").empty(),"Exposed partial directory");
    BatchRequest req{root,{},root/"reports",3,makeRecipe(Product::Pico,InspectionMode::Defect)};
    int waiting=0, inspected=0, completed=0, started=0;
    BatchEvents events;
    events.awaitImage=[&](std::size_t seq) {
        check(seq==std::size_t(completed+1) && completed==waiting,"Repeated or early handoff");
        ++waiting;
        if (seq==1) {
            fs::copy_file(source/"pico/tray_001/slot_02.png",root/"tray_001.collecting/slot_02.png");
            fs::rename(root/"tray_001.collecting",root/"tray_001");
        } else if (seq==2) {
            // 数量相同但槽号错误，也不能发 OK/NG。
            fs::create_directory(root/"tray_002");
            for (auto name:{"slot_01.png","slot_03.png"})
                fs::copy_file(source/"pico/tray_001/slot_01.png",root/"tray_002"/name);
        } else {
            // 交换两件样本的位置。NG 必须随图像内容迁移，不能依赖样本名。
            fs::create_directory(root/"tray_003");
            fs::copy_file(source/"pico/tray_002/slot_02.png",root/"tray_003/slot_01.png");
            fs::copy_file(source/"pico/tray_006/slot_01.png",root/"tray_003/slot_02.png");
        }
        return true;
    };
    events.changed=[&](const TaskRecord &task) {
        check(waiting>completed,"Read before tray release");
        if (task.inspect==StepState::Running) {
            check(task.read==StepState::Succeeded && task.frames.size()==2,"Inspect before all frames read");
            ++started;
        }
    };
    events.inspected=[&](const auto &,const auto &){++inspected;};
    events.completed=[&](const TaskRecord &task) {
        ++completed;
        check(completed==waiting && task.frames.size()==2,"One reply per tray");
        if (completed==1) check(task.verdict==Verdict::Ok,"Good tray");
        if (completed==2) check(task.verdict==Verdict::Error && task.inspect==StepState::Skipped,"Wrong slots");
        if (completed==3) check(task.verdict==Verdict::Ng && task.rejected==std::vector<int>{1,2} &&
            task.missing==std::vector<int>{1} && task.frames[1].result.findings.at(0).code=="USB_SHIFT",
            "Incomplete tray aggregation");
    };
    auto report=runBatch(req,events);
    check(completed==3 && inspected==2 && started==2 && report.ok==1 && report.ng==1 &&
          report.failed==1 && !report.saveErrors,"Invalid totals");
    for(auto file:{"results.csv","slots.csv","findings.csv","measurements.csv"})
        check(fs::file_size(report.directory/file)>25,"Missing traceability file");
    req.expected=0;
    req.folder=root/"tray_001";
    std::ofstream(root/"tray_001/slot_02.png",std::ios::binary)<<"bad";
    auto bad=runBatch(req);
    check(bad.failed==1 && bad.tasks[0].inspect==StepState::Skipped && !bad.ng,"Broken picture treated as missing component");
    req.expected=2;
    events.awaitImage=[](auto){return false;};
    auto stopped=runBatch(req,events);
    check(stopped.stopped && stopped.tasks[0].read==StepState::Skipped && completed==3,"Stopped tray was handed off");
}
#ifdef _WIN32
int wmain(int argc,wchar_t **argv)
#else
int main(int argc,char **argv)
#endif
{
    try {
        if (argc!=3) return 2;
        for (auto p:{Product::Pico,Product::Charger,Product::Soic16,Product::Lqfp48})
            verifyFeatures(argv[1],p);
        handoff(argv[1],createBatchDirectory(argv[2]));
        return 0;
    } catch(const std::exception &e) {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
