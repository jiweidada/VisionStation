#include "Fixture.h"

Fixture::Fixture(WebotsContext &ctx)
  : cylinders_{{{ctx,"CYL_FRONT_LEFT"},{ctx,"CYL_FRONT_RIGHT"},
                {ctx,"CYL_REAR_LEFT"},{ctx,"CYL_REAR_RIGHT"}}},
    light_(ctx.field("NEST_LAMP","emissiveColor")) {}

uint16_t Fixture::maskAt(double target) const {
  uint16_t mask=0;
  for (unsigned i=0;i<cylinders_.size();++i)
    if (cylinders_[i].at(target)) mask |= 1u<<i;
  return mask;
}
void Fixture::sample() {
  for (auto &c:cylinders_) {
    c.sample();
    if (c.actionStatus()==ActionStatus::Failed) {
      fail(c.fault().code,c.fault().message);
      return;
    }
  }
  const int state=maskAt(station::stroke)==15 ? 2 : maskAt(0)==15 ? 1 : 0;
  if (state==previous_) return;
  const double idle[]={.025,.14,.25}, motion[]={.78,.21,.015}, ready[]={.02,.62,.21};
  light_->setSFColor(state==1 ? idle : state==2 ? ready : motion);
  previous_=state;
}

void Fixture::setCylinder(unsigned index,bool extend) {
  if (index>=cylinders_.size()) {
    fail(AlarmCode::Interlock,"Cylinder index out of range");
    return;
  }
  start(1u<<index,extend);
}

void Fixture::start(unsigned mask,bool extend) {
  begin();
  selected_=mask;
  extending_=extend;
  for (unsigned i=0;i<cylinders_.size();++i)
    if (selected_ & (1u<<i)) cylinders_[i].drive(extend);
}

void Fixture::update(Milliseconds dt) {
  if (!running()) return;
  bool allDone=true;
  for (unsigned i=0;i<cylinders_.size();++i) {
    if (!(selected_ & (1u<<i))) continue;
    auto &c=cylinders_[i];
    c.update(dt);
    if (c.actionStatus()==ActionStatus::Failed) {
      fail(c.fault().code,c.fault().message);
      return;
    }
    if (c.actionStatus()!=ActionStatus::Completed) allDone=false;
  }
  if (allDone) complete();
}
void Fixture::hold() {
  for (auto &c:cylinders_) c.hold();
}
