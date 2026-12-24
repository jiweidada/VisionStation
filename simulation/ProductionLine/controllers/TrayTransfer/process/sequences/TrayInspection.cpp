#include "TrayInspection.h"
#include <stdexcept>

using namespace std::chrono_literals;
using P=Position;

namespace {
#ifdef ELECTRONICS_LINE
constexpr auto captureTimeout=32s; // 最多 16 次定位、停稳、拍照，最后复位
#else
constexpr auto captureTimeout=2400ms;
#endif
ProcessStep moveArm(const char *name, Position target, Milliseconds duration) {
  return {name,MoveRobot{target,duration},duration+500ms};
}
ProcessStep feed() { return {"Conveyor running",FeedConveyor{},station::feedTime+500ms}; }
ProcessStep clamp() { return {"Cylinders extend",ClampFixture{},station::cylinderLimit}; }
ProcessStep release() { return {"Cylinders retract",ReleaseFixture{},station::cylinderLimit}; }
}

// 兼容上位机零基步骤号。单盘动作结束包含放回和输送，不以存图成功为终点。
ProcessSequence sequence::inspection(const std::filesystem::path &file) {
  return {
    {"Belt stopped",Delay{500ms},1s},                      // 0
    moveArm("Pick / approach",P::Pick,650ms),
    {"Pick / clamp",CloseGripper{},1s},
    moveArm("Pick / lift",P::PickAbove,650ms),
    moveArm("Move to nest",P::NestAbove,1250ms),
    moveArm("Place on nest",P::Nest,550ms),
    {"Release at nest",OpenGripper{},1s},
    moveArm("Clear nest",P::NestAbove,550ms),
    moveArm("Clear camera",P::Retreat,1220ms),
    clamp(),                                               // 9
    {"Inspect",Capture{file},captureTimeout},                // 10
    {"Wait for vision",WaitDecision{},60s}                  // 11
  };
}

// 两条路线共用取回动作。先沿原路径离开相机，再横移到指定空位。
ProcessSequence sequence::disposition(Decision decision) {
  if (decision!=Decision::Ok && decision!=Decision::Ng)
    throw std::logic_error("Missing valid inspection result");
  ProcessSequence steps{
    release(),                                             // 12
    moveArm("Retrieve",P::NestAbove,1220ms),
    moveArm("Lower at nest",P::Nest,550ms),
    {"Clamp at nest",CloseGripper{},1s},
    moveArm("Lift from nest",P::NestAbove,550ms),
    moveArm("Clear station",P::PickAbove,1250ms)
  };
  if (decision==Decision::Ng) {
    steps.insert(steps.end(),{
      moveArm("Move to NG table",P::NgAbove,1850ms),        // 18
      moveArm("Lower onto NG table",P::Ng,650ms),
      {"Release on NG table",OpenGripper{},1s},
      moveArm("Clear NG table",P::NgAbove,650ms),
      moveArm("Return empty",P::PickAbove,1850ms)
    });
  } else {
    steps.insert(steps.end(),{
      moveArm("Place on belt",P::Pick,650ms),
      {"Release at belt",OpenGripper{},1s},
      moveArm("Clear belt",P::PickAbove,650ms)
    });
  }
  steps.push_back(feed());                                  // OK 21 / NG 23
  return steps;
}

// 手动只组装一个动作，不能跳过引擎直接写模型字段。
ProcessStep sequence::manual(uint16_t id, const std::filesystem::path &file) {
  switch (id) {
    case 1: return moveArm("Pick above",P::PickAbove,1250ms);
    case 2: return moveArm("Pick",P::Pick,650ms);
    case 3: return moveArm("Nest above",P::NestAbove,1250ms);
    case 4: return moveArm("Nest",P::Nest,550ms);
    case 5: return moveArm("Clear camera",P::Retreat,1220ms);
    case 6: return {"Open gripper",OpenGripper{},1s};
    case 7: return {"Close gripper",CloseGripper{},1s};
    case 8: return clamp();
    case 9: return release();
    case 10: {
      Capture shot{file};
      shot.temporaryName=file.stem().string()+"_writing.png";
      return {"Inspect",shot,captureTimeout};
    }
    case 11: return feed();
    default:
      if (id<12 || id>19) throw std::invalid_argument("Unknown manual action");
      return {id<16 ? "Cylinder extend" : "Cylinder retract",
              SetCylinder{unsigned((id-12)%4),id<16},station::cylinderLimit};
  }
}
