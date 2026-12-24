#pragma once
#include <webots/Supervisor.hpp>
#include <webots/Field.hpp>
#include <webots/Node.hpp>
#include <stdexcept>
#include <string>
#include <vector>
#include "config/StationConfig.h"

namespace vs { class Sensor; }
struct WebotsContext {
  webots::Supervisor &sim;
  const int dt;
  explicit WebotsContext(webots::Supervisor &s) : sim(s), dt(int(s.getBasicTimeStep())) {}
#ifdef ELECTRONICS_LINE
  uint16_t product=0;
  vs::Sensor *lineSensor=nullptr;
  bool sdkBatch=false;
  std::vector<Point> scanOffsets; // 由世界文件载入，槽号从 1 开始，单位 m
#endif

  webots::Field *field(const std::string &name, const char *key = "translation") const {
    auto *node = sim.getFromDef(name);
    auto *f = node ? node->getField(key) : nullptr;
    if (!f) throw std::runtime_error("Missing field: " + name + "." + key);
    return f;
  }
  static void move(webots::Field *f, double x, double y, double z) {
    const double xyz[] = {x,y,z};
    f->setSFVec3f(xyz);
  }
  static void turn(webots::Field *f, bool yaw, double angle) {
    const double rotation[] = {0, yaw ? 0.0 : 1.0, yaw ? 1.0 : 0.0, angle};
    f->setSFRotation(rotation);
  }
};
