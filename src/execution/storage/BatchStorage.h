#pragma once

#include <filesystem>

namespace vision {
struct BatchReport;
std::filesystem::path createBatchDirectory(const std::filesystem::path &root);
void writeReport(const BatchReport &report);
}
