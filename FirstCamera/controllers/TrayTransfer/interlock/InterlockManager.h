#pragma once
#include "devices/DeviceSnapshot.h"
#include "process/Action.h"

enum class Rejection : uint16_t {
  None, NeedManual, NotHome, BeltMoving, ClampsNotReleased, ArmNotClear,
  TrayNotOnBelt, TrayNotSeated, JawNotOpen, NotClamped, BadRoute, BadGrip,
  GripLost, ImageMissing
};
struct InterlockResult {
  Rejection reason = Rejection::None;
  const char *message = "";
  bool allowed() const { return reason == Rejection::None; }
};

// 所有规则只依赖输入值，能脱离仿真器测试。
class InterlockManager {
public:
  InterlockResult canStart(const Action &action, const DeviceSnapshot &state) const;
  InterlockResult canContinue(const Action &action, const DeviceSnapshot &state) const;
};
