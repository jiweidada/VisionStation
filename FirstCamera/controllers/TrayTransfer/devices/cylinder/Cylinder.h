#pragma once
#include "devices/IDevice.h"
#include "simulation/WebotsContext.h"
#include <webots/Motor.hpp>
#include <webots/PositionSensor.hpp>
#include <cmath>

class Cylinder final : public IDevice {
public:
  Cylinder(WebotsContext &ctx,const char *id);
  const char *name() const override { return id_; }
  void sample();
  bool at(double x) const { return std::abs(value_-x)<=station::tolerance; }
  double position() const { return value_; }
  void drive(bool extend);
  void update(Milliseconds) override;
  void hold() { motor_->setPosition(value_); }
private:
  const char *id_;
  webots::Motor *motor_;
  webots::PositionSensor *sensor_;
  webots::Field *extended_, *retracted_;
  double value_=0, target_=0;
  int previous_=-1;
};
