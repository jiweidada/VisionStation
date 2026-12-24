#pragma once
#include "config/StationConfig.h"
#include <filesystem>
#include <variant>

struct MoveRobot { Position target; Milliseconds duration; };
struct OpenGripper {};
struct CloseGripper {};
struct ClampFixture {};
struct ReleaseFixture {};
struct SetCylinder { unsigned index; bool extend; };
struct Capture {
  std::filesystem::path file;
  Milliseconds settle{160}, dwell{2400};
  std::filesystem::path temporaryName{"writing.png"};
};
struct FeedConveyor { double distance = station::pitch; };
// 自动分拣通过 Modbus 收到当前批次、当前盘的判定后才松开气缸。
enum class Decision : uint16_t { None=0, Ok=3, Ng=4, Error=5 };
struct WaitDecision {};
struct Delay { Milliseconds duration; };
using Action = std::variant<MoveRobot,OpenGripper,CloseGripper,ClampFixture,ReleaseFixture,
                            SetCylinder,Capture,FeedConveyor,Delay,WaitDecision>;
