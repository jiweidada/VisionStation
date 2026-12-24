#include "Cylinder.h"

Cylinder::Cylinder(WebotsContext &ctx,const char *id)
  : id_(id), motor_(ctx.sim.getMotor(id)), sensor_(ctx.sim.getPositionSensor(std::string(id)+"_POS")),
    extended_(ctx.field(std::string(id)+"_EXT","emissiveColor")),
    retracted_(ctx.field(std::string(id)+"_RET","emissiveColor")) {
  if (!motor_ || !sensor_) throw std::runtime_error(std::string("Cylinder missing: ")+id);
  sensor_->enable(ctx.dt);
  motor_->setVelocity(station::cylinderSpeed);
  motor_->setPosition(0);
}

// 每个仿真步只读一次。无效读数时保留最近一次有效位置供停机保持。
void Cylinder::sample() {
  const double v=sensor_->getValue();
  if (!std::isfinite(v) || v < -station::tolerance || v > station::stroke+station::tolerance) {
    fail(AlarmCode::Interlock,std::string("Invalid position: ")+id_);
    return;
  }
  value_=v;
  const int state=at(station::stroke) ? 2 : at(0) ? 1 : 0;
  if (state==previous_) return;
  const double off[]={0,0,0}, closed[]={.02,.38,.08}, open[]={.03,.14,.46};
  extended_->setSFColor(state==2 ? closed : off);
  retracted_->setSFColor(state==1 ? open : off);
  previous_=state;
}

void Cylinder::drive(bool extend) {
  begin();
  target_=extend ? station::stroke : 0;
}
void Cylinder::update(Milliseconds) {
  if (!running()) return;
  motor_->setPosition(target_); // 暂停恢复后重新写入原目标
  if (at(target_)) complete();
}
