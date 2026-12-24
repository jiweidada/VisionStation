#include "Camera.h"
#include <iostream>

namespace fs=std::filesystem;
Camera::Camera(WebotsContext &ctx) : sensor_(ctx.sim.getCamera("camera")) {
  if (!sensor_) throw std::runtime_error("Camera not found");
#ifdef ELECTRONICS_LINE
  // 高清相机每四步刷新。32 ms 步长下间隔为 128 ms，短于滑台停稳后的 192 ms 等待时间。
  sensor_->enable(4*ctx.dt);
#else
  sensor_->enable(ctx.dt);
#endif
}

void Camera::capture(const Capture &request) {
  begin();
  request_=request;
  elapsed_=Milliseconds{0};
  saved_=false;
}

// 同目录临时文件写完且非空再发布，避免上位机读到半张图。
bool Camera::writeImage(const fs::path &file) {
  const auto temp=file.parent_path()/request_.temporaryName;
  std::error_code ec;
  fs::create_directories(file.parent_path(),ec);
  if (ec || fs::exists(file,ec) || ec || fs::exists(temp,ec) || ec) return false;
  if (sensor_->saveImage(temp.string(),100)!=0) return false;
  const auto size=fs::file_size(temp,ec);
  if (ec || !size) return false;
  fs::rename(temp,file,ec);
  return !ec;
}

void Camera::update(Milliseconds dt) {
  if (!running()) return;
  elapsed_+=dt;
  if (!saved_ && elapsed_>=request_.settle && sensor_->getImage()) {
    if (!writeImage(request_.file)) {
      fail(AlarmCode::Storage,"Cannot save "+request_.file.string());
      return;
    }
    saved_=true;
    std::cout<<"Saved "<<request_.file<<std::endl;
  }
  if (saved_ && elapsed_>=request_.dwell) complete();
}

// 兼容 A/B/C 原图预览快捷键，只导出已有帧，不推进工艺或改变相机动作状态。
void Camera::savePreview(const fs::path &root,char key) {
  if (!sensor_->getImage()) return;
  const auto base=root.string()+"/"+key;
  std::string file=base+".png";
  std::error_code ec;
  for (int n=1;fs::exists(file,ec);++n) file=base+"_"+std::to_string(n)+".png";
  if (ec || sensor_->saveImage(file,100)!=0) std::cerr<<"Cannot save "<<file<<std::endl;
  else std::cout<<"Saved "<<file<<std::endl;
}
