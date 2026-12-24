#pragma once
#include "interlock/InterlockManager.h"
enum class Mode : uint16_t { Automatic, Manual };

class ModeManager {
public:
  Mode mode() const { return mode_; }
  bool automatic() const { return mode_==Mode::Automatic; }
  bool canSwitch(bool occupied,bool faulted) const { return !occupied && !faulted; }
  InterlockResult select(Mode target,const DeviceSnapshot &s) {
    if (target==Mode::Automatic && !s.home())
      return {Rejection::NotHome,"Return to home before automatic mode"};
    mode_=target;
    return {};
  }
private:
  Mode mode_=Mode::Automatic;
};
