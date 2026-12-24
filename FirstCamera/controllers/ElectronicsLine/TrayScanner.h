#pragma once
#include "devices/camera/Camera.h"
#include "simulation/TrayModel.h"
#include "Camera.h"

// 电子件线的一个 Capture 动作覆盖一整盘。status 完成时刻是整盘交接点。
// 只有此设备有权移动 XY 载台。外层流程引擎每步检查夹紧、避让、输送带等互锁。
class TrayScanner final : public IDevice {
public:
  enum class Phase : uint16_t { Home, Indexing, Exposure, Returning, ConfirmHome, Ready, Armed, Sampled };
  TrayScanner(WebotsContext &ctx,TrayModel &tray,Camera &camera);
  const char *name() const override { return "XY scanner"; }
  void capture(const Capture &request,bool production);
  uint8_t handshake(uint16_t op,uint16_t slot,uint64_t sampleNs);
  bool waitingForHost() const {return running() && phase_>=Phase::Ready;}
  void update(Milliseconds dt) override;
  bool saved() const { return published_; }
  uint16_t frames() const { return frames_; }
  uint16_t slot() const { return waitingForHost() || phase_==Phase::Exposure || phase_==Phase::Indexing ? index_+1 : 0; }
  Phase phase() const { return phase_; }
  bool home() const;
private:
  void travel(Point to,Phase phase);
  bool atTarget() const;
  void publish();
  void nextSlot();
  void sampleAfterTrigger();
  bool external_=false;
  Milliseconds settle_{0};
  vs::Clock::time_point armedAt_{};
  uint64_t requestId_=0,sampleNs_=0;
  int refreshSteps_=0;
#ifdef LINE_ACCEPTANCE
  std::optional<vs::Sample> late_;
#endif
  WebotsContext &ctx_;
  TrayModel &tray_;
  Camera &camera_;
  webots::Field *xAxis_,*deck_;
  Motion motion_;
  Point offset_{},from_{},to_{};
  Phase phase_=Phase::Home;
  uint16_t index_=0,frames_=0;
  std::filesystem::path staging_,directory_;
  bool published_=false;
};
