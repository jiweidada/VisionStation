#include "ManualController.h"
#include "sequences/TrayInspection.h"
#include <iostream>

uint8_t ManualController::command(ManualRequest req,ModeManager &modes,ProcessEngine &engine,
                                 const DeviceSnapshot &s,bool occupied,bool faulted) {
  const bool mode=req.op==10 || req.op==11;
  if (!req.id || (mode ? req.action!=0 : (req.op!=20 || !req.action || req.action>19))) return 3;
  // 应答丢失时只允许原样重发，防止重复输送或二次拍照。
  if (req.id==last_.id) return req.op==last_.op && req.action==last_.action ? 0 : 3;
  if (!modes.canSwitch(occupied,faulted)) return 6;
  if (req.id!=(last_.id==UINT32_MAX ? 1u : last_.id+1)) return 3;

  InterlockResult result;
  if (mode) result=modes.select(req.op==10 ? Mode::Automatic : Mode::Manual,s);
  else if (modes.automatic()) result={Rejection::NeedManual,"Select manual mode"};
  else {
    const auto time=std::chrono::system_clock::now().time_since_epoch();
    const auto file=folder_/("shot_"+std::to_string(std::chrono::duration_cast<Milliseconds>(time).count())+
                             "_"+std::to_string(req.id)+".png");
    result=engine.start({sequence::manual(req.action,file)},false);
  }
  last_=req;
  reason_=result.reason;
  if (!result.allowed()) {
    state_=ManualState::Rejected;
    std::cout<<"Manual request "<<req.id<<" rejected: "<<result.message<<std::endl;
  } else state_=mode ? ManualState::Completed : ManualState::Running;
  return 0;
}

void ManualController::advance(const ProcessEngine &engine) {
  if (running() && engine.state()==StepStatus::Completed) state_=ManualState::Completed;
}
