#pragma once
#include "ProcessStep.h"
#include "devices/IDevice.h"
#include "interlock/InterlockManager.h"

class DeviceManager;

// 同一时刻只能执行一张动作表。每个扫描周期最多推进一步。
class ProcessEngine {
public:
  ProcessEngine(DeviceManager &devices,const InterlockManager &rules)
    : devices_(devices),rules_(rules) {}
  InterlockResult start(ProcessSequence steps, bool production);
  void tick(Milliseconds dt,bool paused,Decision decision);
  bool waiting() const { return busy() && std::holds_alternative<WaitDecision>(steps_[index_].action); }
  bool busy() const { return state()==StepStatus::Pending || state()==StepStatus::Running; }
  StepStatus state() const { return runtime_.status; }
  uint16_t index() const { return uint16_t(index_); }
  const char *label() const { return steps_.empty() ? "Idle" : steps_[index_].name; }
  const DeviceFault &fault() const { return fault_; }
  bool captured() const { return captured_; }
  void abort(const DeviceFault &fault);
private:
  IDevice *issue(const Action &action);
  DeviceManager &devices_;
  const InterlockManager &rules_;
  ProcessSequence steps_;
  size_t index_=0;
  StepRuntime runtime_;
  IDevice *active_=nullptr;
  DeviceFault fault_;
  bool production_=false, captured_=false;
};
