#pragma once
#include "config/StationConfig.h"

enum class TrayPlace : uint16_t { Transit, Belt, Held, Nest, Ng };
enum class Jaw : uint16_t { Moving, Open, Closed };

// 普通值类型。互锁不能通过快照修改设备或访问 Webots 节点。
struct DeviceSnapshot {
  Position arm = Position::Moving;
  Jaw jaw = Jaw::Moving;
  TrayPlace tray = TrayPlace::Transit;
  bool beltRunning = false;
  uint16_t extended = 0, retracted = 0;  // 第 0–3 位依次为前左、前右、后左、后右
  uint16_t carrier = 1;
  uint16_t ngCount = 0; // 输送完成后累计，跨批保留
  bool released() const { return retracted == 15; }
  bool clamped() const { return extended == 15; }
  bool home() const {
    return !beltRunning && arm == Position::PickAbove && jaw == Jaw::Open &&
           (tray == TrayPlace::Belt || (carrier == 0 && tray == TrayPlace::Transit)) && released();
  }
};
