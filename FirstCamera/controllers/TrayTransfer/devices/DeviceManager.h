#pragma once
#include "robot/RobotArm.h"
#include "gripper/Gripper.h"
#include "conveyor/Conveyor.h"
#include "fixture/Fixture.h"
#include "camera/Camera.h"
#ifdef ELECTRONICS_LINE
#include "TrayScanner.h"
#endif

class DeviceManager {
public:
  explicit DeviceManager(WebotsContext &ctx)
    : trays_(ctx),robot_(ctx,trays_),gripper_(ctx,trays_),conveyor_(ctx,trays_),
      fixture_(ctx),camera_(ctx)
#ifdef ELECTRONICS_LINE
      ,scanner_(ctx,trays_,camera_)
#endif
      {}
  DeviceManager(const DeviceManager &)=delete;
  DeviceManager &operator=(const DeviceManager &)=delete;

  RobotArm &robot() { return robot_; }
  Gripper &gripper() { return gripper_; }
  Conveyor &conveyor() { return conveyor_; }
  Fixture &fixture() { return fixture_; }
  Camera &camera() { return camera_; }
#ifdef ELECTRONICS_LINE
  TrayScanner &acquisition() { return scanner_; }
#else
  Camera &acquisition() { return camera_; }
#endif
  uint16_t remainingTrays() const { return trays_.remaining(); }

  void sample() { fixture_.sample(); }
  void update(Milliseconds dt) {
    for (auto *device:devices_) device->update(dt);
  }
  void hold() { fixture_.hold(); }
  DeviceFault fault() const {
    for (auto *device:devices_)
      if (device->actionStatus()==ActionStatus::Failed) return device->fault();
    return {};
  }
  DeviceSnapshot snapshot() const {
    return {robot_.position(),gripper_.position(),trays_.place(),conveyor_.running(),
            fixture_.maskAt(station::stroke),fixture_.maskAt(0),trays_.number(),trays_.ngCount()};
  }
private:
  TrayModel trays_;
  RobotArm robot_;
  Gripper gripper_;
  Conveyor conveyor_;
  Fixture fixture_;
  Camera camera_;
#ifdef ELECTRONICS_LINE
  TrayScanner scanner_;
  std::array<IDevice *,6> devices_{{&robot_,&gripper_,&conveyor_,&fixture_,&camera_,&scanner_}};
#else
  std::array<IDevice *,5> devices_{{&robot_,&gripper_,&conveyor_,&fixture_,&camera_}};
#endif
};
