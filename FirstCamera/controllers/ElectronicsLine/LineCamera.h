#pragma once
#include "Camera.h"
#include "simulation/WebotsContext.h"
#include <webots/Camera.hpp>
#include <cstdlib>
#include <thread>
#include <iostream>

// The same Webots controller owns the PLC and the sensor. Only copied BGRA
// samples cross over to the GigE thread. It never calls the Webots API.
class LineCamera {
  vs::Sensor sensor_;
  std::thread network_;
public:
  LineCamera(WebotsContext &ctx,const std::string &key) {
    if (const auto* old=std::getenv("VISION_LEGACY_CAPTURE"); old && std::string(old)=="1") return;
    const auto suffix=std::to_string(ctx.product);
    const auto *address=std::getenv("VISION_LINE_CAMERA_IP");
    vs::Options opt{address ? address : "127.0.0.1"+suffix,"VS-LINE-"+suffix,false,
                    vs::loadProfile((key+".ini").c_str()),key+".xml",key+"-camera.log"};
    auto *camera=ctx.sim.getCamera("camera");
    if (!camera || int(opt.profile.sensorWidth)!=camera->getWidth() ||
        int(opt.profile.sensorHeight)!=camera->getHeight() || opt.address.rfind("127.",0)!=0)
      throw std::runtime_error("Invalid station camera profile or loopback address");
    network_=std::thread([this,opt]{
      try { vs::serve(sensor_,opt); }
      catch(const std::exception& e) {
        std::cerr<<"Line camera: "<<e.what()<<std::endl;
        sensor_.quit=true;
      }
    });
    while (!sensor_.ready && !sensor_.quit) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    if (sensor_.quit) {
      network_.join();
      throw std::runtime_error("Unable to start station camera");
    }
    ctx.lineSensor=&sensor_;
    std::cout<<"LINE_CAMERA "<<opt.profile.identity<<" "<<opt.serial<<" "<<opt.address<<std::endl;
  }
  ~LineCamera() {
    sensor_.quit=true;
    if (network_.joinable()) network_.join();
  }
};
