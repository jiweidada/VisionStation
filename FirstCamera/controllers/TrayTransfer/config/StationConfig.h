#pragma once
#include <chrono>
#include <stdexcept>
#include <cstdint>

// Webots 用米和弧度。流程表和动作计时统一用仿真毫秒。
using Milliseconds = std::chrono::milliseconds;
enum class Position : uint16_t { Moving, PickAbove, Pick, NestAbove, Nest, Retreat, NgAbove, Ng };
struct Point { double x, y, z; };

namespace station {
// 六个独立载盘排在 +Y 一侧，空线时重置仿真补料。
constexpr uint16_t trayCount = 6;
#ifdef ELECTRONICS_LINE
// 72 × 56 mm 电子件线，长边沿 Y。夹垫比手指中心内伸 3.6 mm。
constexpr double pitch = .120, markPitch = .020;
constexpr double nest = .156, deck = .040, clearance = .068, retreat = -.044;
constexpr double openJaw = .0476, closedJaw = .0396;
constexpr double baseX = .078, baseY = .180, baseZ = .0712;
constexpr double upper = .180, forearm = .172, toolHeight = .0464;
constexpr double stroke = .008, tolerance = .0001, cylinderSpeed = .0128;
#else
// 原四孔圆件线，载盘长 360 mm。
constexpr double pitch = .480, markPitch = .080;
constexpr double nest = .390, deck = .100, clearance = .170, retreat = -.110;
constexpr double openJaw = .209, closedJaw = .189;
constexpr double baseX = .195, baseY = .450, baseZ = .178;
// 与模型中的肘、腕轴距一致，覆盖 NG 台最外排。
constexpr double upper = .450, forearm = .430, toolHeight = .116;
constexpr double stroke = .020, tolerance = .0001, cylinderSpeed = .032;
#endif
constexpr Milliseconds cylinderLimit{1500};
constexpr Milliseconds feedTime{3200};
constexpr Milliseconds jawTime{300};

constexpr Point point(Position p) {
  switch (p) {
    case Position::Pick: return {0, 0, 0};
    case Position::NestAbove: return {nest, 0, clearance};
    case Position::Nest: return {nest, 0, deck};
    case Position::Retreat: return {retreat, 0, clearance};
    case Position::PickAbove: return {0, 0, clearance};
    default: throw std::invalid_argument("Expected a fixed robot position");
  }
}
constexpr bool raised(Position p) {
  return p == Position::PickAbove || p == Position::NestAbove || p == Position::Retreat || p == Position::NgAbove;
}
}
