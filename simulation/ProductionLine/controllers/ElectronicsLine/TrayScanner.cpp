#include "TrayScanner.h"
#include <cmath>
#include <iostream>
#include <fstream>
#include <cstdlib>

namespace fs=std::filesystem;
namespace {
std::string filename(unsigned n) {
  return std::string("slot_")+(n<10?"0":"")+std::to_string(n)+".png";
}
bool near(double a,double b) { return std::abs(a-b)<1.e-6; }
}

TrayScanner::TrayScanner(WebotsContext &ctx,TrayModel &tray,Camera &camera)
  : ctx_(ctx),tray_(tray),camera_(camera),xAxis_(ctx.field("XY_X")),deck_(ctx.field("XY_DECK")) {
  if (ctx.scanOffsets.empty() || !home()) throw std::runtime_error("Check XY station setup / reset simulation");
}

bool TrayScanner::home() const {
  return phase_==Phase::Home && near(offset_.x,0) && near(offset_.y,0) && atTarget();
}

bool TrayScanner::atTarget() const {
  auto *axis=xAxis_->getSFVec3f();
  auto *platform=deck_->getSFVec3f();
  return near(axis[0],station::nest+to_.x) && near(axis[1],0) && near(axis[2],0) &&
         near(platform[0],to_.x) && near(platform[1],to_.y) && near(platform[2],0);
}

void TrayScanner::travel(Point to,Phase phase) {
  from_=offset_;
  to_=to;
  phase_=phase;
  // 平滑加减速。换行时的长行程给足移动时间，曝光前另有独立的停稳窗口。
  const double distance=std::hypot(to.x-offset_.x,to.y-offset_.y);
  motion_.start(Milliseconds{260+static_cast<int>(distance*8000)});
}

void TrayScanner::capture(const Capture &request,bool production) {
  begin();
  published_=false;
  index_=frames_=0;
  if (!home() || tray_.place()!=TrayPlace::Nest)
    return fail(AlarmCode::Interlock,"XY stage not ready");
  external_=production && ctx_.sdkBatch;
  if (external_) {
    if (!ctx_.lineSensor || !ctx_.lineSensor->ready || ctx_.lineSensor->quit)
      return fail(AlarmCode::CameraTimeout,"Line camera offline");
    travel(ctx_.scanOffsets.front(),Phase::Indexing);
    return; // v4: the host owns all image files
  }
  directory_=request.file.parent_path()/request.file.stem();
  staging_=directory_;
  staging_+=".collecting";
  std::error_code ec;
  fs::create_directories(directory_.parent_path(),ec);
  if (ec || fs::exists(directory_,ec) || ec || !fs::create_directory(staging_,ec))
    return fail(AlarmCode::Storage,"Cannot prepare a new capture directory");
  travel(ctx_.scanOffsets.front(),Phase::Indexing);
}

void TrayScanner::update(Milliseconds dt) {
  if (!running()) return;
  if (phase_==Phase::Indexing || phase_==Phase::Returning) {
    const double u=motion_.advance(dt);
    offset_=motion_.done() ? to_ : Point{from_.x+u*(to_.x-from_.x),from_.y+u*(to_.y-from_.y),0};
    // X 滑块只走 X。上层滑板、四个夹缸和载盘同步运动，镜头始终不动。
    WebotsContext::move(xAxis_,station::nest+offset_.x,0,0);
    WebotsContext::move(deck_,offset_.x,offset_.y,0);
    tray_.followDeck(offset_);
    if (!motion_.done()) return;
    if (phase_==Phase::Returning) {
      phase_=Phase::ConfirmHome;
      return;
    }
    phase_=Phase::Exposure;
    if (external_) { settle_=Milliseconds{0}; return; }
    Capture shot{staging_/filename(index_+1)};
    // 高清帧最多每 128 ms 更新一次，确保保存的是停稳之后的新帧。
    shot.settle=Milliseconds{192};
    shot.dwell=Milliseconds{288};
    camera_.capture(shot);
    return;
  }
  if (!atTarget() || tray_.place()!=TrayPlace::Nest)
    return fail(AlarmCode::Interlock,"XY stage or tray position mismatch");
  if (phase_==Phase::ConfirmHome) {
    publish();
    return;
  }
  if (external_) {
    if (phase_==Phase::Exposure && (settle_+=dt)>=Milliseconds{192}) phase_=Phase::Ready;
    if (phase_==Phase::Armed) sampleAfterTrigger();
    return;
  }
  if (camera_.actionStatus()==ActionStatus::Failed)
    return fail(camera_.fault().code,camera_.fault().message);
  if (camera_.saved()) frames_=index_+1;
  if (camera_.actionStatus()!=ActionStatus::Completed) return;
  nextSlot();
}

void TrayScanner::nextSlot() {
  ++index_;
  if (index_==ctx_.scanOffsets.size()) travel({},Phase::Returning);
  else travel(ctx_.scanOffsets[index_],Phase::Indexing);
}

uint8_t TrayScanner::handshake(uint16_t op,uint16_t slotNumber,uint64_t stamp) {
  if (!external_ || !waitingForHost() || !atTarget() || slotNumber!=index_+1 || frames_!=index_) return 3;
  if (op==7) {
    // Arm only while stationary. A recovery arm invalidates a previous unacknowledged exposure.
    ctx_.lineSensor->cancel();
    requestId_=sampleNs_=0;
    armedAt_=vs::Clock::now();
    phase_=Phase::Armed;
    return 0;
  }
  if (op!=6 || phase_!=Phase::Sampled || !stamp || stamp!=sampleNs_) return 3;
#ifdef LINE_ACCEPTANCE
  if (const auto *test=std::getenv("VISION_SLOT_TEST"))
    std::ofstream(fs::path(test)/"handshake.log",std::ios::app)<<"SLOT_ACK "<<slotNumber<<" "<<stamp<<std::endl;
#endif
  std::cout<<"SLOT_ACK "<<slotNumber<<" "<<stamp<<std::endl;
  ++frames_;
  nextSlot();
  return 0;
}

void TrayScanner::sampleAfterTrigger() {
  auto &sensor=*ctx_.lineSensor;
  auto req=sensor.current();
  if (!req || req->issued<armedAt_) return;
  if (req->id!=requestId_) {
    requestId_=req->id;
    // Sensor is refreshed every four steps. Always wait a complete period after trigger.
    refreshSteps_=5;
    return;
  }
  if (--refreshSteps_>0) return;
  auto *sensorCamera=ctx_.sim.getCamera("camera");
  const auto *pixels=sensorCamera->getImage();
  if (!pixels) return;
  const size_t n=size_t(sensorCamera->getWidth())*sensorCamera->getHeight()*4;
  auto stamp=uint64_t(std::llround(ctx_.sim.getTime()*1.e9));
  vs::Sample sample{req->id,stamp,vs::Clock::now(),{pixels,pixels+n}};
#ifdef LINE_ACCEPTANCE
  if (const auto *test=std::getenv("VISION_SLOT_TEST")) {
    const fs::path out(test);
    std::ofstream(out/("source-"+std::to_string(stamp)+".bgra"),std::ios::binary)
        .write(reinterpret_cast<const char*>(pixels),n);
    if (index_==4 && fs::exists(out/"delay-five") && !fs::exists(out/"delayed")) {
      late_=std::move(sample);
      sampleNs_=stamp;
      phase_=Phase::Sampled;
      std::ofstream(out/"delayed")<<stamp;
      return;
    }
    if (late_) {
      // Present the old request AFTER the operator has re-armed this slot.
      sensor.publish(std::move(*late_));
      late_.reset();
      if (!sensor.current()) return fail(AlarmCode::Interlock,"Late exposure was accepted");
      std::ofstream(out/"late-rejected")<<stamp;
    }
    std::ofstream(out/"handshake.log",std::ios::app)<<"SLOT_SAMPLE "<<index_+1<<" "<<stamp<<std::endl;
  }
#endif
  sampleNs_=stamp;
  phase_=Phase::Sampled;
  sensor.publish(std::move(sample));
  std::cout<<"SLOT_SAMPLE "<<index_+1<<" "<<stamp<<std::endl;
}

void TrayScanner::publish() {
  // 同盘所有文件写完、滑台读回原点，再一次性发布目录。禁止半盘参与判定。
  std::error_code ec;
  if (frames_!=ctx_.scanOffsets.size() || !near(offset_.x,0) || !near(offset_.y,0))
    return fail(AlarmCode::Interlock,"Incomplete tray or stage not homed");
  if (external_) {
    phase_=Phase::Home;
    published_=true;
    complete();
    return;
  }
  for (unsigned n=1;n<=frames_;++n) {
    const auto f=staging_/filename(n);
    if (!fs::is_regular_file(f,ec) || ec || fs::file_size(f,ec)==0 || ec)
      return fail(AlarmCode::Storage,"Missing slot image before handoff");
  }
  fs::rename(staging_,directory_,ec);
  if (ec) return fail(AlarmCode::Storage,"Cannot publish tray images");
  phase_=Phase::Home;
  published_=true;
  complete();
  std::cout<<"Published "<<directory_<<" ("<<frames_<<" images, XY home)"<<std::endl;
}
