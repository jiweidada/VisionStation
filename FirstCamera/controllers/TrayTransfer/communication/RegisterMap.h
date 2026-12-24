#pragma once
#include <array>
#include <cstdint>
#include <functional>

class BatchManager;
class ProcessEngine;
class ManualController;
class ModeManager;
struct DeviceSnapshot;
class AlarmManager;

struct Command {
  uint16_t address, op;
  uint32_t id;
  uint16_t parameter;
  uint64_t sampleNs=0; // v4 only, actual timestamp of the frame saved by the host
};

// v2 批次区 0–11，手动调试区 12–26，分拣回执区 27–29。
struct RegisterMap {
#ifdef ELECTRONICS_LINE
  // v3 电子件工位额外报告产品、槽位数、当前盘已拍张数、滑台阶段、目标槽号。
  using Values=std::array<uint16_t,35>;
#else
  using Values=std::array<uint16_t,30>;
#endif
  std::function<Values()> read;
  std::function<uint8_t(Command)> write;
  static Values snapshot(const BatchManager &batch,const ProcessEngine &engine,
                         const ManualController &manual,const ModeManager &mode,
                         const DeviceSnapshot &s,const AlarmManager &alarm);
};
