#pragma once
#include "devices/cylinder/Cylinder.h"
#include <array>

// 四个气缸由夹具独占，DeviceManager 不会再单独调度它们。
class Fixture final : public IDevice {
public:
  explicit Fixture(WebotsContext &ctx);
  const char *name() const override { return "Fixture"; }
  void sample();
  void clamp() { start(15,true); }
  void release() { start(15,false); }
  void setCylinder(unsigned index,bool extend);
  void update(Milliseconds dt) override;
  void hold();
  uint16_t maskAt(double target) const;
  uint16_t atTarget() const { return maskAt(extending_ ? station::stroke : 0) & selected_; }
private:
  void start(unsigned mask,bool extend);
  std::array<Cylinder,4> cylinders_;
  webots::Field *light_;
  int previous_=-1;
  unsigned selected_=0;
  bool extending_=false;
};
