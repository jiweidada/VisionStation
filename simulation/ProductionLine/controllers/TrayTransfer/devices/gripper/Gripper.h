#pragma once
#include "devices/IDevice.h"
#include "simulation/TrayModel.h"

class Gripper final : public IDevice {
public:
  Gripper(WebotsContext &ctx, TrayModel &tray)
    : tray_(tray), left_(ctx.field("JAW_LEFT")), right_(ctx.field("JAW_RIGHT")) {
    WebotsContext::move(left_,0,station::openJaw,0);
    WebotsContext::move(right_,0,-station::openJaw,0);
  }
  const char *name() const override { return "Gripper"; }
  Jaw position() const { return running() ? Jaw::Moving : jaw_; }
  void open() { start(Jaw::Open); }
  void close() { start(Jaw::Closed); }
  void update(Milliseconds dt) override {
    if (!running()) return;
    const double u=motion_.advance(dt);
    const double width=widthOf(jaw_)+u*(widthOf(target_)-widthOf(jaw_));
    WebotsContext::move(left_,0,width,0);
    WebotsContext::move(right_,0,-width,0);
    if (motion_.done()) {
      jaw_=target_;
      tray_.attach(jaw_==Jaw::Closed);
      complete();
    }
  }
private:
  void start(Jaw target) {
    begin();
    target_=target;
    motion_.start(station::jawTime);
  }
  static double widthOf(Jaw p) { return p==Jaw::Open ? station::openJaw : station::closedJaw; }
  TrayModel &tray_;
  webots::Field *left_, *right_;
  Jaw jaw_=Jaw::Open, target_=Jaw::Open;
  Motion motion_;
};
