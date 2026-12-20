#pragma once

#include <filesystem>
#include <vector>
#include <cstdint>

namespace vision {
struct BatchReport;
std::filesystem::path createBatchDirectory(const std::filesystem::path &root);
void writeReport(const BatchReport &report);
struct TrayPlacement {
    std::uint32_t batch;
    int sequence, carrier, ngSlot; // ngSlot 为 0 表示回到传送带
};
void writePlacements(const std::filesystem::path &directory,const std::vector<TrayPlacement> &confirmed);
}
