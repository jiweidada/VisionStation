#pragma once
#include <cstdint>
#include <string>

enum class AlarmCode : uint16_t {
  None, Storage, Interlock, CylinderTimeout, CameraTimeout, ActionTimeout, VisionTimeout, VisionFailed
};

struct DeviceFault {
  AlarmCode code = AlarmCode::None;
  std::string message;
};

// 锁存第一个故障，停机过程中的次生故障不能覆盖首因。重置世界时重建。
class AlarmManager {
public:
  bool active() const { return first_.code != AlarmCode::None; }
  const DeviceFault &first() const { return first_; }
  void latch(const DeviceFault &fault) { if (!active()) first_ = fault; }
private:
  DeviceFault first_;
};
