#include "interlock/InterlockManager.h"
#include "core/ModeManager.h"
#include "process/sequences/TrayInspection.h"
#include <cassert>
#include <iostream>

int main() {
  using P=Position;
  using namespace std::chrono_literals;
  InterlockManager rules;
  ModeManager modes;
  DeviceSnapshot s{P::PickAbove,Jaw::Open,TrayPlace::Belt,false,0,15,1};
  const Action feed=FeedConveyor{};
  assert(s.home() && rules.canStart(feed,s).allowed());
  DeviceSnapshot empty=s;
  empty.carrier=0;
  empty.tray=TrayPlace::Transit;
  assert(empty.home() && !rules.canStart(feed,empty).allowed());
  assert(!rules.canStart(Delay{500ms},empty).allowed());
  assert(!rules.canStart(CloseGripper{},empty).allowed());
  assert(!modes.canSwitch(true,false) && !modes.canSwitch(false,true));
  s.beltRunning=true;
  s.tray=TrayPlace::Transit;
  assert(!rules.canStart(feed,s).allowed());
  assert(rules.canContinue(feed,s).allowed()); // 正常离开原位，不能自己停掉
  s.arm=P::Pick;
  assert(!rules.canContinue(feed,s).allowed());
  assert(!rules.canStart(MoveRobot{P::PickAbove,650ms},s).allowed());
  s.beltRunning=false;
  assert(!rules.canStart(MoveRobot{P::Nest,650ms},s).allowed());
  s.arm=P::NestAbove;
  s.jaw=Jaw::Closed;
  s.tray=TrayPlace::Held;
  assert(!rules.canStart(OpenGripper{},s).allowed());
  assert(!rules.canStart(MoveRobot{P::Retreat,1200ms},s).allowed());
  s.arm=P::Retreat;
  s.tray=TrayPlace::Nest;
  s.jaw=Jaw::Open;
  const Action capture=Capture{"test.png"};
  for (int mask=0;mask<16;++mask) {
    s.extended=uint16_t(mask);
    s.retracted=uint16_t(15-mask);
    assert(rules.canStart(capture,s).allowed()==(mask==15));
    assert(rules.canContinue(capture,s).allowed()==(mask==15));
    assert(rules.canStart(MoveRobot{P::NestAbove,1200ms},s).allowed()==(mask==0));
  }
  s.arm=P::NestAbove;
  assert(!rules.canContinue(capture,s).allowed());
  assert(!rules.canContinue(ClampFixture{},s).allowed());
  const auto steps=sequence::inspection("test.png");
  assert(steps.size()==12 && std::holds_alternative<Capture>(steps[10].action));
  assert(std::holds_alternative<WaitDecision>(steps.back().action));
  const auto ok=sequence::disposition(Decision::Ok),ng=sequence::disposition(Decision::Ng);
  assert(std::get<MoveRobot>(ok[6].action).target==P::Pick);
  assert(std::get<MoveRobot>(ng[7].action).target==P::Ng);
  assert(std::holds_alternative<FeedConveyor>(ng.back().action));
  s={P::PickAbove,Jaw::Closed,TrayPlace::Held,false,0,15,1};
  assert(!rules.canStart(MoveRobot{P::Ng,650ms},s).allowed());
  assert(rules.canStart(MoveRobot{P::NgAbove,650ms},s).allowed());
  s.ngCount=station::trayCount;
  assert(!rules.canStart(MoveRobot{P::NgAbove,650ms},s).allowed());
  s={P::Ng,Jaw::Open,TrayPlace::Ng,false,0,15,1};
  assert(!rules.canStart(feed,s).allowed());
  s.arm=P::PickAbove;
  assert(rules.canStart(feed,s).allowed());
  std::cout<<"PASS interlocks, 16 cylinder masks, mode exclusion, sequence"<<std::endl;
}
