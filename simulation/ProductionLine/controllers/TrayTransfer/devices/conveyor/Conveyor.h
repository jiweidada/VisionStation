#pragma once
#include "devices/IDevice.h"
#include "simulation/TrayModel.h"

class Conveyor final : public IDevice {
public:
  Conveyor(WebotsContext &ctx, TrayModel &tray) : tray_(tray), marks_(ctx.field("BELT_MARKS")) {
    WebotsContext::move(marks_,0,0,0);
  }
  const char *name() const override { return "Conveyor"; }
  void feed(double distance) {
    begin();
    // 每次进给一个盘距，皮带标记可以循环，工件不能回送。
    if (distance!=station::pitch) {
      fail(AlarmCode::Interlock,"Unsupported feed distance");
      return;
    }
    motion_.start(station::feedTime);
  }
  void update(Milliseconds dt) override {
    if (!running()) return;
    const double u=motion_.advance(dt);
    tray_.feed(u,motion_.done());
    WebotsContext::move(marks_,0,motion_.done() ? 0 : -std::fmod(u*station::pitch,station::markPitch),0);
    if (motion_.done()) complete();
  }
private:
  TrayModel &tray_;
  webots::Field *marks_;
  Motion motion_;
};
