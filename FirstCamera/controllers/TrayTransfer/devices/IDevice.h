#pragma once
#include "alarm/AlarmManager.h"
#include "config/StationConfig.h"
#include <algorithm>
#include <stdexcept>

enum class ActionStatus { Idle, Running, Completed, Failed };

// 只统一设备的周期更新、结果和故障。专用动作仍由具体设备提供。
class IDevice {
public:
  virtual ~IDevice() = default;
  virtual const char *name() const = 0;
  virtual void update(Milliseconds dt) = 0;
  ActionStatus actionStatus() const { return status_; }
  const DeviceFault &fault() const { return fault_; }
  bool running() const { return status_ == ActionStatus::Running; }
protected:
  void begin() {
    if (running()) throw std::logic_error(std::string(name()) + " already running");
    status_ = ActionStatus::Running;
    fault_ = {};
  }
  void complete() { status_ = ActionStatus::Completed; }
  void fail(AlarmCode code, const std::string &message) {
    status_ = ActionStatus::Failed;
    fault_ = {code, message};
  }
private:
  ActionStatus status_ = ActionStatus::Idle;
  DeviceFault fault_;
};

// 机械臂、夹爪和输送带沿用原场景的平滑起停曲线。
class Motion {
public:
  void start(Milliseconds duration) {
    if (duration.count() <= 0) throw std::invalid_argument("Invalid motion duration");
    elapsed_ = Milliseconds{0};
    duration_ = duration;
  }
  double advance(Milliseconds dt) {
    elapsed_ = std::min(elapsed_ + dt, duration_);
    const double t = double(elapsed_.count()) / duration_.count();
    return t*t*(3 - 2*t);
  }
  bool done() const { return elapsed_ == duration_; }
private:
  Milliseconds elapsed_{0}, duration_{0};
};
