#include "RegisterMap.h"
#include "process/ManualController.h"
#include "process/BatchManager.h"
#include <bitset>

RegisterMap::Values RegisterMap::snapshot(const BatchManager &batch,const ProcessEngine &engine,
                                          const ManualController &manual,const ModeManager &mode,
                                          const DeviceSnapshot &s,const AlarmManager &alarm) {
  const auto &last=manual.last();
  auto count=[](uint16_t m){return uint16_t(std::bitset<4>(m).count());};
  const uint16_t step=batch.active() || alarm.active() ? engine.index() : 0;
  return {
    batch.awaiting(engine),uint16_t(batch.id()>>16),uint16_t(batch.id()),batch.target(),                 // 0–3
    uint16_t(batch.state()),batch.saved(),step,uint16_t(alarm.first().code),       // 4–7
    count(s.extended),count(s.retracted),uint16_t(batch.paused()),2,                // 8–11
    1,uint16_t(mode.mode()),uint16_t(manual.state()),uint16_t(manual.reason()),     // 12–15
    uint16_t(last.id>>16),uint16_t(last.id),last.action,                            // 16–18
    uint16_t(s.arm),uint16_t(s.jaw),uint16_t(s.tray),                               // 19–21
    s.extended,s.retracted,uint16_t(engine.state()),s.carrier,uint16_t(s.beltRunning),
    uint16_t(batch.decision()),s.ngCount,                         // 判定码和已占用 NG 位数
    uint16_t(s.carrier ? station::trayCount+1-s.carrier : 0)     // 含当前盘的实际余料
  };
}
