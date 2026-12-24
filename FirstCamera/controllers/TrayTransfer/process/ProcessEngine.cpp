#include "ProcessEngine.h"
#include "sequences/TrayInspection.h"
#include "devices/DeviceManager.h"
#include <type_traits>

InterlockResult ProcessEngine::start(ProcessSequence steps, bool production) {
  if (busy() || steps.empty()) throw std::logic_error("Invalid process start");
  // 手动请求在受理时检查，条件不满足直接退回，不排入待执行队列。
  const auto check=rules_.canStart(steps.front().action,devices_.snapshot());
  if (!check.allowed()) return check;
  steps_=std::move(steps);
  index_=0;
  runtime_={StepStatus::Pending};
  active_=nullptr;
  production_=production;
  captured_=false;
  fault_={};
  return {};
}

IDevice *ProcessEngine::issue(const Action &action) {
  // 只在进入步骤时调用一次，随后只读本次动作的状态。
  return std::visit([&](const auto &a) -> IDevice * {
    using T=std::decay_t<decltype(a)>;
    if constexpr (std::is_same_v<T,MoveRobot>) {
      devices_.robot().moveTo(a.target,a.duration);
      return &devices_.robot();
    } else if constexpr (std::is_same_v<T,OpenGripper> || std::is_same_v<T,CloseGripper>) {
      if constexpr (std::is_same_v<T,OpenGripper>) devices_.gripper().open();
      else devices_.gripper().close();
      return &devices_.gripper();
    } else if constexpr (std::is_same_v<T,ClampFixture> || std::is_same_v<T,ReleaseFixture> ||
                         std::is_same_v<T,SetCylinder>) {
      if constexpr (std::is_same_v<T,ClampFixture>) devices_.fixture().clamp();
      else if constexpr (std::is_same_v<T,ReleaseFixture>) devices_.fixture().release();
      else devices_.fixture().setCylinder(a.index,a.extend);
      return &devices_.fixture();
    } else if constexpr (std::is_same_v<T,Capture>) {
#ifdef ELECTRONICS_LINE
      devices_.acquisition().capture(a,production_);
#else
      devices_.acquisition().capture(a);
#endif
      return &devices_.acquisition();
    } else if constexpr (std::is_same_v<T,FeedConveyor>) {
      devices_.conveyor().feed(a.distance);
      return &devices_.conveyor();
    } else {
      static_assert(std::is_same_v<T,Delay> || std::is_same_v<T,WaitDecision>,"Action needs a device binding");
      return nullptr;
    }
  },action);
}

void ProcessEngine::abort(const DeviceFault &f) {
  if (busy()) runtime_.status=StepStatus::Failed;
  if (fault_.code==AlarmCode::None) fault_=f;
}

void ProcessEngine::tick(Milliseconds dt,bool paused,Decision decision) {
  if (!busy()) return;
  const auto &step=steps_[index_];
  const bool entering=state()==StepStatus::Pending;
  const auto snap=devices_.snapshot();
#ifdef ELECTRONICS_LINE
  if (!std::holds_alternative<Capture>(step.action) && !devices_.acquisition().home())
    return abort({AlarmCode::Interlock,"XY stage must return home before other actions"});
#endif
  const auto check=entering ? rules_.canStart(step.action,snap) : rules_.canContinue(step.action,snap);
  if (!check.allowed()) return abort({AlarmCode::Interlock,check.message});
  if (paused) {
    devices_.hold();
    return;
  }
  if (entering) {
    // 已存图是自动工艺的约束。手动试送不消耗生产批次。
    if (production_ && std::holds_alternative<FeedConveyor>(step.action)) {
      const bool placed=(decision==Decision::Ng && snap.tray==TrayPlace::Ng) ||
                        (decision==Decision::Ok && snap.tray==TrayPlace::Belt);
      if (!captured_ || !placed)
        return abort({AlarmCode::Interlock,"Tray not at inspected destination"});
    }
    active_=issue(step.action);
    runtime_.status=StepStatus::Running;
  }
#ifdef ELECTRONICS_LINE
  // The stage motion budget excludes operator/camera waits. The stage remains
  // interlocked, including when the host is offline or waiting for manual recovery.
  if (!devices_.acquisition().waitingForHost())
#endif
    runtime_.elapsed+=dt;
  devices_.update(dt);
  if (active_ && active_->actionStatus()==ActionStatus::Failed)
    return abort(active_->fault());
  if (active_==&devices_.acquisition() && devices_.acquisition().saved()) captured_=true;
  if (waiting()) {
    if (decision==Decision::None) {
      if (runtime_.elapsed>=step.timeout) {
        runtime_.status=StepStatus::Timeout;
        fault_={AlarmCode::VisionTimeout,"Vision response timeout"};
      }
      return; // 保持夹紧并继续扫描通信，禁止无结果时走默认回线分支
    }
    if (decision==Decision::Error)
      return abort({AlarmCode::VisionFailed,"No valid vision result"});
    const auto route=sequence::disposition(decision);
    steps_.insert(steps_.end(),route.begin(),route.end());
    ++index_;
    runtime_={StepStatus::Pending};
    return;
  }
  const bool done=active_ ? active_->actionStatus()==ActionStatus::Completed :
                 runtime_.elapsed>=std::get<Delay>(step.action).duration;
  if (done) {
    if (index_+1==steps_.size()) runtime_.status=StepStatus::Completed;
    else {
      ++index_;
      runtime_={StepStatus::Pending};
      active_=nullptr;
    }
    return;
  }
  // 同一周期同时到位和达到时间上限时，到位优先。
  if (runtime_.elapsed>=step.timeout) {
    runtime_.status=StepStatus::Timeout;
    const auto code=active_==&devices_.fixture() ? AlarmCode::CylinderTimeout :
                    active_==&devices_.acquisition() ? AlarmCode::CameraTimeout : AlarmCode::ActionTimeout;
    fault_={code,std::string(step.name)+" timeout"};
  }
}
