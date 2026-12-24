#include "RobotArm.h"
using namespace station;

RobotArm::RobotArm(WebotsContext &ctx, TrayModel &tray)
    : tray_(tray), base_(ctx.field("BASE_YAW","rotation")), shoulder_(ctx.field("SHOULDER","rotation")),
      elbow_(ctx.field("ELBOW","rotation")), wrist_(ctx.field("WRIST_PITCH","rotation")),
      tool_(ctx.field("TOOL_YAW","rotation")) {
  place(tray_.destination(current_));
}

void RobotArm::moveTo(Position target, Milliseconds duration) {
  begin();
  if (target==Position::Moving) {
    fail(AlarmCode::Interlock,"No arm target");
    return;
  }
  target_ = target;
  motion_.start(duration);
}

void RobotArm::update(Milliseconds dt) {
  if (!running()) return;
  const double u = motion_.advance(dt);
  const Point from = tray_.destination(current_), to = tray_.destination(target_);
  place(motion_.done() ? to : Point{from.x+u*(to.x-from.x),from.y+u*(to.y-from.y),from.z+u*(to.z-from.z)});
  if (running() && motion_.done()) {
    current_=target_;
    complete();
  }
}

// 由末端三维位置算基座偏航，再在径向平面逆解两个连杆。腕部抵消俯仰和基座旋转，夹爪保持对准载盘。
void RobotArm::place(Point p) {
  const double r = std::hypot(p.x-baseX,p.y-baseY), h = p.z+toolHeight-baseZ;
  const double c = (r*r+h*h-upper*upper-forearm*forearm)/(2*upper*forearm);
  if (std::abs(c)>1 || !std::isfinite(c)) {
    fail(AlarmCode::Interlock,"Target outside arm reach");
    return;
  }
  // 跨过基座负 X 方向时保持偏航连续，避免绕回一整圈。
  double pan=std::atan2(p.y-baseY,p.x-baseX);
  if (pan>0) pan-=2*std::acos(-1.0);
  const double bend=-std::acos(c);
  const double lift=std::atan2(h,r)-std::atan2(forearm*std::sin(bend),upper+forearm*c);
  WebotsContext::turn(base_,true,pan);
  WebotsContext::turn(shoulder_,false,-lift);
  WebotsContext::turn(elbow_,false,-bend);
  WebotsContext::turn(wrist_,false,lift+bend);
  WebotsContext::turn(tool_,true,-pan);
  tray_.follow(p);
}
