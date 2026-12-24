#pragma once
#include "ProcessEngine.h"

enum class BatchState : uint16_t { Idle, Running, Complete, Fault, Stopped, Stopping };

class BatchManager {
public:
  explicit BatchManager(std::filesystem::path root) : root_(std::move(root)) {}
  uint8_t command(uint16_t op,uint32_t id,uint16_t count,bool hostCaptures=false);
  uint8_t decide(uint32_t id,uint16_t sequence,Decision result,const ProcessEngine &engine);
  Decision decision() const { return decision_; }
  uint16_t awaiting(const ProcessEngine &engine) const {
    return active() && engine.waiting() && counted_ && decision_==Decision::None ? saved_ : 0;
  }
  void advance(ProcessEngine &engine);
  void fail() { state_=BatchState::Fault; paused_=false; }
  void togglePause() { if (state_==BatchState::Running) paused_=!paused_; }
  bool active() const { return state_==BatchState::Running || state_==BatchState::Stopping; }
  bool paused() const { return paused_; }
  uint32_t id() const { return id_; }
  uint16_t target() const { return target_; }
  uint16_t saved() const { return saved_; }
  BatchState state() const { return state_; }
  const std::filesystem::path &root() const { return root_; }
private:
  std::filesystem::path nextImage() const;
  std::filesystem::path root_,folder_;
  Decision decision_=Decision::None;
  BatchState state_=BatchState::Idle;
  uint32_t id_=0;
  uint16_t target_=0,saved_=0;
  bool paused_=false, cycleStarted_=false, counted_=false;
};
