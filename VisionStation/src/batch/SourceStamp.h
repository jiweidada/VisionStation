#pragma once

#include <cstdint>
#include <string>

namespace vision {
struct SourceStamp {
    std::string sha256, recordedAt;
    std::int64_t bytes = 0;
};
} // namespace vision
