#include "BatchManager.h"
#include "sequences/TrayInspection.h"
#include <iomanip>
#include <sstream>
#include <stdexcept>

uint8_t BatchManager::command(uint16_t op,uint32_t id,uint16_t count,bool hostCaptures) {
  if (!id || count<1 || count>999 || (op!=1 && op!=2)) return 3;
  if (id==id_) {
    if (target_!=count) return 3;
    if (op==2 && active()) {
      state_=BatchState::Stopping;
      paused_=false;
    }
    return 0; // 批次重发不能启动第二次
  }
  if (op!=1) return 3;
  if (active() || state_==BatchState::Fault) return 6;
  const auto next=root_/("batch_"+std::to_string(id));
  std::error_code ec;
  if (!hostCaptures) {
    std::filesystem::create_directories(root_,ec);
    if (ec || !std::filesystem::create_directory(next,ec)) return ec ? 4 : 3;
  }
  folder_=next;
  id_=id;
  target_=count;
  saved_=0;
  decision_=Decision::None;
  paused_=cycleStarted_=counted_=false;
  state_=BatchState::Running;
  return 0;
}

// 第四个字是本批内的盘序号，与槽号和 A–F 实物编号分开。重复应答不再触发动作。
uint8_t BatchManager::decide(uint32_t id,uint16_t number,Decision result,const ProcessEngine &engine) {
  if (!id || id!=id_ || !number || number!=saved_ ||
      (result!=Decision::Ok && result!=Decision::Ng && result!=Decision::Error)) return 3;
  if (decision_!=Decision::None) return result==decision_ ? 0 : 3;
  if (awaiting(engine)!=number) return 3;
  decision_=result;
  return 0;
}

std::filesystem::path BatchManager::nextImage() const {
  std::ostringstream name;
  name<<"tray_"<<std::setw(3)<<std::setfill('0')<<saved_+1<<".png";
  return folder_/name.str();
}

// 每次扫描在引擎推进后结算。电子件必须发布完整目录才增加一盘，机械动作另行确认。
void BatchManager::advance(ProcessEngine &engine) {
  if (!active()) return;
  if (cycleStarted_) {
    if (!counted_ && engine.captured()) {
      ++saved_;
      counted_=true;
    }
    if (engine.state()!=StepStatus::Completed) return;
    if (!counted_) throw std::logic_error("Cycle completed without image");
    if (state_==BatchState::Stopping) state_=BatchState::Stopped;
    else if (saved_==target_) state_=BatchState::Complete;
    if (!active()) return;
  }
  const auto result=engine.start(sequence::inspection(nextImage()),true);
  if (!result.allowed()) throw std::runtime_error(result.message);
  decision_=Decision::None;
  cycleStarted_=true;
  counted_=false;
}
