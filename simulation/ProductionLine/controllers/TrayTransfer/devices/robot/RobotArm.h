#pragma once
#include "devices/IDevice.h"
#include "simulation/TrayModel.h"

class RobotArm final : public IDevice {
public:
  RobotArm(WebotsContext &ctx, TrayModel &tray);
  const char *name() const override { return "RobotArm"; }
  Position position() const { return running() ? Position::Moving : current_; }
  void moveTo(Position target, Milliseconds duration);
  void update(Milliseconds dt) override;
private:
  void place(Point p);
  TrayModel &tray_;
  webots::Field *base_, *shoulder_, *elbow_, *wrist_, *tool_;
  Position current_ = Position::PickAbove, target_ = Position::PickAbove;
  Motion motion_;
};
