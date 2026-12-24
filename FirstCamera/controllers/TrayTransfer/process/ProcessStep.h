#pragma once
#include "Action.h"
#include <vector>

struct ProcessStep {
  const char *name;
  Action action;
  Milliseconds timeout;
};
using ProcessSequence = std::vector<ProcessStep>;
enum class StepStatus : uint16_t { Idle, Pending, Running, Completed, Failed, Timeout };
struct StepRuntime {
  StepStatus status = StepStatus::Idle;
  Milliseconds elapsed{0};
};
