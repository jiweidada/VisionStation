#pragma once
#include "core/ModeManager.h"
#include "ProcessEngine.h"

enum class ManualState : uint16_t { Idle, Running, Completed, Rejected, Failed };
struct ManualRequest {
  uint16_t op=0;
  uint32_t id=0;
  uint16_t action=0;
};

class ManualController {
public:
  explicit ManualController(std::filesystem::path root) : folder_(std::move(root)/"manual") {}
  uint8_t command(ManualRequest req,ModeManager &modes,ProcessEngine &engine,
                  const DeviceSnapshot &s,bool occupied,bool faulted);
  void advance(const ProcessEngine &engine);
  void fail() { if (running()) state_=ManualState::Failed; }
  bool running() const { return state_==ManualState::Running; }
  ManualState state() const { return state_; }
  Rejection reason() const { return reason_; }
  const ManualRequest &last() const { return last_; }
private:
  std::filesystem::path folder_;
  ManualRequest last_;
  ManualState state_=ManualState::Idle;
  Rejection reason_=Rejection::None;
};
