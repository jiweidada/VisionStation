// 电子件工位沿用 TrayTransfer 的机械、气缸、互锁和 Modbus 批次逻辑。
#include "core/MainController.h"
#include "LineCamera.h"
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <iostream>

#ifndef ELECTRONICS_LINE
#error ElectronicsLine requires the compact station configuration.
#endif

namespace fs=std::filesystem;
using Bytes=std::vector<unsigned char>;
namespace {
std::string configure(WebotsContext &ctx,int argc,char **argv) {
  if (argc<8 || argc!=4+2*std::stoi(argv[3])) throw std::runtime_error("Missing product or slot positions");
  const std::string key=argv[1];
  ctx.product=key=="pico"?1:key=="charger"?2:key=="soic16"?3:key=="lqfp48"?4:0;
  if (!ctx.product || std::stoi(argv[3])!=std::array<int,5>{0,2,4,16,12}[ctx.product])
    throw std::runtime_error("Product / capacity mismatch");
  for (int i=4;i<argc;i+=2) {
    // 盘相对世界绕 Z 旋转 -90°。滑台做相反位移，让目标槽中心到达光心。
    const double dx=-std::stod(argv[i+1])*.001,dy=std::stod(argv[i])*.001;
    if (!std::isfinite(dx+dy) || std::abs(dx)>.016 || std::abs(dy)>.022)
      throw std::runtime_error("XY station travel exceeded");
    ctx.scanOffsets.push_back({dx,dy,0});
  }
  if (!std::getenv("VISION_PLC_PORT")) _putenv_s("VISION_PLC_PORT",argv[2]);
  if (!std::getenv("VISION_CAPTURE_ROOT")) {
    const auto root=fs::path(ctx.sim.getProjectPath())/"captures"/"electronics"/key;
    _putenv_s("VISION_CAPTURE_ROOT",root.string().c_str());
  }
  return key;
}

void prepareSamples(webots::Supervisor &sim,const std::string &key) {
  // 只在装盘时使用。PLC 不向检测程序传递任何缺陷标签或答案。
  auto hide=[&](char carrier,const char *name) {
    auto *insert=sim.getFromDef(std::string("INSERT_")+carrier);
    auto *part=insert?insert->getFromProtoDef(name):nullptr;
    if (!part) throw std::runtime_error(std::string("Missing part ")+name);
    part->setVisibility(sim.getFromDef("LINE_VIEW"),false);
    part->setVisibility(sim.getFromDef("TOP_CAMERA"),false);
  };
  hide('B',"SLOT_02");
  if (key=="pico") {
    hide('C',"SLOT_01_USB");
    hide('D',"SLOT_02_BUTTON");
  } else if (key=="charger") {
    hide('C',"SLOT_01_CAP");
    hide('F',"SLOT_04_IC");
  } else {
    hide('C',key=="soic16"?"SLOT_01_PIN_04":"SLOT_01_PIN_17");
  }
}

// 可选本机 D 键演示。逐槽暂存采样像素，只在整盘回零后与 A 盘比较。
// 上位机通过 Modbus 启动时，本类既不读帧，也不回传判定。
class Demo {
public:
  Demo(WebotsContext &ctx,MainController &plc,const std::string &product)
    : ctx_(ctx),plc_(plc),product_(product),camera_(ctx.sim.getCamera("camera")) {
    if (const auto *dir=std::getenv("ELECTRONICS_LINE_CHECK");dir && *dir) {
      check_=fs::path(dir)/product;
      fs::create_directories(check_);
    }
    banner("D: local demo    /    Modbus: external inspection");
  }
  bool tick() {
    const auto &bus=plc_.registers();
    const auto r=bus.read();
    const bool pressed=plc_.keyDown('D');
    const bool start=(pressed && !held_) || (checking() && !batch_ && ctx_.sim.getTime()>=.64);
    held_=pressed;
    if (checking() && (r[7] || ctx_.sim.getTime()>320)) throw std::runtime_error("Line fault or timeout");
    if (start && !batch_ && r[4]==uint16_t(BatchState::Idle) && r[29]==station::trayCount) {
      const uint32_t id=uint32_t(std::time(nullptr));
      if (bus.write({0,1,id,station::trayCount})) {
        std::cerr<<"Start rejected. Check automatic mode and home position."<<std::endl;
        if (checking()) throw std::runtime_error("Demo start rejected");
      } else {
        batch_=id;
        banner("DEMO    /    A = full reference    /    P: pause");
        screenshot("ready");
      }
      return true;
    }
    if (!batch_) {
      if (r[4]==uint16_t(BatchState::Running)) banner("PLC    /    external inspection");
      return true;
    }
    if (((uint32_t(r[1])<<16)|r[2])!=batch_) return true;
    if (r[6]==10 && r[32]>frames_.size()) {
      if (r[32]!=frames_.size()+1) throw std::runtime_error("Nonsequential scan");
      frames_.push_back(sample());
      if (r[5]==0 && r[32]==1) screenshot("scan");
    }
    if (r[0] && !r[10]) {
      const auto seq=r[0];
      if (r[8]!=4 || r[21]!=uint16_t(TrayPlace::Nest) || r[33] || frames_.size()!=r[31])
        throw std::runtime_error("Tray not ready for inspection");
      if (seq==1) reference_=frames_;
      std::vector<int> changed;
      for (size_t i=0;i<frames_.size();++i) {
        const auto &now=frames_[i],&ref=reference_.at(i);
        int different=0;
        for (size_t n=0;n<now.size();n+=3) {
          int delta=0;
          for (int k=0;k<3;++k) delta+=std::abs(int(now[n+k])-int(ref[n+k]));
          different+=delta>50;
        }
        if (different>now.size()/3*.00050) changed.push_back(int(i+1));
      }
      frames_.clear();
      std::string result=seq==1?"REFERENCE":changed.empty()?"OK":"NG  changed";
      for (int slot:changed) result+=" "+std::to_string(slot);
      banner(std::string("DEMO    /    ")+char('A'+seq-1)+"    /    "+result);
      std::cout<<product_<<" tray "<<seq<<" "<<result<<std::endl;
      if (bus.write({0,uint16_t(changed.empty()?Decision::Ok:Decision::Ng),batch_,seq}))
        throw std::runtime_error("Demo verdict refused");
    }
    if (r[4]==uint16_t(BatchState::Complete) && !finished_) {
      finished_=true;
      banner("DEMO    /    "+std::to_string(r[5]-r[28])+" OK    /    "+std::to_string(r[28])+" NG");
      if (checking()) {
        screenshot("sorted");
        if (r[28]!=5 || r[29] || r[5]!=6) throw std::runtime_error("Unexpected demonstration totals");
        return false;
      }
    }
    return true;
  }
private:
  bool checking() const {return !check_.empty();}
  void screenshot(const std::string &name) {
    if (checking()) ctx_.sim.exportImage((check_/(name+".png")).string(),100);
  }
  void banner(const std::string &message) {
    if (message==last_) return;
    last_=message;
    ctx_.sim.setLabel(1,product_+"    /    "+message,.023,.865,.052,0x9aefdd);
  }
  Bytes sample() const {
    auto *image=camera_->getImage();
    if (!image) throw std::runtime_error("No camera frame");
    int w=camera_->getWidth(),h=camera_->getHeight();
    Bytes pixels;
    pixels.reserve(size_t(w)*h);
    for (int y=0;y<h;y+=2) for (int x=0;x<w;x+=2) {
      auto *v=image+4*(y*w+x);
      pixels.insert(pixels.end(),v,v+3);
    }
    return pixels;
  }
  WebotsContext &ctx_;
  MainController &plc_;
  std::string product_;
  webots::Camera *camera_;
  fs::path check_;
  uint32_t batch_=0;
  bool held_=false,finished_=false;
  std::vector<Bytes> reference_,frames_;
  std::string last_;
};
}

int main(int argc,char **argv) {
  webots::Supervisor sim;
  try {
    WebotsContext ctx(sim);
    const auto product=configure(ctx,argc,argv);
    for (;;) {
      LineCamera camera(ctx,product);
      MainController plc(ctx);
      prepareSamples(sim,product);
      Demo demo(ctx,plc,product);
      double previous=sim.getTime();
      for (;;) {
        if (sim.step(ctx.dt)==-1) return 0;
        if (sim.getTime()<previous) break;
        previous=sim.getTime();
        plc.scan();
#ifdef LINE_ACCEPTANCE
        if (auto *test=std::getenv("VISION_SLOT_TEST");test && fs::exists(fs::path(test)/"done")) {
          sim.simulationQuit(0);
          return 0;
        }
#endif
        if (!demo.tick()) {
          sim.step(ctx.dt);
          sim.simulationQuit(0);
          return 0;
        }
      }
    }
  } catch (const std::exception &e) {
    std::cerr<<"ElectronicsLine: "<<e.what()<<std::endl;
    if (std::getenv("ELECTRONICS_LINE_CHECK")) sim.simulationQuit(1);
    return 1;
  }
}
