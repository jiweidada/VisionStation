#include "InterlockManager.h"
using R = Rejection;
using P = Position;

namespace {
bool supported(P p, TrayPlace place) {
  return (p==P::Pick && place==TrayPlace::Belt) || (p==P::Nest && place==TrayPlace::Nest);
}
}

// 这里的条件在动作中也必须成立。不能把“启动瞬间的原位”当作持续条件。
InterlockResult InterlockManager::canContinue(const Action &a, const DeviceSnapshot &s) const {
  if (std::holds_alternative<FeedConveyor>(a)) {
    if (!station::raised(s.arm)) return {R::ArmNotClear,"Arm in feed zone"};
    if (s.jaw != Jaw::Open) return {R::JawNotOpen,"Gripper not open"};
    if (!s.released()) return {R::ClampsNotReleased,"Clamps not retracted"};
    return {};
  }
  if (s.beltRunning) return {R::BeltMoving,"Conveyor moving"};
  if (std::holds_alternative<ClampFixture>(a) || std::holds_alternative<ReleaseFixture>(a) ||
      std::holds_alternative<SetCylinder>(a) || std::holds_alternative<Capture>(a) || std::holds_alternative<WaitDecision>(a)) {
    if (s.tray!=TrayPlace::Nest) return {R::TrayNotSeated,"Tray not on nest"};
    if (s.arm!=P::Retreat) return {R::ArmNotClear,"Arm not at camera clearance"};
    if (s.jaw!=Jaw::Open) return {R::JawNotOpen,"Gripper not open"};
    if ((std::holds_alternative<Capture>(a) || std::holds_alternative<WaitDecision>(a)) && !s.clamped())
      return {R::NotClamped,"Not all clamps extended"};
    return {};
  }
  if (!s.released()) return {R::ClampsNotReleased,"Clamps not retracted"};
  if (std::holds_alternative<MoveRobot>(a)) {
    if ((s.tray==TrayPlace::Held) != (s.jaw==Jaw::Closed) || s.jaw==Jaw::Moving)
      return {R::GripLost,"Grip does not match tray"};
  } else if (std::holds_alternative<CloseGripper>(a)) {
    if (!supported(s.arm,s.tray)) return {R::BadGrip,"No tray at gripping position"};
  } else if (std::holds_alternative<OpenGripper>(a)) {
    if (s.tray!=TrayPlace::Held || (s.arm!=P::Pick && s.arm!=P::Nest && s.arm!=P::Ng))
      return {R::BadGrip,"Cannot release here"};
  }
  return {};
}

InterlockResult InterlockManager::canStart(const Action &a, const DeviceSnapshot &s) const {
  if (s.beltRunning) return {R::BeltMoving,"Conveyor moving"};
  const auto common = canContinue(a,s);
  if (!common.allowed()) return common;
  if (std::holds_alternative<FeedConveyor>(a) && s.tray!=TrayPlace::Belt &&
      !(s.tray==TrayPlace::Ng && s.arm==P::PickAbove))
    return {R::TrayNotOnBelt,"Tray not returned"};
  if (const auto *move=std::get_if<MoveRobot>(&a)) {
    const auto p = move->target;
    // 只允许原地升降或在安全高度横移。持盘不能进入拍照避让位。
    const auto column=[](P pose) {
      if (pose==P::Pick) return P::PickAbove;
      if (pose==P::Nest) return P::NestAbove;
      if (pose==P::Ng) return P::NgAbove;
      return pose;
    };
    if ((p==P::Ng || p==P::NgAbove) &&
        (s.ngCount>=station::trayCount || (s.tray!=TrayPlace::Held &&
         !(s.tray==TrayPlace::Ng && s.arm==P::Ng && p==P::NgAbove))))
      return {R::BadRoute,"No free NG location or missing tray"};
    if (p==P::Moving || s.arm==P::Moving ||
        (column(s.arm)!=column(p) && !(station::raised(s.arm) && station::raised(p))) ||
        (p==P::Retreat && s.tray==TrayPlace::Held))
      return {R::BadRoute,"Raise arm before traversing"};
  }
  if (std::holds_alternative<CloseGripper>(a) && s.jaw!=Jaw::Open)
    return {R::JawNotOpen,"Gripper not open"};
  if (std::holds_alternative<OpenGripper>(a) && s.jaw!=Jaw::Closed)
    return {R::GripLost,"Gripper not closed"};
  if (std::holds_alternative<Delay>(a) && (!s.home() || !s.carrier)) return {R::NotHome,"Station not home"};
  return {};
}
