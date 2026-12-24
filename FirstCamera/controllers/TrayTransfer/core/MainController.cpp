#include "MainController.h"
#include <bitset>
#include <cstdlib>
#include <iostream>

namespace {
uint16_t port() {
  const auto *value=std::getenv("VISION_PLC_PORT");
  const int n=value ? std::stoi(value) : 1502;
  if (n<1 || n>65535) throw std::runtime_error("Invalid PLC port");
  return uint16_t(n);
}
std::filesystem::path root(WebotsContext &ctx) {
  if (auto *dir=std::getenv("VISION_CAPTURE_ROOT")) return std::filesystem::path(dir);
  return std::filesystem::path(ctx.sim.getProjectPath())/"captures";
}
}

MainController::MainController(WebotsContext &ctx)
  : ctx_(ctx),devices_(ctx),engine_(devices_,rules_),batch_(root(ctx)),manual_(batch_.root()),
    registers_{[this]{
      auto values=RegisterMap::snapshot(batch_,engine_,manual_,mode_,devices_.snapshot(),alarm_);
#ifdef ELECTRONICS_LINE
      const auto &scan=devices_.acquisition();
      values[11]=ctx_.lineSensor && (!batch_.active() || ctx_.sdkBatch) ? 4 : 3;
      values[30]=ctx_.product;
      values[31]=uint16_t(ctx_.scanOffsets.size());
      const bool started=scan.running() || engine_.captured();
      values[32]=started ? scan.frames() : 0;
      values[33]=uint16_t(scan.phase());
      values[34]=scan.slot();
#endif
      return values;
    },[this](Command req){return command(req);}},
    server_(port()),keys_(ctx.sim.getKeyboard()) {
  keys_->enable(ctx.dt);
  std::cout<<"TrayTransfer | Modbus TCP 127.0.0.1:"<<port()<<" | "<<batch_.root()
           <<" | P: pause/resume | A/B/C: preview"<<std::endl;
}

uint8_t MainController::command(Command req) {
  if (req.address==0) {
    if (!mode_.automatic() || alarm_.active()) return 6;
#ifdef ELECTRONICS_LINE
    if (req.op==6 || req.op==7) {
      const auto s=devices_.snapshot();
      if (!ctx_.sdkBatch || !batch_.active() || batch_.paused() || engine_.index()!=10 ||
          !s.clamped() || s.tray!=TrayPlace::Nest || s.beltRunning) return 6;
      if (req.id!=batch_.id() || (req.parameter>>8)!=batch_.saved()+1) return 3;
      return devices_.acquisition().handshake(req.op,req.parameter&255,req.sampleNs);
    }
    const bool external=req.op==8;
    if (external) {
      if (!ctx_.lineSensor) return 3;
      req.op=1;
    }
    if (req.op==1 && batch_.id()==req.id && external!=ctx_.sdkBatch) return 3;
#endif
    if (req.op>=3 && req.op<=5)
      return batch_.decide(req.id,req.parameter,Decision(req.op),engine_);
    // 只对新启动核对余料。重复请求和本盘结束后停止仍由批次管理器处理。
    if (req.op==1 && req.id!=batch_.id()) {
      if (batch_.active()) return 6;
      if (req.parameter>devices_.remainingTrays()) return 3;
      if (!devices_.snapshot().home()) return 6;
    }
#ifdef ELECTRONICS_LINE
    const auto result=batch_.command(req.op,req.id,req.parameter,external);
    if (!result && req.op==1) ctx_.sdkBatch=external;
#else
    const auto result=batch_.command(req.op,req.id,req.parameter);
#endif
    return result;
  }
  if (req.address!=12) return 2;
  const bool occupied=batch_.active() || engine_.busy() || manual_.running();
  return manual_.command({req.op,req.id,req.parameter},mode_,engine_,devices_.snapshot(),
                         occupied,alarm_.active());
}

void MainController::keyboard() {
  std::array<bool,128> held{};
  for (int k=keys_->getKey();k!=-1;k=keys_->getKey()) {
    if (k & (webots::Keyboard::CONTROL | webots::Keyboard::ALT)) continue;
    int key=k & webots::Keyboard::KEY;
    if (key>='a' && key<='z') key-='a'-'A';
    if (key<0 || key>=int(held.size()) || held[key]) continue;
    held[key]=true;
    if (previous_[key]) continue;
    if (key=='P') batch_.togglePause();
    if (key>='A' && key<='C') devices_.camera().savePreview(ctx_.sim.getProjectPath(),char(key));
  }
  previous_=held;
}

void MainController::latch(const DeviceFault &fault) {
  if (alarm_.active()) return;
  alarm_.latch(fault);
  engine_.abort(fault);
  manual_.fail();
  batch_.fail();
  devices_.hold();
  std::cerr<<"PLC fault "<<int(fault.code)<<": "<<fault.message<<std::endl;
}

void MainController::scan() {
  // 先刷新传感器。控制器故障后仍提供寄存器读服务，不再更新执行器。
  if (!alarm_.active()) {
    devices_.sample();
    const auto fault=devices_.fault();
    if (fault.code!=AlarmCode::None) latch(fault);
  }
  server_.scan(registers_);
  if (!alarm_.active()) {
    try {
      keyboard();
      engine_.tick(Milliseconds{ctx_.dt},batch_.paused(),batch_.decision());
      if (engine_.fault().code!=AlarmCode::None) latch(engine_.fault());
      else if (mode_.automatic()) batch_.advance(engine_);
      else manual_.advance(engine_);
    } catch (const std::exception &e) {
      latch({AlarmCode::Interlock,e.what()});
    }
  }
  display();
}

void MainController::display() {
  std::string label;
  const auto s=devices_.snapshot();
  const std::string count=std::to_string(batch_.saved())+"/"+std::to_string(batch_.target());
  if (alarm_.active()) label="PLC fault  |  "+alarm_.first().message;
  else if (!mode_.automatic()) {
    label="MANUAL  |  ";
    if (manual_.running()) label+=engine_.label();
    else if (manual_.state()==ManualState::Rejected)
      label+="Blocked "+std::to_string(int(manual_.reason()));
    else label+="Ready";
  } else if (batch_.active()) {
    label=std::string(batch_.paused() ? "PAUSE   " : "")+"Tray "+char('A'+s.carrier-1)+
          "   |   "+engine_.label();
#ifdef ELECTRONICS_LINE
    if (devices_.acquisition().running()) {
      const auto &scan=devices_.acquisition();
      label+=scan.slot() ? " slot "+std::to_string(scan.slot()) : " XY home";
      label+="   |   "+std::to_string(scan.frames())+"/"+std::to_string(ctx_.scanOffsets.size())+" photos";
    }
#endif
    if (batch_.decision()==Decision::Ng)
      label+="   |   NG -> 0"+std::to_string(s.ngCount+1);
    if (batch_.decision()==Decision::Ok) label+="   |   OK -> belt";
    if (devices_.fixture().running()) {
      const auto mask=devices_.fixture().atTarget();
      label+="  "+std::to_string(std::bitset<4>(mask).count())+"/4";
    }
    label+="   |   "+count;
    if (batch_.state()==BatchState::Stopping) label+="  Stopping";
  } else {
    label=batch_.state()==BatchState::Idle ? "PLC ready  |  Waiting for start" :
          std::string(batch_.state()==BatchState::Complete ? "Batch ready  " : "Stopped  ")+count;
  }
  label+="   |   NG stored: "+std::to_string(s.ngCount);
  // CARRIER_A ... F 独立计数。请求数量超过余料时不会建立空批次。
  const auto remaining=devices_.remainingTrays();
  label+="   |   ";
  if (remaining)
    label+=std::to_string(remaining)+" of "+std::to_string(station::trayCount)+" left";
  else
    label+="Empty  -  reset simulation to reload";
  if (label==lastLabel_) return;
  ctx_.sim.setLabel(0,label,.022,.92,.055,alarm_.active() ? 0xff8855 : 0xf4faff);
  lastLabel_=label;
}
