#pragma once
#include "devices/IDevice.h"
#include "process/Action.h"
#include "simulation/WebotsContext.h"
#include <webots/Camera.hpp>

class Camera final : public IDevice {
public:
  explicit Camera(WebotsContext &ctx);
  const char *name() const override { return "Camera"; }
  void capture(const Capture &request);
  void update(Milliseconds dt) override;
  bool saved() const { return saved_; }
  void savePreview(const std::filesystem::path &root,char key);
private:
  bool writeImage(const std::filesystem::path &file);
  webots::Camera *sensor_;
  Capture request_;
  Milliseconds elapsed_{0};
  bool saved_=false;
};
