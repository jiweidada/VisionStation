#pragma once
#include "process/ProcessStep.h"

namespace sequence {
ProcessSequence inspection(const std::filesystem::path &file);
ProcessSequence disposition(Decision decision);
ProcessStep manual(uint16_t action, const std::filesystem::path &file);
}
